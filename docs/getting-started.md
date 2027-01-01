# Getting started

Put your games on the SD card, open BreadBox, and start playing.

[Back to the README](../README.md) · [Install](../README.md#install) · [Controls](controls.md) · [Settings](settings-guide.md)

## Put your games on the SD card

Copy your games into a folder called `roms` on your SD card (shown as `sdmc:/roms/` on the 3DS). Subfolders and mixed systems in the same folder are fine.

| System | Game files |
|---|---|
| PlayStation | `.cue/.bin`, `.chd`, `.pbp`, `.img`, `.mdf`, `.m3u` |
| Game Boy Advance | `.gba`, or `.zip` with one game inside |
| Game Boy / Color | `.gb`, `.gbc`, or `.zip` with one game inside |
| NES | `.nes`, or `.zip` with one game inside |

No extra system files (BIOS) are needed for any system.

<details>
<summary>Extra file notes and size limits</summary>

- Keep each `.cue` file next to the track files it names.
- PlayStation `.chd` files save SD space and work as-is. On New 3DS, background decoding yields to rendering, though some scenes can still pause; `.bin`/`.cue` avoids decoding work.
- `.iso` images are untested. `.img` and `.mdf` checks cover raw single-track images only. Switching discs in `.pbp` and `.m3u` files is untested.
- Extract `.7z` archives first, and rename `.agb` files to `.gba`.
- A zipped Game Boy Advance game unpacks when you play it, so leave about 32 MB free on your SD card. Games over 32 MB map their first 32 MB (as mGBA does). The 64 MB Game Boy Advance Video cartridges do not start.

</details>

## First start and finding games

<p align="center">
  <img src="images/room-continue.png" width="420" alt="BreadBox home notebook page showing Continue for Kirby, Collection, Share and Settings">
</p>

On your first start, Setup scans common SD card folders for games and a short welcome tour shows you around. To pick another folder later, open Settings → Collection → Games folder.

After that, your Collection opens right away while BreadBox checks for new, renamed or removed games in the background. Hold Y at the bookcase to scan immediately.

- Search: with 50 or more games, move up to Search and press A. Type words from the title or file name in any order (Chinese and Japanese names work too). Use L and R to page across systems, A to open a game card, or B to step back.
- Cancel loading: press B while Cancel is shown on the loading card to stop starting a game.
- HOME Menu shortcuts: from any game card, add that game to the 3DS HOME Menu with its own 3D box, art, spine and sound.
- Share with a friend: walk to the coffee table in the room to show a QR code they can scan in FBI.

## Box art

<p align="center">
  <img src="images/room-shelf.png" width="680" alt="NES game spines on the bookcase next to a 3D Crash Team Racing PlayStation box">
</p>

BreadBox downloads box art on its own when it matches a game by name, disc serial or cartridge code. In the room, press L or R while holding a game to turn its 3D box.

To use your own art (for ROM hacks or multi-game discs), press X on a game card, open Box art, and pick Front, Spine or Back. Choose Browse SD card to pick any image, or place matching files beside your games. Keep custom image files in place; BreadBox remembers their path and falls back to Automatic if a file goes missing.

<details>
<summary>Custom box art filenames, folders and size limits</summary>

- Accepted formats: `.png`, `.jpg` (or `.jpeg`) and `.bmp`. When more than one exists for the same name, `.png` wins. A valid local picture overrides the download.
- Where BreadBox looks: next to the game file, in a `covers/` subfolder next to the game, or in `sdmc:/3ds/BreadBox/covers/<system>/` (for PlayStation, `sdmc:/3ds/BreadBox/covers/` also works; for multi-disc games, either the playlist name or disc 1 name matches).
- Naming: for `Atlas.gba`, use `Atlas.png`, `Atlas.spine.png` and `Atlas.back.png`. Spines can be upright or sideways. Without custom files, BreadBox uses Automatic or draws the spine and back. The suffixes `.top`, `.bottom` and `.side` are reserved.
- Limits: up to 4,096 pixels per side; JPEG and BMP up to 68 MiB. Save large scans as standard JPEGs (progressive JPEGs must fit a 4 MiB buffer). While "Loading picture." shows, you can keep browsing or press B to cancel.

</details>

## Saves, postcards and backups

<p align="center">
  <img src="images/saves-notebook.png" width="680" alt="Game card notebook page showing Save Slots, Continue and Play from postcard next to the Pause menu">
</p>

Save inside your games just like on a real console. On top of that, Continue saves your exact spot when you quit and every few minutes while you play, and tells you if a save on quit fails. Each game has three separate Save Slots (tap 1, 2 or 3 on the game card, or open Save slots), twelve postcards (snapshots of any moment), and Play from postcard right on the game card.

- Undo brings back a deleted postcard, a Quick Load, or a game restart from Pause.
- Backups on the Load board (press R) hold older Auto-saves and Game saves. Restoring a Game save asks first and keeps a copy of what you had; loading an Auto-save keeps your latest Continue point in Backups.
- Earlier saves inside Save slots puts a removed slot back into an empty slot. Earlier saves in a game's Options restores an older whole copy. (Neither lists every old battery save or history file.)
- Quick Save and Quick Load keep their own slot apart from postcards; assign them in [Controls](controls.md).

Before updating BreadBox, copy the whole `3ds/BreadBox/` folder off your SD card. One game folder is not a full backup.

### Bringing saves from another emulator

1. Make a normal in-game save in your other emulator (same game and version; save states and clock files do not work).
2. Copy it into `3ds/BreadBox/Saves/Import/` on your SD card, or leave it in its own folder. BreadBox also scans common 3DS save folders, and you can import before playing a game.
3. Open the game card in Room (or press X on the game in the Simple or PSX3D themes) and choose Save slots → Import save. If Save slots is not ready yet for a game with older saves, start the game once and quit back to the shelf first. Pick your file (or Browse SD card), choose an empty slot, check the names and confirm Import.
4. Choose Play Slot N to switch to it (or Keep Slot N to stay on the other slot; B leaves the saved choice unchanged), then start the game and load from the game's menu.

BreadBox leaves your original file untouched and keeps an exact copy in `Saves/Backups/`. Other slots keep their progress, and the new slot's clock starts fresh.

<details>
<summary>Accepted save formats, browser tips and downgrading</summary>

- PlayStation: whole raw 128 KiB memory cards, plus GME, VGS and VMP cards (single-save files won't work). Stored as the slot's private Memory card 1 when Memory card 1 is set to Per game; Per disc, Shared or Off keep their setting, and Memory card 2 behaves as on a new slot. BreadBox checks for this game's disc number on the card and copies the whole card.
- Game Boy Advance: raw SRAM and Flash saves, 512-byte and 8 KiB EEPROM saves, 128 KiB `FF`-padded saves, mGBA saves with a clock, VBA Next `.srm` files, and 3DS Virtual Console AGBSAVE files. Export one save if a file holds two records. If BreadBox asks which app made an EEPROM save and the game sees no save, keep the original, remove the new slot and try the other choice.
- Game Boy / Color: raw battery saves, including packed/unpacked MBC2 saves and MBC3 saves with a 44- or 48-byte clock footer.
- NES: raw 8 KiB battery saves.
- File browser: remembers your last folder until you close BreadBox. Folders come first ending in `/`; use Next page for more, and check file number, folder, size and date if names look alike.
- Full card or older saves: if BreadBox could not finish moving a game's older saves because the card was full, free space, then start and quit the game once (keep old files and your backup). Save slots must be ready before importing.
- Downgrading to 0.9.5: after a GBA game moves to Save Slots, 0.9.5 still reads its older save files and new progress there will not copy back to 0.9.6 automatically. Keep both copies, or copy the battery save into `Saves/Import/` and import it into an empty slot in 0.9.6.

</details>

## Updates

BreadBox checks for updates from the room on startup, about once a day while idle, and on wake-up if the last check was over an hour ago (6 hours after two failed checks, 24 hours after three or more). It never checks during a game.

By default (Ask first), it asks before installing. In Settings → Updates, you can switch to Automatic (a short countdown any button cancels), turn updates Off, or run Check now (which asks before downloading). Downloads keep going while you browse Settings; once accepted, return to the room to install or close BreadBox to install on next start. Interrupted downloads stay on the card to resume later, and some errors wait before retrying.

Keep power on while installing, and plug in your charger if the battery is below 10% or its level cannot be read. Updates need the installed HOME Menu app (the `.cia` version on SD); a `.3dsx` in the Homebrew Launcher cannot update itself. Tested PlayStation per-game settings can also update from the room.

## Optional BIOS files and SD folders

You do not need to touch either of these for normal play.

<details>
<summary>Adding your own BIOS files</summary>

PlayStation and Game Boy Advance include built-in BIOS files. To use your own, copy them into `sdmc:/3ds/BreadBox/bios/`:

- PlayStation: `scph5500.bin`, `scph5501.bin`, `scph5502.bin`, `scph1001.bin`, `scph7001.bin`, `scph101.bin` or `psxonpsp660.bin`
- Game Boy Advance: `gba_bios.bin`

You can also place files in `bios/ps1/` or `bios/gba/`, where any filename works (handy for modified or translated BIOS files). Pick Automatic, Built-in or a specific file in [Settings](settings-guide.md). Continue points and postcards keep the BIOS they were made with.

</details>

<details>
<summary>Where BreadBox keeps files on your SD card</summary>

Everything lives under `sdmc:/3ds/BreadBox/` (always close BreadBox after saves finish before copying files):

- `Saves/<system>/<game>/`: Slot 1–3 saves, postcards and Continue
- `Saves/Backups/`: imported originals, save history and removed slots
- `Saves/Import/`: inbox for saves you want to import
- `saves/`, `states/`, `games/`, `config/`, `backups/`: older save, state and config layout
- `Settings/BreadBox.ini` and `config.ini`: global settings (current and older layouts)
- `covers/`: box art you added yourself
- `Cache/`: rebuildable art, indexes and previews
- `bios/`: optional BIOS files
- `Logs/log.txt`: last session log (`log.1.txt`–`log.4.txt` are older sessions)

</details>

Coming from PSX3D? See [Moving from PSX3D](moving-from-psx3d.md). Want to change the room and pages? See [Themes](theming.md).
