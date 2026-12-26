/* End-to-end host test running the compiled M3 homebrew test ROM on bb_nds. GPL-2.0-or-later. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nds_core.h"

static uint32_t hash_fb(const uint16_t *fb)
{
	uint32_t h = 2166136261u;
	for (int i = 0; i < BB_NDS_SCREEN_W * BB_NDS_SCREEN_H; i++)
		h = (h ^ fb[i]) * 16777619u;
	return h;
}

static int count_distinct_colors(const uint16_t *fb)
{
	static uint8_t seen[65536];
	memset(seen, 0, sizeof(seen));
	int n = 0;
	for (int i = 0; i < BB_NDS_SCREEN_W * BB_NDS_SCREEN_H; i++) {
		if (!seen[fb[i]]) { seen[fb[i]] = 1; n++; }
	}
	return n;
}

static void run_once(const uint8_t *rom, uint32_t size, uint32_t *top_h1, uint32_t *bot_h1,
                     uint32_t *top_h2, uint32_t *bot_h2)
{
	bb_nds *nds = bb_nds_create();
	assert(nds && bb_nds_load_rom(nds, rom, size));

	for (int f = 0; f < 6; f++) bb_nds_run_frame(nds);
	/* Verify all 12 M3 self-tests passed on ARM9 and ARM7! */
	uint32_t done = bb_nds_read_main_ram32(nds, 0x200014);
	uint32_t a7p  = bb_nds_read_main_ram32(nds, 0x200000);
	uint32_t a9m  = bb_nds_read_main_ram32(nds, 0x20000C);
	if (done != 0xBEEF0003u || a7p != 1u || a9m != 0xFFFu)
		fprintf(stderr, "M3 ROM fail: done=%08X a7=%08X a9_mask=%03X a7vb=%u a9vb=%u\n",
		        done, a7p, a9m, bb_nds_read_main_ram32(nds, 0x200004), bb_nds_read_main_ram32(nds, 0x200010));
	assert(done == 0xBEEF0003u);
	assert(a7p == 1u);
	assert(a9m == 0xFFFu);
	assert(bb_nds_read_main_ram32(nds, 0x200004) >= 4u);            /* arm7_vblanks */
	assert(bb_nds_read_main_ram32(nds, 0x200010) >= 4u);            /* arm9_vblanks */

	*top_h1 = hash_fb(bb_nds_top_fb(nds));
	*bot_h1 = hash_fb(bb_nds_bottom_fb(nds));
	assert(count_distinct_colors(bb_nds_top_fb(nds)) >= 6);
	assert(count_distinct_colors(bb_nds_bottom_fb(nds)) >= 64);

	/* Press A + X + stylus at (120, 90) and advance 4 more frames. */
	bb_nds_set_input(nds, BB_NDS_BTN_A | BB_NDS_BTN_X, true, 120, 90);
	for (int f = 0; f < 4; f++) bb_nds_run_frame(nds);
	assert((bb_nds_read_main_ram32(nds, 0x20001C) & (BB_NDS_BTN_A | BB_NDS_BTN_X)) == (BB_NDS_BTN_A | BB_NDS_BTN_X));
	uint32_t txy = bb_nds_read_main_ram32(nds, 0x200018);
	assert((txy & (1u << 16)) && (txy & 0xFFu) == 120u && ((txy >> 8) & 0xFFu) == 90u);

	*top_h2 = hash_fb(bb_nds_top_fb(nds));
	*bot_h2 = hash_fb(bb_nds_bottom_fb(nds));
	assert(*top_h1 != *top_h2);   /* moving sprites + HBlank wave advance */
	assert(*bot_h1 != *bot_h2);   /* stylus crosshair appeared on bottom screen */

	bb_nds_destroy(nds);
}

int main(int argc, char **argv)
{
	if (argc != 2) return 2;
	FILE *f = fopen(argv[1], "rb");
	assert(f);
	fseek(f, 0, SEEK_END);
	long sz = ftell(f);
	fseek(f, 0, SEEK_SET);
	assert(sz > 0x200 && sz < 1024 * 1024);
	uint8_t *rom = malloc((size_t)sz);
	assert(rom && fread(rom, 1, (size_t)sz, f) == (size_t)sz);
	fclose(f);

	uint32_t t1a, b1a, t2a, b2a, t1b, b1b, t2b, b2b;
	run_once(rom, (uint32_t)sz, &t1a, &b1a, &t2a, &b2a);
	run_once(rom, (uint32_t)sz, &t1b, &b1b, &t2b, &b2b);
	/* Bit-exact deterministic rendering across runs! */
	assert(t1a == t1b && b1a == b1b && t2a == t2b && b2a == b2b);
	free(rom);
	printf("nds: M3 homebrew ROM PASS (all 12 tests, top=%08X/%08X bot=%08X/%08X)\n", t1a, t2a, b1a, b2a);
	return 0;
}
