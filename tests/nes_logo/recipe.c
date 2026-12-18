/* Synthetic title art and recipe validation. SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "spine_recipe.h"

static void assert_order(const uint32_t *panel)
{
	int red_n = 0, green_n = 0, red_y = 0, green_y = 0;
	for (int y = 0; y < BB_SPINE_LENGTH; y++) for (int x = 0; x < BB_SPINE_WIDTH; x++) {
		uint32_t p = panel[y * BB_SPINE_WIDTH + x];
		if (!(p & 255)) continue;
		/* Normalized target [0, .125] to [1, .875]. */
		assert(y >= 14 && y < 98);
		if ((p >> 24) > ((p >> 16) & 255)) { red_n++; red_y += y; }
		else { green_n++; green_y += y; }
	}
	assert(red_n && green_n && red_y * green_n < green_y * red_n);
}

int main(int argc, char **argv)
{
	assert(argc == 2);
	char path[128];
	const char *rom = "sdmc:/roms/nes/Example (USA) (Rev 1).nes";
	assert(bb_spine_user_path(path, sizeof(path), rom, false));
	assert(!strcmp(path, "sdmc:/roms/nes/Example (USA) (Rev 1).png"));
	assert(bb_spine_user_path(path, sizeof(path), rom, true));
	assert(!strcmp(path, "sdmc:/roms/nes/covers/Example (USA) (Rev 1).png"));
	assert(!bb_spine_user_path(path, 8, rom, false));
	assert(!bb_spine_user_path(path, sizeof(path), "sdmc:/roms/nes/", false));
	const char *key = "nes/Demo (USA)";
	const bb_spine_rect full = {0, 0, 65535, 65535};
	uint32_t cover[80 * 48] = {0}, panel[BB_SPINE_WIDTH * BB_SPINE_LENGTH];
	for (int y = 16; y < 32; y++) for (int x = 6; x < 74; x++)
		cover[y * 80 + x] = x < 40 ? 0xf03010ffu : 0x12f010ffu;
	uint32_t fingerprint = bb_spine_cover_fingerprint(cover, 80, 48);

	FILE *f = fopen(argv[1], "wb");
	assert(f);
	fprintf(f, "BBS1\n%s\t%08x 1 0 0 65535 65535 0 8192 65535 49151 90 15 0\n", key, (unsigned)fingerprint);
	assert(fclose(f) == 0);
	bb_spine_recipe r;
	assert(!bb_spine_recipe_read(argv[1], "nes/Demo (Japan)", &r));
	assert(bb_spine_recipe_read(argv[1], key, &r));
	assert(r.fingerprint == fingerprint);
	assert(bb_spine_recipe_render(&r, cover, 80, 48, panel));
	assert_order(panel);

	/* A second cut uses its own source, angle and destination. */
	r.count = 2;
	r.cut[0] = (bb_spine_cut){ {0, 0, 32768, 65535}, {0, 8192, 65535, 22000}, 90, 0, 0 };
	r.cut[1] = (bb_spine_cut){ {32768, 0, 32767, 65535}, {0, 35000, 65535, 22000}, 91, 0, 0 };
	assert(bb_spine_recipe_render(&r, cover, 80, 48, panel));
	assert_order(panel);
	r.cut[1].stretch = 16;
	assert(!bb_spine_recipe_render(&r, cover, 80, 48, panel));
	r.cut[1].stretch = 0;
	cover[0]++;
	assert(!bb_spine_recipe_render(&r, cover, 80, 48, panel));

	bb_spine_cut cut = { full, full, 90, 0, BB_SPINE_WARM_INK };
	assert(bb_spine_straighten(&cut, cover, 80, 48) == 0);
	memset(cover, 0, sizeof(cover));
	for (int x = 5; x < 75; x++) for (int y = 18 - x / 5; y < 24 - x / 5; y++)
		cover[y * 80 + x] = 0xff411affu;
	int correction = bb_spine_straighten(&cut, cover, 80, 48);
	assert(correction >= 10 && correction <= 12);

	f = fopen(argv[1], "wb");
	assert(f);
	fprintf(f, "BBS1\n%s\t000000ff 1 0 0 65535 65535 65535 0 1 65535 360 15 0\n", key);
	assert(fclose(f) == 0);
	assert(!bb_spine_recipe_read(argv[1], key, &r));
	puts("nes spine recipes: PASS");
}
