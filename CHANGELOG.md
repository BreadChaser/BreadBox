# Changelog

What changed in each release, newest first. The first block lists short in-app highlights, one point per line. Longer release notes follow under Details.

## v0.9.6.1 (public beta)

- Faster PlayStation games
- Faster GBA games
- Smoother PlayStation
- Game or system settings
- Better PlayStation Rewind
- Search your collection
- Map touch buttons
- Bigger, sharper text
- Bigger button icons
- Audio boost
- JPG and BMP box art
- Choose your box art
- More box art found
- 12 Game Boy palettes
- Zipped Game Boy games
- FPS counter on Game Boy
- Help for every NES setting
- Clearer messages
- Notes before you update

### Details

- Many PlayStation games run faster on Old 3DS.
- PlayStation movies need less work to show.
- Some Game Boy Advance games run faster on Old 3DS.
- PlayStation games keep running while BreadBox writes the memory card to the SD card.
- Motion looks smoother in PlayStation games that run at full speed.
- Fewer tiny gaps in the sound of PlayStation games that run a little below full speed on Old 3DS.
- PlayStation Rewind on New 3DS keeps full speed in games it used to slow down. It goes back one second at a time and reaches much further back. Hold longer to go faster. A short hitch about once a second remains.
- Settings for one game or a whole system. In Options or Pause → Settings, choose This game or the system at the top. X lets a game use the system setting again.
- The Collection, play history and Favorites no longer stop at 1,024 games. PlayStation still stops at 2,048.
- Going back to 0.9.6 keeps only the first 1,024 games in your play history and the first 1,024 in Favorites.
- Text on the bottom screen is larger and sharper, with one fewer row per page.
- Button icons are redrawn at a higher resolution, centered, and larger when Labels is off.
- Audio boost in Settings raises the volume by 3, 6, 9 or 12 dB on every system. Loud games may distort at the higher steps.
- Auto-dim bottom is off for PlayStation and on for other systems unless you choose, or map touch buttons. It is in Settings during a game too.
- Open a game card and choose X → Box art to pick a front, spine or back from the SD card. The front also offers online matches.
- Custom box art can be PNG, JPG or BMP on every system, next to the game or in the covers folder.
- More plainly named Game Boy, Game Boy Color and NES games find their box art.
- Two games whose names differ only in brackets now show the difference.
- BIOS files are picked from a list by name for PlayStation and Game Boy Advance. A modified PlayStation BIOS shows its file name. BIOS files can also go in `bios/ps1` and `bios/gba`.
- The 3D slider at its highest setting keeps Game Boy pictures easier to look at.
- Rising Zan no longer uses the PlayStation shortcuts that froze it on Old 3DS.
- PlayStation text no longer keeps old letters when frames are skipped.
- Saving or Rewind during a PlayStation movie no longer repeats parts of the picture.
- A PlayStation game no longer starts with the last game's picture on screen.
- PlayStation games see an empty second controller port, as on a console with one controller.
- PlayStation discs that keep their program in a folder get their game's own fixes.
- A game whose save folder is empty starts again.
- Game Boy games have the FPS counter the other systems have.
- Large Game Boy and Game Boy Color games start much sooner.
- Pause says Restart game. Settings says Reset settings. They used to sound the same.
- Game Boy Advance calls its picture filter Smoothing, like the other systems.
- The Collection button for a new scan says Hold Y, because it needs a hold.
- Home shows the BreadBox version, and later updates show what is new before you install them.

## v0.9.6 (public beta)

- Games on your HOME Menu
- NES games
- Three Save Slots per game
- Import saves from SD
- Backups on every system
- Play from a postcard
- Any button, any action
- Turbo checkbox
- Big libraries open faster
- Chinese & Japanese names
- FPS and game speed
- One loading card
- Quick Save and Quick Load
- New bottom controls
- Themes, papers and fonts
- Faster saves on Old 3DS

### Details

- Add a game to your HOME Menu with its own art, 3D case and sound.
- The HOME Menu shortcut screen opens right away while BreadBox checks for an existing shortcut.
- BreadBox starts faster when you have a large collection.
- Chinese and Japanese game names now appear in your collection.
- Turn on the FPS counter to see frames per second and game speed while you play.
- Every game starts with its name and one progress bar. Press B while Cancel is shown to stop loading.
- Game Boy and NES game cards now offer the same Options as the other systems.
- On every system, press Y in Pause to open Load.
- Choose Reset game in Pause to start over, then Undo to go back.
- Each game folder has three Save Slots.
- PlayStation saves move during Setup or first start.
- GBA saves move after the first session.
- BreadBox keeps old save files on your SD card; some games keep using them.
- Import a save from SD right from a game's card, even before you play it. BreadBox scans common 3DS save folders and `/3ds/BreadBox/Saves/Import`, or lets you browse your SD card.
- Imports default to Slot 1 when empty, or can replace an occupied slot while keeping the previous save in Earlier saves.
- The original save file stays on your SD card.
- Earlier saves put back removed slots and older saves.
- Pause offers Undo for saves; PlayStation Pause also has Redo.
- The postcard board is the same on every system: Save has Postcards, and Load has Postcards and one Backups page (press R) with Auto-saves and Game saves.
- Putting back a Game save asks first, and BreadBox keeps a copy of what you had.
- Start a game from one of its postcards on the game card.
- Pause → Controls shows your 3DS and what each button does.
- On any system, select a button and press A to choose any action from the list beside it.
- Press Y or tap the Turbo checkbox at the bottom of the list to turn Turbo on or off.
- Reset restores buttons and touch controls but keeps shared hotkeys.
- Assign Quick Save and Quick Load to buttons or hotkeys. Undo in Pause takes back a Quick Load.
- Room, Simple and PSX3D menus and PlayStation Pause now show controls on the bottom screen.
- Mix and match themes, papers, fonts and icon packs.
- Old 3DS: pause saves take about 5 seconds instead of 29; Quit takes about 3 instead of 12.
- Metroid Fusion starts in about 10.5 seconds instead of 13.7 on Old 3DS.

## v0.9.5 (public beta)

- Game Boy / Color games
- Cheats, with descriptions
- Box art downloads again
- Covers load faster
- Postcards open at once
- Saves are safer, with Undo
- Back to the shelf you left
- Faster than 0.9.4
- Hacks faster than 0.9.4
- Big GBA games now start
- RE3 and Eagle One fixed
- New Room cards
- New Room lighting
- Draw on your pages
- Game logos on box spines
- Page turns in the menus
- PSX3D Home is a list

### Details

- Game Boy and Game Boy Color games now play, on their own shelf, with pause, postcards, rewind, fast forward, and depth on the 3D slider.
- The pause card's Cheats page now offers ready-made cheats with descriptions for PlayStation, GBA and Game Boy / Color games, and switching a cheat changes only its own line in your cheat file, so files with more than 20 cheats are no longer cut short.
- Each setting explains what it does in a box on the top screen, and warns when a choice costs speed.
- Game boxes have their real retail sizes, Game Boy games come in their own cartons, titles on spines are never cut off, and box finishes catch the Room's light.
- PlayStation rewind no longer stops after you reset a game's settings (issue #13).
- A damaged Game Boy save or clock file asks what to do, as GBA saves do.
- Box art downloads again for new installs: when the usual cover site is down, covers come from a second source.
- Covers download faster, starting with the games next to the box you have selected.
- Postcard boards open at once instead of after a few seconds and stay smooth while their pictures fill in, and saving or tossing a postcard no longer freezes the screen.
- Each GBA game keeps its own save, a deleted postcard can be brought back with Undo, and saves from 0.9.4 carry over, including your Continue, showing progress as they copy. A GBA game's first save no longer fails when other backups exist.
- Quitting a game takes you back to its shelf with that game selected, and the shelf comes back whole, with its boxes' colors and logos in place.
- A GBA game's first start is faster and no longer pauses at 100%.
- Faster than 0.9.4: on Old 3DS Driver 2 Advance and Star X run much faster, GBA games show more pictures per second, Need for Speed: High Stakes runs about 8% faster and Gran Turismo 2 and Silent Hill a little faster; PlayStation movies play faster and zipped GBA games start sooner.
- GBA hacks that keep rewriting their own code, such as Pokemon Noon, run faster than in 0.9.4: on Old 3DS the slow intro goes from 27% to 46% speed with about half the sound dropouts, on New 3DS from 60% to 75%.
- ROM hacks that were missing from the Collection now appear, each with its own save.
- GBA games larger than 32 MiB, such as Pokemon Adventure Red, now start, zipped or not.
- Resident Evil 3 no longer freezes at the item box or the map, and Eagle One: Harrier Attack reaches the cockpit.
- The Room has new late-afternoon light and lamplight that reach the shelves.
- The Room's menus share one paper card, the game card adds letter tabs and play facts, and What's new scrolls.
- GBA and Game Boy box spines show the game's own logo where one is available.
- PlayStation spines print the game's title in condensed capitals, as on the retail cases.
- In the Room and Simple looks, menus turn like the pages of a notebook.
- Up and Down move between Home's places in every look.
- In the PSX3D look, Home is a vertical list.
- Tap the pencil in a page's corner to draw on it; each page keeps its drawing, and Settings can clear them all.
- Reset game sits above Quit game on the pause card, and an A press made while the card fades no longer lands on another row.
- On a menu, a direction and A pressed together only move, so a postcard is never saved to the wrong slot.
- Settings are no longer reset by an SD card read error, and a Continue or postcard that could not be saved says so.
- On Old 3DS, menus free their memory when a game starts, so saving no longer fails with "Save not made" after several games.
- A GBA postcard or Continue made with the retail BIOS file now loads with the built-in BIOS, and one that cannot load says why.
- Start over waits for saves in progress before it moves your Continue.
- Updates wait for a charger when the battery level cannot be read.
- Nintendo 64 is still on the way. It is being worked on and is not in this release.

## v0.9.4 (public beta)

- PSX3D backdrop moves
- PSX3D original icons
- A plays from the list

### Details

- The PSX3D theme's sky, sun, palms and grid move again, and it uses its original icons.
- In PSX3D and Simple, A starts a game straight from the list, X opens its Options and Back never needs a second press.

## v0.9.3 (public beta)

- PlayStation controls fixed
- Updates ask first
- Updates explain delays
- Themes: PSX3D and Simple
- GBA color and filter options
- Smoother .chd on New 3DS

### Details

- Failed saves explain the problem in the log and retry a misbehaving card before giving up; a save that cannot be read is never overwritten.

- PlayStation controls keep responding in games such as Tomb Raider, including after Reset game.
- Updates ask first, keep your accepted download when you close, and explain delays.
- Read What's new after updating or from Settings > Updates; room notices sit along the top screen's bottom edge.
- Pick a theme in Settings > Customize > Theme.
- L and R turn a box taken out of the Collection. Tap a slot number or open Save slots to choose a slot.
- L and R jump through a game list by letter.
- GBA adds color, filter and LCD ghosting options; New 3DS disc reading gives games more time for sound.
- Game starts stop waiting on stalled background work; Help explains bringing saves from other emulators.
- If the controls don't respond after loading an older save state, switch Controller to Analog and back to Digital once.

## v0.9.2 (public beta)

- PlayStation CHD files fixed
- Update settings open again
- Long errors fit the screen

### Details

- Fixed: PlayStation games in .chd files are found again and start.
- Settings > Updates always opens and says why updates are off.
- Long error messages now fit the screen.

## v0.9.1 (public beta)

- Safer saves on SD errors

### Details

- Fixed: an SD card read error can no longer make BreadBox lose or overwrite a save.

## v0.9.0 (public beta)

- PlayStation and GBA
- Your games in a 3D room
- Continue and save backups
- Finds games and box art
- Import your PSX3D saves
- Updates over Wi-Fi

### Details

- First public release: PlayStation and Game Boy Advance on the 3DS, in one app.
- A 3D room is the main menu, with your games on a bookcase.
- Continue, twelve postcards per game, and save backups.
- Finds your games and box art by itself; no BIOS files needed.
- Copies your saves and settings from PSX3D on first start.
- Updates itself over Wi-Fi.
- Known issues are in [docs/known-issues.md](docs/known-issues.md).

## Earlier

BreadBox grew out of PSX3D. Its releases are in the
[PSX3D changelog](https://github.com/BreadChaser/PSX3D/blob/main/CHANGELOG.md).
