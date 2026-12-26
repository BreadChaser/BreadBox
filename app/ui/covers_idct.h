#pragma once
#include <stdint.h>
#define JPG_F2F(x) ((int32_t)((x) * 4096.0 + ((x) >= 0 ? 0.5 : -0.5)))
/* Exact separable 8x8 integer IDCT (Loeffler/IJG 12-bit scaled butterfly).
 * Column pass shifts >> 10 (keeps 4x scale); row pass shifts >> 17 (net 1/8). */
BB_IMG_CODE static void jpg_idct_1d(const int32_t *s, int stride, int32_t *d, int dstride, int shift, int bias)
{
	int32_t s0 = s[0 * stride], s1 = s[1 * stride], s2 = s[2 * stride], s3 = s[3 * stride];
	int32_t s4 = s[4 * stride], s5 = s[5 * stride], s6 = s[6 * stride], s7 = s[7 * stride];

	int32_t p2 = s2, p3 = s6;
	int32_t p1 = (p2 + p3) * JPG_F2F(0.5411961f);
	int32_t t2 = p1 + p3 * JPG_F2F(-1.847759065f);
	int32_t t3 = p1 + p2 * JPG_F2F(0.765366865f);
	p2 = s0; p3 = s4;
	int32_t t0 = (p2 + p3) * 4096;
	int32_t t1 = (p2 - p3) * 4096;
	int32_t x0 = t0 + t3 + bias;
	int32_t x3 = t0 - t3 + bias;
	int32_t x1 = t1 + t2 + bias;
	int32_t x2 = t1 - t2 + bias;

	t0 = s7; t1 = s5; t2 = s3; t3 = s1;
	p3 = t0 + t2;
	int32_t p4 = t1 + t3;
	p1 = t0 + t3;
	p2 = t1 + t2;
	int32_t p5 = (p3 + p4) * JPG_F2F(1.175875602f);
	t0 = t0 * JPG_F2F(0.298631336f);
	t1 = t1 * JPG_F2F(2.053119869f);
	t2 = t2 * JPG_F2F(3.072711026f);
	t3 = t3 * JPG_F2F(1.501321110f);
	p1 = p5 + p1 * JPG_F2F(-0.899976223f);
	p2 = p5 + p2 * JPG_F2F(-2.562915447f);
	p3 = p3 * JPG_F2F(-1.961570560f);
	p4 = p4 * JPG_F2F(-0.390180644f);
	t3 += p1 + p4;
	t2 += p2 + p3;
	t1 += p2 + p4;
	t0 += p1 + p3;

	d[0 * dstride] = (x0 + t3) >> shift;
	d[7 * dstride] = (x0 - t3) >> shift;
	d[1 * dstride] = (x1 + t2) >> shift;
	d[6 * dstride] = (x1 - t2) >> shift;
	d[2 * dstride] = (x2 + t1) >> shift;
	d[5 * dstride] = (x2 - t1) >> shift;
	d[3 * dstride] = (x3 + t0) >> shift;
	d[4 * dstride] = (x3 - t0) >> shift;
}

BB_IMG_CODE static int jpg_clamp8(int v)
{
	return v < 0 ? 0 : (v > 255 ? 255 : v);
}

BB_IMG_CODE static void jpg_idct_block(int32_t block[64])
{
	int32_t tmp[64];
	for (int i = 0; i < 8; i++)
		jpg_idct_1d(block + i, 8, tmp + i, 8, 10, 512);
	for (int i = 0; i < 8; i++) {
		int32_t row[8];
		jpg_idct_1d(tmp + i * 8, 1, row, 1, 17, 65536 + (128 << 17));
		for (int x = 0; x < 8; x++)
			block[i * 8 + x] = jpg_clamp8(row[x]);
	}
}

BB_IMG_CODE static void jpg_scaled_block(int32_t *b, unsigned n)
{
	static const int16_t weights[6][8] BB_IMG_CONST = {
		{256, 232, 0, -81, 0, 54, 0, -46},
		{256, -232, 0, 81, 0, -54, 0, 46},
		{256, 328, 237, 115, 0, -77, -98, -65},
		{256, 136, -237, -278, 0, 186, 98, -27},
		{256, -136, -237, 278, 0, -186, 98, 27},
		{256, -328, 237, -115, 0, 77, -98, 65},
	};
	if (n == 8) { jpg_idct_block(b); return; }
	if (n == 1) { b[0] = jpg_clamp8(128 + (((int64_t)b[0] + 4) >> 3)); return; }
	const int16_t (*basis)[8] = weights + (n == 4 ? 2 : 0);
	int32_t t[4][8];
	for (unsigned y = 0; y < n; y++) for (unsigned x = 0; x < 8; x++) {
		int64_t v = 0;
		for (int k = 0; k < 8; k++) v += (int64_t)basis[y][k] * b[k * 8 + x];
		t[y][x] = (v + 128) >> 8;
	}
	for (unsigned y = 0; y < n; y++) for (unsigned x = 0; x < n; x++) {
		int64_t v = 0;
		for (int k = 0; k < 8; k++) v += (int64_t)basis[x][k] * t[y][k];
		b[y * 8 + x] = jpg_clamp8(128 + ((v + 1024) >> 11));
	}
}

#undef JPG_F2F
