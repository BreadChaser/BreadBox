/* Native renderer tests use the same unwindowed Morton tile decode as ARMv6. */
#ifndef __3DS__
#include "../../core/plugins/gpu_pica/pica_decode_tile.h"

static const uint16_t xoff[32] = {
	0, 1, 4, 5, 16, 17, 20, 21, 64, 65, 68, 69, 80, 81, 84, 85,
	128, 129, 132, 133, 144, 145, 148, 149, 192, 193, 196, 197, 208, 209, 212, 213
};
static const uint8_t yoff_desc[8] = { 42, 40, 34, 32, 10, 8, 2, 0 };

void ps1_decode_4bit_tile(const uint16_t *src, uint32_t *band_dst,
	const uint32_t *pal, int band_step_bytes)
{
	int band_step = band_step_bytes / 4;
	for (int band = 0; band < 4; ++band) {
		for (int row = 0; row < 8; ++row) {
			uint32_t *d = band_dst + yoff_desc[row];
			for (int x = 0; x < 8; ++x) {
				uint32_t w = src[x];
				uint32_t *dd = d + xoff[x * 4];
				dd[0] = pal[w & 15];
				dd[1] = pal[(w >> 4) & 15];
				dd[4] = pal[(w >> 8) & 15];
				dd[5] = pal[w >> 12];
			}
			src += 1024;
		}
		band_dst -= band_step;
	}
}

void ps1_decode_8bit_tile(const uint16_t *src, uint32_t *band_dst,
	const uint32_t *pal, int band_step_bytes)
{
	int band_step = band_step_bytes / 4;
	for (int band = 0; band < 4; ++band) {
		for (int row = 0; row < 8; ++row) {
			uint32_t *d = band_dst + yoff_desc[row];
			for (int x = 0; x < 16; ++x) {
				uint32_t w = src[x];
				uint32_t *dd = d + xoff[x * 2];
				dd[0] = pal[w & 255];
				dd[1] = pal[w >> 8];
			}
			src += 1024;
		}
		band_dst -= band_step;
	}
}
#endif
