#pragma once
// Renderer state that other files read (systems/ps1): what the GPU drew that
// software VRAM hasn't seen yet, and the uploads that wait for a GPU frame.
// The renderer changes all of it, so nothing here is const: a compiler may
// keep the value of a const object across a call. Never write these from
// outside, and read them only on the renderer's thread. gpu_pica.c includes
// this file too, so a declaration that no longer fits the variable is an error.
#include <stdbool.h>
#include <stdint.h>

extern int pica_debug;                     // gldbg, gpu_pica_debug.h
extern uint16_t pica_drawn_blocks[32];     // 64x16 blocks (RTT old)
extern uint32_t pica_drawn_tiles[64][4];   // 8x8 tiles (RTT new)
extern bool pica_rtt_detected;
extern int pica_pending_uploads;
