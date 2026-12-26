# Loadable cores (Game Boy, NES and, behind a flag, Nintendo DS)

A core with `<id>_CORE_LOADABLE_KIB` in its `core.mk` is not linked into the app. It is linked on its own at a fixed
address inside the executable arena, stored in RomFS as `cores/<id>.bin`, copied into the arena when one of its games
starts and dropped when the game ends. The release build loads both the Game Boy core (Gambatte) and the NES core this way.

Why: the app has three load segments and every speed measurement on the Old 3DS is for one layout of them. Linking the
Game Boy core into the app moved all 55 pinned core addresses (constants 52 pages, data 67-72 pages), and a whole-page
shift of the cores' data costs speed on the Old. With the core loadable, a Game Boy build links the app with the
shipping profile: the same pins and fixed windows, its adapter in the layout's gaps (`BB_MENU_OBJECT`).

## Build

1. `tools/build/core-blob.py` builds the core's object as before (`build/systems/<id>/<id>_core_blob.o`: allocation
   and file calls renamed to the session arena, `core_memory.py`), the entry wrappers
   (`retro-bindings.py --session-memory --loadable`: every entry through the image's entry table) and `loadable.h`.
2. The app links with the shipping profile; `system-linker.py` leaves loadable cores out.
3. Right after the app's link (`build/3ds/Makefile`, the same recipe, so every app relink relinks the core),
   `tools/build/core-loadable.py`:
   - `stamp`: writes the app's identity into `bb_core_app_id` (`systems/gb/gb_app_id.c`): the first 16 bytes of a
     SHA-256 of every loaded byte of the app with those 16 bytes zero;
   - `link`: links the core at the arena's first whole page (`ndrc_bss` rounded up; pinned) with a generated linker
     script and header. Its calls to the C library and the app's session functions resolve to the app's own
     addresses through a symbol file cut from the app (`-R`, like `--just-symbols`). Library code the app does not
     have is linked into the image, only from the reviewed members `core_memory.STATIC_MEMBERS`. The symbol file
     holds only what the image may take from the app (`core_memory.importable`: the core's import contract
     `_ALLOWED`, its session functions, `STATIC_IMPORTS`), so anything else fails the link; the map's cross reference
     is checked against the same list. No PIC, no GOT, no unwinding tables (`/DISCARD/`). Output: `assets/romfs/cores/<id>.bin`
     (ignored by git; removed by a build without the system) and `build/systems/<id>/blob/<id>_core.elf` (symbols for
     crash addresses; never in RomFS). Every CIA/CXI first runs `core-loadable.py verify`: the RomFS image must be the
     one just linked against this ELF (identity, CRC), and a build without the system has no `cores/` folder.

## What a Game Boy build changes in the app

All 55 pins, the eight fixed windows, every hot-table definition and the load segments are the shipping build's
(the zeroed tail of the data segment is longer by the glue's late state, inside the same last page). Its gap draw is
declared in `tools/layout/gap-budget.d/sys-gb-blob.json`. Differences: the alignment gaps
hold the Game Boy files (`BB_MENU_OBJECT`: adapter, cartridge checks, session memory, loader, wrappers, and the shared
runner `retro_ctr.c`) and the shared functions only the Game Boy uses (`BB_GB_GAP` in `retro_host.c`, `bb_session.c`,
`bb_profile.c`, built with `-DBB_RUNNER_GAPS`); flag-only strings are `BB_MENU_CONST`; flag-only zeroed state is
late zeroed state or in the data gaps. A few shared functions still have flag-only branches inside them (launch refusal
reasons, the pause card's picture warning, the save service's job bookkeeping), so the frontend's freely growing
window holds a few hundred bytes more and the functions after them sit that much later; calls from the cores to them
(the small-block heap wrappers, `log_printf`) differ by that displacement. The layout gate explains every differing
word of the PlayStation core, libraries, frame code and GBA frame code as gap contents, or a relocated call/pointer to
such a moved symbol (a heap bound for offsets), and fails on anything else; the shipping string pool is kept in the same
order (Game Boy-only literals are BB_MENU_CONST copies, Game Boy-only functions sit last in their file)
(`config-report.py --require --maps`). The CRC is integrity (a damaged or replaced file), not authentication: the app
identity binds an image to its build, nobody signs it. A flag-off build is identical to trunk apart from the commit label.

## Session state in the slot

The loadable cores' zeroed state that exists only while a game runs (the session allocator and its handle table, the
cartridge stream, the callbacks the core was given, the runner's cheat list) is marked `BB_SESSION_BSS`
(`include/breadbox/cold_code.h`). The link reserves one shared slot after the largest permitted core image
(`core.mk` `<id>_CORE_SESSION_STATE_KIB`, `system-linker.py`). Each loadable core claims enough space to include
that slot. Every claim zeroes it. PS1 and GBA use the same physical memory during their sessions.
State the menus use, such as settings profiles and Home's Continue cache, stays in the app image.

## Image header (`include/breadbox/core_blob.h`)

Magic, format, header size, entry count, the app identity, load address, file and memory size, the constructor and
destructor arrays, the libretro entries in `retro-bindings.py ENTRIES` order, the code's bounds and a CRC-32 of the
whole image (written by `core-loadable.py` after the link). Checked before a byte runs: an image from another build
(identity), for another address, cut, grown, larger than its room, damaged or replaced at the same size (CRC), or with
an entry or constructor outside its code or misaligned for ARM/Thumb is refused with a notice and never run.
With several loadable cores, the image identity also includes the system ID so another system's image is refused.

## Load and unload (`systems/gb/gb_blob.c`)

The session has claimed the arena (`bb_exec_claim`: pages made readable, writable and executable, zeroed, data cache
flushed, instruction cache cleared). `run()` then reads the image straight into place (no heap buffer), checks it, clears
its statics, flushes the data cache over it and clears the instruction cache with the claim's own calls
(`svcFlushProcessDataCache`, `gpsp_ctr_clear_cache`). No other service call is used. Binding the core runs its
constructors from the header; closing it runs its destructors. The session's release zeroes the whole arena and runs the
claim's cache sequence again, so a PS1 or GBA session after a Game Boy one finds the arena exactly as after any other
session. A fresh image per launch is the core's data restore (`RESTORE_DATA` only matters for the host tests' linked
core).

Without system access (Azahar disables it, `__ctr_svchax`), the arena is not executable and the Game Boy core is refused
with a notice.

## Tests

`tests/core_blob/`: every header refusal, short and growing files, constructor arrays outside the image, the identity
covering every loaded byte, the import rules, and the generated wrappers. The layout gate builds Game Boy on and fails
unless every pin and fixed window holds and the PlayStation and GBA code words are unchanged
(`tools/layout/gb-report.sh`).

## The Nintendo DS image (`BB_EXPERIMENTAL_NDS=1`)

The DS engine is not a libretro core: its session draws through the PICA200 itself. It is an image all the same
(`systems/nds/core.mk`, `nds_CORE_LOADABLE_RUNTIME := cxx`: direct entries, and the image allocates from the app's heap).
Its 21 entries are stubs except `get_memory_data` / `get_memory_size`, which hand out a table of the 62 engine functions the
app calls (`systems/nds/nds_api.def`, one line each). The app has a jump of the same name for each (`nds_api.c`, written once
from the list), so its calls keep their names and C types; `bb_nds_api_attach` refuses a table with a pointer outside the
image's code. The PICA200 drawing (citro3d) stays in the app (`systems/nds/pica/`). The image is about 214 KiB in RomFS and
520 KiB in memory of a 768 KiB slot; the recompiler's cache is the 4 MiB of the arena behind it. A flag-off build has none
of this: `cores/nds.bin` does not exist. `BB_NDS_EMULATOR_TEST=1` (test packages only) loads the image where the headless
emulator has no system access.
