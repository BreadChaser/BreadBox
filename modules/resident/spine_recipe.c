#include <math.h>
#include <string.h>
#include "spine_recipe.h"

#ifdef BB_RESIDENT_MODULE_BUILD
#define bb_spine_parse_fields mod_spine_parse_fields
#define bb_spine_recipe_render mod_spine_recipe_render
#define bb_spine_cover_fingerprint mod_spine_cover_fingerprint
#define bb_spine_oval mod_spine_oval
#define bb_spine_carton_stock mod_spine_carton_stock
#endif
#if defined(BB_RESIDENT_MODULE_BUILD) && defined(__arm__)
#include "mod_libc.h"
extern float mod_sinf(float x);
extern float mod_cosf(float x);
#define sinf mod_sinf
#define cosf mod_cosf
#define roundf(x) ((float)mod_lroundf(x))
#endif

#include "spine_direction.h"

#define UNIT 65535u
#define RADIANS .017453292519943295f

static bool rect_valid(bb_spine_rect r)
{
	return r.w && r.h && (unsigned)r.x + r.w <= UNIT && (unsigned)r.y + r.h <= UNIT;
}

bool bb_spine_parse_fields(const char *sep, bb_spine_recipe *out, bb_spine_scan scan)
{
	unsigned hash, count;
	int n = 0;
	if (scan(sep, "%8x %1u%n", &hash, &count, &n) != 2 || count < 1 || count > 2) return false;
	bb_spine_recipe r = { .fingerprint = hash, .count = count };
	sep += n;
	for (unsigned i = 0; i < count; i++) {
		unsigned a[8], mask;
		int angle, stretch;
		if (scan(sep, "%5u %5u %5u %5u %5u %5u %5u %5u %4d %3d %1u%n",
		           &a[0], &a[1], &a[2], &a[3], &a[4], &a[5], &a[6], &a[7],
		           &angle, &stretch, &mask, &n) != 11) return false;
		for (int j = 0; j < 8; j++) if (a[j] > UNIT) return false;
		bb_spine_rect source = { a[0], a[1], a[2], a[3] }, target = { a[4], a[5], a[6], a[7] };
		if (!rect_valid(source) || !rect_valid(target) || angle < 0 || angle > 359 ||
		    stretch < -15 || stretch > 15 || mask > BB_SPINE_RED_INK) return false;
		r.cut[i] = (bb_spine_cut){ source, target, angle, stretch, mask };
		sep += n;
	}
	if (strcmp(sep, "\n")) return false;
	*out = r;
	return true;
}

uint32_t bb_spine_cover_fingerprint(const uint32_t *pixels, int width, int height)
{
	uint32_t hash = 2166136261u;
	hash = (hash ^ (unsigned)width) * 16777619u;
	hash = (hash ^ (unsigned)height) * 16777619u;
	for (int i = 0; i < width * height; i++) hash = (hash ^ pixels[i]) * 16777619u;
	return hash;
}

static unsigned mask_alpha(uint32_t p, unsigned mask)
{
	const unsigned r = p >> 24, g = (p >> 16) & 255, b = (p >> 8) & 255;
	if (mask && (r < 112 || g * 5 > r * 4 || b * 2 > r)) return 0;
	if (mask == BB_SPINE_RED_INK && (g * 4 < r || g * 2 > r || b * 3 > g * 2)) return 0;
	return p & 255;
}

typedef struct {
	float x, y, w, h;
} region;

static region sized(bb_spine_rect box, int w, int h)
{
	return (region){ box.x * (float)w / UNIT, box.y * (float)h / UNIT,
	                 box.w * (float)w / UNIT, box.h * (float)h / UNIT };
}

#if !defined(BB_RESIDENT_MODULE_BUILD)
int bb_spine_straighten(const bb_spine_cut *cut, const uint32_t *cover, int width, int height)
{
	if (!cover || width <= 0 || height <= 0 || width > 512 || height > 512 ||
	    !cut->mask || cut->mask > BB_SPINE_RED_INK || !rect_valid(cut->source)) return 0;
	region r = sized(cut->source, width, height);
	double xsum = 0, ysum = 0, xx = 0, yy = 0, xy = 0, n = 0;
	for (int y = (int)r.y; y < (int)(r.y + r.h); y++)
		for (int x = (int)r.x; x < (int)(r.x + r.w); x++) {
			if (!mask_alpha(cover[y * width + x], cut->mask)) continue;
			xsum += x; ysum += y; xx += x * x; yy += y * y; xy += x * y; n++;
		}
	if (n < 32) return 0;
	double along = xx - xsum * xsum / n, across = yy - ysum * ysum / n;
	double cross = xy - xsum * ysum / n;
	if (along < 4 * across) return 0;
	int correction = (int)round(-atan2(2 * cross, along - across) / (2 * RADIANS));
	return (correction >= 3 && correction <= 22) || (correction <= -3 && correction >= -22) ? correction : 0;
}

#endif

static uint32_t over(uint32_t src, uint32_t dst)
{
	unsigned a = src & 255, b = ((dst & 255) * (255 - a) + 127) / 255, mixed = a + b;
	uint32_t out = mixed;
	if (mixed)
		for (int shift = 8; shift <= 24; shift += 8)
			out |= ((((src >> shift) & 255) * a + ((dst >> shift) & 255) * b + mixed / 2) / mixed) << shift;
	return out;
}

/* Tighten the rotated bounds to the visible ink. Empty diagonal corners in a
 * front-cover crop must not force the printed wordmark to shrink. */
static bool ink_bounds(region src, const uint32_t *cover, int w, int h, unsigned mask,
                       float cs, float sn, region *bounds)
{
	const float cx = src.x + src.w / 2, cy = src.y + src.h / 2;
	float left = 1024, right = -1024, top = 1024, bottom = -1024;
	for (int y = (int)src.y; y < (int)ceilf(src.y + src.h) && y < h; y++)
		for (int x = (int)src.x; x < (int)ceilf(src.x + src.w) && x < w; x++) {
			if (!mask_alpha(cover[y * w + x], mask)) continue;
			const float dx = x + .5f - cx, dy = y + .5f - cy;
			const float u = cs * dx - sn * dy, v = sn * dx + cs * dy;
			left = fminf(left, u); right = fmaxf(right, u);
			top = fminf(top, v); bottom = fmaxf(bottom, v);
		}
	if (right < left) return false;
	*bounds = (region){ left - .75f, top - .75f, right - left + 1.5f, bottom - top + 1.5f };
	return true;
}

static void render_cut(const bb_spine_cut *cut, const uint32_t *cover, int w, int h, uint32_t *panel)
{
	const region src = sized(cut->source, w, h), dst = sized(cut->target, BB_SPINE_WIDTH, BB_SPINE_LENGTH);
	const float sn = sinf(cut->angle * RADIANS), cs = cosf(cut->angle * RADIANS);
	const float rw = fabsf(cs) * src.w + fabsf(sn) * src.h;
	const float rh = fabsf(sn) * src.w + fabsf(cs) * src.h;
	region bounds = { -rw / 2, -rh / 2, rw, rh };
	if (cut->mask && !ink_bounds(src, cover, w, h, cut->mask, cs, sn, &bounds)) return;
	const float stretch = 1 + cut->stretch * .01f;
	const float scale = fminf(dst.w / bounds.w, dst.h / (bounds.h * stretch));
	const float mx = dst.x + dst.w / 2, my = dst.y + dst.h / 2, sx = src.x + src.w / 2, sy = src.y + src.h / 2;
	const float bx = bounds.x + bounds.w / 2, by = bounds.y + bounds.h / 2;
	for (int y = (int)dst.y; y < (int)ceilf(dst.y + dst.h) && y < BB_SPINE_LENGTH; y++)
		for (int x = (int)dst.x; x < (int)ceilf(dst.x + dst.w) && x < BB_SPINE_WIDTH; x++) {
			unsigned a = 0, r = 0, g = 0, b = 0;
			for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) {
				const float px = (x + (i + .5f) / 4 - mx) / scale + bx;
				const float py = (y + (j + .5f) / 4 - my) / (scale * stretch) + by;
				const float u = sx + cs * px + sn * py, v = sy - sn * px + cs * py;
				if (u < src.x || u >= src.x + src.w || v < src.y || v >= src.y + src.h || u >= w || v >= h) continue;
				const uint32_t p = cover[(int)v * w + (int)u];
				const unsigned alpha = mask_alpha(p, cut->mask);
				a += alpha; r += (p >> 24) * alpha; g += ((p >> 16) & 255) * alpha; b += ((p >> 8) & 255) * alpha;
			}
			if (!a) continue;
			const uint32_t p = (r / a) << 24 | (g / a) << 16 | (b / a) << 8 | ((a + 8) / 16);
			uint32_t *at = panel + y * BB_SPINE_WIDTH + x;
			*at = over(p, *at);
		}
}

bool bb_spine_recipe_render(const bb_spine_recipe *recipe, const uint32_t *cover, int width, int height,
                                        uint32_t panel[BB_SPINE_WIDTH * BB_SPINE_LENGTH])
{
	memset(panel, 0, sizeof(*panel) * BB_SPINE_WIDTH * BB_SPINE_LENGTH);
	if (!cover || width <= 0 || height <= 0 || width > 512 || height > 512 ||
	    recipe->count < 1 || recipe->count > 2 ||
	    recipe->fingerprint != bb_spine_cover_fingerprint(cover, width, height)) return false;
	for (unsigned i = 0; i < recipe->count; i++) {
		const bb_spine_cut *cut = &recipe->cut[i];
		if (!rect_valid(cut->source) || !rect_valid(cut->target) || cut->mask > BB_SPINE_RED_INK ||
		    cut->angle < 0 || cut->angle > 359 || cut->stretch < -15 || cut->stretch > 15) return false;
		render_cut(cut, cover, width, height, panel);
	}
	for (unsigned i = 0; i < BB_SPINE_WIDTH * BB_SPINE_LENGTH; i++)
		if (panel[i] & 255) return true;
	return false;
}

/* Retail stock colors for the North American NES shelf. */
static const char upright_black_stock[][18] = {
	"10yardfight", "balloonfight", "baseball", "clucluland", "donkeykong",
	"donkeykong3", "donkeykongjr", "donkeykongjrmath", "duckhunt", "excitebike",
	"golf", "gumshoe", "gyromite", "hogansalley", "iceclimber",
	"kungfu", "machrider", "mariobros", "pinball", "popeye",
	"prowrestling", "slalom", "soccer", "stackup", "supermariobros",
	"tennis", "urbanchampion", "volleyball", "wildgunman", "wreckingcrew",
};
static const struct { char title[22]; uint32_t color; } upright_stock_colors[] = {
	{"supermariobros3", 0xff00e5ff}, {"megaman2", 0xff88123b}, {"legendofzeldathe", 0xff5495bb},
	{"metroid", 0xffaea69f}, {"castlevania", 0xff4791ce}, {"kirbysadventure", 0xfffba82e},
	{"tetris", 0xffca90a9}, {"punchout", 0xff1a1a1a},
};

uint32_t bb_spine_carton_stock(const char *name, uint32_t accent)
{
	char title[40];
	unsigned n = 0;
	for (const char *p = name; *p && *p != '(' && n < sizeof(title) - 1; p++) {
		char c = *p;
		if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
		if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) title[n++] = c;
	}
	title[n] = 0;
	for (unsigned i = 0; i < sizeof(upright_black_stock) / sizeof(*upright_black_stock); i++)
		if (!strcmp(title, upright_black_stock[i])) return 0xff100e0e;
	if (accent)
		for (unsigned i = 0; i < sizeof(upright_stock_colors) / sizeof(*upright_stock_colors); i++)
			if (!strcmp(title, upright_stock_colors[i].title)) return upright_stock_colors[i].color;
	return accent;
}


static unsigned spine_texel(unsigned x, unsigned y, unsigned w)
{
	return (((y >> 3) * (w >> 3) + (x >> 3)) << 6) |
		(x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3);
}

bool bb_spine_oval(const uint32_t *pixels, int stride, int height, float u, float v,
                  float y, float w, float h, bb_spine_oval_layout *layout)
{
	const int th = height;
	const int mw = lroundf(u * stride), mh = lroundf((1 - v) * th);
	if (!pixels || stride <= 0 || th <= 0 || mw <= 0 || mw > stride || mh > th) return false;
	int oval_rows = 0;
	for (int row = mh - 1; row >= 0 && !oval_rows; row--) {
		int reds = 0;
		for (int x = 0; x < mw; x++) {
			uint32_t p = pixels[spine_texel(x, row, stride)];
			reds += (p & 255) > 128 && (int)(p >> 24) - (int)((p >> 16) & 255) > 70 &&
			        (int)(p >> 24) - (int)((p >> 8) & 255) > 60;
		}
		if (reds > 2) oval_rows = row + 1;
	}
	if (!oval_rows || w <= 4) return false;
	/* Existing cached marks include the caption below the red oval. Stop on
	 * the center of the last oval texel so linear filtering cannot sample it. */
	const float scale = fminf((w - 4) * .92f / oval_rows, h * .21f / mw);
	const float across = fmaxf(1, lroundf(scale * oval_rows));
	const float length = fmaxf(1, lroundf(scale * mw));
	const float top = bb_spine_oval_top(y, h, length);
	*layout = (bb_spine_oval_layout){ bb_spine_oval_bottom(oval_rows, th), top, across, length };
	return true;
}
