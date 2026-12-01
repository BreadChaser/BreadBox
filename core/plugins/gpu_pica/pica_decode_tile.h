#ifndef PICA_DECODE_TILE_H
#define PICA_DECODE_TILE_H

#include <stdint.h>

void ps1_decode_4bit_tile(const uint16_t *src, uint32_t *band_dst,
	const uint32_t *pal, int band_step_bytes);
void ps1_decode_8bit_tile(const uint16_t *src, uint32_t *band_dst,
	const uint32_t *pal, int band_step_bytes);

#if (defined(__3DS__) && defined(PICA_LAYOUT_SPLIT)) || defined(PICA_SIM_DECODE_TILE)
#define PICA_USE_TILE_DECODE_CLUT 1
static inline int pica_decode_tile_fast(int depth, uint32_t win,
	const uint16_t *vram, int px, int py, int tu, int v0,
	uint32_t *dst, int aw, int ah, int au, int ay0, const uint32_t *pal)
{
	if (win)
		return 0;
	if (depth == 0) {
		ps1_decode_4bit_tile(vram + ((py + v0) & 511) * 1024 + ((px + tu / 4) & 1023),
			dst + (((ah - 1 - ay0) >> 3) * (aw >> 3) + (au >> 3)) * 64, pal, aw * 32);
		return 1;
	}
	if (depth == 1) {
		ps1_decode_8bit_tile(vram + ((py + v0) & 511) * 1024 + ((px + tu / 2) & 1023),
			dst + (((ah - 1 - ay0) >> 3) * (aw >> 3) + (au >> 3)) * 64, pal, aw * 32);
		return 1;
	}
	return 0;
}
#else
static inline int pica_decode_tile_fast(int depth, uint32_t win,
	const uint16_t *vram, int px, int py, int tu, int v0,
	uint32_t *dst, int aw, int ah, int au, int ay0, const uint32_t *pal)
{
	(void)depth; (void)win; (void)vram; (void)px; (void)py; (void)tu; (void)v0;
	(void)dst; (void)aw; (void)ah; (void)au; (void)ay0; (void)pal;
	return 0;
}
#endif

#if defined(__3DS__) && defined(PICA_LAYOUT_SPLIT)
/* Hold decode_rect_impl at its pinned 0x11d8-byte extent without moving core code. */
#define PICA_DECODE_RECT_PAD_STR2(n) #n
#define PICA_DECODE_RECT_PAD_STR(n) PICA_DECODE_RECT_PAD_STR2(n)
#define PICA_DECODE_RECT_PAD(bytes) \
	__asm__ volatile("b 1f\n.space " PICA_DECODE_RECT_PAD_STR(bytes) "\n1:")
#else
#define PICA_DECODE_RECT_PAD(bytes) ((void)0)
#endif

#endif
