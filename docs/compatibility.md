<!-- Made from docs/compatibility/*.json by tools/compat_pages.py -->
# Compatibility

What works on each system, and which games have been tried on real consoles (if yours is not listed, [tell us how it runs](#tell-us-what-you-find)).

[Back to the README](../README.md) · [Performance](performance.md) · [Known issues](known-issues.md)

## Games by system

- [PlayStation](compatibility/playstation.md): 69 games listed; 12 with a result from a console on Old 3DS, 4 on New 3DS.
- [Game Boy Advance](compatibility/game-boy-advance.md): 298 games listed; 14 with a result from a console on Old 3DS, 8 on New 3DS.
- [Game Boy and Game Boy Color](compatibility/game-boy.md): 11 games listed; 9 with a result from a console on Old 3DS, 11 on New 3DS.
- [NES](compatibility/nes.md): 2 games listed; 0 with a result from a console on Old 3DS, 2 on New 3DS.

## What works where

Old 3DS and New 3DS are shown apart where they differ. **Not tested** means it is in the app but has not been tried on a console.

### Files

| Feature | Support |
|---|---|
| .cue and .bin disc images [1](#note-1) | PS1: Yes |
| .chd [2](#note-2) | PS1: Yes |
| .pbp | PS1: Not tested |
| .iso | PS1: Not tested |
| .img and .mdf [3](#note-3) | PS1: Not tested |
| .m3u playlists (several discs) [4](#note-4) | PS1: Not tested |
| .gba | GBA: Yes |
| .agb [5](#note-5) | No (all four) |
| .gb and .gbc | GB: Yes |
| .nes | NES: Yes |
| .zip [6](#note-6) | GBA: Yes; GB, NES: Not tested |
| .7z [7](#note-7) | No (all four) |
| Large or unusual games [8](#note-8) | GBA: Over 32 MB: first 32 MB mapped; NES: Over 16 MB: No |
| ROMs patched for flash carts [9](#note-9) | GBA: No |
| BIOS file [10](#note-10) | PS1, GBA: Optional; GB, NES: Not used |
| Your own box art (.png, .jpg, .jpeg, .bmp) [11](#note-11) | PS1, GBA: Yes; GB, NES: Not tested |
| Custom spine and back pictures | Not tested (all four) |
| Bundled cheat list [12](#note-12) | PS1, GBA, GB: Yes; NES: No |
| Your own cheat codes [13](#note-13) | PS1, GBA: Yes; GB, NES: Not tested |
| Themes (the room, papers, fonts) | Yes (all four) |

### Saves

| Feature | Support |
|---|---|
| Game saves | PS1: Memory cards; GBA, GB: Battery file; NES: Battery file (games that have one) |
| Copy everything from PSX3D [14](#note-14) | PS1: Yes |
| Bring a save from another emulator [15](#note-15) | PS1: Not tested; GBA: Yes; GB, NES: Old: Not tested; New: Yes |
| Postcards (save states) | Yes (all four) |
| Save Slots (three playthroughs per game) [16](#note-16) | PS1, GBA: Yes; GB, NES: Old: Not tested; New: Yes |
| Continue | PS1, GBA: Yes; GB, NES: Not tested |
| Earlier saves of a replaced slot | Old: Not tested; New: Yes (all four) |
| Quick Save, Quick Load and Undo | Not tested (all four) |

### Playing

| Feature | Support |
|---|---|
| Pause | Yes (all four) |
| Rewind [17](#note-17) | PS1: New only (off by default); GBA: New only; GB, NES: Old: Yes (off by default); New: Yes |
| Fast forward | Yes (all four) |
| 3D slider [18](#note-18) | PS1: New only (screen depth); GBA: Yes; GB: Old: Not tested; New: Yes; NES: No |
| Screen sizes [19](#note-19) | PS1: Original, Stretch, Widescreen; GBA, GB, NES: Original, Fit, Stretch |
| Smoothing | PS1, GB, NES: Yes; GBA: Sharp or Smooth |
| Palettes [20](#note-20) | PS1, GBA, NES: No; GB: 12 palettes (Game Boy) |
| Color setting | PS1, GB, NES: No; GBA: Yes |
| LCD ghosting | PS1, GB, NES: No; GBA: Yes |
| FPS counter | PS1, GBA, NES: Yes; GB: Not tested |
| Audio boost [21](#note-21) | Not tested (all four) |
| Change buttons | Yes (all four) |
| Turbo | Not tested (all four) |
| On-screen touch buttons [22](#note-22) | PS1: Yes; GBA, GB, NES: Not tested |
| Circle Pad | PS1: Yes (D-pad or left stick); GBA: Yes (D-pad); GB, NES: Not tested |
| C-Stick | PS1: New only (right stick); GBA, GB, NES: Old: No; New: Not tested |
| ZL and ZR | PS1: New only (L2, R2); GBA, GB, NES: Old: No; New: Not tested |
| Choose game or system settings from a game | Not tested (all four) |
| Auto-dim bottom screen [23](#note-23) | PS1, GBA: Yes; GB, NES: Not tested |

### System

| Feature | Support |
|---|---|
| Runs on | Old and New (all four) |
| HOME Menu shortcuts [24](#note-24) | Not tested (all four) |
| Closing the lid [25](#note-25) | Not tested (all four) |
| Link cable, Download Play, two players | No (all four) |
| Real-time clock games | GBA: Old: Not tested; New: Yes; GB: Not tested |
| Sunlight sensor (Boktai) | GBA: Not tested |
| Gyro and tilt cartridges [26](#note-26) | GBA: No |
| Rumble [27](#note-27) | No (all four) |
| Infrared and Super Game Boy borders | GB: No |
| Luma3DS [28](#note-28) | PS1, GBA: Needed for full speed; GB, NES: Needed |

## All games together

| | Old 3DS | New 3DS |
|---|---:|---:|
| Perfect | 0 | 0 |
| Great | 0 | 0 |
| Playable | 1 | 2 |
| Not playable | 3 | 1 |
| Doesn't start | 3 | 0 |
| Starts | 34 | 22 |
| Starts (emulator only) | 277 | 0 |
| Reported, no rating | 1 | 1 |
| Not tested | 61 | 354 |
| **Games listed** | 380 | 380 |

51 of these were checked only on a PC. They have no result for either console.

<details>
<summary>How to read the ratings</summary>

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

## Table notes

<a id="note-1"></a>**1.** Keep each .cue file next to the track files it names.

<a id="note-2"></a>**2.** A .chd file saves space on the SD card. On a New 3DS, decoding it in the background waits for drawing; some scenes can still pause. A .cue with .bin tracks avoids the decoding.

<a id="note-3"></a>**3.** Only raw, single-track images were checked, on a PC. Other layouts are not tested.

<a id="note-4"></a>**4.** A .m3u file lists the discs of one game. Switching discs in .pbp and .m3u files is not tested.

<a id="note-5"></a>**5.** The scanner looks at .agb files but the game is not added to the Collection or started. Rename the file to .gba.

<a id="note-6"></a>**6.** Exactly one game inside. A zipped Game Boy Advance game is unpacked when you play it, so leave about 32 MB free on the SD card. Encrypted zips are refused.

<a id="note-7"></a>**7.** Game Boy Advance shows "Encrypted ZIPs and .7z archives are not supported." Unpack the archive first.

<a id="note-8"></a>**8.** Game Boy Advance games over 32 MB start with their first 32 MB mapped, as mGBA does. The 64 MB Game Boy Advance Video cartridges do not start. A NES file over 16 MB, a Dendy-region file or a file with odd bank sizes is not accepted.

<a id="note-9"></a>**9.** ROMs patched for flash carts (for example SuperCard) are not shown in the Collection. Use the original dump.

<a id="note-10"></a>**10.** Not needed. PlayStation and Game Boy Advance have built-in BIOS files. To use your own, put it in sdmc:/3ds/BreadBox/bios/ (or bios/ps1/ or bios/gba/). PlayStation names: scph5500.bin, scph5501.bin, scph5502.bin, scph1001.bin, scph7001.bin, scph101.bin, psxonpsp660.bin. Game Boy Advance: gba_bios.bin. In the system folders any file name works.

<a id="note-11"></a>**11.** Name the picture like the game file. Put it next to the game, in a covers/ folder next to the game, or in sdmc:/3ds/BreadBox/covers/<system>/. PNG up to 4096 pixels; JPG and BMP up to 2048 pixels and 8 MB. PNG wins when several exist.

<a id="note-12"></a>**12.** The Game Boy Advance and Game Boy lists are matched by the checksum of the whole file, so a modified ROM gets no list. NES has no bundled list.

<a id="note-13"></a>**13.** Codes you add in the cheat menu are kept in a .cht file for that game. Game Boy Advance and Game Boy take GameShark and Game Genie codes of the types the emulators can run; NES takes Game Genie codes and raw memory codes.

<a id="note-14"></a>**14.** On the first start BreadBox copies memory cards, postcards, per-game settings, cheats, BIOS files and play history from PSX3D. PSX3D is not changed.

<a id="note-15"></a>**15.** PlayStation: whole 128 KB cards, GME, VGS and VMP. Game Boy Advance: raw SRAM and Flash, 512-byte and 8 KB EEPROM, mGBA saves with a clock, VBA Next .srm files and 3DS Virtual Console AGBSAVE files. Game Boy: raw battery saves, including MBC2 and MBC3 with a clock footer. NES: raw 8 KB saves. Save states and clock files do not work. Tried on a real console: Game Boy Advance (Old and New 3DS), Game Boy and NES (New 3DS). PlayStation import failed twice on a New 3DS in the 0.9.6 round (a never-played game was refused, and Slot 1 Replace broke the next start); both are fixed in the code and checked by host tests, but not tried again on a console.

<a id="note-16"></a>**16.** PlayStation games with several discs that still use saves from an older version keep playing from those saves, without Save Slots, for now.

<a id="note-17"></a>**17.** Needs free memory; the setting shows "Unavailable" when it runs out. Old 3DS keeps a smaller history on Game Boy (1 MB) and NES (0.5 MB). Off by default except on New 3DS for Game Boy Advance, Game Boy and NES.

<a id="note-18"></a>**18.** Needs a 3DS with the 3D screen (not a 2DS). Game Boy, Game Boy Color and Game Boy Advance show layered depth. PlayStation shows screen depth; Real 3D is experimental and has drawing problems.

<a id="note-19"></a>**19.** Original, Fit and Stretch. PlayStation Widescreen is only offered for games that have a widescreen fix, and can slow a game on Old 3DS.

<a id="note-20"></a>**20.** The Game Boy palettes are for original Game Boy games; Game Boy Color games use their own colors.

<a id="note-21"></a>**21.** One setting for all systems under Settings.

<a id="note-22"></a>**22.** PlayStation shows L2, R2 and a right stick on the touch screen of an Old 3DS. The other systems start with an empty pad that you fill in under Button mappings.

<a id="note-23"></a>**23.** After 15 seconds without touch the bottom screen fades and its backlight goes off (the 2DS only fades); a touch or the Pause button wakes it. Checked on both models for PlayStation and Game Boy Advance. In the newest code the setting is Auto by default (off for PlayStation, on for all other systems); that default was not tried on a console.

<a id="note-24"></a>**24.** Pictures of the shortcut screen were checked on a New 3DS for PlayStation and Game Boy Advance. Starting a game from its shortcut has not been written down as tested yet.

<a id="note-25"></a>**25.** BreadBox has code that protects saves and pauses play when the 3DS sleeps. Closing the lid was not tried on each system.

<a id="note-26"></a>**26.** WarioWare: Twisted! starts, but its minigames need the gyro.

<a id="note-27"></a>**27.** The 3DS has no rumble motor.

<a id="note-28"></a>**28.** Without Luma3DS, PlayStation and Game Boy Advance run in a slow mode. Game Boy and NES do not start.

## Known problems

- Demanding PlayStation games run below full speed on an Old 3DS. See [Performance](performance.md).
- Real 3D (New 3DS) and some PlayStation picture effects have drawing problems.
- European PlayStation discs with LibCrypt protection need a matching `.sbi` file next to the disc image.
- Game Boy Advance: see the [list of known problems and unsupported hardware](compatibility/game-boy-advance.md#not-supported).

## Tell us what you find

Open an issue with your console, the system, the game, its region and `Logs/log.txt`
(see [CONTRIBUTING](../CONTRIBUTING.md)). The **Game report** form is the quickest way.
A report counts for the console, version and region it names.
