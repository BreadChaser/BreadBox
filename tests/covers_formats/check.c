#include <assert.h>
#include <dirent.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../app/ui/covers_png.h"
#include "../../app/ui/covers_pack.h"

static int limited;
void *__real_malloc(size_t n);
void *__wrap_malloc(size_t n) { return limited && n > 512 * 1024 ? NULL : __real_malloc(n); }

static unsigned char *slurp(const char *path, size_t *out_n)
{
	FILE *f = fopen(path, "rb");
	assert(f);
	assert(fseek(f, 0, SEEK_END) == 0);
	long n = ftell(f);
	assert(n >= 0);
	rewind(f);
	unsigned char *buf = malloc((size_t)n ? (size_t)n : 1);
	assert(buf);
	assert(fread(buf, 1, (size_t)n, f) == (size_t)n);
	fclose(f);
	*out_n = (size_t)n;
	return buf;
}

static double to_lin(int c)
{
	double v = c / 255.0;
	return v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4);
}

static int to_srgb(double l)
{
	double v = l <= 0.0031308 ? l * 12.92 : 1.055 * pow(l, 1.0 / 2.4) - 0.055;
	return (int)(v * 255.0 + 0.5);
}

static uint32_t *reference_raw(const unsigned char *rgba, int w, int h, int max, int *ow, int *oh)
{
	covers_fit(w, h, max, ow, oh);
	uint32_t *out = malloc((size_t)(*ow) * (size_t)(*oh) * 4u);
	assert(out);
	for (int y = 0; y < *oh; y++) {
		unsigned y0 = (unsigned)y * (unsigned)h / (unsigned)(*oh);
		unsigned y1 = (unsigned)(y + 1) * (unsigned)h / (unsigned)(*oh);
		if (y1 <= y0) y1 = y0 + 1;
		for (int x = 0; x < *ow; x++) {
			unsigned x0 = (unsigned)x * (unsigned)w / (unsigned)(*ow);
			unsigned x1 = (unsigned)(x + 1) * (unsigned)w / (unsigned)(*ow);
			if (x1 <= x0) x1 = x0 + 1;
			double sum[3] = {0};
			unsigned n = 0;
			for (unsigned yy = y0; yy < y1; yy++) {
				for (unsigned xx = x0; xx < x1; xx++) {
					const unsigned char *p = rgba + ((size_t)yy * (size_t)w + xx) * 4u;
					unsigned a = p[3], c[3] = {p[0], p[1], p[2]}, bg[3] = {COVER_BG_R, COVER_BG_G, COVER_BG_B};
					for (int k = 0; k < 3; k++) {
						if (a != 255) c[k] = (c[k] * a + bg[k] * (255 - a) + 127) / 255;
						sum[k] += to_lin(c[k]);
					}
					n++;
				}
			}
			out[y * (*ow) + x] = ((uint32_t)to_srgb(sum[0] / n) << 24) |
			                     ((uint32_t)to_srgb(sum[1] / n) << 16) |
			                     ((uint32_t)to_srgb(sum[2] / n) << 8) | 255u;
		}
	}
	return out;
}

static void check_close(const uint32_t *ref, const uint32_t *got, int n, int max_diff, double max_mae, const char *name)
{
	int worst = 0;
	double sum = 0.0;
	for (int i = 0; i < n; i++) {
		assert((got[i] & 255u) == 255u);
		for (int s = 24; s >= 8; s -= 8) {
			int d = abs((int)((ref[i] >> s) & 255u) - (int)((got[i] >> s) & 255u));
			if (d > worst) worst = d;
			sum += d;
		}
	}
	double mae = sum / (double)(n * 3);
	if (worst > max_diff || mae > max_mae) {
		fprintf(stderr, "DIFF %s: worst=%d (max %d) mae=%.3f (max %.3f)\n", name, worst, max_diff, mae, max_mae);
		exit(1);
	}
}

static void write_u16(unsigned char *p, uint16_t v) { p[0] = v & 255; p[1] = (v >> 8) & 255; }
static void write_u32(unsigned char *p, uint32_t v) {
	p[0] = v & 255; p[1] = (v >> 8) & 255; p[2] = (v >> 16) & 255; p[3] = (v >> 24) & 255;
}

static unsigned char *make_bmp(int w, int raw_h, int bpp, uint32_t comp, bool alpha_mask,
                               const unsigned char *rgba, size_t *out_n)
{
	int h = raw_h < 0 ? -raw_h : raw_h;
	size_t dib_sz = (comp == 3) ? 56 : 40;
	size_t pal_sz = (bpp == 8) ? 256 * 4 : 0;
	size_t off = 14 + dib_sz + pal_sz;
	size_t row_bytes = (size_t)w * (size_t)(bpp / 8);
	size_t stride = (row_bytes + 3u) & ~3u;
	size_t total = off + stride * (size_t)h;
	unsigned char *b = calloc(1, total);
	assert(b);
	b[0] = 'B'; b[1] = 'M';
	write_u32(b + 2, (uint32_t)total);
	write_u32(b + 10, (uint32_t)off);
	write_u32(b + 14, (uint32_t)dib_sz);
	write_u32(b + 18, (uint32_t)w);
	write_u32(b + 22, (uint32_t)raw_h);
	write_u16(b + 26, 1);
	write_u16(b + 28, (uint16_t)bpp);
	write_u32(b + 30, comp);
	write_u32(b + 34, (uint32_t)(stride * (size_t)h));
	if (comp == 3) {
		write_u32(b + 54, 0x00ff0000u);
		write_u32(b + 58, 0x0000ff00u);
		write_u32(b + 62, 0x000000ffu);
		write_u32(b + 66, alpha_mask ? 0xff000000u : 0u);
	}
	if (bpp == 8) {
		unsigned char *pal = b + 14 + dib_sz;
		for (int i = 0; i < 256; i++) {
			pal[i * 4 + 0] = (unsigned char)((i * 3) & 255);
			pal[i * 4 + 1] = (unsigned char)((i * 5) & 255);
			pal[i * 4 + 2] = (unsigned char)((i * 7) & 255);
			pal[i * 4 + 3] = 0;
		}
	}
	for (int ry = 0; ry < h; ry++) {
		int sy = raw_h > 0 ? (h - 1 - ry) : ry;
		unsigned char *dst = b + off + (size_t)ry * stride;
		for (int x = 0; x < w; x++) {
			const unsigned char *p = rgba + ((size_t)sy * (size_t)w + x) * 4u;
			if (bpp == 24) {
				dst[x * 3 + 0] = p[2]; dst[x * 3 + 1] = p[1]; dst[x * 3 + 2] = p[0];
			} else if (bpp == 32) {
				dst[x * 4 + 0] = p[2]; dst[x * 4 + 1] = p[1]; dst[x * 4 + 2] = p[0];
				dst[x * 4 + 3] = (comp == 3 && alpha_mask) ? p[3] : 0; /* 0 checks BI_RGB/zero-mask opaque */
			} else {
				dst[x] = (unsigned char)((x * 13 + sy * 7) & 255);
			}
		}
	}
	*out_n = total;
	return b;
}

static void test_bmps(const char *dir)
{
	int w = 137, h = 291;
	unsigned char *rgba = malloc((size_t)w * (size_t)h * 4u);
	assert(rgba);
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			unsigned char *p = rgba + ((size_t)y * (size_t)w + x) * 4u;
			p[0] = (unsigned char)((x * 17 + y * 5) & 255);
			p[1] = (unsigned char)((x * 3 + y * 29) & 255);
			p[2] = (unsigned char)((x * 41 + y * 11) & 255);
			p[3] = (unsigned char)((x + y * 2) & 255);
		}
	}
	struct { const char *name; int raw_h, bpp; uint32_t comp; bool amask, opaque_ref; } cases[] = {
		{ "24-bu", h, 24, 0, false, true },
		{ "24-td", -h, 24, 0, false, true },
		{ "32-rgb-zero-alpha", h, 32, 0, false, true },
		{ "32-bf-noalpha", -h, 32, 3, false, true },
		{ "32-bf-alpha", h, 32, 3, true, false },
		{ "8-pal", h, 8, 0, false, true },
	};
	for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		size_t n = 0;
		unsigned char *bmp = make_bmp(w, cases[i].raw_h, cases[i].bpp, cases[i].comp, cases[i].amask, rgba, &n);
		unsigned char *ref_rgba = malloc((size_t)w * (size_t)h * 4u);
		assert(ref_rgba);
		for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
			unsigned char *d = ref_rgba + ((size_t)y * (size_t)w + x) * 4u;
			const unsigned char *s = rgba + ((size_t)y * (size_t)w + x) * 4u;
			if (cases[i].bpp == 8) {
				unsigned idx = (unsigned)((x * 13 + y * 7) & 255);
				d[0] = (unsigned char)((idx * 7) & 255);
				d[1] = (unsigned char)((idx * 5) & 255);
				d[2] = (unsigned char)((idx * 3) & 255);
				d[3] = 255;
			} else {
				d[0] = s[0]; d[1] = s[1]; d[2] = s[2];
				d[3] = cases[i].opaque_ref ? 255 : s[3];
			}
		}
		int max = 128, ow, oh, mw, mh, dw, dh;
		uint32_t *ref = reference_raw(ref_rgba, w, h, max, &ow, &oh);
		limited = 1;
		uint32_t *mem = covers_png_decode(bmp, n, NULL, max, &mw, &mh);
		char path[512];
		/* Save misnamed as .png to test magic-byte sniffing. */
		snprintf(path, sizeof(path), "%s/%s.png", dir, cases[i].name);
		FILE *f = fopen(path, "wb");
		assert(f && fwrite(bmp, 1, n, f) == n && fclose(f) == 0);
		uint32_t *disk = covers_png_decode(NULL, 0, path, max, &dw, &dh);
		limited = 0;
		assert(mem && disk && mw == ow && mh == oh && dw == ow && dh == oh);
		check_close(ref, mem, ow * oh, 2, 0.5, cases[i].name);
		assert(!memcmp(mem, disk, (size_t)ow * (size_t)oh * 4u));
		/* Truncation must fail cleanly. */
		assert(!covers_png_decode(bmp, n / 2, NULL, max, &mw, &mh));
		free(bmp); free(ref_rgba); free(ref); free(mem); free(disk);
		printf("PASS bmp %s -> %dx%d\n", cases[i].name, ow, oh);
	}

	/* Large 1024x1024 BMP under 512 KiB malloc limit (Old 3DS streaming test). */
	size_t ln = 0;
	unsigned char *big_rgba = calloc(1024u * 1024u, 4u);
	assert(big_rgba);
	for (int y = 0; y < 1024; y++) for (int x = 0; x < 1024; x++) {
		unsigned char *p = big_rgba + ((size_t)y * 1024u + x) * 4u;
		p[0] = (unsigned char)(x >> 2); p[1] = (unsigned char)(y >> 2); p[2] = 128; p[3] = 255;
	}
	unsigned char *big = make_bmp(1024, 1024, 24, 0, false, big_rgba, &ln);
	int bw, bh;
	limited = 1;
	uint32_t *bo = covers_png_decode(big, ln, NULL, 256, &bw, &bh);
	limited = 0;
	assert(bo && bw == 256 && bh == 256);
	free(bo); free(big); free(big_rgba);
	printf("PASS bmp 1024x1024 streaming under 512 KiB cap\n");

	/* Invalid BMP headers must fail cleanly. */
	size_t badn = 0;
	unsigned char *bad = make_bmp(16, 16, 24, 0, false, rgba, &badn);
	int tw, th;
	/* INT32_MIN height */
	write_u32(bad + 22, 0x80000000u);
	assert(!covers_png_decode(bad, badn, NULL, 256, &tw, &th));
	/* Width > 4096 */
	write_u32(bad + 18, 4097u);
	write_u32(bad + 22, 16u);
	assert(!covers_png_decode(bad, badn, NULL, 256, &tw, &th));
	/* RLE compression */
	write_u32(bad + 18, 16u);
	write_u16(bad + 28, 8u);
	write_u32(bad + 30, 1u);
	assert(!covers_png_decode(bad, badn, NULL, 256, &tw, &th));
	/* Invalid planes */
	write_u16(bad + 26, 2u);
	write_u16(bad + 28, 24u);
	write_u32(bad + 30, 0u);
	assert(!covers_png_decode(bad, badn, NULL, 256, &tw, &th));
	/* Oversized palette */
	write_u16(bad + 26, 1u);
	write_u16(bad + 28, 8u);
	write_u32(bad + 46, 257u);
	assert(!covers_png_decode(bad, badn, NULL, 256, &tw, &th));
	/* Pixel offset out of bounds */
	write_u32(bad + 10, 999999u);
	assert(!covers_png_decode(bad, badn, NULL, 256, &tw, &th));
	free(bad);
	free(rgba);
	printf("PASS bmp malformed header rejections\n");
}

static void test_jpeg_file(const char *jpg_path, const char *raw_path, int w, int h, bool cap_malloc, int max_diff, double max_mae)
{
	size_t jn = 0, rn = 0;
	unsigned char *jpg = slurp(jpg_path, &jn);
	unsigned char *raw = slurp(raw_path, &rn);
	assert(rn == (size_t)w * (size_t)h * 4u);
	int maxes[2] = { 256, 64 };
	for (int mi = 0; mi < 2; mi++) {
		int max = maxes[mi], ow, oh, mw, mh, dw, dh;
		uint32_t *ref = reference_raw(raw, w, h, max, &ow, &oh);
		limited = cap_malloc ? 1 : 0;
		uint32_t *disk = covers_png_decode(NULL, 0, jpg_path, max, &dw, &dh);
		uint32_t *mem = covers_png_decode(jpg, jn, NULL, max, &mw, &mh);
		limited = 0;
		assert(disk && mem);
		assert(dw == ow && dh == oh && mw == ow && mh == oh);
		assert(!memcmp(disk, mem, (size_t)ow * (size_t)oh * 4u));
		check_close(ref, disk, ow * oh, max_diff, max_mae, jpg_path);
		assert(!covers_png_decode(jpg, jn / 2, NULL, max, &mw, &mh));
		free(ref); free(disk); free(mem);
	}
	free(jpg); free(raw);
	printf("PASS jpg %s (%dx%d%s)\n", jpg_path, w, h, cap_malloc ? ", <=512KiB" : "");
}

int main(int argc, char **argv)
{
	assert(argc >= 2);
	const char *dir = argv[1];
	test_bmps(dir);

	/* Pairs: jpg raw w h cap_malloc */
	for (int i = 2; i + 4 < argc; i += 5) {
		int w = atoi(argv[i + 2]);
		int h = atoi(argv[i + 3]);
		bool cap = atoi(argv[i + 4]) != 0;
		test_jpeg_file(argv[i], argv[i + 1], w, h, cap, 12, 1.5);
	}

	const char *formats[] = { "jpg", "bmp", "png" };
	for (int i = 0; i < 3; i++) {
		char scan[512];
		snprintf(scan, sizeof(scan), "%s/scan.%s", dir, formats[i]);
		int w, h;
		limited = 1;
		int stop = 1;
		assert(!covers_scan_decode(scan, 256, &w, &h, &stop));
		stop = 0;
		uint32_t *pixels = covers_scan_decode(scan, 256, &w, &h, &stop);
		assert(pixels && w == 256 && h == 92 && (pixels[0] >> 8 & 255) >= 250);
		free(pixels);
		limited = 0;
		size_t size;
		unsigned char *bytes = slurp(scan, &size);
		assert(!covers_png_decode(bytes, size / 2, NULL, 256, &w, &h));
		free(bytes);
	}
	/* Rejected files (must return NULL cleanly). */
	char path[512];
	int tw, th;
	snprintf(path, sizeof(path), "%s/reject-cmyk.jpg", dir);
	assert(!covers_png_decode(NULL, 0, path, 256, &tw, &th));
	snprintf(path, sizeof(path), "%s/reject-4097.jpg", dir);
	assert(!covers_png_decode(NULL, 0, path, 256, &tw, &th));
	snprintf(path, sizeof(path), "%s/reject-huge-prog.jpg", dir);
	assert(!covers_png_decode(NULL, 0, path, 256, &tw, &th));
	/* Misnamed JPEG as .png and garbage bytes */
	snprintf(path, sizeof(path), "%s/misnamed.png", dir);
	uint32_t *mis = covers_png_decode(NULL, 0, path, 128, &tw, &th);
	assert(mis != NULL);
	free(mis);
	const unsigned char garbage[] = { 0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 'J', 'F' };
	assert(!covers_png_decode(garbage, sizeof(garbage), NULL, 128, &tw, &th));
	const unsigned char bad_bmp[] = { 'B', 'M', 0, 0, 0, 0 };
	assert(!covers_png_decode(bad_bmp, sizeof(bad_bmp), NULL, 128, &tw, &th));
	const unsigned char bad_png[] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10, 0 };
	assert(!covers_png_decode(bad_png, sizeof(bad_png), NULL, 128, &tw, &th));

	/* Regression 1: malformed overfull DHT (3 codes of len 1, and 255 codes of len 1). */
	{
		unsigned char dht3[4 + 2 + 1 + 16 + 3 + 2] = { 0xff, 0xd8, 0xff, 0xc4, 0x00, 22, 0x00, 3 };
		dht3[sizeof(dht3) - 2] = 0xff; dht3[sizeof(dht3) - 1] = 0xd9;
		assert(!covers_png_decode(dht3, sizeof(dht3), NULL, 128, &tw, &th));
		unsigned char *dht255 = calloc(1, 4 + 2 + 1 + 16 + 255 + 2);
		assert(dht255);
		dht255[0] = 0xff; dht255[1] = 0xd8; dht255[2] = 0xff; dht255[3] = 0xc4;
		dht255[4] = (2 + 1 + 16 + 255) >> 8; dht255[5] = (2 + 1 + 16 + 255) & 255;
		dht255[6] = 0x00; dht255[7] = 255;
		dht255[4 + 2 + 1 + 16 + 255] = 0xff; dht255[4 + 2 + 1 + 16 + 255 + 1] = 0xd9;
		assert(!covers_png_decode(dht255, 4 + 2 + 1 + 16 + 255 + 2, NULL, 128, &tw, &th));
		free(dht255);
	}

	/* Regression 2: grayscale SOF0 with 2x2 sampling factors (e.g. jpegtran -grayscale). */
	{
		char gray_raw[512];
		snprintf(path, sizeof(path), "%s/gray-2x2.jpg", dir);
		snprintf(gray_raw, sizeof(gray_raw), "%s/base-gray.rgba", dir);
		test_jpeg_file(path, gray_raw, 93, 127, true, 12, 1.5);
	}

	/* Regression 3: baseline SOF0 with ns < nf (must reject cleanly, no uninit chroma). */
	snprintf(path, sizeof(path), "%s/reject-baseline-partial-sos.jpg", dir);
	assert(!covers_png_decode(NULL, 0, path, 256, &tw, &th));

	puts("PASS jpg/bmp/png rejections, regressions, and magic sniffing");
	return 0;
}
