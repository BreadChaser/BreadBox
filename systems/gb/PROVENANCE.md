Gambatte libretro upstream: https://github.com/libretro/gambatte-libretro
Commit: 138bcbbf311300a271896bf93a76370c72cab339 (2026-11-20).

The emulator sources grant GPL version 2. The combined executable can be
distributed under GPL version 2 using BreadBox's GPL-2.0-or-later grant.
The libretro support files retain their individual notices, including the
Expat licence of the blipper audio resampler.

Local changes:

- Omit upstream CI, extra translations and other non-build root
  files. Keep upstream Makefile.libretro for reference and use a local
  out-of-tree Makefile. Build RGB565 with single-player and English-only
  options. CTR C++ objects emit fini-array entries for arena teardown.
  Place the independent save table in those arrays too, avoiding a local
  static destructor registered at process exit.
- Omit the separately GPLv3-marked cosine resampler and its option and use
  upstream's fixed-point blipper. Refuse a load if its resampler or video
  allocation failed. Skip the BIOS presence check when boot loading is off.
- Value-initialize state snapshots so inactive mapper and palette fields
  serialize as zero instead of copying stack contents.
- No source change for statics that live in resident data (the input object,
  the null envelope event, the ROM path string): the build restores the core's
  initialized data on every load (`gb_CORE_RESTORE_DATA` in core.mk; see
  docs/dev/libretro-host.md).
- Hand the sound unit's per-sample deltas straight to the resampler
  (`GB::setSoundDeltaOutput`, `PSG::setDeltaOutput`, `blipper_push_stereo_deltas`
  replacing the per-channel `blipper_push_samples`): same deltas at the same
  clock steps, without the prefix-sum pass over the buffer and with four
  frames tested per step. Equal channel changes share a filtered impulse.
  The right channel is reconstructed before its rounding and clipping.
  tests/gb_blipper compares the result against independent channel scans.

- Post-boot CPU registers (`src/initstate.cpp` setInitState, `src/gambatte.cpp`): a Game Boy Color in Color mode
  now hands over the documented values (A 11 F 80 B 00 C 00 D FF E 56 H 00 L 0D) instead of the plain Game Boy
  ones, and a plain Game Boy's F follows the header checksum (B0, or 80 when it is 00); Pan Docs "Power Up
  Sequence". tests/gb_host/boot.c checks all three. Color DIV/LY at hand-over are left as they were (undocumented).

BreadBox build variants (build/3ds/Makefile; Game Boy is on by default, `BB_EXPERIMENTAL_GB=0` leaves it out): `BB_GB_NEW_ONLY=1`
makes the system a New 3DS one; `BB_GB_BETA=1` appends " (beta)" to its name. The "Palette"
setting (Gray = black and white by default, Green, Pocket) selects the core options in `gb_retro.c`.
- Real-time clock: the clock a battery keeps is one 24-byte block per cartridge type (`Rtc::Persist`,
  `HuC3Chip::Persist`: base and halt time, halt and day-carry flags, latched registers, the HuC3 latched value),
  exposed through `RETRO_MEMORY_RTC` instead of the 8-byte base time, so `gb_retro.c` and the save service store and
  restore all of it. `GB::reset` keeps the clock (it used to restart it from the host time).
- Memory (docs/dev/gb-memory.md): the build renames the core's allocation and file calls to BreadBox's session
  arena; `core/session_prelude.h` (included first in every C++ object) compiles the C++ library's templates into the
  core; `MemPtrs::reset` takes its block with `new (std::nothrow)` and the load fails on NULL; libretro-common's
  `retro_vfs_file_get_path_impl` returns NULL instead of calling `abort()` for a NULL stream. `retro_cheat_set`
  resizes first and moves its copy of the code into place before the cheats are applied, so the arena can refuse a
  cheat at any allocation and leak nothing.
- One copy of the cartridge: with `retro_game_info.data` NULL, `Cartridge::loadROM` reads the header and then the
  whole file straight into its ROM array through the host hooks `bb_gb_core_head` / `bb_gb_core_body`
  (`gb_retro.c`); `retro_load_game` takes the internal name from the same header.
- Which cartridges load: the Sachen MMC1 detector and the supported header-type table now live in
  `src/mem/cart_support.h`, included by `cartridge.cpp` (which loads with them) and by the launcher in
  `systems/gb/gb_cart.c` (which lists with them). A host test loads all 256 type bytes and a Sachen dump through the
  real core and requires the launcher to agree.
- NT New and BBD cartridges use their own banking rules. Header and logo signatures
  follow mGBA cartridge detection. NT New maps two separate 8 KiB banks, and BBD
  can permute ROM address and data lines. Generated cartridges in tests/gb_cart
  exercise both mappers and their save states.
