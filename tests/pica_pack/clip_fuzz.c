#define _GNU_SOURCE
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "../../core/plugins/gpu_pica/pica_pack_verts.h"
#define PICA_ATLAS_VICTIM_INTERFACE_ONLY
#include "../../core/plugins/gpu_pica/atlas_victim.h"

typedef int16_t s16;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef uint8_t u8;

typedef struct {
	s16 x, y, u, v;
	u32 rgba;
} pvtx;

enum { BL_OPAQUE, BL_HALF, BL_ADD, BL_SUB, BL_QUARTER };
#define VRAM_W 1024
#define VRAM_H 512
#define GPU_UNIT 16
#define POLY_SHIFT_X 8
#define POLY_SHIFT_Y 7
#define CELLS 32
#define MIN3(a, b, c) ((a) < (b) ? ((a) < (c) ? (a) : (c)) : ((b) < (c) ? (b) : (c)))
#define MAX3(a, b, c) ((a) > (b) ? ((a) > (c) ? (a) : (c)) : ((b) > (c) ? (b) : (c)))

static u32 rng = 0x2545f491u;
static u32 rnd(void)
{
	rng ^= rng << 13;
	rng ^= rng >> 17;
	rng ^= rng << 5;
	return rng;
}
static int rr(int lo, int hi) { return lo + (int)(rnd() % (u32)(hi - lo + 1)); }
static int sext11(u32 v) { return (int)(v << 21) >> 21; }

static size_t page_sz;

static u8 *alloc_guard_slab(void)
{
	u8 *p = mmap(NULL, 3 * page_sz, PROT_READ | PROT_WRITE,
		MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	assert(p != MAP_FAILED);
	assert(mprotect(p, page_sz, PROT_NONE) == 0);
	assert(mprotect(p + 2 * page_sz, page_sz, PROT_NONE) == 0);
	return p + page_sz;
}

static void *place_guarded(u8 *slab, size_t bytes, int at_end)
{
	assert(bytes <= page_sz);
	return at_end ? (void *)(slab + page_sz - bytes) : (void *)slab;
}

static int edge_coord(int lo, int hi)
{
	switch (rnd() % 6) {
	case 0: return lo;
	case 1: return hi;
	case 2: {
		int v = lo + (int)(rnd() % 3);
		return v > hi ? hi : v;
	}
	case 3: {
		int v = hi - (int)(rnd() % 3);
		return v < lo ? lo : v;
	}
	default: return rr(lo, hi);
	}
}

/* ---------- 1. Fast polygon packet packing vs reference ---------- */
static void ref_poly(const u32 *w, u32 *ow, int quad, int gouraud, int textured,
	int ox, int oy, int du, int dv, u32 colmask, u32 colbits)
{
	int n = quad ? 4 : 3, stride = 1 + textured + gouraud;
	u32 q[4][3];
	static const u32 no_uv;
	const u32 *uvword = textured ? w + 2 : &no_uv, *colword = w, *xyword = w + 1;
	const int uvstep = textured ? stride : 0, colstep = gouraud ? stride : 0;
	for (int k = 0; k < n; k++, xyword += stride, uvword += uvstep, colword += colstep) {
		u32 xy = *xyword, uv = *uvword;
		int u = (int)(uv & 0xff) + du, vv = (int)((uv >> 8) & 0xff) + dv;
		int gx = (sext11(xy) + ox) * GPU_UNIT + POLY_SHIFT_X;
		int gy = (sext11(xy >> 16) + oy) * GPU_UNIT + POLY_SHIFT_Y;
		gx = gx < VRAM_W * GPU_UNIT ? gx : VRAM_W * GPU_UNIT - 1;
		gy = gy < VRAM_H * GPU_UNIT ? gy : VRAM_H * GPU_UNIT - 1;
		q[k][0] = (u32)(u16)gx | ((u32)(u16)gy << 16);
		q[k][1] = (u32)(u16)u | ((u32)(u16)vv << 16);
		q[k][2] = (*colword & colmask) | colbits;
	}
	static const u8 order[6] = { 0, 1, 2, 1, 3, 2 };
	for (int k = 0; k < (quad ? 6 : 3); k++)
		for (int j = 0; j < 3; j++)
			ow[k * 3 + j] = q[order[k]][j];
}

static void fuzz_poly(long iters, u8 *in_slab, u8 *out_slab)
{
	long done = 0;
	while (done < iters) {
		u32 cmd = rnd() & 0x1f;
		int quad = (cmd & 8) != 0, gouraud = (cmd & 0x10) != 0, textured = (cmd & 4) != 0;
		int n = quad ? 4 : 3, stride = 1 + textured + gouraud;
		int ox = rnd() % 4 ? rr(-64, 64) : rr(-1024, 1023);
		int oy = rnd() % 4 ? rr(-64, 64) : rr(-1024, 1023);
		int dx1, dx2, dy1, dy2;
		if (rnd() % 3 == 0) {
			dx1 = 0; dx2 = 1024; dy1 = 0; dy2 = 512;
		} else {
			dx1 = rr(0, 1023); dx2 = rr(dx1 + 1, 1024);
			dy1 = rr(0, 511); dy2 = rr(dy1 + 1, 512);
		}
		int len = (n - 1) * stride + 2 + textured;
		u32 *w = place_guarded(in_slab, (size_t)len * 4, (int)(rnd() & 1));
		int bx0 = 0x7fff, bx1 = -0x8000, by0 = 0x7fff, by1 = -0x8000, ok = 1;
		for (int k = 0; k < n; k++) {
			int px = edge_coord(dx1, dx2), py = edge_coord(dy1, dy2);
			int rx = px - ox, ry = py - oy;
			if (rx < -1024 || rx > 1023 || ry < -1024 || ry > 1023) {
				ok = 0;
				break;
			}
			u32 *vw = w + k * stride;
			if (k == 0 || gouraud) vw[0] = rnd();
			vw[1] = ((u32)rx & 0x7ffu) | (rnd() & 0xf800u)
				| (((u32)ry & 0x7ffu) << 16) | (rnd() & 0xf8000000u);
			if (textured) vw[2] = rnd();
			if (px < bx0) bx0 = px;
			if (px > bx1) bx1 = px;
			if (py < by0) by0 = py;
			if (py > by1) by1 = py;
		}
		int blend = rr(0, 2);
		if (!ok || bx0 < dx1 || bx1 > dx2 || by0 < dy1 || by1 > dy2
		    || bx1 - bx0 > 1023 || by1 - by0 > 511)
			continue;
		u32 a = blend == BL_OPAQUE ? 0xff000000u : blend == BL_HALF ?
			(textured ? 0x80000000u : 0x40000000u) : (textured ? 0xff000000u : 0u);
		u32 rawcol = (textured && (cmd & 1)) ? 0x808080u : 0u;
		int du, dv;
		if (textured) {
			du = rr(0, 31) * 32 - rr(0, 31) * 32;
			dv = rr(0, 31) * 32 - rr(0, 15) * 32;
		} else {
			du = 992 + (blend == BL_ADD ? 24 : 8);
			dv = 992 + 8;
		}
		u32 colmask = rawcol ? 0u : 0xffffffu, colbits = rawcol | a;
		int nout = quad ? 6 : 3;
		u32 ref[18];
		u32 *got = place_guarded(out_slab, (size_t)nout * 12, (int)(rnd() & 1));
		memset(got, 0xa5, (size_t)nout * 12);
		ref_poly(w, ref, quad, gouraud, textured, ox, oy, du, dv, colmask, colbits);
		pica_pack_poly_fast(w, got, quad, textured, gouraud, rawcol != 0,
			bx1 >= VRAM_W || by1 >= VRAM_H,
			ox * GPU_UNIT + POLY_SHIFT_X, oy * GPU_UNIT + POLY_SHIFT_Y,
			du, dv, a, colmask, colbits);
		assert(memcmp(ref, got, (size_t)nout * 12) == 0);
		done++;
	}
}

/* ---------- 2. Fused emit_tris bounds + vertex finish ---------- */
static void ref_finish(const pvtx *v, int nv, pvtx *fin, int polygon,
	u32 col_and, u32 col_or, int untex, int blend)
{
	memcpy(fin, v, (size_t)nv * sizeof(pvtx));
	for (int i = 0; i < nv; i++) {
		int x = fin[i].x * GPU_UNIT, y = fin[i].y * GPU_UNIT;
		fin[i].x = (s16)(x > VRAM_W * GPU_UNIT - 1 ? VRAM_W * GPU_UNIT - 1 : x);
		fin[i].y = (s16)(y > VRAM_H * GPU_UNIT - 1 ? VRAM_H * GPU_UNIT - 1 : y);
	}
	if (polygon) {
		for (int i = 0; i < nv; i++) {
			fin[i].x = (s16)(fin[i].x < VRAM_W * GPU_UNIT - POLY_SHIFT_X
				? fin[i].x + POLY_SHIFT_X : VRAM_W * GPU_UNIT - 1);
			fin[i].y = (s16)(fin[i].y < VRAM_H * GPU_UNIT - POLY_SHIFT_Y
				? fin[i].y + POLY_SHIFT_Y : VRAM_H * GPU_UNIT - 1);
		}
	}
	if (col_and != ~0u || col_or)
		for (int i = 0; i < nv; i++)
			fin[i].rgba = (fin[i].rgba & col_and) | col_or;
	if (untex) {
		s16 pu = (s16)(992 + (blend == BL_HALF ? 8 : 24)), pv = 992 + 8;
		for (int i = 0; i < nv; i++) {
			fin[i].u = pu;
			fin[i].v = pv;
		}
	}
}

static void fuzz_emit(long iters, u8 *in_slab, u8 *out_slab)
{
	static const u32 ands[] = { ~0u, 0x00ffffffu, 0xff000000u, 0x00000000u };
	static const u32 ors[] = { 0u, 0xff000000u, 0x80000000u, 0x40000000u, 0x00808080u, 0xff808080u };
	for (long it = 0; it < iters; it++) {
		int ntri = rr(1, 14), nv = ntri * 3;
		int x0, x1, y0, y1;
		if (rnd() % 3 == 0) {
			x0 = 0; x1 = 1024; y0 = 0; y1 = 512;
		} else {
			x0 = rr(0, 1023); x1 = rr(x0 + 1, 1024);
			y0 = rr(0, 511); y1 = rr(y0 + 1, 512);
		}
		pvtx *v = place_guarded(in_slab, (size_t)nv * sizeof(pvtx), (int)(rnd() & 1));
		for (int i = 0; i < nv; i++) {
			v[i].x = (s16)edge_coord(x0, x1);
			v[i].y = (s16)edge_coord(y0, y1);
			v[i].u = (s16)rnd();
			v[i].v = (s16)rnd();
			v[i].rgba = rnd();
		}
		int polygon = (int)(rnd() & 1), untex = (int)(rnd() & 1), blend = rr(0, 4);
		u32 col_and = ands[rnd() % 4], col_or = ors[rnd() % 6];
		if (rnd() % 4 == 0) {
			col_and = rnd();
			col_or = rnd();
		}
		int lx = 0x7fff, hx = -0x8000, ly = 0x7fff, hy = -0x8000, bb[4];
		for (int i = 0; i < nv; i++) {
			if (v[i].x < lx) lx = v[i].x;
			if (v[i].x > hx) hx = v[i].x;
			if (v[i].y < ly) ly = v[i].y;
			if (v[i].y > hy) hy = v[i].y;
		}
		ps1_pica_vert_bounds((const int16_t *)v, nv, bb);
		assert(bb[0] == lx && bb[1] == hx && bb[2] == ly && bb[3] == hy);
		pvtx ref[42];
		ref_finish(v, nv, ref, polygon, col_and, col_or, untex, blend);
		u32 *got = place_guarded(out_slab, (size_t)nv * 12, (int)(rnd() & 1));
		u32 plain_uv = (u32)(u16)(992 + (blend == BL_HALF ? 8 : 24)) | ((u32)(u16)(992 + 8) << 16);
		ps1_pica_pack_emit((const int16_t *)v, got, nv,
			polygon ? POLY_SHIFT_X : 0, polygon ? POLY_SHIFT_Y : 0,
			col_and, col_or, plain_uv, untex, hx >= VRAM_W || hy >= VRAM_H);
		assert(memcmp(ref, got, (size_t)nv * 12) == 0);
	}
}

/* ---------- 3. ps1_pica_clip_area differential fuzz + inverted/empty areas ---------- */
static int use_vfp_g;
static __attribute__((noinline)) int ref_clip_round(float f)
{
#if defined(__arm__)
	if (use_vfp_g) {
		float bits;
		int result;
		__asm__("vcvtr.s32.f32 %0, %1" : "=t" (bits) : "t" (f));
		memcpy(&result, &bits, sizeof(result));
		return result;
	}
#endif
	return (int)lrintf(f);
}

static int ref_clip_area(const pvtx *t, int x0, int y0, int x1, int y1, unsigned planes, pvtx *out)
{
	pvtx storage[2][9];
	const pvtx *a = t;
	pvtx *b = storage[0];
	int n = 3, m;
	for (int side = 0; side < 4; side++) {
		if (!(planes & (1u << side)))
			continue;
		m = 0;
		const int axis = side >> 1;
		const int bound = side == 0 ? x0 : side == 1 ? x1 : side == 2 ? y0 : y1;
		int pc = (axis ? a[0].y : a[0].x) - bound;
		if (side & 1) pc = -pc;
		for (int i = 0; i < n; i++) {
			const pvtx *p = &a[i], *q = i + 1 < n ? p + 1 : a;
			int qc = (axis ? q->y : q->x) - bound;
			if (side & 1) qc = -qc;
			if (pc >= 0) b[m++] = *p;
			if ((pc >= 0) != (qc >= 0)) {
				float f = (float)pc / (float)(pc - qc);
				pvtx *o = &b[m++];
				for (int k = 0; k < 4; k++) {
					if (k == axis) continue;
					s16 cp, cq, co;
					memcpy(&cp, (const char *)p + 2 * k, sizeof(cp));
					memcpy(&cq, (const char *)q + 2 * k, sizeof(cq));
					co = (s16)(cp == cq ? cp : cp + ref_clip_round((float)(cq - cp) * f));
					memcpy((char *)o + 2 * k, &co, sizeof(co));
				}
				if (side < 2) o->x = (s16)(side == 0 ? x0 : x1);
				else o->y = (s16)(side == 2 ? y0 : y1);
				u32 c = 0;
				for (int k = 0; k < 32; k += 8) {
					int cp = (int)((p->rgba >> k) & 0xffu);
					int cq = (int)((q->rgba >> k) & 0xffu);
					c |= (u32)(cp == cq ? cp : cp + ref_clip_round((float)(cq - cp) * f)) << k;
				}
				o->rgba = c;
			}
			pc = qc;
		}
		if (m < 3) return 0;
		a = b;
		b = (b == storage[0]) ? storage[1] : storage[0];
		n = m;
	}
	for (int i = 1; i + 1 < n; i++) {
		out[(i - 1) * 3] = a[0];
		out[(i - 1) * 3 + 1] = a[i];
		out[(i - 1) * 3 + 2] = a[i + 1];
	}
	return n - 2;
}

static void check_clip_inverted_and_alpha(u8 *in_slab, u8 *out_slab)
{
	/* Inverted and empty drawing areas must yield 0 triangles. */
	static const int boxes[4][4] = {
		{ 320, 0, 256, 240 },
		{ 100, 0, 100, 240 },
		{ 0, 200, 320, 100 },
		{ 0, 100, 320, 100 },
	};
	pvtx *tri = place_guarded(in_slab, 3 * sizeof(pvtx), 1);
	tri[0] = (pvtx){ 0, 0, 0, 0, 0xff102030u };
	tri[1] = (pvtx){ 639, 0, 255, 0, 0x80102030u };
	tri[2] = (pvtx){ 0, 239, 0, 255, 0x40102030u };
	pvtx ref[15];
	pvtx *out = place_guarded(out_slab, 15 * sizeof(pvtx), 1);
	for (int i = 0; i < 4; i++) {
		int inverted = (boxes[i][2] < boxes[i][0]) || (boxes[i][3] < boxes[i][1]);
		for (int vfp = 0; vfp < 2; vfp++) {
			use_vfp_g = vfp;
			memset(ref, 0x5a, sizeof(ref));
			memset(out, 0x5a, 15 * sizeof(pvtx));
			int nr = ref_clip_area(tri, boxes[i][0], boxes[i][1], boxes[i][2], boxes[i][3], 15, ref);
			int ng = ps1_pica_clip_area(tri, boxes[i][0], boxes[i][1], boxes[i][2], boxes[i][3], 15, vfp, out);
			assert(nr == ng);
			if (inverted)
				assert(nr == 0);
			else if (nr > 0)
				assert(memcmp(ref, out, (size_t)nr * 3 * sizeof(pvtx)) == 0);
		}
	}
	/* Equal RGB but differing alpha must still interpolate alpha. */
	pvtx got[15];
	for (int vfp = 0; vfp < 2; vfp++) {
		use_vfp_g = vfp;
		int nr = ref_clip_area(tri, 50, 50, 300, 200, 15, ref);
		int ng = ps1_pica_clip_area(tri, 50, 50, 300, 200, 15, vfp, got);
		assert(nr > 0 && nr == ng);
		assert(memcmp(ref, got, (size_t)nr * 3 * sizeof(pvtx)) == 0);
	}
}

static void fuzz_clip(long iters, u8 *in_slab, u8 *out_slab)
{
	check_clip_inverted_and_alpha(in_slab, out_slab);
	for (long it = 0; it < iters; it++) {
		int x0 = rr(0, 1023), x1 = rr(x0 + 1, 1024), y0 = rr(0, 511), y1 = rr(y0 + 1, 512);
		pvtx *t = place_guarded(in_slab, 3 * sizeof(pvtx), (int)(rnd() & 1));
		for (int i = 0; i < 3; i++) {
			int big = (rnd() % 4) == 0;
			t[i].x = (s16)(big ? rr(-2048, 2047) : edge_coord(x0 - 40, x1 + 40));
			t[i].y = (s16)(big ? rr(-2048, 2047) : edge_coord(y0 - 40, y1 + 40));
			t[i].u = (s16)(rnd() % 3 ? rr(0, 2047) : (int)(s16)rnd());
			t[i].v = (s16)(rnd() % 3 ? rr(0, 1023) : (int)(s16)rnd());
			t[i].rgba = rnd() % 3 ? rnd() : 0x80808080u;
		}
		if (rnd() % 3 == 0) t[1].rgba = t[0].rgba;
		if (rnd() % 4 == 0) t[1].rgba = (t[0].rgba & 0x00ffffffu) | (rnd() & 0xff000000u);
		if (rnd() % 4 == 0) {
			t[1].u = t[0].u;
			t[2].v = t[0].v;
		}
		int lx = MIN3(t[0].x, t[1].x, t[2].x), hx = MAX3(t[0].x, t[1].x, t[2].x);
		int ly = MIN3(t[0].y, t[1].y, t[2].y), hy = MAX3(t[0].y, t[1].y, t[2].y);
		unsigned planes = (rnd() & 1) ? 15u
			: (unsigned)((lx < x0) | ((hx > x1) << 1) | ((ly < y0) << 2) | ((hy > y1) << 3));
		for (int vfp = 0; vfp < 2; vfp++) {
			use_vfp_g = vfp;
			pvtx ref[15];
			pvtx *got = place_guarded(out_slab, 15 * sizeof(pvtx), (int)(rnd() & 1));
			memset(ref, 0x5a, sizeof(ref));
			memset(got, 0x5a, 15 * sizeof(pvtx));
			int nr = ref_clip_area(t, x0, y0, x1, y1, planes, ref);
			int ng = ps1_pica_clip_area(t, x0, y0, x1, y1, planes, vfp, got);
			assert(nr == ng);
			if (nr > 0)
				assert(memcmp(ref, got, (size_t)nr * 3 * sizeof(pvtx)) == 0);
		}
	}
}

/* ---------- 4. Atlas victim selection (u32 + u64 fallback) ---------- */
static int brute_u64(const u64 m[CELLS][CELLS], int cw, int ch, int *bx, int *by)
{
	u64 best = UINT64_MAX;
	int found = 0;
	for (int y = 0; y + ch <= CELLS; y++) {
		for (int x = 0; x + cw <= CELLS; x++) {
			u64 mx = 0;
			for (int j = 0; j < ch; j++)
				for (int i = 0; i < cw; i++)
					if (m[y + j][x + i] > mx) mx = m[y + j][x + i];
			if (mx < best) {
				best = mx;
				*bx = x;
				*by = y;
				found = 1;
			}
		}
	}
	return found;
}

typedef struct { int ax, ay, cw, ch; u32 lru; int busy; } ent;

static void fuzz_atlas(long iters)
{
	static union { u64 u64m[CELLS][CELLS]; u32 u32m[CELLS][CELLS]; } m;
	static u64 r[CELLS][CELLS];
	static ent ents[1024];
	static s16 owner[CELLS][CELLS];
	static u32 cell_rows[CELLS];

	for (long it = 0; it < iters; it++) {
		memset(owner, -1, sizeof(owner));
		memset(cell_rows, 0, sizeof(cell_rows));
		int nents = 0;
		owner[31][31] = -2;
		cell_rows[31] |= 1u << 31;
		int dense = (rnd() % 4) != 0, small = (int)(rnd() & 1), fullfill = (int)(rnd() & 1);
		for (int tries = 0; tries < 3000; tries++) {
			int cw = small ? rr(1, 2) : rr(1, 8);
			int ch = small ? rr(1, 2) : rr(1, 8);
			if (rnd() % 3 == 0) cw = ch;
			int x = rr(0, CELLS - cw), y = rr(0, CELLS - ch), ok = 1;
			for (int j = 0; j < ch && ok; j++)
				for (int i = 0; i < cw; i++)
					if (owner[y + j][x + i] != -1) { ok = 0; break; }
			if (!ok) continue;
			for (int j = 0; j < ch; j++) {
				for (int i = 0; i < cw; i++) owner[y + j][x + i] = (s16)nents;
				cell_rows[y + j] |= ((cw == 32 ? ~0u : (1u << cw) - 1u) << x);
			}
			ents[nents++] = (ent){ x, y, cw, ch, 0, (int)(rnd() & 1) };
			if (!dense && rnd() % 50 == 0) break;
		}
		if (dense) {
			for (int y = 0; y < CELLS; y++)
				for (int x = 0; x < CELLS; x++)
					if (owner[y][x] == -1 && (fullfill || rnd() % 8)) {
						owner[y][x] = (s16)nents;
						cell_rows[y] |= 1u << x;
						ents[nents++] = (ent){ x, y, 1, 1, 0, (int)(rnd() & 1) };
					}
		}
		u32 base = rnd() % 3 == 0 ? 0x7ffffffeu - (u32)nents - 4 : rnd() % 3 == 1 ? 1u : (rnd() & 0x3fffffffu);
		for (int i = 0; i < nents; i++) ents[i].lru = base + (u32)i;
		for (int i = nents - 1; i > 0; i--) {
			int j = rr(0, i);
			u32 tmp = ents[i].lru; ents[i].lru = ents[j].lru; ents[j].lru = tmp;
		}
		for (int req = 0; req < 6; req++) {
			int cw = rr(1, 8), ch = rr(1, 8);
			if (req < 3) cw = ch = (req == 0) ? 1 : 2;
			int bx = -1, big = cw * ch >= 8;
			for (int i = 0; i <= CELLS - ch; i++) {
				int y = big ? CELLS - ch - i : i;
				u32 mm = 0;
				for (int k = 0; k < ch; k++) mm |= cell_rows[y + k];
				u32 f = ~mm;
				for (int k = 1; k < cw; k++) f &= ~mm >> k;
				if (f) { bx = __builtin_ctz(f); break; }
			}
			if (bx >= 0) continue;
			memset(r, 0, sizeof(r));
			r[31][31] = ~0ull;
			for (int i = 0; i < nents; i++) {
				u64 v = ((u64)ents[i].busy << 32) | ents[i].lru;
				for (int y = ents[i].ay; y < ents[i].ay + ents[i].ch; y++)
					for (int x = ents[i].ax; x < ents[i].ax + ents[i].cw; x++)
						r[y][x] = v;
			}
			int rx = -1, ry = -1;
			assert(brute_u64(r, cw, ch, &rx, &ry));
			int gx = -1, gy = -1;
			if (cw == 1 && ch == 1) {
				u32 best = ~0u;
				int best_pos = 0x7fffffff;
				for (int i = 0; i < nents; i++) {
					u32 v = ((u32)ents[i].busy << 31) | ents[i].lru;
					int pos = (ents[i].ay << 5) | ents[i].ax;
					if (v < best || (v == best && pos < best_pos)) {
						best = v;
						best_pos = pos;
					}
				}
				gx = best_pos & 31;
				gy = best_pos >> 5;
			} else {
				ps1_atlas_zero_free_u32(m.u32m, cell_rows);
				m.u32m[31][31] = ~0u;
				for (int i = 0; i < nents; i++)
					ps1_atlas_fill_u32_rect(m.u32m, ents[i].ax, ents[i].ay, ents[i].cw, ents[i].ch,
						((u32)ents[i].busy << 31) | ents[i].lru);
				if (cw == 2 && ch == 2) {
					int an = ps1_atlas_search_2x2_u32(m.u32m);
					gx = (s16)an;
					gy = an >> 16;
				} else {
					ps1_atlas_window_u32(m.u32m, cw, ch, &gx, &gy);
				}
			}
			assert(gx == rx && gy == ry);
			memset(m.u64m, 0, sizeof(m.u64m));
			m.u64m[31][31] = ~0ull;
			for (int i = 0; i < nents; i++)
				ps1_atlas_fill_u64_rect(m.u64m, ents[i].ax, ents[i].ay, ents[i].cw, ents[i].ch,
					((u64)ents[i].busy << 32) | ents[i].lru);
			int fx = -1, fy = -1;
			if (cw == 2 && ch == 2) {
				int an = ps1_atlas_search_2x2(m.u64m);
				fx = (s16)an;
				fy = an >> 16;
			} else {
				ps1_atlas_window_u64(m.u64m, cw, ch, &fx, &fy);
			}
			assert(fx == rx && fy == ry);
			for (int y = 0; y < CELLS; y++)
				for (int x = 0; x < CELLS; x++)
					if (rnd() & 1) m.u32m[y][x] = rnd();
		}
	}
}

int main(void)
{
	page_sz = (size_t)sysconf(_SC_PAGESIZE);
	u8 *in_slab = alloc_guard_slab();
	u8 *out_slab = alloc_guard_slab();
	fuzz_poly(50000, in_slab, out_slab);
	fuzz_emit(30000, in_slab, out_slab);
	fuzz_clip(50000, in_slab, out_slab);
	fuzz_atlas(800);
	puts("PICA clip/emit/pack/atlas guard-page fuzz: PASS");
	return 0;
}
