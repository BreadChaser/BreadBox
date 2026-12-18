// Prose wrapped once and kept (ui_prose.h): one text, the last one asked for. The Room's prose sheet draws its
// visible lines from here every frame; only a new text or width measures anything.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "ui_fit.h"
#include "ui_prose.h"
#include "ui_font.h"
#include "cold_code.h"

/* The one UI face (ui_font.h ui_face_body_place): the theme's body font, or the system font when it is Clean. */
void ui_text_body(float x, float y, float size, u32 color, u32 flags, const char *s)
{
	const void *face = ui_face_body_place(&size, &y);
	ui_text_ex((C2D_Font)face, x, y, size, color, flags, s);
}
float ui_body_width(float size, const char *s)
{
	float y = UI_LOOK_ZERO;
	const void *face = ui_face_body_place(&size, &y);
	return ui_text_width((C2D_Font)face, size, s);
}
const char *ui_fit_body(const char *s, float size, float width)
{
	float y = UI_LOOK_ZERO;
	const void *face = ui_face_body_place(&size, &y);
	return ui_fit_ex((C2D_Font)face, s, size, size, width, NULL);
}

static ui_prose_t kept[2];
static unsigned kept_next;

PSX3D_COLD const ui_prose_t *ui_prose_layout(const char *text, float width)
{
	if (!text) text = "";
	for (unsigned i = 0; i < 2; i++)
		if (kept[i].ok && kept[i].width == width && !strcmp(kept[i].text, text)) return &kept[i];
	ui_prose_t *const p = &kept[kept_next++ % 2];
#define prose (*p)
	prose.ok = false;
	const size_t total = strlen(text);
	if (total >= sizeof(prose.text)) return NULL;
	memcpy(prose.text, text, total + 1);
	prose.width = width;
	const char *s = prose.text;
	char line[UI_ROOM_PROSE_LINE];
	int n = 0;
	while (*s) {
		size_t len = strcspn(s, "\n"), used = 0, at_break = 0;
		while (used < len) {
			size_t next = used + 1;
			while (next < len && ((unsigned char)s[next] & 0xc0) == 0x80) next++;   // whole UTF-8 characters
			if (next >= sizeof(line)) break;
			memcpy(line, s, next);
			line[next] = 0;
			if (ui_text_width(NULL, UI_TEXT_FLOOR, line) > width) break;
			used = next;
			if (used < len && (s[used] == ' ' || strchr("/_-", s[used - 1]))) at_break = used;
		}
		const size_t fit = used >= len ? len : at_break ? at_break : used ? used : len;
		if (n >= UI_ROOM_PROSE_LINES) return NULL;
		prose.at[n] = (unsigned short)(s - prose.text);
		prose.len[n++] = (unsigned short)fit;
		s += fit;
		while (*s == ' ') s++;
		if (*s == '\n' && fit >= len) s++;
	}
	prose.n = n;
	prose.ok = true;
	return &prose;
#undef prose
}

PSX3D_COLD void ui_prose_line(const ui_prose_t *p, int i, char *out, size_t cap)
{
	if (i < 0 || i >= p->n) { if (cap) out[0] = 0; return; }
	ui_fit_copy(out, cap, p->text + p->at[i], p->len[i]);
}

// A text's line breaks, kept: a card draws the same words every frame, and measuring them (a prefix at a time) evicts the
// width cache the rest of the screen lives on. A few texts are kept (made on the heap when first asked); a longer one, or
// one of more lines, is wrapped as it is drawn.
static ui_wrap_kept_t *wrap_kept[WRAP_KEPT_TEXTS] BB_LATE_BSS;
static unsigned wrap_next BB_LATE_BSS;
BB_MENU_CODE static const ui_wrap_kept_t *wrap_find(const char *s, float size, float width)
{
	if (strlen(s) >= WRAP_KEPT_BYTES) return NULL;
	uint32_t gen;
	const void *face = ui_face_body_key(&gen);   /* the breaks belong to the face they were measured in */
	for (unsigned i = UI_LOOK_ZERO; i < WRAP_KEPT_TEXTS; i++)
		if (wrap_kept[i] && wrap_kept[i]->used && wrap_kept[i]->size == size && wrap_kept[i]->width == width && wrap_kept[i]->face == face && wrap_kept[i]->gen == gen && !strcmp(wrap_kept[i]->text, s)) return wrap_kept[i];
	ui_wrap_kept_t **at = &wrap_kept[wrap_next++ % WRAP_KEPT_TEXTS];
	if (!*at && !(*at = malloc(sizeof(**at)))) return NULL;
	ui_wrap_kept_t *k = *at;
	memset(k, UI_LOOK_ZERO, sizeof(*k));
	snprintf(k->text, sizeof(k->text), "%s", s);
	k->size = size;
	k->width = width;
	k->face = face;
	k->gen = gen;
	k->n = ui_wrap_raw(k->text, size, width, UI_LOOK_ZERO, UI_LOOK_ZERO, UI_LOOK_ZERO, UI_LOOK_ZERO, UI_LOOK_ZERO, UI_LOOK_ZERO, k);
	k->used = k->n <= WRAP_KEPT_LINES;   // more lines than kept: wrapped as drawn
	return k->used ? k : NULL;
}
/* The menu goes away at a game's launch: its kept breaks are heap blocks that would sit in the middle of the heap for the whole game. */
BB_MENU_CODE void ui_wrap_release(void)
{
	for (unsigned i = UI_LOOK_ZERO; i < WRAP_KEPT_TEXTS; i++) { free(wrap_kept[i]); wrap_kept[i] = NULL; }
	wrap_next = UI_LOOK_ZERO;
}
BB_MENU_CODE int ui_wrap_text(const char *s, float size, float width, float x, float y, float step, int first, int count, u32 color)
{
	const ui_wrap_kept_t *k = wrap_find(s, size, width);
	if (!k) return ui_wrap_raw(s, size, width, x, y, step, first, count, color, NULL);
	char line[WRAP_LINE_BYTES];
	for (int i = first; i < first + count && i < k->n; i++) {
		ui_fit_copy(line, sizeof(line), k->text + k->at[i], k->len[i]);
		ui_text_body(x, y + (i - first) * step, size, color, UI_LOOK_ZERO, line);
	}
	return k->n;
}
