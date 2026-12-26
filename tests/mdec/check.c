// The movie decoder: the C colour kernel against plain arithmetic, and on ARM
// the assembly (mdec_arm.S: inverse transform, 24-bit colour) against the C
// versions. The decoder is compiled as it is; without HAVE_ARMV6 it takes the
// C versions, as on every other processor.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "arm_features.h"
#ifdef HAVE_ARMV6
#define TEST_ASSEMBLY
#undef HAVE_ARMV6
#endif
#include "../../core/libpcsxcore/mdec.c"

PcsxConfig Config;   // colour, not grey

static uint8_t old_channel(uint32_t y, uint32_t chroma)
{
	uint32_t rounded = (y << 10) + chroma + (1u << 19);
	int level = (int)(rounded >> 20);
	if (level >= 2048)
		level -= 4096;
	level += 128;
	return level < 0 ? 0 : level > 255 ? 255 : level;
}

static void check_quad(int y[10], int cr, int cb)
{
	const int indices[] = { 0, 1, 8, 9 };
	const int targets[] = { 0, 3, 48, 51 };
	const uint32_t chroma[] = { 1434u * cr, -351u * cb - 728u * cr, 1807u * cb };
	uint8_t actual[54], expected[54];
	memset(actual, 0xa5, sizeof(actual));
	memset(expected, 0xa5, sizeof(expected));
	for (int i = 0; i < 4; i++)
		for (int c = 0; c < 3; c++)
			expected[targets[i] + c] = old_channel(y[indices[i]], chroma[c]);
	putquadrgb24(actual, y, cr, cb);
	assert(!memcmp(actual, expected, sizeof(actual)));
}

static uint32_t random32(void)
{
	static uint32_t seed = 1;
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

#ifdef TEST_ASSEMBLY
void mdec_idct_arm(int *block, int used_col);
void mdec_rgb24_arm(const int *blk, u8 *image);

// Real sizes and full 32-bit values, which wrap in both.
static void check_transform(void)
{
	enum { GUARD = 8 };
	static int c[64 + 2 * GUARD], a[64 + 2 * GUARD];
	unsigned kinds[5] = { 0 };
	for (int round = 0; round < 200000; round++) {
		static const int width[] = { 0, 1, 2, 2, 4, 4, 8, 8 };
		int columns = width[round % 8], shift = round % 11 ? 12 + round % 13 : 0, used = 0;
		memset(c, 0x5a, sizeof(c));
		int *b = c + GUARD;
		memset(b, 0, 64 * sizeof(int));
		b[0] = random32() % 5 ? (int32_t)random32() >> shift : 0;
		for (int n = columns ? 1 + random32() % 20 : 0; n; n--) {
			int at = random32() % 8 * 8 + random32() % columns;
			if (random32() % 3 == 0)
				at &= 7;
			if (!at)
				continue;
			b[at] = random32() % 9 ? (int32_t)random32() >> shift : 0;
			if (at > 7)
				used |= 1 << (at & 7);
		}
		if (!columns)
			used = -1;
		kinds[used == -1 ? 0 : used == 1 ? 1 : used & 0xf0 ? 4 : used & 0x0c ? 3 : 2]++;
		memcpy(a, c, sizeof(a));
		idct(b, used);
		mdec_idct_arm(a + GUARD, used);
		assert(!memcmp(a, c, sizeof(a)));
	}
	for (int i = 0; i < 5; i++)
		assert(kinds[i] > 1000);
	puts("MDEC transform: 200000 blocks match, all five row forms");
}

static void check_macroblocks(void)
{
	static int blk[6 * 64];
	static u8 c[768 + 64] __attribute__((aligned(8))), a[768 + 64] __attribute__((aligned(8)));
	for (int round = 0; round < 40000; round++) {
		int shift = round % 5 ? 9 + round % 7 : 0, at = 32 + (round & 1) * 4;
		for (int i = 0; i < 6 * 64; i++)
			blk[i] = (int32_t)random32() >> shift;
		memset(c, 0xa5, sizeof(c));
		memset(a, 0xa5, sizeof(a));
		yuv2rgb24(blk, c + at);
		mdec_rgb24_arm(blk, a + at);
		assert(!memcmp(a, c, sizeof(a)));
	}
	puts("MDEC RGB24: 40000 macroblocks match");
}
#endif

int main(void)
{
	int y[10] = { 0 };
	// Y is shifted left by 10. For any fixed chroma, sweeping the 22
	// surviving Y bits enumerates every upper-22-bit rounded sum in
	// each channel. The ten other bits never affect the output shift.
	for (int i = 0; i < (1 << 22); i += 4) {
		y[0] = i;
		y[1] = i + 1;
		y[8] = i + 2;
		y[9] = i + 3;
		check_quad(y, -671, 339);
	}
	for (int i = 0; i < 100000; i++) {
		int cr = (int32_t)random32();
		int cb = (int32_t)random32();
		for (int j = 0; j < 10; j++)
			y[j] = (int32_t)random32();
		check_quad(y, cr, cb);
	}
	puts("MDEC RGB24: all 4194304 rounded sum classes per channel and 100000 mixed quads match");
#ifdef TEST_ASSEMBLY
	check_transform();
	check_macroblocks();
#endif
	(void)yuv2rgb24;
	(void)idct;
	return 0;
}
