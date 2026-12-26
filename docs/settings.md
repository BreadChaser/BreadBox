# Settings

How BreadBox's settings are organized, where a value comes from, and what a
contributor must update when adding or changing one. Options with one right
value per console are fixed in code; settings exist for taste and comfort, and
technical PlayStation options sit on an Advanced page.

## Pages

One list per page with a scope switch when opened from a game; each system has its own page. `app/settings/settings_ui.c` owns the pages; adapters own the rows.

```
Settings          Customize >  Systems >  Collection >  Updates >  About >
  Customize       Theme (Room (Day), Room (Night), PSX3D, Simple) | Hands > (dev switch roomhands)
                  | FF keys | Rewind keys (New) | Touch buttons | Auto-dim bottom  <- the shared shortcuts. one home
                  | Clear all drawings
  Systems         one row per registered system with settings (PlayStation, Game Boy Advance, Game Boy / Color; NES)
    <system>      its rows under red headings (Picture, Controls, Saves, Cartridge, Cheats), then More: Advanced >, Help
      Advanced    the rows the adapter marks advanced (PS1: Speed, Compatibility, Troubleshooting), Help
  Collection      Games folder | Import again from PSX3D
  Updates         the update page (Ask first / Automatic / Off, Check now, What's new)
  About           Credits | How to install | Welcome (when the welcome tour is built in)
```

- Open a game's settings from its Options or from Pause. Game Boy and NES now have Button mappings
  and Cheats in the game's Options too. While playing, open Controls or Cheats directly from Pause.
- B goes up one level (from the top list or a game's list it leaves Settings); tapping the title does the same.
  Each page reopens on the row it was left on. L / R jump to the previous / next section on a system's list
  (L inside a section first goes to its first row); they do not wrap. START opens the focused row's help.
- Y resets only where a scope is: Customize (room style, hands, the shared shortcuts), a system's pages (that
  system, or this game). X restores the focused value (Inherit in a game). On the Button mappings drawing, Y resets buttons and touch controls. In the action list, Y toggles Turbo for game buttons.
- The card's title is the page ("Settings", "Customize", "PlayStation", "Advanced"); the room's oscilloscope
  shows where you are ("PlayStation · Picture": on a system's list, the focused row's section).
- The shared selection component (`ui_mark.h`) marks every notebook card: Room uses a highlighter stroke;
  PSX3D and Simple use their selection color with a narrow edge. No mark for a System value;
  Changed (pencil), Recommended and All systems keep theirs.

## Where a value comes from

The names below are the settings shown in BreadBox. After settings move, global choices
are saved in `Settings/BreadBox.ini`. Some game choices, including PlayStation game
settings, are saved in the game's `Settings.ini`. Older files can remain in `config.ini`,
`config/` and `games/`; systems also keep their own files and caches.

From a game card or Pause, choose **This game** or the system at the top, using Up from the first setting and Left or Right, or tap the side you want.
A game choice wins over a recommended preset, then the player's system setting, then the built-in default.

- **Forced** values are not layered. Only the developer `o:` switch can override
  them, per load.

An explicit game choice stays **Changed** even when its value equals the system value; later system edits do not replace that game choice. X Inherit removes that field's override. The focused help identifies its source.

In **Button mappings**, tap a position on the lower screen in the drawing. New 3DS has two pad positions, Old 3DS and 2DS have four. Both have two editable bar cells. Pause stays fixed. Cartridge systems start with an empty pad, Faster and (when enabled) Rewind. Choose Hide to remove a button or Back to default to restore the inherited choice. Hold Quick save or Quick load for half a second. Lift or slide off to release a button.

Menu and play controls share one side on every model. The theme chooses the side until you change **Touch buttons**. The button side and speed shortcuts are **All systems** preferences. Reset PlayStation defaults and Reset controls preserve them. Shared shortcut edits preserve older per-game shortcut exceptions; the focused card shows **Game exception: …** when that game will still use its own shortcut. Reset settings removes the exception.

Theme is an all-systems choice: Room (Day) (the default), Room (Night), PSX3D, or Simple.
PSX3D and Simple share one list layout with the same places and actions; they differ only in
colors, artwork and fonts. The logical key is `theme` (`day`, `night`, `psx3d`, `simple`);
unknown saved values fall back to Room (Day), and the default is omitted.

## PlayStation rows

- **Screen.** Original, Stretch, Widescreen. In a game,
  Widescreen is listed only when the game has a revision-matched widescreen
  bundle and its preset is not `hidden` (2D games, no fix). The preset
  `widescreen` key decides how it is offered:
  - `on`: offered; follows the all-games Screen choice.
  - `warn`: offered with the note "Widescreen can lower the speed on Old 3DS.";
    follows the all-games choice.
  - `off`: offered with the note "Widescreen lowers the speed a lot on Old 3DS.";
    the all-games Widescreen choice does **not** apply. Only an explicit
    per-game choice turns it on.
  - `hidden`: not offered (it cannot work).
  In the library, Widescreen means "use widescreen in games that have a fix".
- **3D** (New 3DS only; per game like the other Display rows): Screen depth
  (default) or Real 3D (experimental). The slider still turns 3D
  on and off and sets the strength in both. Tip: "Real 3D is experimental:
  slower in busy games." The value reads "Real 3D (experimental)". Old 3DS has no row: this build draws no game 3D there (`stereo` is
  forced off on Old). Screen depth would be the cheaper style on Old, but it
  still draws a second top picture every frame and has never been speed-gated
  on the Old, so it is not offered.

- **FPS counter.** Off, FPS or Detailed (game speed and pictures per second).
- **Controller.** Digital or Analog DualShock.
  Games that switch the pad themselves still do. The preset key `controller`
  sets the default for games that support analog but do not switch the pad.
  Unlike other control rows it uses the technical layer order (see Where a value comes from), because
  the right value depends on the game. Touch L3/R3 and the Old touch stick
  continue to follow analog mode.
  If the controls don't respond after loading an older save state, switch Controller to Analog and back to Digital once.
- **Touch buttons** in Customize moves the menu bar and play buttons together. Pads and sticks use the other side.
- **Auto-dim bottom** is Auto by default: off for PlayStation and on for every other system, except in a game with mapped touch buttons. A game choice takes priority over a system choice, which takes priority over the app-wide preference in Customize. When on, after 15 seconds without touch the screen fades to black and its backlight switches off. The original 2DS shares one backlight so it only fades. The first touch wakes the screen.
- **Memory cards.** Per game, per disc, shared or off. A change takes effect on the next game start.
- **Rewind** (New only, game only). It needs free memory
  and shows "Unavailable" when that runs out. The preset key `rewind` keeps
  only its Old 3DS meaning (impossible there). On New it is a plain choice,
  default **On**.
- **Frameskip.** Off or Auto; Auto keeps
  the 15 pictures/s floor.
- **Game CPU speed.** Auto = 57 (the real PS1). New 3DS presets set measured
  values (CTR 75, GT2 Arcade 80, SH 100, NFS 80). Help text: "Higher can raise
  the picture rate on New 3DS; on Old 3DS any change usually slows the game."
- **BIOS** (first row of Compatibility; a system value and a per-game override). Automatic (the default),
  Built-in, or one of the BIOS files in the BIOS folder or in its `ps1/` and `gba/` folders (one level down, only that
  system's files; the same file in both places is one choice), each by name from its checksum, for example
  "SCPH-1001 (USA, 2.2)". A file with no known checksum (a modified or translated BIOS) shows its own file name, for
  example "SilentHill.bin (Japan, 3.0)", so two of them can be told apart. Automatic is what the core did before this row existed: the file that fits the disc's
  region, else any file, else the built-in BIOS. A choice only decides how a game starts from the beginning: a
  Continue point or postcard holds the BIOS it was made with and keeps it. If the picked file is no longer on the
  card the game starts on Automatic and says so. If a search stops early, BreadBox checks the recorded file
  directly and says the search was incomplete if it still needs to fall back. The BIOS list is cached in
  `config/firmware-index`; with a current list, a launch reads only the file it uses. The setting names are `core.pcsx_rearmed_bios` (all games) and `o.bios` (one game): `auto`, `HLE` (Built-in) or the file's CRC-32 in eight hex digits, never a file name. BreadBox saves them in the locations described above. The
  core's own `bios` option stays forced to auto.
  On both systems, press A to open the list, A to choose, or B to cancel. Left and Right still step through choices.
  Files appear in name order (T-2 before T-10). B during the search shows the files found so far.
  The top screen shows the highlighted name in full. The list shows up to 128 files per system and says when more were found or the search was incomplete.
  Paths under the BIOS folder must fit in 63 UTF-8 bytes. Identical copies share one saved choice.
  Start the game from the beginning to use a change.
- **Compatibility** group. These are PCSX's hacks and accuracy switches, ordered
  from "usually harmless" to "experts only". Each keeps its existing help text
  and impact line (options.c `notes[]`). Their defaults are the general correct
  value per console. Presets set them per game only after a test on that console
  shows a gain (see Defaults and presets).

## Game Boy Advance rows

GBA picture choices use the system default and an optional per-game override.
X Inherit removes a game's explicit choice; Y resets this scope. Existing saved
`smoothing`, `color_correction` and `frame_blend` values keep their meaning.

- **Screen size.** Original is pixel-exact at 240×160, centered. Fit (default)
  keeps the 3:2 shape at 360×240. Stretch fills 400×240.
- **Filter.** Sharp (default) keeps pixel edges; Smooth uses linear scaling.
  Original screen size avoids the uneven pixel widths of fractional scaling.
- **Color.** Original (vivid), the unchanged default, keeps cartridge colors.
  Corrected uses the existing GBA LCD correction. Soft mixes Original and
  Corrected equally. Bright lifts midtones while preserving black and white.
  Old `color_correction=0` means Original; `1` means Corrected. Unknown color
  values fall back to Original. Colors use a table generated when the choice
  changes, applied during texture upload without another CPU picture pass.
- **LCD ghosting.** Off (default) or On. On mixes the current and previous
  pictures equally on the GPU, restoring effects that flicker to imitate
  transparency. Moving edges can look softer. Each 3D eye has its own history;
  the first picture after a change is shown without a blend.
- **FPS counter.** Off, FPS, or Detailed, on the bottom screen.
- **Button mappings.** The shared controls card; while playing it is in Pause.
- **Rewind.** On by default on New 3DS, when memory is available.
- **BIOS** (under Compatibility, last on the list). Automatic (`gba_bios.bin` if it is on the card, else the built-in
  BIOS), Built-in, or a file from `bios/gba/` or `bios/gba_bios.bin` by name. Per system and per game, the file is identified by its CRC-32;
  older files use `config/gba-bios.ini` and `games/gba/<game>-bios.ini`. A missing, changed, or invalid
  chosen file uses Built-in. Cartridges the core forces onto the
  built-in BIOS ignore it. Postcards and Continue points use the BIOS they were made with when available.
  BreadBox can translate supported save states to the built-in BIOS. For older points that don't record the
  BIOS, BreadBox uses Automatic when the saved CPU can run safely on either BIOS. If the saved CPU depends
  on firmware it can't identify, BreadBox keeps the original progress and refuses to resume.
- **Sunlight.** Only for solar-sensor cartridges, 0 (Covered) through 10 (Bright),
  default 5 (Daylight).
- **Cheats.** Per game; while playing they are in Pause.

The 3D slider continues to control layer depth with every picture choice.

## Game Boy and Game Boy Color

On a console with a 3D screen, the slider controls the depth of backgrounds,
windows and sprites. The picture is mono with the slider down, during rewind,
or when a frame cannot be layered. Postcards use the mono picture.

## Defaults and presets

`assets/romfs/presets/defaults.ini` holds every PlayStation setting and every
fixed (forced) value, per console. Each released `defaults_version` is kept
unchanged in `tools/presets/defaults-history/<N>.ini`, and `tools/presets/check.py`
requires `defaults.ini` to equal the history file of its version, so changing a
default means a new version and a new history file.

- A preset file gets `tested_with = <N>` per console, in `[old]` / `[new]` or
  in common for both. It means: "the values in this file were tested on this
  console with defaults N; every option it doesn't set was at its defaults-N
  value."
- `tested_with` also drives the Advanced header. The legacy `curated`
  field is retired: the checker warns about it and the runtime ignores it.
- Presets stay sparse. The checker's existing rule still applies: no key equal
  to the current default, unless it pins (below).

The build check (`tools/presets/check.py`, run by `make` and CI): for every preset file `P` and console `C` with `tested_with = N` while the
current version is `M > N`:

1. Diff `defaults-history/N.ini` against `M.ini` for console `C`, including
   `[forced.C]`.
2. For each **technical** option that changed: `P` must either set it
   explicitly in `C` (a *pin*, allowed to equal the old default and marked
   `<key>.source = pinned at defaults N`), or `P` must be retested, meaning
   `tested_with` is raised to `M`. Otherwise the check **fails** and names the
   file, console, option, and old → new value.
3. A changed **forced** value cannot be pinned. Every preset on that console
   must be retested (`tested_with = M`). This is deliberately strict, because
   forced changes affect every game.
4. A changed **taste** default never fails: presets make no taste claims.

The check also fails when:
- `tested_with` is greater than `defaults_version`, or no history file exists
  for it;
- `defaults.ini` keys do not exactly match the menu-row keys plus the forced list;
- a history file changed after it was released (compared with the last
  release tag, like the pack VERSION rule).

Bumping `tested_with` also requires the normal per-file `version` and pack
`VERSION` bump. Test fixtures (`tests/presets/`) cover: a changed default with
a pinned preset (pass), unpinned (fail), retested (pass), a changed forced
value (fail until retested), and a taste change (pass).

## Forced and removed options

### Core options (`pcsx_rearmed_*`)

| Key | Old default | New default | Fate | Why |
|---|---|---|---|---|
| region | auto | auto | **Force** auto | The disc decides. Forcing NTSC on a PAL disc is a timing hack, not a choice we curate. |
| bios | auto | auto | **Force** auto | The core is always told auto; the frontend's BIOS row (Compatibility) picks the file or Built-in and tells the core which file to load (`systems/ps1/ps1_bios.c`). |
| show_bios_bootlogo | disabled | disabled | **Force** disabled | Boot logo only exists with a real BIOS; it delays start. |
| memcard1 | libretro | libretro | **Setting** (Saves) | User's taste: per-game, per-disc or shared saves. |
| memcard2 | shared | shared | **Setting** (Saves) | as above |
| cd_readahead | forced 256 (0 under HBL) | 256 | **Force** 256 both (0 under HBL on Old) | Old: CTR CD reads 1.3→0.35 ms/frame. |
| drc | enabled (auto via Luma) | same | **Force** | Chosen by SVC access. The slow-mode notice explains when it is off. |
| drc_thread | disabled | disabled | **Force** | already forced (`locked[]`) |
| psxclock | auto | auto | **Setting** (Advanced) | Real per-game value (New overclock presets). |
| dithering | enabled | enabled | **Force** enabled | cost about 0 measured; Off bands SH fog. "Always" (force) also goes. |
| gpu_thread_rendering | forced disabled | forced enabled | **Force/console** (unchanged) | Old: syscore 30% slices made drawing wait (25 vs 36 fps). New: GPU worker +2.7–3.0% in SH, CTR, R4 (Crash even). |
| frameskip_type | auto | auto | **Setting** (Advanced, "Frameskip") | Real per-game choice; Off/Auto only. |
| frameskip_threshold | 33 | 33 | **Remove** (already retired) | Off/Auto only |
| frameskip_interval | 2 | 2 | **Force** (internal) | Used only for fast-forward / legacy policy |
| display_fps_v2 | disabled | disabled | **Force** | PSX3D has its own counter |
| display_info | disabled | disabled | **Dev** (switch `debug`) | Troubleshooting only |
| fractional_framerate | auto | auto | **Force** | Frontend paces frames |
| alt_flip | auto | auto | **Setting** (Compatibility) | Per-game fix |
| rgb32_output | disabled | disabled | **Force** | Frontend draws RGB565 |
| scale_hires | enabled | enabled | **Force** | 240-line screen |
| gpu_slow_llists | auto | auto | **Setting** (Compatibility) | Per-game fix |
| show_overscan | disabled | disabled | **Force** disabled | Overscan would not fit the 400-px screen with Original framing. |
| screen_centering, _x, _y, _h_adj | auto | auto | **Force** auto | The game's own display position (gpulib "auto": pictures within 8 px of the middle are centered). `systems/ps1/display.c` shows the field like a TV: short pictures get black borders, 480i is two lines per row, PAL shows a 240-line window. Same in every screen mode. |
| neon_*, gpu_peops_*, gpu_unai_* | — | — | **Remove** (not built) | No such renderers on 3DS (`hidden_prefix`); the unai prefix is a leftover from the Software renderer removal. |
| show_gpu_peops_settings, show_input_settings | disabled | disabled | **Force** | RetroArch menu folding |
| spu_reverb | disabled | forced enabled | **Force** On, both | The PS1 has it. On Old 3DS it costs about 0.8% game speed on average in the heavy scenes. |
| spu_interpolation | forced simple | forced gaussian | **Force/console** (unchanged) | Gaussian costs real time at 268 MHz. |
| nocdaudio | enabled (music on) | enabled | **Force** on | Off just removes music (dynarec-speed2 survey: removes audio, no real gain). |
| noxadecoding | enabled | enabled | **Force** on | Off removes voices/music; same survey. |
| spu_thread | forced enabled (syscore granted) / disabled under HBL | forced disabled | **Force/console** (unchanged) | Old GT2 27.0→27.8, Crash +3%; New: it would share core 2 with the GPU. |
| analog_axis_modifier | square | square | **Setting** (Controls) | Feel of the stick: taste. |
| vibration | — | — | **Force** off | No rumble motor |
| analog_combo | l1+r1+select | l1+r1+select | **Setting** (Controls) | Taste; some games use the default combo. |
| multitap | disabled | disabled | **Force** | One player per 3DS |
| negcon_*, input_sensitivity, crosshair*, konamigun*, guncon* | core defaults | same | **Force** | No such controllers or lightguns on 3DS |
| icache_emulation | enabled | enabled | **Setting** (Compatibility) | Some games need it; some run faster without |
| exception_emulation | disabled | disabled | **Setting** (Compatibility) | as above |
| 3ds_appcputime | syscore % (30) | 35 (unused) | **Force/console** (unchanged) | `MaxCpu` 30%: 50/80% starve the system |
| cd_turbo | disabled | disabled | **Setting** (Compatibility) | Per-game: Crash 1 loads faster; NFS −7% |
| nocompathacks | disabled | disabled | **Setting** (Compatibility) | Experts only |
| nolddelay | disabled | disabled | **Setting** (Compatibility) | Tekken gain now exact in the dynarec; keep for odd games |
| nosmccheck | disabled | disabled | **Setting** (Compatibility) | Breaks SH boot |
| gteregsunneeded | **enabled** (o3ds table) | disabled | **Setting** (Compatibility), per-console default | Measured faster on Old 3DS; the two work together |
| nogteflags | **enabled** | disabled | **Setting** (Compatibility), per-console default | as above |
| nostalls | disabled | disabled | **Setting** (Compatibility) | Per-game trade: CTR +2.2/+6.3%, R4 +2.1%, NFS −7%, SH garage −4% |
| psx3d_widescreen | 0 | 0 | **Force** (internal) | Widescreen only through bundles |
| psx3d_stereo | disabled | slider up in a game | **Force** (internal) |  |

Saved values for forced or removed options:

- `config.ini` `core.<key>` and `games/*.ini` `o.<key>` entries for forced or
  removed options are **ignored** on load and dropped on the next save (the
  sparse save never writes them). A player who had set "Disc music Off" gets
  music back. This is intended.
- `show_all_settings`, `audio_stretch`, `fast_forward` / `preset_fast_forward`,
  `stereo`, `sounds`, `music`, the all-games `psx3d_auto_floor` and per-game
  `o.auto_floor` are dropped the same way. The per-game `stereo`,
  `audio_stretch` and `fast_forward` lines in `games/*.ini` are ignored.
- A per-game `preset_widescreen=1` (written by the old Show-all override)
  becomes an explicit per-game Screen = Widescreen.
- Old 3DS players who set `gteregsunneeded`/`nogteflags` keep their choice:
  those remain settings.
- A migrated file is rewritten only when a setting changes.

Developer switches (`switches.txt`, remote `load`/batch): these stay developer-only. They never appear in the menu and are never saved.
A release build ignores the file and the launch arguments altogether. Every other build reads (devswitch.c restores them before local play):
`remote token=`, `stats`, `noskip`, `frameskip=`, `fs1`, `fs3`, `clock=`, `cdra=`, `state=`,
`slider=`, `stereo=`, `pmu=`, `gldbg=`, `vramdump=`, `record`/`record_seconds=`,
`replay=`, `nosputhread`, `nogputhread`, `acap`, `prof`, `aa`, `sbs`, `showright`, `gpu_async`,
`gpu_flush`, `pmuphase`, `pmuclass`, `rtfs*`, `ff`, `floataudio`, `frontend`, `fsmart`,
`wsbundle`/`wsscreen=`, `o:<core option>=<value>` (any core option per load,
including forced ones, for A/B tests), and `o:auto_floor=N`.

`autosavetest=N` (a periodic auto-save into numbered slot 9, for tests) exists only in builds made with `BB_AUTOSAVE_TEST` (`make cia-development VERSION=<test number> EXTRA_DEFS=-DBB_AUTOSAVE_TEST`); a release image that contains it fails the release check.

`oldmode` is a startup token for private `make cia-development BB_OLDMODE=1`
builds. Add it to BreadBox's `switches.txt` alongside the existing remote
authorization on a New 3DS. Status keeps the physical console model and reports
the mode, measured CPU clock, requested syscore share, chosen core, and measured
core 1 headroom. Restart the app after changing the file.

Rule: a forced option may still be overridden **per load** with `o:` for tests.
That keeps the A/B workflow intact and is invisible to players.

## Tests

`bash tests/settings/spec.sh` (part of the host suite) builds the PlayStation
settings model with the core's real option table and the real `defaults.ini`,
walks it in eight contexts (Old and New × library, game without tested settings,
game with tested settings, game with `widescreen = off`) and compares the rows
with the blocks below. It also fails when the core registers an option that has
no row in the core options table, when a forced key appears in the menu, or when
`defaults.ini` disagrees with the forced block.

The menu code it walks is a frozen copy of the earlier PlayStation settings menu
(`tests/settings/fixtures/v1-r2/`), so the blocks below describe that model: its
page names (Display, Controls, Saves, Advanced) are the sections of PlayStation's
list today. The current pages, layout and navigation described at the top of this
page are not covered by this test. The frozen Bottom-screen buttons entry below is historical. Today **Customize → Touch buttons** uses only `action_rail_side` on both models.

Row format: `page | label | key | values (first = shown order) | Old default | New default | consoles | scope | layer`.
`consoles`: both/old/new. `scope`: all = library and game; lib = library only;
game = game only. `layer`: taste or tech (see Where a value comes from). Values use the labels the
player sees.

```settings-menu
Display | Screen | screen | Original, Stretch, Widescreen | Original | Original | both | all | taste
Display | Smoothing | smooth | On, Off | On | On | both | all | taste
Display | FPS counter | show_fps | Off, FPS, Detailed | Off | Off | both | all | taste
Display | 3D | stereo_style | Real 3D (experimental), Screen depth | - | Screen depth | new | all | taste
Display | Theme | theme | - | Room (Day) | Room (Day) | both | lib | taste
Controls | Button mappings | > | - | - | - | both | all | taste
Controls | Controller | controller | Digital, Analog | Digital | Digital | both | all | tech
Controls | Analog | analog_combo | Off, L1+R1+Select, L1+R1+Start, L1+R1+L3, L1+R1+R3, L3+R3 | L1+R1+Select | L1+R1+Select | both | all | taste
Controls | Stick response | analog_axis_modifier | Square, Round | Square | Square | both | all | taste
Controls | Bottom-screen buttons | touch_click_left | Right side, Left side | - | Right side | new | all | taste
Saves | Memory card 1 | memcard1 | Per game, Per disc, Shared, Off | Per game | Per game | both | all | taste
Saves | Memory card 2 | memcard2 | Per disc, Shared, Off | Shared | Shared | both | all | taste
Saves | Rewind | rewind | Off, On | - | Off | new | game | taste
Advanced | Frameskip | frameskip | Off, Auto | Auto | Auto | both | all | tech
Advanced | Game CPU speed | psxclock | Auto, 30 … 100 | Auto | Auto | both | all | tech
Advanced/Compatibility | Flicker fix | alt_flip | Auto, Early, Late | Auto | Auto | both | all | tech
Advanced/Compatibility | Safe drawing | gpu_slow_llists | Auto, Off, On | Auto | Auto | both | all | tech
Advanced/Compatibility | Faster disc loading | cd_turbo | Off, On | Off | Off | both | all | tech
Advanced/Compatibility | Simpler CPU timing | nostalls | Off, On | Off | Off | both | all | tech
Advanced/Compatibility | Simplify CPU loads | nolddelay | Off, On | Off | Off | both | all | tech
Advanced/Compatibility | Faster 3D calculations | gteregsunneeded | Off, On | On | Off | both | all | tech
Advanced/Compatibility | Simpler 3D clipping | nogteflags | Off, On | On | Off | both | all | tech
Advanced/Compatibility | Skip code safety checks | nosmccheck | Off, On | Off | Off | both | all | tech
Advanced/Compatibility | Accurate CPU cache | icache_emulation | On, Off | On | On | both | all | tech
Advanced/Compatibility | Accurate CPU errors | exception_emulation | Off, On | Off | Off | both | all | tech
Advanced/Compatibility | Disable automatic game fixes | nocompathacks | Off, On | Off | Off | both | all | tech
Advanced | Reset to recommended | - | - | - | - | both | tested | tech
```

Values are compared as a cycle (the order Left/Right steps through them). In a
game without a widescreen fix, Screen offers only Original and Stretch. Scope
`tested`: only in a game with tested settings on this console.

Top level of the frozen model:

```settings-home
library | Display, Controls, Saves, Advanced, Games folder, Reset all settings
game | Display, Controls, Saves, Advanced, Reset this game
```

Advanced page header lines (exact text):

| Context | Text |
|---|---|
| In a game **with** tested settings on this console | **"This game has tested settings. Changing them can slow it down or break it."** Rows set by the preset show `P`. Bottom row: **Reset to recommended**. |
| In a game **without** tested settings on this console | Small line: **"This game hasn't been tested yet; these are the standard settings."** No warning and no Reset to recommended row. |
| Library (all games) | Small line: **"Games with tested settings keep their tested values for these options."** |

**Reset to recommended** (with confirmation) removes this game's overrides of
Advanced options only.

Forced values per console (must equal `[forced.*]` in `defaults.ini`):

```settings-forced
sounds | on | on
music | on | on
stereo | off | real
region | auto | auto
bios | auto | auto
show_bios_bootlogo | off | off
cd_readahead | 256 | 256
drc | on | on
drc_thread | off | off
dithering | on | on
gpu_thread_rendering | off | on
frameskip_interval | 2 | 2
frameskip_threshold | 33 | 33
display_fps_v2 | off | off
fractional_framerate | auto | auto
rgb32_output | off | off
scale_hires | on | on
show_overscan | off | off
screen_centering | auto | auto
show_input_settings | off | off
spu_reverb | on | on
spu_interpolation | simple | gaussian
nocdaudio | on | on
noxadecoding | on | on
spu_thread | on | off
vibration | on | on
multitap | off | off
3ds_appcputime | 30 | 35
audio_stretch | on | on
fast_forward | on | on
auto_floor | 15 | 15
```

Themes:

```settings-themes
Room (Day)
Room (Night)
PSX3D
Simple
```
