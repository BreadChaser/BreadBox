<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/logo-dark.png">
    <img src="docs/images/logo-light.png" alt="BreadBox" width="220">
  </picture>
</p>

<p align="center">
  PlayStation, GBA, Game Boy and NES on your 3DS, from a little 3D room.
</p>

<p align="center">
  <img src="docs/images/hero-room.png" alt="BreadBox 3D room menu with a wooden bookcase, CRT TV, oscilloscope and coffee table, captured on a real 3DS" width="760">
</p>

## Install

Scan this QR code in **FBI → Remote Install → Scan QR Code**, or download **[BreadBox.cia](https://github.com/BreadChaser/BreadBox/releases/latest/download/BreadBox.cia)**. Put your games in `sdmc:/roms/` and open BreadBox. It finds your games, grabs box art and updates over Wi-Fi.

<p align="center">
  <img src="docs/qr-install.png" width="168" alt="QR code to install BreadBox.cia with FBI">
</p>

Works on Old and New 3DS/2DS with [Luma3DS](https://github.com/LumaTeam/Luma3DS) and your own games ([file formats](docs/getting-started.md)). No BIOS needed. A `.3dsx` is on the [release page](https://github.com/BreadChaser/BreadBox/releases/latest), and [PSX3D](docs/moving-from-psx3d.md) saves copy over without touching the originals.

## Four systems, one app

<p align="center">
  <img src="docs/images/systems-play.png" alt="Spyro 2 running on PlayStation on an Old 3DS next to Super Mario Bros. 3 running on NES" width="760">
</p>

PlayStation (drawn on the 3DS GPU with tuned per-game settings), Game Boy Advance, Game Boy / Color and NES all share one menu and control setup. Real-time clocks for games like Pokémon, cheats, button remapping and fast forward are built in, plus 3D for Game Boy, GBA and, on New 3DS, PlayStation.

## A room with real shelves

<p align="center">
  <img src="docs/images/room-shelf.png" alt="NES box spines on the wooden bookcase next to a 3D Crash Team Racing PlayStation box" width="760">
</p>

Walk to the bookcase to pull a game off the shelf and spin its 3D box, or to the TV to jump right back in. Box art downloads on its own, and any game can go straight onto your 3DS HOME Menu.

## Keeps your place

<p align="center">
  <img src="docs/images/saves-notebook.png" alt="Notebook game card with three Save Slots, Continue and Play from postcard next to the Pause menu" width="760">
</p>

Continue saves on quit and every few minutes while you play, and tells you if the save on quit fails. Each game gets three Save Slots, twelve Postcards (save states), rewind on supported models, automatic backups and Undo. Import saves from emulators like mGBA or 3DS Virtual Console without touching the original file.

## Make it yours

<p align="center">
  <img src="docs/images/make-it-yours.png" alt="Room oscilloscope next to the Customize notebook page with theme, paper, button style, icon options and drawing pencil" width="760">
</p>

Head to the oscilloscope to swap themes, notebook papers, fonts, button styles and icons. Tap the pencil in any page corner to draw on it.

## How it runs

<a id="known-issues"></a>

<p>
  <a href="https://github.com/BreadChaser/BreadBox/releases/latest"><img src="https://raw.githubusercontent.com/BreadChaser/BreadBox/badges/release.svg" alt="Latest release"></a>
  <a href="https://github.com/BreadChaser/BreadBox/releases"><img src="https://raw.githubusercontent.com/BreadChaser/BreadBox/badges/downloads.svg" alt="Downloads"></a>
</p>

BreadBox 0.9.6.1 is a public beta; every picture above is from a real 3DS. On Old 3DS (measured in 0.9.0), scenes hit 100% in Symphony of the Night, Final Fantasy VII, Kirby: Nightmare in Dream Land and Mario Kart: Super Circuit (Auto frameskip on PlayStation), while heavy games like Gran Turismo 2 (64%) and GBA Doom (60%) run slower. New 3DS adds PS1/GBA rewind and PS1 3D, though Real 3D and some PS1 effects have drawing bugs. See [performance](docs/performance.md), [compatibility](docs/compatibility.md) and [known issues](docs/known-issues.md).

Next up: Nintendo 64 (New 3DS only), local wireless play together, more tuned games and motion-sensor cartridges.

## Guides

[Getting started & files](docs/getting-started.md) · [Controls](docs/controls.md) · [Settings](docs/settings-guide.md) · [Themes](docs/theming.md) · [Moving from PSX3D](docs/moving-from-psx3d.md)

[Performance](docs/performance.md) · [Compatibility](docs/compatibility.md) · [Known issues](docs/known-issues.md) · [FAQ & roadmap](docs/faq.md) · [Building](docs/building.md) · [Report a problem](https://github.com/BreadChaser/BreadBox/issues/new/choose)

## Credits and license

By BreadChaser, built on [PCSX-ReARMed](https://github.com/libretro/pcsx_rearmed) (notaz, Exophase, libretro; based on PCSX, PCSX-Reloaded and P.E.Op.S.; PCSX-ReARMed 3DS port authors), [gpSP](https://github.com/libretro/gpsp) (Exophase, libretro; open GBA BIOS by Normmatt and VBA/VBA-M), [Gambatte](https://github.com/libretro/gambatte-libretro) (Sindre Aamås, libretro) and [QuickNES](https://github.com/libretro/QuickNES_Core) (Shay Green, libretro), with devkitPro, [DSP1](https://github.com/zoogie/DSP1) by zoogie, room hands "Hand (low poly)" by scribbletoad ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)), menu sounds by Joseph Sardin, Kenney and OwlishMedia (CC0) and icons by [Dreamstale](https://www.flaticon.com/authors/dreamstale) via [Flaticon](https://www.flaticon.com) (Flaticon license, not GPL; [art, fonts and cheats](tools/art/CREDITS.md)). Cores live in `core/`, `systems/gb/core/` and `systems/nes/core/`; Game Boy Advance has its own emulator and renderer in `gba-core/`.

Full list in [CREDITS](CREDITS). Licensed under [GPL-2.0-or-later](LICENSE); keep LICENSE, CREDITS and core notices when sharing sources or binaries. Not affiliated with Sony, Nintendo or libretro.
