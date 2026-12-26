// Print the shelf label directly into a small, top-down RGB565 strip.
// As on a North American shelf the tops of the letters face the cover.
#include <string.h>
#include "forwarder_spine.h"
#include "forwarder_banner.h"
#include "spine_logo.h"
#include "box_faces.h"
#include "spine_direction.h"

#define BB_MENU_TEXT_CONST
#include "spine_caps_font.h"
#include "spine_caps_layout.h"

enum { WIDTH = BB_BANNER_SPINE_WIDTH, LENGTH = BB_BANNER_SPINE_HEIGHT, ROOM = LENGTH - 12 };

static void stock(uint16_t *strip, bool jewel, bool dark)
{
	uint16_t paper = dark ? (jewel ? 0x1083 : 0x1910) : 0xffde;
	for (unsigned y = 0; y < LENGTH; ++y) {
		uint16_t *row = strip + y * WIDTH;
		for (unsigned x = 0; x < WIDTH; ++x)
			row[x] = paper;
		if (y < 3 || y >= LENGTH - 3) {
			uint16_t end = jewel ? 0x52ab : 0x6154;
			for (unsigned x = 0; x < WIDTH; ++x)
				row[x] = end;
		}
		row[0] = row[WIDTH - 1] = 0x3186;
		row[1] = dark ? 0x4208 : 0xc638;
		row[WIDTH - 2] = dark ? 0x7bef : 0xffff;
	}
}

bool bb_forwarder_logo(uint16_t *strip, const char *system, const spine_logo_pixels *logo)
{
	if (!logo->data || !logo->w || !logo->h || logo->w > SPINE_LOGO_W || logo->h > SPINE_LOGO_H)
		return false;
	bool jewel = !strcmp(system, "ps1");
	bool scan = logo->publisher == BOX_SCAN_ART;
	unsigned across = scan ? WIDTH : WIDTH - 6;
	unsigned length = (scan ? WIDTH : jewel ? 11 : 22) * logo->w / logo->h;
	if (!scan && (!bb_spine_logo_readable(length, jewel ? 11 : 22) || length < 55))
		return false;
	unsigned room = scan ? LENGTH : ROOM;
	if (length > room) {
		across = across * room / length;
		length = room;
	}
	if (!scan && across < 12) return false;
	if (!across) across = 1;
	if (!length) length = 1;
	unsigned stride = 8;
	while (stride < logo->w + 2u)
		stride *= 2;
	bool dark = logo->light >= 130;
	if (scan) {
		for (unsigned i = 0; i < WIDTH * LENGTH; i++) strip[i] = jewel ? 0x1083 : 0x1910;
	} else stock(strip, jewel, dark);
	const uint16_t *tile = (const uint16_t *)logo->data;
	for (unsigned y = 0; y < length; ++y) {
		unsigned sx = 1 + (2 * y + 1) * logo->w / (2 * length);
		for (unsigned x = 0; x < across; ++x) {
			unsigned sy = 1 + (2 * x + 1) * logo->h / (2 * across);
			unsigned p = tile[bb_forwarder_tile_index(sx, sy, stride)];
			unsigned a = p & 15, base = (dark ? 1 : 15) * (15 - a);
			unsigned r = ((p >> 12) * a + base) * 31 / 225;
			unsigned g = (((p >> 8) & 15) * a + base) * 63 / 225;
			unsigned b = (((p >> 4) & 15) * a + base) * 31 / 225;
			strip[(y + (LENGTH - length) / 2) * WIDTH + (WIDTH + across) / 2 - 1 - x] =
				(uint16_t)(r << 11 | g << 5 | b);
		}
	}
	return true;
}

typedef struct {
	uint16_t *strip;
	const unsigned char *coverage;
	unsigned width, length, height;
} label;

static void letter(void *context, int glyph, int pen)
{
	const label *l = context;
	const spine_caps_size *size = spine_caps_size_table;
	unsigned first = 0;
	for (int i = 0; i < glyph; ++i)
		first += size->cell[i].w * size->h;
	unsigned width = size->cell[glyph].w;
	for (unsigned y = 0; y < l->length; ++y) {
		unsigned col = (2 * y + 1) * l->width / (2 * l->length);
		if (col < (unsigned)pen || col - pen >= width)
			continue;
		for (unsigned x = 0; x < l->height; ++x) {
			unsigned row = SPINE_CAPS_ABOVE + (2 * x + 1) * size->cap / (2 * l->height);
			unsigned n = first + row * width + col - pen;
			unsigned a = l->coverage[n / 2] >> (4 * (n & 1)) & 15;
			if (a) {
				// Keep the face's hinted edge coverage, with extra weight
				// for the shallow angle at the start of the loop.
				unsigned c = a >= 11 ? 31 : 2 + a * 5 / 2;
				unsigned index = (y + (LENGTH - l->length) / 2) * WIDTH + (WIDTH + l->height) / 2 - 1 - x;
				l->strip[index] = (uint16_t)(c << 11 | (2 * c + 1) << 5 | c);
			}
		}
	}
}

bool bb_forwarder_title(uint16_t *strip, const char *system, const char *title,
			const bb_forwarder_platform *io)
{
	if (!title || !*title)
		return false;
	char caps[BB_TITLE_LEN];
	unsigned n = 0;
	for (const unsigned char *p = (const unsigned char *)title; *p && n + 2 < sizeof(caps); ++p) {
		if (*p == 0xc3 && (p[1] == 0xa9 || p[1] == 0x89)) {
			caps[n++] = (char)0xc3;
			caps[n++] = (char)0x89;
			++p;
		} else if (*p < 128) {
			caps[n++] = *p >= 'a' && *p <= 'z' ? *p - 32 : *p;
		}
	}
	caps[n] = 0;
	unsigned width = spine_caps_set(spine_caps_size_table, caps, NULL, NULL);
	char *subtitle = strstr(caps, " - ");
	if (width > ROOM && subtitle && subtitle != caps) {
		*subtitle = 0;
		width = spine_caps_set(spine_caps_size_table, caps, NULL, NULL);
	}
	if (!width)
		return false;
	const bb_forwarder_menu_io *menu = io->menu;
	FILE *file = menu->open("romfs:/font/spine_caps.cov", "rb");
	if (!file)
		return false;
	unsigned char *raw = io->alloc(SPINE_CAPS_COVER_LEN);
	bool ok = raw && menu->read(raw, 1, SPINE_CAPS_COVER_LEN, file) == SPINE_CAPS_COVER_LEN;
	menu->close(file);
	if (ok) {
		bool jewel = !strcmp(system, "ps1");
		stock(strip, jewel, true);
		unsigned length = width * (jewel ? 14 : 16) / 10;
		label ink = {strip, raw, width, length > ROOM ? ROOM : length, jewel ? 24 : 18};
		spine_caps_set(spine_caps_size_table, caps, letter, &ink);
	}
	io->dealloc(raw);
	return ok;
}
