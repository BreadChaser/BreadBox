# Known issues

Problems we already know about in BreadBox 0.9.6.1 (public beta).

[Back to the README](../README.md) · [Compatibility](compatibility.md) · [Performance](performance.md) · [FAQ](faq.md)

## Speed and picture

- Demanding games run below full speed on Old 3DS. See [Performance](performance.md).
- Real 3D (New 3DS) and some PlayStation picture effects have drawing bugs.
- Some PlayStation games show thin lines between pieces of the floor or walls.

## Games and files

- Game Boy Advance games that need a link cable, motion sensor or other extra cartridge hardware do not play. See the [GBA unsupported list](compatibility/game-boy-advance.md#not-supported).
- The 64 MB Game Boy Advance Video cartridges do not start.
- PlayStation cheats that change the game's own code, such as walking through walls, can do nothing.
- European PlayStation discs with LibCrypt copy protection need a matching `.sbi` file next to the disc image.
- In start-up checks, Gran Turismo hung with the built-in BIOS and Mega Man Legends 2 went black after the intro.

## Saves and controls

- The first time you start a game, BreadBox creates its save folder. On some SD cards (mostly Old 3DS) this can add about 10 seconds.
- Multi-disc PlayStation games that still use saves from an older version keep playing from those saves without Save Slots for now.
- Game Boy Advance (and other cartridge systems) start with no on-screen game buttons. See [Controls](controls.md) to add or move touch buttons and adjust bottom-screen dimming.

## Found something else?

[Open an issue](https://github.com/BreadChaser/BreadBox/issues/new/choose) and attach `3ds/BreadBox/Logs/log.txt` from your SD card if you can.
