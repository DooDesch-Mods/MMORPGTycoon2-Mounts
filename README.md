# MT2 Mounts

Subscribers in MMORPG Tycoon 2 ride the monsters of your world on long trips.

> 🛟 **Need help or found a bug?** Get support at [support.doodesch.de/mounts](https://support.doodesch.de/mounts).

![Subscribers riding cows and a boar](assets/screenshots/riders.png)

## What it does

- Subscribers from level 3 mount up when their trip is longer than 40 units, and travel 1.8 times as fast.
- The animals are the four-legged monsters you placed in your world. A world without one gets wolves.
- Each rider sits on the back of their animal. The seat height is measured per animal.
- A subscriber keeps the same animal from trip to trip.
- Riders dismount to fight, to enter a building, to take a flight path and when they arrive.
- A party rides only when all of its members can.

23 animals can carry riders: armadillo, bear, boar, capybara, cat, chained dragon, cow, crocodile, goat, gorilla, isopod, lion, lizard, panda, rat, rhino, skeleton dog, spider, tortoise, triceratops, walrus, wolf and worm.

## Requirements

- MMORPG Tycoon 2, Steam build 26719430
- [MT2 Mod Framework](https://github.com/DooDesch-Mods/MMORPGTycoon2-ModFramework) 0.7.1 or later

## Install

Unpack the ZIP into the Framework profile folder, so that `mods/doodesch.mounts/mod.json` exists, and start the game.

## Settings

Change them in the in-game Mods window. They apply at once.

| Setting | Default | Meaning |
| --- | --- | --- |
| Characters ride monsters | on | Turns riding on or off |
| Speed while riding | 1.8 | Multiple of the walking speed, 1 to 4 |
| Level of the first mount | 3 | Lower levels walk |
| Shortest trip to ride | 40 | Shorter trips are walked |

## Co-op

Riding works in singleplayer worlds. In a co-op session the mod turns itself off and everyone walks.

## Saves

The mod writes nothing into your save. You can remove it at any time.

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
