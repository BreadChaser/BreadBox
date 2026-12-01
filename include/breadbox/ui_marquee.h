/* A line of text that keeps its size and, when it is wider than its box, scrolls sideways inside it (ui_marquee.c):
 * it rests at the start (UI_MARQUEE_HOLD_START), glides to its end at UI_MARQUEE_SPEED, rests there
 * (UI_MARQUEE_HOLD_END), jumps back and goes again. Never cut, never "...". The text is measured once, when it
 * (or its box) changes; a frame only computes one offset. */
#pragma once
#include <stdbool.h>
#include "ui.h"
#include "ui_style.h"

typedef struct {
	char key[UI_MARQUEE_KEY];    /* what is shown, and whose: a new one starts again from the beginning */
	C2D_Font font;
	float size, text_w, box_w;   /* the size drawn (its own, else down to the floor), its width at that size */
	float t0;                    /* when it started */
} ui_marquee_t;

/* The text for this frame; measures and restarts only when key, text, face or box change. true: restarted. */
bool ui_marquee_set(ui_marquee_t *m, const char *key, C2D_Font font, const char *text, float size, float min,
                    float box_w, float now);
/* How far the text is moved left at `now` (0 while it fits, or while it rests at the start). */
float ui_marquee_offset(const ui_marquee_t *m, float now);
/* One whole cycle (start rest, glide, end rest) in seconds; 0 when it fits. */
float ui_marquee_cycle(const ui_marquee_t *m);
