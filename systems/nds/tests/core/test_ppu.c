/* Host tests for NDS CPU 2D renderer (M3b: text/affine/extended BG, sprites, windows, blend, brightness, swap).
 * GPL-2.0-or-later. */
#include <assert.h>
#include <stdio.h>
#include "nds_internal.h"

static uint16_t bgr555(unsigned r, unsigned g, unsigned b) { return (uint16_t)((r & 31u) | ((g & 31u) << 5) | ((b & 31u) << 10)); }
static uint16_t rgb565(unsigned r5, unsigned g5, unsigned b5)
{
	unsigned g6 = (g5 << 1) | (g5 >> 4);
	return (uint16_t)((r5 << 11) | (g6 << 5) | b5);
}

static void render_all(bb_nds *nds)
{
	nds_ppu_vblank_latch(nds);
	for (unsigned y = 0; y < BB_NDS_SCREEN_H; y++)
		nds_ppu_render_scanline(nds, y);
}

static void test_display_modes_and_swap(bb_nds *nds)
{
	bb_nds_reset(nds);
	/* Mode 0 (display off) -> white; POWCNT1 bit 15 selects which engine is on top. */
	nds_arm9_write32(nds, 0x04000000, 0);        /* Engine A off -> white */
	nds_arm9_write32(nds, 0x04001000, 1u << 16); /* Engine B normal -> backdrop */
	nds_arm9_write16(nds, 0x05000400, bgr555(0, 31, 0));   /* Engine B backdrop green */
	nds_arm9_write16(nds, 0x04000304, 0x820Fu);            /* Engine A on top */
	render_all(nds);
	assert(bb_nds_top_fb(nds)[0] == 0xFFFFu);
	assert(bb_nds_bottom_fb(nds)[0] == rgb565(0, 31, 0));

	/* Flip POWCNT1 bit 15 -> Engine B on top, Engine A on bottom. */
	nds_arm9_write16(nds, 0x04000304, 0x020Fu);
	assert(bb_nds_top_fb(nds)[0] == rgb565(0, 31, 0));
	assert(bb_nds_bottom_fb(nds)[0] == 0xFFFFu);

	/* Mode 2: LCDC VRAM display from Bank A (red pixel at (10, 20)). */
	nds_arm9_write16(nds, 0x04000304, 0x820Fu);
	nds_arm9_write8(nds, 0x04000240, 0x80);   /* Bank A LCDC */
	nds_arm9_write16(nds, 0x06800000 + (20 * 256 + 10) * 2, bgr555(31, 0, 0));
	nds_arm9_write32(nds, 0x04000000, 2u << 16);
	render_all(nds);
	assert(bb_nds_top_fb(nds)[20 * 256 + 10] == rgb565(31, 0, 0));
}

static void test_text_bg_sprites_and_blend(bb_nds *nds)
{
	bb_nds_reset(nds);
	nds_arm9_write8(nds, 0x04000240, 0x81);   /* Bank A -> Engine A BG */
	nds_arm9_write8(nds, 0x04000241, 0x82);   /* Bank B -> Engine A OBJ */
	nds_arm9_write16(nds, 0x05000000, bgr555(0, 0, 0));     /* backdrop black */
	nds_arm9_write16(nds, 0x05000002, bgr555(31, 0, 0));    /* BG color 1 = red */
	nds_arm9_write16(nds, 0x05000004, bgr555(0, 0, 31));    /* BG color 2 = blue */
	nds_arm9_write16(nds, 0x05000202, bgr555(0, 31, 0));    /* OBJ color 1 = green */

	/* Tile 1 (4bpp) at char_base 0: left half color 1, right half color 2 (tests H-flip!). */
	for (unsigned row = 0; row < 8; row++) {
		nds_arm9_write16(nds, 0x06000020 + row * 4 + 0, 0x1111);
		nds_arm9_write16(nds, 0x06000020 + row * 4 + 2, 0x2222);
	}
	/* Map at screen_base 1 (0x0800): tile (0,0) = tile 1 normal, tile (1,0) = tile 1 H-flipped. */
	nds_arm9_write16(nds, 0x06000800, 1);
	nds_arm9_write16(nds, 0x06000802, 1 | (1u << 10));

	/* Sprite 0: 8x8 4bpp at (4, 0), tile 1 (all color 1 = green), prio 1. */
	for (unsigned row = 0; row < 8; row++) {
		nds_arm9_write16(nds, 0x06400020 + row * 4 + 0, 0x1111);
		nds_arm9_write16(nds, 0x06400020 + row * 4 + 2, 0x1111);
	}
	nds_arm9_write16(nds, 0x07000000, 0);                   /* Y=0, regular, 4bpp, square */
	nds_arm9_write16(nds, 0x07000002, 4);                   /* X=4, 8x8 */
	nds_arm9_write16(nds, 0x07000004, 1 | (1u << 10));      /* tile 1, prio 1 */

	/* BG0: 4bpp, char_base 0, screen_base 1, prio 1 (same prio as OBJ -> OBJ wins!). */
	nds_arm9_write16(nds, 0x04000008, (1u << 8) | 1u);
	nds_arm9_write32(nds, 0x04000000, (1u << 16) | (1u << 8) | (1u << 12) | (1u << 4));   /* Mode 0, BG0 + OBJ 1D */
	render_all(nds);
	assert(bb_nds_top_fb(nds)[0] == rgb565(31, 0, 0));      /* tile(0,0) left = red */
	assert(bb_nds_top_fb(nds)[4] == rgb565(0, 31, 0));      /* sprite covers x=4..11 = green */
	assert(bb_nds_top_fb(nds)[12] == rgb565(31, 0, 0));     /* tile(1,0) H-flipped right half = red! */

	/* Alpha blend: make sprite semi-transparent (mode=1) blending 50/50 with BG0. */
	nds_arm9_write16(nds, 0x07000000, 1u << 10);            /* semi-transparent OBJ */
	nds_arm9_write16(nds, 0x04000050, (1u << 8));           /* 2nd target = BG0 */
	nds_arm9_write16(nds, 0x04000052, (8u << 8) | 8u);      /* EVA=8, EVB=8 */
	render_all(nds);
	/* At x=5: OBJ green (0,31,0) blended 50/50 with BG0 blue (0,0,31) -> (0,15,15). */
	assert(bb_nds_top_fb(nds)[5] == rgb565(0, 15, 15));

	/* Master brightness down by 8/16 (half brightness). */
	nds_arm9_write16(nds, 0x0400006C, (2u << 14) | 8u);
	render_all(nds);
	assert(bb_nds_top_fb(nds)[0] == rgb565(16, 0, 0));      /* 31 - (31*8)>>4 = 31 - 15 = 16 */
}

static void test_extended_bitmap_sub_engine(bb_nds *nds)
{
	bb_nds_reset(nds);
	nds_arm9_write8(nds, 0x04000242, 0x84);   /* Bank C -> Sub Engine B BG */
	/* Mode 5 on Engine B: BG2 extended direct 15-bit bitmap (256x256, screen_base 0), identity matrix. */
	nds_arm9_write32(nds, 0x04001000, (1u << 16) | (1u << 10) | 5u);
	nds_arm9_write16(nds, 0x0400100C, (1u << 14) | (1u << 7) | (1u << 2));   /* 256x256, direct 15-bit */
	nds_arm9_write16(nds, 0x04001020, 0x0100);   /* PA = 1.0 */
	nds_arm9_write16(nds, 0x04001026, 0x0100);   /* PD = 1.0 */
	nds_arm9_write16(nds, 0x06200000 + (30 * 256 + 40) * 2, 0x8000u | bgr555(10, 20, 30));
	render_all(nds);
	assert(bb_nds_bottom_fb(nds)[30 * 256 + 40] == rgb565(10, 20, 30));
}

int main(void)
{
	bb_nds *nds = bb_nds_create();
	assert(nds);
	test_display_modes_and_swap(nds);
	test_text_bg_sprites_and_blend(nds);
	test_extended_bitmap_sub_engine(nds);
	bb_nds_destroy(nds);
	puts("nds: CPU 2D renderer (M3b) tests PASS");
	return 0;
}
