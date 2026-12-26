<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/header-dark.png">
    <img src="docs/images/header-light.png" alt="BreadBox" width="560">
  </picture>
</p>

<p align="center"><b>A multi-system emulator for Nintendo 3DS: PlayStation, Game Boy Advance, Game Boy / Color and NES.</b></p>

<p align="center">
  <a href="https://github.com/BreadChaser/BreadBox/releases/latest"><img src="https://raw.githubusercontent.com/BreadChaser/BreadBox/badges/release.svg" alt="Latest release"></a>
  <a href="https://github.com/BreadChaser/BreadBox/releases"><img src="https://raw.githubusercontent.com/BreadChaser/BreadBox/badges/downloads.svg" alt="Downloads"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--2.0--or--later-blue" alt="GPL-2.0-or-later"></a>
  <img src="https://img.shields.io/badge/platform-Nintendo%203DS-e60012" alt="Nintendo 3DS">
</p>

<p align="center">
  <a href="#install">Install</a> ·
  <a href="docs/getting-started.md">Guide</a> ·
  <a href="#controls">Controls</a> ·
  <a href="#performance">Performance</a> ·
  <a href="#faq">FAQ</a> ·
  <a href="https://github.com/BreadChaser/BreadBox/issues/new/choose">Report a problem</a>
</p>

<table>
  <tr>
    <td align="center"><img src="docs/screenshots/room-day.png" width="180" alt="The room with the Continue card for Kirby on the touch screen"><br><sub>The room</sub></td>
    <td align="center"><img src="docs/screenshots/shelf-nes.png" width="180" alt="The NES shelf with box spines and game list"><br><sub>NES shelf</sub></td>
    <td align="center"><img src="docs/screenshots/game-card.png" width="180" alt="The CTR game card showing its 3D box, save slots, Play from postcard and Home Menu shortcut"><br><sub>Game card &amp; 3D box</sub></td>
    <td align="center"><img src="docs/screenshots/customize.png" width="180" alt="Customize settings over the oscilloscope with theme, paper, button style and icon options"><br><sub>Themes, papers &amp; fonts</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/screenshots/ps1-old-3ds.png" width="180" alt="Spyro 2: Ripto's Rage! on an Old 3DS with L2, R2, L3, R3 and the touch right stick"><br><sub>Spyro 2 on Old 3DS</sub></td>
    <td align="center"><img src="docs/screenshots/nes-mario3.png" width="180" alt="Super Mario Bros. 3 World 1 map on NES"><br><sub>Super Mario Bros. 3 on NES</sub></td>
    <td align="center"><img src="docs/screenshots/controls.png" width="180" alt="The Controls diagram showing button assignments on a 3DS drawing"><br><sub>Controls diagram</sub></td>
    <td align="center"><img src="docs/screenshots/pause.png" width="180" alt="The Pause menu over CTR with postcard and cheat options"><br><sub>Pause &amp; postcards</sub></td>
  </tr>
</table>

BreadBox plays PlayStation, Game Boy Advance, Game Boy / Color and NES games on the
Nintendo 3DS. Its main menu is a small 3D room: walk to the bookcase for your games,
to the TV to pick up where you left off, or to the oscilloscope for Settings. It finds
games on the SD card, needs no BIOS files, and checks for updates over Wi-Fi. BreadBox
is the successor to [PSX3D](https://github.com/BreadChaser/PSX3D) and can copy its saves
on first start.

All screenshots were taken on real consoles.

> [!NOTE]
> BreadBox 0.9.6.1 is a public beta. Speed and compatibility vary by game.
> Demanding PlayStation games run slower on Old 3DS; some games have drawing problems.
> See [Performance](#performance) and [Known issues](#known-issues).

## Features

**Four systems in one app**
- PlayStation, drawn by the 3DS graphics chip, with tuned settings for specific games
- Game Boy Advance, with battery saves, real-time clocks and a sunlight setting for Boktai
- Game Boy and Game Boy Color, with battery saves, real-time clocks and 12 palettes
- NES games, with battery saves for supported games
- No BIOS files needed: PlayStation and Game Boy Advance have built-in BIOS files; choose an added BIOS in Settings
- Fast forward and rewind shortcuts for supported systems and models
- 3D: layered depth for Game Boy, Game Boy Color and Game Boy Advance; screen depth and experimental Real 3D for PlayStation on New 3DS
- Widescreen fixes for some PlayStation games
- Cheats for all four systems
- Change buttons for each game, add Turbo, and put Quick Save and Quick Load on a button or a hotkey
- Settings for one game or for a whole system: a switch at the top of the page chooses which
- Optional FPS and game speed counter while you play, and an Audio boost for quiet games
- Add any game to the 3DS HOME Menu as a shortcut with its own 3D box, art, spine and sound

**A room instead of a menu**
- The room is the main menu, with themes, papers, fonts, button styles and icon packs under **Settings → Customize**
- Your Collection is a bookcase with one shelf per system; take a game out to see its box
- Search your Collection; Chinese and Japanese game names
- Box art downloads when BreadBox finds a match, or choose the front, spine and back yourself
- Setup checks your SD card on first start, and a short welcome tour shows you around

**Keeps your progress safe**
- **Continue** saves your place when you quit and every few minutes while you play. BreadBox tells you when a save on quit fails
- Three Save Slots per game and **Play from postcard** right on the game card
- Twelve postcards per game for save states
- Use Undo to bring back a deleted postcard
- Earlier saves restores old copies and removed slots
- Backups on the Load board list older Auto-saves and Game saves; putting back a Game save asks first and keeps a copy of what you had
- Import a save from another emulator even before playing a game, keeping the original file; BreadBox scans common 3DS save folders and `/3ds/BreadBox/Saves/Import`, or lets you browse your SD card

**And more**
- Updates over Wi-Fi: Ask first, Automatic or Off
- Copies your memory cards, postcards, settings, cheats and BIOS files from PSX3D
- Share BreadBox with a friend: the coffee table shows a QR code for FBI
- Tap the pencil in a page's corner to draw on it

## Install

**You need** a 3DS or 2DS with [Luma3DS](https://github.com/LumaTeam/Luma3DS)
custom firmware, and your own game files.

1. For the public release, open **FBI → Remote Install → Scan QR Code** and scan this code:

   <img src="docs/qr-install.png" width="180" alt="QR code for the public BreadBox.cia release">

   Or download [**BreadBox.cia**](https://github.com/BreadChaser/BreadBox/releases/latest/download/BreadBox.cia)
   and install it with FBI.
2. Copy your games to a folder on the SD card, for example `sdmc:/roms/`.
3. Start **BreadBox** from the HOME Menu. Setup looks for games on your SD card. You can choose a different games folder during the welcome tour.

BreadBox checks for updates over Wi-Fi. A `.3dsx` for the Homebrew Launcher is on the
[public release page](https://github.com/BreadChaser/BreadBox/releases/latest); it cannot
install updates itself.

**Coming from PSX3D?** Install BreadBox next to it; it can copy your saves on first start. See [Moving from PSX3D](docs/moving-from-psx3d.md).

## Getting started

Put your games under one folder on the SD card, such as `sdmc:/roms/`.
Subfolders and mixed systems are fine. BreadBox checks for new games and downloads
box art when it finds a match.

| System | Files |
|---|---|
| PlayStation | `.cue/.bin`, `.chd`, `.pbp`, `.img`, `.mdf`, `.m3u` |
| Game Boy Advance | `.gba`, or a `.zip` with one game inside |
| Game Boy / Game Boy Color | `.gb`, `.gbc`, or a `.zip` with one `.gb` or `.gbc` game inside |
| NES | `.nes`, or a `.zip` with one `.nes` game inside |

`.iso` images are untested. The `.img` and `.mdf` checks cover raw, single-track
images; other layouts are untested. Switching discs in `.pbp` and `.m3u` files is
untested.

No BIOS files are needed. Back up the whole `sdmc:/3ds/BreadBox/` folder before updating.

More in the guides: [games, BIOS, box art and your files](docs/getting-started.md) ·
[moving from PSX3D](docs/moving-from-psx3d.md) ·
[updates](docs/getting-started.md#updates)

## Controls

| Where | Button | Action |
|---|---|---|
| Room | D-pad / A / B | Walk / open / back |
| Room Collection | A / B | Open a shelf, take out a game, play / back |
| Room Collection | L / R | Turn the box while holding it |
| Room Collection | Y / X | Favorite / sort (hold Y on the bookcase to scan) |
| Simple / PSX3D | A / X / B | Play / game Options / back |
| PlayStation | A / B / X / Y | Circle / Cross / Triangle / Square |
| PlayStation | L / R / ZL / ZR | L1 / R1 / L2 / R2 |
| PlayStation | Circle Pad / C-Stick | D-pad or left stick / right stick |
| PlayStation | Pause button on the touch screen | Pause menu |
| Game Boy Advance | A / B / L / R / START / SELECT | The same buttons |
| Game Boy Advance | D-pad or Circle Pad | D-pad |
| Game Boy Advance | X, or Pause on the touch play bar | Pause menu |
| Supported games | SELECT + R | Fast forward on / off |
| Supported games | Hold SELECT + L | Rewind when available |

Open **Pause → Controls** for this game or **Settings → Systems → [system] → Button mappings**
for a whole system. The drawing shows what each button does. Select a button and press **A**
to choose an action from the list beside it. For game buttons, press **Y** or tap the **Turbo**
checkbox at the bottom of the list. Back on the drawing, **Y** resets buttons and touch
controls and **L** opens Hotkeys. Hold a Quick Save or Quick Load button for half a second.

On every system, press **Y** in Pause to open Load. If you choose **Restart game**, you can
use **Undo** in Pause to return to where you were.

The fast forward and rewind shortcuts are in **Settings → Customize**. Old 3DS shows virtual L2
and R2 buttons and a right stick on the PlayStation touch screen. On an awake touch
screen, taps use the control below them; the first touch after dimming wakes the screen.

## Performance

Selected Old 3DS scene measurements from BreadBox 0.9.0. PlayStation uses Auto
frameskip; Game Boy Advance figures are from the listed scenes. 100% is full speed.

| PlayStation | Speed | | Game Boy Advance | Speed |
|---|---:|---|---|---:|
| Symphony of the Night | 100% | | Kirby: Nightmare in Dream Land | 100% |
| Final Fantasy VII | 100% | | Pokémon Emerald | 100% |
| Crash Bandicoot 2 | 99% | | Mario Kart: Super Circuit | 100% |
| Tekken 3 | 98% | | Golden Sun | 92% |
| Crash Team Racing | 96% | | Mario Golf: Advance Tour | 80% |
| Gran Turismo 2 | 64% | | Doom | 60% |

Every measured game, the scenes and the method: [docs/performance.md](docs/performance.md).

## Known issues

- Demanding games run below full speed on the Old 3DS.
- Real 3D (New 3DS) and some PlayStation picture effects have drawing problems.
- A few Game Boy Advance games don't play: games that need the link cable, a
  motion sensor or other extra cartridge hardware. See the [compatibility list](docs/compatibility/game-boy-advance.md#not-supported).
- The 64 MB Game Boy Advance Video cartridges do not start.
- The first time you start a game, BreadBox creates its save folder, which can add about ten seconds on some SD cards, mostly on Old 3DS.
- Multi-disc PlayStation games that still use saves from an older version keep playing from those saves without Save Slots for now.
- Game Boy Advance has no on-screen game buttons. Choose **Settings > Customize > Touch buttons** to move the menu and play controls together.
  **Auto-dim bottom** fades to black after 15 seconds without touch and turns off the bottom backlight except on the original 2DS. Tap once to wake it.
- European PlayStation discs with LibCrypt protection need a matching `.sbi`
  file next to the disc image.
- In start-up checks, Gran Turismo hung with the built-in BIOS; Mega Man Legends 2
  went black after the intro.

Found something else? [Open an issue](https://github.com/BreadChaser/BreadBox/issues/new/choose)
and attach `log.txt` if you can.

## Planned features

- **Nintendo 64.** The next system for BreadBox. Early work has started; it
  will run on the New 3DS only.
- **Play together.** Play with a friend's 3DS over local wireless. The cushions
  in the room are already waiting for it.
- **More tuned games.** Recommended settings for more PlayStation and Game Boy
  Advance games, on both the Old and the New 3DS.
- **Motion sensor games.** Support for cartridges with a motion sensor, such as
  the gyro sensor in WarioWare: Twisted!.

## FAQ

**Old 3DS or New 3DS?**
Both are supported. New 3DS adds PlayStation and GBA rewind and PlayStation 3D. Game Boy, Game Boy Color and NES have rewind on both models (off by default on Old 3DS).
Speed depends on the game and scene; see [Performance](#performance).

**Do I need a BIOS?**
No. PlayStation and Game Boy Advance have built-in BIOS files. You can choose an added BIOS in Settings.

**Can I keep PSX3D?**
Yes. BreadBox is a separate app with its own folder. It copies PSX3D's saves
once and never changes them.

**Why is it slow in Azahar or without Luma3DS?**
BreadBox's fast mode needs Luma3DS on a real 3DS.

**Can I turn off automatic updates?**
Yes: **Settings → Updates → Off**. You can still use **Check now**.

## Building from source

You need devkitPro (devkitARM, libctru, citro2d, citro3d), makerom and
bannertool, at the versions pinned in the repository. Full steps are in
[docs/building.md](docs/building.md).

```bash
git clone https://github.com/BreadChaser/BreadBox.git
cd BreadBox
make            # build/3ds/BreadBox.3dsx
make release    # installable CIA (needs bannertool and a fixed makerom)
make host-tests
```

Developer documentation is indexed in [docs/dev/](docs/dev/README.md).

## Credits and license

- **BreadChaser**: BreadBox and PSX3D
- [PCSX-ReARMed](https://github.com/libretro/pcsx_rearmed): notaz, Exophase and
  libretro contributors; based on PCSX, PCSX-Reloaded and P.E.Op.S.
- [gpSP](https://github.com/libretro/gpsp): Exophase and the libretro gpSP
  contributors; open GBA BIOS by Normmatt and the VBA/VBA-M team
- [Gambatte](https://github.com/libretro/gambatte-libretro): Sindre Aamås and
  the libretro contributors
- [QuickNES](https://github.com/libretro/QuickNES_Core): Shay Green and the
  libretro contributors
- The PCSX-ReARMed 3DS port authors; devkitPro (libctru, citro2d, citro3d);
  [DSP1](https://github.com/zoogie/DSP1) by zoogie
- Room hands: "Hand (low poly)" by scribbletoad (CC BY 4.0); menu sounds by
  Joseph Sardin, Kenney and OwlishMedia (CC0)
- Icons by [Dreamstale](https://www.flaticon.com/authors/dreamstale) from
  [Flaticon](https://www.flaticon.com) (Flaticon license, not GPL);
  [artwork, fonts and cheat sources](tools/art/CREDITS.md)

The full list is in [CREDITS](CREDITS). The PlayStation emulator lives in
`core/`, Game Boy Advance has its own emulator and renderer in `gba-core/`,
the Game Boy / Color emulator is in `systems/gb/core/`, and the NES emulator
is in `systems/nes/core/`.

BreadBox is licensed under the [GPL-2.0-or-later](LICENSE). Keep LICENSE,
CREDITS and the core and dependency notices when you share sources or binaries.
It is not affiliated with Sony, Nintendo or libretro.
