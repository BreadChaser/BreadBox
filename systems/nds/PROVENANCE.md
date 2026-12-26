Nintendo DS (BB_EXPERIMENTAL_NDS=1), BreadBox's own clean-room engine.

Everything in this folder is BreadBox's own code, GPL-2.0-or-later; the test fixture generator (`tests/make-rom.py`)
and bare-metal self-test ROM sources (`tests/rom/`) are CC0-1.0. No third-party DS emulator core or source code is
used anywhere in this engine.

What this folder has:
- Adapter & session: `sys_nds.c` (library probe and identity from the header, New 3DS only), `nds_header.c` (header
  checks), `nds_stub.c` (touch viewport mapping and stand-in pattern tests), `nds_run.c` (loads the cartridge into
  `bb_nds`, presents both 256x192 pictures, one per screen, stylus input, ARM7 SPU audio output, shared BreadBox pause
  card, Continue prompt, postcards, fast-forward, and START + SELECT to leave).
- ARM interpreter (`cpu/`, ARMv5TE for the ARM9 and ARMv4T for the ARM7): written from the ARM Architecture Reference
  Manual (instruction semantics, exceptions, modes) and GBATEK (the ARM7/ARM9 differences: unaligned halfword loads,
  a stored PC, load/store multiple with the base in the list, empty lists, BIOS-visible behaviour), with the ARM7TDMI
  and ARM946E-S technical reference manuals for the instruction sets each processor has. Oracles, run as black boxes:
  the public MIT-licensed `gba-tests` ROMs (jsmolka; arm.gba and thumb.gba pass on the ARMv4T core,
  `tests/cpu/gba_rom.c`), and qemu-arm user mode with an ARM926 model (`tests/cpu/diff_*`), plus hand-derived unit
  checks (`tests/cpu/units.c`).
- Machine model (`core/`, M3): written from GBATEK and the ARM946E-S / ARM7TDMI technical reference manuals:
  - `nds_cp15.c`: ARM946E-S CP15 ID, control register, ITCM/DTCM base/size/load-mode, MPU storage, WFI.
  - `nds_vram.c`: VRAM banks A-I (656 KiB), `VRAMCNT_A..I` mapping (LCDC, Main/Sub BG & OBJ, ARM7 VRAM, ExtPal).
  - `nds_mem.c`: ARM9 & ARM7 memory maps (4 MiB Main RAM, Shared WRAM + `WRAMCNT`, ARM7 WRAM, ITCM/DTCM, Palette,
    OAM, VRAM, BIOS vector stubs, GBA slot open bus).
  - `nds_cart.c`: Slot-1 cartridge interface (`AUXSPICNT`, `ROMCTRL`, `GAMECMD`, `CARDDATA`, normal commands
    `0x00`/`0x90`/`0xB7`/`0xB8`, `EXMEMCNT` ownership, IRQ 19, cartridge DMA trigger).
  - `nds_timer.c`, `nds_dma.c`, `nds_ipc.c`, `nds_rtc_spi.c`, `nds_io.c`, `nds_sched.c`: 4 timers per CPU (33.51 MHz,
    prescalers, cascade), 4 DMA channels per CPU (immediate/VBlank/HBlank/display/repeating multi-word card/GXFIFO, `DMAxFILL`), `IPCSYNC` +
    bidirectional 16-word `IPCFIFO`, interrupts (`IME/IE/IF`), ARM9 hardware divider & sqrt, `KEYINPUT`/`KEYCNT`/
    `EXTKEYIN`/`RCNT`, full 8/16/32-bit sub-word I/O writes, ARM7 Seiko S-3511A RTC (`0x04000138`), ARM7 SPI devices
    (dev 0 PMIC, dev 1 clean-room synthetic 256 KiB Firmware Flash including writable/erasable WFC & User Settings
    region `0x3FA00..0x3FFFF`, dev 2 TSC2046 touchscreen), and the 2:1 dual-CPU
    scanline scheduler (263 lines x 2130 master cycles).
  - `nds_bios.c`: HLE BIOS vector stubs, direct boot (binary loading, header copy, synthetic user settings with 1:1
    touch calibration, post-boot CPU/CP15 state), and SWIs (`WaitByLoop`, `IntrWait`, `VBlankIntrWait`, `Halt`,
    `Sleep`, `Div`, `CpuSet`, `CpuFastSet`, `Sqrt`, `GetCRC16`, `IsDebugger`, `BitUnPack`, `LZ77UnCompWram/Vram`,
    `HuffUnComp`, `RLUnCompWram/Vram`, `Diff8/16UnFilter`, `CustomPost`, and ARM7 `GetSineTable`/`GetPitchTable`/
    `GetVolumeTable` `SWI 1Ah/1Bh/1Ch`).
  - `nds_ppu.c` (M3b): scanline-based CPU 2D reference renderer for Main Engine A and Sub Engine B (display modes
    0/1/2, BG modes 0..5 text/affine/extended, regular and affine sprites, extended palettes, windows, alpha and
    brightness blending, BG/OBJ mosaic, Display Capture `DISPCAPCNT`, `MASTER_BRIGHT`, `POWCNT1` display swap).
  - `nds_gpu3d.h`, `nds_gpu3d.c`, `nds_gpu3d_rast.c` (M8): clean-room Nintendo DS 3D Geometry Engine & Software
    Rasterizer written strictly from GBATEK "DS 3D Video"
    (`https://problemkaputt.de/gbatek.htm#ds3dvideo`, `#ds3dmatrixcommands`, `#ds3dtexturecoordinates`,
    `#ds3dtextureformats`, `#ds3dalphablending`, `#ds3dswapbuffers`, `#ds3drearplane`, `#ds3dfog`, `#ds3dedgemarking`,
    `#ds3dantialiasing`, `#ds3dpolygonattributes`): Projection/Position/Vector/Texture matrix stacks (6-bit position
    stack pointer), 4-light Phong lighting, all 33 GXFIFO/direct commands with 256-entry post-SWAP FIFO buffering, ARM9
    GXFIFO DMA mode 7, `BOX_TEST`/`POS_TEST`/`VEC_TEST`, standard textbook 6-plane Sutherland-Hodgman homogeneous
    frustum clipping (Sutherland & Hodgman, 1974), backface culling, all 7 NDS texture formats including 4x4 compressed
    (all 4 modes, slots 0 & 2), toon/highlight shading, alpha test/blend with auto Y-sort vs manual translucent
    ordering, 5-bit 3D-over-2D BG0 blending, Clear Bitmap (`CLRIMAGE_OFFSET` + VRAM texture slots 2/3), Shadow Volumes
    (mode 3 stencil mask + non-self-shadowing shadow polygons), Edge Marking (`EDGE_COLOR[0..7]` + 50% AA blend),
    depth-indexed Fog (`FOG_COLOR`/`FOG_OFFSET`/`FOG_SHIFT`/`FOG_TABLE[32]`, color+alpha and alpha-only modes, per-poly
    & rear-plane fog enable), silhouette-edge Anti-Aliasing (5-bit edge coverage with internal fan diagonal exclusion),
    `DISPCAPCNT` 3D capture, and full mid-frame/mid-command save-state and rewind serialization.
  - `nds_spu.h`, `nds_spu.c` (M6): clean-room ARM7 Sound Processing Unit written from GBATEK "DS Sound" (16 channels,
    PCM8, PCM16, IMA-ADPCM with loop state, PSG channels 8..13 across all 8 duty cycles, 15-bit Noise LFSR channels
    14..15, volume/divider/pan/hold, `SOUNDCNT` routing and Ch1/Ch3 bypass, `SOUNDBIAS` 10-bit DAC clamp, Sound
    Capture 0/1, and a lock-free SPSC stereo ring designed for Core-2 output).
  - `nds_state.h`, `nds_state.c`, `nds_rewind.h`, `nds_rewind.c`, `nds_cheats.h`, `nds_cheats.c` (M7): all DS
    cartridge SPI backup types (`NONE`, EEPROM 512 B/8 KiB/64 KiB/128 KiB, FRAM 32 KiB, Flash 256 KiB/512 KiB/1 MiB/8 MiB) over
    `AUXSPICNT`/`AUXSPIDATA` with general protocol detection from SPI commands, page-write bursts, and address ranges
    (deferred on-disk `.sav` sizing until the first write, upward-only growth `8 KiB -> 32 KiB FRAM / 64 KiB EEPROM` and
    `256 KiB -> 512 KiB -> 1 MiB Flash`, and only 2 GBATEK-documented table entries `C2S` / `VAA` for chips SPI cannot
    distinguish before write/RDID), non-destructive wrong-family save refusal, and non-truncating adoption of existing
    valid save images through BreadBox's shared `bb_save` / `safefile` / `history` service (`bb_save_resize_battery`). Atomic versioned checksummed full-machine
    save states (`BBNDS001`, cartridge battery and backup SPI write-enable/transaction state strictly excluded from
    rewind and postcard restore, with post-restore writes persisted atomically to `<save>.pending` via `safefile.c`
    (`nds_pending.c`), archived into BreadBox Save History (`history.c`) on any second restore or decline, and offered
    for explicit player choice on quit or next launch so neither the newer committed save nor post-rewind progress can
    ever be lost), single-baseline streaming XOR-RLE/LZ rewind with 4 KiB Main RAM dirty-page tracking (`~5.1 MiB`
    fixed + 3 MiB circular delta ring, shared 6 snaps/sec cadence across PICA and CPU video paths), dual-screen stacked
    `128x192` RGB565 postcard thumbnails, and Action Replay DS (ARDS) cheat engine (`0x0..0xF` opcodes + SMC-safe write hook).
- GPU 2D & 3D hardware renderers (`gpu/`, M4 & M8): clean-room scanline snapshot planner, dirty-version cached BG layer
  & OAM sprite atlas renderer (`nds_gpu2d_plan.c`, `nds_gpu2d_sw.c`), 3DS PICA200 citro2d/citro3d hardware 2D backend
  (`pica/nds_gpu2d_pica.c`, using BreadBox's own `systems/gba/gba_picture_mix.h`, `gpu_state.h`, `index_gpu.c`, and
  `systems/common/retro_host.c` for PICA200 render-target, scissor, and top-down Morton texture conventions), and Step-1
  clean-room PICA200 3D backend (`nds_gpu3d_pica.h`, `nds_gpu3d_plan.c`, `pica/nds_gpu3d.v.pica`, `pica/nds_gpu3d_pica.c`) written
  from GBATEK "DS 3D Video" (`https://problemkaputt.de/gbatek.htm#ds3dvideo`, `#ds3dtextureformats`, `#ds3dpolygonattributes`)
  and citro3d/PICA200 conventions (dirty-cached decoded 7-format NDS textures, opaque + Y-sorted/manual translucent batch
  coalescing for flat/Gouraud/Modulate/Decal polygons, Picasso vertex shader, 256x256 VRAM RGBA8+D24S8 render target,
  direct Engine A BG0 hardware compositing, and seamless lazy SW materialization/fallback for Toon/Fog/Edge/Capture).
  The 2D GPU path is verified pixel-for-pixel against `nds_ppu.c` (`tests/core/test_gpu2d.c`) and in headless Azahar;
  the Step-1 3D GPU batch planner shares texture decoding (`nds_gpu3d_decode_texel`) and shading/blending
  (`nds_gpu3d_combine_tex`, `nds_gpu3d_blend_rgb555`) with `nds_gpu3d_rast.c`, is checked on host (`tests/core/test_gpu3d_pica.c`),
  and has run live in headless Azahar (`Display_List_2.nds` `native=5 fallback_lines=0`, plus `Textured_Cube`,
  `3D_Both_Screens`, and `Toon_Shading` matching SW output; not yet measured on real New 3DS hardware). Notes:
  5-bit texture modulation/decal/alpha blending is used in place of GBATEK's 6-bit internal color precision
  (up to 1 5-bit step approximation); the 5-bit silhouette AA coverage formula and 50% edge-AA blend are our own
  design; Shadow Volumes use a closed-volume equivalent rewrite of GBATEK `#ds3dshadowpolygons` (ID/stencil-reset/
  fog-AND match; open shapes with clipped rear faces differ, pending hardware capture).
- Recompiler (`jit/`, M5): clean-room ARM-on-ARM block recompiler for ARM946E-S (ARMv5TE) and ARM7TDMI (ARMv4T),
  written from the ARM Architecture Reference Manual (DDI 0100I), ARM946E-S / ARM7TDMI technical reference manuals,
  and GBATEK, using BreadBox's own `gba-core/` (`3ds/3ds_cache_utils.S`, `arm/arm_stub.S`) and `systems/gba/gba_jit.c`
  solely for 3DS executable-arena and whole-cache SVC (`0x92`/`0x94`) patterns:
  - `arm_emit.h`: fresh ARMv6K instruction emitter written directly from the ARM Architecture Reference Manual.
  - `nds_jit_stubs.c`: out-of-line ARMv6K memory fast-path stubs (Main RAM, ARM9 DTCM, ARM7 WRAM, 4 KiB SMC page tags)
    and C slow-path wrappers.
  - `nds_jit_compile.c`: ARM and Thumb block translator with backward NZCV flag-liveness analysis, cycle-exact and
    instruction-exact accounting (bounded worst-case block cost with guarded direct block links and interpreter tail
    stepping so slice deadlines match the interpreter identically), and early-exit handling for SMC/I/O IRQ/halt.
  - `nds_jit.c`: direct-mapped block hash cache, 4 KiB page + 4-byte word secondary SMC invalidation, Luma `svc 0x92/0x94`
    cache maintenance on 3DS (`__builtin___clear_cache` on Linux ARM), and M2 interpreter fallback.
- Verification (`tests/`): unit tests for every subsystem (`tests/core/test_mem.c`, `test_periph.c`, `test_bios.c`,
  `test_ppu.c`), bare-metal ARM9+ARM7 homebrew self-test ROM (`tests/rom/`, CC0-1.0) with deterministic RGB565
  frame-hash checks (`tests/core/test_rom.c`), CPU-heavy dual-CPU benchmark ROM (`tests/bench/`, CC0-1.0),
  `qemu-arm` ARMv6K lockstep verification (`tests/jit/test_jit_lockstep.c`) comparing full CPU state and instruction
  counts block-by-block and full machine state (both CPUs, timers, DMA, IPC, IRQs, all RAM, and exact cycle/instruction
  totals) in production linked-JIT vs interpreter runs across random ARM/Thumb streams, SMC regions, the self-test ROM,
  and the benchmark ROM, `tests/jit/test_jit_safety.c` verifying `WRAMCNT`/`VRAMCNT`/CP15 mapping invalidation,
  untracked-region fallback, emitter boundary guard words, near-full-cache lockstep, and slice-tail cache sync,
  `tests/jit/test_jit_icache.c` modelling a separate ARM11 instruction cache poisoned with ARM `UDF` words across every
  emit and patch path, `tests/core/test_sched_sync.c` verifying cross-CPU scheduler ordering against a 1-cycle-slice
  interpreter across IPCSYNC boundary sweeps, cross-CPU shared-RAM instruction-fetch ordering, uncached Main RAM &
  Shared WRAM dual-CPU ordering (with IRQs and IPC disabled), and generated two-CPU stress tests on both interpreter
  and ARMv6K JIT (accelerated by per-4 KiB page speculative dual-CPU slices with undo-log rollback to 1-cycle lockstep
  on conflict), `tests/core/test_gpu2d.c` verifying 9 synthetic and ROM M4 GPU 2D scenes (including mosaic, windows,
  blending, affine/extended/bitmap modes, all sprite modes, BG0 3D-source toggles, and randomized mid-frame register
  changes) pixel-for-pixel against `nds_ppu.c`, `tests/core/test_alloc_fault.c` fault-injecting every core, GPU 2D, and
  ARM JIT heap allocation point with clean fallback and zero crashes, `tests/core/test_spu.c` checking M6 SPU output
  against independently computed GBATEK waveforms, `tests/core/test_io_widths.c` verifying 8/16/32-bit I/O widths, RTC
  S-3511A (12h/24h), SPI PMIC/Firmware, and Display Capture parity, `tests/core/test_state_rewind.c`,
  `tests/core/test_ds_rewind.c`, and `tests/core/test_nds_save_safety.c` verifying all 7 backup types, in-flight SPI
  `WEL` isolation and branch-protected pending-copy save safety across rewind and postcard restore, cold-reload save
  preservation and explicit promotion, 33 verified fired power-cut checkpoints (`safe_test_crash_after == -2`) through
  `bb_save.c`/`safefile.c`/`history.c`, dual-screen `128x192` postcard thumbnails, PICA/CPU 6 snaps/sec cadence, and
  10-second dirty-page XOR rewind on both host and ARMv6K JIT, `tests/core/test_cheats_ards.c` verifying Action Replay
  DS cheat decoding and SMC-safe RAM writes, and `tests/core/test_homebrew_boot.c` +
  `tests/homebrew_demos/build_demos.py` (CC0-1.0) booting 64 freely licensed homebrew programs (55
  `devkitPro/nds-examples` including 14 3D examples + 9 clean-room CC0-1.0 DS feature demos) with 0 internal CPU PPU vs
  GPU 2D pixel diffs, plus `tests/core/test_gpu3d.c` verifying matrix stacks, `BOX_TEST`/`POS_TEST`, GXFIFO DMA mode 7,
  4x4 compressed textures, and CPU/GPU2D 3D composition parity.
