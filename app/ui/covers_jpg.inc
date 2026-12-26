/* Self-contained, hardened JPEG decoder for user covers (SOF0/SOF1/SOF2).
 * Included by app/ui/covers_png.c; shares accumulate() and average().
 * - Baseline/extended sequential JPEGs stream MCU-row by MCU-row into accumulate()
 *   using only a few dozen KiB of scratch RAM up to 4096x4096.
 * - Progressive JPEGs (SOF2) are capped at 4 MiB of coefficient memory to protect
 *   Old 3DS RAM.
 * - Zero static mutable state; caps file size at 68 MiB and dimensions at 4096x4096. */

#ifndef BB_IMG_CODE
#define BB_IMG_CODE
#endif
#ifndef BB_IMG_CONST
#define BB_IMG_CONST
#endif

#ifndef BB_COVER_MAX_FILE
#define BB_COVER_MAX_FILE (68u * 1024u * 1024u)
#endif
#ifndef BB_COVER_MAX_DIM
#define BB_COVER_MAX_DIM  4096u
#endif
#define BB_JPG_MAX_PROG_BYTES (4u * 1024u * 1024u)
#define BB_JPG_BUF_SIZE       4096u

BB_IMG_CONST static const unsigned char jpg_zigzag[64] = {
	 0,  1,  8, 16,  9,  2,  3, 10,
	17, 24, 32, 25, 18, 11,  4,  5,
	12, 19, 26, 33, 40, 48, 41, 34,
	27, 20, 13,  6,  7, 14, 21, 28,
	35, 42, 49, 56, 57, 50, 43, 36,
	29, 22, 15, 23, 30, 37, 44, 51,
	58, 59, 52, 45, 38, 31, 39, 46,
	53, 60, 61, 54, 47, 55, 62, 63
};

typedef struct {
	unsigned char counts[16];
	unsigned char vals[256];
	unsigned mincode[17];
	unsigned maxcode[17];
	unsigned valoffset[17];
	uint16_t fast[256]; /* (sym << 8) | len, 0 = miss */
	bool valid;
} jpg_huff_t;

typedef struct {
	int id;
	int h, v;
	int qtid;
	int dc_tid, ac_tid;
	int pred;
	int bw, bh;
	int stride;
	int16_t *coef; /* progressive only */
} jpg_comp_t;

typedef struct {
	const unsigned char *data;
	size_t len, pos;
	FILE *file;
	unsigned char buf[BB_JPG_BUF_SIZE];
	size_t bpos, bend;
	bool eof;

	uint32_t bits;
	int nbits;
	int pad_bits;
	int marker;
	bool bad;

	int sof;
	int w, h;
	int nf;
	int max_h, max_v;
	int mcu_w, mcu_h;
	int mcus_x, mcus_y;
	int dri;
	int ss, se, ah, al;
	int eob_run;
	int ns;
	int scan_comp[3];
	int todo_rst;

	uint16_t qt[4][64];
	bool qt_valid[4];
	jpg_huff_t dc[4], ac[4];
	jpg_comp_t comp[3];
	const int *stop;
	unsigned edge;
} jpg_t;

BB_IMG_CODE static int jpg_byte(jpg_t *j)
{
	if (j->file) {
		if (j->bpos >= j->bend) {
			if (scan_stopped(j->stop)) { j->eof = true; return -1; }
			j->bend = fread(j->buf, 1, sizeof(j->buf), j->file);
			j->bpos = 0;
			if (!j->bend) { j->eof = true; return -1; }
		}
		return j->buf[j->bpos++];
	}
	if (j->pos >= j->len) { j->eof = true; return -1; }
	return j->data[j->pos++];
}

BB_IMG_CODE static bool jpg_skip(jpg_t *j, size_t n)
{
	while (n > 0) {
		if (!j->file) {
			if (n > j->len - j->pos) { j->eof = true; return false; }
			j->pos += n;
			return true;
		}
		size_t avail = j->bend - j->bpos;
		if (avail >= n) { j->bpos += n; return true; }
		n -= avail;
		j->bpos = j->bend;
		if (n >= sizeof(j->buf)) {
			if (fseek(j->file, (long)n, SEEK_CUR) != 0) { j->eof = true; return false; }
			return true;
		}
		if (jpg_byte(j) < 0) return false;
		n--;
	}
	return true;
}

BB_IMG_CODE static int jpg_next_marker(jpg_t *j)
{
	if (j->marker) {
		int m = j->marker;
		j->marker = 0;
		return m;
	}
	int c = jpg_byte(j);
	while (c >= 0 && c != 0xff) c = jpg_byte(j);
	while (c == 0xff) c = jpg_byte(j);
	return c;
}

BB_IMG_CODE static int jpg_u16(jpg_t *j)
{
	int hi = jpg_byte(j), lo = jpg_byte(j);
	if (hi < 0 || lo < 0) return -1;
	return (hi << 8) | lo;
}

BB_IMG_CODE static void jpg_bit_reset(jpg_t *j)
{
	j->bits = 0;
	j->nbits = 0;
	j->pad_bits = 0;
}

BB_IMG_CODE static void jpg_bit_fill(jpg_t *j)
{
	while (j->nbits <= 24) {
		if (j->marker) {
			j->bits <<= 8;
			j->nbits += 8;
			j->pad_bits += 8;
			continue;
		}
		int b = jpg_byte(j);
		if (b < 0) {
			j->marker = 0xd9;
			j->bits <<= 8;
			j->nbits += 8;
			j->pad_bits += 8;
			continue;
		}
		if (b == 0xff) {
			int n;
			do { n = jpg_byte(j); } while (n == 0xff);
			if (n == 0) {
				b = 0xff;
			} else if (n < 0) {
				j->marker = 0xd9;
				j->bits <<= 8;
				j->nbits += 8;
				j->pad_bits += 8;
				continue;
			} else {
				j->marker = n;
				j->bits <<= 8;
				j->nbits += 8;
				j->pad_bits += 8;
				continue;
			}
		}
		j->bits = (j->bits << 8) | (uint32_t)b;
		j->nbits += 8;
	}
}

BB_IMG_CODE static unsigned jpg_peek_bits(jpg_t *j, int n)
{
	if (j->nbits < n) jpg_bit_fill(j);
	return (j->bits >> (j->nbits - n)) & ((1u << n) - 1u);
}

BB_IMG_CODE static void jpg_drop_bits(jpg_t *j, int n)
{
	j->nbits -= n;
	if (j->nbits < j->pad_bits) { j->bad = true; }
	if (j->nbits < 0) { j->nbits = 0; }
}

BB_IMG_CODE static int jpg_get_bits(jpg_t *j, int n)
{
	if (!n) return 0;
	unsigned v = jpg_peek_bits(j, n);
	jpg_drop_bits(j, n);
	return (int)v;
}

BB_IMG_CODE static int jpg_extend(int v, int n)
{
	if (n <= 0) return 0;
	int vt = 1 << (n - 1);
	return v < vt ? v - ((1 << n) - 1) : v;
}

BB_IMG_CODE static int jpg_huff_decode(jpg_t *j, const jpg_huff_t *h)
{
	if (!h->valid) { j->bad = true; return -1; }
	if (j->nbits < 16) jpg_bit_fill(j);
	unsigned p8 = (j->bits >> (j->nbits - 8)) & 0xffu;
	uint16_t fast = h->fast[p8];
	if (fast) {
		jpg_drop_bits(j, fast & 0xff);
		return fast >> 8;
	}
	unsigned code = p8;
	for (int len = 9; len <= 16; len++) {
		code = (code << 1) | ((j->bits >> (j->nbits - len)) & 1u);
		if (h->counts[len - 1] && code <= h->maxcode[len]) {
			unsigned idx = h->valoffset[len] + code - h->mincode[len];
			if (idx >= 256u) { j->bad = true; return -1; }
			jpg_drop_bits(j, len);
			return h->vals[idx];
		}
	}
	j->bad = true;
	return -1;
}

BB_IMG_CODE static bool jpg_parse_dqt(jpg_t *j)
{
	int len = jpg_u16(j);
	if (len < 2) return false;
	len -= 2;
	while (len > 0) {
		int pq_tq = jpg_byte(j);
		if (pq_tq < 0) return false;
		len--;
		int prec = pq_tq >> 4, tq = pq_tq & 15;
		if (tq > 3 || (prec != 0 && prec != 1)) return false;
		int need = prec ? 128 : 64;
		if (len < need) return false;
		for (int i = 0; i < 64; i++) {
			int v = prec ? jpg_u16(j) : jpg_byte(j);
			if (v <= 0) return false;
			j->qt[tq][jpg_zigzag[i]] = (uint16_t)v;
		}
		j->qt_valid[tq] = true;
		len -= need;
	}
	return len == 0;
}

BB_IMG_CODE static bool jpg_huff_build(jpg_huff_t *h)
{
	memset(h->fast, 0, sizeof(h->fast));
	unsigned code = 0, idx = 0;
	for (int len = 1; len <= 16; len++) {
		h->mincode[len] = code;
		h->valoffset[len] = idx;
		unsigned cnt = h->counts[len - 1];
		if (idx + cnt > 256u) return false;
		if (code > (1u << len) || cnt > (1u << len) - code) return false;
		if (cnt) {
			if (len <= 8) {
				int shift = 8 - len;
				for (unsigned i = 0; i < cnt; i++) {
					unsigned base = (code + i) << shift;
					unsigned span = 1u << shift;
					uint16_t entry = (uint16_t)(((unsigned)h->vals[idx + i] << 8) | (unsigned)len);
					for (unsigned k = 0; k < span; k++)
						h->fast[base + k] = entry;
				}
			}
			h->maxcode[len] = code + cnt - 1u;
			code += cnt;
			idx += cnt;
		} else {
			h->maxcode[len] = 0;
		}
		code <<= 1;
	}
	h->valid = true;
	return true;
}

BB_IMG_CODE static bool jpg_parse_dht(jpg_t *j)
{
	int len = jpg_u16(j);
	if (len < 2) return false;
	len -= 2;
	while (len > 0) {
		if (len < 17) return false;
		int tc_th = jpg_byte(j);
		if (tc_th < 0) return false;
		int tc = tc_th >> 4, th = tc_th & 15;
		if (tc > 1 || th > 3) return false;
		jpg_huff_t *h = tc ? &j->ac[th] : &j->dc[th];
		memset(h, 0, sizeof(*h));
		unsigned total = 0;
		for (int i = 0; i < 16; i++) {
			int c = jpg_byte(j);
			if (c < 0) return false;
			h->counts[i] = (unsigned char)c;
			total += (unsigned)c;
		}
		len -= 17;
		if (total > 256u || (int)total > len) return false;
		for (unsigned i = 0; i < total; i++) {
			int v = jpg_byte(j);
			if (v < 0) return false;
			h->vals[i] = (unsigned char)v;
		}
		len -= (int)total;
		if (!jpg_huff_build(h)) return false;
	}
	return len == 0;
}

BB_IMG_CODE static bool jpg_parse_sof(jpg_t *j, int marker)
{
	if (j->nf != 0) return false;
	int len = jpg_u16(j);
	if (len < 8) return false;
	int p = jpg_byte(j), h = jpg_u16(j), w = jpg_u16(j), nf = jpg_byte(j);
	if (p != 8 || w < 1 || h < 1 || (unsigned)w > BB_COVER_MAX_DIM || (unsigned)h > BB_COVER_MAX_DIM)
		return false;
	if ((nf != 1 && nf != 3) || len != 8 + nf * 3) return false;
	j->sof = marker - 0xc0;
	j->w = w;
	j->h = h;
	j->nf = nf;
	j->max_h = j->max_v = 1;
	for (int i = 0; i < nf; i++) {
		int id = jpg_byte(j), hv = jpg_byte(j), tq = jpg_byte(j);
		if (id < 0 || hv < 0 || tq < 0 || tq > 3) return false;
		int sh = hv >> 4, sv = hv & 15;
		if ((sh != 1 && sh != 2 && sh != 4) || (sv != 1 && sv != 2)) return false;
		for (int k = 0; k < i; k++)
			if (j->comp[k].id == id) return false;
		j->comp[i].id = id;
		j->comp[i].h = sh;
		j->comp[i].v = sv;
		j->comp[i].qtid = tq;
		if (sh > j->max_h) j->max_h = sh;
		if (sv > j->max_v) j->max_v = sv;
	}
	if (nf == 1) {
		j->comp[0].h = 1;
		j->comp[0].v = 1;
		j->max_h = 1;
		j->max_v = 1;
	}
	for (int i = 0; i < nf; i++)
		if (j->max_h % j->comp[i].h != 0 || j->max_v % j->comp[i].v != 0) return false;
	j->mcu_w = j->max_h * 8;
	j->mcu_h = j->max_v * 8;
	j->mcus_x = (w + j->mcu_w - 1) / j->mcu_w;
	j->mcus_y = (h + j->mcu_h - 1) / j->mcu_h;
	for (int i = 0; i < nf; i++) {
		j->comp[i].bw = j->mcus_x * j->comp[i].h;
		j->comp[i].bh = j->mcus_y * j->comp[i].v;
		j->comp[i].stride = j->comp[i].bw;
	}
	return true;
}

BB_IMG_CODE static bool jpg_parse_sos(jpg_t *j)
{
	if (!j->nf) return false;
	int len = jpg_u16(j);
	if (len < 6) return false;
	int ns = jpg_byte(j);
	if (ns < 1 || ns > j->nf || len != 6 + ns * 2) return false;
	j->ns = ns;
	for (int i = 0; i < ns; i++) {
		int cs = jpg_byte(j), td_ta = jpg_byte(j);
		if (cs < 0 || td_ta < 0) return false;
		int found = -1;
		for (int k = 0; k < j->nf; k++)
			if (j->comp[k].id == cs) { found = k; break; }
		if (found < 0 || !j->qt_valid[j->comp[found].qtid]) return false;
		for (int k = 0; k < i; k++)
			if (j->scan_comp[k] == found) return false;
		int td = td_ta >> 4, ta = td_ta & 15;
		if (td > 3 || ta > 3) return false;
		j->comp[found].dc_tid = td;
		j->comp[found].ac_tid = ta;
		j->scan_comp[i] = found;
	}
	j->ss = jpg_byte(j);
	j->se = jpg_byte(j);
	int ah_al = jpg_byte(j);
	if (j->ss < 0 || j->se < 0 || ah_al < 0) return false;
	j->ah = ah_al >> 4;
	j->al = ah_al & 15;
	if (j->sof == 2) {
		if (j->ss > j->se || j->se > 63 || j->ah > 13 || j->al > 13) return false;
		if (j->ss == 0 && j->se != 0) return false;
		if (j->ss > 0 && ns != 1) return false;
	} else {
		if (ns != j->nf || j->ss != 0 || j->se != 63 || j->ah != 0 || j->al != 0) return false;
	}
	return true;
}

BB_IMG_CODE static void jpg_handle_restart(jpg_t *j, bool last_unit)
{
	if (!j->dri || last_unit) return;
	if (--j->todo_rst > 0) return;
	j->todo_rst = j->dri;
	for (int i = 0; i < j->nf; i++) j->comp[i].pred = 0;
	j->eob_run = 0;
	if (j->marker >= 0xd0 && j->marker <= 0xd7) {
		j->marker = 0;
	} else if (!j->marker) {
		int drop = j->nbits & 7;
		if (drop) j->nbits -= drop;
		int m = jpg_next_marker(j);
		if (m < 0xd0 || m > 0xd7)
			j->marker = m > 0 ? m : 0xd9;
	}
	jpg_bit_reset(j);
}

BB_IMG_CODE static bool jpg_decode_baseline_block(jpg_t *j, jpg_comp_t *c, int32_t out[64])
{
	memset(out, 0, 64 * sizeof(*out));
	int t = jpg_huff_decode(j, &j->dc[c->dc_tid]);
	if (t < 0 || t > 11 || j->bad) return false;
	int diff = t ? jpg_extend(jpg_get_bits(j, t), t) : 0;
	c->pred += diff;
	if (c->pred < -2048 || c->pred > 2047) return false;
	out[0] = (int32_t)c->pred * (int32_t)j->qt[c->qtid][0];

	const jpg_huff_t *ac = &j->ac[c->ac_tid];
	const uint16_t *qt = j->qt[c->qtid];
	for (int k = 1; k < 64; k++) {
		int rs = jpg_huff_decode(j, ac);
		if (rs < 0 || j->bad) return false;
		if (rs == 0) break;
		int r = rs >> 4, s = rs & 15;
		if (s == 0) {
			if (r == 15) { k += 15; continue; }
			break;
		}
		if (s > 11) return false;
		k += r;
		if (k >= 64) return false;
		int v = jpg_extend(jpg_get_bits(j, s), s);
		int idx = jpg_zigzag[k];
		out[idx] = (int32_t)v * (int32_t)qt[idx];
	}
	return !j->bad;
}

#include "covers_idct.h"

/* Reduce each 8x8 block before chroma expansion and colour conversion.
 * Each Q8 row is the mean of 4 or 2 adjacent inverse cosine basis rows.
 * Keep the original MCU grid, including its partial last row and column. */
BB_IMG_CODE static void jpg_reduce(jpg_t *j, int ow, int oh)
{
	int scale = 1;
	while (j->stop && scale < 8 && j->w >= ow * scale * 2 && j->h >= oh * scale * 2) scale *= 2;
	j->edge = 8 / scale;
	j->w = (j->w + scale - 1) / scale;
	j->h = (j->h + scale - 1) / scale;
	j->mcu_h /= scale;
}

BB_IMG_CODE static void jpg_emit_mcu_row(const jpg_t *j, int my,
                                         unsigned char *const planes[3], const size_t plane_sz[3],
                                         unsigned char *rgba, unsigned (*sums)[3],
                                         int *out_y, int ow, int oh, uint32_t *out)
{
	unsigned row_base = (unsigned)my * (unsigned)j->mcu_h;
	unsigned row_end = row_base + (unsigned)j->mcu_h;
	if (row_end > (unsigned)j->h) row_end = (unsigned)j->h;
	for (unsigned yy = row_base; yy < row_end; yy++) {
		unsigned ly = yy - row_base;
		const unsigned char *yp = planes[0] + (ly * (unsigned)j->comp[0].v / (unsigned)j->max_v) * plane_sz[0];
		if (j->nf == 1) {
			for (int xx = 0; xx < j->w; xx++) {
				unsigned v = yp[(unsigned)xx * (unsigned)j->comp[0].h / (unsigned)j->max_h];
				rgba[xx * 4 + 0] = rgba[xx * 4 + 1] = rgba[xx * 4 + 2] = (unsigned char)v;
				rgba[xx * 4 + 3] = 255;
			}
		} else {
			const unsigned char *cbp = planes[1] + (ly * (unsigned)j->comp[1].v / (unsigned)j->max_v) * plane_sz[1];
			const unsigned char *crp = planes[2] + (ly * (unsigned)j->comp[2].v / (unsigned)j->max_v) * plane_sz[2];
			unsigned c1w = (unsigned)j->mcus_x * (unsigned)j->comp[1].h * j->edge;
			unsigned c2w = (unsigned)j->mcus_x * (unsigned)j->comp[2].h * j->edge;
			for (int xx = 0; xx < j->w; xx++) {
				int yv = yp[(unsigned)xx * (unsigned)j->comp[0].h / (unsigned)j->max_h];
				/* Triangle horizontal upsampling (matches libjpeg fancy chroma within ~1 LSB). */
				int cb, cr;
				if (j->comp[1].h < j->max_h && c1w > 1) {
					unsigned cx = (unsigned)xx * (unsigned)j->comp[1].h / (unsigned)j->max_h;
					unsigned cx_n = ((unsigned)xx * (unsigned)j->comp[1].h % (unsigned)j->max_h == 0)
						? (cx > 0 ? cx - 1 : 0) : (cx + 1 < c1w ? cx + 1 : cx);
					cb = ((3 * (int)cbp[cx] + (int)cbp[cx_n] + 2) >> 2) - 128;
				} else {
					cb = cbp[(unsigned)xx * (unsigned)j->comp[1].h / (unsigned)j->max_h] - 128;
				}
				if (j->comp[2].h < j->max_h && c2w > 1) {
					unsigned cx = (unsigned)xx * (unsigned)j->comp[2].h / (unsigned)j->max_h;
					unsigned cx_n = ((unsigned)xx * (unsigned)j->comp[2].h % (unsigned)j->max_h == 0)
						? (cx > 0 ? cx - 1 : 0) : (cx + 1 < c2w ? cx + 1 : cx);
					cr = ((3 * (int)crp[cx] + (int)crp[cx_n] + 2) >> 2) - 128;
				} else {
					cr = crp[(unsigned)xx * (unsigned)j->comp[2].h / (unsigned)j->max_h] - 128;
				}
				rgba[xx * 4 + 0] = (unsigned char)jpg_clamp8(yv + ((5743 * cr + 2048) >> 12));
				rgba[xx * 4 + 1] = (unsigned char)jpg_clamp8(yv - ((1410 * cb + 2925 * cr + 2048) >> 12));
				rgba[xx * 4 + 2] = (unsigned char)jpg_clamp8(yv + ((7258 * cb + 2048) >> 12));
				rgba[xx * 4 + 3] = 255;
			}
		}
		if (*out_y < oh) {
			unsigned y0 = (unsigned)(*out_y) * (unsigned)j->h / (unsigned)oh;
			unsigned y1 = (unsigned)(*out_y + 1) * (unsigned)j->h / (unsigned)oh;
			if (y1 <= y0) y1 = y0 + 1;
			accumulate(sums, rgba, (unsigned)j->w, ow);
			if (yy + 1 >= y1) {
				for (int x = 0; x < ow; x++) {
					unsigned x0 = (unsigned)x * (unsigned)j->w / (unsigned)ow;
					unsigned x1 = (unsigned)(x + 1) * (unsigned)j->w / (unsigned)ow;
					if (x1 <= x0) x1 = x0 + 1;
					out[(*out_y) * ow + x] = average(sums[x], (x1 - x0) * (y1 - y0));
				}
				memset(sums, 0, (size_t)ow * sizeof(sums[0]));
				(*out_y)++;
			}
		}
	}
}

BB_IMG_CODE static bool jpg_alloc_mcu_planes(const jpg_t *j, unsigned char *planes[3], size_t plane_sz[3], unsigned char **rgba)
{
	for (int i = 0; i < j->nf; i++) {
		size_t pw = (size_t)j->mcus_x * (size_t)j->comp[i].h * j->edge;
		size_t ph = (size_t)j->comp[i].v * j->edge;
		plane_sz[i] = pw;
		planes[i] = malloc(pw * ph);
		if (!planes[i]) return false;
	}
	*rgba = malloc((size_t)j->w * 4u);
	return *rgba != NULL;
}

BB_IMG_CODE static bool jpg_decode_baseline_stream(jpg_t *j, int ow, int oh, uint32_t *out)
{
	size_t plane_sz[3] = {0};
	unsigned char *planes[3] = {NULL, NULL, NULL}, *rgba = NULL;
	jpg_reduce(j, ow, oh);
	bool ok = jpg_alloc_mcu_planes(j, planes, plane_sz, &rgba);
	if (!ok) goto done;
#if defined(__3DS__) && defined(BB_DEV_REMOTE)
	if (j->w * 8 / j->edge >= 3000 || j->h * 8 / j->edge >= 3000) bb_mem_probe("large JPEG buffers", NULL);
#endif
	ok = false;

	jpg_bit_reset(j);
	j->todo_rst = j->dri;
	for (int i = 0; i < j->nf; i++) j->comp[i].pred = 0;

	unsigned sums[512][3] = {{0}};
	int out_y = 0;
	int32_t block[64];

	for (int my = 0; my < j->mcus_y; my++) {
		if (scan_stopped(j->stop)) goto done;
		for (int mx = 0; mx < j->mcus_x; mx++) {
			for (int s = 0; s < j->ns; s++) {
				int ci = j->scan_comp[s];
				jpg_comp_t *c = &j->comp[ci];
				size_t pw = plane_sz[ci];
				for (int bv = 0; bv < c->v; bv++) {
					for (int bh = 0; bh < c->h; bh++) {
						if (!jpg_decode_baseline_block(j, c, block)) goto done;
						jpg_scaled_block(block, j->edge);
						unsigned bx = (unsigned)(mx * c->h + bh) * j->edge;
						unsigned by = (unsigned)bv * j->edge;
						for (unsigned r = 0; r < j->edge; r++) {
							unsigned char *dst = planes[ci] + (by + r) * pw + bx;
							for (unsigned k = 0; k < j->edge; k++)
								dst[k] = (unsigned char)block[r * 8 + k];
						}
					}
				}
			}
			jpg_handle_restart(j, my == j->mcus_y - 1 && mx == j->mcus_x - 1);
		}
		jpg_emit_mcu_row(j, my, planes, plane_sz, rgba, sums, &out_y, ow, oh, out);
	}
	ok = (out_y == oh);
done:
	for (int i = 0; i < 3; i++) free(planes[i]);
	free(rgba);
	return ok;
}

BB_IMG_CODE static bool jpg_prog_alloc(jpg_t *j)
{
	size_t total = 0;
	for (int i = 0; i < j->nf; i++) {
		size_t blocks = (size_t)j->comp[i].bw * (size_t)j->comp[i].bh;
		size_t bytes = blocks * 64u * sizeof(int16_t);
		if (blocks > BB_JPG_MAX_PROG_BYTES / (64u * sizeof(int16_t)) || bytes > BB_JPG_MAX_PROG_BYTES - total)
			return false;
		total += bytes;
	}
	for (int i = 0; i < j->nf; i++) {
		size_t blocks = (size_t)j->comp[i].bw * (size_t)j->comp[i].bh;
		j->comp[i].coef = calloc(blocks * 64u, sizeof(int16_t));
		if (!j->comp[i].coef) return false;
	}
	return true;
}

BB_IMG_CODE static bool jpg_prog_dc_first(jpg_t *j, jpg_comp_t *c, int16_t *blk)
{
	int t = jpg_huff_decode(j, &j->dc[c->dc_tid]);
	if (t < 0 || t > 11 || j->bad) return false;
	int diff = t ? jpg_extend(jpg_get_bits(j, t), t) : 0;
	c->pred += diff;
	if (c->pred < -2048 || c->pred > 2047) return false;
	blk[0] = (int16_t)((uint32_t)c->pred << j->al);
	return true;
}

BB_IMG_CODE static bool jpg_prog_dc_refine(jpg_t *j, int16_t *blk)
{
	int bit = jpg_get_bits(j, 1);
	if (j->bad) return false;
	blk[0] |= (int16_t)(bit << j->al);
	return true;
}

BB_IMG_CODE static bool jpg_prog_ac_first(jpg_t *j, jpg_comp_t *c, int16_t *blk)
{
	if (j->eob_run > 0) { j->eob_run--; return true; }
	const jpg_huff_t *ac = &j->ac[c->ac_tid];
	for (int k = j->ss; k <= j->se; k++) {
		int rs = jpg_huff_decode(j, ac);
		if (rs < 0 || j->bad) return false;
		int r = rs >> 4, s = rs & 15;
		if (s == 0) {
			if (r == 15) { k += 15; continue; }
			j->eob_run = (1 << r) - 1;
			if (r) j->eob_run += jpg_get_bits(j, r);
			return !j->bad;
		}
		if (s > 11) return false;
		k += r;
		if (k > j->se) return false;
		int v = jpg_extend(jpg_get_bits(j, s), s);
		blk[jpg_zigzag[k]] = (int16_t)((uint32_t)v << j->al);
	}
	return !j->bad;
}

BB_IMG_CODE static bool jpg_prog_ac_refine(jpg_t *j, jpg_comp_t *c, int16_t *blk)
{
	const jpg_huff_t *ac = &j->ac[c->ac_tid];
	int k = j->ss, p1 = 1 << j->al, m1 = -p1;
	if (j->eob_run == 0) {
		for (; k <= j->se; k++) {
			int rs = jpg_huff_decode(j, ac);
			if (rs < 0 || j->bad) return false;
			int r = rs >> 4, s = rs & 15, val = 0;
			if (s == 0) {
				if (r != 15) {
					j->eob_run = (1 << r);
					if (r) j->eob_run += jpg_get_bits(j, r);
					break;
				}
			} else if (s == 1) {
				val = jpg_get_bits(j, 1) ? p1 : m1;
			} else {
				return false;
			}
			while (k <= j->se) {
				int idx = jpg_zigzag[k];
				if (blk[idx] != 0) {
					if (jpg_get_bits(j, 1) && (blk[idx] & p1) == 0)
						blk[idx] = (int16_t)(blk[idx] > 0 ? blk[idx] + p1 : blk[idx] + m1);
				} else {
					if (r == 0) {
						if (val) blk[idx] = (int16_t)val;
						break;
					}
					r--;
				}
				k++;
			}
		}
	}
	if (j->eob_run > 0) {
		for (; k <= j->se; k++) {
			int idx = jpg_zigzag[k];
			if (blk[idx] != 0 && jpg_get_bits(j, 1) && (blk[idx] & p1) == 0)
				blk[idx] = (int16_t)(blk[idx] > 0 ? blk[idx] + p1 : blk[idx] + m1);
		}
		j->eob_run--;
	}
	return !j->bad;
}

BB_IMG_CODE static bool jpg_decode_prog_scan(jpg_t *j)
{
	jpg_bit_reset(j);
	j->todo_rst = j->dri;
	j->eob_run = 0;
	for (int i = 0; i < j->nf; i++) j->comp[i].pred = 0;

	if (j->ns == 1) {
		int ci = j->scan_comp[0];
		jpg_comp_t *c = &j->comp[ci];
		int bw = (j->w * c->h + j->max_h * 8 - 1) / (j->max_h * 8);
		int bh = (j->h * c->v + j->max_v * 8 - 1) / (j->max_v * 8);
		if (bw > c->bw) bw = c->bw;
		if (bh > c->bh) bh = c->bh;
		for (int by = 0; by < bh; by++) {
			if (scan_stopped(j->stop)) return false;
			for (int bx = 0; bx < bw; bx++) {
				int16_t *blk = c->coef + ((size_t)by * (size_t)c->stride + (size_t)bx) * 64u;
				bool ok = (j->ss > 0)
					? (j->ah == 0 ? jpg_prog_ac_first(j, c, blk) : jpg_prog_ac_refine(j, c, blk))
					: (j->ah == 0 ? jpg_prog_dc_first(j, c, blk) : jpg_prog_dc_refine(j, blk));
				if (!ok) return false;
				jpg_handle_restart(j, by == bh - 1 && bx == bw - 1);
			}
		}
		return true;
	}
	for (int my = 0; my < j->mcus_y; my++) {
		if (scan_stopped(j->stop)) return false;
		for (int mx = 0; mx < j->mcus_x; mx++) {
			for (int s = 0; s < j->ns; s++) {
				int ci = j->scan_comp[s];
				jpg_comp_t *c = &j->comp[ci];
				for (int bv = 0; bv < c->v; bv++) {
					for (int bh = 0; bh < c->h; bh++) {
						int by = my * c->v + bv, bx = mx * c->h + bh;
						int16_t *blk = c->coef + ((size_t)by * (size_t)c->stride + (size_t)bx) * 64u;
						bool ok = j->ah == 0 ? jpg_prog_dc_first(j, c, blk) : jpg_prog_dc_refine(j, blk);
						if (!ok) return false;
					}
				}
			}
			jpg_handle_restart(j, my == j->mcus_y - 1 && mx == j->mcus_x - 1);
		}
	}
	return true;
}

BB_IMG_CODE static bool jpg_prog_finish(jpg_t *j, int ow, int oh, uint32_t *out)
{
	size_t plane_sz[3] = {0};
	unsigned char *planes[3] = {NULL, NULL, NULL}, *rgba = NULL;
	jpg_reduce(j, ow, oh);
	bool ok = jpg_alloc_mcu_planes(j, planes, plane_sz, &rgba);
	if (!ok) goto done;
	ok = false;

	unsigned sums[512][3] = {{0}};
	int out_y = 0;
	int32_t block[64];
	for (int my = 0; my < j->mcus_y; my++) {
		if (scan_stopped(j->stop)) goto done;
		for (int i = 0; i < j->nf; i++) {
			jpg_comp_t *c = &j->comp[i];
			const uint16_t *qt = j->qt[c->qtid];
			size_t pw = plane_sz[i];
			for (int mx = 0; mx < j->mcus_x; mx++) {
				for (int bv = 0; bv < c->v; bv++) {
					for (int bh = 0; bh < c->h; bh++) {
						int by = my * c->v + bv, bx_i = mx * c->h + bh;
						const int16_t *src = c->coef + ((size_t)by * (size_t)c->stride + (size_t)bx_i) * 64u;
						for (int k = 0; k < 64; k++)
							block[k] = (int32_t)src[k] * (int32_t)qt[k];
						jpg_scaled_block(block, j->edge);
						unsigned bx = (unsigned)bx_i * j->edge, ry = (unsigned)bv * j->edge;
						for (unsigned r = 0; r < j->edge; r++) {
							unsigned char *dst = planes[i] + (ry + r) * pw + bx;
							for (unsigned k = 0; k < j->edge; k++)
								dst[k] = (unsigned char)block[r * 8 + k];
						}
					}
				}
			}
		}
		jpg_emit_mcu_row(j, my, planes, plane_sz, rgba, sums, &out_y, ow, oh, out);
	}
	ok = (out_y == oh);
done:
	for (int i = 0; i < 3; i++) free(planes[i]);
	free(rgba);
	return ok;
}

BB_IMG_CODE static uint32_t *covers_jpg_decode(const void *data, size_t len, const char *file,
                                               int max, int *ow_out, int *oh_out, const int *stop)
{
	if (max <= 0 || max > 512) return NULL;
	uint32_t *out = NULL;
	jpg_t *j = calloc(1, sizeof(*j));
	if (!j) return NULL;
	j->stop = stop;
	j->data = data;
	j->len = len;
	if (file) {
		j->file = fopen(file, "rb");
		if (!j->file) { free(j); return NULL; }
		if (fseek(j->file, 0, SEEK_END) != 0) goto fail;
		long end = ftell(j->file);
		if (end < 4 || (unsigned long)end > BB_COVER_MAX_FILE || fseek(j->file, 0, SEEK_SET) != 0)
			goto fail;
	} else if (!data || len < 4 || len > BB_COVER_MAX_FILE) {
		free(j);
		return NULL;
	}

	int ow = 0, oh = 0;
	bool got_scan = false;
	unsigned scans = 0;

	if (jpg_byte(j) != 0xff || jpg_byte(j) != 0xd8) goto fail;
	for (;;) {
		int m = jpg_next_marker(j);
		if (m < 0 || m == 0xd9) break;
		if (m == 0x01 || (m >= 0xd0 && m <= 0xd7)) continue;
		if (m == 0xdb) { if (!jpg_parse_dqt(j)) goto fail; continue; }
		if (m == 0xc4) { if (!jpg_parse_dht(j)) goto fail; continue; }
		if (m == 0xdd) {
			int dlen = jpg_u16(j), dri = jpg_u16(j);
			if (dlen != 4 || dri < 0) goto fail;
			j->dri = dri;
			continue;
		}
		if (m == 0xc0 || m == 0xc1 || m == 0xc2) {
			if (!jpg_parse_sof(j, m)) goto fail;
			covers_fit(j->w, j->h, max, &ow, &oh);
			if (ow < 1 || oh < 1 || ow > 512 || oh > 512) goto fail;
			if (j->sof == 2 && !jpg_prog_alloc(j)) goto fail;
			continue;
		}
		if (m == 0xda) {
			if (++scans > 256 || !jpg_parse_sos(j)) goto fail;
			if (j->sof == 2) {
				if (!jpg_decode_prog_scan(j)) goto fail;
				got_scan = true;
				continue;
			}
			out = malloc((size_t)ow * (size_t)oh * sizeof(*out));
			if (!out || !jpg_decode_baseline_stream(j, ow, oh, out)) goto fail;
			got_scan = true;
			break;
		}
		if (m == 0xc3 || (m >= 0xc5 && m <= 0xcf)) goto fail;
		int slen = jpg_u16(j);
		if (slen < 2 || !jpg_skip(j, (size_t)(slen - 2))) goto fail;
	}
	if (!got_scan || !j->nf) goto fail;
	if (j->sof == 2) {
		out = malloc((size_t)ow * (size_t)oh * sizeof(*out));
		if (!out || !jpg_prog_finish(j, ow, oh, out)) goto fail;
	}
	*ow_out = ow;
	*oh_out = oh;
	goto cleanup;
fail:
	free(out);
	out = NULL;
cleanup:
	for (int i = 0; i < 3; i++) free(j->comp[i].coef);
	if (j->file) fclose(j->file);
	free(j);
	return out;
}
