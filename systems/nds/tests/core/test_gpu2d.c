/* Pixel-for-pixel verification of the M4 GPU 2D renderer against the M3b CPU 2D oracle.
 * GPL-2.0-or-later (test scenes CC0-1.0). Diffs every pixel (256x192x2) across:
 *   1. Text 4bpp/8bpp/ExtPal, 512x512 scroll wrap, H/V flip, windows, alpha blend, MASTER_BRIGHT
 *   2. Affine/Extended/Bitmap modes (Mode 5 + LCDC Mode 2 + POWCNT1 swap + brighten blend)
 *   3. BG + OBJ H/V Mosaic (Text + Affine BGs and mixed mosaic/non-mosaic sprites)
 *   4. Every Sprite Mode (4bpp/8bpp/ExtPal, semi, OBJWIN, bitmap 1D/2D, affine, flip, priority ties)
 *   5. Windows + Blending Matrix (WIN0/WIN1/OBJWIN/WINOUT color-effect bit, EVA/EVB sat, brighten/darken)
 *   6. Extended & Bitmap Modes Matrix (Modes 1, 3, 4, 5, ExtPal 16-bit affine, LCDC Banks B/C/D, forced blank)
 *   7. Mid-Frame Register & Memory Splits (scroll, blend, win, mosaic, bright, mode/BGCNT, Pal/VRAM/OAM)
 *   8. 20 frames of m3_selftest.nds with button + stylus input */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nds_gpu2d.h"

static void assert_fb_equal(const char *tag, const uint16_t *ref, const uint16_t *gpu)
{
	for (unsigned y = 0; y < BB_NDS_SCREEN_H; y++) {
		for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) {
			unsigned i = y * BB_NDS_SCREEN_W + x;
			if (ref[i] != gpu[i]) {
				fprintf(stderr, "M4 PIXEL MISMATCH [%s] at (%u,%u): oracle=%04X gpu2d=%04X\n",
				        tag, x, y, ref[i], gpu[i]);
				assert(0);
			}
		}
	}
}

static void run_synthetic_pair(const char *tag, void (*setup)(bb_nds *nds), bool second_frame_cache_check)
{
	bb_nds *ref = bb_nds_create();
	bb_nds *gpu_nds = bb_nds_create();
	assert(ref && gpu_nds);
	nds_g2d *g = nds_g2d_create(gpu_nds);
	assert(g);

	setup(ref);
	setup(gpu_nds);

	for (unsigned f = 0; f < (second_frame_cache_check ? 2u : 1u); f++) {
		nds_g2d_stats before;
		nds_g2d_get_stats(g, &before);
		nds_ppu_vblank_latch(ref);
		nds_ppu_vblank_latch(gpu_nds);
		for (unsigned y = 0; y < BB_NDS_SCREEN_H; y++) {
			ref->vcount = (uint16_t)y;
			gpu_nds->vcount = (uint16_t)y;
			nds_ppu_render_scanline(ref, y);
			gpu_nds->gpu2d_on_hblank(gpu_nds, y);
		}
		nds_g2d_prepare_frame(gpu_nds, g);
		nds_g2d_render_sw(gpu_nds, g);
		assert_fb_equal(tag, bb_nds_top_fb(ref), nds_g2d_top_fb(gpu_nds, g));
		assert_fb_equal(tag, bb_nds_bottom_fb(ref), nds_g2d_bottom_fb(gpu_nds, g));
		if (second_frame_cache_check && f == 1u) {
			nds_g2d_stats after;
			nds_g2d_get_stats(g, &after);
			assert(after.bg_rebuilds == before.bg_rebuilds);
			assert(after.obj_rebuilds == before.obj_rebuilds);
			assert(after.bg_hits > before.bg_hits || after.obj_hits > before.obj_hits);
		}
	}

	nds_g2d_destroy(gpu_nds, g);
	bb_nds_destroy(ref);
	bb_nds_destroy(gpu_nds);
}

static void init_common_vram_pal(bb_nds *nds)
{
	nds_arm9_write8(nds, 0x04000240u, 0x81u); /* A -> ABG */
	nds_arm9_write8(nds, 0x04000241u, 0x82u); /* B -> AOBJ */
	nds_arm9_write8(nds, 0x04000242u, 0x84u); /* C -> BBG */
	nds_arm9_write8(nds, 0x04000243u, 0x84u); /* D -> BOBJ */
	nds_arm9_write16(nds, 0x04000304u, 0x820Fu);

	nds_arm9_write16(nds, 0x05000000u, 0x0421u);
	for (unsigned i = 1; i < 64u; i++) {
		nds_arm9_write16(nds, 0x05000000u + i * 2u, (uint16_t)((i & 31u) | (((i * 3u) & 31u) << 5) | (((i * 7u) & 31u) << 10)));
		nds_arm9_write16(nds, 0x05000200u + i * 2u, (uint16_t)(((i * 5u) & 31u) | (((i * 2u) & 31u) << 5) | (28u << 10)));
		nds_arm9_write16(nds, 0x05000400u + i * 2u, (uint16_t)((31u - (i & 31u)) | ((i & 31u) << 5) | (16u << 10)));
		nds_arm9_write16(nds, 0x05000600u + i * 2u, (uint16_t)((24u) | (((i * 3u) & 31u) << 5) | ((i & 31u) << 10)));
	}
	for (unsigned row = 0; row < 8u; row++) {
		nds_arm9_write32(nds, 0x06000020u + row * 4u, 0x12345678u ^ (row * 0x11111111u));
		nds_arm9_write32(nds, 0x06000040u + row * 4u, 0x0F0E0D0Cu);
		for (unsigned col = 0; col < 8u; col += 2u) {
			uint16_t v = (uint16_t)(((row + col + 1u) & 31u) | ((((row + col + 2u) & 31u) << 8)));
			nds_arm9_write16(nds, 0x06004040u + row * 8u + col, v);
			nds_arm9_write16(nds, 0x06200040u + row * 8u + col, v);
		}
	}
}

/* Scene 1: Text 4bpp/8bpp, 512x512 scroll wrap, H/V flip, sprites, wrapped windows, blend, MASTER_BRIGHT. */
static void setup_scene_text_win_blend(bb_nds *nds)
{
	init_common_vram_pal(nds);
	for (unsigned i = 0; i < 32u * 32u; i++) {
		uint16_t flip = (uint16_t)(((i & 1u) << 10) | (((i >> 1) & 1u) << 11));
		uint16_t pb = (uint16_t)((i & 1u) << 12);
		nds_arm9_write16(nds, 0x06008000u + i * 2u, (uint16_t)(1u | flip | pb));
		nds_arm9_write16(nds, 0x06008800u + i * 2u, (uint16_t)(2u | flip));
		nds_arm9_write16(nds, 0x0600A000u + i * 2u, (uint16_t)(1u | flip));
	}
	for (unsigned row = 0; row < 8u; row++)
		nds_arm9_write32(nds, 0x06400000u + row * 4u, 0x33221144u);

	nds_arm9_write16(nds, 0x07000000u, 20u);
	nds_arm9_write16(nds, 0x07000002u, 40u | (1u << 12) | (1u << 13));
	nds_arm9_write16(nds, 0x07000004u, 0u);
	nds_arm9_write16(nds, 0x07000008u, 30u | (1u << 10));
	nds_arm9_write16(nds, 0x0700000Au, 44u);
	nds_arm9_write16(nds, 0x0700000Cu, 0u);
	nds_arm9_write16(nds, 0x07000010u, 60u | (2u << 10));
	nds_arm9_write16(nds, 0x07000012u, 80u | (1u << 14));
	nds_arm9_write16(nds, 0x07000014u, 0u);
	nds_arm9_write16(nds, 0x07000018u, 90u | (1u << 8) | (1u << 9));
	nds_arm9_write16(nds, 0x0700001Au, 110u | (1u << 14));
	nds_arm9_write16(nds, 0x0700001Cu, 1u << 10);
	nds_arm9_write16(nds, 0x07000006u, 0x00C0u);
	nds_arm9_write16(nds, 0x0700000Eu, 0x0040u);
	nds_arm9_write16(nds, 0x07000016u, (uint16_t)(int16_t)-0x0040);
	nds_arm9_write16(nds, 0x0700001Eu, 0x00C0u);

	nds_arm9_write32(nds, 0x04000000u, (1u << 16) | (1u << 4) | (1u << 8) | (1u << 9) | (1u << 12) | 0xE000u);
	nds_arm9_write16(nds, 0x04000008u, (16u << 8) | (3u << 14) | 1u);
	nds_arm9_write16(nds, 0x0400000Au, (1u << 2) | (20u << 8) | (1u << 7) | 2u);
	nds_arm9_write16(nds, 0x04000010u, 273u);
	nds_arm9_write16(nds, 0x04000012u, 199u);
	nds_arm9_write16(nds, 0x04000014u, 17u);
	nds_arm9_write16(nds, 0x04000040u, (220u << 8) | 30u);
	nds_arm9_write16(nds, 0x04000044u, (10u << 8) | 120u);
	nds_arm9_write16(nds, 0x04000042u, (50u << 8) | 180u);
	nds_arm9_write16(nds, 0x04000046u, (40u << 8) | 160u);
	nds_arm9_write16(nds, 0x04000048u, 0x3Fu | (0x1Du << 8));
	nds_arm9_write16(nds, 0x0400004Au, 0x15u | (0x3Fu << 8));
	nds_arm9_write16(nds, 0x04000050u, (1u << 0) | (1u << 4) | (1u << 6) | (1u << 9) | (1u << 13));
	nds_arm9_write16(nds, 0x04000052u, 10u | (6u << 8));
	nds_arm9_write16(nds, 0x0400006Cu, (1u << 14) | 4u);
	nds_arm9_write32(nds, 0x04001000u, 0u);
	nds_arm9_write16(nds, 0x0400106Cu, (2u << 14) | 6u);
}

/* Scene 2: Affine BG (wrap + clip), Extended Mode 5 direct + 8bpp bitmap, LCDC Mode 2, POWCNT1 swap. */
static void setup_scene_affine_ext_lcdc(bb_nds *nds)
{
	nds_arm9_write8(nds, 0x04000240u, 0x80u); /* A -> LCDC */
	nds_arm9_write8(nds, 0x04000242u, 0x84u); /* C -> BBG */
	nds_arm9_write16(nds, 0x04000304u, 0x020Fu); /* B on top, A on bottom */

	for (unsigned i = 0; i < 256u * 192u; i++)
		nds_arm9_write16(nds, 0x06800000u + i * 2u, (uint16_t)((i & 31u) | (((i >> 5) & 31u) << 5) | (((i >> 10) & 31u) << 10)));
	nds_arm9_write32(nds, 0x04000000u, 2u << 16);

	for (unsigned i = 0; i < 256u; i++)
		nds_arm9_write16(nds, 0x05000400u + i * 2u, (uint16_t)((i & 31u) | (((i * 2u) & 31u) << 5) | (20u << 10)));
	for (unsigned y = 0; y < 192u; y++) {
		for (unsigned x = 0; x < 256u; x++) {
			uint16_t c = ((x ^ y) & 8u) ? (uint16_t)(0x8000u | ((x >> 3) & 31u) | (((y >> 3) & 31u) << 5)) : 0u;
			nds_arm9_write16(nds, 0x06200000u + (y * 256u + x) * 2u, c);
		}
	}
	for (unsigned i = 0; i < 128u * 128u; i += 2u)
		nds_arm9_write16(nds, 0x06218000u + i, (uint16_t)(((i & 127u) + 1u) | ((((i + 1u) & 127u) + 1u) << 8)));

	nds_arm9_write32(nds, 0x04001000u, (1u << 16) | 5u | (1u << 10) | (1u << 11));
	nds_arm9_write16(nds, 0x0400100Cu, (1u << 7) | (1u << 2) | (1u << 14));
	nds_arm9_write16(nds, 0x0400100Eu, (1u << 7) | (6u << 8) | (1u << 13) | 1u);
	nds_arm9_write16(nds, 0x04001020u, 0x0100u); nds_arm9_write16(nds, 0x04001022u, 0u);
	nds_arm9_write16(nds, 0x04001024u, 0u);      nds_arm9_write16(nds, 0x04001026u, 0x0100u);
	nds_arm9_write16(nds, 0x04001030u, 0x0120u); nds_arm9_write16(nds, 0x04001032u, 0x0040u);
	nds_arm9_write16(nds, 0x04001034u, (uint16_t)(int16_t)-0x0040); nds_arm9_write16(nds, 0x04001036u, 0x0120u);
	nds_arm9_write16(nds, 0x04001050u, (1u << 2) | (2u << 6));
	nds_arm9_write16(nds, 0x04001054u, 5u);
}

/* Scene 3: BG H/V Mosaic (Text + Affine) + OBJ H/V Mosaic mixed with non-mosaic layers. */
static void setup_scene_mosaic(bb_nds *nds)
{
	init_common_vram_pal(nds);
	for (unsigned i = 0; i < 32u * 32u; i++) {
		nds_arm9_write16(nds, 0x06008000u + i * 2u, 1u);
		nds_arm9_write16(nds, 0x06008800u + i * 2u, 2u);
	}
	for (unsigned i = 0; i < 16u * 16u; i++)
		nds_arm9_write8(nds, 0x0600A000u + i, 1u);
	for (unsigned row = 0; row < 8u; row++)
		nds_arm9_write32(nds, 0x06400000u + row * 4u, 0x76543210u ^ (row * 0x01020304u));

	/* Sprite 0: mosaic 16x16 at (25, 21), Sprite 1: non-mosaic 8x8 overlapping at (30, 24) */
	nds_arm9_write16(nds, 0x07000000u, 21u | (1u << 12));
	nds_arm9_write16(nds, 0x07000002u, 25u | (1u << 14));
	nds_arm9_write16(nds, 0x07000004u, 0u);
	nds_arm9_write16(nds, 0x07000008u, 24u);
	nds_arm9_write16(nds, 0x0700000Au, 30u);
	nds_arm9_write16(nds, 0x0700000Cu, 1u << 10);

	/* Engine A Mode 1: BG0 mosaic text, BG1 non-mosaic text, BG3 mosaic rotated affine */
	nds_arm9_write32(nds, 0x04000000u, (1u << 16) | 1u | (1u << 4) | (1u << 8) | (1u << 9) | (1u << 11) | (1u << 12));
	nds_arm9_write16(nds, 0x04000008u, (16u << 8) | (1u << 6) | 2u);
	nds_arm9_write16(nds, 0x0400000Au, (17u << 8) | 3u);
	nds_arm9_write16(nds, 0x0400000Eu, (1u << 2) | (20u << 8) | (1u << 6) | (1u << 13) | 1u);
	nds_arm9_write16(nds, 0x04000030u, 0x00E0u); nds_arm9_write16(nds, 0x04000032u, 0x0030u);
	nds_arm9_write16(nds, 0x04000034u, (uint16_t)(int16_t)-0x0030); nds_arm9_write16(nds, 0x04000036u, 0x00E0u);
	nds_arm9_write16(nds, 0x0400004Cu, 3u | (4u << 4) | (5u << 8) | (2u << 12)); /* BG 4x5, OBJ 6x3 */
	nds_arm9_write32(nds, 0x04001000u, 0u);
}

/* Scene 4: Every sprite mode (4bpp, 8bpp, ExtPal, semi, OBJWIN, bitmap 1D/2D + alpha=0, affine, flip, prio ties). */
static void setup_scene_all_sprites(bb_nds *nds)
{
	init_common_vram_pal(nds);
	/* Bank F -> AOBJ ExtPal (MST=5, 0x85) */
	nds_arm9_write8(nds, 0x04000245u, 0x80u); /* F -> LCDC to fill ExtPal */
	for (unsigned i = 1; i < 256u; i++)
		nds_arm9_write16(nds, 0x06890000u + 512u + i * 2u, (uint16_t)((31u - (i & 31u)) | ((i & 31u) << 10)));
	nds_arm9_write8(nds, 0x04000245u, 0x85u); /* F -> AOBJ ExtPal */

	for (unsigned row = 0; row < 8u; row++) {
		nds_arm9_write32(nds, 0x06400000u + row * 4u, 0x54321067u);
		for (unsigned col = 0; col < 8u; col++)
			nds_arm9_write8(nds, 0x06400080u + row * 8u + col, (uint8_t)(1u + ((row + col) & 15u)));
		/* Bitmap 1D sprite at tile 16 (16 * 128 = 0x800) */
		for (unsigned col = 0; col < 8u; col++)
			nds_arm9_write16(nds, 0x06400800u + (row * 8u + col) * 2u, (uint16_t)(0x8000u | (col * 4u) | ((row * 4u) << 5)));
		/* Bitmap 2D sprite at tile 4 on Engine B (BOBJ) */
		for (unsigned col = 0; col < 8u; col++)
			nds_arm9_write16(nds, 0x06600000u + (row * 128u + 32u + col) * 2u, (uint16_t)(0x8000u | 31u | ((row * 4u) << 10)));
	}

	/* Engine A OAM: 0=4bpp prio 1, 1=4bpp same prio (loses tie), 2=8bpp ExtPal bank 1, 3=semi, 4=OBJWIN,
	 * 5=bitmap 1D alpha=8 (visible), 6=bitmap 1D alpha=0 (invisible), 7=affine regular H/V scale */
	nds_arm9_write16(nds, 0x07000000u, 10u);                       nds_arm9_write16(nds, 0x07000002u, 10u);  nds_arm9_write16(nds, 0x07000004u, 0u | (1u << 10));
	nds_arm9_write16(nds, 0x07000008u, 12u);                       nds_arm9_write16(nds, 0x0700000Au, 12u);  nds_arm9_write16(nds, 0x0700000Cu, 0u | (1u << 10) | (1u << 12));
	nds_arm9_write16(nds, 0x07000010u, 30u | (1u << 13));          nds_arm9_write16(nds, 0x07000012u, 30u);  nds_arm9_write16(nds, 0x07000014u, 2u | (1u << 12));
	nds_arm9_write16(nds, 0x07000018u, 32u | (1u << 10));          nds_arm9_write16(nds, 0x0700001Au, 34u);  nds_arm9_write16(nds, 0x0700001Cu, 0u);
	nds_arm9_write16(nds, 0x07000020u, 50u | (2u << 10));          nds_arm9_write16(nds, 0x07000022u, 50u);  nds_arm9_write16(nds, 0x07000024u, 0u);
	nds_arm9_write16(nds, 0x07000028u, 70u | (3u << 10));          nds_arm9_write16(nds, 0x0700002Au, 70u);  nds_arm9_write16(nds, 0x0700002Cu, 16u | (8u << 12));
	nds_arm9_write16(nds, 0x07000030u, 70u | (3u << 10));          nds_arm9_write16(nds, 0x07000032u, 90u);  nds_arm9_write16(nds, 0x07000034u, 16u | (0u << 12));
	nds_arm9_write16(nds, 0x07000038u, 100u | (1u << 8));          nds_arm9_write16(nds, 0x0700003Au, 100u); nds_arm9_write16(nds, 0x0700003Cu, 0u);
	nds_arm9_write16(nds, 0x07000006u, 0x0080u); nds_arm9_write16(nds, 0x0700000Eu, 0x0000u);
	nds_arm9_write16(nds, 0x07000016u, 0x0000u); nds_arm9_write16(nds, 0x0700001Eu, 0x0080u);

	/* Engine A: 1D tile (bound=64 via bit20) + 1D bitmap (bit6) + OBJ ExtPal (bit31) + OBJWIN */
	nds_arm9_write32(nds, 0x04000000u, (1u << 16) | (1u << 4) | (1u << 6) | (1u << 12) | (1u << 15) | (1u << 20) | (1u << 31));
	nds_arm9_write16(nds, 0x0400004Au, 0x10u | (0x3Fu << 8));
	nds_arm9_write16(nds, 0x04000050u, (1u << 4) | (1u << 13));
	nds_arm9_write16(nds, 0x04000052u, 8u | (8u << 8));

	/* Engine B: 2D tile + 2D bitmap (128px stride) + H/V flip */
	nds_arm9_write16(nds, 0x07000400u, 20u | (3u << 10));
	nds_arm9_write16(nds, 0x07000402u, 20u | (1u << 12));
	nds_arm9_write16(nds, 0x07000404u, 4u | (15u << 12));
	nds_arm9_write32(nds, 0x04001000u, (1u << 16) | (1u << 12));
}

/* Scene 5: Windows + Blending Matrix (color-effect bit toggle, EVA/EVB saturation, darken, semi override). */
static void setup_scene_win_blend_matrix(bb_nds *nds)
{
	init_common_vram_pal(nds);
	for (unsigned i = 0; i < 32u * 32u; i++) {
		nds_arm9_write16(nds, 0x06008000u + i * 2u, 1u);
		nds_arm9_write16(nds, 0x06008800u + i * 2u, 2u);
		nds_arm9_write16(nds, 0x06208000u + i * 2u, 1u);
	}
	for (unsigned row = 0; row < 8u; row++)
		nds_arm9_write32(nds, 0x06400000u + row * 4u, 0x22334455u);
	/* Semi-transparent sprite on Engine A (overrides BLDCNT mode=3 darken!) */
	nds_arm9_write16(nds, 0x07000000u, 40u | (1u << 10));
	nds_arm9_write16(nds, 0x07000002u, 40u | (1u << 14));
	nds_arm9_write16(nds, 0x07000004u, 0u);

	/* Engine A: darken mode (3), WIN0 color-effect ON, WIN1 color-effect OFF, semi-transparent OBJ overrides */
	nds_arm9_write32(nds, 0x04000000u, (1u << 16) | (1u << 4) | (1u << 8) | (1u << 9) | (1u << 12) | (3u << 13));
	nds_arm9_write16(nds, 0x04000008u, (16u << 8) | 0u);
	nds_arm9_write16(nds, 0x0400000Au, (17u << 8) | 1u);
	nds_arm9_write16(nds, 0x04000040u, (0u << 8) | 128u);
	nds_arm9_write16(nds, 0x04000044u, (0u << 8) | 192u);
	nds_arm9_write16(nds, 0x04000042u, (128u << 8) | 255u);
	nds_arm9_write16(nds, 0x04000046u, (0u << 8) | 192u);
	nds_arm9_write16(nds, 0x04000048u, 0x3Fu | (0x1Fu << 8)); /* WIN0 SFX=1, WIN1 SFX=0 */
	nds_arm9_write16(nds, 0x0400004Au, 0x21u);                /* WINOUT BG0+SFX */
	nds_arm9_write16(nds, 0x04000050u, (1u << 0) | (1u << 5) | (3u << 6) | (1u << 9) | (1u << 13));
	nds_arm9_write16(nds, 0x04000052u, 14u | (14u << 8));     /* EVA+EVB > 16 saturation test */
	nds_arm9_write16(nds, 0x04000054u, 9u);

	/* Engine B: forced blank (DISPCNT[7]) with MASTER_BRIGHT darken */
	nds_arm9_write32(nds, 0x04001000u, (1u << 16) | (1u << 7));
	nds_arm9_write16(nds, 0x0400106Cu, (2u << 14) | 8u);
}

/* Scene 6: Extended & Bitmap Modes (Mode 3 ExtPal 16-bit affine BG3 + Mode 4 Affine BG2 / 8bpp bitmap BG3). */
static void setup_scene_ext_modes(bb_nds *nds)
{
	init_common_vram_pal(nds);
	/* Bank E -> ABG ExtPal */
	nds_arm9_write8(nds, 0x04000244u, 0x80u); /* E -> LCDC */
	for (unsigned i = 1; i < 256u; i++)
		nds_arm9_write16(nds, 0x06880000u + 3u * 0x2000u + 2u * 512u + i * 2u,
		                 (uint16_t)(((i * 3u) & 31u) | ((31u - (i & 31u)) << 5) | (24u << 10)));
	nds_arm9_write8(nds, 0x04000244u, 0x84u); /* E -> ABG ExtPal */

	/* Mode 3 on Engine A: BG3 16-bit tiled affine with ExtPal bank 2 + H/V flips */
	for (unsigned i = 0; i < 16u * 16u; i++)
		nds_arm9_write16(nds, 0x0600A000u + i * 2u, (uint16_t)(1u | ((i & 1u) << 10) | (((i >> 1) & 1u) << 11) | (2u << 12)));
	nds_arm9_write32(nds, 0x04000000u, (1u << 16) | 3u | (1u << 11) | (1u << 30));
	nds_arm9_write16(nds, 0x0400000Eu, (1u << 2) | (20u << 8) | (1u << 13)); /* 128x128 wrap, 16-bit ext map */
	nds_arm9_write16(nds, 0x04000030u, 0x00D0u); nds_arm9_write16(nds, 0x04000032u, 0x0028u);
	nds_arm9_write16(nds, 0x04000034u, (uint16_t)(int16_t)-0x0028); nds_arm9_write16(nds, 0x04000036u, 0x00D0u);

	/* Mode 4 on Engine B: BG2 8-bit affine (clip) + BG3 8bpp bitmap 256x256 */
	for (unsigned i = 0; i < 16u * 16u; i++) nds_arm9_write8(nds, 0x06204000u + i, 1u);
	for (unsigned i = 0; i < 256u * 192u; i += 2u)
		nds_arm9_write16(nds, 0x06208000u + i, (uint16_t)(((i & 31u) + 1u) | ((((i + 3u) & 31u) + 1u) << 8)));
	nds_arm9_write32(nds, 0x04001000u, (1u << 16) | 4u | (1u << 10) | (1u << 11));
	nds_arm9_write16(nds, 0x0400100Cu, (8u << 8) | 0u);                     /* BG2 128x128 affine clip */
	nds_arm9_write16(nds, 0x0400100Eu, (1u << 7) | (2u << 8) | (1u << 14) | 1u); /* BG3 256x256 8bpp bmp */
	nds_arm9_write16(nds, 0x04001020u, 0x0110u); nds_arm9_write16(nds, 0x04001022u, 0x0010u);
	nds_arm9_write16(nds, 0x04001024u, (uint16_t)(int16_t)-0x0010); nds_arm9_write16(nds, 0x04001026u, 0x0110u);
	nds_arm9_write16(nds, 0x04001030u, 0x0100u); nds_arm9_write16(nds, 0x04001032u, 0u);
	nds_arm9_write16(nds, 0x04001034u, 0u);      nds_arm9_write16(nds, 0x04001036u, 0x0100u);
}

/* Scene 7: Mid-frame register & memory raster splits (scroll, blend, win, mosaic, bright, BGCNT, Pal/VRAM/OAM). */
static void test_midframe_raster_splits(void)
{
	bb_nds *ref = bb_nds_create();
	bb_nds *gpu_nds = bb_nds_create();
	assert(ref && gpu_nds);
	nds_g2d *g = nds_g2d_create(gpu_nds);
	assert(g);

	setup_scene_text_win_blend(ref);
	setup_scene_text_win_blend(gpu_nds);
	nds_ppu_vblank_latch(ref);
	nds_ppu_vblank_latch(gpu_nds);

	for (unsigned y = 0; y < BB_NDS_SCREEN_H; y++) {
		ref->vcount = (uint16_t)y;
		gpu_nds->vcount = (uint16_t)y;
		if (y == 24u) {
			nds_arm9_write16(ref, 0x04000010u, 45u);
			nds_arm9_write16(gpu_nds, 0x04000010u, 45u);
			nds_arm9_write16(ref, 0x0400004Cu, 2u | (2u << 4));
			nds_arm9_write16(gpu_nds, 0x0400004Cu, 2u | (2u << 4));
		} else if (y == 48u) {
			nds_arm9_write16(ref, 0x04000050u, (1u << 0) | (2u << 6));
			nds_arm9_write16(gpu_nds, 0x04000050u, (1u << 0) | (2u << 6));
			nds_arm9_write16(ref, 0x04000054u, 7u);
			nds_arm9_write16(gpu_nds, 0x04000054u, 7u);
		} else if (y == 72u) {
			nds_arm9_write16(ref, 0x04000040u, (16u << 8) | 200u);
			nds_arm9_write16(gpu_nds, 0x04000040u, (16u << 8) | 200u);
			nds_arm9_write16(ref, 0x0400006Cu, (2u << 14) | 3u);
			nds_arm9_write16(gpu_nds, 0x0400006Cu, (2u << 14) | 3u);
		} else if (y == 96u) {
			nds_arm9_write16(ref, 0x05000000u, 0x7C00u);
			nds_arm9_write16(gpu_nds, 0x05000000u, 0x7C00u);
			nds_arm9_write16(ref, 0x05000002u, 0x03E0u);
			nds_arm9_write16(gpu_nds, 0x05000002u, 0x03E0u);
		} else if (y == 120u) {
			/* Mid-frame BG0CNT change (triggers band surface conflict fallback cleanly) */
			nds_arm9_write16(ref, 0x04000008u, (16u << 8) | (1u << 6) | 1u);
			nds_arm9_write16(gpu_nds, 0x04000008u, (16u << 8) | (1u << 6) | 1u);
		} else if (y == 144u) {
			/* Mid-frame VRAM + OAM mutation */
			nds_arm9_write32(ref, 0x06000020u, 0xFEDCBA98u);
			nds_arm9_write32(gpu_nds, 0x06000020u, 0xFEDCBA98u);
			nds_arm9_write16(ref, 0x07000000u, 150u);
			nds_arm9_write16(gpu_nds, 0x07000000u, 150u);
		} else if (y == 168u) {
			/* Mid-frame DISPCNT toggle */
			nds_arm9_write32(ref, 0x04000000u, (1u << 16) | (1u << 8));
			nds_arm9_write32(gpu_nds, 0x04000000u, (1u << 16) | (1u << 8));
		}
		nds_ppu_render_scanline(ref, y);
		gpu_nds->gpu2d_on_hblank(gpu_nds, y);
	}
	nds_g2d_prepare_frame(gpu_nds, g);
	nds_g2d_render_sw(gpu_nds, g);
	assert_fb_equal("midframe-splits-top", bb_nds_top_fb(ref), nds_g2d_top_fb(gpu_nds, g));
	assert_fb_equal("midframe-splits-bot", bb_nds_bottom_fb(ref), nds_g2d_bottom_fb(gpu_nds, g));

	nds_g2d_stats st;
	nds_g2d_get_stats(g, &st);
	assert(st.cpu_fallback_lines == 288u);
	assert(st.gpu_bands >= 2u);

	nds_g2d_destroy(gpu_nds, g);
	bb_nds_destroy(ref);
	bb_nds_destroy(gpu_nds);
}

/* Scene 8: Mid-frame BG0 3D-source switch (both 3D->2D and 2D->3D) + random 2D register fuzzer! */
static void test_bg0_3d_switch_and_fuzz(void)
{
	/* Sub-test A & B: BG0 starts as 3D (DISPCNT[3]=1) then switches to 2D at line 96, and vice versa! */
	for (unsigned dir = 0; dir < 2u; dir++) {
		bb_nds *ref = bb_nds_create(), *gpu_nds = bb_nds_create();
		assert(ref && gpu_nds);
		nds_g2d *g = nds_g2d_create(gpu_nds);
		assert(g);
		bb_nds *pair[2] = {ref, gpu_nds};
		for (unsigned k = 0; k < 2u; k++) {
			nds_arm9_write8(pair[k], 0x04000240u, 0x81u);
			nds_arm9_write16(pair[k], 0x04000304u, 0x820Fu);
			nds_arm9_write16(pair[k], 0x05000000u, 0x0000u);
			nds_arm9_write16(pair[k], 0x05000002u, 0x001Fu); /* pure red -> RGB565 0xF800 */
			for (unsigned r = 0; r < 8u; r++) nds_arm9_write32(pair[k], 0x06000020u + r * 4u, 0x11111111u);
			for (unsigned i = 0; i < 32u * 32u; i++) nds_arm9_write16(pair[k], 0x06004000u + i * 2u, 1u);
			nds_arm9_write16(pair[k], 0x04000008u, 8u << 8);
			uint32_t dc0 = (1u << 16) | (1u << 8) | (dir == 0 ? (1u << 3) : 0u);
			nds_arm9_write32(pair[k], 0x04000000u, dc0);
			nds_ppu_vblank_latch(pair[k]);
		}
		for (unsigned y = 0; y < BB_NDS_SCREEN_H; y++) {
			ref->vcount = gpu_nds->vcount = (uint16_t)y;
			if (y == 96u) {
				uint32_t dc1 = (1u << 16) | (1u << 8) | (dir == 0 ? 0u : (1u << 3));
				nds_arm9_write32(ref, 0x04000000u, dc1);
				nds_arm9_write32(gpu_nds, 0x04000000u, dc1);
			}
			nds_ppu_render_scanline(ref, y);
			gpu_nds->gpu2d_on_hblank(gpu_nds, y);
		}
		nds_g2d_prepare_frame(gpu_nds, g);
		nds_g2d_render_sw(gpu_nds, g);
		assert_fb_equal(dir == 0 ? "bg0-3d-to-2d" : "bg0-2d-to-3d",
		                bb_nds_top_fb(ref), nds_g2d_top_fb(gpu_nds, g));
		/* Verify line 96 pixel (0,96) is red (0xF800) for 3D->2D and black (0x0000) for 2D->3D. */
		assert(nds_g2d_top_fb(gpu_nds, g)[96u * BB_NDS_SCREEN_W] == (dir == 0 ? 0xF800u : 0x0000u));
		nds_g2d_destroy(gpu_nds, g);
		bb_nds_destroy(ref);
		bb_nds_destroy(gpu_nds);
	}

	/* Sub-test C: Randomized mid-frame 2D control register fuzzer across all 2D registers! */
	uint32_t rng = 0xC0FFEE17u;
	for (unsigned trial = 0; trial < 8u; trial++) {
		bb_nds *ref = bb_nds_create(), *gpu_nds = bb_nds_create();
		assert(ref && gpu_nds);
		nds_g2d *g = nds_g2d_create(gpu_nds);
		assert(g);
		setup_scene_text_win_blend(ref);
		setup_scene_text_win_blend(gpu_nds);
		nds_ppu_vblank_latch(ref);
		nds_ppu_vblank_latch(gpu_nds);

		static const uint32_t regs[] = {
			0x00u, 0x08u, 0x0Au, 0x0Cu, 0x0Eu, 0x10u, 0x12u, 0x14u, 0x16u,
			0x20u, 0x22u, 0x24u, 0x26u, 0x28u, 0x2Cu, 0x40u, 0x42u, 0x44u, 0x46u,
			0x48u, 0x4Au, 0x4Cu, 0x50u, 0x52u, 0x54u, 0x6Cu
		};
		for (unsigned y = 0; y < BB_NDS_SCREEN_H; y++) {
			ref->vcount = gpu_nds->vcount = (uint16_t)y;
			rng = rng * 1664525u + 1013904223u;
			if ((rng & 15u) == 0u) {
				uint32_t off = regs[(rng >> 4) % (sizeof(regs) / sizeof(regs[0]))];
				rng = rng * 1664525u + 1013904223u;
				uint32_t val = rng;
				if (off == 0x00u) {
					val = ((val & 3u) << 16) | (val & 0x0000FF8Fu);
					nds_arm9_write32(ref, 0x04000000u, val);
					nds_arm9_write32(gpu_nds, 0x04000000u, val);
				} else if (off == 0x28u || off == 0x2Cu) {
					nds_arm9_write32(ref, 0x04000000u + off, val & 0x0FFFFFFFu);
					nds_arm9_write32(gpu_nds, 0x04000000u + off, val & 0x0FFFFFFFu);
				} else {
					nds_arm9_write16(ref, 0x04000000u + off, (uint16_t)val);
					nds_arm9_write16(gpu_nds, 0x04000000u + off, (uint16_t)val);
				}
			}
			nds_ppu_render_scanline(ref, y);
			gpu_nds->gpu2d_on_hblank(gpu_nds, y);
		}
		nds_g2d_prepare_frame(gpu_nds, g);
		nds_g2d_render_sw(gpu_nds, g);
		assert_fb_equal("midframe-fuzz-top", bb_nds_top_fb(ref), nds_g2d_top_fb(gpu_nds, g));
		assert_fb_equal("midframe-fuzz-bot", bb_nds_bottom_fb(ref), nds_g2d_bottom_fb(gpu_nds, g));
		nds_g2d_destroy(gpu_nds, g);
		bb_nds_destroy(ref);
		bb_nds_destroy(gpu_nds);
	}
}

/* Scene 9: Full 20-frame pixel-exact diff on m3_selftest.nds (HBlank wave + sprites + Mode 5)! */
static void test_m3_rom_pixel_exact(const char *rom_path)
{
	FILE *f = fopen(rom_path, "rb");
	assert(f);
	fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
	uint8_t *rom = malloc((size_t)sz);
	assert(rom && fread(rom, 1, (size_t)sz, f) == (size_t)sz);
	fclose(f);

	bb_nds *ref = bb_nds_create();
	bb_nds *gpu_nds = bb_nds_create();
	assert(ref && gpu_nds && bb_nds_load_rom(ref, rom, (uint32_t)sz) && bb_nds_load_rom(gpu_nds, rom, (uint32_t)sz));
	nds_g2d *g = nds_g2d_create(gpu_nds);
	assert(g);

	for (unsigned fno = 0; fno < 20u; fno++) {
		if (fno == 7u) {
			bb_nds_set_input(ref, BB_NDS_BTN_A | BB_NDS_BTN_RIGHT, true, 128, 96);
			bb_nds_set_input(gpu_nds, BB_NDS_BTN_A | BB_NDS_BTN_RIGHT, true, 128, 96);
		}
		bb_nds_run_frame(ref);
		bb_nds_run_frame(gpu_nds);
		nds_g2d_prepare_frame(gpu_nds, g);
		nds_g2d_render_sw(gpu_nds, g);
		char tag[64];
		snprintf(tag, sizeof(tag), "m3-f%u-top", fno);
		assert_fb_equal(tag, bb_nds_top_fb(ref), nds_g2d_top_fb(gpu_nds, g));
		snprintf(tag, sizeof(tag), "m3-f%u-bot", fno);
		assert_fb_equal(tag, bb_nds_bottom_fb(ref), nds_g2d_bottom_fb(gpu_nds, g));
	}

	nds_g2d_stats st;
	nds_g2d_get_stats(g, &st);
	assert(st.bg_hits > 0u);
	assert(st.gpu_bands > 0u);
	printf("nds-gpu2d: M4 pixel-exact PASS (8 scenes incl. 20f m3_selftest, bands=%llu pica_native=%llu fallback_lines=%llu bg_hit/reb=%llu/%llu obj_hit/reb=%llu/%llu)\n",
	       (unsigned long long)st.gpu_bands, (unsigned long long)st.pica_native_bands,
	       (unsigned long long)st.cpu_fallback_lines,
	       (unsigned long long)st.bg_hits, (unsigned long long)st.bg_rebuilds,
	       (unsigned long long)st.obj_hits, (unsigned long long)st.obj_rebuilds);

	nds_g2d_destroy(gpu_nds, g);
	bb_nds_destroy(ref);
	bb_nds_destroy(gpu_nds);
	free(rom);
}

int main(int argc, char **argv)
{
	assert(argc >= 2);
	run_synthetic_pair("text-win-blend", setup_scene_text_win_blend, true);
	run_synthetic_pair("affine-ext-lcdc", setup_scene_affine_ext_lcdc, true);
	run_synthetic_pair("mosaic-bg-obj", setup_scene_mosaic, true);
	run_synthetic_pair("sprites-all-modes", setup_scene_all_sprites, true);
	run_synthetic_pair("windows-blend-matrix", setup_scene_win_blend_matrix, true);
	run_synthetic_pair("ext-bitmap-modes", setup_scene_ext_modes, true);
	test_midframe_raster_splits();
	test_bg0_3d_switch_and_fuzz();
	test_m3_rom_pixel_exact(argv[1]);
	return 0;
}
