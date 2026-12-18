#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../../core/plugins/gpu_pica/pica_decode_tile.h"

static const uint16_t xoff[32] = {
	0, 1, 4, 5, 16, 17, 20, 21, 64, 65, 68, 69, 80, 81, 84, 85,
	128, 129, 132, 133, 144, 145, 148, 149, 192, 193, 196, 197, 208, 209, 212, 213
};
static const uint8_t yoff[8] = { 0, 2, 8, 10, 32, 34, 40, 42 };

static uint16_t vram[512 * 1024];
static uint32_t ref_atlas[1024 * 1024];
static uint32_t got_atlas[1024 * 1024];

static void ref_4bit(int px, int py, int tu, int ry, int au, int ay, const uint32_t *pal)
{
	const int aw = 1024, ah = 1024;
	for (int y = 0; y < 32; ++y) {
		int ty = ah - 1 - (ay + y);
		uint32_t *d = ref_atlas + ((ty >> 3) * (aw >> 3) + (au >> 3)) * 64 + yoff[ty & 7];
		const uint16_t *s = vram + ((py + ry + y) & 511) * 1024 + ((px + tu / 4) & 1023);
		for (int x = 0; x < 8; ++x) {
			uint32_t w = s[x];
			uint32_t *dd = d + xoff[x * 4];
			dd[0] = pal[w & 15];
			dd[1] = pal[(w >> 4) & 15];
			dd[4] = pal[(w >> 8) & 15];
			dd[5] = pal[w >> 12];
		}
	}
}

static void ref_8bit(int px, int py, int tu, int ry, int au, int ay, const uint32_t *pal)
{
	const int aw = 1024, ah = 1024;
	for (int y = 0; y < 32; ++y) {
		int ty = ah - 1 - (ay + y);
		uint32_t *d = ref_atlas + ((ty >> 3) * (aw >> 3) + (au >> 3)) * 64 + yoff[ty & 7];
		const uint16_t *s = vram + ((py + ry + y) & 511) * 1024 + ((px + tu / 2) & 1023);
		for (int x = 0; x < 16; ++x) {
			uint32_t w = s[x];
			uint32_t *dd = d + xoff[x * 2];
			dd[0] = pal[w & 255];
			dd[1] = pal[w >> 8];
		}
	}
}

int main(void)
{
	uint32_t pal[256];
	uint32_t seed = 0x12345678u;
	for (int i = 0; i < 256; ++i) {
		seed = seed * 1664525u + 1013904223u;
		pal[i] = seed | 0xffu;
	}
	/* Cover every 16-bit packed word 0..65535 plus varied rows. */
	for (uint32_t i = 0; i < 512u * 1024u; ++i)
		vram[i] = (uint16_t)(i < 65536u ? i : (i * 2654435761u >> 16));

	memset(ref_atlas, 0xa5, sizeof(ref_atlas));
	memset(got_atlas, 0xa5, sizeof(got_atlas));

	int cases = 0;
	for (int page = 0; page < 32; ++page) {
		int px = (page & 15) * 64;
		int py = ((page >> 4) & 1) * 256;
		for (int tu = 0; tu <= 224; tu += 32) {
			/* Include 8-row-aligned ry values produced by avoid_drawn_rows. */
			int ry = (((page * 3 + tu / 32) % 29) * 8);
			int au = (cases * 32) & 992;
			int ay = (cases * 7 * 32) & 992;
			uint32_t *band_dst = got_atlas + (((1024 - 1 - ay) >> 3) * 128 + (au >> 3)) * 64;
			ref_4bit(px, py, tu, ry, au, ay, pal);
			ps1_decode_4bit_tile(vram + ((py + ry) & 511) * 1024 + ((px + tu / 4) & 1023),
				band_dst, pal, 1024 * 32);
			assert(memcmp(ref_atlas, got_atlas, sizeof(ref_atlas)) == 0);
			++cases;
		}
	}
	/* Exhaustive 65,536-word sweep in 256 tiles of 256 words each. */
	for (int block = 0; block < 256; ++block) {
		int ry = (block & 7) * 32;
		int px = ((block >> 3) & 15) * 64;
		int py = (block >> 7) * 256;
		int tu = ((block * 32) & 224);
		int au = (block * 32) & 992;
		int ay = ((block >> 5) * 32) & 992;
		uint32_t *band_dst = got_atlas + (((1024 - 1 - ay) >> 3) * 128 + (au >> 3)) * 64;
		ref_4bit(px, py, tu, ry, au, ay, pal);
		ps1_decode_4bit_tile(vram + ((py + ry) & 511) * 1024 + ((px + tu / 4) & 1023),
			band_dst, pal, 1024 * 32);
		assert(memcmp(ref_atlas, got_atlas, sizeof(ref_atlas)) == 0);
		++cases;
	}
	/* 8-bit page/tu/8-row-aligned ry coverage plus exhaustive 65,536-word sweep. */
	for (int page = 0; page < 32; ++page) {
		int px = (page & 15) * 64;
		int py = ((page >> 4) & 1) * 256;
		for (int tu = 0; tu <= 224; tu += 32) {
			int ry = (((page * 5 + tu / 32) % 29) * 8);
			int au = (cases * 32) & 992;
			int ay = (cases * 11 * 32) & 992;
			ref_8bit(px, py, tu, ry, au, ay, pal);
			assert(pica_decode_tile_fast(1, 0u, vram, px, py, tu, ry,
				got_atlas, 1024, 1024, au, ay, pal) == 1);
			assert(memcmp(ref_atlas, got_atlas, sizeof(ref_atlas)) == 0);
			++cases;
		}
	}
	for (int block = 0; block < 128; ++block) {
		int ry = (block & 7) * 32;
		int px = ((block >> 3) & 15) * 64;
		int py = 0;
		int tu = ((block * 32) & 224);
		int au = (block * 32) & 992;
		int ay = ((block >> 4) * 32) & 992;
		uint32_t *band_dst = got_atlas + (((1024 - 1 - ay) >> 3) * 128 + (au >> 3)) * 64;
		ref_8bit(px, py, tu, ry, au, ay, pal);
		ps1_decode_8bit_tile(vram + ((py + ry) & 511) * 1024 + ((px + tu / 2) & 1023),
			band_dst, pal, 1024 * 32);
		assert(memcmp(ref_atlas, got_atlas, sizeof(ref_atlas)) == 0);
		++cases;
	}
	/* Windowed and 15-bit calls must fall back cleanly without touching dst. */
	assert(pica_decode_tile_fast(0, 1u, vram, 0, 0, 0, 0, got_atlas, 1024, 1024, 0, 0, pal) == 0);
	assert(pica_decode_tile_fast(1, 1u, vram, 0, 0, 0, 0, got_atlas, 1024, 1024, 0, 0, pal) == 0);
	assert(pica_decode_tile_fast(2, 0u, vram, 0, 0, 0, 0, got_atlas, 1024, 1024, 0, 0, pal) == 0);
	assert(memcmp(ref_atlas, got_atlas, sizeof(ref_atlas)) == 0);
	printf("pica-decode 4bit+8bit: %d tile cases PASS\n", cases);
	return 0;
}
