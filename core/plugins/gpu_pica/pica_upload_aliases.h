#pragma once
// Private declarations for gpu_pica.c only. GCC aliases require their targets in this translation unit.
// ------------------------------------------------------------------ PSX3D upload check
// Names for the state other files read (pica_drawn_state.h). Aliases: no code
// or storage of their own.
#include "pica_drawn_state.h"
extern u16 pica_drawn_blocks[32] __attribute__((alias("drawn")));
extern u32 pica_drawn_tiles[64][4] __attribute__((alias("fine_drawn")));
extern bool pica_rtt_detected __attribute__((alias("rtt_detected")));
extern void pica_readback_all_sync(void) __attribute__((alias("pica_readback_all")));
extern C3D_Tex pica_vram_target __attribute__((alias("vram_tex")));
extern int pica_pending_uploads __attribute__((alias("npend")));
