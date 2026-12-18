These synthetic MIPS programs execute the real production ARMv6 dynarec,
interpreter, GTE and memory handlers under qemu-arm. Run `bash tests/core/run.sh`;
needs gcc-arm-linux-gnueabihf, libc6-dev-armhf-cross and qemu-user. No ROM, BIOS,
network, console, or untracked file is used. The core is copied into a temporary
build; only the Linux platform stanza and relocated RAM/scratchpad mappings
are adapted to match the 3DS. Production sources are never rewritten in place.

- memory.c: 192 directed MFC0/MFC2/CFC2 cases (r0-r31, plain/branch-slot),
  4,000 random load-delay programs, 6,000 ALU/load/store programs, scratchpad
  guards and mirrors, and repeated emitted-store SMC invalidation.
- multipage.c: a 5,600-byte block spanning three pages; emitted stores and
  SPU DMA4 overwrite instructions in each page through four RAM aliases, then
  re-enter its cached start and compare all GPRs with the interpreter.
- gte.c: 12,000 random/edge NCCT/NCLIP/MVMVA guest programs, comparing every
  GPR and CP2 register with the interpreter, then repeating production codegen
  for exact cycles and busy-cycle state. FLAG is observed for MVMVA: the
  interpreter does not model dead-FLAG optimizations as an exact oracle.
- gte_sequences.c: 15,344 emitted GTE sequences whose outcome depends on
  recompiler routing, register liveness, stall accounting and where exceptions
  and interrupts land: every MVMVA selector (256), DPCS/INTPL/NCDS/DPCT with
  both sf and lm, AVSZ3/AVSZ4, in 14 shapes (after RTPT, busy GTE at entry, overflow exception between
  ops and in a delay slot, ORGB/FLAG/IR/IRGB reads, a GTE op across a branch and
  in a delay slot, a VBlank interrupt taken at the recompiler's first or second
  interrupt check or at an MTC0 that enables it, and a CTC2 to FLAG right after the
  op, so the recompiler runs its flagless version and its IR and colour saturation
  stay visible), 4 register sets including a
  translation that overflows. One digest per op and shape must match trunk's
  (gte_sequences.golden.h, regenerate with GTE_SEQ_PRINT=1 on trunk; rows the
  MVMVA stall fix changes come from the branch; compare two
  builds per sequence with GTE_SEQ_VERBOSE=1).
- liveness.c: a write before a branch whose delay slot overflows (and that the
  block overwrites later) must reach the exception handler, like the interpreter.
- state_restore.c: generated PS-X EXE that reads the scanline-clocked timer 1
  every loop; a state saved through the app's path (statefile.c, state_ext.c)
  after the count passes 0x1000 must save again byte for byte after its load
  and replay 60 frames identically; the card's "new card" flag survives a load
  unless the card changed, and states without the record load as before.
- determinism.c: generated PS-X EXE, HLE init, 60 frames, save-state restore,
  repeat; every frame's RAM/GPR/CP2 digest and cycle count must match. The PsyQ
  VSync wait must produce the same guest countdown at VBlank after preloading an
  accelerated loop from a state and when executing every guest instruction in the loop. Also checks that
  auto mode gives every disc the console frame period (566,203 cycles NTSC,
  49.75 Hz PAL) and that the option still forces 60/50 Hz.

Missing tools return SKIP (77). tools/build/host-tests.sh rejects any skipped
suite. CI installs the prerequisites and forces skips to fail. These are correctness
checks, not a model of real PICA rendering, Old 3DS cache behavior, or threads.
The ROM-based 13-heavy/6-standard/68-HLE gate remains an additional local gate.
