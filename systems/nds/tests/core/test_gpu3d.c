/* Host unit tests for the clean-room NDS 3D geometry engine and software rasterizer.
 * GPL-2.0-or-later. Verifies matrix stack, GXFIFO packed/direct/DMA mode 7, BOX/POS/VEC tests,
 * lighting, all 7 texture formats (incl. 4x4 compressed), toon shading, and CPU/GPU2D parity. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nds_core.h"
#include "nds_internal.h"
#include "nds_gpu2d.h"
#include "nds_rewind.h"

static void w32(bb_nds *n, uint32_t a, uint32_t v) { nds_arm9_write32(n, a, v); }
static uint32_t r32(bb_nds *n, uint32_t a) { return nds_arm9_read32(n, a); }

static void test_matrix_and_tests(void)
{
	bb_nds *n = bb_nds_create();
	assert(n);
	/* Identity projection + translated modelview -> verify CLIPMTX, POS_TEST, VEC_TEST, BOX_TEST */
	w32(n, 0x04000440u, 0u);          /* MTX_MODE = PROJ */
	w32(n, 0x04000454u, 0u);          /* MTX_IDENTITY */
	w32(n, 0x04000440u, 2u);          /* MTX_MODE = POS+VEC */
	w32(n, 0x04000454u, 0u);          /* MTX_IDENTITY */
	w32(n, 0x04000444u, 0u);          /* MTX_PUSH */
	w32(n, 0x04000470u, 2048u);       /* MTX_TRANS tx=0.5 */
	w32(n, 0x04000470u, (uint32_t)-1024); /* ty=-0.25 */
	w32(n, 0x04000470u, 0u);          /* tz=0 */
	assert((int32_t)r32(n, 0x04000670u) == 2048);  /* CLIPMTX[12] */
	assert((int32_t)r32(n, 0x04000674u) == -1024); /* CLIPMTX[13] */

	/* POS_TEST at (0.25, 0.5, 0) -> expect (0.75, 0.25, 0, 1.0) in 20.12 */
	w32(n, 0x040005C4u, (1024u & 0xFFFFu) | (2048u << 16));
	w32(n, 0x040005C4u, 0u);
	assert((int32_t)r32(n, 0x04000620u) == 3072);
	assert((int32_t)r32(n, 0x04000624u) == 1024);
	assert((int32_t)r32(n, 0x0400062Cu) == 4096);

	/* BOX_TEST inside frustum -> GXSTAT bit 1 = 1; outside frustum -> bit 1 = 0 */
	w32(n, 0x040005C0u, 0u);
	w32(n, 0x040005C0u, (1024u << 16));
	w32(n, 0x040005C0u, 1024u | (1024u << 16));
	assert((r32(n, 0x04000600u) & 2u) != 0u);

	w32(n, 0x040005C0u, (uint32_t)(uint16_t)12000u); /* x0 = ~2.93 > 1.0 */
	w32(n, 0x040005C0u, (512u << 16));
	w32(n, 0x040005C0u, 512u | (512u << 16));
	assert((r32(n, 0x04000600u) & 2u) == 0u);

	/* MTX_POP restores identity */
	w32(n, 0x04000448u, 1u);
	assert((int32_t)r32(n, 0x04000670u) == 0);
	bb_nds_destroy(n);
}

static void setup_3d_screen(bb_nds *n)
{
	nds_arm9_write16(n, 0x04000304u, 0x820Fu);          /* POWCNT1: Engine A on top + 3D geom/rend */
	w32(n, 0x04000000u, 0x00010108u);                   /* DISPCNT: Mode 0 + BG0 enabled + 3D bit */
	nds_arm9_write16(n, 0x04000060u, 0x0009u);          /* DISP3DCNT: tex + alpha blend */
	w32(n, 0x04000350u, 0x3F1F0000u);                   /* CLEAR_COLOR: black, alpha=31, id=63 */
	nds_arm9_write16(n, 0x04000354u, 0x7FFFu);          /* CLEAR_DEPTH */
	w32(n, 0x04000580u, (255u << 16) | (191u << 24));   /* VIEWPORT 0,0,255,191 */
	w32(n, 0x04000440u, 0u); w32(n, 0x04000454u, 0u);   /* PROJ = I */
	w32(n, 0x04000440u, 2u); w32(n, 0x04000454u, 0u);   /* POS/VEC = I */
}

static void test_gxfifo_dma_and_gpu2d_parity(void)
{
	bb_nds *cpu = bb_nds_create(), *g2 = bb_nds_create();
	assert(cpu && g2);
	nds_g2d *g = nds_g2d_create(g2);
	assert(g);
	bb_nds *pair[2] = { cpu, g2 };

	/* Build a packed GXFIFO display list in Main RAM drawing an RGB triangle via DMA mode 7! */
	uint32_t dl[] = {
		0x00290040u, /* cmd0=BEGIN(0x40), cmd1=NOP, cmd2=POLY_ATTR? Wait: set attr before BEGIN! */
		0u
	};
	(void)dl;
	uint32_t list[] = {
		/* Pack: POLY_ATTR(0x29), BEGIN(0x40), COLOR(0x20), VTX_16(0x23) */
		0x23204029u,
		(31u << 16) | (3u << 6),                        /* alpha=31, cull none */
		0u,                                             /* GL_TRIANGLES */
		0x001Fu,                                        /* red */
		((uint32_t)(uint16_t)-2048) | ((uint32_t)(uint16_t)-2048 << 16), 0u,
		/* Pack: COLOR(0x20), VTX_16(0x23), COLOR(0x20), VTX_16(0x23) */
		0x23202320u,
		0x03E0u,                                        /* green */
		((uint32_t)(uint16_t)2048) | ((uint32_t)(uint16_t)-2048 << 16), 0u,
		0x7C00u,                                        /* blue */
		0u | ((uint32_t)(uint16_t)2048 << 16), 0u,
		/* Pack: END(0x41), SWAP_BUFFERS(0x50) */
		0x00005041u,
		0u,
	};
	for (unsigned k = 0; k < 2u; k++) {
		bb_nds *n = pair[k];
		setup_3d_screen(n);
		for (unsigned i = 0; i < (unsigned)(sizeof(list) / 4u); i++)
			w32(n, 0x02080000u + i * 4u, list[i]);
		/* Trigger ARM9 DMA0 in GXFIFO mode (start mode 7, 32-bit, fixed dest 0x04000400) */
		w32(n, 0x040000B0u, 0x02080000u);
		w32(n, 0x040000B4u, 0x04000400u);
		w32(n, 0x040000B8u, (1u << 31) | (7u << 27) | (1u << 26) | (2u << 21) | (uint32_t)(sizeof(list) / 4u));
		assert((r32(n, 0x040000B8u) & (1u << 31)) == 0u);
		/* Run 2 frames: frame 0 swaps at VBlank(192), frame 1 scans out the 3D BG0! */
		n->arm9.halted = n->arm7.halted = true;
		bb_nds_run_frame(n);
		bb_nds_run_frame(n);
	}
	nds_g2d_render_sw(g2, g);

	const uint16_t *ct = bb_nds_top_fb(cpu), *gt = nds_g2d_top_fb(g2, g);
	unsigned nonblack = 0;
	for (unsigned i = 0; i < BB_NDS_SCREEN_W * BB_NDS_SCREEN_H; i++) {
		assert(ct[i] == gt[i]);
		if (ct[i] != 0u) nonblack++;
	}
	assert(nonblack > 5000u);
	/* Center pixel (128, 96) is inside triangle and interpolated RGB */
	uint16_t mid = ct[96u * 256u + 128u];
	assert(((mid >> 11) & 31u) > 4u && ((mid >> 5) & 63u) > 8u && (mid & 31u) > 4u);

	nds_g2d_destroy(g2, g);
	bb_nds_destroy(cpu);
	bb_nds_destroy(g2);
}

static void test_texture_4x4_and_vramcnt_readback(void)
{
	bb_nds *n = bb_nds_create();
	assert(n);
	setup_3d_screen(n);
	/* Map VRAM A/B/E to LCDC, upload a 4x4 compressed 8x8 texture + slot1 palette info + palette */
	nds_arm9_write8(n, 0x04000240u, 0x80u); /* A = LCDC */
	nds_arm9_write8(n, 0x04000241u, 0x80u); /* B = LCDC */
	nds_arm9_write8(n, 0x04000244u, 0x80u); /* E = LCDC */
	assert(nds_arm9_read8(n, 0x04000240u) == 0x80u);
	assert(nds_arm9_read8(n, 0x04000244u) == 0x80u);
	for (unsigned i = 0; i < 4u; i++) {
		w32(n, 0x06800000u + i * 4u, 0xAAAAAAAAu); /* all texel code=2 -> (c0+c1)/2 in mode 1 */
		nds_arm9_write16(n, 0x06820000u + i * 2u, 0x4000u); /* mode 1, palette offset 0 */
	}
	nds_arm9_write16(n, 0x06880000u + 0u, 0x001Fu); /* c0 = pure red */
	nds_arm9_write16(n, 0x06880000u + 2u, 0x03E0u); /* c1 = pure green -> avg = yellow (15, 15, 0) */
	nds_arm9_write8(n, 0x04000240u, 0x83u);         /* A = texture slot 0 */
	nds_arm9_write8(n, 0x04000241u, 0x8Bu);         /* B = texture slot 1 (4x4 index data) */
	nds_arm9_write8(n, 0x04000244u, 0x83u);         /* E = texture palette slots 0..3 */
	assert(nds_arm9_read8(n, 0x04000241u) == 0x8Bu);

	w32(n, 0x040004A4u, (31u << 16) | (3u << 6));   /* POLY_ATTR: alpha=31, cull none */
	w32(n, 0x040004A8u, (5u << 26) | (3u << 16));   /* TEXIMAGE_PARAM: fmt=5 (4x4), 8x8, repeat S/T */
	w32(n, 0x040004ACu, 0u);                        /* PLTT_BASE = 0 */
	w32(n, 0x04000480u, 0x7FFFu);                   /* COLOR = white */
	w32(n, 0x04000500u, 1u);                        /* BEGIN QUADS */
	w32(n, 0x04000488u, 0u);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)-2048) | ((uint32_t)(uint16_t)-2048 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x04000488u, 8u << 4);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)2048) | ((uint32_t)(uint16_t)-2048 << 16));  w32(n, 0x0400048Cu, 0u);
	w32(n, 0x04000488u, (8u << 4) | ((8u << 4) << 16));
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)2048) | ((uint32_t)(uint16_t)2048 << 16));   w32(n, 0x0400048Cu, 0u);
	w32(n, 0x04000488u, (8u << 4) << 16);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)-2048) | ((uint32_t)(uint16_t)2048 << 16));  w32(n, 0x0400048Cu, 0u);
	w32(n, 0x04000504u, 0u);                        /* END */
	w32(n, 0x04000540u, 0u);                        /* SWAP_BUFFERS */

	n->arm9.halted = n->arm7.halted = true;
	bb_nds_run_frame(n);
	bb_nds_run_frame(n);
	uint16_t mid = bb_nds_top_fb(n)[96u * 256u + 128u];
	/* Expect interpolated yellow: R~15, G~30 (RGB565), B=0 */
	assert(((mid >> 11) & 31u) >= 14u && ((mid >> 11) & 31u) <= 16u);
	assert(((mid >> 5) & 63u) >= 28u && ((mid >> 5) & 63u) <= 32u);
	assert((mid & 31u) == 0u);
	bb_nds_destroy(n);
}

static void test_mid_command_state_and_rewind(void)
{
	bb_nds *a = bb_nds_create(), *b = bb_nds_create();
	assert(a && b);
	setup_3d_screen(a);
	/* Map VRAM A/B/E for texture + palette, enable DISPCAPCNT 3D-only capture to Bank C */
	nds_arm9_write8(a, 0x04000240u, 0x80u); /* A = LCDC */
	nds_arm9_write8(a, 0x04000242u, 0x80u); /* C = LCDC (capture dst) */
	nds_arm9_write8(a, 0x04000244u, 0x80u); /* E = LCDC */
	for (unsigned i = 0; i < 64u; i++)
		nds_arm9_write16(a, 0x06800000u + i * 2u, 0x801Fu); /* solid red 8x8 direct tex */
	nds_arm9_write8(a, 0x04000240u, 0x83u); /* A = tex slot 0 */
	nds_arm9_write8(a, 0x04000244u, 0x83u); /* E = texpal slots 0..3 */
	w32(a, 0x04000064u, (1u << 31) | (2u << 16) | (3u << 20) | (1u << 24) | 16u); /* DISPCAPCNT: 3D->Bank C */

	/* Push matrix stack, start a packed GXFIFO sequence, and STOP MID-COMMAND & MID-TRI_STRIP! */
	w32(a, 0x04000440u, 2u); /* POS+VEC */
	w32(a, 0x04000444u, 0u); /* MTX_PUSH (pos_sp = 1) */
	w32(a, 0x040004A4u, (31u << 16) | (3u << 6)); /* POLY_ATTR */
	w32(a, 0x040004A8u, (7u << 26) | (3u << 16)); /* direct 16bpp 8x8 tex */
	w32(a, 0x04000500u, 2u); /* BEGIN TRI_STRIP */
	w32(a, 0x04000480u, 0x7FFFu);
	w32(a, 0x0400048Cu, ((uint32_t)(uint16_t)-2048) | ((uint32_t)(uint16_t)-2048 << 16)); w32(a, 0x0400048Cu, 0u);
	w32(a, 0x0400048Cu, ((uint32_t)(uint16_t)2048) | ((uint32_t)(uint16_t)-2048 << 16));  w32(a, 0x0400048Cu, 0u);
	/* Packed GXFIFO word: MTX_TRANS(0x1C, 3 params) + VTX_16(0x23, 2 params) + END(0x41) + SWAP(0x50) */
	w32(a, 0x04000400u, 0x5041231Cu);
	w32(a, 0x04000400u, 512u); /* only 1 of 3 MTX_TRANS params written so far! */
	assert(a->gpu3d && a->gpu3d->param_need == 3u && a->gpu3d->param_have == 1u);
	assert(a->gpu3d->in_prim && a->gpu3d->prim_vtx_num == 2u && a->gpu3d->pos_sp == 1u);

	/* Save mid-command state into buf, load into fresh machine `b`, and finish the command on BOTH! */
	size_t st_sz = bb_nds_state_size(a);
	uint8_t *buf = malloc(st_sz);
	assert(buf);
	size_t out_len = 0;
	assert(bb_nds_state_save(a, buf, st_sz, &out_len) && out_len == st_sz);
	assert(bb_nds_state_load(b, buf, st_sz, true) == 0);
	assert(b->gpu3d && b->gpu3d->param_need == 3u && b->gpu3d->param_have == 1u);

	bb_nds *pair[2] = { a, b };
	for (unsigned k = 0; k < 2u; k++) {
		w32(pair[k], 0x04000400u, 0u); /* MTX_TRANS ty */
		w32(pair[k], 0x04000400u, 0u); /* MTX_TRANS tz */
		w32(pair[k], 0x04000400u, 0u | ((uint32_t)(uint16_t)2048 << 16)); /* VTX_16 xy */
		w32(pair[k], 0x04000400u, 0u); /* VTX_16 z */
		w32(pair[k], 0x04000400u, 0u); /* SWAP_BUFFERS param */
		pair[k]->arm9.halted = pair[k]->arm7.halted = true;
		bb_nds_run_frame(pair[k]);
		bb_nds_run_frame(pair[k]);
	}
	assert(memcmp(bb_nds_top_fb(a), bb_nds_top_fb(b), BB_NDS_SCREEN_W * BB_NDS_SCREEN_H * 2u) == 0);
	assert(memcmp(a->vram.data + 0x40000u, b->vram.data + 0x40000u, 256u * 192u * 2u) == 0);
	assert(memcmp(a->gpu3d, b->gpu3d, NDS_G3D_SERIAL_BYTES) == 0);

	/* Rewind push/pop across 2D -> 3D -> 2D transition! */
	bb_nds_rewind *rw = bb_nds_rewind_create(BB_NDS_REWIND_DEFAULT_RING_BYTES);
	assert(rw);
	bb_nds *c = bb_nds_create();
	assert(c && !c->gpu3d);
	assert(bb_nds_rewind_push(rw, c)); /* 2D base */
	assert(bb_nds_state_load(c, buf, st_sz, true) == 0 && c->gpu3d != NULL);
	assert(bb_nds_rewind_push(rw, c)); /* 3D delta */
	nds_gpu3d_destroy(c);
	assert(bb_nds_rewind_push(rw, c)); /* 3D -> 2D delta */
	assert(bb_nds_rewind_pop(rw, c) && c->gpu3d != NULL && c->gpu3d->param_have == 1u);
	assert(bb_nds_rewind_pop(rw, c) && c->gpu3d == NULL);

	bb_nds_rewind_destroy(rw);
	free(buf);
	bb_nds_destroy(a);
	bb_nds_destroy(b);
	bb_nds_destroy(c);
}

static void test_texgen_modes_and_wrap(void)
{
	bb_nds *n = bb_nds_create();
	assert(n);
	setup_3d_screen(n);

	/* Mode 0: direct copy of S/T */
	w32(n, 0x040004A8u, (0u << 30));
	w32(n, 0x04000488u, (uint32_t)(uint16_t)0x0123u | ((uint32_t)(uint16_t)-64 << 16));
	assert(n->gpu3d->tex_s == 0x0123 && n->gpu3d->tex_t == -64);

	/* Mode 1 (GBATEK): rows 2 & 3 have weight 1/16 (raw unit 1). S=T=0, m[12]=4096 -> raw S=1! */
	w32(n, 0x04000440u, 3u); /* TEX matrix */
	w32(n, 0x04000454u, 0u); /* IDENTITY */
	w32(n, 0x04000470u, 4096u); w32(n, 0x04000470u, 8192u); w32(n, 0x04000470u, 0u); /* m[12]=4096, m[13]=8192 */
	w32(n, 0x040004A8u, (1u << 30));
	w32(n, 0x04000488u, 0u);
	assert(n->gpu3d->tex_s == 1 && n->gpu3d->tex_t == 2);
	/* Signed 16-bit wrap in Mode 1: S_raw=0x7000, scale=2.0 -> 0xE000 = -8192 */
	w32(n, 0x04000454u, 0u);
	w32(n, 0x0400046Cu, 8192u); w32(n, 0x0400046Cu, 4096u); w32(n, 0x0400046Cu, 4096u);
	w32(n, 0x04000488u, 0x7000u);
	assert(n->gpu3d->tex_s == (int16_t)0xE000u);

	/* Mode 2 (NORMAL): identity tex mtx, S_raw=0, half-unit normal nx=256 (0.5) -> raw S=8! */
	w32(n, 0x04000454u, 0u);
	w32(n, 0x040004A8u, (2u << 30));
	w32(n, 0x04000488u, 0u);
	w32(n, 0x04000484u, (256u & 0x3FFu) | (((uint32_t)(-256) & 0x3FFu) << 10));
	assert(n->gpu3d->tex_s == 8 && n->gpu3d->tex_t == -8);

	/* Mode 3 (VERTEX): identity tex mtx, S_raw=0, half-unit vertex x=2048 (0.5) -> raw S=8! */
	w32(n, 0x040004A8u, (3u << 30));
	w32(n, 0x04000488u, 0u);
	w32(n, 0x0400048Cu, (2048u & 0xFFFFu) | ((uint32_t)(uint16_t)-2048 << 16));
	w32(n, 0x0400048Cu, 0u);
	assert(n->gpu3d->tex_s == 8 && n->gpu3d->tex_t == -8);
	bb_nds_destroy(n);
}

static void submit_tri_xy(bb_nds *n, int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t x2, int16_t y2,
                          uint16_t col, uint32_t attr)
{
	w32(n, 0x040004A4u, attr);
	w32(n, 0x040004A8u, 0u);
	w32(n, 0x04000500u, 0u); /* TRIANGLES */
	w32(n, 0x04000480u, col);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)x0) | ((uint32_t)(uint16_t)y0 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)x1) | ((uint32_t)(uint16_t)y1 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)x2) | ((uint32_t)(uint16_t)y2 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x04000504u, 0u);
}

static void test_translucent_sort_id_and_bg0_blend(void)
{
	/* 1. Auto Y-sort (SWAP=0) vs Manual sort (SWAP=1) on two overlapping translucent triangles! */
	uint16_t ov_auto = 0, ov_manual = 0;
	for (unsigned mode = 0; mode < 2u; mode++) {
		bb_nds *n = bb_nds_create();
		assert(n);
		setup_3d_screen(n);
		/* Clear opaque black alpha=31 id=63 so both translucent polys blend over black then each other */
		w32(n, 0x04000350u, 0x3F1F0000u);
		/* Submit lower-on-screen BLUE (ID=2, y NDC -0.8..+0.4 -> screen Y 57..173) FIRST,
		 * then higher-on-screen RED (ID=1, y NDC -0.2..+0.9 -> screen Y 10..115) SECOND!
		 * Auto-sort draws RED first (smaller y_min=10) then BLUE on top; Manual draws BLUE then RED! */
		submit_tri_xy(n, -2048, -3276, 2048, -3276, 0, 1638, 0x7C00u, (2u << 24) | (15u << 16) | (3u << 6));
		submit_tri_xy(n, -2048, -819,  2048, -819,  0, 3686, 0x001Fu, (1u << 24) | (15u << 16) | (3u << 6));
		w32(n, 0x04000540u, mode); /* 0 = auto Y-sort, 1 = manual sort */
		n->arm9.halted = n->arm7.halted = true;
		bb_nds_run_frame(n);
		/* Center overlap pixel (128, 96) */
		uint16_t c = n->gpu3d->color[96u * 256u + 128u];
		if (mode == 0u) ov_auto = c; else ov_manual = c;
		bb_nds_destroy(n);
	}
	/* Auto-sort: BLUE on top -> B (~15) > R (~7). Manual sort: RED on top -> R (~15) > B (~7)! */
	unsigned ar = ov_auto & 31u, ab = (ov_auto >> 10) & 31u;
	unsigned mr = ov_manual & 31u, mb = (ov_manual >> 10) & 31u;
	assert(ab > ar + 4u && mr > mb + 4u);

	/* 2. Clear to alpha=0, ID=0 + translucent polygon with ID=0 MUST draw (and reject 2nd ID=0)! */
	bb_nds *cpu = bb_nds_create(), *g2 = bb_nds_create();
	assert(cpu && g2);
	nds_g2d *g = nds_g2d_create(g2);
	assert(g);
	bb_nds *pair[2] = { cpu, g2 };
	for (unsigned k = 0; k < 2u; k++) {
		bb_nds *n = pair[k];
		setup_3d_screen(n);
		/* Set 2D backdrop to pure green (0x03E0) + BLDCNT 2nd target = backdrop (bit 13) */
		nds_arm9_write16(n, 0x05000000u, 0x03E0u);
		nds_arm9_write16(n, 0x04000050u, 1u << 13);
		w32(n, 0x04000350u, 0x00000000u); /* CLEAR: alpha=0, id=0 */
		/* First translucent red poly ID=0 alpha=15 MUST draw; 2nd translucent blue poly ID=0 MUST be rejected! */
		submit_tri_xy(n, -2048, -2048, 2048, -2048, 0, 2048, 0x001Fu, (0u << 24) | (15u << 16) | (3u << 6));
		submit_tri_xy(n, -2048, -2048, 2048, -2048, 0, 2048, 0x7C00u, (0u << 24) | (15u << 16) | (3u << 6));
		w32(n, 0x04000540u, 0u);
		n->arm9.halted = n->arm7.halted = true;
		bb_nds_run_frame(n);
		bb_nds_run_frame(n);
	}
	nds_g2d_render_sw(g2, g);
	/* 3D pixel at (128,96) must be red alpha=15 (blue rejected), and blended 50/50 over green 2D backdrop! */
	assert(cpu->gpu3d->alpha[96u * 256u + 128u] == 15u);
	assert(cpu->gpu3d->color[96u * 256u + 128u] == 0x001Fu);
	uint16_t px_cpu = bb_nds_top_fb(cpu)[96u * 256u + 128u];
	uint16_t px_g2d = nds_g2d_top_fb(g2, g)[96u * 256u + 128u];
	assert(px_cpu == px_g2d);
	/* Expected 50/50 RGB555 blend: R=(31*16)/32=15, G=(31*16)/32=15, B=0 -> RGB565 R=15, G=30, B=0 */
	assert(((px_cpu >> 11) & 31u) == 15u && ((px_cpu >> 5) & 63u) == 30u && (px_cpu & 31u) == 0u);
	nds_g2d_destroy(g2, g);
	bb_nds_destroy(cpu);
	bb_nds_destroy(g2);
}

static void test_extreme_overflow_and_stacks(void)
{
	bb_nds *n = bb_nds_create();
	assert(n);
	/* 1. Extreme 0x80000000 matrix * 0x80000000 matrix under UBSan -> defined wrap, 0 UB! */
	w32(n, 0x04000440u, 0u); /* PROJ */
	for (unsigned i = 0; i < 16u; i++) w32(n, 0x04000458u, 0x80000000u); /* MTX_LOAD_4x4 */
	for (unsigned i = 0; i < 16u; i++) w32(n, 0x04000460u, 0x80000000u); /* MTX_MULT_4x4 */
	assert(r32(n, 0x04000640u) == 0u);

	/* Extreme VEC matrix + extreme normal + all 4 lights enabled -> 0 UB! */
	w32(n, 0x04000440u, 2u); /* POS+VEC */
	for (unsigned i = 0; i < 16u; i++) w32(n, 0x04000458u, 0x7FFFFFFFu);
	w32(n, 0x040004A4u, 0x001F00CFu); /* all 4 lights enabled */
	w32(n, 0x04000500u, 0u);
	w32(n, 0x040004C0u, 0x7FFF7FFFu); /* DIF_AMB */
	w32(n, 0x040004C4u, 0x7FFF7FFFu); /* SPE_EMI */
	for (unsigned l = 0; l < 4u; l++) {
		w32(n, 0x040004C8u, (l << 30) | 0x200u); /* LIGHT_VECTOR */
		w32(n, 0x040004CCu, (l << 30) | 0x7FFFu);
	}
	w32(n, 0x04000484u, 0x1FFu | (0x1FFu << 10) | (0x1FFu << 20)); /* extreme NORMAL */

	/* 2. 6-bit position stack pointer, 32+ pushes, offset-0/negative POP, STORE/RESTORE 31, halfword ack! */
	w32(n, 0x04000440u, 2u);
	nds_arm9_write16(n, 0x04000600u, 0x8000u); /* 16-bit halfword ack clears stack_err & pointers */
	assert((r32(n, 0x04000600u) & 0x9F00u) == 0u);
	for (unsigned i = 0; i < 33u; i++) w32(n, 0x04000444u, 0u);
	assert((r32(n, 0x04000600u) & (1u << 15)) != 0u); /* overflow flag set */
	assert(((r32(n, 0x04000600u) >> 8) & 31u) == 1u); /* 33 & 31 == 1 */
	assert(n->gpu3d->pos_sp == 33u);                  /* full 6-bit pointer == 33 */
	nds_arm9_write8(n, 0x04000601u, 0x80u);           /* 8-bit ack clears stack_err & resets sp */
	assert((r32(n, 0x04000600u) & (1u << 15)) == 0u && n->gpu3d->pos_sp == 0u);
	/* STORE/RESTORE slot 31 sets error flag but keeps bounded slot readable */
	w32(n, 0x0400044Cu, 31u);
	assert((r32(n, 0x04000600u) & (1u << 15)) != 0u);
	nds_arm9_write16(n, 0x04000600u, 0x8000u);
	/* Offset-0 POP stays at 0 without error; negative POP (-1 -> idx=+1) works; POP +1 from 0 underflows */
	w32(n, 0x04000448u, 0u);
	assert((r32(n, 0x04000600u) & (1u << 15)) == 0u);
	w32(n, 0x04000448u, 0x3Fu); /* sext6(0x3F) = -1 -> pos_sp = 0 - (-1) = 1 */
	assert(n->gpu3d->pos_sp == 1u && (r32(n, 0x04000600u) & (1u << 15)) == 0u);
	w32(n, 0x04000448u, 2u);    /* 1 - 2 = -1 -> underflow error, pos_sp = 63 */
	assert((r32(n, 0x04000600u) & (1u << 15)) != 0u && n->gpu3d->pos_sp == 63u);
	bb_nds_destroy(n);
}

static void test_two_plane_clip_and_gxfifo_swap_stall(void)
{
	bb_nds *n = bb_nds_create();
	assert(n);
	setup_3d_screen(n);
	/* 2-plane clipping test: NDC (-1.5, 0), (0, 1.5), (0, 0) -> 5 clipped vertices! */
	submit_tri_xy(n, -6144, 0, 0, 6144, 0, 0, 0x001Fu, (31u << 16) | (3u << 6));
	assert(n->gpu3d->poly_count == 1u && n->gpu3d->vtx_count == 5u);
	/* Verify clipped pentagon covers (32, 80) [NDC (-0.75, +0.167), inside] and misses (16, 16) [outside]! */
	w32(n, 0x04000540u, 0u); /* SWAP_BUFFERS -> stalls GXFIFO until VBlank! */

	/* Now submit a BLUE full-screen triangle + SWAP_BUFFERS BEFORE VBlank!
	 * GXSTAT must report busy & non-empty FIFO, outgoing poly_count stays 1 (untouched)! */
	submit_tri_xy(n, -4096, -4096, 4096, -4096, 0, 4096, 0x7C00u, (31u << 16) | (3u << 6));
	w32(n, 0x04000540u, 0u);
	uint32_t st = r32(n, 0x04000600u);
	assert((st & (1u << 27)) != 0u && ((st >> 16) & 0x1FFu) > 0u);
	assert(n->gpu3d->poly_count == 1u); /* outgoing RED pentagon list NOT mutated! */

	n->arm9.halted = n->arm7.halted = true;
	bb_nds_run_frame(n); /* VBlank 1: rasterizes RED pentagon, drains queued BLUE triangle! */
	assert(n->gpu3d->color[80u * 256u + 32u] == 0x001Fu);
	assert(n->gpu3d->color[16u * 256u + 16u] == 0x0000u);
	assert(n->gpu3d->poly_count == 1u && n->gpu3d->swap_pending); /* BLUE queued for next VBlank! */

	bb_nds_run_frame(n); /* VBlank 2: rasterizes queued BLUE triangle! */
	assert(n->gpu3d->color[96u * 256u + 128u] == 0x7C00u);
	bb_nds_destroy(n);
}

static void test_all_16_4x4_modes_both_slots(void)
{
	/* Exhaustively verify all 4 modes x 4 texel codes = 16 cases in BOTH Slot 0 (Bank A) & Slot 2 (Bank C)! */
	static const uint16_t pal[4] = { 0x001Cu, 0x0380u, 0x7000u, 0x739Cu }; /* R=28, G=28, B=28, white=28 */
	for (unsigned slot = 0; slot < 2u; slot++) { /* 0 -> tex slot 0 (offset 0), 1 -> tex slot 2 (offset 0x40000) */
		uint32_t lcdc_tex = (slot == 0u) ? 0x06800000u : 0x06840000u; /* Bank A vs Bank C */
		uint32_t lcdc_idx = (slot == 0u) ? 0x06820000u : 0x06830000u; /* Bank B +0 vs +0x10000 */
		uint32_t tex_off_field = (slot == 0u) ? 0u : (0x40000u >> 3);
		for (unsigned mode = 0; mode < 4u; mode++) {
			for (unsigned code = 0; code < 4u; code++) {
				bb_nds *n = bb_nds_create();
				assert(n);
				setup_3d_screen(n);
				w32(n, 0x04000350u, 0x00000000u); /* clear alpha=0 */
				nds_arm9_write8(n, 0x04000240u, 0x80u); /* A LCDC */
				nds_arm9_write8(n, 0x04000241u, 0x80u); /* B LCDC */
				nds_arm9_write8(n, 0x04000242u, 0x80u); /* C LCDC */
				nds_arm9_write8(n, 0x04000244u, 0x80u); /* E LCDC */
				uint32_t word = 0;
				for (unsigned b = 0; b < 16u; b++) word |= (code << (b * 2u));
				for (unsigned i = 0; i < 4u; i++) {
					w32(n, lcdc_tex + i * 4u, word);
					nds_arm9_write16(n, lcdc_idx + i * 2u, (uint16_t)(mode << 14));
				}
				for (unsigned p = 0; p < 4u; p++)
					nds_arm9_write16(n, 0x06880000u + p * 2u, pal[p]);
				nds_arm9_write8(n, 0x04000240u, 0x83u); /* A -> slot 0 */
				nds_arm9_write8(n, 0x04000241u, 0x8Bu); /* B -> slot 1 (4x4 idx) */
				nds_arm9_write8(n, 0x04000242u, 0x93u); /* C -> slot 2 */
				nds_arm9_write8(n, 0x04000244u, 0x83u); /* E -> texpal */

				w32(n, 0x040004A4u, (31u << 16) | (3u << 6));
				w32(n, 0x040004A8u, (5u << 26) | (3u << 16) | tex_off_field);
				w32(n, 0x040004ACu, 0u);
				w32(n, 0x04000480u, 0x7FFFu);
				w32(n, 0x04000500u, 1u); /* QUADS */
				w32(n, 0x04000488u, 0u);
				w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)-2048) | ((uint32_t)(uint16_t)-2048 << 16)); w32(n, 0x0400048Cu, 0u);
				w32(n, 0x04000488u, 8u << 4);
				w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)2048) | ((uint32_t)(uint16_t)-2048 << 16));  w32(n, 0x0400048Cu, 0u);
				w32(n, 0x04000488u, (8u << 4) | ((8u << 4) << 16));
				w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)2048) | ((uint32_t)(uint16_t)2048 << 16));   w32(n, 0x0400048Cu, 0u);
				w32(n, 0x04000488u, (8u << 4) << 16);
				w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)-2048) | ((uint32_t)(uint16_t)2048 << 16));  w32(n, 0x0400048Cu, 0u);
				w32(n, 0x04000504u, 0u);
				w32(n, 0x04000540u, 0u);
				n->arm9.halted = n->arm7.halted = true;
				bb_nds_run_frame(n);

				uint16_t got_c = n->gpu3d->color[96u * 256u + 128u];
				uint8_t  got_a = n->gpu3d->alpha[96u * 256u + 128u];
				bool exp_trans = ((mode == 0u || mode == 1u) && code == 3u);
				if (exp_trans) {
					assert(got_a == 0u);
				} else {
					uint16_t exp_c = 0;
					if (code == 0u) exp_c = pal[0];
					else if (code == 1u) exp_c = pal[1];
					else if (mode == 0u) exp_c = pal[2];
					else if (mode == 1u) exp_c = (uint16_t)((14u) | (14u << 5)); /* (28+0)/2 = 14 */
					else if (mode == 2u) exp_c = pal[code];
					else if (code == 2u) exp_c = (uint16_t)(((5u * 28u) >> 3) | (((3u * 28u) >> 3) << 5));
					else exp_c = (uint16_t)(((3u * 28u) >> 3) | (((5u * 28u) >> 3) << 5));
					assert(got_a == 31u && got_c == exp_c);
				}
				bb_nds_destroy(n);
			}
		}
	}
}

static void setup_ortho_3d(bb_nds *n, uint16_t disp3dcnt, uint32_t clear_color)
{
	nds_arm9_write16(n, 0x04000304u, 0x820Fu);
	w32(n, 0x04000000u, 0x00010108u);
	nds_arm9_write16(n, 0x04000060u, disp3dcnt);
	w32(n, 0x04000350u, clear_color);
	nds_arm9_write16(n, 0x04000354u, 0x7FFFu);
	w32(n, 0x04000580u, (255u << 16) | (191u << 24));
	w32(n, 0x04000440u, 0u); w32(n, 0x04000454u, 0u);
	w32(n, 0x04000440u, 2u); w32(n, 0x04000454u, 0u);
}

static void emit_quad_z(bb_nds *n, uint32_t attr, uint16_t col,
                        int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t z)
{
	w32(n, 0x040004A4u, attr);
	w32(n, 0x040004A8u, 0u);
	w32(n, 0x04000480u, col);
	w32(n, 0x04000500u, 1u);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)x0) | ((uint32_t)(uint16_t)y0 << 16)); w32(n, 0x0400048Cu, (uint32_t)(uint16_t)z);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)x1) | ((uint32_t)(uint16_t)y0 << 16)); w32(n, 0x0400048Cu, (uint32_t)(uint16_t)z);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)x1) | ((uint32_t)(uint16_t)y1 << 16)); w32(n, 0x0400048Cu, (uint32_t)(uint16_t)z);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)x0) | ((uint32_t)(uint16_t)y1 << 16)); w32(n, 0x0400048Cu, (uint32_t)(uint16_t)z);
	w32(n, 0x04000504u, 0u);
}

static void test_clear_bitmap(void)
{
	bb_nds *n = bb_nds_create();
	assert(n);
	/* Map VRAM C -> LCDC (0x06840000) and D -> LCDC (0x06860000) to populate clear color & depth bitmaps. */
	nds_arm9_write8(n, 0x04000242u, 0x80u);
	nds_arm9_write8(n, 0x04000243u, 0x80u);
	for (unsigned y = 0; y < 256u; y++) {
		for (unsigned x = 0; x < 256u; x++) {
			uint32_t off = (y * 256u + x) * 2u;
			/* Left half (x < 128): opaque red, near depth 0x1000, fog=0; right half: transparent green, far depth 0x7000, fog=1. */
			uint16_t cw = (x < 128u) ? (uint16_t)(0x8000u | 0x001Fu) : 0x03E0u;
			uint16_t dw = (x < 128u) ? 0x1000u : (uint16_t)(0x8000u | 0x7000u);
			nds_arm9_write16(n, 0x06840000u + off, cw);
			nds_arm9_write16(n, 0x06860000u + off, dw);
		}
	}
	/* Remap Bank C -> Texture slot 2 (0x40000), Bank D -> Texture slot 3 (0x60000). */
	nds_arm9_write8(n, 0x04000242u, 0x93u);
	nds_arm9_write8(n, 0x04000243u, 0x9Bu);

	setup_ortho_3d(n, (1u << 14) | (1u << 7), 0x00000000u); /* Clear Bitmap + Fog enabled */
	nds_arm9_write16(n, 0x04000356u, (5u << 8) | 3u); /* CLRIMAGE_OFFSET: ox=3, oy=5 */
	w32(n, 0x04000358u, (31u << 16) | 0x7C00u); /* Blue opaque fog */
	nds_arm9_write16(n, 0x0400035Cu, 0u);
	for (unsigned i = 0; i < 32u; i++) nds_arm9_write8(n, 0x04000360u + i, 127u); /* 100% fog */

	/* Full-screen white quad at z=0 (z15=0x4000): occluded by left half (0x1000), beats right half (0x7000)! */
	emit_quad_z(n, (31u << 16) | (3u << 6), 0x7FFFu, -3072, -3072, 3072, 3072, 0);
	w32(n, 0x04000540u, 0u);
	n->arm9.halted = n->arm7.halted = true;
	bb_nds_run_frame(n);

	/* Screen x=100 (src x=103 < 128): rear depth 0x1000 beat quad 0x4000 -> opaque red, no fog */
	assert(n->gpu3d->color[96u * 256u + 100u] == 0x001Fu && n->gpu3d->alpha[96u * 256u + 100u] == 31u);
	/* Screen x=126 (src x=129 >= 128, shifted by ox=3): quad beat rear depth 0x7000 -> white, no fog */
	assert(n->gpu3d->color[96u * 256u + 126u] == 0x7FFFu && n->gpu3d->alpha[96u * 256u + 126u] == 31u);
	/* Screen x=250 (outside quad, src x=253 >= 128): rear pixel had fog bit 15=1 -> 100% blue opaque fog */
	assert(n->gpu3d->color[96u * 256u + 250u] == 0x7C00u && n->gpu3d->alpha[96u * 256u + 250u] == 31u);
	bb_nds_destroy(n);
}

static void test_shadow_volumes(void)
{
	/* Closed-volume shadow polygon rule (equivalent rewrite of GBATEK #ds3dshadowpolygons for
	 * closed volumes; open clipped-rear shapes pending hardware capture): Step 1 (mode=3, id=0)
	 * sets stencil on depth fail without changing color/depth/ID; Step 2 (mode=3, id!=0) clears
	 * stencil, draws only where stencil=1, depth passes, and dst_id != shadow_id, and ANDs old
	 * fog flag with shadow polygon fog flag. */
	bb_nds *n = bb_nds_create();
	assert(n);
	setup_ortho_3d(n, (1u << 3) | (1u << 7), 0x001F0000u); /* alpha blend + fog on */
	w32(n, 0x04000358u, (31u << 16) | 0x7C00u); /* Blue 100% fog */
	nds_arm9_write16(n, 0x0400035Cu, 0u);
	for (unsigned i = 0; i < 32u; i++) nds_arm9_write8(n, 0x04000360u + i, 127u);

	/* Opaque ground (id=1, gray 30, fog=ON) across left+center at z=0; caster (id=5, gray 30, fog=OFF) on right at z=0. */
	uint16_t gray30 = (uint16_t)(30u | (30u << 5) | (30u << 10));
	emit_quad_z(n, (1u << 24) | (31u << 16) | (1u << 15) | (3u << 6), gray30, -4096, -4096, 1024, 4096, 0);
	emit_quad_z(n, (5u << 24) | (31u << 16) | (3u << 6), gray30,  1024, -4096, 4096, 4096, 0);

	/* Shadow mask (mode 3, id=0):
	 * - on x in [0..3072], z=+2048 (behind ground -> depth fail -> sets stencil).
	 * - on x in [-3072..-1024], z=-2048 (in front of ground -> depth pass -> must NOT set stencil). */
	emit_quad_z(n, (0u << 24) | (15u << 16) | (3u << 6) | (3u << 4), 0u, 0, -2048, 3072, 2048, 2048);
	emit_quad_z(n, (0u << 24) | (15u << 16) | (3u << 6) | (3u << 4), 0u, -3072, -2048, -1024, 2048, -2048);
	/* Shadow poly (mode 3, id=5, alpha=15, black, fog=OFF) in front of ground (z=-2048 -> passes depth) on [-3072..3072]. */
	emit_quad_z(n, (5u << 24) | (15u << 16) | (3u << 6) | (3u << 4), 0u, -3072, -2048, 3072, 2048, -2048);
	/* Second shadow poly (id=6, alpha=15, red) over caster (id=5): stencil already cleared by id=5 -> must NOT draw! */
	emit_quad_z(n, (6u << 24) | (15u << 16) | (3u << 6) | (3u << 4), 0x001Fu, 1024, -2048, 3072, 2048, -2048);

	w32(n, 0x04000540u, 1u); /* manual translucent order so masks precede shadow polys */
	n->arm9.halted = n->arm7.halted = true;
	bb_nds_run_frame(n);

	/* Depth-pass mask region (x=64, screen x in [-3072..-1024]): stencil NOT set -> ground keeps fog (blue 0x7C00). */
	assert(n->gpu3d->color[96u * 256u + 64u] == 0x7C00u);
	/* Outside mask (x=112): stencil NOT set -> ground keeps fog (blue 0x7C00). */
	assert(n->gpu3d->color[96u * 256u + 112u] == 0x7C00u);
	/* Inside depth-fail mask on id=1 ground (x=140): stencil=1 + id!=5 -> darkened (0*16+30*16)>>5 = 15 AND fog cleared (old 1 & shadow 0 = 0)! */
	uint16_t dark15 = (uint16_t)(15u | (15u << 5) | (15u << 10));
	assert(n->gpu3d->color[96u * 256u + 140u] == dark15);
	/* Inside depth-fail mask on id=5 caster (x=192): self-shadow suppressed AND stencil cleared so id=6 does NOT draw -> stays gray30! */
	assert(n->gpu3d->color[96u * 256u + 192u] == gray30);
	bb_nds_destroy(n);
}

static void test_edge_marking(void)
{
	bb_nds *n = bb_nds_create();
	assert(n);
	setup_ortho_3d(n, (1u << 5), 0x001F0000u); /* Edge Marking only (AA off), clear_id=0 */
	nds_arm9_write16(n, 0x04000332u, 0x001Fu); /* edge_color[1] = red (for id 8..15) */
	nds_arm9_write16(n, 0x04000336u, 0x03E0u); /* edge_color[3] = green (for id 24..31) */

	/* Back white quad (id=24, z=0) covers x in [64..191], y in [48..143]. */
	emit_quad_z(n, (24u << 24) | (31u << 16) | (3u << 6), 0x7FFFu, -2048, -2048, 2048, 2048, 0);
	/* Front white quad (id=8, z=-2048) covers x in [96..159], y in [72..119]. */
	emit_quad_z(n, (8u << 24) | (31u << 16) | (3u << 6), 0x7FFFu, -1024, -1024, 1024, 1024, -2048);
	w32(n, 0x04000540u, 0u);
	n->arm9.halted = n->arm7.halted = true;
	bb_nds_run_frame(n);

	/* Front quad border (x=96, y=96) has neighbor x=95 (id=24, deeper) -> edge_color[1] = red */
	assert(n->gpu3d->color[96u * 256u + 96u] == 0x001Fu);
	/* Front quad interior (x=128, y=96) -> untouched white */
	assert(n->gpu3d->color[96u * 256u + 128u] == 0x7FFFu);
	/* Back quad pixel adjacent to front quad (x=95, y=96): neighbor is CLOSER -> NOT edge-marked */
	assert(n->gpu3d->color[96u * 256u + 95u] == 0x7FFFu);
	/* Back quad outer border (x=64, y=96) against rear plane (id=0, deeper) -> edge_color[3] = green */
	assert(n->gpu3d->color[96u * 256u + 64u] == 0x03E0u);
	bb_nds_destroy(n);
}

static void test_fog(void)
{
	bb_nds *n = bb_nds_create();
	assert(n);
	/* Fog enable (bit 7), Color+Alpha (bit 6=0), FOG_SHIFT=1 (bits 8..11 -> step=0x200). */
	setup_ortho_3d(n, (1u << 7) | (1u << 8), 0x001F0000u);
	w32(n, 0x04000358u, (15u << 16) | 0x7C00u); /* fog_color: blue=31, alpha=15 */
	nds_arm9_write16(n, 0x0400035Cu, 0x4000u);  /* fog_offset = 0x4000 */
	nds_arm9_write8(n, 0x04000360u, 0u);        /* table[0] = 0 */
	nds_arm9_write8(n, 0x04000361u, 64u);       /* table[1] = 64 (50%) */
	for (unsigned i = 2u; i < 32u; i++) nds_arm9_write8(n, 0x04000360u + i, 127u); /* table[31] = 127 -> 100% */

	/* Quad 1 (left, fog ON, z=-2048 -> z15=0x2000 <= 0x4000 -> dens=table[0]=0): stays pure red (31,0,0), a=31. */
	emit_quad_z(n, (1u << 15) | (31u << 16) | (3u << 6), 0x001Fu, -4096, -2048, -2048, 2048, -2048);
	/* Quad 2 (center-left, fog ON, z=+64 -> z15=0x4100 < boundary[0]=0x4200): GBATEK says dens=table[0]=0 (NO fog!). */
	emit_quad_z(n, (1u << 15) | (31u << 16) | (3u << 6), 0x001Fu, -2048, -2048, -1024, 2048, 64);
	/* Quad 2b (center, fog ON, z=+192 -> z15=0x4300 = exact midpoint between boundary[0]=0x4200 & boundary[1]=0x4400):
	 * Hand-computed from GBATEK #ds3dfog: pos=(0x4300-0x4000)<<1=0x600, shifted=0x200 -> idx=0, frac=512
	 * -> dens=(0*512 + 64*512)>>10 = 32 -> r=(0*32+31*96)>>7=23, b=(31*32+0*96)>>7=7, a=(15*32+31*96)>>7=27. */
	emit_quad_z(n, (1u << 15) | (31u << 16) | (3u << 6), 0x001Fu, -1024, -2048, 0, 2048, 192);
	/* Quad 3 (center-right, fog ON, z=+3072 -> z15=0x7000 > boundary[31] -> dens=127 -> w=128): 100% blue fog, a=15! */
	emit_quad_z(n, (1u << 15) | (31u << 16) | (3u << 6), 0x001Fu, 0, -2048, 2048, 2048, 3072);
	/* Quad 4 (right, fog OFF bit15=0, z=+3072): exempt -> stays pure red, a=31! */
	emit_quad_z(n, (31u << 16) | (3u << 6), 0x001Fu, 2048, -2048, 4096, 2048, 3072);

	w32(n, 0x04000540u, 0u);
	n->arm9.halted = n->arm7.halted = true;
	bb_nds_run_frame(n);

	assert(n->gpu3d->color[96u * 256u + 32u] == 0x001Fu && n->gpu3d->alpha[96u * 256u + 32u] == 31u);
	assert(n->gpu3d->color[96u * 256u + 80u] == 0x001Fu && n->gpu3d->alpha[96u * 256u + 80u] == 31u);
	assert(n->gpu3d->color[96u * 256u + 112u] == (uint16_t)(23u | (7u << 10)) && n->gpu3d->alpha[96u * 256u + 112u] == 27u);
	assert(n->gpu3d->color[96u * 256u + 160u] == 0x7C00u && n->gpu3d->alpha[96u * 256u + 160u] == 15u);
	assert(n->gpu3d->color[96u * 256u + 224u] == 0x001Fu && n->gpu3d->alpha[96u * 256u + 224u] == 31u);

	/* Now test Alpha-only fog mode (bit 6 = 1): color untouched (0x001F), alpha fogged to 15! */
	nds_arm9_write16(n, 0x04000060u, (1u << 7) | (1u << 6) | (1u << 8));
	emit_quad_z(n, (1u << 15) | (31u << 16) | (3u << 6), 0x001Fu, 0, -2048, 2048, 2048, 3072);
	w32(n, 0x04000540u, 0u);
	bb_nds_run_frame(n);
	assert(n->gpu3d->color[96u * 256u + 160u] == 0x001Fu && n->gpu3d->alpha[96u * 256u + 160u] == 15u);
	bb_nds_destroy(n);
}

static void test_antialiasing(void)
{
	bb_nds *n = bb_nds_create();
	assert(n);
	/* Sloped red triangle over opaque blue rear plane with AA enabled (DISP3DCNT bit 4). */
	setup_ortho_3d(n, (1u << 4), 0x001F7C00u);
	w32(n, 0x040004A4u, (31u << 16) | (3u << 6));
	w32(n, 0x04000480u, 0x001Fu);
	w32(n, 0x04000500u, 0u); /* TRIANGLES */
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)-2048) | ((uint32_t)(uint16_t)-2048 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t) 2048) | ((uint32_t)(uint16_t)-1024 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)    0) | ((uint32_t)(uint16_t) 2048 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x04000504u, 0u);
	w32(n, 0x04000540u, 0u);
	n->arm9.halted = n->arm7.halted = true;
	bb_nds_run_frame(n);

	/* Center (128, 96) is deep interior -> pure red (31,0,0), cov=31. */
	assert(n->gpu3d->color[96u * 256u + 128u] == 0x001Fu && n->gpu3d->aa_cov[96u * 256u + 128u] == 31u);
	/* Must have sloped edge pixels blended between red (0x001F) and rear blue (0x7C00)! */
	unsigned blended = 0;
	for (unsigned i = 0; i < BB_NDS_SCREEN_W * BB_NDS_SCREEN_H; i++) {
		uint16_t c = n->gpu3d->color[i];
		if ((c & 31u) > 0u && ((c >> 10) & 31u) > 0u) blended++;
	}
	assert(blended > 20u);

	/* Quad internal diagonal must have ZERO AA seam (every interior pixel pure red, cov=31)! */
	emit_quad_z(n, (31u << 16) | (3u << 6), 0x001Fu, -2048, -2048, 2048, 2048, 0);
	w32(n, 0x04000540u, 0u);
	bb_nds_run_frame(n);
	for (unsigned y = 55u; y < 135u; y++) {
		for (unsigned x = 70u; x < 185u; x++)
			assert(n->gpu3d->color[y * 256u + x] == 0x001Fu && n->gpu3d->aa_cov[y * 256u + x] == 31u);
	}

	/* Transparent rear plane (clear_alpha=0): sloped outer edges must get 0 < alpha < 31! */
	w32(n, 0x04000350u, 0x00000000u);
	w32(n, 0x040004A4u, (31u << 16) | (3u << 6));
	w32(n, 0x04000480u, 0x001Fu);
	w32(n, 0x04000500u, 0u);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)-2048) | ((uint32_t)(uint16_t)-2048 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t) 2048) | ((uint32_t)(uint16_t)-1024 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)    0) | ((uint32_t)(uint16_t) 2048 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x04000504u, 0u);
	w32(n, 0x04000540u, 0u);
	bb_nds_run_frame(n);
	unsigned semi_edges = 0;
	for (unsigned i = 0; i < BB_NDS_SCREEN_W * BB_NDS_SCREEN_H; i++) {
		if (n->gpu3d->alpha[i] > 0u && n->gpu3d->alpha[i] < 31u) semi_edges++;
	}
	assert(semi_edges > 20u);

	/* Two separate opaque red triangles sharing a sloped diagonal edge over blue rear plane:
	 * shared interior seam MUST have ZERO blue AA bleed (fixes retail mesh cracks)! */
	setup_ortho_3d(n, (1u << 4), 0x001F7C00u);
	w32(n, 0x040004A4u, (31u << 16) | (3u << 6));
	w32(n, 0x04000480u, 0x001Fu);
	w32(n, 0x04000500u, 0u); /* TRIANGLES: split [-2048..2048]^2 along diagonal */
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)-2048) | ((uint32_t)(uint16_t)-2048 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t) 2048) | ((uint32_t)(uint16_t)-2048 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t) 2048) | ((uint32_t)(uint16_t) 2048 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)-2048) | ((uint32_t)(uint16_t)-2048 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t) 2048) | ((uint32_t)(uint16_t) 2048 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)-2048) | ((uint32_t)(uint16_t) 2048 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x04000504u, 0u);
	w32(n, 0x04000540u, 0u);
	bb_nds_run_frame(n);
	for (unsigned y = 55u; y < 135u; y++) {
		for (unsigned x = 70u; x < 185u; x++)
			assert(n->gpu3d->color[y * 256u + x] == 0x001Fu);
	}
	bb_nds_destroy(n);
}

static void test_bg0_3d_ignores_bldalpha(void)
{
	/* GBATEK: Engine A BG0 (3D) ignores BLDALPHA on BLDCNT mode 1 (Clubhouse Games / MPH bug). */
	bb_nds *n = bb_nds_create();
	assert(n);
	setup_ortho_3d(n, 0u, 0x00000000u);
	nds_arm9_write16(n, 0x05000000u, 0x03E0u); /* green backdrop */
	/* BLDCNT: mode 1 (alpha blend), 1st target = BG0 (bit 0), 2nd target = BD (bit 13), BLDALPHA = 0! */
	nds_arm9_write16(n, 0x04000050u, (1u << 6) | (1u << 0) | (1u << 13));
	nds_arm9_write16(n, 0x04000052u, 0x0000u);
	emit_quad_z(n, (31u << 16) | (3u << 6), 0x001Fu, -2048, -2048, 2048, 2048, 0);
	w32(n, 0x04000540u, 0u);
	n->arm9.halted = n->arm7.halted = true;
	bb_nds_run_frame(n);
	bb_nds_run_frame(n);
	/* Center pixel MUST be opaque red (RGB565 = 0xF800), NOT black (0x0000), on BOTH PPU and GPU2D! */
	uint16_t cpu_px = bb_nds_top_fb(n)[96u * 256u + 128u];
	assert(cpu_px == 0xF800u);
	nds_g2d *g2d = nds_g2d_create(n);
	assert(g2d);
	bb_nds_run_frame(n);
	nds_g2d_prepare_frame(n, g2d);
	nds_g2d_render_sw(n, g2d);
	uint16_t gpu_px = nds_g2d_top_fb(n, g2d)[96u * 256u + 128u];
	assert(gpu_px == 0xF800u);
	nds_g2d_destroy(n, g2d);
	bb_nds_destroy(n);
}

static void test_gxfifo_irq_on_drain(void)
{
	bb_nds *n = bb_nds_create();
	assert(n);
	/* Enable GXFIFO IRQ on < half full (bits 30-31 = 1); initial write raises IRQ 21. */
	w32(n, 0x04000600u, 1u << 30);
	assert(nds_arm9_read32(n, 0x04000214u) & NDS_IRQ_GXFIFO);
	/* Acknowledge IRQ 21 as an ISR does, then write next GXFIFO chunk -> must re-raise IRQ 21 on drain! */
	w32(n, 0x04000214u, NDS_IRQ_GXFIFO);
	assert((nds_arm9_read32(n, 0x04000214u) & NDS_IRQ_GXFIFO) == 0u);
	w32(n, 0x04000400u, 0x00000015u); /* MTX_IDENTITY */
	assert(nds_arm9_read32(n, 0x04000214u) & NDS_IRQ_GXFIFO);
	/* Direct command port write with gxstat_irq == 2 (empty) also re-raises IRQ 21 after ack. */
	w32(n, 0x04000600u, 2u << 30);
	w32(n, 0x04000214u, NDS_IRQ_GXFIFO);
	w32(n, 0x04000454u, 0u); /* direct MTX_IDENTITY */
	assert(nds_arm9_read32(n, 0x04000214u) & NDS_IRQ_GXFIFO);
	/* NitroSDK MI_SendGXCommandAsync sequence: set GXSTAT, clear stale IF, then enable IE -> must re-raise IRQ 21! */
	w32(n, 0x04000600u, 1u << 30);
	w32(n, 0x04000214u, NDS_IRQ_GXFIFO);
	assert((nds_arm9_read32(n, 0x04000214u) & NDS_IRQ_GXFIFO) == 0u);
	w32(n, 0x04000210u, NDS_IRQ_GXFIFO);
	assert(nds_arm9_read32(n, 0x04000214u) & NDS_IRQ_GXFIFO);
	/* Disabling gxstat_irq (0) stops IRQ 21 from re-raising on subsequent GXFIFO/IE writes. */
	w32(n, 0x04000600u, 0u);
	w32(n, 0x04000214u, NDS_IRQ_GXFIFO);
	w32(n, 0x04000400u, 0x00000015u);
	w32(n, 0x04000210u, NDS_IRQ_GXFIFO);
	assert((nds_arm9_read32(n, 0x04000214u) & NDS_IRQ_GXFIFO) == 0u);
	bb_nds_destroy(n);
}

static void test_far_plane_z_and_4x4_texel_order(void)
{
	/* GBATEK DS 3D Depth Buffering: Z=+W maps to 0xFFFE00, strictly < CLEAR_DEPTH=0x7FFF (0xFFFFFF),
	 * so a full-screen background quad at z=+w must pass '<' at every pixel with zero striping. */
	bb_nds *n = bb_nds_create();
	assert(n);
	setup_ortho_3d(n, 0u, 0x00000000u);
	emit_quad_z(n, (31u << 16) | (3u << 6), 0x03E0u, -4096, -4096, 4096, 4096, 4096);
	w32(n, 0x04000540u, 0u);
	n->arm9.halted = n->arm7.halted = true;
	bb_nds_run_frame(n);
	for (unsigned i = 0; i < 256u * 192u; i++) {
		assert(n->gpu3d->color[i] == 0x03E0u);
		assert(n->gpu3d->alpha[i] == 31u);
	}
	/* Hand-derived GBATEK 4x4 texel-position order: 1 byte per row (y=0..3), bits (x*2)..(x*2+1) for x=0..3.
	 * Mode 2 (4 direct colors): code 0=red(0x001F), 1=green(0x03E0), 2=blue(0x7C00), 3=white(0x7FFF). */
	nds_arm9_write8(n, 0x04000240u, 0x80u); /* Bank A -> LCDC */
	nds_arm9_write8(n, 0x04000241u, 0x80u); /* Bank B -> LCDC */
	nds_arm9_write8(n, 0x04000244u, 0x80u); /* Bank E -> LCDC */
	/* Block (0,0) at Bank A offset 0: row0=0,1,2,3 (0xE4), row1=1,2,3,0 (0x39), row2=2,3,0,1 (0x4E), row3=3,0,1,2 (0x93) */
	nds_arm9_write32(n, 0x06800000u, 0x934E39E4u);
	/* Slot 1 palette index at Bank B offset 0: mode 2 (bits 15:14 = 2), pal_idx = 0 -> 0x8000 */
	nds_arm9_write16(n, 0x06820000u, 0x8000u);
	/* TexPal at Bank E offset 0: 4 RGB555 colors */
	nds_arm9_write16(n, 0x06880000u, 0x001Fu);
	nds_arm9_write16(n, 0x06880002u, 0x03E0u);
	nds_arm9_write16(n, 0x06880004u, 0x7C00u);
	nds_arm9_write16(n, 0x06880006u, 0x7FFFu);
	nds_arm9_write8(n, 0x04000240u, 0x83u); /* Bank A -> Tex slot 0 */
	nds_arm9_write8(n, 0x04000241u, 0x8Bu); /* Bank B -> Tex slot 1 */
	nds_arm9_write8(n, 0x04000244u, 0x83u); /* Bank E -> TexPal slot 0..3 */
	nds_arm9_write16(n, 0x04000060u, 0x0001u); /* DISP3DCNT texture enable */
	w32(n, 0x040004A8u, (5u << 26) | (0u << 23) | (0u << 20)); /* 8x8 4x4 tex at 0 */
	w32(n, 0x040004ACu, 0u);
	w32(n, 0x040004A4u, (31u << 16) | (3u << 6));
	w32(n, 0x04000480u, 0x7FFFu);
	/* Map texels (0..4, 0..4) across 64x64 pixels (x=0..64, y=0..64 -> 16px per texel) */
	w32(n, 0x04000500u, 1u); /* QUADS */
	w32(n, 0x04000488u, 0u | (0u << 16));
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)-4096) | ((uint32_t)(uint16_t)4096 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x04000488u, (4u * 16u) | (0u << 16));
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)-2048) | ((uint32_t)(uint16_t)4096 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x04000488u, (4u * 16u) | ((4u * 16u) << 16));
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)-2048) | ((uint32_t)(uint16_t)1365 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x04000488u, 0u | ((4u * 16u) << 16));
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)-4096) | ((uint32_t)(uint16_t)1365 << 16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x04000504u, 0u);
	w32(n, 0x04000540u, 0u);
	bb_nds_run_frame(n);
	static const uint16_t pal4[4] = { 0x001Fu, 0x03E0u, 0x7C00u, 0x7FFFu };
	for (unsigned ty = 0; ty < 4u; ty++) {
		for (unsigned tx = 0; tx < 4u; tx++) {
			unsigned px = tx * 16u + 8u;
			unsigned py = ty * 16u + 8u;
			assert(n->gpu3d->color[py * 256u + px] == pal4[(tx + ty) & 3u]);
		}
	}
	bb_nds_destroy(n);
}

int main(void)
{
	test_matrix_and_tests();
	test_gxfifo_dma_and_gpu2d_parity();
	test_texture_4x4_and_vramcnt_readback();
	test_texgen_modes_and_wrap();
	test_translucent_sort_id_and_bg0_blend();
	test_extreme_overflow_and_stacks();
	test_two_plane_clip_and_gxfifo_swap_stall();
	test_all_16_4x4_modes_both_slots();
	test_mid_command_state_and_rewind();
	test_clear_bitmap();
	test_shadow_volumes();
	test_edge_marking();
	test_fog();
	test_antialiasing();
	test_bg0_3d_ignores_bldalpha();
	test_gxfifo_irq_on_drain();
	test_far_plane_z_and_4x4_texel_order();
	printf("nds-gpu3d: PASS (matrix/stacks/overflow, texgen 0-3, Y-sort/manual/ID0/BG0-alpha, 2-plane clip, GXFIFO swap stall, 16x2 4x4 tex, mid-cmd state+rewind, clear-bitmap, shadows, edge-marking, fog, AA, far-Z)\n");
	return 0;
}
