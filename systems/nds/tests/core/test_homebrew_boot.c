/* Permanent conformance test for freely licensed DS homebrew ROMs (devkitPro nds-examples).
 * GPL-2.0-or-later. Verifies every ROM boots cleanly through ARM9+ARM7 CRT0 & IPC handshake,
 * renders non-trivial graphics, matches GPU 2D pixel-for-pixel (0 diffs vs nds_ppu.c),
 * and produces live non-zero stereo PCM on audio demos. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nds_gpu2d.h"

static uint32_t distinct_colors(const uint16_t *fb, unsigned *nz_out)
{
	static uint8_t seen[65536];
	memset(seen, 0, sizeof(seen));
	uint32_t cnt = 0, nz = 0;
	for (unsigned i = 0; i < BB_NDS_SCREEN_W * BB_NDS_SCREEN_H; i++) {
		uint16_t c = fb[i];
		if (c != 0u) nz++;
		if (!seen[c]) { seen[c] = 1; cnt++; }
	}
	if (nz_out) *nz_out = nz;
	return cnt;
}

static void check_one_rom(const char *path, bool expect_audio)
{
	FILE *f = fopen(path, "rb");
	assert(f);
	fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
	assert(sz > 0);
	uint8_t *rom = malloc((size_t)sz);
	assert(rom && fread(rom, 1, (size_t)sz, f) == (size_t)sz);
	fclose(f);

	bb_nds *cpu = bb_nds_create(), *gpu = bb_nds_create();
	assert(cpu && gpu && bb_nds_load_rom(cpu, rom, (uint32_t)sz) && bb_nds_load_rom(gpu, rom, (uint32_t)sz));
	nds_g2d *g = nds_g2d_create(gpu);
	assert(g);

	uint64_t nz_pcm = 0;
	int16_t abuf[1024];
	const unsigned frames = 45u;
	for (unsigned i = 0; i < frames; i++) {
		if (i == 20u) {
			bb_nds_set_input(cpu, BB_NDS_BTN_A, true, 128, 96);
			bb_nds_set_input(gpu, BB_NDS_BTN_A, true, 128, 96);
		} else if (i == 25u) {
			bb_nds_set_input(cpu, 0, false, 0, 0);
			bb_nds_set_input(gpu, 0, false, 0, 0);
		}
		bb_nds_run_frame(cpu);
		bb_nds_run_frame(gpu);
		nds_g2d_prepare_frame(gpu, g);
		nds_g2d_render_sw(gpu, g);

		size_t n;
		while ((n = bb_nds_audio_read(cpu, abuf, 512u)) > 0u) {
			for (size_t k = 0; k < n * 2u; k++)
				if (abuf[k] != 0) nz_pcm++;
		}
		if (i == frames - 1u) {
			assert(memcmp(bb_nds_top_fb(cpu), nds_g2d_top_fb(gpu, g), BB_NDS_SCREEN_W * BB_NDS_SCREEN_H * 2u) == 0);
			assert(memcmp(bb_nds_bottom_fb(cpu), nds_g2d_bottom_fb(gpu, g), BB_NDS_SCREEN_W * BB_NDS_SCREEN_H * 2u) == 0);
		}
	}

	/* Must have cleared calico CRT0 IPC handshake and enabled at least one 2D engine! */
	assert(cpu->arm9.r[15] != 0x01FF801Cu && cpu->arm7.r[15] != 0x0380FE50u);
	assert((cpu->ppu[0].dispcnt != 0u) || (cpu->ppu[1].dispcnt != 0u));
	unsigned t_nz = 0, b_nz = 0;
	uint32_t t_col = distinct_colors(bb_nds_top_fb(cpu), &t_nz);
	uint32_t b_col = distinct_colors(bb_nds_bottom_fb(cpu), &b_nz);
	assert(t_col >= 2u || b_col >= 2u);
	if (expect_audio) assert(nz_pcm > 1000u);

	nds_g2d_destroy(gpu, g);
	bb_nds_destroy(cpu);
	bb_nds_destroy(gpu);
	free(rom);
}

int main(int argc, char **argv)
{
	assert(argc >= 2);
	unsigned checked = 0, audio_ok = 0;
	for (int i = 1; i < argc; i++) {
		bool expect_audio = (strstr(argv[i], "maxmod") != NULL) || (strstr(argv[i], "spu_synth") != NULL);
		check_one_rom(argv[i], expect_audio);
		checked++;
		if (expect_audio) audio_ok++;
	}
	printf("nds-homebrew: PASS (%u/%u freely licensed ROMs booted, 0 GPU 2D pixel diffs, %u live audio PCM)\n",
	       checked, checked, audio_ok);
	return 0;
}
