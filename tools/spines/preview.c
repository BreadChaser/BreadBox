/* Host side of the private studio: use the app's cover decoder and title raster. */
#include "covers_png.h"
#include "covers_pack.h"
#include "spine_recipe.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
	if (argc < 3) return 2;
	int w, h;
	uint32_t *cover = covers_png_decode(NULL, 0, argv[2], COVER_TEX, &w, &h);
	if (!cover) return 1;
	int result = 2;
	const uint32_t fingerprint = bb_spine_cover_fingerprint(cover, w, h);
	if (argc == 3 && !strcmp(argv[1], "identify")) {
		printf("%08x %d %d\n", (unsigned)fingerprint, w, h);
		result = 0;
	} else if (argc == 5 || argc == 6) {
		bb_spine_recipe recipe;
		const int cut = argc == 6 ? atoi(argv[5]) : -1;
		if (!bb_spine_recipe_read(argv[3], argv[4], &recipe)) goto done;
		if (!strcmp(argv[1], "straighten") && cut >= 0 && cut < recipe.count) {
			printf("%d\n", bb_spine_straighten(&recipe.cut[cut], cover, w, h));
			result = 0;
		} else if (!strcmp(argv[1], "render")) {
			uint32_t panel[BB_SPINE_WIDTH * BB_SPINE_LENGTH];
			if (!bb_spine_recipe_render(&recipe, cover, w, h, panel)) goto done;
			printf("P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n",
			       BB_SPINE_WIDTH, BB_SPINE_LENGTH);
			for (unsigned i = 0; i < sizeof(panel) / sizeof(*panel); i++)
				for (int shift = 24; shift >= 0; shift -= 8) {
					unsigned channel = (panel[i] >> shift) & 255;
					unsigned quantized = shift ? channel >> 4 : (channel + 8) / 17;
					putchar(quantized * 17);
				}
			result = ferror(stdout) ? 1 : 0;
		}
	}
done:
	free(cover);
	return result;
}
