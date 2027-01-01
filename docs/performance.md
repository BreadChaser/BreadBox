# Performance

Real Old 3DS speed measurements for BreadBox 0.9.0, scene by scene.

[Back to the README](../README.md) · [Compatibility](compatibility.md) · [Known issues](known-issues.md) · [FAQ](faq.md)

## The short answer

On an Old 3DS, 2D and lighter PlayStation and Game Boy Advance scenes hit full speed (100%), and many 3D PlayStation games reach 95% to 100% with Auto frameskip (which skips a few drawn pictures to keep gameplay at normal speed). Heavy games run slower, such as Gran Turismo 2 (64%), Need for Speed: High Stakes (38%), Mario Golf: Advance Tour (80%) and GBA Doom (60%).

These are measurements of the listed scenes, not guarantees for a whole game. New 3DS has not been measured game by game for this release.

## PlayStation

Speed / FPS on Old 3DS (100% is full speed; Off = frameskip off, Auto = Auto frameskip).

| Game (scene) | Off | Auto |
|---|---:|---:|
| Symphony of the Night (Prologue, Dracula fight) | 100% / 60.7 | 100% / 56.8 |
| Final Fantasy VII (Battle) | 100% / 15.2 | 100% / 15.2 |
| Klonoa (Heaviest scene) | 93% / 56.5 | 100% / 23.0 |
| Crash Bandicoot (Heaviest scene) | 92% / 22.2 | 98% / 17.9 |
| Crash Bandicoot 2 (Heaviest scene) | 88% / 26.7 | 99% / 18.0 |
| Crash Team Racing (Attract-mode race) | 84% / 24.8 | 96% / 15.2 |
| Ridge Racer Type 4 (Attract-mode race) | 89% / 26.9 | 95% / 20.4 |
| Tekken 3 (Heaviest scene) | 73% / 44.1 | 98% / 15.2 |
| Silent Hill (Garage) | 90% / 21.8 | 100% / 12.1 |
| Silent Hill (Alley) | 79% / 23.9 | 98% / 12.0 |
| Silent Hill (Café) | 82% / 19.3 | 96% / 12.1 |
| Gran Turismo 2 Arcade (Attract-mode replay race) | 61% / 15.6 | 64% / 12.1 |
| Need for Speed: High Stakes (Demo race) | 38% / 12.2 | 38% / 11.0 |

New 3DS: not measured game by game for this release.

## Game Boy Advance

Speed / FPS on Old 3DS (100% is full speed; GBA has no frameskip setting, though a late frame can skip its picture to stay at speed).

| Game (scene) | Old 3DS |
|---|---:|
| Kirby: Nightmare in Dream Land (Gameplay) | 100% / 60.0 |
| Pokémon Emerald (Intro) | 100% / 60.0 |
| Ms. Pac-Man: Maze Madness (Intro) | 100% / 60.0 |
| Mario Kart: Super Circuit (Race) | 100% / 37.5 |
| Classic NES Series: Excitebike (Race) | 100% / 30.0 |
| Star Wars: Flight of the Falcon (In flight, then score screen) | 98% / 28.3 |
| GBA Video: Disney Channel Collection Vol. 1 (Episode playing) | 92% / 52.0 |
| Golden Sun (Intro and name entry) | 92% / 23.9 |
| Mario Golf: Advance Tour (Town) | 80% / 19.7 |
| Doom (First level, E1M1) | 60% / 17.3 |

New 3DS: not measured game by game for this release.

<details>
<summary>How these were measured (builds 16640 and 16642) and checking a change</summary>

- Speed: emulated time against real time (100% is full speed), rounded to whole percents.
- FPS: new pictures shown per second, like the in-game FPS counter (capped by top-screen presentations). Full speed does not mean 60 FPS: most PlayStation 3D games draw 30 pictures a second at most, and Auto frameskip shows fewer pictures to keep the game at speed.
- PlayStation method: Old 3DS, build 16642 (the 0.9.0 release code; the released package differs only in build ID and version number). Each game's heaviest saved scene, one run per scene and frameskip mode, player default settings, built-in BIOS, loaded from a save state. 3-second warmup and 12-second sample (Need for Speed: 1 + 5 seconds). Racing games use attract-mode races. Speed is guest frame rate divided by 60.
- Game Boy Advance method: Old 3DS, one run per scene from the per-second log, Frame blend Off (default). Kirby, Mario Kart and Excitebike ran on build 16642 (~55 seconds each). The remaining rows ran for 60 seconds on build 16640, an earlier release candidate (the release later changed frame pacing for games that draw every other frame). Intro and title rows are not gameplay, and the Star Wars flight ended on its score screen during the minute.
- Checking a change: use the same scenes, settings, warmup and network conditions, and measure baseline, candidate, baseline (A/B/A). Compare against the mean of both baseline runs and report drift. The 13 PlayStation scenes above are the main speed check: report the mean and look into any game more than about 1% slower. A PC simulator checks output equality, not Old 3DS speed, which depends on where code sits in memory.

</details>
