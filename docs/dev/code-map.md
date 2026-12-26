# BreadBox code map

PlayStation polygon packet bounds live in `core/plugins/gpu_pica/packet_bounds.h` and are tested by `tests/pica_pack/run.sh`.
Rectangle commands and sprite submission live in `core/plugins/gpu_pica/sprite_renderer.h`, checked by `tools/gpu-compare/regress.sh`.
The SPU sampler and ADPCM decode use `core/plugins/dfsound/voice_phase.h` and `adpcm_nibble.h` with differential tests in `tests/core/voice_phase.c`.
GPU chain batching uses `core/plugins/gpulib/chain_copy.h`, tested by `tests/core/chain_copy.c`.
Movies: `core/libpcsxcore/mdec.c` with `mdec_arm.S` decodes, `systems/ps1/movie.c` keeps the pictures out of the GPU renderer, tested by `tests/mdec/run.sh`, `tests/movie/check.c` and `tests/movie/session.sh`.
Transfers to PlayStation VRAM: `systems/ps1/vram_rows.c` copies whole rows, tested by `tests/vram_rows/run.sh`.
Scanline counter rates live in `core/libpcsxcore/counter_rate.h`, tested by `tests/core/counter_rate.c`.
The PlayStation frame loop follows the LCD refresh through `systems/ps1/frame_pace.h`, `frame_pace.c` and `frame_pace_loop.h` (the redirects in `emu.c`), tested by `tests/ps1_frame_pace/run.sh`.

BreadBox is the 3DS product (PS1, GBA, Game Boy and Game Boy Color; experimental NES), built with devkitARM,
libctru, citro2d and citro3d. Main stays on `trunk`; work in a branch/worktree.
PSX3D is retired: `APP=psx3d` is rejected. Its core hooks, `PSX3D_*` paths and
one-time import from `sdmc:/3ds/PSX3D` remain live BreadBox compatibility code.

## Where things live

- `app/ui/`: `main.c` lifecycle, room/library, shared `components/*.inc` and
  `ui.c` drawing; `components/value_card.inc` pages long focused values; `app/ui/bb_text.c` (`bb_text.h`) reads the player-facing description texts, one `key=text` file `assets/romfs/text/en.txt` (a row's key plus `.value` is that value's own line; another language is another file there), when Settings, the hotkey and cheat pages open; `components/desc_box.inc` is the top-screen description box (`ui_desc_box`: the selected setting's, cheat's or mapping's description on a paper slip along the foot of the screen; the hang tag is the game's alone).
  The cover lane calls the resident module's pure PlayStation and GBA strap and title painters
  synchronously. Only the app-owned strip allocation or output pixels survive the call.
  `covers_generated_front.c` hands them to the cover worker for the usual texture upload.
  `bb_save_postcards.inc` handles cartridge postcard replacement, deletion and Undo.
  `bb_save.c` includes `continue_writer.inc` for state tickets and `continue_timer.inc` for periodic checkpoints. It owns battery/RTC sessions. `older_points.c` keeps the current point before restoring and owns the live save readers. The cartridge slot readers use bb_point_reader.h to borrow session identity. The app retains all writers and frame-time decisions. `bb_later.c` owns the later queue's Continue epoch (`bb_later_epoch`: every job that changes the Continue point advances it, every system). `modules/resident/battery_pin.c` guards postcard, Continue and rewind restores
  by pinning the previous battery file in Backups before the first write that changes it. `app/ui/battery_pin.c` holds
  the typed table calls and the per-step rewind gate and capture copy (`tests/save_service/battery_pin.c`).
  `bb_final.c` owns
  immutable final files through retry/discard, including PS1 cards and Continue
  (one writer; per path the newest wins).
  `battery_seal.c` (game-folder builds) writes and checks the battery seal and picks the ring backup it names.
  The pause flushes the battery in two halves (`bb_save_pause_flush_begin` / `_finish`) and draws its card while a slow
  write finishes (`tests/save_service/pause_flush.c`). PlayStation uses `ps1_pause_save.c`
  to present while the shared worker writes its memory cards, before checking for postcards.
  `safefile.c`, `save_writer.c`, `history.c` provide atomic files and backups. `app/ui/history_retention.h` defines the backup limits and eviction order. `older_points.inc` runs selection and cartridge preview reads in the postcard picker overlay. PlayStation supplies its own reader from `systems/ps1/history_thumb.h` to both history lists. The app probes availability and merges the previous Continue with archived copies. Both prompts use the same list in `systems/ps1/older_picker.inc` beside the existing backup renderer.
  After the sheet closes, `overlays/restore/` rechecks the selected backup, asks before replacing game data and keeps the previous copy. `app/ui/backup_restore.c` supplies its services. `bb_save.c` resumes cartridges and `systems/ps1/ps1_backup_restore.c` hands validated choices to the existing runner.
  `modules/resident/history_budget.c` counts Quick files and trims ordinary history through the writer’s checked I/O.
  Safefile reads fixed-length owner records and verifies streamed copies before publication.
  `postcard_files.c` handles postcard archives, restores and startup Toss recovery in the resident folders part; slot probes stay in the app.
  `postcard_fill.c` reads one board card off the menu thread and drains the read on suspend.
  `bb_pause.c` is the shared pause card and Continue question; `folder_peek.c`
  the folder picker's shallow look for games in the 3DS's own root folders.
  `systems/gba/gba_speed_log.c` labels loop throughput at the log sink while the
  pinned GBA runner keeps supplying the displayed and extra guest frame counts.
  `welcome.c` is the first-launch welcome's flag (`welcome` in config.ini) and
  words; `config_scope.c` checks scoped settings reads and backup recovery. `config_customize.c` keeps Customize > Font and Icons (`ui_font=`, `icon_pack=`) so `config.c` stays under the size gate.
  `config_recovery.c` presents the shared questions if settings cannot
  be read at startup. `home_welcome.inc` tours the room with it (`first_run.c`'s `bb_first_run_hold` lets a verified fresh profile browse while Welcome waits for the importer. Other onboarding readiness waits drop presses for at most 8 s of Home frames per step; `home_gate.c` keys Continue on the last game and `bb_later_epoch` in `bb_later.c` says when to ask again) (`bb_welcome_open()` for
  Settings > About > Welcome; dev `ui welcome`). `whatsnew.c`/`whatsnew_model.c`
  track seen releases in config.ini; `whatsnew_ui.c` and `components/whatsnew.inc`
  scroll the shared ruled card with `card_scroll.c` (list repeat/motion, whole-row
  drag targets). `tools/build/changelog.py` generates its RomFS asset from CHANGELOG.md, loaded by `whatsnew_asset.c`
  (test `whats-new`; measured fit in `tests/ui_fit/card_lines.py`).
  `bottom_dim.c` (`bottom_dim.h`; `bottom_dim_draw.c` draws the veil) is the one idle dim of every system's in-game bottom screen: one timer that reads the clock about four times a second, a single dim level, and the bottom screen is drawn while dimmed only when something on it changed. PlayStation and Game Boy Advance reach it through link wraps of `statsview_begin/redraw/draw`, `ui_play_poll` and `ui_game_notice` (`bottom_dim_hooks.c`, `--wrap` in `build/3ds/Makefile`: no pinned function grows, their callers' branch words are recorded in `accepted-changes.json`); the Game Boy, NES and SNES runner (`retro_ctr.c`) calls it directly. The touch that wakes a dimmed screen is hidden from the game until the finger lifts (`bottom_dim_hide_touch`, called by the `ui_play_poll` wrap and by `retro_touch_pause`). Host test `bottom-dim` (one test per rule); Customize > Auto-dim bottom is the one setting.
  `play_panel.c` (`include/breadbox/play_panel.h`) is the dark in-game bottom screen of every system: a connected bar (Pause, then the speed cells) and only the touch controls the console lacks, drawn and hit-tested by the shared `r15_play_panel` (`r15_chrome.h`, `r15_chrome_draw_play_panel`, theme tokens `play_*`). `retro_touch.h` fills the panel for Game Boy, NES and GBA from the six `bb_controls` rows after Quick load. The virtual keys use bits 16–19 and 21–22, skipping KEY_TOUCH. Game Boy and NES use the wrapped poll and draw in `retro_ctr.c`. PlayStation and GBA keep their frozen `ui_play_controls.c` slots and reach it through `--wrap=ui_play_draw` and the `ui_play_poll` wrap (Detailed statistics keeps the original panel). `systems/ps1/ps1_play_marks.c` names a mapped slot. Host test `play-panel`. Icons: `tools/art/pen_icons.py` draws `assets/romfs/ui/icons/*.png`.
  `notice_bar.c` draws the shared screen-depth information footer on the top screen.
  `include/breadbox/page_routes.inc` defines the direction and sound of each menu route.
  Controllers call `ui_page_navigate` and draw through `ui_page_present`. `page_turn.c` owns the
  snapshots, `page_turn_model.c` owns timing and shape, and `page_curl_draw.c` (engine in `modules/resident/page_curl_draw.c`) draws the curl.
  `UI_PAGE_TURN_*` tokens live in `ui_style.h`. Host suites `page-turn` and `page-turn-faults`
  cover the model, the routes, and the snapshot lifetime. PSX3D's animation scale is zero.
  `place_cards.c`: the room cards' lines.
  `home_model.c` owns the shared home places; `home_view.c` the home's moves to a place and back (the Room glides, the list themes arrive at once); `home_helpers.c` holds pure home tile/launch helpers; `library_model.c` owns catalog
  identity, order, favorites, history and launch; `shelf_geometry.c` adds room package dimensions from the one
  table of retail boxes, `include/breadbox/bb_packages.h` (a row per kind of box; a system points its `.package` at its rows).
  The shelf allocates boxes for published systems and Favorites. The disk colour cache only limits saved artwork.
  `collection_search.c` owns the Collection keyboard, results and return to the card. `search_match.c` matches the published shelves and restores focus by game key. Both live in the Home image.
  `shelf_frame.c` holds the box rules that need no screen: a game's table row, the held box's camera, a cover that
  is never stretched, a spine title that is never cut (host test `shelf-frame` walks the whole table).
  `bb_continue_read.c` reads Continue files and state timestamps without opening a save session.
  `postcards.c` + `components/postcards.inc` are the one Save/Load postcard board of every system (PlayStation's `savestates.c` and `bb_pause.c` both drive it): a strip (the frame being saved, the Continue point, a question) over twelve slots in a 4 x 3 grid on the side-bar page, cork in the Room looks and flat in the list looks; `pc_bar_build` is its bar;
  `modules/resident/postcard_inventory.c` reads the shelf card's postcards on the index worker. `overlays/postcard_picker/postcard_picker.c` opens the shared board before a core starts, and `app/ui/bb_card_postcards.c` hands the verified choice to the system's startup restore.
  `postcard_palette.c` resolves shared save-board colors;
  `doodle_model.c` is the player's drawings on the pages (stroke lists in `modules/resident/doodle_engine.c` part `04_doodle`, crash-safe file store and index in `modules/resident/doodle_store.c` part `22_doodle_store` via `include/breadbox/doodle_store_io.h`, drawing mode's input; host test `doodle`), `doodle.c` (look: `components/doodle.inc`) shows a page's drawing
  between the paper and its words, the pencil in the sheet's corner and drawing on the page;
  `ui_follow.c` keeps one repeat press while the shelf box comes out and applies it when the transition ends.
  `ui_guard.h` times destructive questions. They wait 560 ms from the first fully visible frame before A, X or Y counts. A page change, a curl or a stall over 500 ms restarts the wait. B is available immediately. Ordinary questions use the release latch alone. `tests/ui_confirm` lists the confirmation call sites by class.
  `library_touch.c` owns shared system and game touch targets; `ui_prose.c` keeps one wrapped text for the Room prose sheet; `ui_marquee.c` is the shared one-line scrolling text (holds and speed in ui_style.h); `shelf_card.c` (drawn by `components/shelf_card.inc`) is the Room game card: the row as one-line bars, the selected game's play time and last day, and the letter tabs with their touch targets.
  `bb_forwarder_ui.h` shares the shortcut row and editor entry with game Options in the list looks.
  `shelf_card_selection.h` holds the slot choice shared by the card and its host regression.
  `library_actions.c` publishes the common library controls; `look_fonts.c` loads menu fonts.
  `list_scene.c` is PSX3D's moving top-screen backdrop (sky, sun, palms, rolling grid; made on first use, released before a game);
  `list_look.c` and its component draw PSX3D/Simple from that same state (their game list plays on A: no box is taken out), with `look_theme.c` selecting
  artwork/font and `theme.c` supplying all shared screen colors. `modules/resident/theme_pack.c` (`include/breadbox/theme_pack.h`, `theme_pack_io.h`, part `16_theme_pack`, app trampoline `app/ui/theme_pack.c`) owns the declarative `bb_theme_pack` model, built-in profiles, strict `theme.ini` parser, SD theme discovery (`BBP_THEMES_DIR`), and the standalone drop-in lists `BBP_FONTS_DIR` (`<name>.bcfnt`) and `BBP_ICONS_DIR` (`<pack>/<icon>.png`), scanned with `theme_pack_scan_sd()` (`theme_pack_scan_extras()`; names and paths via `theme_pack_sd_font_*` / `theme_pack_sd_icon_path`; id rules in `include/breadbox/customize_ids.h`); `theme_pack_sync_legacy()` syncs the legacy `theme_t` mirror without changing its pinned offsets. `modules/resident/theme_assets.c` (`include/breadbox/theme_assets.h`, `theme_assets_io.h`, part `19_theme_assets`, app trampoline `app/ui/theme_assets.c`) loads optional theme PNG textures, the icon atlas (Customize > Icons: Theme rule, built-in sketches, vector icons, or an SD pack) and the body font (Customize > Font: Theme, `hand`, `clean`, `classic` = `title.bcfnt`, `mono`, `pixel`, `rounded` or an SD font), active console model sketch (`assets/romfs/sketches/{new3ds,old3ds,old2ds}.png` fallback), and WAV sounds under the 1.0 MiB linear cap, releasing top-screen art and menu sounds on launch (`theme_assets_release_top()`). Row callbacks (`r15_row_fn`, `ui_card_row_t`) may build every row's text in one buffer: the lists ask for a row and draw it before asking for the next (`r15_draw_list_rows_cb`), so never collect row pointers first. `modules/resident/r15_chrome.c` and `modules/resident/r15_screens.c` (`include/breadbox/r15_chrome.h`, `r15_screens.h`, `r15_ui_io.h`, part `17_r15_layout`, components `r15_chrome.inc`, `r15_screens.inc`, `r15_bridge.inc`, app trampolines `app/ui/r15_chrome.c`, `app/ui/r15_screens.c`) implement shared bottom-screen frame/paper geometry, flippable sidebar rail (4-slot and compact 6-row modes with Back locked at the bottom slot; the Hand-drawn style draws it as one connected outline with single dividers), ruled-line list baselines, vertical A-Z strip, the in-game play panel layout, and unified renderers for Home, Continue, Shelf hover (strict snapshot -> box art -> sketch fallback), Game card, Pause, Settings (8-row tight lists plus Customize rail preferences `action_rail_side` and `action_rail_labels`), Notes, and Doodle without altering pinned hot code. `modules/resident/bb_slot_ui.c` (`include/breadbox/bb_slot_ui.h`, `bb_slot_ui_io.h`, part `18_slot_ui`, `components/bb_slot_ui.inc`, app trampoline `app/ui/bb_slot_ui.c`) provides the 3-slot Save Slots screen state machine, compact 6-row rail, cached disk probe, unified Round-15 save-import scrolling list picker (`bb_slot_picker.choose`), on-demand never-played/0.9.5-move entry via `bbp_visit_owner_ex`, live runner, and destructive-delete confirmation bridge to `bb_slot_store.c` and `overlays/save_slots/`. `modules/resident/bb_bios.c` (`include/breadbox/bb_bios_io.h`, part `20_bios_catalog`, app trampoline `app/services/bb_bios.c`) and `modules/resident/shelf_color_cache.c` (`include/breadbox/shelf_color_cache_io.h`, part `21_shelf_color_cache`, app trampoline `app/ui/shelf_color_cache.c`) also run from `resident.bbm` to keep shipping alignment-gap headroom comfortable. `tools/themes/validate-theme.py` validates SD theme packs (`docs/theming.md`; host suite `tests/themes/run.sh`). `menu_look.c`
  applies changes, restores the Room when needed and keeps previews and emergency fallbacks session-only.
  `look_style.c` (component `look_style.inc`) paints the list themes' rules, selection and bar words; the shared
  card, bar, list, postcards, tag and pause picture branch on `theme_is_room()` to use it (one implementation per screen).
  `library_letters.c` is the A-Z index (L/R letter jumps); `letter_strip.c` draws and hits its letters for every theme.
  `ui_terms.h` holds words with a per-theme term (postcard / state); `ui_help.c` the long-help pager.
  Fixed-VA loader core (`include/breadbox/fixed_loader.h`, `app/ui/menu_overlay_image.c`, `platform/3ds/bb_fixed_loader.c`) maps, validates (`BBMO` header, exact 16-byte `app_id`, CRC-32), publishes text RX where allowed else perm 7, RW-before-free releases, and quarantines sealed RomFS images for both the boot-loaded resident module (`0x0d100000`, up to 432 KiB with game folders and 256 KiB in the loose layout, persistent) and transient menu overlays (`0x0d000000`, up to 64 KiB). Boot-loaded resident module (`include/breadbox/resident_module.h`, `modules/resident/menu_runtime.c`, `platform/3ds/bb_menu_overlay.c` boot loader & typed export table) loads once in `main()` before any folder, log, worker, migration, or save starts (failing with one minimal `"Please reinstall BreadBox"` error dialog and zero SD writes) and hosts the Layer 2 menu overlay runtime (guarded first-use ARM non-returning `threadOnException` self-test, synchronous overlay dispatch, and private statics via accessors). `tools/build/menu-overlay.py` builds, audits (zero relocations, zero absolute app imports, VA-disjointness vs app/arena/overlay slot), verifies `modules/<name>/` `.bbm` and `overlays/<name>/` `.bbo` images, and emits `BreadBox.modules.json` for `tools/build/symbolize-crash.py`; `tools/layout/check-menu-overlays.py` enforces VA-disjointness, module/overlay verification, and pinned core/hot invariants. `overlays/credits/credits_overlay.c` (`include/breadbox/credits_overlay.h`, resident fallback `app/ui/breadbox_credits.c`) is the first menu overlay (host test `menu-overlay`).
  Development-only `ui_trace.c`/`ui_trace_views.c` publish menu observations;
  `tests/look_equivalence` compares scripted production controllers across looks,
  including the PS1/GBA settings adapters, scoped files and both postcard browsers.
  `home_empty.c` owns the empty collection (its notice is one card row with the folder as its value: `ui_empty_notice` in `ui_format.h`; the card cuts a too-wide folder from the front with `ui_fit_tail` in `ui_fit.h`, so the help rows after it are never pushed off and the end of the path shows). `home_presentation.c` clears startup buffers and shows the SD check only for a first scan and supplies shared home text.
  `home_setup.c` presents the Setup notebook and drives the fade clock. `home_boot.inc` reveals the room above it or both Home screens on returning starts.
  `breadbox_gamesdir.c` hands automatic folder discovery to the index worker and adopts its result on the menu thread.
  `bb_setup.c` gates first-run input. `home_setup.c` polls work and handles Back for both notebook routes.
  `bb_setup_view.c` supplies shared drawing and progress readers to `modules/resident/setup_view.c`. The shelf badge draws in the app. `tests/setup_work/save_warning.c` checks the unchecked-game count in the notebook.
  `app/services/setup_save_move.c` runs the release save mover on the index worker (built into the resident folder part), and `app/services/covers_collection.c` plans background covers.
  The resident cover worker compiles `app/services/covers_fetch.c` and borrows the shared cover state and I/O through `covers_worker_bridge.c`.
  `modules/resident/boxart.c` handles name matching and cache metadata, and `cover_alias.c` looks up known cartridge-title variants.
  PlayStation per-game folders (folder builds): `systems/ps1/ps1_move.c` and `ps1_move_inv.c` are the one-time mover
  (a game's folder is owned by its released save name, `"ps1:" + name` in game.id; legacy inventory, move and resync; the shared `pcsx-card` files are no game's and stay put); on the 3DS they run from the resident module's
  `storage_folders` part through typed exports (`modules/resident/bb_folders_exports.inc`) and hold no play-time state.
  `ps1_progress_paths.c` binds what a launch returns (card, postcard, Continue, cheat, settings and backup paths during
  play), each in the playthrough the launch route bound (Save Slots; menu reads: the published Active slot, failing
  closed when it is not known). `ps1_slot_ports.c` (app) answers Save Slots, read only, which card ports a game's
  settings share. `ps1_launch_route.c` holds the launch steps that stand in, call for call, for release calls inside the pinned
  `run_game` (`ps1_launch_routes.h`), so pinned code keeps its size. Both also run from the resident module; the app keeps trampolines and `ps1_folder_calls.c` (the three
  snprintf-shaped formatters pinned code calls). The folder
  layout's call-word records are `tools/layout/accepted-changes-folders.json`. Host suite `ps1-save-move`
  (`tests/sd_paths/ps1_move.sh`, including the alias launch and request counts in `ps1_move_setup.c` and `move_requests.h`); `tools/build/host-tests-fat.sh ps1-save-move` reruns it where `saves` and `Saves` are one folder.
- `app/save_convert/`: buffer-only save import checks and conversion for PlayStation cards,
  GBA battery images and GB/GBC RAM and clocks. It is outside the shipping source list.
  The `save-convert` host suite builds it with generated inputs.
- `app/settings/`: the Settings pages (one list per page, a page stack; adapters own the rows);
  `app/settings/settings_state.h` holds page state and model binding. `app/settings/scope.inc` handles the game/system switch and the source of each value.
  on 3DS `settings_ui.c` builds into the RomFS in-game image `romfs:/modules/ingame.bbp` (`images/ingame/`, fixed VA `0x0d300000`, `256 KiB` cap, loaded on demand via refcounted `bb_ingame_image_acquire`/`release_ref` in `platform/3ds/bb_home_image.c` for Home -> Settings and Pause -> Settings via `app/settings/settings_home_stub.c`, behind `BB_INGAME_KEEP_AT_HOME`, and in Step 2 B3 also holds `bb_pause.c`, `pause_panel.c`, `postcards.c`, `postcard_palette.c`, `bb_feature_ui.c`, `controls_diagram_port.c`, `ui_questions.c`, `ui_dialog.c`, `question_press.c`, and `ps1_settings_ui.c` behind `app/ui/pause_ingame_stub.c` + `systems/ps1/ps1_ingame_stub.c` + `include/breadbox/bb_pause_host_state.h`), while `romfs:/modules/home.bbh` (`images/home/`, fixed VA `0x0d200000`, `1 MiB` Home-only window, `ingame_loadable: false`, ABI 4, holding the 11 B1 onboarding/info sources behind `app/ui/onboarding_home_stub.c`, the 13 B4 Home/Room/Hands/Doodle sources behind `app/ui/room_home_stub.c`, and the 18 B5 Shelf/List/Browser/Spine sources behind `app/ui/shelf_home_stub.c` + `app/ui/shelf_grain_worker.c` + `app/ui/shelf_workers.h`, and releasing via `home_exports->release_resources()` before unmap; `breadbox_import_ui.c`, `bb_setup.c`, `room_pace.c`, `home_continue_worker.c`, `room_tv_bake.c`, `room_walls_scan.c`, `room_board.c`, `doodle_model.c`, `home_gate.c`, `home_model.c`, `libui.c`, `theme_picker.c`, `mp_ui.c`, `progress_cards.c`, `shelf_frame.c`, `shelf_color_cache.c`, `shelf_grain_worker.c`, `spine_kept.c`, `library_model.c`, `library_letters.c`, and `menu_look.c` stay in the app for worker/lock/resident/gameplay safety) is never loaded during play (`BB_HOME_IMAGE_POISON=1` poisons released pages in debug; `tools/build/menu-edit-scope.py` classifies whether an edit stays image-only or requires full app layout checks);
  `settings_turn.c` checks APT and graphics ownership. `systems/gba/gba_settings_snapshot.h` connects the GBA Settings model
  to storage reads on the index worker, and PS1 `gamecfg.c` coalesces edits on the save worker.
  `app/ui/ui_questions.c` handles question input and navigation. `app/ui/ui_dialog.c` draws and paginates them. Room places, lists, prose and media all use the sheet in
  `app/ui/ui_card.c`; it owns the paper, title, lines, row highlight and action-bar clipping. `ui_card_slide.c`
  follows the selection from row five and exposes the sheet's foot at the end. `card_notice.c` supplies the notice strip and shared tilt.
  The card entries reserve the original cold section size in `ui.o`; their implementations link late;
  `app/ui/ui_mark.c` the selection highlighter (`ui_mark.h`, masks from `tools/ui/mark_masks.py`);
  `app/ui/ui_font.c` and `ui_line.h` select a whole line's font for measuring and drawing and track where the loaded fonts' letters stand (`UI_PAPER_TOP` puts text on ruled lines with any font; test `tests/text_baseline`);
  `app/ui/home_continue_worker.c` checks and rebuilds the Room’s Continue path off the menu thread.
  `bb_progress_owner.c` verifies and publishes game owners before a save session opens. `bb_postcard_scan.c` walks tagged folders and checks for files anywhere in an ownerless tree. `bbp_visit_owner_ex` also supports on-demand folder creation and migration of 0.9.5 flat saves.
  `bb_move_seed.c` stages battery seals and copies the active in-game save and clock across cartridge revisions.
  `bb_move.c`, `bb_move_tx.c`, `bb_resync_cache.c` (`bb_move_internal.h`, `bb_resync_cache.h`), and `bb_families.c` move and resync per-game and global-family progress with a per-folder `.bb-tx` transaction journal, verified `BBMOVE3` receipts, optional `.bb-resync.id` content-sampled (>256 KiB PS1 save-state) caches, battery seals, and bounded cancellable launch resync.
  The resident path formatter and `bb_postcard_scan.c` can read an already resolved slot independently.
  `bb_slot_store.c` binds a playthrough to a verified owner and generation and recovers slot metadata
  published through the generation engine. The menu-only journal, verified copies, protected archive operations,
  bounded cancellable multi-emulator save scanner (`import_browser.inc`), unplayed-Slot-1 import targeting, and
  safe Replace-to-Earlier-saves flow (`slot_import.inc`, ABI 9) live in `overlays/save_slots/`. Fault-injection tests live in `tests/gen_tx/slot_manifest.c`.
  `app/services/`: `bb_paths.c` and `include/breadbox/bb_paths.h` (SD paths for saves, settings and caches), `bb_storage.c` (boot lists the app folder once (an unreadable listing never stamps the migration), makes only the folders it lacks by their exact spelling and probes an old file name only where its folder is shown; one-time migration of disposable caches), `app_version.c` (is this the installed release CIA? keys What's new), updater (`update_pending.inc` keeps accepted downloads across starts;
  the cold menu turn in `breadbox_import_ui.c` advances staging), `bb_dns.c` (bounded DNS and curl worker transfers),
  sharing and `covers_fetch.c` (the cover lanes: one worker thread
  and curl connection each, two on the Old 3DS and three on the New; HTTP, cache files, the order the two thumbnail sources are asked in,
  the lanes' state lives in one heap block (`covers_core`); `covers_fill.c` is the background fill that fetches the shelf's `covers_hint` wish
  list nearest the selection first while one lane stays free for the cover the player waits for and no two lanes fetch one cover key;
  `covers_release_gpu` ends the extra lane threads, frees every curl handle, the TLS sessions and the wish list before a game; host tests
  `covers-lanes` (also under TSan: `COVERS_SANITIZER=thread`), `covers-worker`, speed bench `tests/app/covers/bench.py`);
  `app/ui/covers.c` the cover API and textures, `covers_match.c` cover names (host test `covers-match`),
  shared state in the private `covers_internal.h`; `covers_wait.c` drains workers for transitions (host test `covers-lifetime`)
  and services lifecycle cancellation (host test `launch-wait`).
  `bb_names.c` stores long-lived library and cover names in fixed areas at the bottom of the heap.
  `app/ui/cover_wait.c` paints the three pencil dots on a case face whose cover is on its way (host test `covers-wait`).
  `bb_loading.h` is the foreground start API. `app/ui/r15_screens.c` owns the LCD handoff
  and frame wrappers, `modules/resident/r15_screens.c` the shared progress clock and card.
  `platform/3ds/bb_menu_release.c` releases menu backdrops and release notes only after a successful drain;
  `app/ui/statsview_release.c` gives back the overlay's text buffer at launch.
  the platform restores them after a game. `bb_launch_wait.c` uses one launch
  deadline for the cover, import, update, save and index workers and the menu GPU queue. The GBA adapter snapshots claimants before the index shuts down. The shared title font stays loaded for game and pause screens.
- `platform/3ds/`: device boundaries, video, audio, input and networking.
  `bb_oldmode.c` supplies the private benchmark build's startup Old-model
  policy, clock measurement and SDK wrappers.
  `video_scanout.inc` initializes both LCD scanout slots before libctru submits the first one.
  `systems/ps1/ps1_scanout.c` clamps filtered PlayStation samples to the displayed rectangle.
  The overlay first-use self-test (`modules/resident/menu_runtime.c`) now calls a published one-word `bx lr` page under its `threadOnException` guard and takes no deliberate fault (the fault crashed New 3DS consoles while cover workers ran).
  `bb_platform_saves.c` routes the shared save questions and distinguishes
  a suspended menu from a process that is closing.
  `bb_launch_budget.c` checks contiguous launch memory and can release the optional kept shelf.
  The developer remote in `devnet.c` streams RGB8 screenshots through `dev_png.c`. Both files are excluded from release builds.
  `bb_memory_mode.c` reads the memory layout the system granted (Old normal, Old extended, New) into one table (`include/breadbox/mem_limits.h`)
  and says how much the menu may still take while leaving every game its launch need; the heap/linear split itself is `include/breadbox/heap_split.h`.
  `renderqueue.c` guards frame dispatch against APT close and retires existing texture readers
  before the shared retro runner releases its picture textures (`tests/c3d_abi/queue_close.c`).
  `include/breadbox/video_close.h` supplies the APT and GSP check for GPU work.
  `renderqueue_usage.h` computes command-buffer occupancy (test `c3d-abi`).
- `systems/<id>/sys_<id>.c`: system descriptors behind `bb_system.h`.
  `systems/common/retro_host.c` owns libretro callbacks/core validity;
  `retro_ctr.c` is the shared runner. Experimental GB/GBC uses Gambatte in
  `systems/gb/core/`, with raw and ZIP cartridge validation in `gb_cart.c` and core options
  and RTC in `gb_retro.c`; its palette setting, `BB_GB_NEW_ONLY` / `BB_GB_BETA`
  variants and tests are described in `systems/gb/PROVENANCE.md`,
  `tests/system_conformance/` (session arena test) and `tests/gb_blipper/`.
  `core/libgambatte/include/bb_gb_state_format.h` describes the state size change
  the save service uses to recognize earlier Game Boy postcards.
  The core allocates only from a per-launch arena (`systems/common/gb_mem.c`, also used by QuickNES; the
  build renames its calls, `tools/build/core_memory.py`): see `docs/dev/gb-memory.md`.
  Fit checks use the room at launch, not the library's: menu art is freed first, so Game Boy builds' dev remote
  `status` reports `launch_linear_largest` / `launch_heap_largest` (largest blocks at the last launch,
  `app/ui/bb_memprobe.c`; Old 3DS about 10.1 MB linear at launch against about 4 MB in the library).
  Game Boy builds also compile `BB_RETRO_SPEED` code (the Makefile sets it per object, so default builds are unchanged):
  `retro_speed.c` (fast forward / rewind key rules for `retro_ctr.c`), `retro_rewind.c` (the history; its one-block form
  makes no allocation while playing), `retro_rewind_host.c` (a core's state calls and the history's one block),
  the FF / Rewind key rows of `bb_controls.c` (the model; the Controls screen reads them through `cd_retro.c`), and `tests/gb_speed`.
  The core is not linked into the app: `tools/build/core-loadable.py` links it on its own at the executable
  arena's first page. `systems/gb/gb_blob.c` and `systems/nes/nes_blob.c` use
  `systems/common/core_blob_load.inc` to load their RomFS images and check their headers. See
  `docs/dev/loadable-core.md` and the `core-blob` host suite.
  `cart_zip.h` and `cart_zip_art.h` select the member and try its cover before the archive name.
  `cart_list_key.h` keeps ZIP shelf and play log keys distinct from content-based progress.
  `systems/common/cart_identity.h` caches one verified ZIP identity per reader for the session.
  On a menu miss, `platform/3ds/bb_launch_wait.c` runs the read on the later worker and polls Back.
  `systems/nes/nes_cart.c` finds raw and ZIP cartridges, checks launch identity and feeds the
  exact cartridge bytes to QuickNES. Resident part `12_nes_cart` runs the cold reader. `systems/nes/nes_header.h` is shared with the core loader.
  `systems/nes/nes_state_region.h` defines how the host and core recognize incompatible postcard timing.
  The `gb-banking` host suite generates its own mapper ROMs and loads pre-fix
  postcard payloads. The extended Mooneye checks use `tests/gb_cart/mooneye.sh`
  with a caller-supplied ROM directory.
  Gambatte captures stereo rows in `video/ppu.cpp` and composes them in
  `video/bb_stereo_row.h` into the two finished eyes (each layer moves half its depth each way); `gb_stereo_cpu.c` uploads each as one
  linear texture. The core's own picture stays flat. They are owned by `gb_stereo_ctr.c` (cadence: 60 or 30 pairs, or flat with a retry after a calm stretch) and shown by
  `retro_ctr.c`. It is built with Game Boy by default; `BB_GB_LAYER3D=0`
  leaves it out (flat picture); `tests/gb_layer3d_off/` and `tools/layout/check-gb-layer3d.py` hold both.
  `tests/gb_host/` exercises the layer and mono paths.
  The experimental New 3DS SNES adapter lives in `systems/snes/`, with Supafaust sources in `systems/snes/core/`.
  `BB_EXPERIMENTAL_SNES=1` adds its RomFS core image and shared runner route. The host probe is in `tests/snes_host/`.
  SNES-enabled builds share the image reader and validation code through `systems/common/core_blob_reader.c`.
  The paused cheat list uses `snes_cheat_pause.c`, `snes_cheat_menu.c` and the shared file editor. It shares the
  Game Genie and Pro Action Replay parser in `include/breadbox/bb_snes_cheats.h` with the core's patch installer
  in `core/retro_cheats.cpp`.
  Experimental Nintendo DS (`BB_EXPERIMENTAL_NDS=1`) is BreadBox's own clean-room engine, built as the loadable image
  `romfs:/cores/nds.bin` (`systems/nds/core.mk`; `docs/dev/loadable-core.md`). The image holds the ARM946E-S and ARM7TDMI
  interpreter (`cpu/`), the machine model (`core/`: memory map, CP15/TCM, VRAM banks, cartridge, interrupts, timers, DMA,
  IPC, RTC/SPI, scheduler, HLE BIOS, the CPU 2D renderer, the 3D geometry engine and software rasterizer, SPU, backup
  saves and save states, dirty-page rewind, ARDS cheats), the ARM-on-ARM block recompiler (`jit/`) and the renderers'
  planners (`gpu/`); `core/nds_retro.c` is its 21 entries and the table of 62 functions the app calls (`nds_api.def`,
  `nds_core_api.h`). The app side is `sys_nds.c` (descriptor, settings), `nds_blob.c` (loader), `nds_api.c` (the jumps
  through the table), `nds_run.c` (dual-screen session), `nds_pending.c` (post-restore save sidecar), `nds_header.c`,
  `nds_stub.c` (view, touch mapping) and `pica/` (the PICA200 drawing, citro3d). `systems/nds/tests/` holds the unit suites,
  the qemu-arm CPU differential and recompiler lockstep suites, the bare-metal self-test ROM and the CPU-heavy
  benchmark ROM; see `systems/nds/PROVENANCE.md`. Its host suites run through `tests/system_conformance`
  (`systems/nds/tests/conformance.py`).
  `tools/build/coremk.py` reads a core's `core.mk` (`RESTORE_DATA`, see
  `docs/dev/libretro-host.md`). PS1 runs in `systems/ps1/emu.c`.
  `systems/ps1/cards.c` owns card sessions and includes `card_play.inc` for immutable snapshots on the shared save worker.
  `systems/ps1/rewind.c` keeps the history. `rewind_vram.c` merges GPU-drawn tiles on the worker after the copy completes.
  Per-game BIOS choices use the catalogue in `app/services/bb_bios.c` and the PS1/GBA settings models. The catalogue
  lists the BIOS folder and its `ps1/` and `gba/` folders (files are named by their path under it, never `..`).
  The boot-loaded module identifies PS1 images in `modules/resident/ps1_bios_files.c`.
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
  `ps1_timing.c` gives every disc the console frame length at disc detection, `ps1_disc_serial.c` the true serial
  to a disc whose program lies in a folder (for the game's rules; its saves go by the old ID: `tests/ps1_disc_serial/run.sh`), and `presets.c`
  settles resets at the BIOS-initialized log callback;
  `library.c` the PS1 list, cache and index import, `ps1_disc_groups.c` titles and
  disc groups, `ps1_library_import.c` .cue/.m3u references (private `ps1_library.h`);
  a system's `components/*.inc` are its drawing parts;
  `gba_folder_proof.c` checks the complete legacy save inventory for experimental per-game folders.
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
  repeat translations in IWRAM-heavy scenes. `gba-core/arm/native_retain.h`
  lets verified IWRAM blocks keep their native addresses through logical resets in the trial.
  `gba_jit.c` checks and divides
  the shared executable loan for the GBA core. `gba-core/stereo_hole.inc` repairs narrow
  gaps in the layered GBA eye rows. `gba-core/video_layers.h` orders
  visible backgrounds and sprite priorities for the CPU scanline renderer
  (host test `tests/gba_layers/check.c`). `gba-core/bitmap_effects.inc` shares
  compositing between direct-color bitmap spans and palette-only Mode 4
  (host suite `gba-bitmap-effects`). `bitmap_direct.inc` expands eligible Mode 4
  spans directly into the line when no blend can affect them (`gba-bitmap-arm`).
  `core/` and `gba-core/` are vendored engines.
  The host-only `BB_GBA_RELAYOUT_TEST` mixer in `gba-core/sound_compact.inc`
  is compared with the frozen PSG mixer and a sample oracle by `gba-sound`.
  ARM host builds with `BB_GBA_RELAYOUT_TEST=1` also use the text, blend and
  brightness routines in `gba-core/arm/gba_video_arm.S` (suite `gba-video-arm`).
  The 3DS build uses those kernels in the relayout. The optional guest mixer
  in `systems/gba/gba_native_mixer.c` recognizes specific IWRAM instruction
  sequences. `gba_mixer_switch.c` validates the bytes and batches eligible
  work between scheduler deadlines. The `gba-mixer-arm` and `gba-mixer-sites`
  suites cover original guest instructions and code rewrites.
  `gba-core/savestate.c` ends with `gba_core_extra`: what the core's state leaves out (the unread sound, the EEPROM-used flag)
  goes into the state's padding field. `systems/gba/gba_state_bios.c` (`gba_state_extra`) finds that field with the BIOS stamp's
  bounds-checked lookup, and `sys_gba.c`'s state wrappers call it; the new core functions sit in their own last-placed section.
  Host test `gba-state-exact` (`tests/gba_state_exact/`, a synthetic cartridge) requires a state restored in a fresh process to
  play 600 frames identically to straight play: work RAM, video, registers, pictures, sound and battery.
- Cheats: `app/ui/bb_cheats.c` (engine in `modules/resident/bb_cheats.c`) is one game's list (the player's own codes in `<key>.cht`, then the bundled
  ones). The `.cht` is read whole only while a cheats screen is open and a change edits its own bytes in place (one enable
  value, appended lines, the count line); a bundled code that is switched on is written there as the player's own. A
  running game holds nothing of it (`tests/parity` has the byte-exact round-trip corpus); `bb_cheatdb.c` (`modules/resident/bb_cheatdb.c`) reads the bundled lists
  (`romfs:/cheats/{ps1,gba,gb}.bbc`, made by `tools/cheats/pack.py` from a libretro-database checkout: PS1 by
  file name, GBA by game code, Game Boy / Color by the CRC-32 of the ROM). `gba_cheat_code.c` and PS1 `cheat_undo.c` also run in `modules/resident/`. `bb_feature_ui.c` shows the focused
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
- `modules/resident/parts/`: per-feature resident-module fragments (`<feature>.json`
  plus optional `<feature>.h`, `<feature>_runtime.inc`, `<feature>_test.inc`).
  `tools/build/menu-overlay.py` (`gen-resident`, `host-sources`, `build`, `verify`)
  merges fragments in filename order (`01_`..`09_` first, then new `<feature>.json`)
  to generate the combined export table, ABI checks, trampoline `.mk` list, and
  host-test list without editing shared files.
  `source-epoch.py` invalidates timestamp-bearing objects when the epoch changes;
  `jobs.py` preserves caller jobserver tokens and bounds standalone core builds.
  `gate-record.py` validates structured local CI receipts from the fixed runner;
  `host-tests.sh --list` is its suite manifest, and `summary.json` records suite results.
  `tests/layout_baseline/build_contract.py` checks these build contracts;
  real-ELF controls in `check.py` run in the CI layout stage.
- `app/ui/room_*.c`: the room main menu (`room_bbr.c` portable BBR v4 tables,
  styles, camera and library case; `room_scene.c` GPU draw and final dither pass;
  `room_walls.c`/`room_board.c` the poster and corkboard). Room lighting is Day/Night; `theme.c` also supplies PSX3D/Simple; the room file is `assets/romfs/room/room.bbr`.
- `app/ui/shelf_colors.c` keeps box colours by game identity across catalog rebuilds and restores them after play.
- `app/ui/shelf_presentation.c` draws the active shelf view with the selected cover status.
- `app/ui/shelf_scene.c`: the room's Library (camera, visible spines, the case in the hands,
  case backs, top screen); `shelf_scene_spines.c` the close-up spine atlas and its bake, `shelf_scene_title.c` the title on a spine, `spine_caps.c` the PlayStation spine capitals (metrics `spine_caps_font.h` and 4-bit coverage `assets/romfs/font/spine_caps.cov` from `tools/art/spine_caps.py`, set by `spine_caps_layout.h`),
  `spine_finish.c` the paper and folds baked into each spine, `shelf_scene_wood.c` the procedural wood grain, `shelf_scene_draw.c` primitives, text, the desk
  and its cards; shared state in the private `shelf_scene_internal.h`.
- `apps/forwarder/` is the standalone 3DS Home Menu chainloader.
  `make forwarder-stub` builds its ELF and `make forwarder-template` packages
  the CIA templates in `build/3ds/forwarder/`. `tools/build/forwarder-cgfx.py`
  builds the animated case banners and `forwarder-romfs.py` stages the CIAs
  for the installed app. The stub and menu code share the
  APT argument validator in `app/services/bb_forwarder_arg.c`.
  `app/services/bb_forwarder.c` packs per-game metadata and launch arguments
  into that template and chooses a title ID from an ownership table
  (host suite `forwarder-cia`). `bb_forwarder_tx.c` installs and keeps the
  SD ledger as a cache of the installed shortcuts: each shortcut's .code carries its
  game identity, so launch and status checks read the console, and opening Add to Home
  Menu reconciles the ledger (host suite `forwarder-cia`: `tests/forwarder/transaction.c`,
  `ledger_sd.c`). The transient image in `overlays/forwarder/` runs the packer,
  transactions, cover conversion, and library search in the shared 64 KiB slot.
  `forwarder_banner.c` paints the front and spine atlas and writes banner sound
  into the selected template. On Add and Edit the cache-only lookup in
  `modules/resident/cover_forwarder.c` supplies the matching shelf logo.
  `overlays/forwarder/forwarder_spine.c` rotates it or sets the shortcut title
  in Collection capitals. The one case motion (a 9 second floating loop, `CHANNELS`
  in `tools/build/forwarder-cgfx.py`) is checked by `bash tests/forwarder/run.sh`.
  `bb_forwarder_sd.c` binds the transaction engine to AM and the SD ledger.
  `app/ui/forwarder_bridge.c` handles the startup argument, runs one inventory and snapshot check in `forwarder_check.inc` while the menu draws Cancel,
  and dispatches between `overlays/forwarder/` and `overlays/forwarder_media/` without nesting.
  `overlays/forwarder_media/` holds the player-facing Add to Home Menu UI (`fw_ui_model.c`, `fw_ui_screen.c`),
  bounded WAV reader (`fw_wav.c`), 3-second clip slicer with RMS silence-skipping and fade-out (`fw_clip.c`),
  PS1 direct CD-DA/XA ADPCM audio extractor (`fw_ps1_audio.c`), baseline JPEG decoder (`fw_jpeg.c`),
  snapshot thumbnail reader (`fw_snapshot.c`), and QR image URL decoder/validator (`fw_qr.c`).
  `platform/3ds/bb_forwarder_media_3ds.c` supplies the thin 3-look UI, camera, bounded HTTP, and audio preview ports;
  universal silent turbo-boot audio fallback lives in `systems/common/retro_turbo.c` and per-system `*_forwarder_audio.c`.
  `forwarder_launch.c` selects a verified shelf row and
  `forwarder_add.c` reads the embedded template for the menu action. The PlayStation adapter inspects disc metadata and
  the boot executable in `systems/ps1/ps1_forwarder*.c`.
- Physical input uses the masks in `include/breadbox/control_runtime.h`. `app/ui/bb_controls.c` reserves speed pairs before shortcuts, Pause and held Quick commands. GBA resolves at the wrapped speed call, Game Boy and NES before speed, and PlayStation at the registered pad callback. The native runners still apply their own pad and Turbo tables. Exercise them with `tests/control_view`, `tests/settings_b` and `tests/gb_speed`.
- PlayStation button shortcuts use `systems/ps1/ps1_button_actions.c` for held inputs and `ps1_button_states.c` for in-place Quick and private Undo. PlayStation reserves .st12 for Quick.state. The Save Slot path cases live in `tests/sd_paths/ps1_slot_paths.h`. The hold timer in `control_actions.h` is shared with `app/ui/bb_controls.c`.
- The Controls overlay in `overlays/controls_diagram/` uses `cd_model.c` for navigation, `cd_screen.c` for drawing,
  `app/ui/components/r15_picker.c` for the anchored action list with shared popup frame and row geometry,
  `cd_layout.c` for touch targets, `cd_picture.h` for each model's artwork and `cd_picture_tap.h` for direct taps.
  `cd_view.c`, `cd_retro.c` and `cd_ps1.c` expose the existing profiles through `control_view.h`. Each system passes
  its `cd_services` to `bb_controls_screen_open` in `app/ui/controls_diagram_port.c` for the shared frame and sidebar.
  The overlay and app pass the same button descriptors from `include/breadbox/ui_button.h`.
  Run `bash tests/control_view/run.sh` for geometry and edits. `bash tests/settings_b/run.sh` also checks gameplay input,
  separate profiles, restarts and reset in `tests/settings_b/controls_game.c` and `tests/settings_b/ps1.c`.
- Physical Controls swaps use the catalogue in `cd_view.c`. Cartridge systems commit a private profile in `cd_retro.c`.
  `cd_mini.inc` projects the play panel into editable touch targets.
  PlayStation stages a single snapshot in `app/ui/config_controls.inc` and `systems/ps1/gamecfg.c`.
  The optional `map_singles` mask supersedes legacy X/Y shortcuts without a second file write.
- `app/services/covers_fetch.c` schedules covers and game logos on the cover lanes.
  `covers_activity.c` publishes active transfers and tracks byte progress.
  `covers_record.c` resolves their library IDs and snapshots the names and disc path needed by a cover job.
  `covers_disk.c` handles local face discovery, path preferences and the cover and thumbnail cache.
  `app/settings/box_choices.inc` uses the shared picker, `app/services/box_pictures.c` prepares choices and previews on the file worker, and `shelf_home_stub.c` reads the held back scan.
  `shelf_scene.c` uploads it to linear memory for the existing back render target.
  The Save Import browser also handles read-only picture selection before any save transaction.
   `covers_jobs.c` is the lanes' job table and the one rule for what may run while a shelf return waits. Each system owns its spine-art policy.
  `shelf_color_cache.c` reads and writes compact box colours on the index worker.
  `spine_logo.c` resolves, packs and caches game logos. `app/ui/covers_spine.c` uploads them for the spine bake. `app/ui/spine_kept.c` keeps the shelf left for a game (colours and logos, one linear block), writes it after the game to `Cache/shelf/<system>/spines.pk` and reads it back for a return that finds nothing kept.
  `app/services/spine_recipe*.c` reads NES Spine Studio recipes and prepares the shelf textures. `modules/resident/spine_recipe.c` parses recipe fields, renders the cuts, and fits the downloaded Nintendo oval. `tools/spines/` builds the host preview from the same renderer.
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
- `core/plugins/gpu_pica/pica_upload_aliases.h` exposes renderer state for upload checks and rewind without adding storage.
- `core/plugins/gpu_pica/atlas_victim.h` selects texture-atlas eviction rectangles (test `pica-atlas`).
- `core/plugins/gpu_pica/pending_fills.h` (part of `gpu_pica.c`) keeps VRAM fills the GPU drew until the CPU
  needs that VRAM; a fill that wraps at x 1024 or y 512 is written at once (test `gpu-reference`).
- `tests/core/smc_edges.c` and `tests/core/device_edges.c` (suite `core-microtests`) check the recompiler and
  the PS1 devices at the RAM, mirror and VRAM edges against PSX-SPX; cases marked known are still wrong.
- `systems/nes/nes_progress.c` imports experimental battery saves, postcards and Continue before the first launch
  under the cartridge's headerless key. It verifies old state headers and payloads, leaves the old files intact,
  and records the import so deleted postcards stay deleted.
- `tests/nes_accuracy/` has the ROM-free QuickNES host runner, screen-result parser, Mesen reference runner, and job script. ROMs stay in temporary job storage.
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
Game Boy and NES are on by default (`BB_EXPERIMENTAL_GB=0` or `BB_EXPERIMENTAL_NES=0` leaves them out). Nintendo DS is off by default
(`BB_EXPERIMENTAL_NDS=1` adds it; `BB_NDS_EMULATOR_TEST=1` makes a package for the headless emulator, which has no system access).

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
core and frame functions. `systems/ps1/frame-text.ld` keeps GTE and frame
helpers beside PlayStation's frame code. `systems/gba/core-text.ld` orders
the GBA hot tiers, `frame-text.ld` places its presentation and callback code,
and `core-cold.ld` packs the remaining GBA code. The app's shared
GB/NES/SNES frame runner and DS frame routines use fixed adapter slots.
`tools/build/menu-layout.py` places annotated menu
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
`accepted-2650.json` retains the exact qualification lineage, `history/` the records against 0.9.0.
`source_id.py` is the checksum that names the reference's sources.
`function-diff.py BASE.elf NEW.elf` lists every function whose code differs
(run in the container; same path, epoch and commit for both builds).
Mark cold menus/saves `PSX3D_COLD` (`cold_code.h`). Speed claims
require Old hardware. Shared code holds no system policy; adapters own it.
- `app/ui/bb_card_postcards.c` resolves the selected playthrough. The transient overlay in
  `overlays/postcard_picker/` fills the shared postcard board from disk.
  `overlays/backups/` reads the active slot’s Continue history and game saves for the shared Load sheet.
  The startup loaders revalidate the chosen file and playthrough before restoring it.

UI uses shared components/tokens and American English.
The boot-loaded module runs data-pack parsing and recovery, Cache/Logs migration, and the
folder migration, ownership scans, generation recovery, cartridge identity readers, the SD-folder launch cards
(`app/ui/progress_cards.c`) and Setup's save move in folders builds; its window is 376 KiB there
(`include/breadbox/fixed_loader.h`). The app
supplies typed filesystem, clock, save and preset operations. The folder bridge
(`modules/resident/folders_bridge.c`) keeps filesystem fences, session leases and worker
dispatch in the app.

Downloaded game data lives in `app/services/datapack.c`, with manifest and file operations in
`datapack_manifest.c` and `datapack_files.c`. The cover worker stages sections and the idle library
validates and installs them. `tools/datapack/` builds and checks packs. `tools/presets/cover_presets.py`
generates the optional `cover-presets` box-art preset section (offline border/crop, logo ink bounds and spine
colours, matching the on-device rules). `tests/app/datapack/` tests
installation and recovery with the same readers the app uses.

See `docs/building.md`, `docs/dev/save-service.md`, `docs/auto-update.md`.
Keep evidence outside the checkout; no push, console contact or attribution
unless the task explicitly authorizes it.
