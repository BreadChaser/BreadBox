/* The stand-in Nintendo DS core. GPL-2.0-or-later. See nds_stub.h. */
#include <string.h>
#include "nds_stub.h"
#include "cold_code.h"

/* This file goes to the layout's gaps (BB_MENU_OBJECT) and its zeroed state, where it is large, to the slot behind the
 * engine image (BB_SESSION_BSS): a Nintendo DS build keeps the shipping layout (docs/dev/loadable-core.md). */
BB_MENU_OBJECT;
BB_MENU_TEXT_STRINGS;


#define RGB565(r, g, b) ((uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))

static const uint16_t bars_top[8] = {   /* the top picture: warm bars */
	RGB565(255, 255, 255), RGB565(255, 220, 40), RGB565(255, 140, 20), RGB565(230, 50, 40),
	RGB565(170, 40, 120), RGB565(90, 40, 150), RGB565(40, 60, 170), RGB565(20, 20, 40)
};

static void fill(uint16_t *px, int x0, int y0, int w, int h, uint16_t color)
{
	for (int y = y0; y < y0 + h && y < BB_NDS_H; y++)
		for (int x = x0; x < x0 + w && x < BB_NDS_W; x++)
			if (x >= 0 && y >= 0)
				px[y * BB_NDS_W + x] = color;
}

void bb_nds_stub_reset(bb_nds_stub *s)
{
	memset(s, 0, sizeof(*s));
}

/* Corner squares tell the orientation of each picture: red top-left, green top-right, blue bottom-left, white
 * bottom-right on both; the bars and the grid tell the two pictures apart. */
static void corners(uint16_t *px)
{
	fill(px, 0, 0, BB_NDS_MARK, BB_NDS_MARK, RGB565(255, 0, 0));
	fill(px, BB_NDS_W - BB_NDS_MARK, 0, BB_NDS_MARK, BB_NDS_MARK, RGB565(0, 255, 0));
	fill(px, 0, BB_NDS_H - BB_NDS_MARK, BB_NDS_MARK, BB_NDS_MARK, RGB565(0, 0, 255));
	fill(px, BB_NDS_W - BB_NDS_MARK, BB_NDS_H - BB_NDS_MARK, BB_NDS_MARK, BB_NDS_MARK, RGB565(255, 255, 255));
}

void bb_nds_stub_frame(bb_nds_stub *s, const bb_nds_input *in)
{
	for (int x = 0; x < BB_NDS_W; x++)
		for (int y = 0; y < BB_NDS_H; y++)
			s->top[y * BB_NDS_W + x] = bars_top[x * 8 / BB_NDS_W];
	for (int y = 0; y < BB_NDS_H; y++)
		for (int x = 0; x < BB_NDS_W; x++)
			s->bottom[y * BB_NDS_W + x] = (((x >> 4) ^ (y >> 4)) & 1) ? RGB565(24, 70, 60) : RGB565(10, 40, 36);
	/* A square sweeping along the top picture shows the frames advance. */
	fill(s->top, (int)(s->frame * 2 % (BB_NDS_W - 24)), BB_NDS_H / 2 - 12, 24, 24, RGB565(0, 255, 255));
	/* The held buttons light twelve squares on a dark strip along the top picture's lower edge. */
	fill(s->top, 0, BB_NDS_H - 44, BB_NDS_W, 22, RGB565(0, 0, 0));
	for (int i = 0; i < 12; i++)
		fill(s->top, 8 + i * 20, BB_NDS_H - 40, 14, 14, (in->keys >> i) & 1 ? RGB565(255, 255, 255) : RGB565(40, 40, 60));
	/* The stylus: a cross on the bottom picture. */
	if (in->touching && in->touch_x < BB_NDS_W && in->touch_y < BB_NDS_H) {
		fill(s->bottom, (int)in->touch_x - 12, (int)in->touch_y - 1, 25, 3, RGB565(255, 255, 255));
		fill(s->bottom, (int)in->touch_x - 1, (int)in->touch_y - 12, 3, 25, RGB565(255, 255, 255));
	}
	corners(s->top);
	corners(s->bottom);
	s->frame++;
}

static bool view_fit, view_smooth;
void bb_nds_view_set(bool fit, bool smooth) { view_fit = fit; view_smooth = smooth; }
bool bb_nds_view_smooth(void) { return view_smooth; }
float bb_nds_view_scale(void) { return view_fit ? 1.25f : 1.0f; }

bool bb_nds_touch_to_screen(unsigned pad_x, unsigned pad_y, unsigned *x, unsigned *y)
{
	/* Whole-pixel arithmetic: the picture is 256x192 at 1x or 320x240 at 1.25x, centered on the 320x240 pad. */
	const unsigned w = view_fit ? 320 : BB_NDS_W, h = view_fit ? 240 : BB_NDS_H;
	const unsigned left = (320 - w) / 2, top = (240 - h) / 2;
	if (pad_x < left || pad_y < top || pad_x >= left + w || pad_y >= top + h)
		return false;
	*x = (pad_x - left) * BB_NDS_W / w;
	*y = (pad_y - top) * BB_NDS_H / h;
	return true;
}
