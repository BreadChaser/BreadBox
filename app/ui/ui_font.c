// The loaded fonts' own metrics, read from their glyphs (on a real 3DS the card text sat ~3 px
// under the ruled lines while it sat on them in Azahar). citro2d draws a glyph's cell top at the y it is given and
// scales every font to a 30 px cell; where the letters stand in that cell is the font's own. Nintendo's system font
// stands at about 24-25 (hardware stills); Azahar's replacement declares 25 but its letters stand at 20; the title
// font (romfs) stands at 24.3. A fixed number fits one font only, so the baseline is the bottom of the font's
// flat letters, measured once per face from its glyph sheet, with the declared baselinePos as the fallback.
#include <3ds.h>
#include <citro2d.h>
#include <stdbool.h>
#include "ui.h"
#include "ui_font.h"
#include "libui.h"
#include "app_log.h"
#include "devtools.h"
#include "cold_code.h"

#define UI_FONT_CELL 30.0f            // citro2d draws every font's cell this tall at size 1
#define UI_FONT_FLAT "HEILTxz"        // letters whose bottoms are flat on the baseline (no overshoot, no descender)
#define UI_FONT_CAPS "HEILT"          // flat-topped capitals
#define UI_FONT_INK_HALF 128          // a texel at least half covered is ink (0..255)

// A texel's place in a tiled (8x8 Morton) A4/A8 sheet.
static unsigned font_texel(int x, int y, int width)
{
	unsigned morton = (x&1) | ((y&1)<<1) | ((x&2)<<1) | ((y&2)<<2) | ((x&4)<<2) | ((y&4)<<3);
	return ((y/8)*(width/8)+x/8)*64 + morton;
}

// The first and last cell rows (0 = the cell's top) that hold ink of the letters of s at min_alpha (1..255).
// False when the sheet is not A4/A8 or no letter has ink.
bool ui_font_ink_rows(C2D_Font font, const char *s, int min_alpha, int *top, int *bottom)
{
	const TGLP_s *g = C2D_FontGetInfo(font)->tglp;
	int t = g->cellHeight, b = -1;
	if (g->sheetFmt != GPU_A4 && g->sheetFmt != GPU_A8) return false;
	for (const char *p = s; *p; p++) {
		int index = C2D_FontGlyphIndexFromCodePoint(font, (unsigned char)*p);
		int per_sheet = g->nRows*g->nLines, local = index%per_sheet;
		const u8 *sheet = g->sheetData+(index/per_sheet)*g->sheetSize;
		int ox = (local%g->nRows)*(g->cellWidth+1)+1;
		int oy = (local/g->nRows)*(g->cellHeight+1)+1;
		int width = C2D_FontGetCharWidthInfo(font, index)->glyphWidth;
		for (int row = 0; row < g->cellHeight; row++)
			for (int col = 0; col < width; col++) {
				unsigned pos = font_texel(ox+col, oy+row, g->sheetWidth);
				int alpha = g->sheetFmt == GPU_A8 ? sheet[pos] : ((sheet[pos/2] >> (4*(pos&1))) & 15) * 17;
				if (alpha >= min_alpha) { if (row < t) t = row; if (row > b) b = row; }
			}
	}
	if (b < t) return false;
	*top = t; *bottom = b;
	return true;
}

static C2D_Font face_font(int face) { return face == UI_FACE_TITLE ? libui_font() : NULL; }

extern C2D_Font theme_assets_body_font(void) __attribute__((weak));
extern uint32_t theme_assets_font_gen(void) __attribute__((weak));

#define UI_BODY_TARGET_CAP 20.2f      // target cap height in 30 px cell for hand/custom body fonts (~0.70 on hand.bcfnt)
#define UI_BODY_SCALE_MIN  0.75f
#define UI_BODY_SCALE_MAX  1.55f

// The font's baseline in its 30 px cell: the bottom edge of its flat letters' ink, else its declared baselinePos.
PSX3D_COLD static float measure_baseline(C2D_Font font, bool *measured)
{
	const TGLP_s *g = C2D_FontGetInfo(font)->tglp;
	int top, bottom;
	*measured = ui_font_ink_rows(font, UI_FONT_FLAT, UI_FONT_INK_HALF, &top, &bottom);
	return (*measured ? bottom + 1 : g->baselinePos) * UI_FONT_CELL / g->cellHeight;
}

static float baseline[2];
static bool measured[2], ready[2];
static C2D_Font body_font_ptr BB_LATE_BSS;
static uint32_t body_font_gen BB_LATE_BSS;
static float body_baseline BB_LATE_BSS;
static float body_scale BB_LATE_BSS;
static bool body_measured BB_LATE_BSS, body_ready BB_LATE_BSS;

static void refresh_body_metrics(C2D_Font cur)
{
	uint32_t gen = theme_assets_font_gen ? theme_assets_font_gen() : 0u;
	if (body_ready && body_font_ptr == cur && body_font_gen == gen)
		return;
	const TGLP_s *g = C2D_FontGetInfo(cur)->tglp;
	int top = 0, bottom = -1;
	body_measured = ui_font_ink_rows(cur, UI_FONT_FLAT, UI_FONT_INK_HALF, &top, &bottom);
	body_baseline = (body_measured ? bottom + 1 : g->baselinePos) * UI_FONT_CELL / g->cellHeight;
	float cap_h = body_measured ? (float)(bottom - top + 1) * UI_FONT_CELL / g->cellHeight
	                            : body_baseline * 0.68f;
	float sc = cap_h > 1.0f ? UI_BODY_TARGET_CAP / cap_h : 1.0f;
	if (sc < UI_BODY_SCALE_MIN) sc = UI_BODY_SCALE_MIN;
	if (sc > UI_BODY_SCALE_MAX) sc = UI_BODY_SCALE_MAX;
	body_scale = sc;
	body_font_ptr = cur;
	body_font_gen = gen;
	body_ready = true;
}

float ui_face_body_scale(void)
{
	C2D_Font cur = theme_assets_body_font ? theme_assets_body_font() : NULL;
	if (!cur) return 1.0f;
	refresh_body_metrics(cur);
	return body_scale;
}

/* The text face of every UI label: the theme's body font at its scale, else the system font (NULL, size and y kept).
 * y is where a system-font line of `size` starts; the line keeps its baseline whichever face draws it. */
const void *ui_face_body_place(float *size, float *y)
{
	C2D_Font cur = theme_assets_body_font ? theme_assets_body_font() : NULL;
	if (!cur) return NULL;
	const float base = *y + *size * ui_face_baseline(UI_FACE_SYSTEM);
	*size *= ui_face_body_scale();
	*y = base - *size * ui_face_baseline(UI_FACE_BODY);
	return cur;
}

/* What a kept measurement of body-face text depends on: the font and its generation. */
const void *ui_face_body_key(uint32_t *gen)
{
	C2D_Font cur = theme_assets_body_font ? theme_assets_body_font() : NULL;
	*gen = cur ? ui_face_font_gen(cur) : 0u;
	return cur;
}

float ui_face_baseline(int face)
{
	if (face == UI_FACE_BODY) {
		C2D_Font cur = theme_assets_body_font ? theme_assets_body_font() : NULL;
		if (!cur) return ui_face_baseline(UI_FACE_SYSTEM);
		refresh_body_metrics(cur);
		return body_baseline;
	}
	face = face == UI_FACE_TITLE;
	if (!ready[face]) {
		baseline[face] = measure_baseline(face_font(face), &measured[face]);
		ready[face] = true;
	}
	return baseline[face];
}

PSX3D_COLD void ui_font_log(void)
{
	if (!dev_enabled()) return;
	for (int face = UI_FACE_SYSTEM; face <= UI_FACE_TITLE; face++) {
		C2D_Font font = face_font(face);
		const FINF_s *f = C2D_FontGetInfo(font);
		int top = -1, bottom = -1;
		ui_font_ink_rows(font, UI_FONT_CAPS, UI_FONT_INK_HALF, &top, &bottom);
		float base = ui_face_baseline(face);
		log_printf("font %s: cell %dx%d baselinePos %d ascent %d lineFeed %d fmt %d; letters' baseline %.2f/30 (%s), caps rows %d..%d\n",
			face == UI_FACE_TITLE ? "title" : "system", f->tglp->cellWidth, f->tglp->cellHeight, f->tglp->baselinePos,
			f->ascent, f->lineFeed, f->tglp->sheetFmt, base, measured[face] ? "measured" : "declared", top, bottom);
	}
}

#if defined(__3DS__) || defined(UI_LINE_TEST)
#include <string.h>
#include "ui_line.h"
/* Keep a mixed line in one face. The bundled faces all contain printable ASCII,
 * including '?' (also their alternate glyph). Only inspect non-ASCII scalars.
 * The fit callback invokes this again for each candidate, including its dots. */
#pragma GCC push_options
#pragma GCC optimize ("Os")
static bool glyph_missing(C2D_Font font, u32 cp)
{
	int index = C2D_FontGlyphIndexFromCodePoint(font, cp);
	return index < 0 || index == C2D_FontGetInfo(font)->alterCharIndex;
}

BB_MENU_CODE C2D_Font ui_line_face(C2D_Font font, const char **line, float *size, float *y, char *buf)
{
	const u8 *s = (const u8 *)*line;
	while (*s && *s < 128) s++;
	if (!*s) return font;
	if (font) {
		for (const u8 *p = s; *p;) {
			if (*p < 128) { p++; continue; }
			u32 cp;
			int n = decode_utf8(&cp, p);
			if (n <= 0 || glyph_missing(font, cp)) goto fallback;
			p += n;
		}
		return font;
fallback:
		/* Undo the notebook's cap-height correction around its ink baseline. */
		bool body = font == theme_assets_body_font();
		if (y) *y += *size * ui_face_baseline(body ? UI_FACE_BODY : UI_FACE_TITLE);
		if (body) *size /= ui_face_body_scale();
		if (y) *y -= *size * ui_face_baseline(UI_FACE_SYSTEM);
	}
	/* A replacement may take three bytes for a two-byte scalar. The buffer
	 * accommodates the longest fitted line even in that case. */
	char *end = buf + UI_LINE_BYTES - 1;
	s = (const u8 *)*line;
	*line = buf;
	while (*s && buf < end) {
		if (*s < 128) { *buf++ = *s++; continue; }
		u32 cp;
		int n = decode_utf8(&cp, s);
		if (n <= 0 || glyph_missing(NULL, cp)) {
			if (n <= 0) n = 1;
			if (end - buf < 3) break;
			if (glyph_missing(NULL, 0x25a1)) *buf++ = '?';
			else { memcpy(buf, "□", 3); buf += 3; }
		} else {
			if (end - buf < n) break;
			memcpy(buf, s, n);
			buf += n;
		}
		s += n;
	}
	*buf = 0;
	return NULL;
}

extern void __real_ui_text_ex(C2D_Font, float, float, float, u32, u32, const char *);
BB_MENU_CODE void __wrap_ui_text_ex(C2D_Font font, float x, float y, float size, u32 color, u32 flags, const char *s)
{
	char buf[UI_LINE_BYTES];
	font = ui_line_face(font, &s, &size, &y, buf);
	__real_ui_text_ex(font, x, y, size, color, flags, s);
}
#pragma GCC pop_options
#endif
