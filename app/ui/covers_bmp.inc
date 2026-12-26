/* Minimal, hardened, streaming row-by-row BMP decoder for user covers.
 * Included by app/ui/covers_png.c; shares accumulate() and average().
 * Zero static mutable state; caps file size at 68 MiB and dimensions at 4096x4096. */

#ifndef BB_IMG_CODE
#define BB_IMG_CODE
#endif
#ifndef BB_IMG_CONST
#define BB_IMG_CONST
#endif

#define BB_COVER_MAX_FILE (68u * 1024u * 1024u)
#define BB_COVER_MAX_DIM  4096u

typedef struct {
	const unsigned char *data;
	size_t len, pos;
	FILE *file;
	const int *stop;
} bmp_src_t;

BB_IMG_CODE static bool bmp_read(bmp_src_t *s, void *dst, size_t n)
{
	if (scan_stopped(s->stop)) return false;
	if (s->file)
		return fread(dst, 1, n, s->file) == n;
	if (n > s->len - s->pos)
		return false;
	memcpy(dst, s->data + s->pos, n);
	s->pos += n;
	return true;
}

BB_IMG_CODE static uint16_t bmp_u16(const unsigned char *p)
{
	return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

BB_IMG_CODE static uint32_t bmp_u32(const unsigned char *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

BB_IMG_CODE static unsigned bmp_mask_shift(uint32_t mask)
{
	unsigned sh = 0;
	if (!mask) return 0;
	while (!(mask & 1u)) { mask >>= 1; sh++; }
	return sh;
}

BB_IMG_CODE static unsigned bmp_mask_max(uint32_t mask, unsigned sh)
{
	return mask ? (unsigned)(mask >> sh) : 0u;
}

BB_IMG_CODE static unsigned bmp_scale(uint32_t px, uint32_t mask, unsigned sh, unsigned mmax)
{
	if (!mmax) return 0;
	unsigned v = (unsigned)((px & mask) >> sh);
	if (mmax == 255u) return v;
	return (v * 255u + mmax / 2u) / mmax;
}

BB_IMG_CODE static bool bmp_skip(bmp_src_t *s, size_t n)
{
	if (s->file)
		return fseek(s->file, (long)n, SEEK_CUR) == 0;
	if (n > s->len - s->pos)
		return false;
	s->pos += n;
	return true;
}

BB_IMG_CODE static bool bmp_decode_row_rgba(const unsigned char *raw, unsigned w, uint16_t bpp,
                                            uint32_t comp, const uint32_t masks[4],
                                            const unsigned shifts[4], const unsigned maxes[4],
                                            const unsigned char (*pal)[4], unsigned pal_n,
                                            unsigned char *rgba)
{
	if (bpp == 24) {
		for (unsigned x = 0; x < w; x++) {
			rgba[x * 4 + 0] = raw[x * 3 + 2];
			rgba[x * 4 + 1] = raw[x * 3 + 1];
			rgba[x * 4 + 2] = raw[x * 3 + 0];
			rgba[x * 4 + 3] = 255;
		}
		return true;
	}
	if (bpp == 32) {
		bool use_masks = (comp == 3u);
		bool has_alpha = use_masks && masks[3] != 0;
		for (unsigned x = 0; x < w; x++) {
			if (!use_masks) {
				rgba[x * 4 + 0] = raw[x * 4 + 2];
				rgba[x * 4 + 1] = raw[x * 4 + 1];
				rgba[x * 4 + 2] = raw[x * 4 + 0];
				rgba[x * 4 + 3] = 255;
			} else {
				uint32_t px = bmp_u32(raw + x * 4);
				rgba[x * 4 + 0] = (unsigned char)bmp_scale(px, masks[0], shifts[0], maxes[0]);
				rgba[x * 4 + 1] = (unsigned char)bmp_scale(px, masks[1], shifts[1], maxes[1]);
				rgba[x * 4 + 2] = (unsigned char)bmp_scale(px, masks[2], shifts[2], maxes[2]);
				rgba[x * 4 + 3] = has_alpha ? (unsigned char)bmp_scale(px, masks[3], shifts[3], maxes[3]) : 255;
			}
		}
		return true;
	}
	if (bpp == 8) {
		for (unsigned x = 0; x < w; x++) {
			unsigned idx = raw[x];
			if (idx >= pal_n) {
				rgba[x * 4 + 0] = rgba[x * 4 + 1] = rgba[x * 4 + 2] = 0;
				rgba[x * 4 + 3] = 255;
			} else {
				rgba[x * 4 + 0] = pal[idx][2];
				rgba[x * 4 + 1] = pal[idx][1];
				rgba[x * 4 + 2] = pal[idx][0];
				rgba[x * 4 + 3] = 255;
			}
		}
		return true;
	}
	return false;
}

BB_IMG_CODE static bool bmp_stream_rows(bmp_src_t *src, unsigned w, unsigned h, uint16_t bpp,
                                       uint32_t comp, size_t stride, bool top_down,
                                       const uint32_t masks[4], const unsigned shifts[4],
                                       const unsigned maxes[4], const unsigned char (*pal)[4],
                                       unsigned pal_n, int ow, int oh,
                                       unsigned char *raw, unsigned char *rgba, uint32_t *out)
{
	/* Bottom-up BMP stores source row h-1 first. Walking output rows in reverse
	 * reads the file strictly forward with zero seeking and one row buffer. */
	int y_start = top_down ? 0 : oh - 1;
	int y_end = top_down ? oh : -1;
	int y_step = top_down ? 1 : -1;
	for (int y = y_start; y != y_end; y += y_step) {
		unsigned sums[512][3] = {{0}};
		unsigned y0 = (unsigned)y * h / (unsigned)oh;
		unsigned y1 = (unsigned)(y + 1) * h / (unsigned)oh;
		if (y1 <= y0) y1 = y0 + 1;
		for (unsigned yy = y0; yy < y1; yy++) {
			if (scan_stopped(src->stop) || !bmp_read(src, raw, stride)) return false;
			if (!bmp_decode_row_rgba(raw, w, bpp, comp, masks, shifts, maxes, pal, pal_n, rgba))
				return false;
			accumulate(sums, rgba, w, ow);
		}
		for (int x = 0; x < ow; x++) {
			unsigned x0 = (unsigned)x * w / (unsigned)ow;
			unsigned x1 = (unsigned)(x + 1) * w / (unsigned)ow;
			if (x1 <= x0) x1 = x0 + 1;
			out[y * ow + x] = average(sums[x], (x1 - x0) * (y1 - y0));
		}
	}
	return true;
}

BB_IMG_CODE static uint32_t *covers_bmp_decode(const void *data, size_t len, const char *file,
                                               int max, int *ow_out, int *oh_out, const int *stop)
{
	if (max <= 0 || max > 512) return NULL;
	bmp_src_t src = { .stop = stop, .data = data, .len = len };
	size_t fsize = len;
	if (file) {
		src.file = fopen(file, "rb");
		if (!src.file) return NULL;
		if (fseek(src.file, 0, SEEK_END) != 0) { fclose(src.file); return NULL; }
		long end = ftell(src.file);
		if (end < 54 || (unsigned long)end > BB_COVER_MAX_FILE || fseek(src.file, 0, SEEK_SET) != 0) {
			fclose(src.file);
			return NULL;
		}
		fsize = (size_t)end;
	} else if (!data || len < 54 || len > BB_COVER_MAX_FILE) {
		return NULL;
	}

	uint32_t *out = NULL;
	unsigned char *raw = NULL, *rgba = NULL;
	unsigned char hdr[14], dib[124];
	if (!bmp_read(&src, hdr, 14) || hdr[0] != 'B' || hdr[1] != 'M') goto done;
	uint32_t pixel_off = bmp_u32(hdr + 10);
	if (pixel_off < 54 || pixel_off >= fsize) goto done;

	if (!bmp_read(&src, dib, 4)) goto done;
	uint32_t dib_sz = bmp_u32(dib);
	if (dib_sz != 40 && dib_sz != 52 && dib_sz != 56 && dib_sz != 108 && dib_sz != 124) goto done;
	if (14u + dib_sz > pixel_off || !bmp_read(&src, dib + 4, dib_sz - 4)) goto done;

	int32_t raw_w = (int32_t)bmp_u32(dib + 4);
	int32_t raw_h = (int32_t)bmp_u32(dib + 8);
	uint16_t planes = bmp_u16(dib + 12);
	uint16_t bpp = bmp_u16(dib + 14);
	uint32_t comp = bmp_u32(dib + 16);
	uint32_t clr_used = bmp_u32(dib + 32);

	if (raw_w <= 0 || raw_w > (int32_t)BB_COVER_MAX_DIM || raw_h == 0 || raw_h == (-2147483647 - 1)) goto done;
	bool top_down = raw_h < 0;
	unsigned w = (unsigned)raw_w, h = (unsigned)(top_down ? -raw_h : raw_h);
	if (h > BB_COVER_MAX_DIM || planes != 1) goto done;
	if (!((bpp == 24 && comp == 0) || (bpp == 32 && (comp == 0 || comp == 3)) || (bpp == 8 && comp == 0)))
		goto done;

	uint32_t masks[4] = { 0x00ff0000u, 0x0000ff00u, 0x000000ffu, 0u };
	size_t consumed = 14u + dib_sz;
	if (comp == 3u) {
		if (dib_sz >= 52u) {
			masks[0] = bmp_u32(dib + 40); masks[1] = bmp_u32(dib + 44);
			masks[2] = bmp_u32(dib + 48); masks[3] = dib_sz >= 56u ? bmp_u32(dib + 52) : 0u;
		} else {
			unsigned char mb[12];
			if (consumed + 12u > pixel_off || !bmp_read(&src, mb, 12)) goto done;
			masks[0] = bmp_u32(mb + 0); masks[1] = bmp_u32(mb + 4);
			masks[2] = bmp_u32(mb + 8); masks[3] = 0u;
			consumed += 12u;
		}
		if (!masks[0] || !masks[1] || !masks[2]) goto done;
	}
	unsigned shifts[4], maxes[4];
	for (int i = 0; i < 4; i++) {
		shifts[i] = bmp_mask_shift(masks[i]);
		maxes[i] = bmp_mask_max(masks[i], shifts[i]);
	}

	unsigned char pal[256][4];
	unsigned pal_n = 0;
	if (bpp == 8) {
		pal_n = clr_used ? clr_used : 256u;
		if (pal_n > 256u || (size_t)pal_n * 4u > pixel_off - consumed) goto done;
		if (!bmp_read(&src, pal, (size_t)pal_n * 4u)) goto done;
		consumed += (size_t)pal_n * 4u;
	}

	uint64_t stride64 = (((uint64_t)w * (uint64_t)bpp + 7u) / 8u + 3u) & ~(uint64_t)3u;
	if (!stride64 || stride64 > BB_COVER_MAX_DIM * 4u || stride64 > (uint64_t)(fsize - pixel_off) / h)
		goto done;
	if (pixel_off > consumed && !bmp_skip(&src, pixel_off - consumed)) goto done;

	int ow, oh;
	covers_fit((int)w, (int)h, max, &ow, &oh);
	if (ow < 1 || oh < 1 || ow > 512 || oh > 512) goto done;

	raw = malloc((size_t)stride64);
	rgba = malloc((size_t)w * 4u);
	out = malloc((size_t)ow * (size_t)oh * sizeof(*out));
	if (!raw || !rgba || !out ||
	    !bmp_stream_rows(&src, w, h, bpp, comp, (size_t)stride64, top_down,
	                     masks, shifts, maxes, pal, pal_n, ow, oh, raw, rgba, out)) {
		free(out);
		out = NULL;
		goto done;
	}
	*ow_out = ow;
	*oh_out = oh;
done:
	if (src.file) fclose(src.file);
	free(raw);
	free(rgba);
	return out;
}
