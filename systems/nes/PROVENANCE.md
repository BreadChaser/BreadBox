QuickNES core: https://github.com/libretro/QuickNES_Core
Pinned upstream commit: 26bb785c9deddb66a17717b21bb4e328f03ade32 (2026-10-28 download).

Upstream root LICENSE is GPL version 2. Individual emulator sources retain
Shay Green's LGPL-2.1-or-later notices. The repository supplies GPL version 2 at its root; no broader
licence grant is assumed for files without an individual notice.
All upstream notices and the root LICENSE are retained. Treat the combined
adapter/core under GPL version 2, with LGPL component obligations preserved.
The bundled RGB palettes are the upstream QuickNES tables in `libretro/libretro.cpp`,
including FirebrandX, Wavebeam, Sony CXA2025AS, AspiringSquire, BMF and RGBSource.
They are covered by the upstream GPL version 2 text.

Changes: replace build Makefile with a reviewed out-of-tree CTR adapter (original
retained as Makefile.upstream). The 3DS build omits the core's translated libretro
option tables. Omit .git, .github and jni build metadata, and nes_emu/tools/proto
(an unused prebuilt x86-64 Linux executable without matching source).
Edits by this project (all under the same licence as the file they touch):
- libretro/libretro.cpp: cheat entry points (raw RAM and Game Genie), session cache and memory-map reset on
  each load, save state with the sound state appended (fixed size).
- nes_emu/Nes_Ppu.cpp, Nes_Ppu_Impl.cpp/.h: VBL clear, NMI-enable and odd-frame skip sampled at hardware dots;
  MMC2/MMC4 latches, name tables and CHR RAM saved whole; registers kept in range on load; chr bank wrap.
- nes_emu/Nes_Apu.cpp/.h, apu_state.cpp: frame IRQ time and DMC clock restored with a saved state; counters
  kept in range on load.
- NES PAL runs with the 2A07 CPU clock, 312-line picture timing and PAL noise and DMC periods.
  Region comes from NES 2.0 timing, clean iNES PAL flags or a regional name. The state stores the
  fractional frame phase. Older experimental PAL progress recorded at NTSC timing retains game state
  and restarts the mixer at the correct rate.
- nes_emu/Nes_State.cpp/.h, Nes_Core.cpp/.h, Nes_Emu.cpp/.h, nes_data.h: whole-state validation, fixed-size
  blocks, the $6000 window recorded, audio state.
- nes_emu/Blip_Buffer.*, Multi_Buffer.h, Nes_Buffer.*: sound buffer state that travels inside a save state.
- nes_emu/Nes_Cart.cpp, Nes_Mapper.cpp/.h: check iNES and NES 2.0 sizes before allocating banks. Refuse a cartridge
  without program ROM, and wrap PRG banks on small ROMs.
- nes_emu/mappers/mapper004.hpp (IRQ clocking), mapper005.hpp (ExRAM saved, $5130 reachable, IRQ re-armed on
  load), mapper030.hpp and mapper190.hpp (registers saved).
- nes_emu/emu2413_state.cpp: expansion sound state kept in range on load.
- nes_emu/nes_util.cpp/.h, Nes_Mapper.cpp/.h and Nes_Emu.h: six-letter Game Genie codes keep value bit 3
  and have no compare value. Cartridge reads use a lazy shadow of the mapper's current PRG windows
  for active codes, leaving physical ROM bytes intact even when they appear at multiple CPU addresses.
All other upstream source files are unmodified. The tests in tests/nes_accuracy and
systems/nes/tests are original to this project (CC0-1.0 cartridges, GPL runner).
No upstream scripts executed during import. Makefile.common and compile/archive
rules reviewed before building.

The LGPL-2.1 licence text is also supplied as COPYING.LESSER (the standard
verbatim text from the local libxdp licence package). This adds no core code.
