/* A game's title down its spine, never cut: for every box of every system (shelf_scene_spines.c bakes it).
 * How it is set (lines, sizes, squeeze, places) is decided in shelf_frame.c, which host tests exercise over every
 * length of title; this file only measures with the loaded font and draws what was decided. */
#include "shelf_scene_internal.h"
#include "spine_caps.h"
#ifdef __3DS__
#include "ui_line.h"
#endif

BB_MENU_OBJECT;

#define INK_CENTER .48f    // where the middle of the letters sits in the line box, from its top
static float even(float v) { return K * roundf(v / K); }   // whole close-up pixels

// a text's width at px close-up pixels, with the font the shelf draws with
static float measure(void *unused, const char *s, float px)
{
	(void)unused;
	C2D_Text t;
	float w = 0;
	C2D_TextBufClear(shelf_scene_state.text);
	if (C2D_TextFontParse(&t, NULL, shelf_scene_state.text, s)) C2D_TextGetDimensions(&t, text_px(px * K), text_px(px * K), &w, NULL);
	return w / K;
}

// The title on a narrow jewel-case spine (shelf_frame_jewel_title_set): one line, letters as tall as the spine allows.
#define JEWEL_MOST 16    // px: the letters' line on a 17 px PlayStation spine is 15 (a pixel of air each side)
#define JEWEL_LEAST 12   // px: below this a long title prints its name before " - "
#define JEWEL_NARROW 1   // heavy letters are never narrowed: narrowed, their strokes close up; they get smaller
#define JEWEL_INK_CUT 0x48   // the font's coverage (of 255) from which a texel is ink
#define JEWEL_TRACK 1    // px between letters: the heavier letter's extra pixel keeps its gap
void shelf_scene_jewel_title(const char *title, float cx, float mid, float y0, float len, float w, u32 ink)
{
	if (!shelf_scene_live() || !shelf_scene_state.text || !title || !*title) return;
	if (spine_caps_title(title, cx, mid, y0, len, ink)) return;   // the case's own capitals; else the system font, below
#ifdef __3DS__
	char line[UI_LINE_BYTES];
	ui_line_face(NULL, &title, NULL, NULL, line);
#endif
	shelf_frame_set set;
	if (!shelf_frame_jewel_title_set(title, mid / K, y0 / K, len / K, w / K, JEWEL_MOST, JEWEL_LEAST, JEWEL_NARROW, JEWEL_TRACK, measure, NULL, &set)) return;
	const shelf_frame_line *l = &set.line[0];
	float sc = text_px(l->px * K), pen = 0, off = -even(30 * sc * INK_CENTER);
	// Sharp, heavy letters: a texel is ink or spine, never a grey fringe. The font's smoothed edge is cut at
	// JEWEL_INK_CUT coverage and what is kept is written as the ink itself (no blending); each letter is struck twice a
	// pixel apart along the line (heavier stems) and set JEWEL_TRACK px from the next.
	C2D_Flush();
	C3D_AlphaTest(true, GPU_GEQUAL, JEWEL_INK_CUT);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
	C2D_ViewSave(&shelf_scene_view_saved);
	C2D_ViewTranslate(cx, even(l->start * K));
	C2D_ViewRotate(PI / 2);
	for (const char *c = l->text; *c; ) {
		char one[5];
		int n = 1;
		while (n < 4 && ((unsigned char)c[n] & 0xc0) == 0x80) n++;
		memcpy(one, c, (size_t)n);
		one[n] = 0;
		c += n;
		C2D_Text t;
		float adv = 0;
		C2D_TextBufClear(shelf_scene_state.text);
		if (!C2D_TextFontParse(&t, NULL, shelf_scene_state.text, one)) continue;
		C2D_TextGetDimensions(&t, sc * l->squeeze, sc, &adv, NULL);
		for (int k = 0; k < 2; k++) C2D_DrawText(&t, C2D_WithColor, even(pen) + k * K, off, Z, sc * l->squeeze, sc, ink);
		pen += adv + JEWEL_TRACK * K;
	}
	C2D_ViewRestore(&shelf_scene_view_saved);
	C2D_Flush();
	C3D_AlphaTest(false, GPU_ALWAYS, 0);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
}

// The title down the spine (letter tops toward the front cover), centred on the spine's middle `mid` (kept inside
// [y0, y0 + len]), w wide, in letters of at most `most` px. outline: a 1 px ring of that colour (0 none).
void shelf_scene_spine_title(const char *title, float cx, float mid, float y0, float len, float w, float most, u32 ink, u32 outline)
{
	if (!shelf_scene_live() || !shelf_scene_state.text) return;
#ifdef __3DS__
	char line[UI_LINE_BYTES];
	ui_line_face(NULL, &title, NULL, NULL, line);
#endif
	shelf_frame_set set;
	int lines = shelf_frame_title_set(title, mid / K, y0 / K, len / K, w / K, most, measure, NULL, &set);
	for (int i = 0; i < lines; i++) {
		const shelf_frame_line *l = &set.line[i];
		C2D_Text t;
		C2D_TextBufClear(shelf_scene_state.text);
		if (!C2D_TextFontParse(&t, NULL, shelf_scene_state.text, l->text)) continue;
		C2D_TextOptimize(&t);
		float sc = text_px(l->px * K), lh = 30 * sc;
		C2D_ViewSave(&shelf_scene_view_saved);
		C2D_ViewTranslate(cx, even(l->start * K));
		C2D_ViewRotate(PI / 2);
		// across the spine: the letters' ink (caps and x-height, not the empty line box) is centred
		float off = even(l->across * K) - even(lh * INK_CENTER);
		if (outline)
			for (int d = 0; d < 4; d++)
				C2D_DrawText(&t, C2D_WithColor, (d == 0 ? -K : d == 1 ? K : 0), off + (d == 2 ? -K : d == 3 ? K : 0), Z, sc * l->squeeze, sc, outline);
		C2D_DrawText(&t, C2D_WithColor, 0, off, Z, sc * l->squeeze, sc, ink);
		C2D_ViewRestore(&shelf_scene_view_saved);
	}
}
