/* Generated front art shares the cover texture path. Colors below are RGBA. */
#include "box_fallback.h"
#if defined(BB_RESIDENT_MODULE_BUILD) && defined(__arm__)
#include "mod_libc.h"
#else
#include <string.h>
#endif
#ifdef BB_RESIDENT_MODULE_BUILD
#define box_front_paint_strap mod_box_front_paint_strap
#endif
#pragma push_macro("BB_MENU_CONST")
#undef BB_MENU_CONST
#define BB_MENU_CONST
#include "box_caps_font.h"
#pragma pop_macro("BB_MENU_CONST")
#include "spine_caps_layout.h"

enum { SCALE_ONE = 256 };

typedef struct {
	int strap, curve, label_center, label_length;
	uint32_t top, bottom, band, lettering;
	int hinge;
	bool badge;
	const char *label;
} front_stock;

static const front_stock stocks[] = {
	[BOX_FRONT_JEWEL] = { 39, 0, 106, 158, 0x1a1a1eff, 0x0c0c0eff, 0x070809ff, 0xf5f3edff, BOX_FRONT_EDGE - BOX_FRONT_EDGE * 125 / 142, true, "PLAYSTATION" },
	[BOX_FRONT_CARTON] = { 46, 13, 133, 224, 0x1a1a1eff, 0x0c0c0eff, 0xa2a8aeff, 0x17191eff, 0, false, "GAME BOY ADVANCE" },
};

static void capitals(const char *title, char dest[BOX_TITLE_BYTES])
{
	const unsigned char *src = (const unsigned char *)title;
	int out = 0;
	while (*src && out < BOX_TITLE_BYTES - 1) {
		unsigned char ch = *src++;
		if (ch == 0xc3 && (*src == 0x89 || *src == 0xa9)) {
			if (out + 2 >= BOX_TITLE_BYTES) break;
			dest[out++] = (char)0xc3;
			dest[out++] = (char)0x89;
			src++;
			continue;
		}
		if (ch == 0xc3 && *src == 0x97) {
			ch = 'X';
			src++;
		} else if (ch == 0xe2 && src[0] == 0x80 && src[1] >= 0x93 && src[1] <= 0xa6) {
			switch (src[1]) {
			case 0x93: case 0x94: ch = '-'; break;
			case 0x98: case 0x99: ch = '\''; break;
			case 0x9c: case 0x9d: ch = '"'; break;
			case 0xa6:
				if (out + 3 >= BOX_TITLE_BYTES) goto done;
				dest[out++] = '.';
				dest[out++] = '.';
				ch = '.';
				break;
			default: src += 2; continue;
			}
			src += 2;
		} else if (ch == 0xc3 && *src >= 0x80 && *src <= 0xbf) {
			static const char latin[] =
			    "AAAAAAACEEEEIIIIDNOOOOO?OUUUUYTSAAAAAAACEEEEIIIIDNOOOOO?OUUUUYTY";
			ch = latin[*src++ - 0x80];
			if (ch == '?') continue;
		} else {
			while ((*src & 0xc0) == 0x80) src++;
		}
		if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
		if (ch <= ' ') ch = ' ';
		if (ch == ' ' || (ch < 128 && strchr(spine_caps_chars, ch))) dest[out++] = (char)ch;
	}
done:
	dest[out] = 0;
}

static int line_width(const spine_caps_size *font, const char *text, int length)
{
	int width = 0, gap = 0;
	for (int i = 0; i < length; ) {
		if (text[i] == ' ') {
			if (width) gap = font->space;
			i++;
		} else {
			int bytes;
			int glyph = spine_caps_glyph((const unsigned char *)text + i, &bytes);
			width += gap + font->cell[glyph].w;
			gap = SPINE_CAPS_LETTER_GAP;
			i += bytes;
		}
	}
	return width;
}

static bool fit_lines(box_front_title *fit, int start, int limit, int width, int max_lines, int font_index,
                      bool split, bool squeeze)
{
	const spine_caps_size *font = &spine_caps_size_table[font_index];
	while (start < limit) {
		while (start < limit && fit->text[start] == ' ') start++;
		if (start == limit) break;
		int end = start, space = start;
		while (end < limit) {
			int next = end + ((unsigned char)fit->text[end] == 0xc3 ? 2 : 1);
			if (line_width(font, fit->text + start, next - start) > width) break;
			if (fit->text[end] == ' ') space = end;
			end = next;
		}
		if (end < limit && fit->text[end] != ' ') {
			if (space > start) end = space;
			else if (!split) {
				while (end < limit && fit->text[end] != ' ') end++;
				int need = line_width(font, fit->text + start, end - start);
				if (!squeeze || need * 3 > width * 4) return false;
			}
		}
		if (fit->lines == max_lines || end == start) return false;
		int line = fit->lines++;
		fit->start[line] = start;
		fit->length[line] = end - start;
		fit->width[line] = line_width(font, fit->text + start, end - start);
		fit->size[line] = font_index;
		start = end;
	}
	return true;
}

void box_front_fit(const char *title, int width, int height, box_front_title *fit)
{
	*fit = (box_front_title){0};
	if (!title || width <= 0 || height <= 0) return;
	capitals(title, fit->text);
	int length = strlen(fit->text);
	const char *cut = strstr(fit->text, " - ");
	int skip = 3;
	if (!cut) { cut = strstr(fit->text, ": "); skip = 2; }
	int head = cut && cut != fit->text ? cut - fit->text : length;
	int sub = head + skip;
	for (int pass = 0; pass < 2; pass++) {
		for (int size = 0; size < SPINE_CAPS_SIZES; size++) {
			fit->lines = 0;
			int cap = spine_caps_size_table[size].cap;
			int gap = cap * 2 / 5 + 1;
			if (!fit_lines(fit, 0, head, width, sub < length ? 3 : 4, size, false, pass)) continue;
			int main = fit->lines;
			int small = size < SPINE_CAPS_SIZES - 1 ? size + 1 : size;
			if (sub < length && !fit_lines(fit, sub, length, width, main + 2, small, false, pass)) continue;
			int total = 0;
			for (int i = 0; i < fit->lines; i++) {
				total += spine_caps_size_table[fit->size[i]].cap;
				if (i) total += gap * (i == main && size != small ? 2 : 1);
				fit->squeeze[i] = fit->width[i] > width ? width * SCALE_ONE / fit->width[i] : SCALE_ONE;
			}
			if (total > height) continue;
			fit->font = size;
			fit->scale = SCALE_ONE;
			fit->gap = gap;
			fit->height = total;
			return;
		}
	}
	// Exceptional titles are broken at glyph boundaries and scaled uniformly.
	int size = SPINE_CAPS_SIZES - 1;
	int cap = spine_caps_size_table[size].cap;
	for (int scale = SCALE_ONE; scale > 0; scale--) {
		int gap = (cap * 2 / 5 + 1) * scale / SCALE_ONE;
		int ink = (cap * scale + SCALE_ONE - 1) / SCALE_ONE;
		fit->lines = 0;
		if (!fit_lines(fit, 0, length, width * SCALE_ONE / scale, BOX_TITLE_LINES, size, true, false))
			continue;
		int total = fit->lines ? fit->lines * (ink + gap) - gap : 0;
		if (total > height) continue;
		for (int i = 0; i < fit->lines; i++) fit->squeeze[i] = scale;
		fit->font = size;
		fit->scale = scale;
		fit->gap = gap;
		fit->height = total;
		return;
	}
	fit->lines = 0;
}

static uint32_t shade(uint32_t a, uint32_t b, int amount)
{
	uint32_t color = 255;
	for (unsigned shift = 8; shift <= 24; shift += 8) {
		unsigned lo = (a >> shift) & 255, hi = (b >> shift) & 255;
		color |= ((lo * (256 - amount) + hi * amount) >> 8) << shift;
	}
	return color;
}

static void panel(uint32_t *px, int x, int y, int w, int h, uint32_t color)
{
	for (int row = y; row < y + h; row++)
		for (int col = x; col < x + w; col++) px[row * BOX_FRONT_EDGE + col] = color;
}

static bool badge_oval(int x, int y, int center, int radius_x, int radius_y)
{
	return x * x * radius_y * radius_y + (y - center) * (y - center) * radius_x * radius_x <=
	       radius_x * radius_x * radius_y * radius_y;
}

static void badge(uint32_t *px)
{
	enum { X = 1, Y = 201, W = 29, H = 42, FRAME = 3, BAND = 8 };
	const uint32_t paper = 0xf4f2eeff, ink = 0x101012ff;
	panel(px, X, Y, W, H, 0x868685ff);
	panel(px, X + 1, Y + 1, W - 2, H - 2, ink);
	panel(px, X + FRAME, Y + BAND, W - 2 * FRAME, H - 2 * BAND, paper);
	// Small print on the header and footer reads as texture at screen size.
	for (int x = X + 5; x < X + W - 4; x++) {
		if (x % 7 == 0) continue;
		panel(px, x, Y + 4, 1, 2, x % 3 ? 0x94928dff : 0x545352ff);
		panel(px, x, Y + H - 6, 1, 2, x % 4 ? 0xaaa8a3ff : 0x595857ff);
	}

	// Draw the leaning B in quarter-texel coordinates, sampling four times at its edges.
	for (int y = BAND; y < H - BAND; y++) {
		for (int x = FRAME; x < W - FRAME; x++) {
			int covered = 0;
			for (int sy = 1; sy <= 3; sy += 2) {
				for (int sx = 1; sx <= 3; sx += 2) {
					int dx = x * 4 + sx - W * 2, dy = y * 4 + sy - H * 2;
					int u = dx - dy / 4, v = dy + dx / 4;
					bool stem = u >= -34 && u <= -13 && v >= -44 && v <= 43;
					bool bowls = badge_oval(u + 5, v, -22, 31, 23) ||
					             badge_oval(u + 1, v, 20, 36, 24);
					bool counter = (u > -15 && badge_oval(u + 4, v, -22, 17, 8)) ||
					               (u > -15 && badge_oval(u, v, 19, 20, 9));
					covered += (stem || bowls) && !counter;
				}
			}
			px[(Y + y) * BOX_FRONT_EDGE + X + x] = shade(paper, ink, covered * 64);
		}
	}
}

typedef struct {
	uint32_t *px;
	const unsigned char *font;
	unsigned offset[SPINE_CAPS_CHARS];
	int x, y, scale, across;
	uint32_t ink;
	bool rotated;
	const spine_caps_size *size;
} pen;

static void letter(void *ctx, int glyph, int at)
{
	pen *p = ctx;
	int w = p->size->cell[glyph].w, h = p->size->h;
	int first = at * p->scale / SCALE_ONE;
	int end = (at + w) * p->scale / SCALE_ONE;
	for (int row = 0; row < h * p->across / SCALE_ONE; row++) {
		int dy = row * SCALE_ONE / p->across;
		for (int col = first; col < end; col++) {
			int dx = (col - first) * SCALE_ONE / p->scale;
			if (dx >= w) dx = w - 1;
			unsigned k = p->offset[glyph] + dy * w + dx;
			int alpha = (p->font[k / 2] >> (k % 2 * 4)) & 15;
			int x = p->x + (p->rotated ? row : col);
			int y = p->y + (p->rotated ? -col : row);
			uint32_t *pixel = &p->px[y * BOX_FRONT_EDGE + x];
			*pixel = shade(*pixel, p->ink, alpha * 256 / 15);
		}
	}
}

static void set_font(pen *p, int size)
{
	unsigned offset = 0;
	for (int i = 0; i <= size; i++) {
		p->size = &spine_caps_size_table[i];
		for (int g = 0; g < SPINE_CAPS_CHARS; g++) {
			p->offset[g] = offset;
			offset += p->size->h * p->size->cell[g].w;
		}
	}
}

static void print_title(pen *p, const char *title, int left)
{
	enum { INSET = BOX_FRONT_EDGE / 12, TITLE_HEIGHT = BOX_FRONT_EDGE * 60 / 100 };
	int width = BOX_FRONT_EDGE - left - 2 * INSET;
	box_front_title fit;
	box_front_fit(title, width, TITLE_HEIGHT, &fit);
	p->across = fit.scale;
	p->rotated = false;
	p->ink = 0xf4f3efff;
	p->y = (BOX_FRONT_EDGE - fit.height) / 2;
	for (int i = 0; i < fit.lines; i++) {
		int end = fit.start[i] + fit.length[i];
		set_font(p, fit.size[i]);
		p->scale = fit.squeeze[i];
		if (i) p->y += fit.gap * (fit.size[i] != fit.size[i - 1] ? 2 : 1);
		p->x = left + INSET + width / 2 - (fit.width[i] * p->scale / SCALE_ONE) / 2;
		char saved = fit.text[end];
		fit.text[end] = 0;
		p->y -= SPINE_CAPS_ABOVE * p->across / SCALE_ONE;
		spine_caps_set(p->size, fit.text + fit.start[i], letter, p);
		fit.text[end] = saved;
		p->y += SPINE_CAPS_ABOVE * p->across / SCALE_ONE +
		        (p->size->cap * p->across + SCALE_ONE - 1) / SCALE_ONE;
	}
}

static int borrowed_strap(uint32_t *pixels, const box_front_strap *strip)
{
	for (int y = 0; y < BOX_FRONT_EDGE; y++) {
		int sy = y * strip->height / BOX_FRONT_EDGE;
		int width = strip->edge[sy] * BOX_FRONT_EDGE / strip->cover_width;
		for (int x = 0; x < width; x++) {
			int sx = x * strip->cover_width / BOX_FRONT_EDGE;
			pixels[y * BOX_FRONT_EDGE + x] = sy < strip->rows ?
			    strip->pixels[sy * strip->width + sx] : strip->foot;
		}
	}
	return strip->width * BOX_FRONT_EDGE / strip->cover_width;
}

bool box_front_paint_strap(box_front_style style, const char *title, const unsigned char *font,
                                     unsigned font_bytes, uint32_t *pixels, const box_front_strap *donor)
{
	if (style < BOX_FRONT_JEWEL || style > BOX_FRONT_CARTON || !font ||
	    font_bytes != SPINE_CAPS_COVER_LEN || !pixels) return false;
	const front_stock *stock = &stocks[style];
	for (int y = 0; y < BOX_FRONT_EDGE; y++) {
		int d = y - BOX_FRONT_EDGE / 2;
		int strap = stock->strap + stock->curve * (16384 - d * d) / 16384;
		uint32_t field = shade(stock->top, stock->bottom, y);
		for (int x = 0; x < BOX_FRONT_EDGE; x++) {
			uint32_t color = field;
			if (!donor && x < strap) {
				color = stock->band;
				if (stock->curve) {
					int sheen = x * 230 / strap;
					if (x >= strap - 5) sheen = (strap - x) * 41;
					sheen = sheen * (256 - y / 2) / 256;
					color = shade(stock->band, 0xfafcffff, sheen);
					// The carton folds at the diagonal tip of the band.
					enum { CORNER_EDGE = 32 };
					if (x + y < CORNER_EDGE) color = 0x40395eff;
				}
			}
			pixels[y * BOX_FRONT_EDGE + x] = color;
		}
	}
	pen p = { .px = pixels, .font = font, .across = SCALE_ONE, .ink = stock->lettering, .rotated = true };
	int left = stock->strap + stock->curve;
	if (donor) {
		left = borrowed_strap(pixels, donor);
	} else {
		set_font(&p, 1);
		int label_width = line_width(p.size, stock->label, (int)strlen(stock->label));
		p.scale = stock->label_length * SCALE_ONE / label_width;
		label_width = label_width * p.scale / SCALE_ONE;
		p.x = (stock->strap - p.size->h * p.across / SCALE_ONE) / 2;
		p.y = stock->label_center + label_width / 2;
		spine_caps_set(p.size, stock->label, letter, &p);
	}
	if (stock->badge) badge(pixels);
	print_title(&p, title, left);
	static const int8_t dither[16] = { -4, 0, -3, 1, 2, -2, 3, -1, -3, 1, -4, 0, 3, -1, 2, -2 };
	for (int y = 0; y < BOX_FRONT_EDGE; y++) {
		for (int x = 0; x < BOX_FRONT_EDGE; x++) {
			// Borrowed pixels already came through RGB565; don't quantize them twice.
			if (donor && x < donor->edge[y * donor->height / BOX_FRONT_EDGE] * BOX_FRONT_EDGE / donor->cover_width)
				continue;
			uint32_t *pixel = pixels + y * BOX_FRONT_EDGE + x;
			int offset = dither[(y % 4) * 4 + x % 4];
			uint32_t adjusted = 255;
			for (int shift = 8; shift <= 24; shift += 8) {
				int channel = (*pixel >> shift & 255) + (shift == 16 ? offset / 2 : offset);
				if (channel < 0) channel = 0;
				if (channel > 255) channel = 255;
				adjusted |= (uint32_t)channel << shift;
			}
			*pixel = adjusted;
		}
		if (stock->hinge) {
			// A square paper insert fills the lid beside the molded black hinge.
			uint32_t *row = pixels + y * BOX_FRONT_EDGE;
			for (int x = BOX_FRONT_EDGE - 1; x >= stock->hinge; x--)
				row[x] = row[(x - stock->hinge) * BOX_FRONT_EDGE / (BOX_FRONT_EDGE - stock->hinge)];
			for (int x = 0; x < stock->hinge; x++)
				row[x] = 0x000000ff;
		}
	}
	return true;
}
