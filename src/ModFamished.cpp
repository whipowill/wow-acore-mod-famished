#include "ModFamished.h"
#include "ScriptMgr.h"
#include "Config.h"
#include "DatabaseEnv.h"
#include "ObjectAccessor.h"
#include "StringFormat.h"
#include "WorldSession.h"
#include "Chat.h"
#include "GameTime.h"
#include "Player.h"
#include "Item.h"
#include "ItemTemplate.h"
#include "Spell.h"
#include "Random.h"
#include "SpellAuraEffects.h"
#include "SpellAuras.h"
#include "SpellInfo.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <sstream>

// Famished: go too long without eating and you are Hungry. The penalty is the stock Resurrection Sickness debuff (spell 15007), cast on the player while
// Hungry and removed when fed again. There is no thirst and there are no degrees of hunger:
// you are Hungry or you are not. While Hungry the screen is also blurred (the client's drunk effect, Player::SetDrunkValue).
// Timers are in memory only: a login starts the clock (unfed, Well Fed counts as fed).

static constexpr uint32 SPELL_RES_SICKNESS = 15007;

// The buff that shows how long you are still fed: a stock spell every client knows, so it needs no addon or patch. "Stuffed With Turkey", turkey icon, "Your belly is
// full from all the turkey you ate." It does nothing by itself and nothing else in the game data uses it. We set its duration to the time left.
static constexpr uint32 SPELL_FED_TIMER = 61813;

static int32_t Famished_Enable = 1;
static int32_t Famished_DefaultOn = 0;        // 0: a player must turn it on with .famished on (saved per character), 1: on for everyone until they use .famished off
static int32_t Famished_AllowOptOut = 1;      // 1: players can switch it off for themselves, 0: they cannot
static int32_t Famished_HungryMinutes = 5;    // minutes a Well Fed buff holds Hungry off after it ends
static int32_t Famished_LoginGraceMinutes = 5; // grace after login (and after .famished on|off): minutes until Hungry
static int32_t Famished_SatiationMin = 10;    // minutes a meal of the weakest tier keeps you satisfied
static int32_t Famished_MealCompletePct = 50;  // how much of the meal's duration must run before it counts
static std::map<uint32, uint32> Famished_MealOverrides; // item entry -> minutes fed, set by hand in Famished.MealOverrides (beats the tier formula)
static int32_t Famished_HungryEmoteMinutes = 1; // minutes between hunger emotes while Hungry, 0 = only once when it starts
static int32_t Famished_HungryBlurRampMinutes = 10; // minutes for the blur to build up from nothing to full once Hungry, 0 = at once
static int32_t Famished_HungryBlur = 0;       // drunk-vision strength (0..49) while Hungry, 0 = none (default: off). Never 50+: that is the "drunk" state, 49 stays "tipsy"
static int32_t Famished_ShowTimer = 1;        // 1: a buff with a countdown shows how long you are still fed
static int32_t Famished_StackMeals = 1;       // 1: a meal adds its time to what you have left (up to SatiationMax), 0: it sets the clock to its own length
static int32_t Famished_SatiationMax = 120;    // ... of the strongest tier (also the most you can store)

static float Famished_RestingMultiplier = 2.0f;     // a meal eaten while resting (inn or city) keeps you fed this many times as long (and the most you can store grows with it)

// Emotes while Hungry (one is picked at random; a text emote everybody nearby sees, shown after the player's name with a space, so no line may start with 's). Gallows humour on purpose.
// Sent when you become Hungry and then every Famished.HungryEmoteMinutes while you stay Hungry. Eating is silent.
static constexpr uint32 LINE_VARIANTS = 26;
static char const* const HUNGRY_EMOTES[LINE_VARIANTS] =
{
    "lets out a stomach growl like a Hogger in a bad mood.",
    "clutches a rumbling stomach and eyes the nearest boar with open longing.",
    "makes a stomach noise a gnoll would be proud of.",
    "looks around hopefully for anything remotely edible.",
    "sways a little, weak with hunger.",
    "stares at nothing and dreams of roast boar.",
    "pats down every pocket for a forgotten crust of bread.",
    "sniffs the air and follows an imaginary smell of stew.",
    "gives a worried look at a passing chicken.",
    "mutters something about the great heroes never stopping for lunch.",
    "tightens a belt that was not loose a minute ago.",
    "licks dry lips and thinks about cheese.",
    "looks at a nearby murloc with a disturbing amount of interest.",
    "hugs an empty stomach and sighs.",
    "counts the coins in a purse and wonders how far the nearest inn is.",
    "peers into an empty food pouch and shakes it twice, just in case.",
    "swallows hard, the stomach sounding like a distant avalanche.",
    "leans on the nearest wall, wobbling slightly.",
    "stares longingly at a rival's lunch.",
    "mumbles a quiet prayer to anything that serves hot food.",
    "rubs a hollow belly and scowls at the world.",
    "eyes a boot with something close to appetite.",
    "gazes hopefully at the sky, waiting for roast chicken to fall from it.",
    "lets out a sigh that turns into a growl halfway through.",
    "remembers a feast from long ago and tears up a little.",
    "drags along, every step slower than the last, and the stomach is complaining loudly.",
};

// A meal in progress. Eating is detected when the food item is USED (PlayerScript::OnPlayerSpellCast: the item's spell comes with the item that cast it), not by
// scanning the player's auras. It counts once the player has stayed seated for MealCompletePct of the food's duration; standing up (or combat) before that
// gives nothing.
struct Meal
{
    bool active = false;
    int32_t amount = 0;       // what the meal restores per tick (its tier)
    int32_t total = 0;        // full duration, ms
    uint32 startMs = 0;       // game time (ms) the food was used
    uint32 fixedMinutes = 0;  // from Famished.MealOverrides, 0 = use the tier formula
};

class FamishedInfo : public DataMap::Base
{
public:
    bool started = false;
    bool optOut = false;   // used when Famished_DefaultOn = 1: switched off with .famished off
    bool optIn = false;    // used when Famished_DefaultOn = 0: switched on with .famished on
    uint32 hungry = 0;   // 0 = fine, 1 = Hungry
    uint8 blur = 0;      // the drunk value we put on the player (0 = none)
    bool timerShown = false; // the countdown buff is on the player
    bool sick = false;   // we cast the Resurrection Sickness that is on the player (a real one from dying is never ours to remove)
    uint32 fedUntil = 0;      // game time (s) until which the player is not Hungry
    uint32 timer = 0;
    uint32 hungrySince = 0; // game time (s) when the current Hungry began
    uint32 nextEmote = 0;   // game time (s) of the next hunger emote
    Meal food;          // the meal being eaten right now (credited only when it is finished)
};

static FamishedInfo* GetInfo(Player* player)
{
    static std::string const key = "FamishedInfo";
    return player->CustomData.GetDefault<FamishedInfo>(key);
}

static bool IsActive(FamishedInfo const* info)
{
    if (!Famished_Enable)
        return false;
    return Famished_DefaultOn ? !(Famished_AllowOptOut && info->optOut) : info->optIn;
}

class FamishedConfig : public WorldScript
{
public:
    FamishedConfig() : WorldScript("FamishedConfig") {}

    // choices of deleted characters: their numbers can be given to new ones after a restart
    void OnStartup() override
    {
        for (char const* table : { "famished_optin", "famished_optout" })
            CharacterDatabase.DirectExecute("DELETE FROM {} WHERE guid NOT IN (SELECT guid FROM characters)", table);
    }

    void OnAfterConfigLoad(bool /*reload*/) override
    {
        Famished_Enable = sConfigMgr->GetOption<int>("Famished.Enable", 1);
        Famished_DefaultOn = sConfigMgr->GetOption<int>("Famished.DefaultOn", 0);
        Famished_AllowOptOut = sConfigMgr->GetOption<int>("Famished.AllowOptOut", 1);
        Famished_LoginGraceMinutes = std::max<int32_t>(1, sConfigMgr->GetOption<int>("Famished.LoginGraceMinutes", 5));
        Famished_HungryMinutes = std::max<int32_t>(1, sConfigMgr->GetOption<int>("Famished.HungryMinutes", 5));
        Famished_MealCompletePct = std::clamp<int32_t>(sConfigMgr->GetOption<int>("Famished.MealCompletePct", 50), 1, 100);
        Famished_SatiationMin = std::max<int32_t>(1, sConfigMgr->GetOption<int>("Famished.SatiationMinMinutes", 10));
        // "21215:60,17407:45": item entry : minutes fed
        Famished_MealOverrides.clear();
        std::stringstream list(sConfigMgr->GetOption<std::string>("Famished.MealOverrides", "21215:60"));
        for (std::string pair; std::getline(list, pair, ',');)
        {
            unsigned entry = 0, mins = 0;
            if (std::sscanf(pair.c_str(), " %u : %u", &entry, &mins) == 2 && entry && mins)
                Famished_MealOverrides[entry] = mins;
        }
        Famished_HungryEmoteMinutes = std::max<int32_t>(0, sConfigMgr->GetOption<int>("Famished.HungryEmoteMinutes", 1));
        Famished_HungryBlurRampMinutes = std::max<int32_t>(0, sConfigMgr->GetOption<int>("Famished.HungryBlurRampMinutes", 10));
        Famished_HungryBlur = std::clamp<int32_t>(sConfigMgr->GetOption<int>("Famished.HungryBlurPct", 0), 0, 49);
        Famished_SatiationMax = std::max<int32_t>(Famished_SatiationMin, sConfigMgr->GetOption<int>("Famished.SatiationMaxMinutes", 120));
        Famished_ShowTimer = sConfigMgr->GetOption<int>("Famished.ShowTimer", 1);
        Famished_StackMeals = sConfigMgr->GetOption<int>("Famished.StackMeals", 1);
        Famished_RestingMultiplier = std::clamp(sConfigMgr->GetOption<float>("Famished.RestingMultiplier", 2.0f), 1.0f, 100.0f);
    }
};

class FamishedPlayer : public PlayerScript
{
public:
    FamishedPlayer() : PlayerScript("FamishedPlayer") {}

    void OnPlayerLogin(Player* player) override
    {
        FamishedInfo* info = GetInfo(player);
        uint32 const now = uint32(GameTime::GetGameTime().count());
        info->started = true;
        info->fedUntil = now + uint32(Famished_LoginGraceMinutes) * 60;
        info->hungry = 0;
        info->sick = false;
        info->timer = 0;
        info->optOut = false;
        info->optIn = false;

        // the player's saved choice from an earlier session (answers a moment later, off the world thread)
        ObjectGuid const guid = player->GetGUID();
        if (WorldSession* ses = player->GetSession())
            ses->GetQueryProcessor().AddCallback(CharacterDatabase.AsyncQuery(
                Acore::StringFormat("SELECT 'out' FROM famished_optout WHERE guid = {} UNION ALL SELECT 'in' FROM famished_optin WHERE guid = {}", guid.GetCounter(), guid.GetCounter()))
                .WithCallback([guid](QueryResult result)
                {
                    if (!result)
                        return;
                    Player* p = ObjectAccessor::FindConnectedPlayer(guid);
                    if (!p)
                        return;
                    do
                    {
                        if ((*result)[0].Get<std::string>() == "out")
                            GetInfo(p)->optOut = true;
                        else
                            GetInfo(p)->optIn = true;
                    } while (result->NextRow());
                }));
    }

    // A food item was used: remember the meal (kind, size, length) from the item and its spell. Nothing is read from the player's auras.
    void OnPlayerSpellCast(Player* player, Spell* spell, bool /*skipCheck*/) override
    {
        if (!spell || !spell->m_CastItem)
            return;
        FamishedInfo* info = GetInfo(player);
        if (!IsActive(info))
            return;
        ItemTemplate const* proto = spell->m_CastItem->GetTemplate();
        if (!proto || proto->Class != ITEM_CLASS_CONSUMABLE || proto->SubClass != ITEM_SUBCLASS_FOOD)
            return;
        SpellInfo const* si = spell->GetSpellInfo();
        SpellSpecificType const kind = si->GetSpellSpecific();   // from the spell's own data: food, drink, or both
        if (kind != SPELL_SPECIFIC_FOOD && kind != SPELL_SPECIFIC_FOOD_AND_DRINK)
            return;
        int32_t amount = 0;
        for (SpellEffectInfo const& eff : si->Effects)
            if (eff.IsAura() && (eff.ApplyAuraName == SPELL_AURA_MOD_REGEN || eff.ApplyAuraName == SPELL_AURA_OBS_MOD_HEALTH))
                amount = std::max<int32_t>(amount, eff.CalcValue(player));
        Meal& meal = info->food;
        meal.active = true;
        meal.amount = amount;
        meal.total = std::max<int32_t>(1, si->GetDuration());
        auto const over = Famished_MealOverrides.find(proto->ItemId);
        meal.fixedMinutes = over != Famished_MealOverrides.end() ? over->second : 0;
        meal.startMs = uint32(GameTime::GetGameTimeMS().count());
    }

    void OnPlayerUpdate(Player* player, uint32 p_time) override
    {
        FamishedInfo* info = GetInfo(player);
        info->timer += p_time;
        if (info->timer < 1000)
            return;
        info->timer = 0;

        uint32 const now = uint32(GameTime::GetGameTime().count());
        if (!info->started)
        {
            info->started = true;
            info->fedUntil = now + uint32(Famished_LoginGraceMinutes) * 60;
        }

        if (!IsActive(info))
        {
            if (info->hungry || info->sick)
                Clear(player, info, true);
            ShowTimer(player, info, 0);
            return;
        }

        if (!player->IsAlive())
        {
            info->food.active = false;
            return;
        }

        // Well Fed is a buff by nature, so it is the one thing still found on the player's auras
        bool wellFed = false;
        uint32 wellFedLeft = 0;   // seconds
        for (auto const& pair : player->GetAppliedAuras())
        {
            SpellInfo const* si = pair.second->GetBase()->GetSpellInfo();
            if (si->SpellName[0] && !std::strcmp(si->SpellName[0], "Well Fed"))
            {
                wellFed = true;
                wellFedLeft = std::max<uint32>(wellFedLeft, std::max<int32>(0, pair.second->GetBase()->GetDuration()) / IN_MILLISECONDS);
            }
        }
        // a meal counts once enough of it has been eaten (see Meal). STACKING (Famished.StackMeals = 1): the meal is ADDED to the time you have left (15 min left +
        // a 30 min meal = 45 min), up to Famished.SatiationMaxMinutes in store (a single meal longer than that, by MealOverrides, still gives its own length).
        // Without stacking (0) the clock is set to the meal's length. Either way a meal never shortens what you already have.
        // While resting (the game's own state: inns and cities, the "zzz" on the portrait) both the meal and the store are multiplied by Famished.RestingMultiplier.
        if (uint32 const meal = TrackMeal(player, info->food))
        {
            float const times = player->HasPlayerFlag(PLAYER_FLAGS_RESTING) ? Famished_RestingMultiplier : 1.0f;
            uint32 const sat = uint32(meal * times);
            uint32 const store = uint32(Famished_SatiationMax * 60 * times);
            uint32 target = now + sat;
            if (Famished_StackMeals && info->fedUntil > now)
                target = std::min(info->fedUntil + sat, now + std::max(sat, store));
            info->fedUntil = std::max(info->fedUntil, target);
        }

        // Well Fed: Hungry cannot happen while the buff is on you (and holds off for HungryMinutes after it ends)
        if (wellFed)
            info->fedUntil = std::max(info->fedUntil, now + uint32(Famished_HungryMinutes) * 60);

        uint32 const hungry = Stage(now, info->fedUntil);

        Announce(player, info, hungry, now);
        if (hungry && !info->hungry)
            info->hungrySince = now;
        info->hungry = hungry;
        ApplySickness(player, info, hungry != 0);
        UpdateBlur(player, info, hungry ? BlurNow(info, now) : 0);

        // the countdown: while Well Fed is on you the clock starts only when it ends, so count to the end of both
        uint32 const until = wellFed ? std::max(info->fedUntil, now + wellFedLeft + uint32(Famished_HungryMinutes) * 60) : info->fedUntil;
        ShowTimer(player, info, Famished_ShowTimer && !hungry && until > now ? until - now : 0);
    }

    // Keeps the countdown buff in step with the clock. `seconds` = 0 takes it away. The client counts down by itself, so nothing is sent unless the time really changed.
    // Clicked off, it comes back within a second.
    static void ShowTimer(Player* player, FamishedInfo* info, uint32 seconds)
    {
        if (!seconds)
        {
            if (info->timerShown)
                player->RemoveAurasDueToSpell(SPELL_FED_TIMER);
            info->timerShown = false;
            return;
        }
        int32 const ms = int32(std::min<uint32>(seconds, 7 * DAY)) * IN_MILLISECONDS;
        Aura* aura = player->GetAura(SPELL_FED_TIMER);
        if (aura && std::abs(aura->GetDuration() - ms) < 3 * IN_MILLISECONDS)
            return;
        if (!aura)
            aura = player->AddAura(SPELL_FED_TIMER, player);
        if (!aura)
            return;
        aura->SetMaxDuration(ms);
        aura->SetDuration(ms);
        info->timerShown = true;
    }

    // Follow a meal while the player eats it. Returns the satiation (seconds) once enough of it has been eaten, else 0.
    static uint32 TrackMeal(Player* player, Meal& meal)
    {
        if (!meal.active)
            return 0;
        uint32 const elapsed = uint32(GameTime::GetGameTimeMS().count()) - meal.startMs;
        // sitting down takes a moment after the food is used: judge the stand state only after 1.5 s
        if (elapsed > 1500 && (player->GetStandState() == UNIT_STAND_STATE_STAND || player->IsInCombat()))
        {
            meal.active = false;   // stood up / was pulled into a fight before enough was eaten
            return 0;
        }
        if (int32_t(elapsed) < meal.total * Famished_MealCompletePct / 100)
            return 0;
        meal.active = false;
        return meal.fixedMinutes ? meal.fixedMinutes * 60 : Satiation(meal.amount, FOOD_AMOUNT_MIN, FOOD_AMOUNT_MAX);
    }

    // Sets the drunk value through the core (Player::SetDrunkValue), which also sends the packet the client needs for the drunk effect. The client prints "You feel
    // tipsy" / "You feel sober again" from that packet when the drunken state changes. (2026-12-11: an attempt to write the field without the packet was dropped,
    // the blur did not hold.) The blur never goes above 49 (tipsy), so that is one message when it starts and one when it ends.
    static void SetDrunkQuietly(Player* player, uint8 value)
    {
        player->SetDrunkValue(std::min<uint8>(value, 100));
    }

    // The blur builds up: Resurrection Sickness is instant, the blur grows linearly from 0 to HungryBlurPct over HungryBlurRampMinutes after Hungry began.
    static uint8 BlurNow(FamishedInfo const* info, uint32 now)
    {
        uint32 const ramp = uint32(Famished_HungryBlurRampMinutes) * 60;
        if (!ramp || now >= info->hungrySince + ramp)
            return uint8(Famished_HungryBlur);
        // never below 2 once the blur has started: the core sobers one point every 9 s, and from 1 that would drop to 0 (a "sober" message) before we top it up again
        uint8 const v = uint8(Famished_HungryBlur * (now - info->hungrySince) / ramp);
        return Famished_HungryBlur >= 2 ? std::max<uint8>(2, v) : v;
    }

    // The drunk effect (blurred, swaying view) is the client's own, driven by the player's drunk value. We raise it to `target` and take back only what we
    // put there: a player who is really drunk keeps that. The core sobers the value by 1 every 9 s, so it is topped up here.
    static void UpdateBlur(Player* player, FamishedInfo* info, uint8 target)
    {
        uint8 const current = player->GetDrunkValue();
        if (target > 0)
        {
            if (current < target)
                SetDrunkQuietly(player, target);
            info->blur = target;
        }
        else if (info->blur > 0)
        {
            if (current <= info->blur)
                SetDrunkQuietly(player, 0);
            info->blur = 0;
        }
    }

    // BeforeLogout, not Logout: the character is saved in the middle of logging out, and OnPlayerLogout comes AFTER that save, so cleaning up there left
    // the sickness and the blur in the saved character.
    void OnPlayerBeforeLogout(Player* player) override
    {
        // the drunk value is saved with the character and the clock starts over at login: do not leave the blur behind
        FamishedInfo* info = GetInfo(player);
        if (info->blur > 0 && player->GetDrunkValue() <= info->blur)
            SetDrunkQuietly(player, 0);
        info->blur = 0;
        // the Resurrection Sickness we cast would be saved with the character, but the hunger clock starts over at login and nothing would know it came from
        // hunger: take it back now, like the blur
        ApplySickness(player, info, false);
        ShowTimer(player, info, 0);
    }

    // Seconds a meal of this tier keeps you satisfied: on a log scale between SatiationMin (weakest food in the game) and SatiationMax (strongest).
    // Food amounts run 17 .. 3750 (bread .. Northern Stew); checked against the item data (item_template + Spell.dbc).
    static constexpr int32_t FOOD_AMOUNT_MIN = 17, FOOD_AMOUNT_MAX = 3750;
    static uint32 Satiation(int32_t amount, int32_t lo, int32_t hi)
    {
        double const x = std::clamp<double>(amount, lo, hi);
        double const t = std::log(x / lo) / std::log(double(hi) / lo);
        return uint32((Famished_SatiationMin + (Famished_SatiationMax - Famished_SatiationMin) * t) * 60.0 + 0.5);
    }

    // hungry (1) once `until` has passed, else fine (0)
    static uint32 Stage(uint32 now, uint32 until)
    {
        return now < until ? 0 : 1;
    }

private:
    // A hunger emote when Hungry starts and then every Famished_HungryEmoteMinutes while it lasts (never when eating clears it).
    static void Announce(Player* player, FamishedInfo* info, uint32 hungry, uint32 now)
    {
        if (!hungry)
            return;
        if (info->hungry && (!Famished_HungryEmoteMinutes || now < info->nextEmote))
            return;
        player->TextEmote(HUNGRY_EMOTES[urand(0, LINE_VARIANTS - 1)]);
        info->nextEmote = now + uint32(Famished_HungryEmoteMinutes) * 60;
    }

    static void Clear(Player* player, FamishedInfo* info, bool tell)
    {
        ApplySickness(player, info, false);
        UpdateBlur(player, info, 0);
        if (tell && player->GetSession() && info->hungry)
            ChatHandler(player->GetSession()).SendSysMessage("Famished is off for you: Hungry cleared.");
        info->hungry = 0;
    }

    // Resurrection Sickness while Hungry . Only a sickness we cast is ever removed: one from really dying is left alone, and while
    // the player has one we do not stack another. The stock aura lasts 10 min, so it is cast again if it runs out while still Hungry.
    static void ApplySickness(Player* player, FamishedInfo* info, bool want)
    {
        if (want)
        {
            if (!player->HasAura(SPELL_RES_SICKNESS))
            {
                player->CastSpell(player, SPELL_RES_SICKNESS, true);
                info->sick = player->HasAura(SPELL_RES_SICKNESS);
            }
        }
        else if (info->sick)
        {
            player->RemoveAura(SPELL_RES_SICKNESS);
            info->sick = false;
        }
    }
};

// The countdown buff: the stock spell ends when you are hit or take damage, ours must not. And it is never saved: the clock starts over at login.
class FamishedSpells : public GlobalScript
{
public:
    FamishedSpells() : GlobalScript("FamishedSpells", { GLOBALHOOK_ON_LOAD_SPELL_CUSTOM_ATTR }) {}

    void OnLoadSpellCustomAttr(SpellInfo* spell) override
    {
        if (spell->Id != SPELL_FED_TIMER)
            return;
        spell->AuraInterruptFlags = 0;
        spell->AttributesCu |= SPELL_ATTR0_CU_AURA_CANNOT_BE_SAVED;
    }
};

using namespace Acore::ChatCommands;

class FamishedCommand : public CommandScript
{
public:
    FamishedCommand() : CommandScript("FamishedCommand") {}

    ChatCommandTable GetCommands() const override
    {
        static ChatCommandTable commandTable =
        {
            { "famished", HandleFamished, SEC_PLAYER, Console::No },
        };
        return commandTable;
    }

    // .famished | .famished help : what Famished is, then your status
    // .famished on | off : switch it on / off for yourself, saved in the characters DB. Famished.DefaultOn = 0: you turn it on (table famished_optin);
    //                      Famished.DefaultOn = 1: it is on until you turn it off, if Famished.AllowOptOut = 1 (table famished_optout)
    // the argument is optional: a required one made a bare `.famished` fail with the syntax usage line instead of answering
    static bool HandleFamished(ChatHandler* handler, Optional<std::string_view> optArg)
    {
        std::string_view const arg = optArg.value_or("");
        Player* player = handler->GetSession() ? handler->GetSession()->GetPlayer() : nullptr;
        if (!player)
            return false;
        FamishedInfo* info = GetInfo(player);

        if (arg == "on" || arg == "off")
        {
            if (!Famished_Enable)
            {
                handler->SendSysMessage("Famished is switched off on this server.");
                return true;
            }
            uint32 const lowGuid = player->GetGUID().GetCounter();
            if (Famished_DefaultOn)
            {
                // on for everyone unless they switched it off (if that is allowed)
                if (!Famished_AllowOptOut)
                {
                    handler->SendSysMessage("Famished is on for everyone on this server; it cannot be switched off.");
                    return true;
                }
                info->optOut = (arg == "off");
                if (info->optOut)
                    CharacterDatabase.Execute("REPLACE INTO famished_optout (guid) VALUES ({})", lowGuid);
                else
                    CharacterDatabase.Execute("DELETE FROM famished_optout WHERE guid = {}", lowGuid);
            }
            else
            {
                // off for everyone until they switch it on
                info->optIn = (arg == "on");
                if (info->optIn)
                    CharacterDatabase.Execute("REPLACE INTO famished_optin (guid) VALUES ({})", lowGuid);
                else
                    CharacterDatabase.Execute("DELETE FROM famished_optin WHERE guid = {}", lowGuid);
            }
            {
                uint32 const t = uint32(GameTime::GetGameTime().count());
                info->fedUntil = t + uint32(Famished_LoginGraceMinutes) * 60;
            }
        }

        if (arg.empty() || arg == "help")
            Explain(handler);

        if (!IsActive(info))
        {
            handler->SendSysMessage(Famished_Enable && !Famished_DefaultOn ? "Famished is off for you. Type |cffffd100.famished on|r to turn it on." : "Famished is off for you.");
            return true;
        }

        uint32 const now = uint32(GameTime::GetGameTime().count());
        handler->PSendSysMessage("Famished: {}.", Line(now, info->fedUntil, info->hungry));
        return true;
    }

private:
    static void Explain(ChatHandler* handler)
    {
        handler->SendSysMessage("|cffffd100Famished|r: you have to eat to survive.");
        handler->SendSysMessage("Go without food for too long and you become Hungry: you get Resurrection Sickness and a blurred view until you eat.");
        handler->PSendSysMessage("Eat at least half of a meal to clear it. Better food keeps you satisfied longer, from {} up to {} min. A Well Fed buff keeps Hunger away completely.", Famished_SatiationMin, Famished_SatiationMax);
        if (Famished_RestingMultiplier > 1.0f)
            handler->PSendSysMessage("A meal eaten while resting (in an inn or a city) keeps you satisfied {:g} times as long.", Famished_RestingMultiplier);
        handler->SendSysMessage(!Famished_DefaultOn || Famished_AllowOptOut
            ? "|cffffd100.famished|r shows this and your status, |cffffd100.famished on|r / |cffffd100.famished off|r switches it for you."
            : "|cffffd100.famished|r shows this and your status. It is on for everyone on this server.");
    }

    // "Hungry" / "fine for 12 more min"
    static std::string Line(uint32 now, uint32 until, uint32 stage)
    {
        if (stage)
            return "Hungry";
        return "fine for " + std::to_string(((until > now ? until - now : 0) + 59) / 60) + " more min";
    }
};

void AddFamishedScripts()
{
    new FamishedConfig();
    new FamishedPlayer();
    new FamishedSpells();
    new FamishedCommand();
}
