#include <string.h>

#include "fw_jpeg.h"

// Compact baseline DCT JPEG decoder (SOF0, 8-bit, 1 or 3 components, up to 2x2 subsampling)
// with streaming MCU-row downscale directly into <= max_dim x max_dim RGB565.
enum {
	JPG_MAX_COMP = 3,
	JPG_MAX_HUFF = 4,
	JPG_MAX_QT = 4,
};

typedef struct {
	uint8_t bits[17];
	uint8_t vals[256];
	int32_t maxcode[18];
	int32_t valptr[18];
	uint16_t mincode[18];
	bool valid;
} jpg_huff;

typedef struct {
	uint8_t id, hs, vs, qt;
	uint8_t dc_t, ac_t;
	int32_t dc_pred;
} jpg_comp;

typedef struct {
	const uint8_t *src;
	size_t len, pos;
	uint32_t bitbuf;
	int bitcnt;
	bool eof;

	unsigned width, height, ncomp;
	unsigned max_hs, max_vs;
	unsigned restart_interval;
	uint16_t qt[JPG_MAX_QT][64];
	bool qt_valid[JPG_MAX_QT];
	jpg_huff dc[JPG_MAX_HUFF], ac[JPG_MAX_HUFF];
	jpg_comp comp[JPG_MAX_COMP];
} jpg_dec;

static const uint8_t zigzag[64] = {
	0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
	12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
	35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
	58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

static uint16_t be16(const uint8_t *p)
{
	return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint8_t clamp_u8(int32_t v)
{
	if (v < 0) return 0;
	if (v > 255) return 255;
	return (uint8_t)v;
}

static uint16_t pack_rgb565(uint8_t r, uint8_t g, uint8_t b)
{
	return (uint16_t)(((uint16_t)(r >> 3) << 11) | ((uint16_t)(g >> 2) << 5) | (b >> 3));
}

static void huff_build(jpg_huff *h)
{
	uint32_t code = 0;
	int p = 0;
	for (int l = 1; l <= 16; ++l) {
		if (!h->bits[l]) {
			h->maxcode[l] = -1;
		} else {
			h->valptr[l] = p;
			h->mincode[l] = (uint16_t)code;
			p += h->bits[l];
			code += h->bits[l];
			h->maxcode[l] = (int32_t)code - 1;
		}
		code <<= 1;
	}
	h->valid = p <= 256;
}

static int next_byte(jpg_dec *d)
{
	if (d->pos >= d->len) {
		d->eof = true;
		return 0;
	}
	uint8_t b = d->src[d->pos++];
	if (b == 0xff) {
		while (d->pos < d->len && d->src[d->pos] == 0xff)
			++d->pos;
		if (d->pos >= d->len) {
			d->eof = true;
			return 0;
		}
		uint8_t next = d->src[d->pos++];
		if (next != 0x00) {
			d->pos -= 2; // Leave marker in stream
			d->eof = true;
			return 0;
		}
	}
	return b;
}

static int get_bits(jpg_dec *d, int n)
{
	while (d->bitcnt < n) {
		d->bitbuf = (d->bitbuf << 8) | (uint32_t)next_byte(d);
		d->bitcnt += 8;
	}
	d->bitcnt -= n;
	return (int)((d->bitbuf >> d->bitcnt) & ((1u << n) - 1u));
}

static int huff_decode(jpg_dec *d, const jpg_huff *h)
{
	int32_t code = 0;
	for (int l = 1; l <= 16; ++l) {
		code = (code << 1) | get_bits(d, 1);
		if (h->maxcode[l] >= 0 && code <= h->maxcode[l]) {
			int idx = h->valptr[l] + (code - (int32_t)h->mincode[l]);
			return idx >= 0 && idx < 256 ? h->vals[idx] : -1;
		}
	}
	return -1;
}

static int extend_bits(int v, int n)
{
	if (n <= 0) return 0;
	int vt = 1 << (n - 1);
	return v < vt ? v - ((1 << n) - 1) : v;
}

// Integer AAN / Loeffler-style separable 8x8 IDCT (Q12 fixed point).
static void idct_block(const int32_t in[64], uint8_t out[64])
{
	// Scaled cosine table: cos((2*x+1)*u*pi/16) * 2048 (with u=0 scaled by 1/sqrt(2))
	static const int16_t c[8][8] = {
		{ 1448, 2009, 1892, 1703, 1448, 1138,  784,  400 },
		{ 1448, 1703,  784, -400,-1448,-2009,-1892,-1138 },
		{ 1448, 1138, -784,-2009,-1448,  400, 1892, 1703 },
		{ 1448,  400,-1892,-1138, 1448, 1703, -784,-2009 },
		{ 1448, -400,-1892, 1138, 1448,-1703, -784, 2009 },
		{ 1448,-1138, -784, 2009,-1448, -400, 1892,-1703 },
		{ 1448,-1703,  784,  400,-1448, 2009,-1892, 1138 },
		{ 1448,-2009, 1892,-1703, 1448,-1138,  784, -400 },
	};
	int32_t tmp[64];
	for (int y = 0; y < 8; ++y) {
		const int32_t *row = in + y * 8;
		for (int x = 0; x < 8; ++x) {
			int32_t sum = 0;
			for (int u = 0; u < 8; ++u)
				sum += row[u] * c[x][u];
			tmp[y * 8 + x] = (sum + 1024) >> 11;
		}
	}
	for (int x = 0; x < 8; ++x) {
		for (int y = 0; y < 8; ++y) {
			int32_t sum = 0;
			for (int v = 0; v < 8; ++v)
				sum += tmp[v * 8 + x] * c[y][v];
			out[y * 8 + x] = clamp_u8(((sum + 8192) >> 14) + 128);
		}
	}
}

static bool decode_block(jpg_dec *d, jpg_comp *comp, uint8_t out[64])
{
	int32_t coef[64];
	memset(coef, 0, sizeof(coef));
	const uint16_t *qt = d->qt[comp->qt];
	const jpg_huff *dh = &d->dc[comp->dc_t];
	const jpg_huff *ah = &d->ac[comp->ac_t];
	if (!dh->valid || !ah->valid)
		return false;

	int s = huff_decode(d, dh);
	if (d->eof || s < 0 || s > 11)
		return false;
	int diff = s ? extend_bits(get_bits(d, s), s) : 0;
	if (d->eof)
		return false;
	comp->dc_pred += diff;
	coef[0] = comp->dc_pred * (int32_t)qt[0];

	for (int k = 1; k < 64;) {
		int rs = huff_decode(d, ah);
		if (d->eof || rs < 0)
			return false;
		if (rs == 0)
			break;
		int r = rs >> 4;
		int sz = rs & 0x0f;
		if (sz == 0) {
			if (r == 15) {
				k += 16;
				continue;
			}
			break;
		}
		k += r;
		if (k >= 64)
			return false;
		int val = extend_bits(get_bits(d, sz), sz);
		if (d->eof)
			return false;
		coef[zigzag[k]] = val * (int32_t)qt[zigzag[k]];
		++k;
	}
	idct_block(coef, out);
	return !d->eof;
}

static bool parse_headers(jpg_dec *d)
{
	if (d->len < 4 || d->src[0] != 0xff || d->src[1] != 0xd8)
		return false;
	d->pos = 2;
	bool have_sof = false;
	while (d->pos + 2 <= d->len) {
		if (d->src[d->pos] != 0xff)
			return false;
		while (d->pos < d->len && d->src[d->pos] == 0xff)
			++d->pos;
		if (d->pos >= d->len)
			return false;
		uint8_t marker = d->src[d->pos++];
		if (marker == 0xd9)
			return false;
		if (marker == 0x01 || (marker >= 0xd0 && marker <= 0xd7))
			continue;
		if (d->pos + 2 > d->len)
			return false;
		unsigned seg_len = be16(d->src + d->pos);
		if (seg_len < 2 || d->pos + seg_len > d->len)
			return false;
		const uint8_t *p = d->src + d->pos + 2;
		unsigned payload = seg_len - 2;
		d->pos += seg_len;

		if (marker == 0xdb) { // DQT
			unsigned i = 0;
			while (i < payload) {
				uint8_t pq_tq = p[i++];
				unsigned pq = pq_tq >> 4, tq = pq_tq & 0x0f;
				if (tq >= JPG_MAX_QT || pq > 1)
					return false;
				unsigned need = pq ? 128u : 64u;
				if (i + need > payload)
					return false;
				for (unsigned k = 0; k < 64u; ++k)
					d->qt[tq][zigzag[k]] = pq ? be16(p + i + 2 * k) : p[i + k];
				d->qt_valid[tq] = true;
				i += need;
			}
		} else if (marker == 0xc4) { // DHT
			unsigned i = 0;
			while (i < payload) {
				if (i + 17 > payload)
					return false;
				uint8_t tc_th = p[i++];
				unsigned tc = tc_th >> 4, th = tc_th & 0x0f;
				if (tc > 1 || th >= JPG_MAX_HUFF)
					return false;
				jpg_huff *h = tc ? &d->ac[th] : &d->dc[th];
				unsigned sum = 0;
				h->bits[0] = 0;
				for (unsigned l = 1; l <= 16; ++l) {
					h->bits[l] = p[i++];
					sum += h->bits[l];
				}
				if (sum > 256 || i + sum > payload)
					return false;
				memcpy(h->vals, p + i, sum);
				i += sum;
				huff_build(h);
			}
		} else if (marker == 0xdd) { // DRI
			if (payload != 2)
				return false;
			d->restart_interval = be16(p);
		} else if (marker == 0xc0) { // SOF0 baseline
			if (payload < 6 || p[0] != 8)
				return false;
			d->height = be16(p + 1);
			d->width = be16(p + 3);
			d->ncomp = p[5];
			if (!d->width || !d->height || d->width > BB_FW_IMG_MAX_DIM ||
			    d->height > BB_FW_IMG_MAX_DIM || (d->ncomp != 1 && d->ncomp != 3) ||
			    payload != 6 + 3 * d->ncomp)
				return false;
			d->max_hs = d->max_vs = 1;
			for (unsigned c = 0; c < d->ncomp; ++c) {
				d->comp[c].id = p[6 + 3 * c];
				d->comp[c].hs = p[7 + 3 * c] >> 4;
				d->comp[c].vs = p[7 + 3 * c] & 0x0f;
				d->comp[c].qt = p[8 + 3 * c];
				if (d->comp[c].hs < 1 || d->comp[c].hs > 2 ||
				    d->comp[c].vs < 1 || d->comp[c].vs > 2 ||
				    d->comp[c].qt >= JPG_MAX_QT)
					return false;
				if (d->comp[c].hs > d->max_hs) d->max_hs = d->comp[c].hs;
				if (d->comp[c].vs > d->max_vs) d->max_vs = d->comp[c].vs;
			}
			have_sof = true;
		} else if (marker == 0xc2) {
			return false; // Progressive JPEG unsupported
		} else if (marker == 0xda) { // SOS
			if (!have_sof || payload < 1 + 2 * d->ncomp + 3 || p[0] != d->ncomp)
				return false;
			for (unsigned c = 0; c < d->ncomp; ++c) {
				uint8_t cid = p[1 + 2 * c];
				uint8_t td_ta = p[2 + 2 * c];
				unsigned dc_t = td_ta >> 4, ac_t = td_ta & 0x0f;
				if (dc_t >= JPG_MAX_HUFF || ac_t >= JPG_MAX_HUFF)
					return false;
				bool found = false;
				for (unsigned j = 0; j < d->ncomp; ++j) {
					if (d->comp[j].id == cid) {
						d->comp[j].dc_t = (uint8_t)dc_t;
						d->comp[j].ac_t = (uint8_t)ac_t;
						found = true;
						break;
					}
				}
				if (!found)
					return false;
			}
			for (unsigned c = 0; c < d->ncomp; ++c)
				if (!d->qt_valid[d->comp[c].qt])
					return false;
			return true;
		}
	}
	return false;
}

static bool skip_restart(jpg_dec *d)
{
	d->bitbuf = 0;
	d->bitcnt = 0;
	d->eof = false;
	for (unsigned c = 0; c < d->ncomp; ++c)
		d->comp[c].dc_pred = 0;
	while (d->pos + 1 < d->len && d->src[d->pos] == 0xff) {
		uint8_t m = d->src[d->pos + 1];
		if (m >= 0xd0 && m <= 0xd7) {
			d->pos += 2;
			return true;
		}
		if (m == 0xff) {
			++d->pos;
			continue;
		}
		break;
	}
	return false;
}

bool fw_jpeg_decode_rgb565(const uint8_t *data, size_t size, unsigned max_dim,
	bb_fw_alloc_fn alloc, bb_fw_dealloc_fn dealloc,
	uint16_t **out_pixels, unsigned *out_w, unsigned *out_h)
{
	if (!data || !size || size > BB_FW_IMG_MAX_BYTES || !max_dim || max_dim > 256 ||
	    !alloc || !dealloc || !out_pixels || !out_w || !out_h)
		return false;

	jpg_dec *d = alloc(sizeof(*d));
	if (!d)
		return false;
	memset(d, 0, sizeof(*d));
	d->src = data;
	d->len = size;
	if (!parse_headers(d)) {
		dealloc(d);
		return false;
	}

	unsigned ow = d->width, oh = d->height;
	if (ow > max_dim || oh > max_dim) {
		if (ow >= oh) {
			oh = (oh * max_dim + ow / 2u) / ow;
			ow = max_dim;
		} else {
			ow = (ow * max_dim + oh / 2u) / oh;
			oh = max_dim;
		}
		if (!ow) ow = 1;
		if (!oh) oh = 1;
	}

	size_t accum_n = (size_t)ow * oh;
	uint32_t *acc_r = alloc(accum_n * sizeof(uint32_t));
	uint32_t *acc_g = alloc(accum_n * sizeof(uint32_t));
	uint32_t *acc_b = alloc(accum_n * sizeof(uint32_t));
	uint32_t *acc_n = alloc(accum_n * sizeof(uint32_t));
	uint16_t *out = alloc(accum_n * sizeof(uint16_t));
	if (!acc_r || !acc_g || !acc_b || !acc_n || !out) {
		dealloc(acc_r); dealloc(acc_g); dealloc(acc_b); dealloc(acc_n); dealloc(out);
		dealloc(d);
		return false;
	}
	memset(acc_r, 0, accum_n * sizeof(uint32_t));
	memset(acc_g, 0, accum_n * sizeof(uint32_t));
	memset(acc_b, 0, accum_n * sizeof(uint32_t));
	memset(acc_n, 0, accum_n * sizeof(uint32_t));

	unsigned mcu_w = d->max_hs * 8u, mcu_h = d->max_vs * 8u;
	unsigned mcu_cols = (d->width + mcu_w - 1u) / mcu_w;
	unsigned mcu_rows = (d->height + mcu_h - 1u) / mcu_h;
	unsigned rst_left = d->restart_interval;

	uint8_t blocks[JPG_MAX_COMP][4][64];
	bool ok = true;

	for (unsigned my = 0; my < mcu_rows && ok; ++my) {
		for (unsigned mx = 0; mx < mcu_cols && ok; ++mx) {
			for (unsigned c = 0; c < d->ncomp && ok; ++c) {
				unsigned nb = (unsigned)d->comp[c].hs * d->comp[c].vs;
				for (unsigned b = 0; b < nb && ok; ++b)
					ok = decode_block(d, &d->comp[c], blocks[c][b]);
			}
			if (!ok)
				break;

			unsigned base_x = mx * mcu_w, base_y = my * mcu_h;
			for (unsigned py = 0; py < mcu_h; ++py) {
				unsigned iy = base_y + py;
				if (iy >= d->height)
					break;
				unsigned oy = (iy * oh) / d->height;
				for (unsigned px = 0; px < mcu_w; ++px) {
					unsigned ix = base_x + px;
					if (ix >= d->width)
						break;
					unsigned ox = (ix * ow) / d->width;
					unsigned c0x = (px * d->comp[0].hs) / d->max_hs;
					unsigned c0y = (py * d->comp[0].vs) / d->max_vs;
					int32_t yv = blocks[0][(c0y >> 3) * d->comp[0].hs + (c0x >> 3)][((c0y & 7) << 3) | (c0x & 7)];
					uint8_t r, g, b;
					if (d->ncomp == 1) {
						r = g = b = (uint8_t)yv;
					} else {
						unsigned c1x = (px * d->comp[1].hs) / d->max_hs;
						unsigned c1y = (py * d->comp[1].vs) / d->max_vs;
						unsigned c2x = (px * d->comp[2].hs) / d->max_hs;
						unsigned c2y = (py * d->comp[2].vs) / d->max_vs;
						int32_t cb = (int32_t)blocks[1][(c1y >> 3) * d->comp[1].hs + (c1x >> 3)][((c1y & 7) << 3) | (c1x & 7)] - 128;
						int32_t cr = (int32_t)blocks[2][(c2y >> 3) * d->comp[2].hs + (c2x >> 3)][((c2y & 7) << 3) | (c2x & 7)] - 128;
						r = clamp_u8(yv + ((359 * cr + 128) >> 8));
						g = clamp_u8(yv - ((88 * cb + 183 * cr + 128) >> 8));
						b = clamp_u8(yv + ((454 * cb + 128) >> 8));
					}
					size_t idx = (size_t)oy * ow + ox;
					acc_r[idx] += r;
					acc_g[idx] += g;
					acc_b[idx] += b;
					++acc_n[idx];
				}
			}

			if (d->restart_interval) {
				if (--rst_left == 0 && (mx + 1 < mcu_cols || my + 1 < mcu_rows)) {
					if (!skip_restart(d)) {
						ok = false;
						break;
					}
					rst_left = d->restart_interval;
				}
			}
		}
	}

	if (d->eof)
		ok = false;

	if (ok) {
		for (size_t i = 0; i < accum_n; ++i) {
			uint32_t n = acc_n[i] ? acc_n[i] : 1u;
			out[i] = pack_rgb565((uint8_t)(acc_r[i] / n),
				(uint8_t)(acc_g[i] / n), (uint8_t)(acc_b[i] / n));
		}
		*out_pixels = out;
		*out_w = ow;
		*out_h = oh;
	} else {
		dealloc(out);
	}
	dealloc(acc_r); dealloc(acc_g); dealloc(acc_b); dealloc(acc_n);
	dealloc(d);
	return ok;
}

bool fw_rgb565_to_icon(const uint16_t *src, unsigned sw, unsigned sh,
	uint16_t dst[BB_FORWARDER_ICON_PIXELS], bool crop)
{
	if (!src || !dst || !sw || !sh || sw > BB_FW_IMG_MAX_DIM || sh > BB_FW_IMG_MAX_DIM)
		return false;
	const unsigned n = BB_FORWARDER_ICON_WIDTH;
	unsigned src_w = sw, src_h = sh, dst_w = n, dst_h = n;
	if (sw > sh) {
		if (crop) src_w = sh;
		else dst_h = (sh * n + sw - 1u) / sw;
	} else if (sh > sw) {
		if (crop) src_h = sw;
		else dst_w = (sw * n + sh - 1u) / sh;
	}
	unsigned x0 = (n - dst_w) / 2u, y0 = (n - dst_h) / 2u;
	unsigned sx0 = (sw - src_w) / 2u, sy0 = (sh - src_h) / 2u;
	for (unsigned y = 0; y < n; ++y) {
		for (unsigned x = 0; x < n; ++x) {
			unsigned cx = x < x0 ? 0 : (x - x0 >= dst_w ? dst_w - 1u : x - x0);
			unsigned cy = y < y0 ? 0 : (y - y0 >= dst_h ? dst_h - 1u : y - y0);
			unsigned sx = sx0 + (2u * cx + 1u) * src_w / (2u * dst_w);
			unsigned sy = sy0 + (2u * cy + 1u) * src_h / (2u * dst_h);
			if (sx >= sw) sx = sw - 1u;
			if (sy >= sh) sy = sh - 1u;
			dst[y * n + x] = src[sy * sw + sx];
		}
	}
	return true;
}

void fw_rgba_u32_to_rgb565(const uint32_t *src, uint16_t *dst, unsigned count)
{
	if (!src || !dst)
		return;
	for (unsigned i = 0; i < count; ++i) {
		uint32_t c = src[i];
		uint8_t r = (uint8_t)(c >> 24);
		uint8_t g = (uint8_t)(c >> 16);
		uint8_t b = (uint8_t)(c >> 8);
		dst[i] = pack_rgb565(r, g, b);
	}
}
