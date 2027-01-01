<!-- Made from docs/compatibility/*.json by tools/compat_pages.py -->
# Compatibility: NES

NES games and test programs checked on real 3DS consoles.

[Back to Compatibility](../compatibility.md) · [Back to the README](../../README.md) · [Performance](../performance.md)

## Games

A dash (`–`) means nobody has tried that game on that console yet.

| Game | Result |
|---|---|
| Super Mario Bros. (World) | Old: – · New: Starts<br>**New** (a build before 0.9.6): Played on a New 3DS. The sound was off until a setting was switched; the cause was not found, and the setting was removed for 0.9.6, so sound is always on. |
| The Legend of Zelda (Rev 1, USA) | Old: – · New: Starts<br>**New** (0.9.6): Reached the title screen with an imported battery save. Only the start was checked. |

## How many

| | Old 3DS | New 3DS |
|---|---:|---:|
| Perfect | 0 | 0 |
| Great | 0 | 0 |
| Playable | 0 | 0 |
| Not playable | 0 | 0 |
| Doesn't start | 0 | 0 |
| Starts | 0 | 2 |
| Starts (emulator only) | 0 | 0 |
| Reported, no rating | 0 | 0 |
| Not tested | 2 | 0 |
| **Games listed** | 2 | 2 |

<details>
<summary>How these were checked and how to read ratings</summary>

Two NES games have been started on a console, both on a New 3DS: The Legend of Zelda with 0.9.6 and
Super Mario Bros. with a build before 0.9.6. No NES game has been tried on an Old 3DS. BreadBox's NES support also
passed its checks on an Old 3DS and a New 3DS with test programs made for the purpose (a game with a battery save,
a scrolling game and one with a large cartridge): launch, pause, postcards, rewind, fast forward and battery
saves worked. Bundled cheats were not part of that check.

**Ratings** (the same five as the [Game report form](https://github.com/BreadChaser/BreadBox/issues/new/choose)):
Perfect (plays like the real thing), Great (small issues, fully playable),
Playable (noticeable problems, but you can finish it), Not playable (too slow or too broken),
Doesn't start. **Starts** means the game was only checked to start; it says nothing about how it plays.

- A star (\*) marks a result seen in an emulator on a PC, not on a console (a test build made a few days before 0.9.0).
- **Reported** is a player report with no rating; the note says what was reported.
- – means nobody has tried this game on that console. It is not a bad sign.
- Old 3DS and New 3DS are always separate. A result on one never counts for the other.
- A player report counts only for the console, version and region it names.
- Speed is given only where it was measured on a console; the Notes say with which version. 100% is full speed.
  It was measured in the scene named, not over the whole game. "A build before 0.9.6" is a test build made while preparing 0.9.6.
- **Not tested** in the feature tables means it is in the program but nobody has tried it on a console yet.
  **—** means it does not apply.

</details>

## Tell us what you find

Open an issue with your console, the system, the game, its region and `Logs/log.txt`
(see [CONTRIBUTING](../../CONTRIBUTING.md)). The **Game report** form is the quickest way.
A report counts for the console, version and region it names.
