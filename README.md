# Famished for AzerothCore

An AzerothCore module that adds hunger penalties to the game.

This is an immersion mod. It tries to draw you further into the world with realistic consequences, so that cooking and food matter beyond the buffs they give. Go too long without eating and you become Hungry: you get the stock Resurrection Sickness debuff until you eat a meal (an optional blurred view is available, off by default). Better food keeps you fed longer, and a meal eaten while resting (in an inn or a city) lasts twice as long.

## Install

Put the folder in `modules/`, re-run CMake and rebuild. The SQL in `data/sql/` is applied by the DB updater. Settings are in `conf/Famished.conf.dist`; copy it to `Famished.conf` and edit.

### Optional Client Addon

The module works without any client addon. Players who want to see how long a food will keep them fed can copy `addons/WillScarlet_FamishedTooltip` into their client's `Interface/AddOns/` folder. It adds that line to food tooltips.

## Use

- A turkey buff counts down how long you are still fed (`Famished.ShowTimer = 0` hides it).
- `.famished` shows your status.
- `.famished on` / `.famished off` switches it for yourself (saved per character).

See the config file for every option, and `docs/NOTES.md` for how it works.

## License

[GNU Affero General Public License v3.0](LICENSE)

## External Links

- [AzerothCore](https://github.com/azerothcore/azerothcore-wotlk)
- [AzerothCore module guide](https://www.azerothcore.org/wiki/create-a-module)
