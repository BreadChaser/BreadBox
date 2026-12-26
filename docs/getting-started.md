# Getting started

Where to put your games and what BreadBox keeps on the SD card. Install steps are in the [README](../README.md#install).

**Games.** Put all your games under one folder, such as `sdmc:/roms/`. Subfolders
are fine, and so is a mix of systems in one folder. BreadBox looks in common
places by itself; to use another folder, pick it in **Settings → Collection →
Games folder**. On first start, Setup checks the card for games. On later starts,
the Collection opens while BreadBox checks for new,
removed and renamed games in the background. Hold **Y** at the Room bookcase to
check right away.

**Search.** With 50 or more games, move up to **Search** in the Collection and press **A**. Type words from the title or file name in any order. The file extension is ignored. **L** and **R** page through matches across systems. Press **A** to open a game card or edit the first row to search again. **B** goes back one page. Browsing results keeps your place on each shelf.

| System | Files |
|---|---|
| PlayStation | `.cue/.bin`, `.chd`, `.pbp`, `.img`, `.mdf`, and `.m3u` playlists |
| Game Boy Advance | `.gba`, and `.zip` with exactly one game inside (extract `.7z` first; rename `.agb` files to `.gba`) |
| Game Boy / Game Boy Color | `.gb`, `.gbc`, or a `.zip` with one `.gb` or `.gbc` game inside |
| Nintendo Entertainment System | `.nes`, and `.zip` with exactly one `.nes` game inside |

`.iso` images are untested. The `.img` and `.mdf` checks cover raw, single-track
images; other layouts are untested. Switching discs in `.pbp` and `.m3u` files is
untested.

Keep `.cue` files next to the tracks they name. A zipped Game Boy Advance game is
unpacked when you play it, so leave about 32 MB free on the SD card. Games over
32 MB start: BreadBox maps their first 32 MB, as mGBA does. The 64 MB Game Boy
Advance Video cartridges don't start.

PlayStation CHDs save SD space and can be used as-is. On New 3DS, background
disc decoding yields to rendering to reduce long video and audio pauses.
Some games and scenes can still pause; BIN/CUE avoids decompression work when
both formats are available.

**BIOS.** Not needed. If you have a real BIOS, copy it to `sdmc:/3ds/BreadBox/bios/`:
for PlayStation `scph5500.bin`, `scph5501.bin`, `scph5502.bin`, `scph1001.bin`,
`scph7001.bin`, `scph101.bin` or `psxonpsp660.bin`; for Game Boy Advance
`gba_bios.bin`. Each system's files can also sit in `bios/ps1/` or `bios/gba/`;
there any name works, so a modified or translated BIOS is picked by its file name.
**Automatic** can choose an added file, while **Built-in** or a
per-game choice can select another BIOS. Continue points and postcards keep the BIOS
they were made with.

**Box art** downloads when BreadBox finds a match by file name, disc serial or
cartridge code and a source has a usable picture. To use your own picture (for
example, for ROM hacks or multi-game discs), add a `.png`, `.jpg` (or `.jpeg`),
or `.bmp` named like the game file. On every system, put the
file next to the game, in a `covers/` subfolder next to the game, or in
`sdmc:/3ds/BreadBox/covers/<system>/` (for PlayStation,
`sdmc:/3ds/BreadBox/covers/` also works; for multi-disc games, the playlist name
or disc 1 name both match). When more than one format exists for the same name,
`.png` wins over `.jpg`, `.jpeg` and `.bmp`. A valid local picture is used
instead of the download.

On a game's card, press **X** and open **Box art**. Choose **Front**,
**Spine** or **Back**. Move through the pictures to preview them. Press **A**
to keep one or **B** to cancel. While **Loading picture.** is shown, you can
move on or press **B**. BreadBox keeps a small copy in the cache for next time. **Browse SD card** lets you choose a file
anywhere on the card. Keep the picture in place. BreadBox remembers its path
and falls back to Automatic if the file is missing.

For `Atlas.gba`, use `Atlas.png`, `Atlas.spine.png` and `Atlas.back.png`
beside the game or in its `covers/` folder. A spine can be upright or sideways.
**Automatic** looks for a matching file first. Without one, BreadBox uses its usual front or draws the spine or back.
The suffixes `.top`, `.bottom` and `.side` are reserved for future use.

Each dimension can be up to 4,096 pixels. JPEG and BMP files can be up to
68 MiB. For large scans, save a standard JPEG. Progressive JPEGs need extra
memory and must fit a 4 MiB coefficient buffer.

**Your files** live under `sdmc:/3ds/BreadBox/`:

| Folder or file | What it holds |
|---|---|
| `Saves/<system>/<game>/` | A moved game's **Slot 1** through **Slot 3**, with their saves, postcards and Continue |
| `Saves/Backups/` | Imported originals, save history and removed slots, outside the game folders |
| `Saves/Import/` | A convenient inbox for copies of saves to import |
| `saves/`, `states/`, `games/`, `config/`, `backups/` | Older save files, save states and settings; some games still use these |
| `Settings/BreadBox.ini`, `config.ini` | Global settings in the current and older layouts |
| `covers/` | Box art you add yourself |
| `Cache/` | Downloaded art, library indexes, and previews BreadBox can rebuild |
| `bios/` | Optional BIOS files |
| `Logs/log.txt` | What happened last session (older ones: `Logs/log.1.txt` to `Logs/log.4.txt`) |

Close BreadBox after saves finish. Before you update, copy the **whole**
`sdmc:/3ds/BreadBox/` folder from your SD card. One game's folder is not a full backup:
imported originals, removed slots, save history and shared PlayStation cards live elsewhere.

If you go back to 0.9.5 after a Game Boy Advance game has moved, 0.9.5 uses its old
save files. Progress you make there does not copy back when you return to 0.9.6; the
game folder can still have your earlier progress. Keep both copies. To use the newer
in-game save in 0.9.6, copy the battery save into `Saves/Import/` and import it into an
empty slot below. This brings over the game save, not Continue or postcards.

When you start a game, the loading card shows its name and one progress bar.
Press **B** while **Cancel** is shown to stop loading.

## Backups, Quick Save and Undo

On the **Load** board, press **R** for **Backups**: older Auto-saves and Game saves
BreadBox kept for this game. Putting back a Game save asks first and keeps a copy of
what you had. Loading an Auto-save does not ask; your latest Continue point stays in Backups.

In **Pause → Controls**, select a button on the drawing and press **A** to pick **Quick save**
or **Quick load** from the list. Hold that button for half a second while playing to use it.
To choose a hotkey instead, press **L** on the drawing. Quick Save keeps one save of its own, apart from your postcards. After a Quick Load, **Undo** in
Pause returns to where you were.

In Room, press **L** or **R** to turn a box you’re holding. Tap **1**, **2** or **3** on the game card to choose a slot, or use **Up** or **Down** to highlight **Save slots** and press **A**.

## Bringing saves from another emulator

1. Save inside the game in your other emulator. Use the same game and version
   in BreadBox. Save states and clock files won’t work.
2. Put the save on your SD card. For quick access, copy it into
   `sdmc:/3ds/BreadBox/Saves/Import/`. You can also leave it in its own folder.
3. Start the game once in BreadBox, then quit to the shelf.
   In Room, open the game card. In Simple or PSX3D, highlight the game and
   press **X** to open Options. Choose **Save slots**, then **Import save**.
   Pick a file from the Import list or choose **Browse SD card**. Press **A**
   to open a folder or choose a file. Press **B** to go up one level or leave
   at the top.
   Choose an empty slot, check the game and file names, then choose **Import**.
4. Choose **Play Slot N** with the new slot number to use the imported save.
   **Keep Slot N** selects the other named slot and saves that choice. **B** goes
   back without changing the saved choice: a slot already shown on the shelf can be
   used for now, but the saved active slot returns on a later start. Start the game
   and load the save in the game’s own menu.

Some games keep using their old save files. If BreadBox could not finish moving saves
because the card was full, free space, then start and quit the game again. Keep the old
files and your full backup. You cannot import until **Save slots** is ready.

The browser remembers the last folder you picked a file from until you close
BreadBox. Folders come first and end in a slash. Choose **Next page** to see
more. If names look alike or contain missing characters, match the file number
on the confirmation screen. Check the folder, file size and date too.

BreadBox leaves your input file where it is and puts an exact copy at
`Saves/Backups/<system>-<save-id>-<copy>/Original save.bin`. The converted save goes
into the chosen **Slot N**. Other slots keep their progress.
The new slot’s clock starts fresh: any clock attached to the foreign save is discarded.
Time-based behavior then depends on the game and its saved flags.

**Earlier saves** in Save slots puts a removed slot back into an empty slot. The
separate **Earlier saves** row in a game’s Options puts back an older whole copy.
Neither screen lists every old battery save or history file.

- **PlayStation** accepts whole raw 128 KiB cards and GME, VGS and VMP cards.
  The imported card is stored as the slot’s private **Memory card 1**. The game uses
  it when Memory card 1 is set to **Libretro (Default)**; a shared, disabled or Game
  Code port keeps its configured behavior. BreadBox handles **Memory card 2** as it
  does when you create a slot. BreadBox needs to recognize this game’s disc number
  on the card. It copies the whole card, including saves for other games.
  Single-save files won’t work.
- **Game Boy Advance** accepts raw SRAM and Flash saves, 512-byte and 8 KiB
  EEPROM saves, and saves padded to 128 KiB with erased bytes (`FF`). BreadBox
  also reads mGBA saves with a clock, VBA Next `.srm` files and 3DS Virtual
  Console AGBSAVE files. If a file holds two different records, export just
  one save first. The game chooses the EEPROM capacity when it runs.
  If BreadBox asks where you saved, choose the app that made the file.
  In RetroArch, check which emulator you used. If the game shows no save
  after an EEPROM import, keep the original file, remove the newly imported
  slot and try the other answer.
- **Game Boy and Game Boy Color** accept raw battery saves, including packed
  and unpacked MBC2 saves and MBC3 saves with a 44- or 48-byte clock footer.
- **NES** accepts raw 8 KiB saves for games with battery-backed memory.

## Moving from PSX3D

On its first start, BreadBox copies from `sdmc:/3ds/PSX3D/` your memory cards,
postcards (save states and Continue) with their pictures, per-game settings,
cheats, BIOS files and play history. If BreadBox has no settings of its own yet,
it also takes PSX3D's app settings. A notice says how many files came over.

It is a one-way copy: PSX3D's files are never changed, and what you play in
BreadBox does not go back to PSX3D. Both apps can stay installed. PSX3D numbered
its saved states from 0 and BreadBox numbers postcards from 1, so PSX3D state 0 is
postcard 1. **Settings → Collection → Import again from PSX3D** copies anything
new. Details: [Moving from PSX3D](moving-from-psx3d.md).

## Updates

BreadBox checks for a new version from the room when it starts, about once a
day while it sits idle, and when the 3DS wakes up if the last check was over an
hour ago. After two failed checks the wake-up wait is six hours; after three or
more it is 24 hours. It never checks during a
game. It asks before it installs an update (**Ask first**, the default).
**Settings → Updates** switches to **Automatic**, where a short countdown runs
and any button puts it off, or to **Off**; **Check now** looks right away and asks before
downloading. Downloads keep going while you browse Settings. After you accept, return to the room to install, or close BreadBox:
it installs the downloaded update the next time you open it. An interrupted
download stays on your SD card for a later try; some errors wait before retrying. If the
battery is below 10% or its level cannot be read, plug in the charger. For another
problem, the room and Updates tell you what to do. Keep power on while it
installs. Updates need the HOME Menu app installed on SD. The tested
settings for PlayStation games can also update from the room.
