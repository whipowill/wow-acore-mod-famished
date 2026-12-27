# Notes

How Famished works, for anyone changing it.

- The penalty is the stock Resurrection Sickness (spell 15007), cast while Hungry and removed when you eat. The view also blurs (the client's drunk effect), building from nothing to `Famished.HungryBlurPct` over `Famished.HungryBlurRampMinutes`. The character does a text emote when Hungry starts and every `Famished.HungryEmoteMinutes` after.
- Modes: `Famished.Enable` is the master switch. `Famished.DefaultOn = 0`: players turn it on with `.famished on` (saved in `famished_optin`). `Famished.DefaultOn = 1`: on for everyone, and with `Famished.AllowOptOut = 1` players can use `.famished off|on` (saved in `famished_optout`).
- Timers are in memory only. A login starts the clock (unfed). Well Fed counts as fed (food only).
- Eating is recognised in `OnPlayerSpellCast`: the item is a Consumable of subclass Food & Drink and its spell is food. A meal counts once you stay seated for `Famished.MealCompletePct` of its duration. Only the Well Fed buff is read from auras.
- Meal length scales with food quality (what it restores), on a log scale between `SatiationMinMinutes` and `SatiationMaxMinutes`. A weaker meal never shortens what a better one gave you. `Famished.MealOverrides` sets a food's length by hand.
- The blur is off by default (`Famished.HungryBlurPct = 0`). Blur is capped at 49: 50 and up is the "drunk" state, and crossing it would bring back the "You feel ..." messages.
- `famished_01_addauras.sql` / `famished_02_remove_unused_auras.sql`: two old hidden auras were added, then removed. Both files stay so existing databases end up clean.
- The defaults in `Famished.conf.dist` and the fallback values in `ModFamished.cpp` must match. Change both together.
- `addons/WillScarlet_FamishedTooltip/` is the optional client addon: it adds a line to food tooltips saying how long the food keeps you fed. This folder is the master copy of the addon. `Data.lua` holds the meal lengths worked out from the formula with the default `SatiationMinMinutes` / `SatiationMaxMinutes` (10 and 120), so it needs regenerating if you change those or the formula. Copy the folder into `Interface/AddOns/` on the client.
- The countdown buff is the stock spell 61813 (Stuffed With Turkey), an effectless aura nothing else in the game data uses. `ShowTimer` sets its duration once a second, only when it is off by 3 s or more. `FamishedSpells` clears its interrupt flags (the stock one ends when you are hit) and keeps it out of the saved character.
