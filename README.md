# MT2 Mounts

Subscribers in MMORPG Tycoon 2 ride the monsters of your world on long trips.

> 🛟 **Need help or found a bug?** Get support at [support.doodesch.de/mmorpgtycoon2-mounts](https://support.doodesch.de/mmorpgtycoon2-mounts).

![MT2 Mounts - Your subscribers ride the monsters of your world](assets/brand/banner.png)

[Download on Nexus Mods](https://www.nexusmods.com/mmorpgtycoon2/mods/37) - [GitHub releases](https://github.com/DooDesch-Mods/MMORPGTycoon2-Mounts/releases)

## What it does

- Subscribers mount up when their trip is longer than 40 units, and travel 1.8 times as fast.
- Each animal has its own seat. The rider moves with its gait, leans into curves and tilts with the slope.
- You choose the hunting grounds. Subscribers tame that animal there and keep it, by finishing a hunt quest or with a lucky kill. You set the chance.
- Without a hunting ground, every subscriber from level 3 rides one of the monsters you placed, if it can carry a rider. A world without one gets wolves.
- Riders dismount to fight, to enter a building, to take a flight path and when they arrive.
- A party rides only when all of its members can.

24 animals can carry riders: armadillo, bear, boar, capybara, cat, chained dragon, cow, crocodile, frog, goat, gorilla, isopod, lion, lizard, panda, rat, rhino, skeleton dog, spider, tortoise, triceratops, walrus, wolf and worm.

![Subscribers riding a spider, a bear, a lion and a chained dragon](assets/screenshots/riders.png)

## Choose hunting grounds

1. Click a monster zone and tick **Hunting ground for mounts** on the first tab of its window.
2. Click **Tamed by** to choose how subscribers get the animal, and **Chance** to go to the next value.
3. For hunt quests, give a quest giver a quest to defeat monsters in that zone, if it does not have one yet.

| Tamed by | Chance | Meaning |
| --- | --- | --- |
| Hunt quest | 100, 50, 25, 10 or 5 % | Counts once for each finished hunt quest in the zone |
| Every kill | 1, 0.5, 0.1 or 0.05 % | Counts for everyone who helped to defeat a monster there, with or without a quest |

A new hunting ground starts with hunt quests and 100 %. The Quests tab of a quest giver shows the mount that its hunts can bring.

From the first hunting ground on, only subscribers with an animal of their own ride, so a low chance means few riders for a long time. The checkbox is missing on zones whose monster cannot carry a rider. A subscriber keeps the first animal they tame, also after you remove the mark.

## Install

Requires Windows x64, MMORPG Tycoon 2 build 26719430 on Steam and [MT2 Mod Framework](https://www.nexusmods.com/mmorpgtycoon2/mods/25) 0.8.0 or later.

1. Install MT2 Mod Framework.
2. Install the Mounts ZIP with the [Vortex extension](https://www.nexusmods.com/site/mods/2465), or put the folder `doodesch.mounts` into `mods` in your Framework profile.
3. Start the game and load a world.

## Settings

Change them in the in-game Mods window. They apply at once.

| Setting | Default | Meaning |
| --- | --- | --- |
| Characters ride monsters | on | Turns riding on or off |
| Speed while riding | 1.8 | Multiple of the walking speed, 1 to 4 |
| Level of the first mount | 3 | Lower levels walk. A tamed animal has no level limit |
| Shortest trip to ride | 40 | Shorter trips are walked |

## Co-op

Riding works in singleplayer worlds. In a co-op session the mod turns itself off and everyone walks.

## Saves

The mod keeps the hunting grounds and the tamed animals with your world when you save. The game does not need them, so you can remove the mod at any time. They stay in the save while the mod is off or removed, and are back when it runs again.

## Build

```powershell
cmake -S . -B build -A x64 -DMT2FW_SOURCE=<MT2 Mod Framework source>
cmake --build build --config Release
ctest --test-dir build -C Release
python tools/package_mod.py
```

`tools/generate_seats.py --game <game folder>` measures the seats again from your own game files. It needs numpy.

## License

See [LICENSE.md](LICENSE.md) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Unofficial mod, not affiliated with VectorStorm.
