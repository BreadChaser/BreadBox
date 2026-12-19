/* Identify a retail strip and retain only pixels used by a generated front. */
#include "box_fallback.h"
#ifdef BB_RESIDENT_MODULE_BUILD
#define box_front_strap_extract mod_box_front_strap_extract
void *mod_box_alloc(size_t bytes);
void mod_box_free(void *ptr);
#define malloc mod_box_alloc
#define free mod_box_free
#endif
#if defined(BB_RESIDENT_MODULE_BUILD) && defined(__arm__)
#include "mod_libc.h"
#else
#include <stdlib.h>
#include <string.h>
#endif

static double box_abs_double(double x) { return x < 0.0 ? -x : x; }

typedef struct { int sat_max, light_min, light_max; } box_fallback_class;
typedef struct {
	int frac, band_min, y0, y1;
	box_fallback_class band, ink;
} box_fallback_recipe;

static int R(uint32_t c) { return c >> 24; }
static int G(uint32_t c) { return c >> 16 & 255; }
static int B(uint32_t c) { return c >> 8 & 255; }
static int luma(uint32_t c) { return (R(c) * 54 + G(c) * 183 + B(c) * 19) >> 8; }

static bool in_class(const box_fallback_class *range, uint32_t c)
{
	int r = R(c), g = G(c), b = B(c);
	int high = r > g ? r : g, low = r < g ? r : g;
	if (b > high) high = b;
	if (b < low) low = b;
	int light = (high + low) / 2;
	return high - low <= range->sat_max && light >= range->light_min && light <= range->light_max;
}
static bool strap_px(const box_fallback_recipe *r, uint32_t c) { return in_class(&r->band, c) || in_class(&r->ink, c); }

static int diff(uint32_t a, uint32_t b) { return abs(R(a) - R(b)) + abs(G(a) - G(b)) + abs(B(a) - B(b)); }
/* the commonest colour (4 bits a channel) of a block, and how many of its pixels have it */
static uint32_t mode_of(const uint32_t *px, int stride, int x0, int x1, int y0, int y1, long *count, long *all)
{
	uint16_t *bins = malloc(4096 * sizeof(*bins));
	*all = *count = 0;
	if (!bins) return 0;
	memset(bins, 0, 4096 * sizeof(*bins));
	int best = 0;
	for (int y = y0; y < y1; y++)
		for (int x = x0; x < x1; x++) {
			uint32_t c = px[y * stride + x];
			int k = (R(c) >> 4) << 8 | (G(c) >> 4) << 4 | B(c) >> 4;
			if (++bins[k] > bins[best]) best = k;
			(*all)++;
		}
	*count = bins[best];
	free(bins);
	return (uint32_t)(best >> 8) * 17 << 24 | (uint32_t)(best >> 4 & 15) * 17 << 16 |
	       (uint32_t)(best & 15) * 17 << 8 | 255;
}

static bool box_fallback_strap_ok(const box_fallback_recipe *r, const uint32_t *px, int w, int h, int stride, int *strap_w)
{
	if (!r || !px || w < 32 || h < 32) return false;
	int want = w * r->frac / 1000, lo = want - w / 20, hi = want + w / 20, y0 = h * r->y0 / 1000, y1 = h * r->y1 / 1000;
	if (lo < 4) lo = 4;
	if (hi > w - 3) hi = w - 3;
	if (y1 - y0 < 16) return false;
	/* 1. a straight printed edge near where the recipe puts the strap: the column where the most rows change colour */
	int best = -1, best_rows = 0;
	for (int x = lo; x <= hi; x++) {
		int rows = 0;
		for (int y = y0; y < y1; y++) rows += diff(px[y * stride + x - 1], px[y * stride + x + 1]) > 60;
		if (rows > best_rows) { best_rows = rows; best = x; }
	}
	if (best < 0 || best_rows * 100 < (y1 - y0) * 70) return false;
	/* 2. the strap's own colour is the commonest in it, of the recipe's kind, and the same at the top and the foot */
	int x1 = best - 1, third = (y1 - y0) / 3;
	long n, all, nt, at, nb, ab;
	uint32_t band = mode_of(px, stride, 1, x1, y0, y1, &n, &all);
	uint32_t top = mode_of(px, stride, 1, x1, y0, y0 + third, &nt, &at), foot = mode_of(px, stride, 1, x1, y1 - third, y1, &nb, &ab);
	/* (on a silver strip the printed name can outweigh the silver: either is the strip) */
	if (!all || !at || !ab || n * 100 < all * 10 || !strap_px(r, band) || !strap_px(r, top) || !strap_px(r, foot)) return false;
	/* the strap's own colour (not only its lettering) covers a good part of it */
	long own = 0;
	for (int y = y0; y < y1; y++) for (int x = 1; x < x1; x++) own += in_class(&r->band, px[y * stride + x]);
	if (own * 100 < all * r->band_min) return false;
	/* 3. the art side of the edge is not the strap's colour (a dark scene beside a black strap is not a strap) */
	long same = 0, rows = 0;
	for (int y = y0; y < y1; y++, rows++) same += diff(px[y * stride + best + 2], band) < 40;
	if (same * 100 > rows * 50) return false;
	if (strap_w) *strap_w = best;
	return true;
}

static bool box_fallback_strap_edges(const uint32_t *px, int w, int h, int stride, int sw, uint8_t *edge)
{
	/* Per row: past the printed name the silver band runs on, brightens in its highlight, then shades down into a dark
	 * rim; the art starts right after the rim. From the band's brightest point, follow the shading down while it stays
	 * grey and keeps falling (or level); the art begins where colour appears, the brightness jumps back up, or it
	 * turns near-black. */
	int x0 = sw + 3, lo = w * 15 / 100, hi = w * 32 / 100, peakto = sw + w * 12 / 100;
	if (hi > w - 2) hi = w - 2;
	if (peakto > hi) peakto = hi;
	int *raw = malloc(sizeof(int) * (size_t)h);
	if (!raw) return false;
	for (int y = 0; y < h; y++) {
		const uint32_t *row = px + y * stride;
		/* up the band's highlight (level or brighter, grey), then down its rim */
		int x = x0;
		while (x + 1 <= peakto) {
			uint32_t n = row[x + 1];
			int ch = abs(R(n) - G(n)) > abs(G(n) - B(n)) ? abs(R(n) - G(n)) : abs(G(n) - B(n));
			if (abs(R(n) - B(n)) > ch) ch = abs(R(n) - B(n));
			if (ch > 30 || luma(n) < luma(row[x]) - 4 || luma(n) < 25) break;
			x++;
		}
		while (x + 1 <= hi) {
			uint32_t n = row[x + 1];
			int ch = abs(R(n) - G(n)) > abs(G(n) - B(n)) ? abs(R(n) - G(n)) : abs(G(n) - B(n));
			if (abs(R(n) - B(n)) > ch) ch = abs(R(n) - B(n));
			if (ch > 30 || luma(n) > luma(row[x]) + 12 || luma(n) < 25) break;
			x++;
		}
		raw[y] = x + 1;
	}
	/* one smooth printed curve: x = c0 + c1 t + c2 t^2 (t = y / h), fitted twice, the second time without rows more
	 * than 3 columns off the first fit */
	double c0 = sw, c1 = 0, c2 = 0;
	for (int pass = 0; pass < 2; pass++) {
		double S[5] = { 0 }, T[3] = { 0 };
		for (int y = h / 10; y < h - h / 20; y++) {   /* the top tenth holds the strip's corner mark */
			double t = (double)y / h, xv = raw[y];
			if (pass && box_abs_double(xv - (c0 + c1 * t + c2 * t * t)) > 3) continue;
			double q = 1;
			for (int k = 0; k < 5; k++) { S[k] += q; if (k < 3) T[k] += q * xv; q *= t; }
		}
		double m[3][4] = { { S[0], S[1], S[2], T[0] }, { S[1], S[2], S[3], T[1] }, { S[2], S[3], S[4], T[2] } };
		for (int i = 0; i < 3; i++) {
			int piv = i;
			for (int r2 = i + 1; r2 < 3; r2++) if (box_abs_double(m[r2][i]) > box_abs_double(m[piv][i])) piv = r2;
			if (box_abs_double(m[piv][i]) < 1e-12) { free(raw); return false; }
			for (int k = 0; k < 4; k++) { double t = m[i][k]; m[i][k] = m[piv][k]; m[piv][k] = t; }
			for (int r2 = 0; r2 < 3; r2++) if (r2 != i) { double f = m[r2][i] / m[i][i]; for (int k = 0; k < 4; k++) m[r2][k] -= f * m[i][k]; }
		}
		c0 = m[0][3] / m[0][0]; c1 = m[1][3] / m[1][1]; c2 = m[2][3] / m[2][2];
	}
	/* refuse a cover whose rows do not follow one curve (art that looks like the band) or whose curve leaves the band's
	 * place: the drawn strip is better than a wrong cut */
	double err = 0;
	int counted = 0;
	for (int y = h / 10; y < h - h / 20; y++) {
		double t = (double)y / h, d = raw[y] - (c0 + c1 * t + c2 * t * t);
		if (box_abs_double(d) <= 3) { err += d * d; counted++; }
	}
	int rows = h - h / 10 - h / 20;
	bool ok = counted * 100 >= rows * 80 && counted && err <= counted * 2.56;
	for (int y = 0; y < h && ok; y++) {
		double t = (double)y / h;
		int v = (int)(c0 + c1 * t + c2 * t * t + .5);
		if (v < lo || v > hi) ok = false;
		edge[y] = (uint8_t)(v < 255 ? v : 255);
	}
	free(raw);
	return ok;
}

box_front_strap *box_front_strap_extract(box_front_style style, const uint32_t *pixels, int w, int h)
{
	static const box_fallback_recipe jewel = { 150, 55, 40, 760, { 255, 0, 40 }, { 60, 150, 255 } };
	static const box_fallback_recipe carton = { 135, 25, 150, 800, { 80, 110, 255 }, { 90, 0, 100 } };
	if ((style != BOX_FRONT_JEWEL && style != BOX_FRONT_CARTON) || w < 64 || h < 64 ||
	    w > BOX_FRONT_EDGE || h > BOX_FRONT_EDGE) return NULL;
	int width;
	if (!box_fallback_strap_ok(style == BOX_FRONT_CARTON ? &carton : &jewel, pixels, w, h, w, &width))
		return NULL;

	uint8_t edges[BOX_FRONT_EDGE];
	int rows = h;
	if (style == BOX_FRONT_CARTON) {
		if (!box_fallback_strap_edges(pixels, w, h, w, width, edges)) return NULL;
		for (int y = 0; y < h; y++)
			if (edges[y] > width) width = edges[y];
	} else {
		// Never store the rating. If its top is ambiguous, stop at the recipe boundary.
		rows = h * jewel.y1 / 1000;
		for (int y = h * 2 / 3; y < rows; y++) {
			int lit = 0;
			for (int x = 2; x < width - 2; x++) lit += luma(pixels[y * w + x]) > 120;
			if (lit * 10 >= (width - 4) * 7) {
				rows = y - 2;
				break;
			}
		}
		memset(edges, width, h);
	}

	box_front_strap *strip = malloc(sizeof(*strip) + (size_t)width * rows * sizeof(uint32_t));
	if (!strip) return NULL;
	*strip = (box_front_strap){ .cover_width = w, .height = h, .width = width, .rows = rows,
	                            .foot = pixels[(rows - 1) * w + 2] };
	memcpy(strip->edge, edges, h);
	for (int y = 0; y < rows; y++)
		memcpy(strip->pixels + y * width, pixels + y * w, edges[y] * sizeof(uint32_t));
	return strip;
}
