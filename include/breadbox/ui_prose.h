/* Prose wrapped once and kept (ui_prose.c): the same line breaks as ui_wrap_lines (before a space or after "/",
 * "_" or "-" when one fits, else whole characters), measured only when the text or the width changes. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "ui_style.h"
typedef struct {
	char text[UI_ROOM_PROSE_TEXT];
	unsigned short at[UI_ROOM_PROSE_LINES], len[UI_ROOM_PROSE_LINES];
	float width;
	int n;
	bool ok;
} ui_prose_t;
/* The kept lines of text at this width, at the text floor; NULL when it is too long to keep (wrap it as drawn).
 * Two texts are kept (a prose sheet and a progress card can alternate); each stays valid until two others came. */
const ui_prose_t *ui_prose_layout(const char *text, float width);
void ui_prose_line(const ui_prose_t *p, int i, char *out, size_t cap);
#define WRAP_KEPT_TEXTS 6
#define WRAP_KEPT_BYTES 320
#define WRAP_KEPT_LINES 16
#define WRAP_LINE_BYTES 256
typedef struct { char text[WRAP_KEPT_BYTES]; float size, width; const void *face; unsigned gen; unsigned short at[WRAP_KEPT_LINES], len[WRAP_KEPT_LINES]; int n; bool used; } ui_wrap_kept_t;
/* Text wrapped by width at a size: broken after a space when one fits, else between whole characters (a path, a title
 * without spaces); paragraph breaks kept. Draws lines first..first+count-1 from (x, y), step apart; returns the number of
 * lines the whole text takes. The line breaks of a few texts are kept: asking again for the same words measures nothing. */
void ui_wrap_release(void);   /* frees the kept breaks (the menu is released at a game's launch) */
int ui_wrap_text(const char *s, float size, float width, float x, float y, float step, int first, int count, u32 color);
int ui_wrap_raw(const char *s, float size, float width, float x, float y, float step, int first, int count, u32 color, ui_wrap_kept_t *rec);   /* ui.c: the wrapping itself; rec (or NULL) records the breaks */
