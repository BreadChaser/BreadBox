# Local core changes

- `libpcsxcore/cdriso.c`: propagate failed CHD hunk reads as `-1` before copying
  sector or subchannel data. Invalidate the overwritten cache slot on failure;
  record a hunk identity only after a successful read. Regression coverage:
  `tests/chd_read/`.
- `libpcsxcore/cdriso.c`: retain one audio file handle for multi-file CUE
  playback. Invalid CUE files fail when opened directly. A stale sidecar
  preserves fallback to the selected image. During playback, an unavailable
  audio track stays silent until the disc is reopened. Regression coverage:
  `tests/cue_tracks/`.
- `libpcsxcore/cdrom.c`: keep the drive moving to an explicit seek's target
  when a new command replaces its pending completion response. Pause can
  return a temporary not-ready error and succeed after the seek finishes.
  Regression coverage: `tests/cdrom_seek/`.
- `libpcsxcore/cdrom.c`: deliver queued sector read failures as DiskError
  after the outstanding interrupt is acknowledged. Preserve the last good
  sector buffer on failure. Regression coverage: `tests/cdrom_seek/`.
- `libpcsxcore/gte_arm.S`: on ARMv6 the flagless MAC-to-IR conversion with
  lm=1 saturated IR to 0..65535; the PS1 (and the flag version, the C GTE
  and the ARMv5 form) limit it to 0..32767. `usatx` now saturates to
  bit-1 bits like its ARMv5 form. Regression coverage: `tests/gte_flagless/`
  (also checks the flagless ARM RTPS, RTPT and NCLIP against the C GTE).
- `libpcsxcore/gte_dpcs_arm.S`: an ARMv6 `gteDPCS_part_shift` (same MAC and
  FLAG) that the recompiler calls for DPCS with sf=1; Silent Hill uses it
  about 1,200 times a frame. Linked after the PICA atlas helper
  (`core-first.ld`); the C version stays linked at its pinned address.
  Regression coverage: `tests/gte_dpcs/`.
- `libpcsxcore/gte_dpcs_arm.S`: `gteMVMVA_color_nf_arm`, a flagless colour-matrix
  MVMVA (mx=2) that leaves the GTE registers byte-for-byte as
  `gteMVMVA_generic_nf`. The recompiler still uses the generic handler path for
  it (same stall accounting and liveness); Gran Turismo 2 runs ~870 a frame.
  It keeps the stack 8-byte aligned for the parts' C fallback (cv=0/1
  translation that can overflow).
  Regression coverage: `tests/gte_dpcs/`, `tests/core/gte_sequences.c`.
- `new_dynarec/assem_arm.c`, `libpcsxcore/gte_dpcs_arm.S`: the rotation/light
  matrix MVMVA route no longer saves and restores r10 (the recompiler's cycle
  count) around the GTE stall check, which dropped the stall (MVMVA after
  RTPT: 9 cycles instead of 30, like the C handlers and DuckStation). It calls
  `gteMVMVA_part_*_keepcc_arm`, which keep r10 around the unchanged
  `gte_arm.S` parts (late section). Same sizes and addresses.
  Regression coverage: `tests/core/gte_sequences.c` (mx 0/1 timed like mx 2).
- `new_dynarec/new_dynarec.c`: the liveness pass treats a branch whose delay
  slot may raise an exception like an instruction that may except (every
  register needed), so a write before the branch is no longer deleted as dead
  when the exception handler would see it. The four "merge in delay slot" steps
  are one helper, `ds_unneeded` (gap-packed `.bb_menu.text.1`); `pass2b_unneeded_regs`
  keeps its pinned size. Regression coverage: `tests/core/liveness.c`.
- `libpcsxcore/gte_colour_arm.S`, `gte.c`: on ARMv6 the recompiler's flagless
  DPCT (sf=1, lm=0) and AVSZ4 are ARM versions that leave every GTE register
  as the C versions do (Crash 2, NFS and R4 run DPCT ~60-110 times a frame,
  ~250 instructions each in C). The flagless handler table points at them;
  the C versions stay linked (`gte_colour_c_nf`). In the pinned hot section `.bb_hot.text.gte` / `.bb_hot.rodata.gte` (placed at their measured addresses by
  systems/gba/core-text.ld and tools/build/system-linker.py, pinned in tools/layout/data-pins.json "hot").
  Regression coverage: `tests/gte_dpcs/colour.c`, `tests/core/gte_sequences.c`.
- `plugins/gpulib/gpu.c`: skipped lists execute GP0(02h) fills outside the
  scanout and drawing rectangles immediately. Replacing these texture clears
  with a later pending fill left old letters in Symphony of the Night.
  Regression coverage: `tests/core/skipped_fill.c`.
- `new_dynarec/assem_arm.c`, `new_dynarec.c`: three stubs reserved less room
  (20 and 24 bytes) than their code takes, so a literal could end up out of
  reach and its load became another instruction. Upstream has the same numbers.
  The room now follows from the code, builds with asserts check it at every
  `literal_pool()` call, and a block with a literal out of reach is compiled
  again with its literals close to their loads. Regression coverage: `tests/core/block_edges.c`.
- `libpcsxcore/mdec.c`, `libpcsxcore/mdec_arm.S`: on ARMv6 the movie decoder's
  inverse transform and 24-bit colour output are ARM versions with the same
  results; the C versions stay for other processors. They share the address
  room the C versions had (`systems/ps1/core-text.ld`).
  Regression coverage: `tests/mdec/`.
- `plugins/gpu_pica/pica_drawn_state.h`: the renderer's variables that the
  frontend reads, declared once and never const (they change); `gpu_pica.c`
  includes it, so a declaration that no longer fits fails the build.
