# BreadBox code map

BreadBox is the 3DS product (PS1, GBA, Game Boy and Game Boy Color; experimental NES), built with devkitARM,
libctru, citro2d and citro3d. Main stays on `trunk`; work in a branch/worktree.
PSX3D is retired: `APP=psx3d` is rejected. Its core hooks, `PSX3D_*` paths and
one-time import from `sdmc:/3ds/PSX3D` remain live BreadBox compatibility code.

## Where things live

- `app/ui/`: `main.c` lifecycle, room/library, shared `components/*.inc` and
  `ui.c` drawing; `components/value_card.inc` pages long focused values; `app/ui/bb_text.c` (`bb_text.h`) reads the player-facing description texts, one `key=text` file `assets/romfs/text/en.txt` (a row's key plus `.value` is that value's own line; another language is another file there), when Settings, the hotkey and cheat pages open; `components/desc_box.inc` is the top-screen description box (`ui_desc_box`: the selected setting's, cheat's or mapping's description on a paper slip along the foot of the screen; the hang tag is the game's alone).
  `bb_save.c` owns battery/RTC sessions; `bb_final.c` owns
  immutable final files through retry/discard, including PS1 cards and Continue
  (one writer; per path the newest wins).
  `safefile.c`, `save_writer.c`, `history.c` provide atomic files and backups. `postcard_files.c` verifies history copies
  before tossing or restoring a postcard and recovers interrupted Toss journals at startup.
  `postcard_fill.c` reads one board card off the menu thread and drains the read on suspend.
  `bb_pause.c` is the shared pause card and Continue question; `folder_peek.c`
  the folder picker's shallow look for games in the 3DS's own root folders.
  `welcome.c` is the first-launch welcome's flag (`welcome` in config.ini) and
  words; `config_scope.c` checks scoped settings reads and backup recovery.
  `config_recovery.c` presents the shared questions if settings cannot
  be read at startup. `home_welcome.inc` tours the room with it (`bb_welcome_open()` for
  Settings > About > Welcome; dev `ui welcome`). `whatsnew.c`/`whatsnew_model.c`
  track seen releases in config.ini; `whatsnew_ui.c` and `components/whatsnew.inc`
  scroll the shared ruled card with `card_scroll.c` (list repeat/motion, whole-row
  drag targets). `tools/build/changelog.py` generates its RomFS asset from CHANGELOG.md, loaded by `whatsnew_asset.c`
  (test `whats-new`; measured fit in `tests/ui_fit/card_lines.py`).
  `notice_bar.c` draws the shared screen-depth information footer on the top screen.
  `include/breadbox/page_routes.inc` defines the direction and sound of each menu route.
  Controllers call `ui_page_navigate` and draw through `ui_page_present`. `page_turn.c` owns the
  snapshots, `page_turn_model.c` owns timing and shape, and `page_curl_draw.c` draws the curl.
  `UI_PAGE_TURN_*` tokens live in `ui_style.h`. Host suites `page-turn` and `page-turn-faults`
  cover the model, the routes, and the snapshot lifetime. PSX3D's animation scale is zero.
  `place_cards.c`: the room cards' lines.
  `home_model.c` owns the shared home places; `home_view.c` the home's moves to a place and back (the Room glides, the list themes arrive at once); `library_model.c` owns catalog
  identity, order, favorites, history and launch; `shelf_geometry.c` adds room package dimensions from the one
  table of retail boxes, `include/breadbox/bb_packages.h` (a row per kind of box; a system points its `.package` at its rows).
  `shelf_frame.c` holds the box rules that need no screen: a game's table row, the held box's camera, a cover that
  is never stretched, a spine title that is never cut (host test `shelf-frame` walks the whole table).
  `postcard_palette.c` resolves shared save-board colors;
  `doodle_model.c` is the player's drawings on the pages (stroke lists, one crash-safe file per page under `doodles/`,
  drawing mode's input; host test `doodle`), `doodle.c` (look: `components/doodle.inc`) shows a page's drawing
  between the paper and its words, the pencil in the sheet's corner and drawing on the page;
  `ui_follow.c` keeps one repeat press while the shelf box comes out and applies it when the transition ends.
  `ui_guard.h` times destructive questions. They wait 560 ms from the first fully visible frame before A, X or Y counts. A page change, a curl or a stall over 500 ms restarts the wait. B is available immediately. Ordinary questions use the release latch alone. `tests/ui_confirm` lists the confirmation call sites by class.
  `library_touch.c` owns shared system and game touch targets; `ui_prose.c` keeps one wrapped text for the Room prose sheet; `ui_marquee.c` is the shared one-line scrolling text (holds and speed in ui_style.h); `shelf_card.c` (drawn by `components/shelf_card.inc`) is the Room game card: the row as one-line bars, the selected game's play time and last day, and the letter tabs with their touch targets;
  `library_actions.c` publishes the common library controls; `look_fonts.c` loads menu fonts.
  `list_scene.c` is PSX3D's moving top-screen backdrop (sky, sun, palms, rolling grid; made on first use, released before a game);
  `list_look.c` and its component draw PSX3D/Simple from that same state (their game list plays on A: no box is taken out), with `look_theme.c` selecting
  artwork/font and `theme.c` supplying all shared screen colors.
  `look_style.c` (component `look_style.inc`) paints the list themes' rules, selection and bar words; the shared
  card, bar, list, postcards, tag and pause picture branch on `theme_is_room()` to use it (one implementation per screen).
  `library_letters.c` is the A-Z index (L/R letter jumps); `letter_strip.c` draws and hits its letters for every theme.
  `ui_terms.h` holds words with a per-theme term (postcard / state); `ui_help.c` the long-help pager.
  Development-only `ui_trace.c`/`ui_trace_views.c` publish menu observations;
  `tests/look_equivalence` compares scripted production controllers across looks,
  including the PS1/GBA settings adapters, scoped files and both postcard browsers.
  `home_empty.c` owns the empty collection. `home_presentation.c` draws the startup lamp and supplies shared home text.
- `app/settings/`: the Settings pages (one list per page, a page stack; adapters own the rows);
  `app/ui/ui_questions.c` handles question input and navigation. `app/ui/ui_dialog.c` draws and paginates them. Room places, lists, prose and media all use the sheet in
  `app/ui/ui_card.c`; it owns the paper, title, lines, row highlight and action-bar clipping. `ui_card_slide.c`
  follows the selection from row five and exposes the sheet's foot at the end. `card_notice.c` supplies the notice strip and shared tilt.
  The card entries reserve the original cold section size in `ui.o`; their implementations link late;
  `app/ui/ui_mark.c` the selection highlighter (`ui_mark.h`, masks from `tools/ui/mark_masks.py`);
  `app/ui/ui_font.c` where the loaded fonts' letters stand (`UI_PAPER_TOP` puts text on ruled lines with any font; test `tests/text_baseline`);
  `app/services/`: `app_version.c` (is this the installed release CIA? keys What's new), updater (`update_pending.inc` keeps accepted downloads across starts;
  the cold menu turn in `breadbox_import_ui.c` advances staging), sharing and `covers_fetch.c` (the cover lanes: one worker thread
  and curl connection each, two on the Old 3DS and three on the New; HTTP, cache files, the order the two thumbnail sources are asked in,
  the lanes' state lives in one heap block (`covers_core`); `covers_fill.c` is the background fill that fetches the shelf's `covers_hint` wish
  list nearest the selection first while one lane stays free for the cover the player waits for and no two lanes fetch one cover key;
  `covers_release_gpu` ends the extra lane threads, frees every curl handle, the TLS sessions and the wish list before a game; host tests
  `covers-lanes` (also under TSan: `COVERS_SANITIZER=thread`), `covers-worker`, speed bench `tests/app/covers/bench.py`);
  `app/ui/covers.c` the cover API and textures, `covers_match.c` cover names (host test `covers-match`),
  shared state in the private `covers_internal.h`; `covers_wait.c` drains workers for transitions (host test `covers-lifetime`)
  and services lifecycle cancellation (host test `launch-wait`).
  `app/ui/cover_wait.c` paints the three pencil dots on a case face whose cover is on its way (host test `covers-wait`).
  `platform/3ds/bb_menu_release.c` releases menu backdrops and release notes only after a successful drain;
  `app/ui/statsview_release.c` gives back the overlay's text buffer at launch.
  the platform restores them after a game. `bb_launch_wait.c` uses one launch
  deadline for the cover, import, update, save and index workers and the menu GPU queue. The GBA adapter snapshots claimants before the index shuts down. The shared title font stays loaded for game and pause screens.
- `platform/3ds/`: device boundaries, video, audio, input and networking.
  `bb_oldmode.c` supplies the private benchmark build's startup Old-model
  policy, clock measurement and SDK wrappers.
  `bb_platform_saves.c` routes the shared save questions and distinguishes
  a suspended menu from a process that is closing.
  `renderqueue.c` guards frame dispatch against APT close and retires existing texture readers
  before the shared retro runner releases its picture textures (`tests/c3d_abi/queue_close.c`).
  `include/breadbox/video_close.h` supplies the APT and GSP check for GPU work.
  `renderqueue_usage.h` computes command-buffer occupancy (test `c3d-abi`).
- `systems/<id>/sys_<id>.c`: system descriptors behind `bb_system.h`.
  `systems/common/retro_host.c` owns libretro callbacks/core validity;
  `retro_ctr.c` is the shared runner. Experimental GB/GBC uses Gambatte in
  `systems/gb/core/`, with cartridge validation in `gb_cart.c` and core options
  and RTC in `gb_retro.c`; its palette setting, `BB_GB_NEW_ONLY` / `BB_GB_BETA`
  variants and tests are described in `systems/gb/PROVENANCE.md`,
  `tests/system_conformance/` (session arena test) and `tests/gb_blipper/`.
  `core/libgambatte/include/bb_gb_state_format.h` describes the state size change
  the save service uses to recognize earlier Game Boy postcards.
  The core allocates only from a per-launch arena (`systems/gb/gb_mem.c`; the
  build renames its calls, `tools/build/core_memory.py`): see `docs/dev/gb-memory.md`.
  Fit checks use the room at launch, not the library's: menu art is freed first, so Game Boy builds' dev remote
  `status` reports `launch_linear_largest` / `launch_heap_largest` (largest blocks at the last launch,
  `app/ui/bb_memprobe.c`; Old 3DS about 10.1 MB linear at launch against about 4 MB in the library).
  Game Boy builds also compile `BB_RETRO_SPEED` code (the Makefile sets it per object, so default builds are unchanged):
  `retro_speed.c` (fast forward / rewind key rules for `retro_ctr.c`), `retro_rewind.c` (the history; its one-block form
  makes no allocation while playing), `retro_rewind_host.c` (a core's state calls and the history's one block),
  the FF / Rewind key rows of `bb_controls.c`, and `tests/gb_speed`.
  The core is not linked into the app: `tools/build/core-loadable.py` links it on its own at the executable
  arena's first page, `systems/gb/gb_blob.c` loads `romfs:/cores/gb.bin` per launch and checks its header
  (`include/breadbox/core_blob.h`, test `core-blob`): see `docs/dev/loadable-core.md`.
  The `gb-banking` host suite generates its own mapper ROMs and loads pre-fix
  postcard payloads. The extended Mooneye checks use `tests/gb_cart/mooneye.sh`
  with a caller-supplied ROM directory.
  Gambatte captures stereo rows in `video/ppu.cpp` and composes them in
  `video/bb_stereo_row.h` into the finished right eye; `gb_stereo_cpu.c` uploads it as one linear texture
  (`BB_GB_LAYER3D_GPU=1` builds the PICA compositor `gb_stereo_gpu.c` instead, which hangs on hardware). Both are
  owned by `gb_stereo_ctr.c` (cadence: 60 or 30 pairs, or flat with a retry after a calm stretch) and shown by
  `retro_ctr.c`. It is built with Game Boy by default; `BB_GB_LAYER3D=0`
  leaves it out (flat picture); `tests/gb_layer3d_off/` and `tools/layout/check-gb-layer3d.py` hold both.
  `tests/gb_host/` exercises the layer and mono paths.
  `tools/build/coremk.py` reads a core's `core.mk` (`RESTORE_DATA`, see
  `docs/dev/libretro-host.md`). PS1 runs in `systems/ps1/emu.c`,
  `systems/ps1/ps1_messages.c` routes routine BIOS/game-fix notices to the log,
  `atlas_scan_arm.s` selects the oldest full-atlas 2×2 window through the renderer's fixed entry.
  `atlas_search.c` runs the same rolling column scan for native renderer tests.
  `picadirect.c` emits PS1 drawing commands in citro3d order;
  `picadirect_words.h` emits adjacent register writes and `picadirect_uniforms.h`
  checks shader dirty flags. `picadirect_copy.s` copies the aligned draw
  template, and `picadirect_texenv.h` enumerates dirty texture stages.
  The ARM packet and flag tests live in `tests/c3d_abi`.
  `pica_decode_arm.s` decodes unwindowed 32×32 PS1 texture tiles into Morton bands; `pica_decode.c` is its portable host mirror.
  `disc_timing.c` provides opt-in `BB_DISC_TIMING=1` counters (runtime `stats`);
  `disc_thread.c` sets the read-ahead priority during PS1 session setup;
  the vendored disc reader (`core/libpcsxcore/cdriso.c`) keeps one audio track file of a many-file .cue open at a time (test `cue-tracks`);
  `card_question.c` asks about an unreadable memory card before a game runs,
  `ps1_pad.h` suppresses automatic analog enable; `statefile.c` settles loaded
  pads; `state_ext.c` (and `state_ext_gpu.c`) saves and puts back what the core's state leaves out
  or changes on load (card flag, counter phase, CD drive, MDEC, GPU interrupt), checked by
  core suite `state_restore` and the ROM-based `tools/state-replay/check.py`;
  `ps1_timing.c` gives every disc the console frame length at disc detection, and `presets.c`
  settles resets at the BIOS-initialized log callback;
  `library.c` the PS1 list, cache and index import, `ps1_disc_groups.c` titles and
  disc groups, `ps1_library_import.c` .cue/.m3u references (private `ps1_library.h`);
  a system's `components/*.inc` are its drawing parts;
  GBA runs in `systems/gba/gba.c`; `gba_cart.c` verifies cartridge contents
  on first launch or a changed file key. `gba_cart_launch.c` and `gba_cart_vfs.c` stage first-launch bytes for gpSP.
  `gba_save_scan.c` shares the launch directory inventory between legacy adoption and the battery and Continue checks.
  Repeat launches use the normal paging path. `gba_saveid.c` binds save ownership.
  Home checks the durable file key and the Continue header and owner tag.
  `gba_legacy.c` copies old progress and records what changed after downgrades; `gba_picture.c` presents color/LCD mixing
  through the offscreen helper `gba_picture_mix.h`;
  `gba_alternation.h` detects alternating pictures. `gba_phase.c` keeps one displayed phase in fast stereo.
  `gba_frame_upload.c` uploads normal mono pictures in paired rows
  (host test `tests/gba_upload/run.sh`);
  `gba_color.c` builds the color tables and fuses lookup with texture upload
  (host test `tests/gba_color/run.sh`). `gba_smc.c` selects the qualified
  cartridge policy for ARM RAM translations. `gba-core/arm/ram_ranges.h` tracks
  guest ranges and redirects invalidated native entries back to dispatch,
  including DMA destination spans (`smc_dma_transfer`/`smc_dma_flush`) and
  two per-bank retained marker spans.
  A missing range table or a generation that publishes reused native code falls
  back to a full cache reset.
  `gba-core/arm/native_reuse.h` keeps
  repeat translations in IWRAM-heavy scenes. `gba_jit.c` checks and divides
  the shared executable loan for the GBA core. `gba-core/video_layers.h` orders
  visible backgrounds and sprite priorities for the CPU scanline renderer
  (host test `tests/gba_layers/check.c`). `gba-core/bitmap_effects.inc` shares
  compositing between direct-color bitmap spans and palette-only Mode 4
  (host suite `gba-bitmap-effects`). `core/` and `gba-core/` are vendored engines.
- Cheats: `app/ui/bb_cheats.c` is one game's list (the player's own codes in `<key>.cht`, then the bundled
  ones). The `.cht` is read whole only while a cheats screen is open and a change edits its own bytes in place (one enable
  value, appended lines, the count line); a bundled code that is switched on is written there as the player's own. A
  running game holds nothing of it (`tests/parity` has the byte-exact round-trip corpus); `bb_cheatdb.c` reads the bundled lists
  (`romfs:/cheats/{ps1,gba,gb}.bbc`, made by `tools/cheats/pack.py` from a libretro-database checkout: PS1 by
  file name, GBA by game code, Game Boy / Color by the CRC-32 of the ROM). `bb_feature_ui.c` shows the focused
  cheat's kind and whole description on the top screen's hang tag. Host tests: `tests/cheatdb`. License (CC BY-SA 4.0, not GPL) and how to rebuild the files: `docs/cheat-data.md`.
- `include/breadbox/`: system contracts, shared style tokens and one header per
  shell module (`app_config.h`, `platform_video.h`, `ui.h`, etc.); `ui_words.h`
  holds the words every system says alike (postcards), defines only.
  `ps1_hooks.h` holds the only PS1 calls the shell makes. Include paths are per
  layer: systems/ sees include/breadbox and systems/common, only the shell also
  sees app/ui and platform/3ds (`tools/architecture/include-graph.py`).
  `bb_registry.h` declares the registry; `tools/build/systems-table.py` generates
  its table from `SYSTEMS` in `apps/breadbox.mk`.
  `tools/build/title-version.py` generates `include/breadbox/title_version.h`
  (encode/decode/text); Share shows CIA versions with it (test `share-room`).
  `source-epoch.py` invalidates timestamp-bearing objects when the epoch changes;
  `jobs.py` preserves caller jobserver tokens and bounds standalone core builds.
  `gate-record.py` validates structured local CI receipts from the fixed runner;
  `host-tests.sh --list` is its suite manifest, and `summary.json` records suite results.
  `tests/layout_baseline/build_contract.py` checks these build contracts;
  real-ELF controls in `check.py` run in the CI layout stage.
- `app/ui/room_*.c`: the room main menu (`room_bbr.c` portable BBR v4 tables,
  styles, camera and library case; `room_scene.c` GPU draw and final dither pass;
  `room_walls.c`/`room_board.c` the poster and corkboard). Room lighting is Day/Night; `theme.c` also supplies PSX3D/Simple; the room file is `assets/romfs/room/room.bbr`.
- `app/ui/shelf_scene.c`: the room's Library (camera, visible spines, the case in the hands,
  case backs, top screen); `shelf_scene_spines.c` the close-up spine atlas and its bake, `shelf_scene_title.c` the title on a spine, `spine_caps.c` the PlayStation spine capitals (metrics `spine_caps_font.h` and 4-bit coverage `assets/romfs/font/spine_caps.cov` from `tools/art/spine_caps.py`, set by `spine_caps_layout.h`),
  `spine_finish.c` the paper and folds baked into each spine, `shelf_scene_wood.c` the procedural wood grain, `shelf_scene_draw.c` primitives, text, the desk
  and its cards; shared state in the private `shelf_scene_internal.h`.
- `app/services/covers_fetch.c` schedules covers and game logos on the cover lanes.
  `covers_disk.c` handles the cover and thumbnail cache; `covers_jobs.c` is the lanes' job table and the one rule for what may run while a shelf return waits. Each system owns its spine-art policy.
  `spine_logo.c` resolves, packs and caches game logos. `app/ui/covers_spine.c` uploads them for the spine bake. `app/ui/spine_kept.c` keeps the shelf left for a game (colours and logos, one linear block), writes it after the game to `covers/<system>/spines.pk` and reads it back for a return that finds nothing kept.
- `app/ui/spine_paper.c` selects retail and cover-derived spine stock. `app/ui/box_light.c`
  applies the room's key-light highlight to the existing spine batch.
- `app/ui/room_light.c` (`include/breadbox/room_light.h`): who owns the Room's light textures and the state its lightmapped
  draw leaves; portable, `room_scene.c` is its GPU side (test `room-light`: leaks, failed reloads, texture unit 1).
- `include/breadbox/room_steam.h`: Room steam buffer selection and first-eye rebuild cadence; host test `room-steam`.
- `assets/`: ROMFS; `apps/breadbox/`: product metadata; `build/3ds/`: Makefile,
  linker scripts and link order. `tools/`: build, layout, architecture, cleanup;
  `tools/room/lamplight/` builds the room (Blender: `scene.py` geometry,
  `gi.py` the Cycles bake, `lightmap.py` its charts and the lightmap, `soft.py` the soft texture finish
  (test: `tests/room/soft-textures.py`, needs NumPy), `lights.json` data;
  `tools/room/README.md`).
- `tests/gba_match/`: headless native gpSP/libretro mGBA differential recorder,
  pinned public test fetcher, save-bus/serial regressions, optional native I/O
  trace overlays and picture/audio/save metrics (see its README).
  `tests/gba_dispatch/ram-stores.py` executes the ARM dynarec's RAM-store
  stubs under QEMU with checks for mirrored addresses, widths and code invalidation.
- `core/plugins/gpu_pica/atlas_victim.h` selects texture-atlas eviction rectangles (test `pica-atlas`).
- `tests/`: host suites (`tests/ps1_pad` drives the core pad code; `tests/ps1_messages/check.py` covers both libretro
  message callbacks and the production notice router; `tests/chd_read` runs the
  CHD sector/subchannel readers and async cache with fault injection and generated
  damaged CHDs; `tests/cdrom_seek` exercises the controller's Seek/Pause timing;
  `core/LOCAL_CHANGES.md` records the disc core delta); `docs/`: player docs,
  `docs/dev/` developer docs (index `docs/dev/README.md`).

## Build and test

Set up devkitPro as `docs/building.md` says (`DEVKITPRO`, `DEVKITARM`). When the host SDK
differs from the pin, build in the pinned container: `env -u TMPDIR PSX3D_CONTAINER=bwrap tools/build/container.sh make -j3`.
Do not bypass or change the SDK pins.
CIA: `make -j3 cia VERSION=<private counter> MAKEROM=<makerom-fixed>`;
explicit development fixtures use `cia-development`.
Leave `BB_EXPERIMENTAL_NES` unset for default/release builds; Game Boy is on unless `BB_EXPERIMENTAL_GB=0`.

```sh
bash tools/build/host-tests.sh
bash tests/save_service/run.sh
bash tests/app/save/run.sh
bash tests/update/run.sh
python3 tests/main_lifecycle/check.py
python3 tools/architecture/ownership-guard.py --strict
tools/build/container.sh bash tools/build/ci.sh gates   # size gate + source-text and UI_METRIC ratchets (docs/building.md)
tools/build/trunk-gate.sh; tools/build/merge-to-trunk.sh <branch>   # full CI on a commit, ledger, gated fast-forward
tools/build/merge-to-trunk.sh --rebased <branch>   # gated series rebased only: layout-only receipt, full gate queued after
tools/build/container.sh bash tools/build/ci.sh layout   # both layout gates, after a build
tools/build/container.sh bash tools/build/ci.sh all      # exactly what GitHub CI runs
```

Old 3DS code placement affects performance: `build/3ds/core-first.ld` pins the
core and frame functions. `tools/build/menu-layout.py` places annotated menu
inputs and whole `BB_MENU_OBJECT` files in existing alignment gaps. `tools/layout/config-report.py`
(run by `gb-report.sh` in CI) reports what the Game Boy-on build moves. `tools/layout/data-pins.json` records the
shipping load extents, the core data addresses, the executable arena and the fixed windows
where the frontend's growing blocks end (`system-linker.py` writes them). Keep both layout gates passing and accept intentional
changes per function in `tools/layout/accepted-changes.json`, never by moving
the reference. `compare.py` checks exact bytes and placement for reviewed
PlayStation core functions. `core_disc_layout.py` checks the reviewed PlayStation disc-reader
range, late-linked helpers, and relocated string operands. The original
build-2650 acceptance identity remains in `baseline.json`;
`reference.py` verifies/rebuilds the qualified public-source reference;
`pin_contract.py` shares pin discovery with checks and `freeze-public.py` extends
original names only from that verified reference.
`accepted-2650.json` retains the exact qualification lineage.
`function-diff.py BASE.elf NEW.elf` lists every function whose code differs
(run in the container; same path, epoch and commit for both builds).
Mark cold menus/saves `PSX3D_COLD` (`cold_code.h`). Speed claims
require Old hardware. Shared code holds no system policy; adapters own it.
UI uses shared components/tokens and American English.
See `docs/building.md`, `docs/dev/save-service.md`, `docs/auto-update.md`.
Keep evidence outside the checkout; no push, console contact or attribution
unless the task explicitly authorizes it.
