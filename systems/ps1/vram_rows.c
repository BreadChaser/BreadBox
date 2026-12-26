// CPU to VRAM transfers in whole rows (docs/building.md).
//
// gpulib copies a transfer row by row through memcpy: about 84 instructions
// for a row of 24 pixels, and a movie sends 1,600 of those a frame. Here the
// rows in the middle of a transfer are copied in one go. The first row
// (gpulib starts the transfer with it) and the last one (it finishes there:
// texture caches, display) go through gpulib as before, and so does every
// transfer with something special: odd widths or places, mask bits, wrapping,
// a second VRAM, the GPU thread (it queues a whole transfer, but not a part).
//
// The core keeps its code: psxDma2's call comes here through --wrap in the
// core's partial link.
#include <stdint.h>
#include <string.h>
#include "../../core/plugins/gpulib/gpu.h"
#undef noinline   // the core's macro; cold_code.h spells the attribute
#include "cold_code.h"
#include "movie.h"

BB_MENU_OBJECT;   // in the gap room: nothing measured moves

extern uint16_t *psx3d_vram2;
extern int pica_debug;

enum { STRIDE = 2048, FEW_ROWS = 4 };

// rows of words from src, packed, to dst
static void copy_rows(uint16_t *dst, const uint32_t *src, int words, int rows)
{
#ifdef __arm__
	// Movie strips: the source was just written by the decoder and is not in
	// the data cache (it takes no lines for writes), so ask for it early.
	int skip = STRIDE - words * 4, left;
	__asm__ volatile(
		"1:	pld	[%[s], #96]\n"
		"	subs	%[n], %[w], #8\n"
		"	pld	[%[s], #128]\n"
		"	bcc	3f\n"
		"2:	ldmia	%[s]!, {r4-r9, r12, lr}\n"
		"	subs	%[n], %[n], #8\n"
		"	stmia	%[d]!, {r4-r9, r12, lr}\n"
		"	bcs	2b\n"
		"3:	tst	%[n], #4\n"
		"	ldmneia	%[s]!, {r4-r7}\n"
		"	stmneia	%[d]!, {r4-r7}\n"
		"	tst	%[n], #2\n"
		"	ldmneia	%[s]!, {r4-r5}\n"
		"	stmneia	%[d]!, {r4-r5}\n"
		"	tst	%[n], #1\n"
		"	ldrne	r4, [%[s]], #4\n"
		"	strne	r4, [%[d]], #4\n"
		"	subs	%[r], %[r], #1\n"
		"	add	%[d], %[d], %[k]\n"
		"	bne	1b\n"
		: [d] "+r"(dst), [s] "+r"(src), [r] "+r"(rows), [n] "=&r"(left)
		: [w] "r"(words), [k] "r"(skip)
		: "r4", "r5", "r6", "r7", "r8", "r9", "r12", "lr", "cc", "memory");
#else
	for (; rows; rows--, dst += STRIDE / 2, src += words)
		memcpy(dst, src, words * 4);
#endif
}

void __wrap_GPUwriteDataMem(uint32_t *mem, int count)
{
	if (gpu.async || psx3d_vram2 || (gpu.ex_regs[6] & 3) || (pica_debug & MOVIE_OFF)) {
		GPUwriteDataMem(mem, count);
		return;
	}
	// The transfer starts now: its first row. (During a transfer the words
	// that wait are pixels, whatever they look like.)
	if (!gpu.dma.h && gpu.cmd_len == 3 && gpu.cmd_buffer[0] >> 29 == 5) {
		int words = (((gpu.cmd_buffer[2] - 1) & 0x3ff) + 1) >> 1;
		if (count > words * FEW_ROWS && (gpu.cmd_buffer[2] & 1) == 0) {
			GPUwriteDataMem(mem, words);
			mem += words;
			count -= words;
		}
	}
	if (gpu.dma.h > FEW_ROWS && !gpu.dma.is_read && !gpu.dma_start.is_read && !gpu.dma.offset && !gpu.cmd_len &&
	    !((gpu.dma.w | gpu.dma.x) & 1) && gpu.dma.x + gpu.dma.w <= 1024) {
		int words = gpu.dma.w >> 1, y = gpu.dma.y & 511, rows = count / words;
		if (rows > gpu.dma.h - 1)
			rows = gpu.dma.h - 1;
		if (rows > 512 - y)
			rows = 512 - y;
		if (rows > 0) {
			copy_rows(gpu.vram + y * 1024 + gpu.dma.x, mem, words, rows);
			gpu.dma.y = y + rows;
			gpu.dma.h -= rows;
			mem += rows * words;
			count -= rows * words;
			if (!count)
				return;
		}
	}
	GPUwriteDataMem(mem, count);
}
