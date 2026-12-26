<!-- Made from docs/compatibility/*.json by tools/compat_pages.py -->
# Compatibility: Game Boy Advance

[Back to the compatibility index](../compatibility.md)

**Start-up checks.** 301 cartridges were each started on a 3DS emulator (Old 3DS model) and in a PC
build of BreadBox's Game Boy Advance emulator, and compared with mGBA, with the built-in BIOS. They ran on a
test build a few days before 0.9.0, with scripted START and A presses. The table lists 297 of them; the others are patched or oversized
files that the Collection does not show. 291 of the 297 start; two of those (Ms. Pac-Man - Maze Madness,
and Game Boy Advance Video - Disney Channel Collection - Volume 1, when the cartridge's own rewind was used)
stopped in that run, were fixed for 0.9.0 and were checked on a real Old 3DS. 6 have a problem, listed below.
An emulator result is shown as Starts with a star.

**Saves** (battery saves, Continue, postcards, Start over, power cut) were checked on 12 games covering SRAM,
EEPROM 512 B and 8 KB, and Flash 64 KB and 128 KB. The save files match the ones mGBA writes.

**Speed** on real consoles: see [Performance](../performance.md#game-boy-advance). A speed is for the scene named, not for the whole game.

### Not supported

- The 64 MB Game Boy Advance Video cartridges (Shrek, Shrek 2, Shark Tale) don't start. Other cartridges over 32 MB start with their first 32 MB mapped, as mGBA does.
- ROMs patched for flash carts (for example SuperCard). They are not shown in the Collection; the original dumps work.
- Gyro and tilt sensors, rumble, the link cable and the e-Reader. WarioWare: Twisted! starts, but its minigames need the gyro.

### Known problems

- **Activision Anthology**: the menus work; entering a game shows a link-cable message and stops.
- **Game Boy Advance Video - Disney Channel Collection - Volume 2** and **Cartoon Network Collection - Special Edition** (Rev 5 dumps): white, frozen picture, as in other emulators. BreadBox keeps running, and the pause menu works.
- **ChuChu Rocket!** reached a link-cable notice in one run where mGBA reached a puzzle; not confirmed.

## Games

| Game | Old 3DS | New 3DS | Notes |
|---|---|---|---|
| 4 Games on One Game Pak (Nicktoons) | Starts* | – |  |
| Activision Anthology (USA) | Not playable* | – | **Old** (before 0.9.0): The menus work. Entering a game shows a link-cable message and stops. |
| Advance Guardian Heroes (USA) | Starts* | – |  |
| Advance Wars (Rev 1, USA) | Starts* | – |  |
| Advance Wars 2 - Black Hole Rising (USA) | Starts* | – |  |
| Alien Hominid (Europe) | Starts* | – |  |
| Astro Boy - Omega Factor (USA) | Starts* | – |  |
| Avatar - The Last Airbender (USA) | Starts* | – |  |
| Avatar - The Last Airbender - The Burning Earth (USA) | Starts* | – |  |
| Boktai 2 - Solar Boy Django (USA) | Starts* | – |  |
| Boktai - The Sun Is in Your Hand (USA) | Starts* | – |  |
| Bookworm (USA) | Starts | Starts | **Old** (a build before 0.9.6): A save imported from another emulator loaded and the game showed it. **New** (a build before 0.9.6): A save imported from another emulator loaded and the game showed it. Tried twice. |
| Boulder Dash EX (USA) | Starts* | – |  |
| Breath of Fire (USA) | Starts* | – |  |
| Breath of Fire II (USA) | Starts* | – |  |
| Bruce Lee - Return of the Legend (USA) | Starts* | – |  |
| Car Battler Joe (USA) | Starts* | – |  |
| Castlevania - Aria of Sorrow (USA) | Starts* | – |  |
| Castlevania - Circle of the Moon (USA) | Starts* | – |  |
| Castlevania - Harmony of Dissonance (USA) | Starts* | – |  |
| ChuChu Rocket! (USA) | Starts* | – | Reached a link-cable notice in one run where mGBA reached a puzzle. Not confirmed. |
| CIMA - The Enemy (USA) | Starts* | – |  |
| Classic NES Series - Bomberman (USA, Europe) | Starts* | – |  |
| Classic NES Series - Castlevania (USA) | Starts* | – |  |
| Classic NES Series - Donkey Kong (USA, Europe) | Starts* | – |  |
| Classic NES Series - Dr. Mario (USA, Europe) | Starts* | – |  |
| Classic NES Series - Excitebike (USA, Europe) | Starts, 100% speed | – | **Old** (0.9.0): Race: 100%. |
| Classic NES Series - Ice Climber (USA, Europe) | Starts* | – |  |
| Classic NES Series - Metroid (USA, Europe) | Starts* | – |  |
| Classic NES Series - Pac-Man (USA, Europe) | Starts* | – |  |
| Classic NES Series - Super Mario Bros. (USA, Europe) | Starts* | – |  |
| Classic NES Series - The Legend of Zelda (USA, Europe) | Starts* | – |  |
| Classic NES Series - Xevious (USA, Europe) | Starts* | – |  |
| Classic NES Series - Zelda II - The Adventure of Link (USA, Europe) | Starts* | – |  |
| Codename - Kids Next Door - Operation S.O.D.A. (USA) | Starts* | – |  |
| Crash Bandicoot 2 - N-Tranced (USA) | Starts* | – |  |
| Crash Bandicoot Purple - Ripto's Rampage (Rev 1, USA) | Starts* | – |  |
| Crash Bandicoot - The Huge Adventure (USA) | Starts* | – |  |
| Crouching Tiger, Hidden Dragon (USA) | Starts* | – |  |
| CT Special Forces (USA) | Starts* | – |  |
| CT Special Forces 2 - Back in the Trenches (USA) | Starts* | – |  |
| Donkey Kong 2 (USA) | Starts* | – |  |
| Donkey Kong Country (USA) | Starts* | – |  |
| Donkey Kong Country 2 (USA) | Starts* | – |  |
| Donkey Kong Country 3 (USA) | Starts* | – |  |
| Doom | Starts, 60% speed | – | **Old** (0.9.0): First level (E1M1): 60%. |
| Doom 2 | Starts* | – |  |
| Dragon Ball - Advanced Adventure (USA) | Starts* | – |  |
| Dragon Ball GT - Transformation (USA) | Starts* | – |  |
| Dragon Ball Z - Buu's Fury (USA) | Starts* | – |  |
| Dragon Ball Z - Collectible Card Game (USA) | Starts* | – |  |
| Dragon Ball Z - Supersonic Warriors (USA) | Starts* | – |  |
| Dragon Ball Z - Taiketsu (USA) | Starts* | – |  |
| Dragon Ball Z - The Legacy of Goku (USA) | Starts* | – |  |
| Dragon Ball Z - The Legacy of Goku II (USA) | Starts* | – |  |
| Dragon Quest Monsters - Caravan Heart (Japan) | Starts* | – |  |
| Drill Dozer (USA) | Starts* | – |  |
| Driver 2 Advance (USA) | Starts* | – |  |
| Final Fantasy 6 Advance # GBA | Starts* | – |  |
| Final Fantasy I & II - Dawn of Souls (USA) | Starts* | – |  |
| Final Fantasy IV Advance (USA) | Starts* | – |  |
| Final Fantasy Tactics Advance (USA) | Starts* | – |  |
| Final Fantasy V Advance (USA) | Starts* | – |  |
| Finding Nemo (USA, Europe) | Starts* | – |  |
| Finding Nemo - The Continuing Adventures (USA, Europe) | Starts* | – |  |
| Fire Emblem (USA, Australia) | Starts* | Starts | **New** (a build before 0.9.6): A save imported from another emulator loaded and the game showed it. It reached Lyn's first map. |
| Fire Emblem - The Sacred Stones (USA, Australia) | Starts* | – |  |
| Fire Pro Wrestling (USA, Europe) | Starts* | – |  |
| Fire Pro Wrestling 2 (USA) | Starts* | – |  |
| Fortress | Starts* | – |  |
| Frogger Advance - The Great Quest (USA) | Starts* | – |  |
| Frogger's Adventures 2 - The Lost Wand (USA) | Starts* | – |  |
| Frogger's Adventures - Temple of the Frog (2) (USA) | Starts* | – |  |
| F-Zero - GP Legend (USA) | Starts* | – |  |
| F-Zero - Maximum Velocity (USA, Europe) | Starts* | – |  |
| Game Boy Advance Video - All Grown Up! - Volume 1 (USA) | Starts* | – |  |
| Game Boy Advance Video - Cartoon Network Collection - Limited Edition (USA) | Starts* | – |  |
| Game Boy Advance Video - Cartoon Network Collection - Platinum Edition (USA, Europe) | Starts* | – |  |
| Game Boy Advance Video - Cartoon Network Collection - Premium Edition (USA, Europe) | Starts* | – |  |
| Game Boy Advance Video - Cartoon Network Collection - Special Edition (Rev 5, USA) | Not playable* | – | **Old** (before 0.9.0): White, frozen picture, as in other emulators. BreadBox keeps running and the pause menu works. |
| Game Boy Advance Video - Cartoon Network Collection - Volume 1 (USA, Europe) | Starts* | – |  |
| Game Boy Advance Video - Cartoon Network Collection - Volume 2 (USA, Europe) | Starts* | – |  |
| Game Boy Advance Video - Codename - Kids Next Door - Volume 1 (USA, Europe) | Starts* | – |  |
| Game Boy Advance Video - Disney Channel Collection - Volume 1 (USA) | Starts, 92% speed | – | **Old** (0.9.0): Stopped in the first start-up check. Fixed for 0.9.0 and checked on an Old 3DS. Episode playing: 92%. |
| Game Boy Advance Video - Disney Channel Collection - Volume 2 (Rev 5, USA) | Not playable* | – | **Old** (before 0.9.0): White, frozen picture, as in other emulators. BreadBox keeps running and the pause menu works. |
| Game Boy Advance Video - Dora the Explorer - Volume 1 (USA) | Starts* | – |  |
| Game Boy Advance Video - Dragon Ball GT - Volume 1 (USA) | Starts* | – |  |
| Game Boy Advance Video - Nicktoons Collection - Volume 1 (USA) | Starts* | – |  |
| Game Boy Advance Video - Nicktoons Collection - Volume 2 (USA) | Starts* | – |  |
| Game Boy Advance Video - Nicktoons - Volume 3 (USA) | Starts* | – |  |
| Game Boy Advance Video - Pokemon - Volume 1 (USA) | Starts* | – |  |
| Game Boy Advance Video - Pokemon - Volume 2 (USA) | Starts* | – |  |
| Game Boy Advance Video - Pokemon - Volume 3 (USA) | Starts* | – |  |
| Game Boy Advance Video - Pokemon - Volume 4 (USA) | Starts* | – |  |
| Game Boy Advance Video - Shark Tale (Rev 6, USA) | Doesn't start* | – | **Old** (before 0.9.0): A 64 MB cartridge. These are not supported. |
| Game Boy Advance Video - Shrek (Rev 6, USA) | Doesn't start* | – | **Old** (before 0.9.0): A 64 MB cartridge. These are not supported. |
| Game Boy Advance Video - Shrek 2 (Rev 6, USA) | Doesn't start* | – | **Old** (before 0.9.0): A 64 MB cartridge. These are not supported. |
| Game Boy Advance Video - Sonic X - Volume 1 (USA) | Starts* | – |  |
| Game Boy Advance Video - SpongeBob SquarePants - Volume 1 (Rev 1, USA) | Starts* | – |  |
| Game Boy Advance Video - SpongeBob SquarePants - Volume 2 (Rev 1, USA) | Starts* | – |  |
| Game Boy Advance Video - SpongeBob SquarePants - Volume 3 (USA) | Starts* | – |  |
| Game Boy Advance Video - Strawberry Shortcake - Volume 1 (USA) | Starts* | – |  |
| Game Boy Advance Video - Super Robot Monkey Team - Hyper Force Go! - Volume 1 (USA) | Starts* | – |  |
| Game Boy Advance Video - Teenage Mutant Ninja Turtles - Things Change (USA, Europe) | Starts* | – |  |
| Game Boy Advance Video - The Adventures of Jimmy Neutron Boy Genius - Volume 1 (USA) | Starts* | – |  |
| Game Boy Advance Video - The Fairly OddParents! - Volume 1 (USA) | Starts* | – |  |
| Game Boy Advance Video - The Fairly OddParents! - Volume 2 (Rev 1, USA) | Starts* | – |  |
| Game Boy Advance Video - The Proud Family - Volume 1 (USA) | Starts* | – |  |
| Game Boy Advance Video - Yu-Gi-Oh! - Yugi vs. Joey (USA, Europe) | Starts* | – |  |
| Ghost Rider (USA, Europe) | Starts* | – |  |
| Golden Sun (USA, Europe) | Starts, 92% speed | – | **Old** (0.9.0): Intro and name entry: 92%. |
| Golden Sun - The Lost Age (USA, Europe) | Starts* | – |  |
| Gradius Advance (Europe) | Starts* | – |  |
| Gradius Galaxies (USA) | Starts* | – |  |
| Grand Theft Auto Advance | Starts* | – |  |
| Gunstar Super Heroes (USA) | Starts* | – |  |
| Guru Logic Champ (Japan) | Starts* | – |  |
| Hamtaro - Ham-Ham Games (Japan, USA) | Starts* | – |  |
| Hamtaro - Ham-Ham Heartbreak (USA) | Starts* | – |  |
| Harvest Moon - Friends of Mineral Town | Starts* | – |  |
| Harvest Moon - More Friends of Mineral Town (USA) | Starts* | – |  |
| International Superstar Soccer (Europe) | Starts* | – |  |
| Invincible Iron Man, The (USA, Europe) | Starts* | – |  |
| Iridion 3D (USA, Europe) | Starts* | – |  |
| Iridion II (USA) | Starts* | – |  |
| Jackie Chan Adventures - Legend of the Dark Hand (USA, Europe) | Starts* | – |  |
| Karnaaj Rally (USA, Europe) | Starts* | – |  |
| Kingdom Hearts - Chain of Memories (USA) | Starts* | – |  |
| Kirby - Nightmare in Dream Land (USA) | Starts, 100% speed | – | **Old** (0.9.0): Gameplay: 100%. |
| Kirby & The Amazing Mirror | Starts | Starts | **Old** (a build before 0.9.6): The first try on an earlier build stopped with "Could not read the save files". After a fix the game reached play in about 18 seconds. A save imported from another emulator loaded and the game showed it. **New** (a build before 0.9.6): A save imported from another emulator loaded and the game showed it. |
| Klonoa 2 - Dream Champ Tournament (USA) | Starts* | – |  |
| Klonoa - Empire of Dreams (USA) | Starts* | – |  |
| Kururin Paradise (Japan) | Starts* | – |  |
| Lady Sia (USA) | Starts* | – |  |
| Lara Croft Tomb Raider - Legend (USA) | Starts* | – |  |
| Lara Croft Tomb Raider - The Prophecy (USA) | Starts* | – |  |
| Legend of Spyro, The - A New Beginning (USA) | Starts* | – |  |
| Legend of Spyro, The - The Eternal Night (USA) | Starts* | – |  |
| Legend of Zelda, The - A Link To The Past Four Swords | Starts* | – |  |
| Legend of Zelda, The - The Minish Cap | Starts | Starts | **Old** (a build before 0.9.6): A save imported from another emulator loaded and the game showed it. **New** (a build before 0.9.6): A save imported from another emulator loaded and the game showed it. |
| LEGO Bionicle (USA) | Starts* | – |  |
| LEGO Island 2 - The Brickster's Revenge (USA) | Starts* | – |  |
| LEGO Racers 2 (USA) | Starts* | – |  |
| LEGO Star Wars II - The Original Trilogy (USA) | Starts* | – |  |
| LEGO Star Wars - The Video Game (USA, Europe) | Starts* | – |  |
| Lilo & Stitch (USA) | Starts* | – |  |
| Lilo & Stitch 2 - Haemsterviel Havoc (USA) | Starts* | – |  |
| Lufia - The Ruins of Lore (USA) | Starts* | – |  |
| Lunar Legend (USA) | Starts* | – |  |
| Mario Golf - Advance Tour (USA) | Starts, 80% speed | – | **Old** (0.9.0): Town: 80%. |
| Mario Kart - Super Circuit (USA) | Starts, 100% speed | – | **Old** (0.9.0): Race: 100%. |
| Mario & Luigi - Superstar Saga | Starts* | – |  |
| Mario Tennis - Power Tour (USA, Australia) | Starts* | – |  |
| Mario vs. Donkey Kong (USA, Australia) | Starts* | – |  |
| Max Payne (USA) | Starts* | – |  |
| Mazes of Fate (USA) | Starts* | – |  |
| Medabots - Metabee (USA) | Starts* | – |  |
| Medabots - Rokusho (USA) | Starts* | – |  |
| Medal of Honor - Infiltrator (USA, Europe) | Starts* | – |  |
| Medal of Honor - Underground (USA) | Starts* | – |  |
| Megaman & Bass (USA) | Starts* | – |  |
| Megaman - Battle Chip Challenge (USA) | Starts* | – |  |
| Megaman - Battle Network (USA) | Starts* | – |  |
| Megaman - Battle Network 2 (USA) | Starts* | – |  |
| Megaman - Battle Network 3 - Blue Version (USA) | Starts* | – |  |
| Megaman - Battle Network 3 - White Version (USA) | Starts* | – |  |
| Megaman - Battle Network 4 - Blue Moon (USA) | Starts* | – |  |
| Megaman - Battle Network 4 - Red Sun (USA) | Starts* | – |  |
| Megaman - Battle Network 5 - Team Colonel (USA) | Starts* | – |  |
| Megaman - Battle Network 5 - Team Protoman (USA) | Starts* | – |  |
| Megaman - Battle Network 6 - Cybeast Falzar (USA) | Starts* | – |  |
| Megaman - Battle Network 6 - Cybeast Gregar (USA) | Starts* | – |  |
| Megaman Zero (USA, Europe) | Starts* | – |  |
| Megaman Zero 2 (USA) | Starts* | – |  |
| Megaman Zero 3 (USA) | Starts* | – |  |
| Megaman Zero 4 (USA) | Starts* | – |  |
| Metal Slug Advance | Starts* | – |  |
| Metroid Fusion (USA) | Starts* | Starts | **New** (a build before 0.9.6): Continue started the game in about 5 seconds and the first picture came within 9 seconds. |
| Metroid - Zero Mission | Starts* | – |  |
| Monster House (USA) | Starts* | – |  |
| Monsters, Inc. (USA, Europe) | Starts* | – |  |
| Mortal Kombat Advance | Starts* | – |  |
| Mother 1+2 (Japan) | Starts* | – |  |
| Mother 3 (Japan) | Starts* | – |  |
| Mother 3 (Tr) | Starts* | – |  |
| Mr. Driller 2 (USA) | Starts* | – |  |
| Ms. Pac-Man - Maze Madness (USA) | Starts, 100% speed | – | **Old** (0.9.0): Stopped in the first start-up check. Fixed for 0.9.0 and checked on an Old 3DS. Intro: 100%. |
| Naruto - Ninja Council 2 | Starts* | – |  |
| Need for Speed - Underground 2 (M4) | Starts* | – |  |
| Ninja Five-0 (USA) | Starts* | – |  |
| One Piece (USA) | Starts* | – |  |
| Phantasy Star Collection (USA) | Starts* | – |  |
| Pitfall - The Lost Expedition (USA) | Starts* | – |  |
| Planet Monsters (USA) | Starts* | – |  |
| Pokemon - Adventure Red Chapter | Starts* | – |  |
| Pokemon Emerald and FireRed ROM hacks (Elite Redux, Unbound, Monomyth) (USA) | – | Not playable [#9](https://github.com/BreadChaser/BreadBox/issues/9) | **New** (0.9.4): About 10 to 15 pictures a second, a broken-sounding audio and an out-of-memory message when rewinding. 0.9.5 fixed hacks missing from the list and made games over 32 MB start; speed was not tested again. |
| Pokemon - Emerald Version (USA, Europe) | Starts, 100% speed | Starts | **Old** (0.9.0): Intro: 100%. **New** (a build before 0.9.6): Played on a New 3DS. Sound was fine. Layered 3D showed magenta gaps in houses; the fix for 0.9.6 was checked in an emulator, not on a console. |
| Pokemon - FireRed Version (Rev 1, USA, Europe) | Starts* | – |  |
| Pokemon - LeafGreen Version (Rev 1, USA, Europe) | Starts* | – |  |
| Pokemon Mystery Dungeon - Red Rescue Team (USA, Australia) | Starts* | – |  |
| Pokemon - Noon Version (11-11-23) | Starts* | – |  |
| Pokemon Pinball - Ruby & Sapphire (USA) | Starts* | – |  |
| Pokemon - Ruby Version (Rev 2, USA, Europe) | Starts* | – |  |
| Pokemon - Sapphire Version (Rev 2, USA, Europe) | Starts* | – |  |
| Power Pro Kun Pocket 1, 2 (Japan) | Starts* | – |  |
| Power Pro Kun Pocket 3 (Rev 1, Japan) | Starts* | – |  |
| Power Pro Kun Pocket 4 (Rev 1, Japan) | Starts* | – |  |
| Power Pro Kun Pocket 5 (Rev 1, Japan) | Starts* | – |  |
| Power Pro Kun Pocket 6 (Japan) | Starts* | – |  |
| Power Pro Kun Pocket 7 (Japan) | Starts* | – |  |
| Prince of Persia - The Sands of Time (Rev 1, USA) | Starts* | – |  |
| Puyo Pop (USA) | Starts* | – |  |
| Puyo Pop Fever (Europe) | Starts* | – |  |
| Racing Gears Advance (USA) | Starts* | – |  |
| Rebelstar - Tactical Command (USA) | Starts* | – |  |
| Rescue Heroes - Billy Blazes! (USA) | Starts* | – |  |
| Rhythm Tengoku (Rev 1, Japan) | Starts* | – |  |
| Riviera - The Promised Land (USA) | Starts* | – |  |
| Rock 'N Roll Racing (USA) | Starts* | – |  |
| Scurge - Hive (USA) | Starts* | – |  |
| Shaman King - Legacy of the Spirits - Soaring Hawk (USA) | Starts* | – |  |
| Shaman King - Legacy of the Spirits - Sprinting Wolf (USA) | Starts* | – |  |
| Shaman King - Master of Spirits (USA) | Starts* | – |  |
| Shaman King - Master of Spirits 2 (USA) | Starts* | – |  |
| Shin Bokura no Taiyou - Gyakushuu no Sabata (Japan) | Starts* | – |  |
| Shining Force - Resurrection of the Dark Dragon (USA) | Starts* | – |  |
| Shining Soul (USA) | Starts* | – |  |
| Shining Soul II (USA) | Starts* | – |  |
| Shrek 2 (USA, Europe) | Starts* | – |  |
| Shrek 2 - Beg for Mercy (USA, Europe) | Starts* | – |  |
| Shrek - Hassle at the Castle (USA) | Starts* | – |  |
| Shrek - Reekin' Havoc (USA) | Starts* | – |  |
| Shrek - Smash n' Crash Racing (USA) | Starts* | – |  |
| Shrek - Super Slam (USA) | Starts* | – |  |
| Shrek - Swamp Kart Speedway (Rev 1, USA) | Starts* | – |  |
| Shrek the Third (USA) | Starts* | – |  |
| Sigma Star Saga (USA, Europe) | Starts* | – |  |
| Sonic 3 - Fighter Sonic (USA) | Starts* | – |  |
| Sonic Advance | Starts* | – |  |
| Sonic Advance 2 (USA) | Starts | Starts | **Old** (a build before 0.9.6): A save imported from another emulator loaded and the game showed it. **New** (a build before 0.9.6): A save imported from another emulator loaded and the game showed it. |
| Sonic Advance 3 (M6) | Starts* | – |  |
| Sonic Battle (USA) | Starts* | – |  |
| Sonic Pinball Party (USA) | Starts* | – |  |
| Sonic The Hedgehog - Genesis (USA) | Starts* | – |  |
| Spirits & Spells (USA) | Starts* | – |  |
| Spyro 2 - Season of Flame (USA) | Starts* | – |  |
| Spyro - Attack of the Rhynocs (USA) | Starts* | – |  |
| Spyro Orange - The Cortex Conspiracy (Rev 1, USA) | Starts* | – |  |
| Spyro - Season of Ice (USA) | Starts* | – |  |
| Star Wars - Episode II - Attack of the Clones (USA) | Starts* | – |  |
| Star Wars - Episode III - Revenge of the Sith (USA) | Starts* | – |  |
| Star Wars - Flight of the Falcon (USA) | Starts, 98% speed | – | **Old** (0.9.0): In flight, then score screen: 98%. |
| Star Wars - Jedi Power Battles (USA) | Starts* | – |  |
| Star Wars - The New Droid Army (USA) | Starts* | – |  |
| Star Wars Trilogy - Apprentice of the Force (USA) | Starts* | – |  |
| Star X (USA) | Starts* | – |  |
| Street Fighter Alpha 3 (USA) | Starts* | – |  |
| Summon Night - Swordcraft Story (USA) | Starts* | – |  |
| Summon Night - Swordcraft Story 2 (USA) | Starts* | – |  |
| Super Collapse! II (USA) | Starts* | – |  |
| Super Mario Advance (USA, Europe) | Starts* | – |  |
| Super Mario Advance 2 - Super Mario World | Starts* | – |  |
| Super Mario Advance 3 - Yoshi's Island (USA) | Starts* | – |  |
| Super Mario Advance 3 - Yoshi's Island (Virtual Console) (USA) | Starts* | – |  |
| Super Mario Advance 4 - Super Mario Bros. 3 | Starts* | – |  |
| Super Mario Advance 4 - Super Mario Bros. 3 (V1.1) | Starts* | – |  |
| Super Monkey Ball Jr. (USA) | Starts* | – |  |
| Super Robot Taisen - Original Generation (USA) | Starts* | – |  |
| Super Robot Taisen - Original Generation 2 (USA) | Starts* | – |  |
| Super Street Fighter II Turbo - Revival (USA) | Starts* | – |  |
| Sword of Mana (USA, Australia) | Starts* | – |  |
| Tactics Ogre - The Knight of Lodis (USA) | Starts* | – |  |
| Tales of Phantasia (USA, Australia) | Starts* | – |  |
| Tang Tang (USA) | Starts* | – |  |
| Tim Burton's The Nightmare Before Christmas - The Pumpkin King (USA, Europe) | Starts* | – |  |
| TMNT (USA) | Starts* | – |  |
| Tom Clancy's Rainbow Six - Rogue Spear (USA) | Starts* | – |  |
| Turbo Turtle Adventure (USA) | Starts* | – |  |
| Turok - Evolution (USA) | Starts* | – |  |
| Ultimate Spider-Man | Starts* | – |  |
| V-Rally 3 (USA) | Starts* | – |  |
| Wario Land 4 (USA, Europe) | Starts* | – |  |
| WarioWare, Inc. - Mega Microgame$! (USA) | Starts* | – |  |
| WarioWare, Inc. - Minigame Mania (Europe) | Starts* | – |  |
| WarioWare - Twisted! (USA, Australia) | Starts* | – |  |
| Wolfenstein 3D (USA, Europe) | Starts* | – |  |
| Yggdra Union - We'll Never Fight Alone (USA) | Starts* | – |  |
| Yu-Gi-Oh! - 7 Trials to Glory - World Championship Tournament 2005 (USA) | Starts* | – |  |
| Yu-Gi-Oh! - Destiny Board Traveler (USA) | Starts* | – |  |
| Yu-Gi-Oh! - Dungeon Dice Monsters (USA) | Starts* | – |  |
| Yu-Gi-Oh! - GX Duel Academy | Starts* | – |  |
| Yu-Gi-Oh! - Reshef of Destruction (USA) | Starts* | – |  |
| Yu-Gi-Oh! - The Eternal Duelist Soul (USA) | Starts* | – |  |
| Yu-Gi-Oh! - The Sacred Cards (USA) | Starts* | – |  |
| Yu-Gi-Oh! - Ultimate Masters - World Championship Tournament 2006 (USA) | Starts* | – |  |
| Yu-Gi-Oh! - World Championship Tournament 2004 (USA) | Starts* | – |  |
| Yu-Gi-Oh! - Worldwide Edition - Stairway to the Destined Duel (USA) | Starts* | – |  |
| Zoku Bokura no Taiyou - Taiyou Shounen Django (Rev 1, Japan) | Starts* | – |  |

## How many

| | Old 3DS | New 3DS |
|---|---:|---:|
| Perfect | 0 | 0 |
| Great | 0 | 0 |
| Playable | 0 | 0 |
| Not playable | 3 | 1 |
| Doesn't start | 3 | 0 |
| Starts | 14 | 7 |
| Starts (emulator only) | 277 | 0 |
| Reported, no rating | 0 | 0 |
| Not tested | 1 | 290 |
| **Games listed** | 298 | 298 |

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

## Tell us what you find

Open an issue with your console, the system, the game, its region and `Logs/log.txt`
(see [CONTRIBUTING](../../CONTRIBUTING.md)). The **Game report** form is the quickest way.
A report counts for the console, version and region it names.
