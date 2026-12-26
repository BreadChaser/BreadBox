// Text, dialogs, button bars and notices on the screens (ui.c)
#pragma once
#include "ui_rail_flags.h"
#include "ui_button.h"
#include "ui_trace.h"
#include <3ds.h>
#include <citro2d.h>
#include <math.h>
#include <stdbool.h>
#include <time.h>
#include "bb_settings.h"
#include "ui_fit.h"

// ui.c - text drawing on the bottom screen
void ui_init(void);
void ui_exit(void);

/* Re-size citro2d object and text buffers right after video_init() without touching
 * pinned platform/3ds/video.c. Sized from C3D_FrameEnd + C2D_TextParse peak tour
 * across PSX3D (mono; ui_wants_3d is Room-only), Room (3D), Simple, 30-game CJK list,
 * Save Slots, Controls, and PS1/GBA Pause + Detailed stats: measured peak = 10,589v /
 * 15,873i (PSX3D) and 355 glyphs (Detailed stats). 8,192 objects (32,768v / 49,152i)
 * gives 3.09x headroom over measured peak (~1.9x v / ~2.4x i over static PSX3D grid
 * bound 13,972v + ~3k) and returns 1.09 MiB linear RAM; 2,048 glyphs gives 5.77x
 * headroom and returns 216 KiB heap RAM. */
#define UI_C2D_MAX_OBJECTS 8192u
#define UI_C2D_TEXT_GLYPHS 2048u

static inline void ui_c2d_shrink(void)
{
#ifdef __3DS__
	C2D_Fini();
	C2D_Init(UI_C2D_MAX_OBJECTS);
	C2D_Prepare();
#endif
}

#ifdef __3DS__
void ui_c2d_drop_log(unsigned vp, unsigned vc, unsigned ip, unsigned ic, unsigned gp, unsigned gc);
void ui_c2d_check_full(C2D_TextBuf tb, unsigned glyph_cap);
#else
static inline void ui_c2d_drop_log(unsigned vp, unsigned vc, unsigned ip, unsigned ic, unsigned gp, unsigned gc)
{ (void)vp; (void)vc; (void)ip; (void)ic; (void)gp; (void)gc; }
static inline void ui_c2d_check_full(const void *tb, unsigned glyph_cap)
{ (void)tb; (void)glyph_cap; }
#endif
void ui_text(float x, float y, float size, u32 color, const char *fmt, ...);
void ui_rect(float x, float y, float w, float h, u32 color);
void ui_begin(void);
bool ui_confirm(const char *title, const char *message, bool show_game);
const char *ui_fit(const char *s, float size, float width);
const char *ui_fit_ex(C2D_Font font, const char *s, float size, float min, float width, float *out_size);   /* ui_fit.h policy: shrink to min, then "..." */
/* s on at most max (<= UI_FIT_LINES_MAX) lines, ui_fit.h ui_fit_lines_bounded: at size, or wrapped, at the floor min,
 * balanced, the last one cut; returns the lines in out, *out_size the size to draw them at */
#define UI_FIT_LINES_MAX 4
int ui_fit_lines(C2D_Font font, const char *s, float size, float min, float width, int max, ui_fit_line *out, float *out_size);
// width of s in font (NULL: the system font) at size
float ui_text_width(C2D_Font font, float size, const char *s);
bool ui_confirm_action(const char *title, const char *message, const char *action, bool show_game);
bool ui_confirm_pick_update(const char *, const char *, const char *, const char *, void (*update)(void *), void *);
bool ui_confirm_pick_exit(const char *title, const char *message, const char *yes, const char *no);
#ifdef __3DS__
void ui_confirm_set_bg(void (*draw)(void *), void *ud);
#else
static inline void ui_confirm_set_bg(void (*draw)(void *), void *ud) { (void)draw; (void)ud; }
#endif
bool ui_confirm_pick(const char *title, const char *message, const char *yes, const char *no);   // two tabs, left / right picks, the second one (no) is chosen first; A answers it, B is no
int ui_confirm_pick_n(const char *title, const char *message, const char *const *answers, int n, int lit);   // a list of n answers ("Word\tvalue": a value at the row's right), `lit` (the safe one) chosen first; A answers its index, B / Close -1
enum { UI_CONFIRM_SINGLE = 1, UI_CONFIRM_PAIR };
bool ui_confirm_page(const char *title, const char *message, const char *action, const char *back, bool show_game);
bool ui_confirm_notice(const char *title, const char *message, const char *action, const char *back, bool show_game);
bool ui_confirm_choice(const char *title, const char *message, const char *action, const char *back, bool show_game);
/* Like ui_confirm_choice / ui_confirm_action for a yes that loses progress: A counts after UI_GUARD_DESTRUCTIVE_TICKS visible (ui_guard.h). */
bool ui_confirm_destructive(const char *title, const char *message, const char *action, const char *back, bool show_game);
bool ui_confirm_destructive_action(const char *title, const char *message, const char *action, bool show_game);
void ui_confirm_ok(const char *title, const char *message, bool show_game);   /* one answer: OK */
void ui_text_ex(C2D_Font font, float x, float y, float size, u32 color, u32 flags, const char *s);
/* The same in the one UI face (the theme's body font, or the system font when it is Clean): size and y as for the system font. */
void ui_text_body(float x, float y, float size, u32 color, u32 flags, const char *s);
float ui_body_width(float size, const char *s);
const char *ui_fit_body(const char *s, float size, float width);
/* The header row of every ruled card (this card; the room's place, Collection and game cards): the title in the
 * title font on the red rule from x, fitted from UI_CARD_TITLE_SIZE down to UI_CARD_TITLE_MIN, then cut; the
 * eyebrow in red capitals on the rule, right-aligned at right, left out when the title needs the row.
 * text draws one line with ui_text_ex's arguments (the room scene passes its own, for its depth and text buffer). */
typedef void (*ui_text_fn)(C2D_Font font, float x, float y, float size, u32 color, u32 flags, const char *s);
void ui_card_header(ui_text_fn text, float x, float right, float rule, const char *title, const char *eyebrow, u32 ink, u32 red);
void ui_text_pixels(C2D_Font font, float x, float baseline, float pixels, float spacing,
	float width, u32 color, u32 align, const char *s);
bool ui_input_symbol(int id, float x, float y, float size, u32 color);
u32 ui_input_color(int id);
void ui_menu_header(const char *title, const char *right);
void ui_menu_backdrop(void);
u32 ui_header_back(u32 keys);   // header tap -> KEY_B
void ui_bar_draw(const ui_button_t *b, int n);           // bottom screen, BAR_TOP..240: icons and button glyphs
void ui_icon_draw(int icon, float cx, float cy, float s, u32 ink, u32 bg);   // one of the bar's drawn icons anywhere
u32 ui_bar_input(const ui_button_t *b, int n, u32 keys);  // tap -> its key; presses light it
void ui_tabs_draw(const ui_button_t *b, int n, int lit);   // style-7 tabs in this order, `lit` raised
void ui_tabs_icons(const ui_button_t *b, int n, int lit);     // the same, icons only: no words, the raised tab is highlighted
int ui_tabs_hit(int n, u32 keys);                           // the tab under a bar tap, -1
int ui_bar_parse(const char *hint, ui_button_t *out, int max);   // "A open    B back"
enum { UI_COL_BAR, UI_COL_RULE, UI_COL_NOTICE, UI_COL_STAR };
u32 ui_bar_color(int which);
void ui_star(float cx, float cy, float r, u32 c, u32 hollow, float z);
void ui_notice(const char *s, int frames);
void ui_notice_bar(const char *s, int frames);
void ui_notice_offline(int frames);   // the same footer, a struck-out signal and no words
void ui_postcard_failure(unsigned slot, bool closing, bool postcard_wording);
void ui_postcard_saved(unsigned slot);
void ui_postcard_failure_migrate(void);
void ui_postcard_failure_restore(void);
void ui_postcard_failure_sync(bool closing);
bool ui_postcard_failure_draw(void);
void ui_first_letter(char *out, const char *title);   // out[8]: one whole UTF-8 letter   // top screen, fades over its last 20 frames
void ui_text_wrap(float x, float y, float size, u32 color, float width, const char *s);
void ui_button_text(float x, float y, float pixels, float spacing, u32 color, int id);
// The first/last cell rows holding ink of the letters of s at min_alpha (1..255); false: no A4/A8 sheet or no ink.
bool ui_font_ink_rows(C2D_Font font, const char *s, int min_alpha, int *top, int *bottom);

void ui_source_mark(bb_setting_source source,float x,float y,u32 ink,u32 paper);

int ui_value_card_pages(const char *label, const char *value);
void ui_value_card(const char *label, const char *value, int page); /* top screen: full text, SELECT pages */
void ui_dialog_draw(const char *title,const char *scope,const char *text,const ui_button_t *bar,int n);
void ui_dialog_draw_page(const char *title,const char *scope,const char *text,int page,const ui_button_t *bar,int n);
void ui_dialog_body(const char *title, const char *scope, const char *text, int page);
int ui_wrap_lines(const char *text, float width, float x, float y, float step, int first, int count, u32 color);
int ui_dialog_pages(const char *text);   /* pages of dialog text at the floor, above the bar */
// Top screen behind bottom-screen dialogs: the theme's backdrop, never black.
void ui_menu_top(void *ud);
void ui_menu_read_frame(const char *title, void (*top)(void *), void *ud);
void ui_progress_draw(const char *title,const char *message,int percent);
void ui_progress_card_draw(const char *title,const char *message,int percent);
void ui_game_notice(const char *text,bool alert);
void ui_speed_badge(int dir);   // ▶▶ / ◀◀ on a game's top screen
void ui_game_blank(void *unused);
void ui_companion_title(const char *title,const char *subtitle);
void ui_companion_title_at(const char *title,const char *subtitle,float y,u8 alpha);

void ui_help_panel(float y0, const char *title, const char *impact, const char *text);
