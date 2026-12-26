<!-- Made from docs/compatibility/*.json by tools/compat_pages.py -->
# Compatibility

What works where, and how each game plays on your console. A game that is not listed has not been tried yet; tell us how yours runs (see [Tell us what you find](#tell-us-what-you-find)).

## What works where

The tables say what each system can do. Old 3DS and New 3DS are shown apart where they differ. A cell that says **Not tested** is in the program but has not been tried on a console.

### Files

| | PS1 | GBA | GB / GBC | NES |
|---|---|---|---|---|
| .cue and .bin disc images [1](#note-1) | Yes | No | No | No |
| .chd [2](#note-2) | Yes | No | No | No |
| .pbp | Not tested | No | No | No |
| .iso | Not tested | No | No | No |
| .img and .mdf [3](#note-3) | Not tested | No | No | No |
| .m3u playlists (several discs) [4](#note-4) | Not tested | No | No | No |
| .gba | No | Yes | No | No |
| .agb [5](#note-5) | No | No | No | No |
| .gb and .gbc | No | No | Yes | No |
| .nes | No | No | No | Yes |
| .zip [6](#note-6) | No | Yes | Not tested | Not tested |
| .7z [7](#note-7) | No | No | No | No |
| Large or unusual games [8](#note-8) | — | Over 32 MB: first 32 MB mapped | — | Over 16 MB: No |
| ROMs patched for flash carts [9](#note-9) | — | No | — | — |
| BIOS file [10](#note-10) | Optional | Optional | Not used | Not used |
| Your own box art (.png, .jpg, .jpeg, .bmp) [11](#note-11) | Yes | Yes | Not tested | Not tested |
| Custom spine and back pictures | Not tested | Not tested | Not tested | Not tested |
| Bundled cheat list [12](#note-12) | Yes | Yes | Yes | No |
| Your own cheat codes [13](#note-13) | Yes | Yes | Not tested | Not tested |
| Themes (the room, papers, fonts) | Yes | Yes | Yes | Yes |

### Saves

| | PS1 | GBA | GB / GBC | NES |
|---|---|---|---|---|
| Game saves | Memory cards | Battery file | Battery file | Battery file (games that have one) |
| Copy everything from PSX3D [14](#note-14) | Yes | — | — | — |
| Bring a save from another emulator [15](#note-15) | Not tested | Yes | Old: Not tested; New: Yes | Old: Not tested; New: Yes |
| Postcards (save states) | Yes | Yes | Yes | Yes |
| Save Slots (three playthroughs per game) [16](#note-16) | Yes | Yes | Old: Not tested; New: Yes | Old: Not tested; New: Yes |
| Continue | Yes | Yes | Not tested | Not tested |
| Earlier saves of a replaced slot | Old: Not tested; New: Yes | Old: Not tested; New: Yes | Old: Not tested; New: Yes | Old: Not tested; New: Yes |
| Quick Save, Quick Load and Undo | Not tested | Not tested | Not tested | Not tested |

### Playing

| | PS1 | GBA | GB / GBC | NES |
|---|---|---|---|---|
| Pause | Yes | Yes | Yes | Yes |
| Rewind [17](#note-17) | New only (off by default) | New only | Old: Yes (off by default); New: Yes | Old: Yes (off by default); New: Yes |
| Fast forward | Yes | Yes | Yes | Yes |
| 3D slider [18](#note-18) | New only (screen depth) | Yes | Old: Not tested; New: Yes | No |
| Screen sizes [19](#note-19) | Original, Stretch, Widescreen | Original, Fit, Stretch | Original, Fit, Stretch | Original, Fit, Stretch |
| Smoothing | Yes | Sharp or Smooth | Yes | Yes |
| Palettes [20](#note-20) | No | No | 12 palettes (Game Boy) | No |
| Color setting | No | Yes | No | No |
| LCD ghosting | No | Yes | No | No |
| FPS counter | Yes | Yes | Not tested | Yes |
| Audio boost [21](#note-21) | Not tested | Not tested | Not tested | Not tested |
| Change buttons | Yes | Yes | Yes | Yes |
| Turbo | Not tested | Not tested | Not tested | Not tested |
| On-screen touch buttons [22](#note-22) | Yes | Not tested | Not tested | Not tested |
| Circle Pad | Yes (D-pad or left stick) | Yes (D-pad) | Not tested | Not tested |
| C-Stick | New only (right stick) | Old: No; New: Not tested | Old: No; New: Not tested | Old: No; New: Not tested |
| ZL and ZR | New only (L2, R2) | Old: No; New: Not tested | Old: No; New: Not tested | Old: No; New: Not tested |
| Choose game or system settings from a game | Not tested | Not tested | Not tested | Not tested |
| Auto-dim bottom screen [23](#note-23) | Yes | Yes | Not tested | Not tested |

### System

| | PS1 | GBA | GB / GBC | NES |
|---|---|---|---|---|
| Runs on | Old and New | Old and New | Old and New | Old and New |
| HOME Menu shortcuts [24](#note-24) | Not tested | Not tested | Not tested | Not tested |
| Closing the lid [25](#note-25) | Not tested | Not tested | Not tested | Not tested |
| Link cable, Download Play, two players | No | No | No | No |
| Real-time clock games | — | Old: Not tested; New: Yes | Not tested | — |
| Sunlight sensor (Boktai) | — | Not tested | — | — |
| Gyro and tilt cartridges [26](#note-26) | — | No | — | — |
| Rumble [27](#note-27) | No | No | No | No |
| Infrared and Super Game Boy borders | — | — | No | — |
| Luma3DS [28](#note-28) | Needed for full speed | Needed for full speed | Needed | Needed |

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

## Games

- [PlayStation](compatibility/playstation.md): 69 games listed; 12 with a result from a console on Old 3DS, 4 on New 3DS.
- [Game Boy Advance](compatibility/game-boy-advance.md): 298 games listed; 14 with a result from a console on Old 3DS, 8 on New 3DS.
- [Game Boy and Game Boy Color](compatibility/game-boy.md): 11 games listed; 9 with a result from a console on Old 3DS, 11 on New 3DS.
- [NES](compatibility/nes.md): 2 games listed; 0 with a result from a console on Old 3DS, 2 on New 3DS.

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

## Known problems

- Demanding PlayStation games run below full speed on an Old 3DS. See [Performance](performance.md).
- Real 3D (New 3DS) and some PlayStation picture effects have drawing problems.
- European PlayStation discs with LibCrypt protection need a matching `.sbi` file next to the disc image.
- Game Boy Advance: see the [list of known problems and unsupported hardware](compatibility/game-boy-advance.md#not-supported).

## Tell us what you find

Open an issue with your console, the system, the game, its region and `Logs/log.txt`
(see [CONTRIBUTING](../CONTRIBUTING.md)). The **Game report** form is the quickest way.
A report counts for the console, version and region it names.
