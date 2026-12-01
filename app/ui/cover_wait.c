/* See cover_wait.h. */
#include "cover_wait.h"
#include <stdbool.h>
#ifdef __3DS__
#include "cold_code.h"
BB_MENU_OBJECT;
#endif

enum { AREA_X = 40, AREA_Y = 88, AREA_W = 48, AREA_H = 16, DOT_CY = 96, DOT_CX0 = 52, DOT_STEP = 12 };

int cover_wait_phase(uint64_t ms) { return 1 + (int)((ms / COVER_WAIT_STEP_MS) % COVER_WAIT_STEPS); }

void cover_wait_area(int *x, int *y, int *w, int *h) { *x = AREA_X; *y = AREA_Y; *w = AREA_W; *h = AREA_H; }

// the PICA's tile order: 8x8 tiles, Morton order inside
static void put(uint16_t *tex, int tex_w, int x, int y, uint16_t c)
{
	uint16_t *row = tex + (((y >> 3) * (tex_w >> 3)) << 6);
	int ty = ((y & 1) << 1) | ((y & 2) << 2) | ((y & 4) << 3);
	row[((x >> 3) << 6) | (x & 1) | ((x & 2) << 1) | ((x & 4) << 2) | ty] = c;
}

void cover_wait_paint(uint16_t *tex, int tex_w, uint16_t body, uint16_t ink, int wait)
{
	for (int y = AREA_Y; y < AREA_Y + AREA_H; y++)
		for (int x = AREA_X; x < AREA_X + AREA_W; x++)
			put(tex, tex_w, x, y, body);
	if (wait <= 0)
		return;
	int filled = wait - 1;
	for (int i = 0; i < COVER_WAIT_DOTS; i++) {
		int cx = DOT_CX0 + i * DOT_STEP;
		for (int y = -4; y <= 4; y++)
			for (int x = -4; x <= 4; x++) {
				int d = x * x + y * y;   // a disc of radius 3.5 filled; the rest a ring of one texel
				bool on = i < filled ? d <= 12 : (d <= 12 && d >= 6);
				if (on)
					put(tex, tex_w, cx + x, DOT_CY + y, ink);
			}
	}
}
