/* How a text is set in the PlayStation spine capitals (spine_caps_font.h, include it first): which glyph each
 * character is and where each letter's ink starts. Shared by spine_caps.c (draws it) and tests/shelf_frame (checks
 * the gaps), so both set a title the same way: letters SPINE_CAPS_LETTER_GAP texels apart, words the size's space
 * apart (ink to ink), spaces at either end ignored. Pure C, no 3DS calls. */
#ifndef SPINE_CAPS_LAYOUT_H
#define SPINE_CAPS_LAYOUT_H
#include <string.h>

/* The glyph of the character at s (capitals already, UTF-8): its index, -1 when the face has none; *bytes its length. */
static inline int spine_caps_glyph(const unsigned char *s, int *bytes)
{
	*bytes = 1;
	if (s[0] == 0xc3 && s[1] == 0x89) { *bytes = 2; return SPINE_CAPS_CHARS - 1; }   /* É */
	if (s[0] < 0x21 || s[0] > 0x7e) return -1;
	const char *at = strchr(spine_caps_chars, s[0]);
	return at ? (int)(at - spine_caps_chars) : -1;
}

/* Sets text at size z: calls place(ctx, glyph, x) for each letter, x where its ink starts, in texels from the first
 * letter's ink (place may be NULL). Returns the width, first ink to last. */
typedef void (*spine_caps_place)(void *ctx, int glyph, int x);
static inline int spine_caps_set(const spine_caps_size *z, const char *text, spine_caps_place place, void *ctx)
{
	int pen = 0, prev = -1, word = 0;
	for (const unsigned char *s = (const unsigned char *)text; *s; ) {
		if (*s == ' ') { word = prev >= 0; s++; continue; }
		int bytes, g = spine_caps_glyph(s, &bytes);
		s += bytes;
		if (g < 0) continue;
		if (prev >= 0) pen += word ? z->space : SPINE_CAPS_LETTER_GAP;
		if (place) place(ctx, g, pen);
		pen += z->cell[g].w;
		prev = g;
		word = 0;
	}
	return pen;
}

#endif
