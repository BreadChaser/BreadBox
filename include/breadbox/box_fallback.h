#ifndef BB_BOX_FALLBACK_H
#define BB_BOX_FALLBACK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bb_system.h"

enum { BOX_FRONT_EDGE = 256, BOX_TITLE_LINES = 5, BOX_TITLE_BYTES = 512 };
enum { BOX_COVER_REPAINT = 254, BOX_COVER_GENERATED = 255 };
#define BOX_FRONT_CHARCOAL_RGBA 0x1b1c21ffu
#define BOX_FRONT_CHARCOAL_ABGR 0xff211c1bu

typedef struct {
	char text[BOX_TITLE_BYTES];
	int start[BOX_TITLE_LINES], length[BOX_TITLE_LINES], width[BOX_TITLE_LINES];
	int size[BOX_TITLE_LINES], squeeze[BOX_TITLE_LINES];
	int lines, font, scale, gap, height;
} box_front_title;

typedef struct box_front_strap {
	int cover_width, height, width, rows;
	uint32_t foot;
	uint8_t edge[BOX_FRONT_EDGE];
	uint32_t pixels[];
} box_front_strap;

box_front_strap *box_front_strap_extract(box_front_style style, const uint32_t *pixels, int w, int h);
box_front_style box_front_choose(box_front_style style, bool has_cover, bool selected);
void box_front_fit(const char *title, int width, int height, box_front_title *fit);
bool box_front_paint_strap(box_front_style style, const char *title, const unsigned char *font,
                          unsigned font_bytes, uint32_t *pixels, const box_front_strap *strap);

static inline bool box_front_paint(box_front_style style, const char *title, const unsigned char *font,
                                   unsigned font_bytes, uint32_t *pixels)
{
	return box_front_paint_strap(style, title, font, font_bytes, pixels, NULL);
}

#endif
