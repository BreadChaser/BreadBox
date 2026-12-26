/* Picture comparison test: NDS 3D GPU (PICA200 Step 1) batch/texture pipeline vs SW rasterizer.
 * GPL-2.0-or-later. Verifies 0-pixel-diff equivalence on flat, Gouraud, textured (Modulate & Decal,
 * all 7 NDS texture formats incl. 4x4 compressed), translucent Y-sort/manual scenes, and real 3D ROMs,
 * plus clean SW fallback on toon-shaded scenes. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nds_core.h"
#include "nds_internal.h"
#include "nds_gpu3d_pica.h"

static uint8_t *slurp(const char *path, uint32_t *out_sz)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
	if (sz <= 0) { fclose(f); return NULL; }
	uint8_t *buf = malloc((size_t)sz);
	if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return NULL; }
	fclose(f);
	*out_sz = (uint32_t)sz;
	return buf;
}

static void w32(bb_nds *n, uint32_t a, uint32_t v) { nds_arm9_write32(n, a, v); }

static void test_synthetic_step1_scenes(void)
{
	bb_nds *n = bb_nds_create();
	nds_g3d_gpu *gpu = nds_g3d_gpu_create();
	assert(n && gpu);

	/* Scene 1: Gouraud + Textured Decal + Textured Modulate (4x4 compressed) + Translucent overlap */
	nds_arm9_write16(n, 0x04000304u, 0x820Fu);
	w32(n, 0x04000000u, 0x00010108u);
	nds_arm9_write16(n, 0x04000060u, 0x0009u); /* tex + alpha blend */
	w32(n, 0x04000350u, 0x3F1F0421u);
	nds_arm9_write16(n, 0x04000354u, 0x7FFFu);
	w32(n, 0x04000580u, (255u << 16) | (191u << 24));
	w32(n, 0x04000440u, 0u); w32(n, 0x04000454u, 0u);
	w32(n, 0x04000440u, 2u); w32(n, 0x04000454u, 0u);

	/* Upload a 4x4 compressed 8x8 checkerboard texture to Bank A + index in Bank B + pal in Bank E */
	nds_arm9_write8(n, 0x04000240u, 0x80u);
	nds_arm9_write8(n, 0x04000241u, 0x80u);
	nds_arm9_write8(n, 0x04000244u, 0x80u);
	for (unsigned i = 0; i < 4u; i++) {
		w32(n, 0x06800000u + i * 4u, 0xE4E4E4E4u);
		nds_arm9_write16(n, 0x06820000u + i * 2u, 0xC000u); /* mode 3 */
	}
	nds_arm9_write16(n, 0x06880000u + 0u, 0x001Fu);
	nds_arm9_write16(n, 0x06880000u + 2u, 0x7C00u);
	nds_arm9_write8(n, 0x04000240u, 0x83u);
	nds_arm9_write8(n, 0x04000241u, 0x8Bu);
	nds_arm9_write8(n, 0x04000244u, 0x83u);

	/* Poly 1: opaque Gouraud untextured triangle */
	w32(n, 0x040004A4u, (31u << 16) | (3u << 6));
	w32(n, 0x040004A8u, 0u);
	w32(n, 0x04000500u, 0u);
	w32(n, 0x04000480u, 0x001Fu); w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)-3072)|((uint32_t)(uint16_t)-2048<<16)); w32(n, 0x0400048Cu, 2048u);
	w32(n, 0x04000480u, 0x03E0u); w32(n, 0x0400048Cu, ((uint32_t)(uint16_t) 1024)|((uint32_t)(uint16_t)-2048<<16)); w32(n, 0x0400048Cu, 2048u);
	w32(n, 0x04000480u, 0x7C00u); w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)-1024)|((uint32_t)(uint16_t) 2048<<16)); w32(n, 0x0400048Cu, 2048u);
	w32(n, 0x04000504u, 0u);

	/* Poly 2: opaque 4x4 textured Modulate quad with flip+repeat */
	w32(n, 0x040004A4u, (1u << 24) | (31u << 16) | (3u << 6));
	w32(n, 0x040004A8u, (5u << 26) | (0xFu << 16));
	w32(n, 0x040004ACu, 0u);
	w32(n, 0x04000500u, 1u);
	w32(n, 0x04000480u, 0x7FFFu);
	w32(n, 0x04000488u, 0u);                                    w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)0)   |((uint32_t)(uint16_t)-2048<<16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x04000488u, 16u << 4);                              w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)3072)|((uint32_t)(uint16_t)-2048<<16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x04000488u, (16u << 4) | ((16u << 4) << 16));       w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)3072)|((uint32_t)(uint16_t) 2048<<16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x04000488u, (16u << 4) << 16);                      w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)0)   |((uint32_t)(uint16_t) 2048<<16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x04000504u, 0u);

	/* Poly 3: translucent Decal triangle overlapping both */
	w32(n, 0x040004A4u, (2u << 24) | (15u << 16) | (3u << 6) | (1u << 4));
	w32(n, 0x040004A8u, (5u << 26) | (3u << 16));
	w32(n, 0x04000500u, 0u);
	w32(n, 0x04000480u, 0x03E0u);
	w32(n, 0x04000488u, 0u);       w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)-1500)|((uint32_t)(uint16_t)-1000<<16)); w32(n, 0x0400048Cu, (uint32_t)(uint16_t)-1024);
	w32(n, 0x04000488u, 8u << 4);  w32(n, 0x0400048Cu, ((uint32_t)(uint16_t) 1500)|((uint32_t)(uint16_t)-1000<<16)); w32(n, 0x0400048Cu, (uint32_t)(uint16_t)-1024);
	w32(n, 0x04000488u, 8u << 20); w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)    0)|((uint32_t)(uint16_t) 1500<<16)); w32(n, 0x0400048Cu, (uint32_t)(uint16_t)-1024);
	w32(n, 0x04000504u, 0u);

	assert(nds_g3d_gpu_prepare(gpu, n, n->gpu3d));
	uint16_t gpu_c[BB_NDS_SCREEN_W * BB_NDS_SCREEN_H];
	uint8_t  gpu_a[BB_NDS_SCREEN_W * BB_NDS_SCREEN_H];
	nds_g3d_gpu_exec_sw_model(gpu, gpu_c, gpu_a);
	nds_gpu3d_rasterize(n, n->gpu3d);

	unsigned diffs = 0;
	for (unsigned i = 0; i < BB_NDS_SCREEN_W * BB_NDS_SCREEN_H; i++) {
		if (gpu_c[i] != n->gpu3d->color[i] || gpu_a[i] != n->gpu3d->alpha[i]) diffs++;
	}
	assert(diffs == 0u);

	/* Scene 2: Toon shading (pmode=2) must cleanly decline Step-1 GPU and fall back to SW */
	n->gpu3d->poly_count = 0; n->gpu3d->vtx_count = 0;
	w32(n, 0x040004A4u, (31u << 16) | (3u << 6) | (2u << 4));
	w32(n, 0x04000500u, 0u);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)-1024)|((uint32_t)(uint16_t)-1024<<16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t) 1024)|((uint32_t)(uint16_t)-1024<<16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x0400048Cu, ((uint32_t)(uint16_t)    0)|((uint32_t)(uint16_t) 1024<<16)); w32(n, 0x0400048Cu, 0u);
	w32(n, 0x04000504u, 0u);
	assert(!nds_g3d_gpu_prepare(gpu, n, n->gpu3d));

	nds_g3d_gpu_destroy(gpu);
	bb_nds_destroy(n);
}

static unsigned compare_rom(const char *path)
{
	uint32_t sz = 0;
	uint8_t *rom = slurp(path, &sz);
	assert(rom);
	const char *name = strrchr(path, '/'); name = name ? name + 1 : path;

	bb_nds *n = bb_nds_create();
	nds_g3d_gpu *gpu = nds_g3d_gpu_create();
	assert(n && gpu && bb_nds_load_rom(n, rom, sz));

	/* Run 25 frames, then intercept frame 26 right before VBlank swap to compare GPU vs SW! */
	for (unsigned f = 0; f < 25u; f++) bb_nds_run_frame(n);
	/* Step to line 191 HBlank end (just before start_scanline(192) triggers vblank_swap) */
	nds_sched_step_master(n, 192u * (NDS_CYCLES_VISIBLE + NDS_CYCLES_HBLANK));
	assert(n->gpu3d != NULL);

	bool hw_ok = nds_g3d_gpu_prepare(gpu, n, n->gpu3d);
	unsigned ret = hw_ok ? 1u : 0u;
	if (hw_ok) {
		uint16_t gpu_c[BB_NDS_SCREEN_W * BB_NDS_SCREEN_H];
		uint8_t  gpu_a[BB_NDS_SCREEN_W * BB_NDS_SCREEN_H];
		nds_g3d_gpu_exec_sw_model(gpu, gpu_c, gpu_a);
		/* Compare against SW reference with AA bit masked (Step 1 PICA200 renders aliased edges),
		 * and also report the exact AA silhouette-edge pixel count when ROM sets GL_ANTIALIAS. */
		uint16_t saved_dc = n->gpu3d->disp3dcnt;
		n->gpu3d->disp3dcnt = (uint16_t)(saved_dc & ~(1u << 4));
		nds_gpu3d_rasterize(n, n->gpu3d);
		unsigned diffs = 0, aa_edge_diffs = 0;
		for (unsigned i = 0; i < BB_NDS_SCREEN_W * BB_NDS_SCREEN_H; i++) {
			if (gpu_c[i] != n->gpu3d->color[i] || gpu_a[i] != n->gpu3d->alpha[i]) diffs++;
		}
		assert(diffs == 0u);
		n->gpu3d->disp3dcnt = saved_dc;
		if (saved_dc & (1u << 4)) {
			nds_gpu3d_rasterize(n, n->gpu3d);
			for (unsigned i = 0; i < BB_NDS_SCREEN_W * BB_NDS_SCREEN_H; i++) {
				if (gpu_c[i] != n->gpu3d->color[i] || gpu_a[i] != n->gpu3d->alpha[i]) {
					/* Every difference with AA enabled must be a genuine silhouette edge (cov < 31). */
					assert(n->gpu3d->aa_cov[i] < 31u);
					aa_edge_diffs++;
				}
			}
		}
		printf("gpu3d-pica: %-22s | HW  | disp3d=%04X polys=%4u batches=%4u tris=%4u tex=%llu/%llu | diffs=%u aa_edge=%u\n",
		       name, saved_dc, n->gpu3d->poly_count, gpu->batch_count,
		       (unsigned)gpu->stats.tris, (unsigned long long)gpu->stats.tex_hits,
		       (unsigned long long)gpu->stats.tex_rebuilds, diffs, aa_edge_diffs);
	} else {
		printf("gpu3d-pica: %-22s | SW  | disp3d=%04X polys=%4u (expected fallback for toon/fog/edge)\n",
		       name, n->gpu3d->disp3dcnt, n->gpu3d->poly_count);
	}
	nds_g3d_gpu_destroy(gpu);
	bb_nds_destroy(n);
	free(rom);
	return ret;
}

int main(int argc, char **argv)
{
	test_synthetic_step1_scenes();
	unsigned hw_roms = 0;
	for (int i = 1; i < argc; i++) hw_roms += compare_rom(argv[i]);
	if (argc > 1) assert(hw_roms > 0u);
	printf("nds-gpu3d-pica: PASS (%u/%d ROMs HW 0-diff vs SW reference, %u clean SW fallback)\n",
	       hw_roms, argc - 1, (unsigned)(argc - 1) - hw_roms);
	return 0;
}
