/* Differential fuzz of the 4-bit and 8-bit unwindowed Morton tile decoders
 * (ARMv6 assembly on ARM, C mirror on host) against the scalar reference
 * formula. Guard pages around VRAM, atlas, and palette catch any out-of-bounds
 * read or write. */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "../../core/plugins/gpu_pica/pica_decode_tile.h"

typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

#define VRAM_W 1024

static const u16 xoff[32] = {
	0, 1, 4, 5, 16, 17, 20, 21, 64, 65, 68, 69, 80, 81, 84, 85,
	128, 129, 132, 133, 144, 145, 148, 149, 192, 193, 196, 197, 208, 209, 212, 213
};
static const uint8_t yoff[8] = { 0, 2, 8, 10, 32, 34, 40, 42 };

static u32 rng = 0x9e3779b9u;
static u32 rnd(void)
{
	rng ^= rng << 13;
	rng ^= rng >> 17;
	rng ^= rng << 5;
	return rng;
}

static void *guarded(size_t bytes)
{
	size_t pg = 4096;
	size_t n = (bytes + pg - 1) / pg * pg;
	uint8_t *p = mmap(NULL, n + 2 * pg, PROT_READ | PROT_WRITE,
	                  MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (p == MAP_FAILED) {
		perror("mmap");
		exit(2);
	}
	if (mprotect(p, pg, PROT_NONE) || mprotect(p + pg + n, pg, PROT_NONE)) {
		perror("mprotect");
		exit(2);
	}
	return p + pg + n - bytes;
}

static void ref_tile(int depth, const u16 *vram, int px, int py, int rx, int ry,
                     int ax, int ay, int t, u32 *dst, int aw, int ah, const u32 *pal)
{
	int lu = (t & 7) * 32, lv = (t >> 3) * 32;
	int tu = rx + lu, au = ax + lu;
	for (int y = 0; y < 32; y++) {
		int v = ry + lv + y;
		int ty = ah - 1 - (ay + lv + y);
		u32 *d = dst + ((ty >> 3) * (aw >> 3) + (au >> 3)) * 64 + yoff[ty & 7];
		const u16 *row = vram + ((py + v) & 511) * VRAM_W;
		if (depth == 0) {
			const u16 *s = row + ((px + tu / 4) & 1023);
			for (int x = 0; x < 8; x++) {
				u32 w = s[x];
				u32 *dd = d + xoff[x * 4];
				dd[0] = pal[w & 15];
				dd[1] = pal[(w >> 4) & 15];
				dd[4] = pal[(w >> 8) & 15];
				dd[5] = pal[w >> 12];
			}
		} else {
			for (int x = 0; x < 16; x++) {
				u32 w = row[(px + tu / 2 + x) & 1023];
				u32 *dd = d + xoff[x * 2];
				dd[0] = pal[w & 255];
				dd[1] = pal[w >> 8];
			}
		}
	}
}

int main(int argc, char **argv)
{
	int iters = argc > 1 ? atoi(argv[1]) : 20000;
	u16 *vram = guarded(512 * 1024 * 2);
	int sizes[2] = { 256, 1024 };
	u32 *ref[2], *got[2];
	for (int i = 0; i < 2; i++) {
		ref[i] = guarded((size_t)sizes[i] * (size_t)sizes[i] * 4);
		got[i] = guarded((size_t)sizes[i] * (size_t)sizes[i] * 4);
	}
	u32 *pal = guarded(256 * 4);
	long tiles = 0, fails = 0;
	for (int it = 0; it < iters; it++) {
		if (it % 256 == 0) {
			for (int i = 0; i < 512 * 1024; i++)
				vram[i] = (u16)rnd();
		}
		int big = (it % 16) == 0;
		int aw = sizes[big], ah = aw;
		u32 *R = ref[big], *G = got[big];
		if (it % 64 == 0 || big) {
			memset(R, 0x5a, (size_t)aw * (size_t)ah * 4);
			memcpy(G, R, (size_t)aw * (size_t)ah * 4);
		}
		int depth = (int)(rnd() & 1u);
		int page = (it % 7 == 0) ? 31 : (it % 7 == 1) ? 15 : (int)(rnd() & 31u);
		int px = (page & 15) * 64;
		int py = ((page >> 4) & 1) * 256;
		int cw = 1 + (int)(rnd() % 8u);
		int ch = 1 + (int)(rnd() % 8u);
		int rx = (int)(rnd() % (unsigned)(8 - cw + 1)) * 32;
		int ry;
		if (rnd() & 1u) {
			ry = (int)(rnd() % (unsigned)(8 - ch + 1)) * 32;
		} else {
			int maxr8 = (256 - 32 * ch) / 8;
			ry = (int)(rnd() % (unsigned)(maxr8 + 1)) * 8;
		}
		int cells = aw / 32;
		int ax = (int)(rnd() % (unsigned)(cells - cw + 1)) * 32;
		int ay = (int)(rnd() % (unsigned)(cells - ch + 1)) * 32;
		if (it % 5 == 0) {
			rx = 256 - 32 * cw;
			ry = 256 - 32 * ch;
		}
		int n = depth == 0 ? 16 : 256;
		for (int i = 0; i < 256; i++)
			pal[i] = i < n ? rnd() : 0xdeadbeefu;
		u64 need = 0;
		for (int s = 0; s < ch; s++) {
			for (int k = 0; k < cw; k++) {
				if (rnd() % 3u)
					need |= 1ull << (s * 8 + k);
			}
		}
		for (int pass = 0; pass < 1 + (it % 9 == 0); pass++) {
			if (pass) {
				for (int i = 0; i < n; i++)
					pal[i] = rnd();
			}
			for (u64 bits = need; bits; bits &= bits - 1) {
				int t = (u32)bits ? __builtin_ctz((u32)bits) : 32 + __builtin_ctz((u32)(bits >> 32));
				int lu = (t & 7) * 32, lv = (t >> 3) * 32;
				ref_tile(depth, vram, px, py, rx, ry, ax, ay, t, R, aw, ah, pal);
				if (!pica_decode_tile_fast(depth, 0u, vram, px, py, rx + lu, ry + lv,
				                           G, aw, ah, ax + lu, ay + lv, pal)) {
					printf("fast path refused depth %d\n", depth);
					return 1;
				}
				tiles++;
			}
		}
		if (memcmp(R, G, (size_t)aw * (size_t)ah * 4)) {
			if (fails++ < 3) {
				printf("MISMATCH it=%d depth=%d page=%d rx=%d ry=%d ax=%d ay=%d aw=%d need=%016llx\n",
				       it, depth, page, rx, ry, ax, ay, aw, (unsigned long long)need);
			}
			memcpy(G, R, (size_t)aw * (size_t)ah * 4);
		}
	}
	u64 probes[67];
	int np = 0;
	probes[np++] = 0;
	probes[np++] = ~0ull;
	for (int b = 0; b < 64; b++)
		probes[np++] = 1ull << b;
	probes[np++] = 0x8000000100000001ull;
	int ctzbad = 0;
	for (int i = 0; i < np + 100000; i++) {
		u64 m = i < np ? probes[i] : (((u64)rnd() << 32) | rnd()) & (((u64)rnd() << 32) | rnd());
		u64 a = 0, b = 0;
		for (int t = 0; t < 64; t++) {
			if (m & (1ull << t))
				a = a * 131 + (u64)t;
		}
		for (u64 bits = m; bits; bits &= bits - 1) {
			int t = (u32)bits ? __builtin_ctz((u32)bits) : 32 + __builtin_ctz((u32)(bits >> 32));
			b = b * 131 + (u64)t;
		}
		if (a != b)
			ctzbad++;
	}
	printf("pica-decode fuzz: %d entries, %ld tiles, %ld mismatches; ctz %d+100000, %d wrong\n",
	       iters, tiles, fails, np, ctzbad);
	return (fails || ctzbad) ? 1 : 0;
}
