// Minimal text and rectangle drawing using the system font.
#include "ui_fit.h"
#include "ui_mark.h"
#include <stdarg.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "libretro.h"
#include "theme.h"
#include "icons.h"
#include "cold_code.h"
#include "app_log.h"
#include "app_config.h"
#include "settings_ui.h"
#include "platform_video.h"
#include "app_input.h"
#include "presets.h"
#include "ui_list.h"
#include "ui_pause.h"
#include "ui_card_internal.h"
#include "ui_trace_card.h"
#include "look_style.h"
#include "ui_terms.h"
#include "ui.h"
#include "r15_screens.h"
#include "ui_guard.h"
#include "libui.h"
#include "ui_actions.h"
#include "bb_registry.h"
#include "scene.h"
#include "ui_motion.h"
#include "ui_destination.h"
#include "devtools.h"
#include "breadbox_import.h"
#include "bb_index.h"
#include "bb_update.h"
#include "uisound.h"
#include "page_turn.h"

static C2D_TextBuf textbuf;

void ui_init(void)
{
	ui_c2d_shrink(); textbuf = C2D_TextBufNew(UI_C2D_TEXT_GLYPHS);
}

void ui_exit(void)
{
	C2D_TextBufDelete(textbuf);
}

// call once per frame before drawing text
void ui_begin(void)
{
	C2D_TextBufClear(textbuf);
 breadbox_import_poll();
 // Settings and nested menus must also finish presentation publication.
 // Running cores own the system arena, so menus inside a game skip this.
 if (!bb_session_system() && !bb_update_installing() && !bb_update_committed()) bb_index_publish();
}

void ui_text(float x, float y, float size, u32 color, const char *fmt, ...)
{
	char buf[256];
	C2D_Text text;
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);

	if (!C2D_TextParse(&text, textbuf, buf))
		return; // text buffer full this frame
	C2D_TextOptimize(&text);
	C2D_DrawText(&text, C2D_WithColor, x, y, 0.5f, size, size, color);
}

// The shared fit policy (ui_fit.h) with the system font's measure. Results are cached by text, size, floor,
// width and font: menus ask for the same rows every frame.
static float measure_text(C2D_Font font, float size, const char *s);
static float fit_measure(const char *s, float size, void *font)
{
#if defined(PSX3D_TEST_PRESETS) && !defined(__3DS__)
	/* The host can disable fitting before its FreeType faces exist. Unlike
	 * direct width probes, fitting must then leave the supplied line alone. */
	if (!C2D_TextBufNew(UI_FIT_MAX)) return UI_LOOK_ZERO;
#endif
	return measure_text(font, size, s);
}
// s fitted into width: at size, or shrunk down to min, or cut with "..." at min; *out_size the size to draw.
const char *ui_fit_ex(C2D_Font font, const char *s, float size, float min, float width, float *out_size)
{
	static struct { char src[256]; float size, min, width, got; C2D_Font font; uint32_t gen; char out[256]; } cache[32];
	static unsigned next; uint32_t g = ui_face_font_gen(font);
	if (!s) s = "";
	for (unsigned i = 0; i < 32; i++)
		if (cache[i].size == size && cache[i].min == min && cache[i].width == width && cache[i].font == font && cache[i].gen == g && !strcmp(cache[i].src, s)) {
			if (out_size) *out_size = cache[i].got;
			return cache[i].out;
		}
	unsigned slot = next++ % 32;
	ui_fit_copy(cache[slot].src, sizeof(cache[slot].src), s, sizeof(cache[slot].src));
	cache[slot].size = size;
	cache[slot].min = min;
	cache[slot].width = width;
	cache[slot].font = font; cache[slot].gen = g;
	cache[slot].got = ui_fit_bounded(cache[slot].src, size, min, width, fit_measure, font, cache[slot].out, sizeof(cache[slot].out), NULL);
	if (out_size) *out_size = cache[slot].got;
	return cache[slot].out;
}
// Several lines on the shared policy (ui_fit.h ui_fit_lines_bounded), cached like ui_fit_ex: a card asks every frame.
int ui_fit_lines(C2D_Font font, const char *s, float size, float min, float width, int max, ui_fit_line *out, float *out_size)
{
	static struct { char src[256]; float size, min, width, got; int max, n; C2D_Font font; uint32_t gen; ui_fit_line line[UI_FIT_LINES_MAX]; } cache[4];
	static unsigned next; uint32_t g = ui_face_font_gen(font);
	if (!s) s = "";
	if (max > UI_FIT_LINES_MAX) max = UI_FIT_LINES_MAX;
	unsigned slot = 4;
	for (unsigned i = 0; i < 4; i++)
		if (cache[i].size == size && cache[i].min == min && cache[i].width == width && cache[i].max == max && cache[i].font == font && cache[i].gen == g && !strcmp(cache[i].src, s))
			slot = i;
	if (slot == 4) {
		slot = next++ % 4;
		ui_fit_copy(cache[slot].src, sizeof(cache[slot].src), s, sizeof(cache[slot].src));
		cache[slot].size = size;
		cache[slot].min = min;
		cache[slot].width = width;
		cache[slot].max = max;
		cache[slot].font = font; cache[slot].gen = g;
		cache[slot].n = ui_fit_lines_bounded(cache[slot].src, size, min, width, max, fit_measure, font, cache[slot].line, &cache[slot].got);
	}
	if (out_size) *out_size = cache[slot].got;
	memcpy(out, cache[slot].line, sizeof(ui_fit_line) * (size_t)cache[slot].n);
	return cache[slot].n;
}
// Shorten s with "..." so it fits width pixels at the given text size (no shrinking).
const char *ui_fit(const char *s, float size, float width) { return ui_fit_ex(NULL, s, size, size, width, NULL); }

void ui_rect(float x, float y, float w, float h, u32 color)
{
	C2D_DrawRectSolid(x, y, 0.5f, w, h, color);
}

void ui_text_ex(C2D_Font font, float x, float y, float size, u32 color, u32 flags, const char *s)
{
	C2D_Text text;
	if (!C2D_TextFontParse(&text, font, textbuf, s))
		return;
	C2D_TextOptimize(&text);
	C2D_DrawText(&text, C2D_WithColor | flags, x, y, UI_Z_TEXT, size, size, color);
}

// ld --wrap affects external calls only. Route this file's own calls too.
#ifdef __3DS__
#include "ui_line.h"
#define ui_text_ex __wrap_ui_text_ex
#endif

// Word-wrapped text in the system font, width in pixels.
void ui_text_wrap(float x, float y, float size, u32 color, float width, const char *s)
{
	C2D_Text text;
	if (!C2D_TextParse(&text, textbuf, s))
		return;
	C2D_TextOptimize(&text);
	C2D_DrawText(&text, C2D_WithColor | C2D_WordWrap, x, y, UI_Z_TEXT, size, size, color, width);
}

// A tap on the bottom screen's header (title and colour rule) means Back.
u32 ui_header_back(u32 keys)
{
	if (!(keys & KEY_TOUCH))
		return keys;
	touchPosition p;
	hidTouchRead(&p);
	return p.py < 30 ? (keys & ~KEY_TOUCH) | KEY_B : keys;
}

// The same title font, colours and rule for Controls, Settings and the game menu.
void ui_menu_header(const char *title, const char *right)
{
	const theme_t *th = theme();
	float size;   // the title font at the header size, cut with "..." before the scope (never under the floor)
	const char *t = ui_fit_ex(libui_font(), title, UI_HEADER_TITLE_SIZE, UI_TEXT_FLOOR, (right ? UI_HEADER_RIGHT - 80 : UI_HEADER_RIGHT) - UI_HEADER_LEFT, &size);
	ui_text_ex(libui_font(), UI_HEADER_LEFT, UI_HEADER_TITLE_Y, size, th->heading, 0, t);
	if (right)
		ui_text_ex(NULL, UI_HEADER_RIGHT, UI_HEADER_RIGHT_Y, UI_TEXT_FLOOR, th->heading_scope, C2D_AlignRight, ui_fit(right, UI_TEXT_FLOOR, 140));
	for (int i=0; i<4; i++)
		C2D_DrawRectSolid(UI_HEADER_LEFT+i*18, UI_HEADER_RULE_Y, 0.2f, 16, 2, th->accent[i]);
}

// Pixel-sized ASCII labels with explicit baseline/tracking. A positive width
// fits the glyph ink bounds exactly (the bottom-screen brand is 62 pixels wide).
// A negative width is a maximum: shrink long labels uniformly, never enlarge.
void ui_text_pixels(C2D_Font font, float x, float baseline, float pixels, float spacing,
	float width, u32 color, u32 align, const char *s)
{
	C2D_Text glyphs[32];
	size_t n = strlen(s);
	if (!n || n > 32) return;
	// Citro2D normalizes every font to a 30px cell, including the title font.
	float sy = pixels / 30;
	float metrics = 30.0f / C2D_FontGetInfo(font)->tglp->cellHeight;
	float advances[32], total = spacing * (n-1);
	float first_left = 0, last_right = 0;
	for (size_t i = 0; i < n; i++) {
		char ch[] = { s[i], 0 };
		if (!C2D_TextFontParse(&glyphs[i], font, textbuf, ch)) return;
		C2D_TextGetDimensions(&glyphs[i], sy, sy, &advances[i], NULL);
		charWidthInfo_s *cw = C2D_FontGetCharWidthInfo(font, C2D_FontGlyphIndexFromCodePoint(font, s[i]));
		if (i == 0) first_left = cw->left*metrics*sy;
		if (i == n-1) last_right = (cw->left + cw->glyphWidth)*metrics*sy;
		total += advances[i];
	}
	if (width != 0) total += last_right - advances[n-1] - first_left;
	float fit = total > 0 ? (width > 0 ? width/total : width < 0 ? fminf(1, -width/total) : 1) : 1;
	total *= fit;
	if (align == C2D_AlignCenter) x -= total/2;
	else if (align == C2D_AlignRight) x -= total;
	if (width != 0) x -= first_left*fit;
	for (size_t i = 0; i < n; i++) {
		C2D_DrawText(&glyphs[i], C2D_WithColor | C2D_AtBaseline,
			x, baseline, UI_Z_TEXT, sy*fit, width < 0 ? sy*fit : sy, color);
		x += (advances[i] + spacing)*fit;
	}
}

// Locate the actual ink of the six shoulder/stick labels, once per app run (ui_font.c reads the sheet).
// Font cell height includes blank padding, so centring the cell/baseline leaves
// text visibly off-centre beside vector symbols.
void ui_button_text(float x, float y, float pixels, float spacing, u32 color, int id)
{
	static bool ready[6];
	static float midline[6];
	int slot = id-RETRO_DEVICE_ID_JOYPAD_L;
	if (slot < 0 || slot >= 6) return;
	const char *s = input_ps1_name(id);
	if (!ready[slot]) {
		const TGLP_s *g = C2D_FontGetInfo(NULL)->tglp;
		int top, bottom;
		midline[slot] = ui_font_ink_rows(NULL, s, 1, &top, &bottom) ?
			((top+bottom+1)*0.5f-g->baselinePos)*30/g->cellHeight : -11;
		ready[slot] = true;
	}
	ui_text_pixels(NULL, x, y-midline[slot]*pixels/30, pixels, spacing, -68,
		color, C2D_AlignCenter, s);
}

// Controller/action marks are geometry, independent of the installed fonts.
// Coordinates are centred; size is the full height of the square face symbols.
static void symbol_line(float x, float y, float x2, float y2, float stroke, u32 c)
{
	C2D_DrawLine(x, y, c, x2, y2, c, stroke, UI_Z_TEXT);
	C2D_DrawCircleSolid(x, y, UI_Z_TEXT, stroke/2, c);
	C2D_DrawCircleSolid(x2, y2, UI_Z_TEXT, stroke/2, c);
}

// Shared action palette: touch accents and symbols, Controls highlights/icons.
u32 ui_input_color(int id)
{
 if(id==INPUT_TURBO_A)id=RETRO_DEVICE_ID_JOYPAD_A;
 if(id==INPUT_TURBO_B)id=RETRO_DEVICE_ID_JOYPAD_B;
 // Bounds include Hide (-1) and the three frontend actions (16..18).
 return g_input_palette[id >= -1 && id <= 18 ? id+1 : 3];
}

bool ui_input_symbol(int id, float x, float y, float size, u32 color)
{
 if(id==INPUT_TURBO_A)id=RETRO_DEVICE_ID_JOYPAD_A;
 if(id==INPUT_TURBO_B)id=RETRO_DEVICE_ID_JOYPAD_B;
	float r = size/2, stroke = size/11;
	color = (ui_input_color(id) & 0xffffff) | (color & 0xff000000);
	if (id == RETRO_DEVICE_ID_JOYPAD_X) {
		symbol_line(x, y-r*0.9f, x-r, y+r*0.9f, stroke, color);
		symbol_line(x-r, y+r*0.9f, x+r, y+r*0.9f, stroke, color);
		symbol_line(x+r, y+r*0.9f, x, y-r*0.9f, stroke, color);
	} else if (id == RETRO_DEVICE_ID_JOYPAD_A) {
		// Outline without painting over the button's pressed gradient.
		for (int j = 0; j < 32; j++) {
			float a = j*(2*(float)M_PI/32), b = (j+1)*(2*(float)M_PI/32);
			C2D_DrawLine(x+r*cosf(a), y+r*sinf(a), color,
				x+r*cosf(b), y+r*sinf(b), color, stroke, UI_Z_TEXT);
		}
	} else if (id == RETRO_DEVICE_ID_JOYPAD_B) {
		symbol_line(x-r*0.8f, y-r*0.8f, x+r*0.8f, y+r*0.8f, stroke, color);
		symbol_line(x+r*0.8f, y-r*0.8f, x-r*0.8f, y+r*0.8f, stroke, color);
	} else if (id == RETRO_DEVICE_ID_JOYPAD_Y) {
		symbol_line(x-r*0.85f, y-r*0.85f, x+r*0.85f, y-r*0.85f, stroke, color);
		symbol_line(x+r*0.85f, y-r*0.85f, x+r*0.85f, y+r*0.85f, stroke, color);
		symbol_line(x+r*0.85f, y+r*0.85f, x-r*0.85f, y+r*0.85f, stroke, color);
		symbol_line(x-r*0.85f, y+r*0.85f, x-r*0.85f, y-r*0.85f, stroke, color);
	} else if (id >= RETRO_DEVICE_ID_JOYPAD_UP && id <= RETRO_DEVICE_ID_JOYPAD_RIGHT) {
		float dx = id == RETRO_DEVICE_ID_JOYPAD_LEFT ? -1 : id == RETRO_DEVICE_ID_JOYPAD_RIGHT ? 1 : 0;
		float dy = id == RETRO_DEVICE_ID_JOYPAD_UP ? -1 : id == RETRO_DEVICE_ID_JOYPAD_DOWN ? 1 : 0;
		C2D_DrawTriangle(x+dx*r*0.825f, y+dy*r*0.825f, color,
			x-dx*r*0.825f-dy*r*0.8f, y-dy*r*0.825f+dx*r*0.8f, color,
			x-dx*r*0.825f+dy*r*0.8f, y-dy*r*0.825f-dx*r*0.8f, color, UI_Z_TEXT);
	} else if (id == INPUT_FF_TOGGLE || id == INPUT_FF_HOLD || id == INPUT_REWIND_HOLD) {
		float dir = id == INPUT_REWIND_HOLD ? -1 : 1;
		for (int j = 0; j < 2; j++) {
			float cx = x + (j ? 0.5f : -0.5f)*r;
			C2D_DrawTriangle(cx+dir*r*0.45f, y, color,
				cx-dir*r*0.45f, y-r*0.65f, color,
				cx-dir*r*0.45f, y+r*0.65f, color, UI_Z_TEXT);
		}
	} else if (id == RETRO_DEVICE_ID_JOYPAD_START) {
		// Rounded triangular PS1 START button.
		float ax=x-r*0.725f, bx=x+r*0.725f, h=r*0.55f;
		C2D_DrawTriangle(ax, y-h, color, ax, y+h, color, bx, y, color, UI_Z_TEXT);
		symbol_line(ax, y-h, ax, y+h, stroke, color);
		symbol_line(ax, y+h, bx, y, stroke, color);
		symbol_line(bx, y, ax, y-h, stroke, color);
	} else if (id == RETRO_DEVICE_ID_JOYPAD_SELECT) {
		// Flat rounded SELECT pill, with quarter-circle corners.
		float w=r*1.8f, h=r*0.75f, cr=r*0.18f;
		C2D_DrawRectSolid(x-w/2+cr, y-h/2, UI_Z_TEXT, w-2*cr, h, color);
		C2D_DrawRectSolid(x-w/2, y-h/2+cr, UI_Z_TEXT, w, h-2*cr, color);
		for (int i=0; i<4; i++)
			C2D_DrawCircleSolid(x+(i&1 ? 1 : -1)*(w/2-cr),
				y+(i&2 ? 1 : -1)*(h/2-cr), UI_Z_TEXT, cr, color);
	} else return false;
	return true;
}

// ---------------------------------------------------------------- floaty list
// Shared critically damped row and scroll motion; selected rows stay still at rest.
static float flist_dt(flist_t *f)
{
 u32 now = (u32)(svcGetSystemTick() / (SYSCLOCK_ARM11 / UI_MOTION_CLOCK_HZ));
 float dt = f->init && f->motion_tick ? (float)(u32)(now - f->motion_tick) / UI_MOTION_CLOCK_HZ : 0;
 f->motion_tick = now;
 return fminf(dt, UI_MOTION_UI_S);
}

void flist_update(flist_t *f, int sel, int n, int rows)
{
 rows=UI_LIST_ROWS;
	float dt = flist_dt(f);
	float lift_step = 1 - expf(-UI_MOTION_SETTLE_RATE * dt);
	if (!f->init) {
		f->hl = sel;
		f->init = true;
	}
	// keep the selection a row away from the edges when it can be
	int top = (int)(f->scroll_target + 0.5f);
	if (sel < top + 1) top = sel - 1;
	if (sel > top + rows - 2) top = sel - rows + 2;
	if (top > n - rows) top = n - rows;
	if (top < 0) top = 0;
	f->scroll_target = top;
	ui_motion_settle(&f->hl, &f->hl_v, sel, UI_MOTION_SETTLE_RATE, dt);
	ui_motion_settle(&f->scroll, &f->scroll_v, top, UI_MOTION_SETTLE_RATE, dt);
	for (int i = 0; i < FLIST_MAX && i < n; i++) {
		float target = i == sel ? 1.0f : 0.0f;
		f->lift[i] += (target - f->lift[i]) * lift_step;
	}
}

// jump straight to a selection: no scrolling or highlight glide
void flist_snap(flist_t *f, int sel, int n, int rows)
{
 rows=UI_LIST_ROWS;
	memset(f, 0, sizeof(*f));
	int top = sel - rows / 2;
	if (top > n - rows) top = n - rows;
	if (top < 0) top = 0;
	f->scroll = f->scroll_target = top;
	f->hl = sel;
	if (sel >= 0 && sel < FLIST_MAX)
		f->lift[sel] = 1;
	f->init = true;
	f->motion_tick = (u32)(svcGetSystemTick() / (SYSCLOCK_ARM11 / UI_MOTION_CLOCK_HZ));
}

int flist_row_at(const flist_t *f, float y0, float row_h, float py)
{
 y0=UI_LIST_TOP;row_h=UI_LIST_ROW;
 if(py<y0 || py>=y0+UI_LIST_ROWS*row_h)return -1;
	return (int)floorf(f->scroll + (py - y0) / row_h);
}

void flist_draw_sections(const flist_t *f, int n, int sel, float x, float y0, float w, float row_h, int rows,
	const char *(*label)(int, void *), const char *(*value)(int, void *), void *ud, u32 accent, bool (*header)(int, void *))
{
	const theme_t *th = theme();
	if (value == input_control_value) accent = input_control_color(sel);
	// highlight: soft glow, gradient bar, accent edge
	float hy = y0 + (f->hl - f->scroll) * row_h;
	int highlight_row = (int)floorf(f->hl + 0.5f);
	if (
 n>0 && sel>=0 &&
 hy > y0 - row_h && hy < y0 + rows * row_h &&
	    !(header && highlight_row >= 0 && highlight_row < n && header(highlight_row, ud))) {

		C2D_DrawRectSolid(x - 2, hy - 2, UI_LIST_GLOW_Z, w + 4, row_h + 4, th->select_glow);
		C2D_DrawRectangle(x, hy, UI_LIST_FOCUS_Z, w, row_h, th->select_top, th->select_bottom, th->select_top, th->select_bottom);
		C2D_DrawRectSolid(x, hy, UI_LIST_EDGE_Z, 3, row_h, accent);
	}
	int first = (int)floorf(f->scroll) - 1;
	for (int i = first < 0 ? 0 : first; i < n && i <= f->scroll + rows; i++) {
		float ry = y0 + (i - f->scroll) * row_h;
		// rows fade out as they slide past the list's edges
		float edge = 1.0f;
		if (ry < y0) edge = 1.0f - (y0 - ry) / row_h;
		if (ry + row_h > y0 + rows * row_h) edge = 1.0f - (ry + row_h - (y0 + rows * row_h)) / row_h;
		if (edge <= 0.02f)
			continue;
		if (header && header(i, ud) && !theme_is_room()) { look_section(x, ry, w, row_h, label(i, ud), (u8)(255 * edge)); continue; }
		if (header && header(i, ud)) {
			u8 alpha = (u8)(255 * edge);
			const char *head = ui_fit(label(i, ud), UI_LIST_TEXT, w - 24);
			ui_text_ex(NULL, x + 12, ry + (row_h - 30 * UI_LIST_TEXT) / 2, UI_LIST_TEXT, theme_alpha(th->section, alpha), 0, head);
			float hx = x + 12 + ui_text_width(NULL, UI_LIST_TEXT, head) + 8;   // the rule after the head
			if (hx < x + w - 12)
				C2D_DrawRectSolid(hx, ry + row_h / 2, 0.3f, x + w - 12 - hx, 1, theme_alpha(th->section_line, alpha));
			continue;
		}
		float lift = i < FLIST_MAX ? f->lift[i] : (i == sel);

		u8 a = (u8)(255 * edge);
		u32 col = theme_row(th, lift, a);
		float tx = x + 12 + 8 * lift;
		const char *s = label(i, ud);
 const char *right=value?value(i,ud):NULL;
 // the value keeps at most half the row (ui_fit.h: cut at the floor), the label the rest
 if(right && *right && strcmp(right,"*"))right=ui_fit(right,UI_LIST_TEXT,(w-16)*UI_CARD_VALUE_MAX);
 float reserve=right&&*right?ui_text_width(NULL,UI_LIST_TEXT,right)+16:0;
 s=ui_fit(s,UI_LIST_TEXT,w-(tx-x)-8-reserve);
		ui_text_ex(NULL, tx, ry + (row_h - 30 * UI_LIST_TEXT) / 2, UI_LIST_TEXT, col, 0, s);
		if (value) {
			const char *v = value(i, ud);
			if (value == input_control_value && input_control_slot(i) >= 0) {
				int id = input_map_get(input_control_slot(i));
				if (id >= INPUT_FF_TOGGLE && id <= INPUT_REWIND_HOLD && !((id == INPUT_REWIND_HOLD) ? game_capabilities().rewind : game_capabilities().fast_forward)) id = -1;
				C2D_Text measure;
				float vw=0;
				C2D_TextFontParse(&measure, NULL, textbuf, v);
				C2D_TextGetDimensions(&measure, UI_LIST_TEXT, UI_LIST_TEXT, &vw, NULL);
				ui_input_symbol(id, x+w-8-vw-14, ry+row_h/2, 12,
					theme_alpha(th->value, a));
			}
            if(v && !strcmp(v,"*")) {
                ui_star(x+w-14,ry+row_h/2,5.5f,ui_bar_color(UI_COL_STAR),0,.6f);
                continue;
            }
            if (v && v[0])
				ui_text_ex(NULL, x + w - 8, ry + (row_h - 30 * UI_LIST_TEXT) / 2, UI_LIST_TEXT,
					theme_alpha(th->value, a), C2D_AlignRight, ui_fit(v, UI_LIST_TEXT, (w - 16) * UI_CARD_VALUE_MAX));
		}
	}
}

void flist_draw(const flist_t *f, int n, int sel, float x, float y0, float w, float row_h, int rows,
	const char *(*label)(int, void *), const char *(*value)(int, void *), void *ud, u32 accent)
{
	flist_draw_sections(f, n, sel, x, y0, w, row_h, rows, label, value, ud, accent, NULL);
}

// Gameplay menus use the shared pause background for either core.
void ui_menu_backdrop(void)
{
 if(bb_session_active()) {
  C2D_DrawRectSolid(0,0,UI_Z_BACKDROP,UI_BOTTOM_SCREEN_WIDTH,UI_SCREEN_HEIGHT,theme()->surface);
  return;
 }
 scene_draw(true);
}

// Canonical list surface: exactly the v0.5.2 library geometry and scrollbar.
void ui_list_draw(const flist_t *f, int n, int sel,
 const char *(*label)(int, void *), const char *(*value)(int, void *), void *ud,
 u32 accent, bool (*heading)(int, void *))
{
 ui_menu_backdrop();
 flist_draw_sections(f,n,sel,0,UI_LIST_TOP,UI_LIST_WIDTH,UI_LIST_ROW,UI_LIST_ROWS,
                     label,value,ud,accent,heading);
 if(n>UI_LIST_ROWS) {
  float height=200.0f*UI_LIST_ROWS/n;
  C2D_DrawRectSolid(315,4+200.0f*f->scroll/n,.3f,3,height,theme()->scrollbar);
 }
}

void ui_list_context(const char *title,const char *right)
{
 // Context occupies the quiet strip below the list, never the first row.
 // Not drawn: the header, the open tab or the screen says where you are.
 (void)title;(void)right;
}
static u32 list_keys(const flist_t *f,int n,int *sel,u32 keys,bool horizontal)
{
 static u32 previous; static int ticks;
 u32 mask=KEY_UP|KEY_DOWN|KEY_CPAD_UP|KEY_CPAD_DOWN|KEY_L|KEY_R;
 if(horizontal) mask|=KEY_LEFT|KEY_RIGHT|KEY_CPAD_LEFT|KEY_CPAD_RIGHT;
 u32 held=input_keys_held()&mask;
 if(held!=previous || (keys&held)) {previous=held;ticks=0;}
 else if(held && ++ticks>UI_REPEAT_DELAY && (ticks-UI_REPEAT_DELAY)%UI_REPEAT_INTERVAL==0) keys|=held;
 if(n<0) return keys;
 if(!n) {*sel=0;return keys&~KEY_A;}
 u32 up=KEY_UP|KEY_CPAD_UP,down=KEY_DOWN|KEY_CPAD_DOWN;
 if(horizontal){up|=KEY_LEFT|KEY_CPAD_LEFT;down|=KEY_RIGHT|KEY_CPAD_RIGHT;}
 if((keys&up)&&*sel>0)--*sel;
 if((keys&down)&&*sel+1<n)++*sel;
 if(keys&KEY_TOUCH) {
  touchPosition t;hidTouchRead(&t);
  int row=flist_row_at(f,UI_LIST_TOP,UI_LIST_ROW,t.py);
  if(t.px<UI_LIST_WIDTH && t.py>=UI_LIST_TOP && t.py<UI_LIST_TOP+UI_LIST_ROW*UI_LIST_ROWS && row>=0 && row<n) {
   if(row==*sel) keys|=KEY_A;
   *sel=row;
  }
 }
 return keys;
}
u32 ui_list_input(const flist_t *f,int n,int *sel,u32 keys,bool horizontal)
{
 int before=*sel;keys=list_keys(f,n,sel,keys,horizontal);
 if(*sel!=before){sfx_now(SFX_MOVE);keys=ui_moved(keys);}   // only an actual move: the end of the list is silent
 return keys;
}


// Shared companions, dialogs and game messages use the shared typography.
void ui_pause_title(const char *title)
{
 const theme_t *th=theme();float dx=ui_depth(-.8f);
 C2D_DrawRectSolid(0,0,.6f,UI_TOP_SCREEN_WIDTH,UI_SCREEN_HEIGHT,th->veil);
 ui_text_body(201+dx,87,UI_FONT_PAUSED,theme_alpha(THEME_TITLE_SHADOW(th),150),C2D_AlignCenter,"PAUSED");
 ui_text_body(200+dx,86,UI_FONT_PAUSED,th->game_title,C2D_AlignCenter,"PAUSED");
 ui_text_body(200+dx,136,UI_FONT_SUBTITLE,th->game_sub,C2D_AlignCenter,ui_fit_body(title,UI_FONT_SUBTITLE,380));
 for(int i=0;i<4;i++)C2D_DrawRectSolid(140+i*30+dx,128,.65f,28,2,th->accent[i]);
}
void ui_companion_title_at(const char *title,const char *subtitle,float y,u8 alpha)
{
 float size=.9f,w=ui_body_width(size,title),x=200+ui_depth(-.8f);
 if(w>380)size*=380/w;
 ui_text_body(x+1,y+1,size,theme_alpha(THEME_TITLE_SHADOW(theme()),alpha*5/8),C2D_AlignCenter,title);
 ui_text_body(x,y,size,theme_alpha(theme()->game_title,alpha),C2D_AlignCenter,title);
 if(subtitle && *subtitle)ui_text_body(x,y+36,UI_FONT_VALUE,theme_alpha(theme()->game_sub,alpha),C2D_AlignCenter,subtitle);
}
void ui_companion_title(const char *title,const char *subtitle)
{
 ui_companion_title_at(title,subtitle,178,255);
}

/* Keep menu-only state out of the hot text helpers' shared BSS anchor. */
static const ui_destination *dialog_scene __attribute__((section(".bss.ui_destination")));
static bool dialog_drawing __attribute__((section(".bss.ui_destination")));
PSX3D_COLD const ui_destination *ui_dialog_scene_set(const ui_destination *scene)
{
 const ui_destination *previous = dialog_scene;
 dialog_scene = scene;
 return previous;
}
BB_MENU_CODE void ui_dialog_scene_tick(float dt)
{
 if (dialog_scene && dialog_scene->tick) dialog_scene->tick(dialog_scene->userdata, dt);
}
/* The scene on the top screen moves up by this many pixels (ui_top_raise) so a box along the foot (ui_desc_box) does not
 * cover its lower part. Set by the page that shows the box before it draws; 0 elsewhere. */
static float top_raise BB_LATE_BSS; static bool top_overlay BB_LATE_BSS;   /* top_overlay: an overlay is drawing; its depth test is off until it ends */
BB_MENU_CODE void ui_top_raise(float px) { top_raise = px; }
BB_MENU_CODE float ui_top_raised(void) { return top_raise; }
PSX3D_COLD void ui_destination_draw_top(const ui_destination *scene, void (*overlay)(void *), void *userdata)
{
 if (scene && scene->draw_top) {
  C3D_Mtx saved;
  const bool up = top_raise > UI_LOOK_ZERO;   /* (the paused game's CRT undoes it and fits itself above the box) */
  if (up) { C2D_ViewSave(&saved); C2D_ViewTranslate(UI_LOOK_ZERO, -top_raise); }
  scene->draw_top(scene->userdata);
  if (up) C2D_ViewRestore(&saved);
 }
 if (overlay) {
  C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
  top_overlay = true; overlay(userdata); top_overlay = false;
  C2D_Flush();
  C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
 }
}
void ui_menu_top(void *ud)
{
 (void)ud;
 // A dialog may receive this dispatcher as its backdrop. Cut any cycle
 // through it before calling another scene; no caller identity checks needed.
 if (dialog_drawing || !dialog_scene || !dialog_scene->draw_top) {scene_draw(false);return;}
 dialog_drawing=true;
 dialog_scene->draw_top(dialog_scene->userdata);
 dialog_drawing=false;
}
// Text wrapped by width at a size: broken after a space when one fits, else between whole characters (a path, a
// title without spaces); paragraph breaks kept. Draws lines first..first+count-1 from (x, y), step apart; returns
// the number of lines the whole text takes.
// (ui_wrap_text, ui_prose.c: a few texts keep their line breaks, so a frame that draws the same words measures nothing)
int ui_wrap_raw(const char *s, float size, float width, float x, float y, float step, int first, int count, u32 color, ui_wrap_kept_t *rec)
{
	const char *const base = s; char line[256];
	int lines = 0;
	while (*s) {
		size_t len = strcspn(s, "\n"), used = 0, fit = 0, at_break = 0;
		// the longest head of this paragraph that fits: before a space or after "/", "_" or "-" (a folder name)
		// when one fits, else whole characters
		while (used < len) {
			size_t next = used + 1;
			while (next < len && ((unsigned char)s[next] & 0xc0) == 0x80) next++;
			if (next >= sizeof(line)) break;
			memcpy(line, s, next); line[next] = 0;
			if (ui_body_width(size, line) > width) break;
			used = next;
			if (used < len && (s[used] == ' ' || strchr("/_-", s[used - 1]))) at_break = used;
		}
		fit = used >= len ? len : at_break ? at_break : used ? used : len;
		if (lines >= first && lines < first + count) {
			ui_fit_copy(line, sizeof(line), s, fit);
			ui_text_body(x, y + (lines - first) * step, size, color, 0, line);
		}
		if (rec && lines < WRAP_KEPT_LINES) { rec->at[lines] = (unsigned short)(s - base); rec->len[lines] = (unsigned short)fit; }
		lines++;
		s += fit;
		while (*s == ' ') s++;
		if (*s == '\n' && fit >= len) s++;
	}
	return lines;
}
#define wrap_text ui_wrap_text
int ui_wrap_lines(const char *s, float width, float x, float y, float step, int first, int count, u32 color)
{
 return wrap_text(s, UI_TEXT_FLOOR, width, x, y, step, first, count, color);
}

static void ui_progress_body(const char *title,const char *message,int percent)
{
 ui_menu_header(title,NULL);
 ui_text_ex(NULL,UI_PROGRESS_TEXT_CENTER_X,UI_PROGRESS_TEXT_Y,UI_DIALOG_TEXT,theme()->help_text,C2D_AlignCenter,ui_fit(message,UI_DIALOG_TEXT,UI_PROGRESS_TEXT_WIDTH));
 if(percent>=0) {
  if(percent>UI_PROGRESS_PERCENT_MAX)percent=UI_PROGRESS_PERCENT_MAX;
  ui_rect(UI_PROGRESS_BAR_X,UI_PROGRESS_BAR_Y,UI_PROGRESS_BAR_WIDTH,UI_PROGRESS_BAR_HEIGHT,theme()->section_line);
  ui_rect(UI_PROGRESS_BAR_X,UI_PROGRESS_BAR_Y,UI_PROGRESS_BAR_WIDTH_F*percent/UI_PROGRESS_PERCENT_MAX,UI_PROGRESS_BAR_HEIGHT,theme()->accent[0]);
 }
}
void ui_progress_draw(const char *title,const char *message,int percent)
{
 /* The pinned GBA caller also passes the bar value as text. */
 (void)message;
 r15_draw_progress_screen(title,NULL,percent,false);
}
void ui_progress_card_draw(const char *title,const char *message,int percent)
{
 C2D_DrawRectSolid(0,0,UI_Z_BACKDROP,UI_TOP_SCREEN_WIDTH,UI_SCREEN_HEIGHT,theme()->surface);
 ui_progress_body(title,message,percent);
}
void ui_game_blank(void *unused)
{
 (void)unused;
 C2D_DrawRectSolid(0,0,UI_Z_BACKDROP,UI_BOTTOM_SCREEN_WIDTH,UI_SCREEN_HEIGHT,UI_GAME_CLEAR);
}
void ui_game_notice(const char *text,bool alert)
{
 C2D_DrawRectSolid(UI_GAME_NOTICE_LEFT,178,UI_Z_NOTICE,UI_GAME_NOTICE_WIDTH,22,g_game_palette.osd_bg);   // centered on the top game screen, below the text depth
 ui_text_body(UI_GAME_NOTICE_LEFT+4,178+4,UI_FONT_VALUE,alert?g_game_palette.notice:g_game_palette.text,0,ui_fit_body(text,UI_FONT_VALUE,UI_GAME_NOTICE_WIDTH-2*4));
}

// ---------------------------------------------------------------- help panel
// Lower part of the top screen: what the selected option does and its speed
// impact. y0 is the top of the panel.
void ui_help_panel(float y0, const char *title, const char *impact, const char *text)
{
	if ((!text || !text[0]) && !impact)
		return;
	float dx = ui_depth(-0.4f);
	const theme_t *th = theme();
	C2D_DrawRectSolid(12 + dx, y0, UI_Z_NOTICE, 376, 236 - y0, th->help_bg);
	C2D_DrawRectSolid(12 + dx, y0, 0.67f, 3, 236 - y0, th->help_bar);
	float y = y0 + 6;
	if (title) {
		ui_text_body(24 + dx, y, UI_FONT_BODY, th->help_title, 0, title);
		y += 18;
	}
	if (impact) {
		ui_text_body(24 + dx, y, UI_FONT_META, th->help_impact, 0, impact);
		y += 15;
	}
	if (text && text[0]) {
		C2D_Text t;
		if (C2D_TextParse(&t, textbuf, text)) {
			C2D_TextOptimize(&t);
			C2D_DrawText(&t, C2D_WithColor | C2D_WordWrap, 24 + dx, y, 0.82f, 0.4f, 0.4f,
				th->help_text, 352.0f);
		} else ui_c2d_check_full(textbuf, UI_C2D_TEXT_GLYPHS);
	}
}

// ---------------------------------------------------------------- button bar
// The bar of touch buttons that replaces every menu's prompt line, in the
// Style with contrasting controller glyphs (like TWiLight Menu++ and
// Universal-Updater): flat tabs filling the strip edge to edge, thin dividers,
// a small icon over a one-word caption, the main action (A) filled in the
// theme's highlight colour, no button letters. B is always leftmost, A
// rightmost; physical presses light the matching tab. Colours come from the
// theme exactly as the UI mock's barTokensFor() derives them.
static float text_width(float size, const char *s) { return ui_text_width(NULL, size, s); }

/* Measured widths, kept: a card asks for the same few (its title, its rows) every frame. A font
 * handle can be reused after a theme change or a move at launch. */
#define WIDTH_CACHE 24
#define WIDTH_TEXT 128   /* a game title (BB_TITLE_LEN) with room to spare */
#ifdef __3DS__
#define WIDTH_STORE __attribute__((section(".bss.ui_width_cache")))   /* out of the pinned drawing buffer's anchor */
#else
#define WIDTH_STORE
#endif
static struct { C2D_Font font; float size, w; uint32_t gen; char s[WIDTH_TEXT]; } widths[WIDTH_CACHE] WIDTH_STORE;
static unsigned widths_next WIDTH_STORE;
float ui_text_width(C2D_Font font, float size, const char *s)
{
	if (!s) return UI_LOOK_ZERO;
	const size_t n = strlen(s);
	if (n >= WIDTH_TEXT) return measure_text(font, size, s);
	const uint32_t gen = ui_face_font_gen(font);
	for (unsigned i = UI_LOOK_ZERO; i < WIDTH_CACHE; i++)
		if (*widths[i].s && widths[i].font == font && widths[i].gen == gen && widths[i].size == size && !strcmp(widths[i].s, s)) return widths[i].w;
	const float w = measure_text(font, size, s);
	if (n) {
		unsigned i = widths_next++ % WIDTH_CACHE;
		widths[i].font = font; widths[i].gen = gen; widths[i].size = size; widths[i].w = w;
		memcpy(widths[i].s, s, n + UI_LOOK_ONE);
	}
	return w;
}
static float measure_text(C2D_Font font, float size, const char *s)
{
	static C2D_TextBuf wbuf WIDTH_STORE;   /* with the width cache: the drawing buffer keeps its place */
	if (!wbuf && !(wbuf = C2D_TextBufNew(256)))
#ifdef PSX3D_TEST_PRESETS
		;   // the host test's text stubs need no buffer
#else
		return 0;
#endif
	C2D_Text t;
	float w = 0;
	if (wbuf)
		C2D_TextBufClear(wbuf);
#ifdef __3DS__
	char line[UI_LINE_BYTES];
	font = ui_line_face(font, &s, &size, NULL, line);
#endif
	if (C2D_TextFontParse(&t, font, wbuf, s))
		C2D_TextGetDimensions(&t, size, size, &w, NULL);
	return w;
}

static u32 mix(u32 a, u32 b, float t, int alpha)
{
	int r = (int)((a & 255) + (((int)(b & 255)) - (int)(a & 255)) * t);
	int g = (int)(((a >> 8) & 255) + (((int)((b >> 8) & 255)) - (int)((a >> 8) & 255)) * t);
	int bl = (int)(((a >> 16) & 255) + (((int)((b >> 16) & 255)) - (int)((a >> 16) & 255)) * t);
	return C2D_Color32(r, g, bl, alpha);
}

u32 ui_bar_color(int which)
{
	const theme_t *th = theme();
	switch (which) {
	case UI_COL_BAR: return th->bar ? th->bar : mix(th->surface, th->shadow, 0.35f, UI_ALPHA_OPAQUE);
	case UI_COL_RULE: return mix(th->surface, th->select_top, 0.55f, UI_ALPHA_OPAQUE);
	case UI_COL_NOTICE: return theme_alpha(th->surface, 225);
	case UI_COL_STAR: return th->help_impact;
	}
	return 0;
}

static u32 flash_key;
static int flash_t;

// A five-point star from triangles; hollow draws a smaller one in its colour inside.
void ui_star(float cx, float cy, float r, u32 c, u32 hollow, float z)
{
	float px[10], py[10];
	for (int i = 0; i < 10; i++) {
		float a = -(float)M_PI / 2 + i * (float)M_PI / 5, rr = i & 1 ? r * 0.45f : r;
		px[i] = cx + cosf(a) * rr;
		py[i] = cy + sinf(a) * rr;
	}
	for (int i = 0; i < 10; i++) {
		int j = (i + 1) % 10;
		C2D_DrawTriangle(cx, cy, c, px[i], py[i], c, px[j], py[j], c, z);
	}
	if (hollow)
		ui_star(cx, cy + r * 0.06f, r * 0.55f, hollow, 0, z + UI_Z_STEP);
}

// an open circular arrow; dir 1 clockwise (rescan), -1 anticlockwise (reset)
static void bar_arc(float cx, float cy, float s, u32 ink, int dir, float z)
{
	float r = s * 0.4f, w = fmaxf(1.4f, s * 0.14f), a0 = -(float)M_PI * 0.35f, a1 = (float)M_PI * 1.25f;
	for (int i = 0; i < 10; i++) {
		float p = a0 + (a1 - a0) * i / 10, q = a0 + (a1 - a0) * (i + 1) / 10;
		C2D_DrawLine(cx + dir * cosf(p) * r, cy + sinf(p) * r, ink, cx + dir * cosf(q) * r, cy + sinf(q) * r, ink, w, z);
	}
	float hx = cx + dir * cosf(a0) * r, hy = cy + sinf(a0) * r;
	C2D_DrawTriangle(hx - dir * s * 0.3f, hy - s * 0.12f, ink, hx + dir * s * 0.12f, hy - s * 0.3f, ink,
		hx + dir * s * 0.08f, hy + s * 0.2f, ink, z);
}

// an arrow along y: dir -1 up, 1 down
static void bar_vertical_arrow(float cx, float cy, float s, u32 ink, int dir, float z)
{
	float tip = cy + dir * s * 0.45f, base = cy + dir * s * 0.02f;
	C2D_DrawTriangle(cx, tip, ink, cx - s * 0.36f, base, ink, cx + s * 0.36f, base, ink, z);
	float y0 = fminf(base, cy - dir * s * 0.4f), y1 = fmaxf(base, cy - dir * s * 0.4f);
	C2D_DrawRectSolid(cx - s * 0.11f, y0, z, s * 0.22f, y1 - y0, ink);
}

// Icons are simple shapes drawn in code, about s pixels across. All of them sit
// under the caption text, which ui_text_ex draws at 0.7.
static void bar_icon(int icon, float cx, float cy, float s, u32 ink, u32 bg, bool on)
{
	const float z = 0.68f, w = fmaxf(1.5f, s * 0.15f);
	// the Dreamstale glyph (icons.c); a favourite is a gold star on a soft fill
	u32 gold = ui_bar_color(UI_COL_STAR);
	if (icon == UI_ICON_STAR && on)
		ui_star(cx, cy + 0.5f, s * 0.42f, theme_alpha(gold, 150), 0, z - UI_Z_STEP);
	if (icons_glyph(icon, cx, cy, icon == UI_ICON_STAR && on ? gold : ink, z))
		return;
	switch (icon) {
	case UI_ICON_STAR:
		ui_star(cx, cy, s * 0.62f, on ? ui_bar_color(UI_COL_STAR) : ink, on ? 0 : bg, z);
		break;
	case UI_ICON_SORT:
		for (int i = 0; i < 3; i++)
			C2D_DrawRectSolid(cx - s * 0.5f, cy - s * 0.42f + i * s * 0.36f, z, s * (1 - i * 0.3f), fmaxf(1.5f, s * 0.16f), ink);
		break;
	case UI_ICON_RESCAN:
		bar_arc(cx, cy, s, ink, 1, z);
		break;
	case UI_ICON_RESET:
		bar_arc(cx, cy, s, ink, -1, z);
		break;
	case UI_ICON_LEFT:
		C2D_DrawTriangle(cx - s * 0.32f, cy, ink, cx + s * 0.22f, cy - s * 0.4f, ink, cx + s * 0.22f, cy + s * 0.4f, ink, z);
		break;
	case UI_ICON_RIGHT:
		C2D_DrawTriangle(cx + s * 0.32f, cy, ink, cx - s * 0.22f, cy - s * 0.4f, ink, cx - s * 0.22f, cy + s * 0.4f, ink, z);
		break;
	case UI_ICON_FOLDER:
		C2D_DrawRectSolid(cx - s * 0.5f, cy - s * 0.3f, z, s * 0.4f, s * 0.15f, ink);
		C2D_DrawRectSolid(cx - s * 0.5f, cy - s * 0.18f, z, s, s * 0.55f, ink);
		break;
	case UI_ICON_BACK:   // the mock's arrow: a head and a shaft
		C2D_DrawTriangle(cx - s * 0.5f, cy, ink, cx, cy - s * 0.42f, ink, cx, cy + s * 0.42f, ink, z);
		C2D_DrawRectSolid(cx - 1, cy - s * 0.15f, z, s * 0.5f + 1, s * 0.3f, ink);
		break;
	case UI_ICON_PLAY:
		C2D_DrawTriangle(cx - s * 0.3f, cy - s * 0.42f, ink, cx - s * 0.3f, cy + s * 0.42f, ink, cx + s * 0.42f, cy, ink, z);
		break;
	case UI_ICON_START:   // back to the start: a bar, PLAY's triangle pointing back at it
		C2D_DrawRectSolid(cx - s * 0.45f, cy - s * 0.42f, z, w, s * 0.84f, ink);
		C2D_DrawTriangle(cx + s * 0.42f, cy - s * 0.42f, ink, cx + s * 0.42f, cy + s * 0.42f, ink, cx - s * 0.24f, cy, ink, z);
		break;
	case UI_ICON_CHECK:
		C2D_DrawLine(cx - s * 0.45f, cy, ink, cx - s * 0.12f, cy + s * 0.35f, ink, w * 1.3f, z);
		C2D_DrawLine(cx - s * 0.18f, cy + s * 0.35f, ink, cx + s * 0.48f, cy - s * 0.38f, ink, w * 1.3f, z);
		break;
	case UI_ICON_CROSS:
		C2D_DrawLine(cx - s * 0.38f, cy - s * 0.38f, ink, cx + s * 0.38f, cy + s * 0.38f, ink, w * 1.3f, z);
		C2D_DrawLine(cx - s * 0.38f, cy + s * 0.38f, ink, cx + s * 0.38f, cy - s * 0.38f, ink, w * 1.3f, z);
		break;
	case UI_ICON_PLUS:
		C2D_DrawRectSolid(cx - s * 0.45f, cy - w * 0.65f, z, s * 0.9f, w * 1.3f, ink);
		C2D_DrawRectSolid(cx - w * 0.65f, cy - s * 0.45f, z, w * 1.3f, s * 0.9f, ink);
		break;
	case UI_ICON_TRASH:   // lid with a handle, a body with two slots
		C2D_DrawRectSolid(cx - s * 0.12f, cy - s * 0.5f, z, s * 0.24f, s * 0.1f, ink);
		C2D_DrawRectSolid(cx - s * 0.45f, cy - s * 0.4f, z, s * 0.9f, s * 0.12f, ink);
		C2D_DrawRectSolid(cx - s * 0.34f, cy - s * 0.22f, z, s * 0.68f, s * 0.7f, ink);
		C2D_DrawRectSolid(cx - s * 0.14f, cy - s * 0.12f, z + UI_Z_STEP, 1, s * 0.5f, bg);
		C2D_DrawRectSolid(cx + s * 0.12f, cy - s * 0.12f, z + UI_Z_STEP, 1, s * 0.5f, bg);
		break;
	case UI_ICON_SAVE:   // an arrow down into a tray
	case UI_ICON_LOAD:   // an arrow up out of it
		bar_vertical_arrow(cx, cy - s * 0.1f, s * 0.85f, ink, icon == UI_ICON_SAVE ? 1 : -1, z);
		C2D_DrawRectSolid(cx - s * 0.48f, cy + s * 0.42f, z, s * 0.96f, w, ink);
		break;
	case UI_ICON_UP:
		bar_vertical_arrow(cx, cy, s, ink, -1, z);
		break;
	case UI_ICON_OPEN:   // a chevron
		C2D_DrawLine(cx - s * 0.18f, cy - s * 0.42f, ink, cx + s * 0.24f, cy, ink, w * 1.3f, z);
		C2D_DrawLine(cx + s * 0.24f, cy, ink, cx - s * 0.18f, cy + s * 0.42f, ink, w * 1.3f, z);
		break;
	case UI_ICON_CHANGE:   // two small arrow heads apart
		C2D_DrawTriangle(cx - s * 0.5f, cy, ink, cx - s * 0.1f, cy - s * 0.36f, ink, cx - s * 0.1f, cy + s * 0.36f, ink, z);
		C2D_DrawTriangle(cx + s * 0.5f, cy, ink, cx + s * 0.1f, cy - s * 0.36f, ink, cx + s * 0.1f, cy + s * 0.36f, ink, z);
		break;
	case UI_ICON_TOGGLE:   // a switch: a capsule and its knob
		C2D_DrawCircleSolid(cx - s * 0.26f, cy, z, s * 0.26f, ink);
		C2D_DrawCircleSolid(cx + s * 0.26f, cy, z, s * 0.26f, ink);
		C2D_DrawRectSolid(cx - s * 0.26f, cy - s * 0.26f, z, s * 0.52f, s * 0.52f, ink);
		C2D_DrawCircleSolid(cx + s * 0.26f, cy, z + UI_Z_STEP, s * 0.17f, bg);
		break;
	case UI_ICON_DISC:
		C2D_DrawCircleSolid(cx, cy, z, s * 0.48f, ink);
		C2D_DrawCircleSolid(cx, cy, z + UI_Z_STEP, s * 0.13f, bg);
		break;
	case UI_ICON_EXIT:   // an open box and an arrow leaving it
		C2D_DrawRectSolid(cx - s * 0.48f, cy - s * 0.42f, z, w, s * 0.84f, ink);
		C2D_DrawRectSolid(cx - s * 0.48f, cy - s * 0.42f, z, s * 0.4f, w, ink);
		C2D_DrawRectSolid(cx - s * 0.48f, cy + s * 0.42f - w, z, s * 0.4f, w, ink);
		C2D_DrawRectSolid(cx - s * 0.18f, cy - w / 2, z, s * 0.4f, w, ink);
		C2D_DrawTriangle(cx + s * 0.5f, cy, ink, cx + s * 0.18f, cy - s * 0.3f, ink, cx + s * 0.18f, cy + s * 0.3f, ink, z);
		break;
	case UI_ICON_TV:   // a CRT with rabbit ears
		C2D_DrawRectSolid(cx - s * 0.55f, cy - s * 0.3f, z, s * 1.1f, s * 0.8f, ink);
		C2D_DrawRectSolid(cx - s * 0.4f, cy - s * 0.18f, z + UI_Z_STEP, s * 0.6f, s * 0.56f, bg);
		C2D_DrawLine(cx, cy - s * 0.3f, ink, cx - s * 0.32f, cy - s * 0.62f, ink, w, z);
		C2D_DrawLine(cx, cy - s * 0.3f, ink, cx + s * 0.32f, cy - s * 0.62f, ink, w, z);
		break;
	case UI_ICON_BOOKS:   // spines on a shelf, one leaning
		for (int i = 0; i < 3; i++)
			C2D_DrawRectSolid(cx - s * 0.5f + i * s * 0.3f, cy - s * (0.4f - i % 2 * 0.1f), z, s * 0.2f, s * (0.8f - i % 2 * 0.1f), ink);
		C2D_DrawLine(cx + s * 0.3f, cy + s * 0.4f, ink, cx + s * 0.55f, cy - s * 0.3f, ink, w * 1.3f, z);
		C2D_DrawRectSolid(cx - s * 0.6f, cy + s * 0.4f, z, s * 1.2f, w, ink);
		break;
	case UI_ICON_SCOPE:   // a screen with a trace, two knobs
		C2D_DrawRectSolid(cx - s * 0.6f, cy - s * 0.42f, z, s * 1.2f, s * 0.84f, ink);
		C2D_DrawRectSolid(cx - s * 0.48f, cy - s * 0.3f, z + UI_Z_STEP, s * 0.6f, s * 0.6f, bg);
		for (int i = 0; i < 4; i++)
			C2D_DrawLine(cx - s * 0.42f + i * s * 0.12f, cy + (i % 2 ? s : -s) * 0.15f, ink,
				cx - s * 0.3f + i * s * 0.12f, cy + (i % 2 ? -s : s) * 0.15f, ink, w, z + 0.002f);
		C2D_DrawCircleSolid(cx + s * 0.35f, cy - s * 0.12f, z + UI_Z_STEP, s * 0.1f, bg);
		C2D_DrawCircleSolid(cx + s * 0.35f, cy + s * 0.18f, z + UI_Z_STEP, s * 0.08f, bg);
		break;
	case UI_ICON_QR:   // three finder squares
		for (int i = 0; i < 3; i++) {
			float qx = cx + (i == 1 ? s * 0.1f : -s * 0.5f), qy = cy + (i == 2 ? s * 0.1f : -s * 0.5f);
			C2D_DrawRectSolid(qx, qy, z, s * 0.4f, s * 0.4f, ink);
			C2D_DrawRectSolid(qx + w, qy + w, z + UI_Z_STEP, s * 0.4f - w * 2, s * 0.4f - w * 2, bg);
		}
		C2D_DrawRectSolid(cx + s * 0.2f, cy + s * 0.2f, z, s * 0.2f, s * 0.2f, ink);
		break;
	case UI_ICON_PADS:   // a controller
		C2D_DrawRectSolid(cx - s * 0.6f, cy - s * 0.25f, z, s * 1.2f, s * 0.5f, ink);
		C2D_DrawCircleSolid(cx - s * 0.5f, cy + s * 0.15f, z, s * 0.25f, ink);
		C2D_DrawCircleSolid(cx + s * 0.5f, cy + s * 0.15f, z, s * 0.25f, ink);
		C2D_DrawCircleSolid(cx + s * 0.3f, cy - s * 0.05f, z + UI_Z_STEP, s * 0.08f, bg);
		C2D_DrawRectSolid(cx - s * 0.45f, cy - s * 0.05f, z + UI_Z_STEP, s * 0.25f, w, bg);
		break;
	case UI_ICON_TOGETHER:   // two controllers, one in front of the other (Play together)
		for (int i = 0; i < 2; i++) {
			float q = s * 0.6f, px = cx + (i ? s * 0.22f : -s * 0.22f), py = cy + (i ? s * 0.2f : -s * 0.2f), zz = z + i * 0.004f;
			if (i)   // the front one clears a margin round itself in the bar's colour
				C2D_DrawRectSolid(px - q * 0.66f - 1, py - q * 0.36f - 1, zz - UI_Z_STEP, q * 1.2f + 2, q * 0.66f + 2, bg);
			C2D_DrawRectSolid(px - q * 0.6f, py - q * 0.25f, zz, q * 1.2f, q * 0.5f, ink);
			C2D_DrawCircleSolid(px - q * 0.5f, py + q * 0.15f, zz, q * 0.25f, ink);
			C2D_DrawCircleSolid(px + q * 0.5f, py + q * 0.15f, zz, q * 0.25f, ink);
			C2D_DrawRectSolid(px - q * 0.45f, py - q * 0.05f, zz + UI_Z_STEP, q * 0.25f, w, bg);
		}
		break;
	case UI_ICON_SLIDERS:   // three sliders, knobs at different places
		for (int i = 0; i < 3; i++) {
			float ly = cy + (i - 1) * s * 0.36f, kx = cx + ((i * 2 + 1) % 3 - 1) * s * 0.26f;
			C2D_DrawRectSolid(cx - s * 0.5f, ly - w / 2, z, s, w, ink);
			C2D_DrawCircleSolid(kx, ly, z + UI_Z_STEP, s * 0.14f, ink);
			C2D_DrawCircleSolid(kx, ly, z + 0.002f, s * 0.06f, bg);
		}
		break;
	case UI_ICON_PAUSE:   // two bars: the in-game menu (it pauses)
		for (int i = 0; i < 2; i++)
			C2D_DrawRectSolid(cx + (i ? 0.12f : -0.36f) * s, cy - s * 0.42f, z, s * 0.24f, s * 0.84f, ink);
		break;
	case UI_ICON_FF:   // two arrow heads right
	case UI_ICON_REWIND: {   // and left
		float dir = icon == UI_ICON_FF ? 1 : -1;
		for (int i = 0; i < 2; i++) {
			float tx = cx + (i ? 0.26f : -0.26f) * s;
			C2D_DrawTriangle(tx + dir * s * 0.24f, cy, ink, tx - dir * s * 0.2f, cy - s * 0.36f, ink,
				tx - dir * s * 0.2f, cy + s * 0.36f, ink, z);
		}
		break;
	}
	case UI_ICON_SUN:   // a disc with eight rays
		C2D_DrawCircleSolid(cx, cy, z, s * 0.2f, ink);
		for (int i = 0; i < 8; i++) {
			float a = i * UI_CARD_SUN_STEP;
			C2D_DrawLine(cx + cosf(a) * s * 0.34f, cy + sinf(a) * s * 0.34f, ink,
				cx + cosf(a) * s * 0.5f, cy + sinf(a) * s * 0.5f, ink, w, z);
		}
		break;
	case UI_ICON_MOON: {   // a crescent as geometry (it paints no background): the band between the moon's
		// circle and an equal circle offset up-right, from one tip to the other, in strips
		float R = s * 0.34f, ox = s * 0.18f, oy = -s * 0.12f, pi = (float)M_PI;
		float L = sqrtf(ox * ox + oy * oy), h = sqrtf(R * R - L * L / 4), px = -oy / L * h, py = ox / L * h;
		float ax = ox / 2 + px, ay = oy / 2 + py, bx = ox / 2 - px, by = oy / 2 - py;
		float a0 = atan2f(ay, ax), b0 = atan2f(ay - oy, ax - ox);
		float da = remainderf(atan2f(by, bx) - a0, pi + pi), db = remainderf(atan2f(by - oy, bx - ox) - b0, pi + pi);
		da = da > 0 ? da - pi - pi : da + pi + pi;   // the lit edge goes the long way round
		for (int i = 0; i < 12; i++) {
			float t0 = (float)i / 12, t1 = (float)(i + 1) / 12;
			float o0x = cx + R * cosf(a0 + da * t0), o0y = cy + R * sinf(a0 + da * t0), o1x = cx + R * cosf(a0 + da * t1), o1y = cy + R * sinf(a0 + da * t1);
			float q0x = cx + ox + R * cosf(b0 + db * t0), q0y = cy + oy + R * sinf(b0 + db * t0);
			float q1x = cx + ox + R * cosf(b0 + db * t1), q1y = cy + oy + R * sinf(b0 + db * t1);
			C2D_DrawTriangle(o0x, o0y, ink, o1x, o1y, ink, q0x, q0y, ink, z);
			C2D_DrawTriangle(q0x, q0y, ink, o1x, o1y, ink, q1x, q1y, ink, z);
		}
		(void)bg;
		break;
	}
	}
}

void ui_icon_draw(int icon, float cx, float cy, float s, u32 ink, u32 bg) { bar_icon(icon, cx, cy, s, ink, bg, false); }

// buttons without their own icon: B goes back, A confirms
static int bar_icon_of(const ui_button_t *p)
{
	return p->icon ? p->icon : p->key == KEY_B ? UI_ICON_BACK : p->key == KEY_A ? UI_ICON_CHECK : UI_ICON_NONE;
}

// The controller glyph of a key in the system font (A B X Y L R; "" for the others): shown beside a bar icon
// Icons stand on their own, with controller glyphs instead of words on buttons.
static const char *key_glyph(u32 key)
{
	switch (key) {
	case KEY_A: return "\xee\x80\x80";
	case KEY_B: return "\xee\x80\x81";
	case KEY_X: return "\xee\x80\x82";
	case KEY_Y: return "\xee\x80\x83";
	case KEY_L: return "\xee\x80\x84";
	case KEY_R: return "\xee\x80\x85";
	}
	return "";
}
// SELECT and START have no glyph in the system font: their cue is the button's printed name in an outline,
// as on the console (a controller reference, not a caption)
static const char *key_word(u32 key)
{
	return key == KEY_SELECT ? "SEL" : key == KEY_START ? "START" : NULL;
}
// the width of a key's cue at the glyph size (0: a key with no cue, such as the room's places)
static float key_cue_width(u32 key)
{
	const char *g = key_glyph(key), *w = key_word(key);
	return g[0] ? text_width(BAR_GLYPH_SIZE, g) : w ? text_width(BAR_GLYPH_SIZE, w) + BAR_PILL_PAD * 2 : 0;
}
static void key_cue(u32 key, float x, float cy, u32 ink, u32 face)
{
	const char *g = key_glyph(key), *w = key_word(key);
	if (g[0]) {
		ui_text_ex(NULL, x, cy - 15 * BAR_GLYPH_SIZE, BAR_GLYPH_SIZE, ink, 0, g);
		return;
	}
	if (!w)
		return;
	float ww = key_cue_width(key), h = 30 * BAR_GLYPH_SIZE;
	C2D_DrawRectSolid(x, cy - h / 2, 0.68f, ww, h, ink);   // the button's outline
	C2D_DrawRectSolid(x + 1, cy - h / 2 + 1, 0.68f + 0.001f, ww - 2, h - 2, face);
	ui_text_ex(NULL, x + BAR_PILL_PAD, cy - 15 * BAR_GLYPH_SIZE, BAR_GLYPH_SIZE, ink, 0, w);
}
// one tab's icon and its button's cue, centred together in the bar
static void bar_mark(int icon, u32 key, float cx, u32 ink, u32 face, bool on)
{
	float gw = key_cue_width(key);
	float iw = icon != UI_ICON_NONE ? BAR_ICON_R * 2 : 0, gap = iw > 0 && gw > 0 ? BAR_GLYPH_GAP : 0;
	float x = cx - (iw + gap + gw) / 2;
	if (iw > 0)
		bar_icon(icon, x + BAR_ICON_R, BAR_ICON_ALONE_Y, BAR_ICON_R, ink, face, on);
	if (gw > 0)
		key_cue(key, x + iw + gap, BAR_ICON_ALONE_Y, ink, face);
}

static void bar_cell(int icon, u32 key, const char *word, float cx, float w, u32 ink, u32 face, bool on)   // Room: icon + button (word NULL); list looks: icon over word
{
	if (!word) { bar_mark(icon, key, cx, ink, face, on); return; }
	bar_icon(icon, cx, UI_LOOK_BAR_ICON_Y, UI_LOOK_BAR_ICON_R, ink, face, on);
	look_bar_word(word, cx, w, ink);
}
// B first, A last, the others in the order given; every tab is the same width.
static int bar_layout(const ui_button_t *b, int n, int *order, float *x, float *w)
{
	int m = 0;
	for (int i = 0; i < n; i++) if (b[i].key == KEY_B) order[m++] = i;
	for (int i = 0; i < n; i++) if (b[i].key != KEY_B && b[i].key != KEY_A) order[m++] = i;
	for (int i = 0; i < n; i++) if (b[i].key == KEY_A) order[m++] = i;
	if (!theme_is_room()) return look_bar_cells(b, order, m, x, w);   // the list themes: each cell holds its whole word
	for (int i = 0; i < m; i++) {
		x[i] = UI_BOTTOM_SCREEN_WIDTH_F * i / m;
		w[i] = UI_BOTTOM_SCREEN_WIDTH_F * (i + 1) / m - x[i];
	}
	return m;
}

void ui_bar_draw(const ui_button_t *b, int n)
{
	if (n > UI_BAR_MAX) n = UI_BAR_MAX;
	// everything under the text, which ui_text_ex draws at 0.7
	const theme_t *th = theme();
	u32 strip = ui_bar_color(UI_COL_BAR);
	C2D_DrawRectSolid(0, BAR_TOP, 0.64f, UI_BOTTOM_SCREEN_WIDTH, UI_SCREEN_HEIGHT - BAR_TOP, strip);
	int order[UI_BAR_MAX];
	float xs[UI_BAR_MAX], ws[UI_BAR_MAX];
	int m = bar_layout(b, n, order, xs, ws);
 for(int i=UI_LOOK_ZERO;i<m;i++)ui_trace_button(b[order[i]].key,b[order[i]].label,(int)xs[i],BAR_TOP,(int)ws[i],UI_SCREEN_HEIGHT-BAR_TOP);
	u32 main_face = mix(th->select_bottom, th->select_top, 0.2f, UI_ALPHA_OPAQUE);   // the mock's btnMainBottom
	u32 divider = theme_alpha(ui_bar_color(UI_COL_RULE), 110);
	u32 ink = theme_row(th, 0.6f, UI_ALPHA_OPAQUE), ink_main = theme_row(th, 1, UI_ALPHA_OPAQUE);
	bool words = !theme_is_room();   // the list looks: the icon over its word (PSX3D v0.5.2)
	if (flash_t > 0)
		flash_t--;
	for (int i = 0; i < m; i++) {
		const ui_button_t *p = &b[order[i]];
		float x = xs[i], w = ws[i], cx = x + w / 2;
		bool main = p->key == KEY_A, lit = flash_t > 0 && flash_key == p->key;
		u32 face = main ? main_face : strip;
		if (main)
			C2D_DrawRectSolid(x, BAR_TOP, UI_Z_BAND, w, UI_SCREEN_HEIGHT - BAR_TOP, main_face);
		else if (i)
			C2D_DrawRectSolid(x, BAR_TOP + 4, UI_Z_BAND, 1, UI_SCREEN_HEIGHT - BAR_TOP - 8, divider);
		if (lit)
			C2D_DrawRectSolid(x, BAR_TOP, 0.655f, w, UI_SCREEN_HEIGHT - BAR_TOP, mix(th->select_top, th->text_bright, 0.45f, 110 * flash_t / 9));
		u32 c = main || lit ? ink_main : ink;
		bar_cell(bar_icon_of(p), p->key, words ? look_bar_label(p) : NULL, cx, w, c, face, p->on);
	}
	ui_c2d_check_full(textbuf, UI_C2D_TEXT_GLYPHS);
}

// Tabs (the room's places): the bar's look, the given order, one tab raised.
// Every tab is its icon alone, centred in the bar;
// the raised tab is told by its highlight, never by a word. Hit boxes are the full tab width.
static void tabs_draw(const ui_button_t *b, int n, int lit, bool icons_only)
{
	if (n > UI_BAR_MAX) n = UI_BAR_MAX;
	const theme_t *th = theme();
	u32 strip = ui_bar_color(UI_COL_BAR);
	C2D_DrawRectSolid(0, BAR_TOP, 0.64f, UI_BOTTOM_SCREEN_WIDTH, UI_SCREEN_HEIGHT - BAR_TOP, strip);
	u32 main_face = mix(th->select_bottom, th->select_top, 0.2f, UI_ALPHA_OPAQUE);
	u32 divider = theme_alpha(ui_bar_color(UI_COL_RULE), 110);
	u32 ink = theme_row(th, 0.6f, UI_ALPHA_OPAQUE), ink_main = theme_row(th, 1, UI_ALPHA_OPAQUE);
	for (int i = 0; i < n; i++) {
		float x = UI_BOTTOM_SCREEN_WIDTH_F * i / n, w = UI_BOTTOM_SCREEN_WIDTH_F * (i + 1) / n - x, cx = x + w / 2;
		bool on = i == lit;ui_trace_tab(&b[i],i,x,w);
		if (on)
			C2D_DrawRectSolid(x, BAR_TOP, UI_Z_BAND, w, UI_SCREEN_HEIGHT - BAR_TOP, main_face);
		else if (i && i != lit + 1)
			C2D_DrawRectSolid(x, BAR_TOP + 4, UI_Z_BAND, 1, UI_SCREEN_HEIGHT - BAR_TOP - 8, divider);
		u32 c = on ? ink_main : ink;
		(void)icons_only;
		bar_cell(b[i].icon, b[i].key, theme_is_room() ? NULL : b[i].label ? b[i].label : "", cx, w, c, on ? main_face : strip, b[i].on);
	}
	ui_c2d_check_full(textbuf, UI_C2D_TEXT_GLYPHS);
}

void ui_tabs_draw(const ui_button_t *b, int n, int lit) { tabs_draw(b, n, lit, false); }
void ui_tabs_icons(const ui_button_t *b, int n, int lit) { tabs_draw(b, n, lit, true); }

int ui_tabs_hit(int n, u32 keys)
{
	if (!(keys & KEY_TOUCH) || n <= 0)
		return -1;
	touchPosition p;
	hidTouchRead(&p);
	if (p.py < BAR_TOP || (!p.px && !p.py))
		return -1;
	int i = (int)(p.px * n / UI_BOTTOM_SCREEN_WIDTH);
	return i < n ? i : n - 1;
}


u32 ui_bar_input(const ui_button_t *b, int n, u32 keys)
{
	if (n > UI_BAR_MAX) n = UI_BAR_MAX;
	for (int i = 0; i < n; i++)
		if (keys & b[i].key) {
			flash_key = b[i].key;
			flash_t = 9;
		}
	if (!(keys & KEY_TOUCH))
		return keys;
	touchPosition p;
	hidTouchRead(&p);
	if (p.py < BAR_TOP || (!p.px && !p.py))
		return keys;
	keys &= ~KEY_TOUCH;   // a tap on the bar is never a tap on the list above it
	int order[UI_BAR_MAX];
	float xs[UI_BAR_MAX], ws[UI_BAR_MAX];
	int m = bar_layout(b, n, order, xs, ws);
	for (int i = 0; i < m; i++)
		if (p.px >= xs[i] && p.px < xs[i] + ws[i]) {   // tabs touch: exactly one
			keys |= b[order[i]].key;
			flash_key = b[order[i]].key;
			flash_t = 9;
		}
	return keys;
}

// "A open    B back    X add code" -> buttons. Parts are split at two or more
// spaces; D-pad parts ("Left/Right change") are dropped (rows are tapped), L/R
// becomes two arrow buttons. Labels point into a static copy of hint.
int ui_bar_parse(const char *hint, ui_button_t *out, int max)
{
	static char copies[4][160];
	static int next;
	char *s = copies[next++ & 3];
	snprintf(s, sizeof(copies[0]), "%s", hint);
	int n = 0;
	for (char *part = s; *part && n < max; ) {
		while (*part == ' ') part++;
		if (!*part) break;
		char *end = strstr(part, "  ");
		if (end) *end = 0;
		char *sp = strchr(part, ' ');
		char *label = sp ? sp + 1 : "";
		if (sp) *sp = 0;
		while (*label == ' ') label++;
		static const struct { const char *word; u32 key; } words[] = {
			{ "A", KEY_A }, { "B", KEY_B }, { "X", KEY_X }, { "Y", KEY_Y }, { "L", KEY_L }, { "R", KEY_R },
			{ "SELECT", KEY_SELECT }, { "START", KEY_START },
		};
		if (!strcmp(part, "L/R") && n + 1 < max) {
			out[n++] = (ui_button_t){ KEY_L, NULL, UI_ICON_LEFT, false };
			out[n++] = (ui_button_t){ KEY_R, NULL, UI_ICON_RIGHT, false };
		} else
			for (size_t w = 0; w < sizeof(words) / sizeof(words[0]); w++)
				if (!strcmp(part, words[w].word)) {
					if (*label >= 'a' && *label <= 'z') *label -= 32;
					out[n++] = (ui_button_t){ words[w].key, *label ? label : NULL, 0, false };
				}
		if (!end) break;
		part = end + 2;
	}
	return n;
}

// Shared top-screen information footer.
void ui_notice(const char *s, int frames)
{
 ui_notice_bar(s,frames);
}

// The first letter of a title for a placeholder card: a whole UTF-8 sequence,
// never half of one (out has room for 8 bytes).
void ui_first_letter(char *out, const char *title)
{
	size_t n = 1;
	unsigned char c = (unsigned char)title[0];
	if (c >= 0xf0) n = 4;
	else if (c >= 0xe0) n = 3;
	else if (c >= 0xc0) n = 2;
	size_t i = 0;
	for (; i < n && title[i]; i++)
		out[i] = title[i];
	out[i] = 0;
}

// ▶▶ (dir > 0) or ◀◀ (dir < 0) in the top right corner of a game while
// fast-forward or rewind is held: the PS1 game screen's badge, for systems
// that present through the shared shell (GBA).
void ui_speed_badge(int dir)
{
	if (!dir)
		return;
	float x = UI_TOP_SCREEN_WIDTH - 46 + ui_depth(-0.6f), y = 10, h = 16, w = 13;
	u8 a = 255;
	u32 c = ((g_game_palette.speed_ink & 0xffffff) | ((u32)a << 24)), sh = g_game_palette.speed_shadow;
	C2D_DrawRectSolid(x - 6, y - 4, 0.8f, 2 * w + 12, h + 8, g_game_palette.speed_bg);
	for (int k = 0; k < 2; k++) {
		float x0 = x + k * w;
		for (int pass = 0; pass < 2; pass++) {
			float o = pass ? 0 : 1;
			u32 col = pass ? c : sh;
			if (dir > 0)
				C2D_DrawTriangle(x0 + o, y + o, col, x0 + o, y + h + o, col, x0 + w + o, y + h / 2 + o, col, 0.81f + pass * 0.01f);
			else
				C2D_DrawTriangle(x0 + w + o, y + o, col, x0 + w + o, y + h + o, col, x0 + o, y + h / 2 + o, col, 0.81f + pass * 0.01f);
		}
	}
}

static float pause_progress = 1.0f;
static u64 pause_open_tick;
static u64 pause_closed_tick;   // when the card closed; the first frame after it ends the dim's wait (logged once)
// A single atomic word publishes phase + a wrapping 24-bit millisecond clock.
// Only the menu thread owns buffered keys; PICA owns the first destination-frame clock.
u32 ui_resume_pending;
static u32 swap_keys, swap_buffer, swap_token, swap_buffer_token, swap_buffer_tick;
static ui_guard_t swap_guard BB_LATE_BSS;   /* the destructive dialog's age: from its first drawn frame (ui_guard.h) */
static u32 motion_now(void)
{
 return (u32)(svcGetSystemTick()/(SYSCLOCK_ARM11/UI_MOTION_CLOCK_HZ)) & 0xffffff;
}
PSX3D_COLD void ui_pause_frame(void)
{
 if(pause_open_tick) {
  float t=(float)(svcGetSystemTick()-pause_open_tick)/SYSCLOCK_ARM11/UI_MOTION_UI_S;
  ui_pause_motion(t);
  if(t>=1)pause_open_tick = 0;
 }
}
// Hardware START has no pause action. Remote requests use an unused private bit,
// inserted only after physical input is normalized.
u32 ui_swap_pause_keys(u32 keys) { return keys & ~(KEY_START | UI_SWAP_REMOTE); }
// A and B get a default sound. A screen can override it after the gate.
// Handoff keys in swap_mask have their own sound.
static u32 swap_sound(u32 keys)
{
 if(keys&KEY_B)sfx_default(SFX_BACK);
 else if(keys&KEY_A)sfx_default(SFX_SELECT);
 return keys;
}
/* The menus' one rule for a press that comes with a move (ui.h): the screen just moved its selection (a D-pad or
 * Circle Pad step, a held key's repeat, L/R, a tap on another row or button), so A in the same poll is the move
 * only, and an A whose hand-over is still closing was meant for the row the move left: it is called off. */
u32 ui_moved(u32 keys)
{
 if((swap_keys & KEY_A) && __atomic_load_n(&ui_resume_pending,__ATOMIC_ACQUIRE)>>UI_MOTION_PHASE_SHIFT==UI_MOTION_PHASE_OUT) {
  swap_keys=swap_buffer=UI_LOOK_ZERO;   // with whatever came with it (A+Y): the hand-over is called off
  __atomic_store_n(&ui_resume_pending,UI_LOOK_ZERO,__ATOMIC_RELEASE);
 }
 return keys & ~KEY_A;
}
u32 ui_swap_keys(u32 keys, u32 swap_mask)
{
 sfx_flush();   // the previous frame's sound: one frame after its press
 sfx_new_frame();
 u32 state=__atomic_load_n(&ui_resume_pending,__ATOMIC_ACQUIRE);
 if(!state && !swap_keys && !swap_buffer && !(keys & swap_mask))return swap_sound(keys);
 u32 now=motion_now(),phase=state>>24;
 float t=((now-(state & 0xffffff)) & 0xffffff)/(UI_MOTION_CLOCK_HZ*UI_MOTION_DIM_S);
 if(swap_buffer && (swap_buffer_token!=swap_token ||
    ((now-swap_buffer_tick)&0xffffff)>UI_MOTION_BUFFER_MS))swap_buffer=0;
 if(swap_keys || phase==UI_MOTION_PHASE_WAIT || (phase==UI_MOTION_PHASE_IN && t<1)) {
  if(keys) {swap_buffer |= keys;swap_buffer_token=swap_token;swap_buffer_tick=now;}
  if(!swap_keys || t<1)return 0;
  keys=swap_keys;swap_keys=swap_buffer=0;
  // OUT edges addressed the old screen. Clear them at the handoff even when
  // the destination is a caller returning to its existing loop (no entry hook).
  __atomic_store_n(&ui_resume_pending,UI_MOTION_PHASE_WAIT<<24,__ATOMIC_RELEASE);
  return keys;
 }
 keys |= swap_buffer;swap_buffer=0;
 if(keys & swap_mask) {
  ++swap_token;
  swap_keys=keys;
  __atomic_store_n(&ui_resume_pending,(UI_MOTION_PHASE_OUT<<24)|now,__ATOMIC_RELEASE);
  return 0;
 }
 return swap_sound(keys);
}
// Apply the handoff dim and the destructive input delay before dispatch.
PSX3D_COLD u32 ui_swap_confirm_keys_for(u32 keys, bool destructive, u32 swap_mask)
{
 u32 phase=__atomic_load_n(&ui_resume_pending,__ATOMIC_ACQUIRE)>>24;
 if(phase==UI_MOTION_PHASE_WAIT || phase==UI_MOTION_PHASE_IN) {
  sfx_flush();
  swap_buffer=0;
  if(destructive) ui_swap_rearm();
  return destructive ? keys & KEY_B : 0;
 }
 u32 age=UI_GUARD_DESTRUCTIVE_TICKS;
 if(destructive) {
  /* The incoming page is fully visible only after the curl clears. */
  if(ui_page_turn_busy()) { ui_swap_rearm(); age=UI_LOOK_ZERO; }
  else age=ui_guard_age(&swap_guard,motion_now());
 }
 keys=ui_guard_keys(keys,age,UI_GUARD_DESTRUCTIVE_TICKS);
 return ui_swap_keys(keys,swap_mask);
}
PSX3D_COLD u32 ui_swap_confirm_keys(u32 keys, u32 swap_mask) { return ui_swap_confirm_keys_for(keys,false,swap_mask); }
PSX3D_COLD u32 ui_motion_clock(void) { return motion_now(); }
PSX3D_COLD void ui_swap_rearm(void) { ui_guard_arm(&swap_guard,UI_LOOK_ZERO); }   /* the next page of a destructive question: its own 560 ms */
void ui_swap_enter(void)
{
 sfx_flush();   // the press that opened (or closed back to) this screen
 // A destination can consume a completed OUT, never invent one. Drop edges
 // addressed to the previous screen, including taps made during its OUT.
 swap_keys=swap_buffer=0;
 ui_guard_arm(&swap_guard,1);   /* its first poll comes before its first frame */
 u32 state=__atomic_load_n(&ui_resume_pending,__ATOMIC_ACQUIRE);
 if((state>>24)!=UI_MOTION_PHASE_WAIT)
  __atomic_store_n(&ui_resume_pending,0,__ATOMIC_RELEASE);
}
PSX3D_COLD void ui_swap_hold(void)
{
 sfx_flush();
 swap_keys=swap_buffer=0;
 __atomic_store_n(&ui_resume_pending,UI_MOTION_PHASE_HOLD<<24,__ATOMIC_RELEASE);
}
PSX3D_COLD void ui_swap_release(void)
{
 __atomic_store_n(&ui_resume_pending,UI_MOTION_PHASE_WAIT<<24,__ATOMIC_RELEASE);
}
static BB_MENU_CODE void draw_cover(void *unused)
{
 (void)unused;
 ui_motion_shade(1,UI_TOP_SCREEN_WIDTH);
}
BB_MENU_CODE void ui_swap_cover(void)
{
 if(!aptMainLoop() || !gspHasGpuRight())return;
 swap_keys=swap_buffer=0;
 __atomic_store_n(&ui_resume_pending,0,__ATOMIC_RELEASE);
 ui_trace_begin("Covered",0,0,0);
 video_present_vsync(false,draw_cover,draw_cover,NULL);
#ifdef BB_UI_FIXTURES
 ui_trace_begin("Transition",0,0,0);   // only this present records the opaque cover
#endif
 // The transfer must finish and the LCD must pick it up before teardown or I/O.
 video_gpu_idle();
 if(gspHasGpuRight())gspWaitForVBlank();
 ui_swap_release();
}
// Called only during transitions. video.c loads the packed state once per present
// and uses this one clock sample/alpha for both eyes and the notebook.
PSX3D_COLD float ui_resume_sample(u32 state)
{
 if(!state)return 0;
 u32 now=motion_now(),phase=state>>24;
 if(phase==UI_MOTION_PHASE_WAIT) {
  u32 next=(UI_MOTION_PHASE_IN<<24)|now;
  if(__atomic_compare_exchange_n(&ui_resume_pending,&state,next,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
   state=next;
   if(pause_closed_tick) {
    log_printf("swap: first compositor sample %u ms after the pause closed\n",(unsigned)((svcGetSystemTick()-pause_closed_tick)/(SYSCLOCK_ARM11/UI_MOTION_CLOCK_HZ)));
    pause_closed_tick=0;
   }
  }
  phase=state>>24;
 }
 if(phase==UI_MOTION_PHASE_HOLD)return UI_MOTION_DIM_ALPHA;
 float t=((now-(state & 0xffffff)) & 0xffffff)/(UI_MOTION_CLOCK_HZ*UI_MOTION_DIM_S);
 if(phase==UI_MOTION_PHASE_IN && t>=1) {
  __atomic_compare_exchange_n(&ui_resume_pending,&state,0,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
  return 0;
 }
 float eased=ui_motion_ease(t);
 return UI_MOTION_DIM_ALPHA*(phase==UI_MOTION_PHASE_OUT ? eased : 1-eased);
}
void ui_pause_motion(float progress) { pause_progress = ui_motion_ease(progress); }
void ui_motion_shade(float alpha, int width)
{
 if (alpha > 0)
  C2D_DrawRectSolid(0, 0, 1.0f, width, UI_SCREEN_HEIGHT,
   theme_alpha(0, (int)(255 * fminf(alpha, 1.0f))));
}
#ifdef BB_MENU_OVERLAY_TEST
extern void bb_menu_overlay_test_paused(void);
#endif
PSX3D_COLD bool ui_pause_open(void)
{
 if(!aptMainLoop() || !gspHasGpuRight())return false;
 ui_page_navigate(PAGE_PAUSE_OPEN);
 sfx_cancel();(void)sfx_close_said();sfx_play(SFX_PAUSE_OPEN);   // whatever the game left (PS1's resume line) never plays; the card's first frame plays this
 swap_keys=swap_buffer=0;
 __atomic_store_n(&ui_resume_pending,0,__ATOMIC_RELEASE);
 pause_open_tick=svcGetSystemTick();
 ui_pause_motion(0);
#ifdef BB_MENU_OVERLAY_TEST
 bb_menu_overlay_test_paused();
#endif
 return true;
}
PSX3D_COLD bool ui_pause_close(void)
{
 if(!aptMainLoop() || !gspHasGpuRight())return false;
 // The card goes away (resume or quit): this sound, now. PS1 run_game's own sfx_play(SFX_BACK) after the resume
 // (pinned, unchanged) only queues; nothing flushes in a game and the next ui_pause_open cancels it.
 sfx_cancel();if(!sfx_close_said())sfx_now(SFX_PAUSE_CLOSE);
 pause_closed_tick=svcGetSystemTick();
 pause_open_tick=0;
 ui_swap_enter();
 return true;
}
// ---------------------------------------------------------------- the pause card
// The paused game in a wooden CRT on the wall with its hang tag (top screen), the menu on a
// ruled notebook card (bottom screen). One palette from the theme's roles (the room's paper,
// wood and ink; other themes their own), every number in ui_style.h. Cold: menus only.
PSX3D_COLD static void paper_get(paper_t *p)
{
	const theme_t *th = theme();
	const theme_room_t *r = theme_room(th);
	if (r) *p = (paper_t){ r->paper, r->paper_edge, r->ink, r->ink_soft, r->rule, r->rule_soft, r->stamp, r->pin[2], r->leaf[0],
			r->card_focus_icon, r->back, r->card_dim_opacity, r->wall, r->light };
	else *p = (paper_t){ th->card_top, th->card_bottom, th->text_bright, th->text_muted, th->accent[0], th->section_line, th->danger,
		th->accent[2], th->accent[1], th->accent[0], th->card_bottom, UI_CARD_DIM_ALPHA / (float)UI_ALPHA_OPAQUE, th->surface, th->light };
	ui_card_paper_chosen(p);   // Customize > Paper
}

PSX3D_COLD static void rrect(float x, float y, float w, float h, float r, u32 c, float z)
{
	C2D_DrawRectSolid(x + r, y, z, w - r * 2, h, c);
	C2D_DrawRectSolid(x, y + r, z, r, h - r * 2, c);
	C2D_DrawRectSolid(x + w - r, y + r, z, r, h - r * 2, c);
	for (int i = 0; i < 4; i++)
		C2D_DrawCircleSolid(x + (i & 1 ? w - r : r), y + (i & 2 ? h - r : r), z, r, c);
}

// words wrapped to width; the last line takes whatever is left (the caller fits it)
PSX3D_COLD static int wrap_words(const char *s, float size, float width, char (*out)[48], int max)
{
	int n = 0;
	char cur[96];
	cur[0] = 0;
	const char *rest = s;
	while (*rest == ' ')
		rest++;
	while (*rest && n < max) {
		if (n == max - 1) {
			snprintf(out[n++], 48, "%s%s%s", cur, cur[0] ? " " : "", rest);
			return n;
		}
		char word[48], next[96];
		int k = 0;
		while (*rest && *rest != ' ' && k < (int)sizeof(word) - 1)
			word[k++] = *rest++;
		word[k] = 0;
		while (*rest == ' ')
			rest++;
		snprintf(next, sizeof(next), "%s%s%s", cur, cur[0] ? " " : "", word);
		if (cur[0] && text_width(size, next) > width) {
			snprintf(out[n++], 48, "%s", cur);
			snprintf(cur, sizeof(cur), "%s", word);
		} else
			snprintf(cur, sizeof(cur), "%s", next);
	}
	if (cur[0] && n < max)
		snprintf(out[n++], 48, "%s", cur);
	return n;
}

PSX3D_COLD static void tag_shape(float x, float y, float w, float h, float cut, u32 c, float z)
{
	C2D_DrawRectSolid(x, y + cut, z, w, h - cut, c);
	C2D_DrawRectSolid(x + cut, y, z, w - cut * 2, cut, c);
	C2D_DrawTriangle(x, y + cut, c, x + cut, y, c, x + cut, y + cut, c, z);
	C2D_DrawTriangle(x + w - cut, y, c, x + w, y + cut, c, x + w - cut, y + cut, c, z);
}

// A paper hang tag: its heading, a rule, a few small lines. Top left is (x, y); it hangs a little
// crooked from its string and comes out of the screen a little in 3D.
PSX3D_COLD bool ui_tag_body_fits(const char *body, float w)
{
	char lines[UI_TAG_BODY_LINES + 1][48];
	float tw = (w > 0 ? w : UI_TAG_W) - UI_TAG_PAD * 2;
	int n = wrap_words(body, UI_TAG_LINE_SIZE, tw, lines, UI_TAG_BODY_LINES + 1);
	if (n > UI_TAG_BODY_LINES)
		return false;
	for (int i = 0; i < n; i++)   // one word wider than the tag
		if (text_width(UI_TAG_LINE_SIZE, lines[i]) > tw)
			return false;
	return true;
}
// one small line: shrunk to UI_FONT_CONTEXT before anything is cut
PSX3D_COLD static void tag_line(float x, float y, float tw, u32 c, const char *s)
{
	float size = UI_TAG_LINE_SIZE, lw = ui_body_width(size, s);
	if (lw > tw)
		size = fmaxf(UI_FONT_CONTEXT, size * tw / lw);
	ui_text_body(x, y, size, c, 0, ui_fit_body(s, size, tw));
}
PSX3D_COLD void ui_tag(const ui_tag_t *t, float x, float y)
{
	paper_t p;
	paper_get(&p);
	const float w = t->w > 0 ? t->w : UI_TAG_W, tw = w - UI_TAG_PAD * 2;
	char lines[UI_TAG_TITLE_LINES][48], body[UI_TAG_BODY_LINES][48];
	int nt = wrap_words(t->title, UI_TAG_TITLE_SIZE, tw, lines, UI_TAG_TITLE_LINES), ns = 0;
	while (ns < UI_TAG_LINES && t->line[ns])
		ns++;
	// the body's wrapping is kept while the sentence and the width stay the same (it is drawn every frame and eye)
	static char body_src[256];
	static float body_w;
	static int body_n;
	static char body_lines[UI_TAG_BODY_LINES][48];
	int nb = 0;
	if (t->body && t->body[0]) {
		if (body_w != tw || strcmp(body_src, t->body)) {
			ui_fit_copy(body_src, sizeof(body_src), t->body, sizeof(body_src));
			body_w = tw;
			body_n = wrap_words(t->body, UI_TAG_LINE_SIZE, tw, body_lines, UI_TAG_BODY_LINES);
		}
		nb = body_n;
		memcpy(body, body_lines, sizeof(body));
	}
	float h = UI_TAG_TOP + nt * UI_TAG_TITLE_LINE + (ns + nb ? UI_TAG_GAP * 2 + 1 + (ns + nb) * UI_TAG_LINE : 0) + UI_TAG_PAD;
	float hx = x + w / 2, hy = y + UI_TAG_HOLE_Y;
	C3D_Mtx saved;
	C2D_ViewSave(&saved);
	bool flat = !theme_is_room();   // the list looks: a straight panel, no string or hole
	C2D_ViewTranslate(hx + ui_depth(UI_TAG_DEPTH), hy);
	C2D_ViewRotate(flat ? 0.0f : UI_TAG_TILT);
	C2D_ViewTranslate(-hx, -hy);
	if (!flat) C2D_DrawLine(hx, hy, p.soft, hx + UI_TAG_STRING_DX, -20, p.soft, UI_TAG_STRING_W, UI_TAG_Z - 0.02f);
	if (!flat) tag_shape(x + UI_TAG_SHADOW, y + UI_TAG_SHADOW, w, h, UI_TAG_CUT, theme_alpha(theme()->shadow, UI_TAG_SHADOW_ALPHA), UI_TAG_Z - 0.02f);
	tag_shape(x - 1, y - 1, w + 2, h + 2, UI_TAG_CUT + 1, p.edge, UI_TAG_Z - 0.01f);
	tag_shape(x, y, w, h, UI_TAG_CUT, p.paper, UI_TAG_Z);
	if (!flat) { C2D_DrawCircleSolid(hx, hy, UI_TAG_Z + 0.001f, UI_TAG_HOLE_R + 1, p.soft); C2D_DrawCircleSolid(hx, hy, UI_TAG_Z + 0.002f, UI_TAG_HOLE_R, p.dark); }
	float ty = y + UI_TAG_TOP;
	for (int i = 0; i < nt; i++, ty += UI_TAG_TITLE_LINE)
		ui_text_body(x + UI_TAG_PAD, ty, UI_TAG_TITLE_SIZE, p.ink, 0, ui_fit_body(lines[i], UI_TAG_TITLE_SIZE, tw));
	if (ns + nb) {
		ty += UI_TAG_GAP - 2;
		C2D_DrawRectSolid(x + UI_TAG_PAD, ty, UI_TAG_Z + 0.001f, tw, 1, theme_alpha(p.soft, 120));
		ty += UI_TAG_GAP;
		for (int i = 0; i < ns; i++, ty += UI_TAG_LINE)
			tag_line(x + UI_TAG_PAD, ty, tw, i == t->hot ? p.stamp : p.soft, t->line[i]);
		for (int i = 0; i < nb; i++, ty += UI_TAG_LINE)
			tag_line(x + UI_TAG_PAD, ty, tw, p.soft, body[i]);
	}
	C2D_ViewRestore(&saved);
}

// Wall, CRT, and the hang tag. The glass is the largest box of the game's aspect that fits; game() draws a
// full-screen frame and is moved and scaled so the game's own box (x, y, w, h) fills the glass.
/* The SAVED postmark: stamped on the paused picture (the moment the postcard holds), in the glass's corner
 * opposite the pause mark, never over the card's words (deep UI test F13). k 0..1 fades it in. */
static void caps(char *out, size_t n, const char *s);
static float pause_stamp_k;
static char pause_stamp_when[24];
PSX3D_COLD void ui_pause_stamp(float k, const char *when)
{
	pause_stamp_k = k;
	snprintf(pause_stamp_when, sizeof(pause_stamp_when), "%s", when ? when : "");
}
static void pause_stamp_draw(const paper_t *p, float x, float y)
{
	char up[32];
	C3D_Mtx saved;
	C2D_ViewSave(&saved);
	C2D_ViewTranslate(x, y);
	C2D_ViewRotate(UI_CARD_STAMP_TILT);
	u32 c = theme_alpha(p->stamp, (int)(255 * pause_progress * fminf(pause_stamp_k, 1.0f)));
	C2D_DrawCircleSolid(0, 0, UI_CRT_Z_MARK, UI_CARD_STAMP_R, theme_alpha(p->paper, (int)(UI_PAUSE_STAMP_PAPER * pause_progress * fminf(pause_stamp_k, 1.0f))));
	for (int k = 0; k < 2; k++)
		for (int i = 0; i < UI_CARD_STAMP_SEGS; i++) {
			float rr = UI_CARD_STAMP_R - k * 3, a0 = i * UI_PC_TAU / UI_CARD_STAMP_SEGS, a1 = (i + 1) * UI_PC_TAU / UI_CARD_STAMP_SEGS;
			C2D_DrawLine(cosf(a0) * rr, sinf(a0) * rr, c, cosf(a1) * rr, sinf(a1) * rr, c, 1.5f, UI_CRT_Z_MARK + 0.01f);
		}
	ui_text_body(0, -9, UI_FONT_VALUE, c, C2D_AlignCenter, "SAVED");
	if (pause_stamp_when[0]) {
		caps(up, sizeof(up), pause_stamp_when);
		ui_text_body(0, 2, UI_FONT_CONTEXT, c, C2D_AlignCenter, up);
	}
	C2D_ViewRestore(&saved);
}

PSX3D_COLD void ui_pause_scene(const ui_tag_t *tag, const float *box, void (*game)(void *), void *ud)
{
	paper_t p;
	paper_get(&p);
	const theme_t *th = theme();
	bool flat = !theme_is_room();   // the list looks: the game in a plain frame over their own backdrop
	if (flat) scene_draw(false);
	else C2D_DrawRectSolid(0, 0, UI_CRT_Z_WALL, UI_TOP_SCREEN_WIDTH, UI_SCREEN_HEIGHT, p.wall);
	for (float px = UI_CRT_PLANK; !flat && px < UI_TOP_SCREEN_WIDTH; px += UI_CRT_PLANK)
		C2D_DrawRectSolid(px, 0, UI_CRT_Z_WALL + 0.001f, 1, UI_SCREEN_HEIGHT, theme_alpha(th->shadow, UI_CRT_PLANK_ALPHA));
	float bx = box ? box[0] : 0, by = box ? box[1] : 0;
	float bw = box ? box[2] : UI_TOP_SCREEN_WIDTH, bh = box ? box[3] : UI_SCREEN_HEIGHT;
	C3D_Mtx outer;
	C2D_ViewSave(&outer);
	C2D_ViewTranslate(UI_LOOK_ZERO, top_raise);   /* the whole scene was lifted by ui_destination_draw_top: the CRT fits above the box instead */
	float k = pause_progress, fit = fminf(UI_CRT_GLASS_W / bw, (UI_CRT_GLASS_H - top_raise) / bh);
	float s = 1.0f + (fit - 1.0f) * k, gw = bw * s, gh = bh * s;
	float gx = bx + (UI_CRT_CX - bw * fit / 2 - bx) * k;
	float gy = by + (UI_CRT_CY - top_raise / UI_LOOK_TWO - bh * fit / 2 - by) * k, o = UI_CRT_PAD * k;
	if (!flat) {
	rrect(gx - o + UI_CRT_SHADOW_X, gy - o + UI_CRT_SHADOW_Y, gw + o * 2, gh + o * 2, UI_CRT_RADIUS,
		mix(p.wall, th->shadow, 0.5f, UI_ALPHA_OPAQUE), UI_CRT_Z_BEZEL - 0.01f);
	rrect(gx - o, gy - o, gw + o * 2, gh + o * 2, UI_CRT_RADIUS, p.dark, UI_CRT_Z_BEZEL);
	C2D_DrawRectSolid(gx - o + UI_CRT_RADIUS, gy - o + 1, UI_CRT_Z_BEZEL + 0.01f, gw + o * 2 - UI_CRT_RADIUS * 2,
		1, theme_alpha(p.light, UI_CRT_GLOW_ALPHA));
	}
	C2D_DrawRectSolid(gx - UI_CRT_LIP, gy - UI_CRT_LIP, UI_CRT_Z_BEZEL + 0.02f, gw + UI_CRT_LIP * 2, gh + UI_CRT_LIP * 2, th->shadow);
	C2D_DrawRectSolid(gx, gy, UI_CRT_Z_GLASS, gw, gh, th->shadow);
	if (game) {
		C3D_Mtx saved;
		C2D_ViewSave(&saved);
		C2D_ViewTranslate(gx, gy);
		C2D_ViewScale(s, s);
		C2D_ViewTranslate(-bx, -by);
		game(ud);
		C2D_ViewRestore(&saved);
	}
	for (int i = 0; i < 2; i++)   // the pause mark, with its shadow
		for (int pass = 0; pass < 2; pass++)
			C2D_DrawRectSolid(gx + UI_CRT_PAUSE_X + i * UI_CRT_PAUSE_GAP + (pass ? 0 : 1), gy + gh - UI_CRT_PAUSE_Y + (pass ? 0 : 1),
				UI_CRT_Z_MARK + pass * 0.01f, UI_CRT_PAUSE_W, UI_CRT_PAUSE_H, pass ? p.paper : th->shadow);
	if (pause_stamp_k > 0.0f)
		pause_stamp_draw(&p, gx + gw - UI_CARD_STAMP_R - UI_CRT_PAUSE_X, gy + gh - UI_CARD_STAMP_R - UI_CRT_PAUSE_X);
	if (tag)
		ui_tag(tag, UI_TAG_X + (UI_TOP_SCREEN_WIDTH - UI_TAG_X) * (1.0f - pause_progress), UI_TAG_Y);
	C2D_ViewRestore(&outer);
}

/* These entry extents are part of ui.o's cold placement contract. The
 * direct ARM branches keep both the existing entry addresses and the cold
 * section size. Their implementations are linked after the cold section. */
#ifdef __3DS__
#define UI_CARD_ENTRY __attribute__((naked)) PSX3D_COLD
#define UI_CARD_FORWARD(name, extent, call) __asm__ volatile("b " #name "\n.space " #extent " - 4")
#define UI_CARD_GLUE __attribute__((used, noinline, noclone, section(".ui_card.text")))
#else
#define UI_CARD_ENTRY PSX3D_COLD
#define UI_CARD_FORWARD(name, extent, call) call
#define UI_CARD_GLUE
#endif

UI_CARD_ENTRY void ui_card_update(flist_t *f, int sel, int n)
{ UI_CARD_FORWARD(ui_card_update_body, 584, ui_card_update_body(f, sel, n)); }

/* The Room cards turn with the same angle as the rest of the desk paper. */
PSX3D_COLD float ui_card_tilt(void) { return theme_is_room() ? UI_CARD_TILT : UI_PC_STRAIGHT; }

UI_CARD_ENTRY u32 ui_card_input(const flist_t *f, int n, int *sel, u32 keys)
{ UI_CARD_FORWARD(ui_card_input_body, 248, return ui_card_input_body(f, n, sel, keys)); }

PSX3D_COLD static void caps(char *out, size_t n, const char *s)
{
	size_t i = 0;
	for (; s && s[i] && i + 1 < n; i++)
		out[i] = s[i] >= 'a' && s[i] <= 'z' ? s[i] - 'a' + 'A' : s[i];
	out[i] = 0;
}

PSX3D_COLD static u32 tone_color(const paper_t *p, int tone)
{
	return tone == UI_TONE_RED ? p->stamp : tone == UI_TONE_BLUE ? p->blue : tone == UI_TONE_GREEN ? p->green : p->soft;
}


// The notebook card: a header (the title on the red rule), ruled rows with a margin icon, value on the right.
// One card row's text fitted to the card: the value right-aligned (at most UI_CARD_VALUE_MAX of the row beside
// a long label, arrows around it when left / right change it), the label in the room left of it. Shared by the
// card and the cut test, so the test sees what the card draws.
// The label is fitted to its room at the full nudge whatever the row's lift, so a label never changes size while
// it slides, and the fitted texts are copied out of ui_fit_ex's 32-entry cache: a row that refitted its label every
// frame of its ~1 s slide (1 - e^-18t only reaches 1.0f after 0.92 s) cycled the cache, and the label's insert could
// overwrite the slot the value had just been read from, so the value showed another text for a frame (the GBA
// settings flicker; tests/ui_card/flicker.c).
BB_MENU_CODE static void card_row_fit(const ui_card_row_t *r, float lift, card_fit_t *o)
{
	const char *label = ui_term_shown(r->label);   // the theme's word for a shared row
	const float right = UI_CARD_X + UI_CARD_W - UI_CARD_RIGHT;
	float vx = right;
	o->full = label;
	o->value[0] = 0;
	o->vsize = o->vw = 0;
	if (r->value && r->value[0]) {
		float lw0 = label ? fminf(ui_text_width(NULL, UI_CARD_ROW_SIZE, label), (right - UI_CARD_TEXT_X) * UI_CARD_VALUE_MAX) : 0;
		float vroom = (right - UI_CARD_TEXT_X) - lw0 - 8 - (r->arrows ? UI_CARD_ARROW * 3 + 4 + UI_CARD_ARROW * 2 : 0);
		ui_fit_copy(o->value, sizeof(o->value), ui_fit_ex(NULL, r->value, UI_CARD_VALUE_SIZE, UI_TEXT_FLOOR, vroom, &o->vsize), sizeof(o->value));
		o->vw = ui_text_width(NULL, o->vsize, o->value);
		if (r->arrows) vx = right - UI_CARD_ARROW * 3;
		o->vx = vx;
		vx -= o->vw + 8;
	} else o->vx = vx;
	o->lx = UI_CARD_TEXT_X + UI_CARD_NUDGE * lift;
	ui_fit_copy(o->label, sizeof(o->label), ui_fit_ex(NULL, label, UI_CARD_ROW_SIZE, UI_TEXT_FLOOR, vx - UI_CARD_TEXT_X - UI_CARD_NUDGE, &o->lsize), sizeof(o->label));
}
// True when the card cuts this row (label or value ends in "..." at the floor) as the focused row draws it.
PSX3D_COLD bool ui_card_row_cut(const ui_card_row_t *r)
{
	card_fit_t o;
	card_row_fit(r, 1.0f, &o);
	return (r->label && strcmp(o.label, ui_term_shown(r->label))) || (o.value[0] && strcmp(o.value, r->value));
}
#include "components/value_card.inc"
#include "components/desc_box.inc"
static bool notice_calm;   // ui_card_notice_calm: the next card's notice is good news
PSX3D_COLD void ui_card_notice_calm(void) { notice_calm = true; }
PSX3D_COLD void ui_card_header(ui_text_fn text, float x, float right, float rule, const char *title, const char *eyebrow, u32 ink, u32 red)
{
	char up[48];
	float ew = 0, size;
	bool title_wide = title && ui_text_width(libui_font(), UI_CARD_TITLE_MIN, title) > (right - x) / 2;
	if (eyebrow && eyebrow[0] && !title_wide) {   // a long title keeps the whole row
		caps(up, sizeof(up), eyebrow);
		const char *e = ui_fit_ex(NULL, up, UI_TEXT_FLOOR, UI_TEXT_FLOOR, (right - x) / 2, &size);
		ew = text_width(size, e) + 8;
		text(NULL, right, UI_PAPER_TOP(rule, size), size, red, C2D_AlignRight, e);   // on the red rule
	}
	if (title) {
		const char *t = ui_fit_ex(libui_font(), title, UI_CARD_TITLE_SIZE, UI_CARD_TITLE_MIN, right - x - ew, &size);
		text(libui_font(), x, UI_PAPER_TITLE_TOP(rule, size), size, ink, 0, t);   // on the red rule
	}
}
UI_CARD_GLUE float ui_card_frame_step(flist_t *f) { return flist_dt(f); }
UI_CARD_GLUE float ui_card_progress(void) { return pause_progress; }
UI_CARD_GLUE void ui_card_paper(paper_t *p) { paper_get(p); }
UI_CARD_GLUE void ui_card_fit(const ui_card_row_t *r, float lift, card_fit_t *o) { card_row_fit(r, lift, o); }
UI_CARD_GLUE u32 ui_card_tone(const paper_t *p, int tone) { return tone_color(p, tone); }
UI_CARD_GLUE bool ui_card_take_notice_calm(void)
{
 bool calm = notice_calm;
 notice_calm = false;
 return calm;
}
UI_CARD_GLUE void ui_card_icon(int icon, float x, float y, u32 ink, u32 paper)
{
 bar_icon(icon, x, y, UI_CARD_ICON_SIZE, ink, paper, false);
}
/* Three monochrome marks, shared by every settings card. */
/* No mark for a System value: it was on nearly every row and said nothing. */
PSX3D_COLD void ui_source_mark(bb_setting_source source,float x,float y,u32 ink,u32 paper)
{
 if(source==BB_SOURCE_CHANGED) {
  C2D_DrawLine(x-UI_SOURCE_RADIUS,y+UI_SOURCE_RADIUS,ink,x+UI_SOURCE_RADIUS,y-UI_SOURCE_RADIUS,ink,UI_SOURCE_STROKE,UI_SOURCE_Z);
  C2D_DrawLine(x-UI_SOURCE_RADIUS,y+UI_SOURCE_RADIUS,ink,x+UI_SOURCE_RADIUS,y+UI_SOURCE_RADIUS,ink,1,UI_SOURCE_Z);
 } else if(source==BB_SOURCE_RECOMMENDED || source==BB_SOURCE_ALL) {
  C2D_DrawCircleSolid(x,y,UI_SOURCE_Z,UI_SOURCE_RADIUS,ink);
  C2D_DrawCircleSolid(x,y,UI_SOURCE_Z+0.001f,UI_SOURCE_RADIUS-1,paper);
  if(source==BB_SOURCE_ALL)C2D_DrawLine(x-UI_SOURCE_RADIUS,y,ink,x+UI_SOURCE_RADIUS,y,ink,1,UI_SOURCE_Z+0.01f);
  else C2D_DrawCircleSolid(x,y,UI_SOURCE_Z+0.01f,UI_SOURCE_DOT,ink);
 }
}

UI_CARD_ENTRY void ui_card_draw(const flist_t *f, int n, int sel, void (*row)(int, void *, ui_card_row_t *), void *ud, const ui_card_t *card)
{ UI_CARD_FORWARD(ui_card_draw_body, 3032, ui_card_draw_body(f, n, sel, row, ud, card)); }

BB_MENU_CODE void ui_begin_text(void)
{
	C2D_TextBufClear(textbuf);
}
