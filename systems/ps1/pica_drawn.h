// Which parts of VRAM the GPU renderer drew and software VRAM hasn't seen yet
// (gpu_pica.c). Read it only where the renderer runs on the caller's thread.
#pragma once
#include "../../core/plugins/gpu_pica/gpu_pica_thread.h"
#include "../../core/plugins/gpu_pica/pica_drawn_state.h"

#define RTT_OLD 262144
#define RTT_FORCE_NEW 1048576

static __attribute__((__noinline__, __unused__)) bool gpu_newer(int x, int y, int w, int h)
{
	if ((pica_debug & RTT_OLD) || (!pica_rtt_detected && !(pica_debug & RTT_FORCE_NEW))) {
		int bx0 = x >> 6, bx1 = (x + w - 1) >> 6;
		uint16_t m = (uint16_t)(((2u << bx1) - 1) & ~((1u << bx0) - 1));
		for (int by = y >> 4; by <= (y + h - 1) >> 4; by++)
			if (pica_drawn_blocks[by] & m)
				return true;
		return false;
	}
	int bx0 = x >> 3, bx1 = (x + w - 1) >> 3;
	for (int by = y >> 3; by <= (y + h - 1) >> 3; by++)
		for (int word = bx0 >> 5; word <= (bx1 >> 5); word++) {
			int lo = word == (bx0 >> 5) ? (bx0 & 31) : 0;
			int hi = word == (bx1 >> 5) ? (bx1 & 31) : 31;
			if (pica_drawn_tiles[by][word] & (~0u << lo) & (~0u >> (31 - hi)))
				return true;
		}
	return false;
}
