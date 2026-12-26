/* Shared bottom-screen chrome: outer frame, paper surface, flippable sidebar
 * rail (4-slot A+C hybrid and compact 6-row mode with Back locked to the bottom
 * slot), ruled-line baseline list geometry, vertical A-Z strip, and the dark in-game
 * play panel (left bar + the touch controls a console lacks).
 * Layout and hit-testing are pure C99 with zero 3DS SDK dependencies. */
#ifndef BREADBOX_R15_CHROME_H
#define BREADBOX_R15_CHROME_H

#include "theme_pack.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	R15_SCREEN_W = 320,
	R15_SCREEN_H = 240,
	R15_RAIL_W = 70,
	R15_RAIL_SLOTS_STANDARD = 4,
	R15_RAIL_SLOTS_COMPACT = 6,
	R15_RAIL_MAX_ACTIONS = 6,
	R15_AZ_COUNT = 27,
	R15_AZ_W = 24,
	R15_AZ_VISIBLE = 7,
	R15_AZ_HIT_EMPTY = -2,
	R15_LIST_MAX_VISIBLE = 12,
	R15_BASELINE_LIFT = 1
};

/* Named drawing tokens for components/r15_chrome.inc (zero raw numeric literals). */
#define R15_ZERO          0
#define R15_ONE           1
#define R15_TWO           2
#define R15_HALF_F        0.5f
#define R15_ONE_F         1.0f
#define R15_TWO_F         2.0f
#define R15_Z_BG          0.12f
#define R15_Z_PAPER       0.14f
#define R15_Z_GRAIN       0.15f
#define R15_Z_RULES       0.16f
#define R15_Z_FRAME       0.20f
#define R15_Z_ROW_MARK    0.21f  /* below page ink, including the transparent swipe margins */
#define R15_Z_RAIL        0.24f
#define R15_Z_DIVIDER     0.26f
#define R15_Z_SELECT      0.28f
#define R15_Z_BTN         0.32f
#define R15_Z_BTN_FRAME   0.34f
#define R15_Z_BTN_INK     0.36f
#define R15_Z_BADGE       0.38f
#define R15_Z_SKETCH      0.22f
#define R15_Z_TEXT        0.42f
#define R15_BOX_CORE_W    60.0f
#define R15_BOX_CORE_H    52.0f
#define R15_ICON_TEX_STD           26.0f
#define R15_ICON_TEX_STD_NOLBL     32.0f
#define R15_ICON_TEX_COMPACT       20.0f
#define R15_ICON_TEX_COMPACT_NOLBL 26.0f
#define R15_MARKER_CORE_W 224.0f
#define R15_MARKER_CORE_H 24.0f
#define R15_MARKER_ROW_DIV 26
#define R15_MARKER_ROW_Y_OFF 4.0f
#define R15_MARKER_ROW_H_SUB 4.0f
#define R15_ALPHA_FULL    255
#define R15_ALPHA_GLOW    96
#define R15_ALPHA_MUTED   120
#define R15_ALPHA_SKETCH  215
#define R15_ALPHA_GRID    128
#define R15_ALPHA_MARKER  224
#define R15_ALPHA_VIGNETTE 64
#define R15_ALPHA_GRAIN   28
#define R15_ALPHA_SKETCH_IDLE 205
#define R15_VIGNETTE_W    10.0f
#define R15_VIGNETTE_OUTER_W 4.0f
#define R15_ALPHA_VIGNETTE_OUTER 96
#define R15_GRAIN_COUNT   24
#define R15_GRAIN_X_MUL   73
#define R15_GRAIN_Y_MUL   41
#define R15_GRAIN_X_OFF   19
#define R15_GRAIN_Y_OFF   11
#define R15_MARKER_TALL_H 28.0f
#define R15_BTN_MARKER_PAD 2.0f
#define R15_WOOD_STRIPE   2.0f
#define R15_DOUBLE_INSET  2.0f
#define R15_BEVEL_MIN_W   2
#define R15_RULE_THICK    1.0f
#define R15_DIVIDER_W     1.5f
#define R15_DOT_STEP      12.0f
#define R15_DOT_SIZE      1.5f
#define R15_GRID_STEP     8.0f   /* Blue grid: one drafting cell */
#define R15_GRID_STRONG_EVERY 3  /* every 3rd vertical line (24 px) is the strong one */
#define R15_GRID_SUBDIV   3      /* fine lines per strong row: 2 between each pair of strong lines */
#define R15_GRID_STRONG_MIX 46   /* strong line = fine line blended this far (of 255) toward the muted ink */
#define R15_MARGIN2_GAP   3.0f   /* Green ledger: second margin line this far inside the content */
#define R15_HL_BAR_W      3.0f
#define R15_HL_OUTLINE_W  1.5f
#define R15_SKETCH_JOG    1.0f
#define R15_PILL_CORNER   4.0f
#define R15_BADGE_W       16.0f
#define R15_BADGE_H       16.0f
#define R15_BADGE_INSET   1.5f
#define R15_KEY_LETTER_FONT 0.48f   /* Hand-drawn: a button's plain letter, one size on every bar (reads at 1x) */
#define R15_BADGE_FONT    0.36f
#define R15_BADGE_COMPACT_W     12.0f
#define R15_BADGE_COMPACT_H     12.0f
#define R15_BADGE_COMPACT_INSET 2.0f
#define R15_BADGE_COMPACT_FONT  0.30f
#define R15_LABEL_FONT    0.38f
#define R15_AZ_FONT       0.48f
#define R15_AZ_RAISE      4.0f
#define R15_AZ_GAP        1.0f
#define R15_ALPHA_TAB_BG  70
#define R15_BODY_TARGET_CAP 20.2f
#define R15_ICON_STD               22.0f
#define R15_ICON_STD_NOLBL         28.0f
#define R15_ICON_COMPACT           16.0f
#define R15_ICON_COMPACT_NOLBL     22.0f
#define R15_SCROLL_W      3.0f
/* Connected bar (Hand-drawn button style): one outline per group, single dividers between cells. */
#define R15_LINK_LINE     2.0f   /* outline and divider weight */
#define R15_LINK_LIFT     3.0f   /* a divider stops this far short of the outline, where the pen lifted */
#define R15_LINK_FILL_PAD 2.0f   /* a lit cell's fill stays this far inside its lines */
#define R15_LINK_RADIUS   5.0f   /* a group's outer corners are rounded this much; dividers stay straight */
#define R15_LINK_ARC_DOTS 6      /* a rounded corner's quarter circle, in dots of the line weight */
#define R15_LINK_TL       1u
#define R15_LINK_TR       2u
#define R15_LINK_BL       4u
#define R15_LINK_BR       8u
#define R15_LINK_ALL      15u
/* The dark play panel's drawing (sizes in px at 1x, round-16 option 3). */
#define R15_PP_Z_STEP     0.005f /* a ring's inside sits just above its line */
#define R15_PP_ICON_ALONE 28.0f  /* a bar icon with no word under it */
#define R15_PP_ICON_WORDS 24.0f  /* a bar icon with its word */
#define R15_PP_ICON_UP    8.0f   /* keep the icon and label together around the centre */
#define R15_PP_WORD_DOWN  19.0f
#define R15_PP_WORD_PAD   6.0f
#define R15_PP_GLYPH_SCALE 0.75f /* a bar glyph (no pictures) is drawn this much of the icon size */
#define R15_PP_WORD_MIN   0.55f  /* the smallest a mark's word is set, of its size */
#define R15_PP_MARK_PAD   24.0f  /* a pad mark's word keeps this much of its part's width free */
#define R15_PP_MARK_FONT  0.90f  /* a pad mark's word (L2, R3, Circle...): about the mock-up's 15 px letters */
#define R15_PP_CAP_INNER  8.0f   /* the cap's inner ring: the thumbstick's dish */
#define R15_PP_TILT_MIN   0.05f
#define R15_PP_DOT_STEP   1.5f
#define R15_PP_LINE_DOT   0.9f
#define R15_PP_ARC_STEPS  12      /* the lit arc: 12 steps of 0.05 rad each side of the push (0.6 rad) */
#define R15_PP_ROT_C      0.99875f  /* cos 0.05 */
#define R15_PP_ROT_S      0.04998f  /* sin 0.05 */
#define R15_PP_ARC_DOT    1.6f
#define R15_PP_REST_DOT   2.6f
#define R15_TEXT_CELL_PX  30.0f
#define R15_TEXT_CAP_ADJ  0.42f

typedef struct {
	float x, y, w, h;
} r15_rect;

typedef struct {
	int border_w;
	r15_rect outer;
	r15_rect inner;
	r15_rect rail;
	r15_rect content;
	float divider_x;
	bb_theme_rail_side rail_side;
	bool show_labels;
	bool hand_drawn;    /* the effective button style is Hand-drawn (also decides the dark pen play panel) */
	bool connected;     /* the menu bar is one outline with single dividers: Hand-drawn without a theme button picture */
} r15_frame_geo;

typedef struct {
	uint32_t key;
	const char *label;
	const char *badge;
	int icon_id;        /* UI_ICON_* enum value (0 = none) */
	int theme_icon;     /* theme_assets icon slot (-1 = none) */
	bool is_back;       /* Back / Resume: ALWAYS locked to the bottom slot */
	bool active;
	bool disabled;
} r15_rail_action;

typedef struct {
	bool occupied;
	int action_index;
	r15_rect rect;
	r15_rect badge_rect;
	float icon_cx, icon_cy;
	float label_x, label_max_w;
	float label_cx, label_y;
} r15_rail_slot;

typedef struct {
	int slot_count;     /* 4 (standard A+C hybrid) or 6 (compact 6-row mode) */
	bool compact;
	bool tags;   /* draw ink only on the board’s paper */
	int back_slot;      /* -1 if no back action, else always slot_count - 1 */
	r15_rect rail;
	r15_rail_slot slots[R15_RAIL_SLOTS_COMPACT];
} r15_rail_geo;

/* A shared paper and ink layout. The underlying touch rectangles never move. */
#define R15_TAG_INSET 4.0f
#define R15_TAG_GAP 6.0f
#define R15_TAG_KEY_INSET 11.0f
#define R15_TAG_LABEL_UP 9.0f
#define R15_TAG_ICON_Y 18.0f
#define R15_TAG_COMPACT_Y 12.0f
#define R15_TAG_ICON_STD           24.0f
#define R15_TAG_ICON_STD_NOLBL     30.0f
#define R15_TAG_ICON_COMPACT       18.0f
#define R15_TAG_ICON_COMPACT_NOLBL 24.0f
#define R15_TAG_ICON_SIZE          R15_TAG_ICON_COMPACT
#define R15_TAG_TEXT_PAD 8.0f
static inline r15_rect r15_tag_rect(r15_rect rail, int slots, int index)
{
 float pitch = rail.h / slots;
 float shift = (float)(index % 3 - 1);
 return (r15_rect){ rail.x + R15_TAG_INSET + shift, rail.y + index * pitch + R15_TAG_GAP * R15_HALF_F,
                    rail.w - 2 * R15_TAG_INSET, pitch - R15_TAG_GAP };
}

static inline void r15_tag_layout(r15_rail_geo *rail, bool labels)
{
 rail->tags = true;
 for (int i = 0; i < rail->slot_count; i++) {
  r15_rail_slot *s = &rail->slots[i];
  r15_rect t = r15_tag_rect(rail->rail, rail->slot_count, i);
  s->label_cx = s->icon_cx = t.x + t.w * R15_HALF_F;
  s->label_y = t.y + t.h - R15_TAG_LABEL_UP;
  s->label_max_w = t.w - R15_TAG_TEXT_PAD;
  s->icon_cy = t.y + (labels ? (rail->compact ? R15_TAG_COMPACT_Y : R15_TAG_ICON_Y) : t.h * R15_HALF_F);
  s->badge_rect.x = t.x + t.w - R15_TAG_KEY_INSET - s->badge_rect.w * R15_HALF_F;
  s->badge_rect.y = t.y + R15_TAG_KEY_INSET - s->badge_rect.h * R15_HALF_F;
 }
}

typedef struct {
	int row_height;
	int rule_offset_y;
	int first_line;
	int visible_rows;
	r15_rect area;
	float text_x;
	float text_right;
	float rule_y[R15_LIST_MAX_VISIBLE];
	float baseline_y[R15_LIST_MAX_VISIBLE];
	r15_rect row_band[R15_LIST_MAX_VISIBLE];
} r15_list_geo;

typedef struct {
	r15_rect strip;
	float cell_h;
	r15_rect cells[R15_AZ_COUNT];
} r15_az_geo;

/* The scrolling A-Z thumb-index window: at most R15_AZ_VISIBLE populated letters,
 * fixed tab height, the current letter's tab raised R15_AZ_RAISE to the left. */
typedef struct {
	int count;                    /* tabs shown (<= R15_AZ_VISIBLE) */
	int letters[R15_AZ_VISIBLE];  /* A-Z index of each shown tab */
	int active_slot;              /* index of the current letter's tab, -1 if none */
	r15_rect slots[R15_AZ_VISIBLE];
} r15_az_window_geo;

/* The dark in-game bottom screen: a connected left bar (Pause, then the speed cells) at the screen
 * edge, and beside it only the touch controls the console lacks: four corners around a right stick
 * (PlayStation, Old 3DS / 2DS) or one or two tall boxes (PlayStation, New 3DS). The system adapters
 * fill the model; layout, hit tests and drawing are shared. Numbers: round-16 option 3 (1x). */
enum {
	R15_PP_CELLS_MAX = 4,
	R15_PP_PARTS = 4,
	R15_PP_EDGE = 4,          /* the bar sits this far from the screen edge, the pad from the others */
	R15_PP_BAR_W = 58,
	R15_PP_FPS_INSET = 10,    /* the counter: two lines ("60 FPS", "100% Speed") in the pad's foot beside the bar */
	R15_PP_FPS_W = 78,
	R15_PP_FPS_BASELINE = 208,
	R15_PP_FPS_LINE = 20,
	R15_PP_FPS_PIXELS = 30,
	R15_PP_FPS_NUMBER_W = 42,
	R15_PP_FPS_TAG_X = 45,    /* both tags start here, clear of "100%" */
	R15_PP_FPS_TAG_W = R15_PP_FPS_W - R15_PP_FPS_TAG_X,
	R15_PP_FPS_CHARS = 8,
	R15_PP_NAME_INSET = 8,    /* the app's name in the pad's outer lower corner, on the counter's last line */
	R15_PP_NAME_W = 100,
	R15_PP_NAME_PIXELS = 22,
	R15_PP_FPS_TOP = 0, R15_PP_FPS_FOOT = 1,   /* the counter's two lines */
	R15_PP_FPS_TAG_PIXELS = 20,
	R15_PP_PAD_X0 = 68,       /* the bar's edge + 6 */
	R15_PP_PAD_X1 = 316,
	R15_PP_WELL_R = 60,       /* the stick's circle: radius 54 + 6 clearance; touches inside it drive the stick */
	R15_PP_CAP_R = 22,
	R15_PP_CAP_TRAVEL = 35,   /* the cap's centre reaches the well's edge (60 - 22 - 3): full tilt */
	R15_PP_MARK_DX = 72,      /* a corner's mark sits this far from the stick's centre (clear of the circle) */
	R15_PP_MARK_DY = 67,
	R15_PP_MARK_DY_FPS = 40,  /* the lower corners' marks move up to clear the counter */
	R15_PP_MARK_W_FPS = 50    /* and there the stick's ring is beside them: a long name is set smaller */
};

typedef enum { R15_PP_PAD_NONE = 0, R15_PP_PAD_STICK = 1, R15_PP_PAD_TALL = 2 } r15_pp_pad;

/* One cell's mark: the theme icon by name ("pause", "ff", ...; NULL none), else the bar glyph
 * (R15_ACT_ICON_*, 0 none) when the icon set has no pictures, else the word. `word` is also the label
 * under the icon when labels are on. */
typedef struct {
	const char *icon;
	int glyph;
	const char *word;
	bool lit;
} r15_pp_mark;

typedef struct {
	bool mirrored;            /* bar on the right edge */
	bool labels;              /* the labels toggle (Customize > Button labels) */
	bool counter;             /* the FPS counter stands in the pad's foot */
	int ncells;
	r15_pp_mark cells[R15_PP_CELLS_MAX];
	r15_pp_pad pad;
	uint8_t shown;            /* STICK: corners TL TR BL BR (bits 0..3); TALL: first, second (bits 0, 1) */
	r15_pp_mark parts[R15_PP_PARTS];
	bool stick;               /* STICK: the stick is there */
	float stick_dx, stick_dy; /* -1..1, 0 0 at rest */
	bool stick_held;
} r15_play_panel;

typedef struct {
	r15_rect bar;
	r15_rect cells[R15_PP_CELLS_MAX];
	r15_rect pad;             /* the pad's outline (empty when there is none) */
	r15_rect parts[R15_PP_PARTS];
	float cx, cy;             /* the stick's centre */
} r15_play_panel_geo;

enum { R15_PP_HIT_NONE = -1, R15_PP_HIT_CELL = 0, R15_PP_HIT_PART = 8, R15_PP_HIT_STICK = 16 };

/* Pure layout & hit-test helpers (host-tested under ASan/UBSan). */
bool r15_rect_contains(const r15_rect *r, float x, float y);

void r15_frame_layout(const bb_theme_pack *pack, int rail_side_override,
                      int rail_labels_override, r15_frame_geo *out);
void r15_frame_active(r15_frame_geo *out);
void r15_search_icon(float x, float y, uint32_t ink);

void r15_rail_layout(const r15_frame_geo *frame,
                     const r15_rail_action *actions, int action_count,
                     r15_rail_geo *out);
int r15_rail_hit(const r15_rail_geo *geo, float x, float y);

int r15_rule_y(const bb_theme_pack *pack, int line_index);
int r15_baseline_y(const bb_theme_pack *pack, int line_index);
void r15_list_layout(const bb_theme_pack *pack, const r15_rect *content,
                     int header_lines, bool has_az_strip, r15_list_geo *out);
int r15_list_hit(const r15_list_geo *geo, float x, float y);
bool r15_scrollbar_rect(const r15_list_geo *geo, int total_rows, int scroll_row,
                        r15_rect *out);

void r15_az_layout(const r15_rect *content, r15_az_geo *out);
int r15_az_hit(const r15_az_geo *geo, float x, float y);
char r15_az_char(int index);
void r15_az_window_layout(const r15_az_geo *az, int active_letter,
                          uint32_t populated_mask, r15_az_window_geo *out);
int r15_az_window_hit(const r15_az_window_geo *win, const r15_az_geo *az,
                      float x, float y);

void r15_play_panel_layout(const r15_play_panel *panel, r15_play_panel_geo *out);
/* Hit test and tilt are inline: a held finger is answered from geometry the caller cached with its model, with no
 * call into the resident module and no layout per poll. */
static inline bool r15_pp_in(const r15_rect *r, float x, float y)
{
	return r->w > 0.0f && x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

/* -1..1 tilt for an offset from the stick's centre, clamped to the cap's travel (one square root in the VFP: the
 * resident module links no maths library). */
static inline void r15_pp_clamp_tilt(float dx, float dy, float *ox, float *oy)
{
	float t = (float)R15_PP_CAP_TRAVEL, d2 = dx * dx + dy * dy;
	if (d2 > t * t) {
		float d;
#if defined(__arm__) && defined(__VFP_FP__) && !defined(__SOFTFP__)
		__asm__("vsqrt.f32 %0, %1" : "=t"(d) : "t"(d2));   /* one VFP square root, no library call */
#else
		d = __builtin_sqrtf(d2);
#endif
		float k = t / d;
		dx *= k;
		dy *= k;
	}
	if (ox) *ox = dx / t;
	if (oy) *oy = dy / t;
}

/* The stick's tilt for a held finger anywhere (it keeps the stick until it lifts), -1..1. */
static inline void r15_play_panel_tilt(const r15_play_panel_geo *g, float x, float y, float *dx, float *dy)
{
	if (g) r15_pp_clamp_tilt(x - g->cx, y - g->cy, dx, dy);
}

/* What a touch at x, y lands on: R15_PP_HIT_CELL + i, R15_PP_HIT_PART + i, R15_PP_HIT_STICK (with the
 * tilt in *dx, *dy, -1..1) or R15_PP_HIT_NONE. Only what is drawn is touchable: hidden parts are not, the
 * stick's circle cuts the corners only while the stick is there, and a pad with nothing shown has no area. */
static inline int r15_play_panel_hit(const r15_play_panel *p, const r15_play_panel_geo *g,
                                     float x, float y, float *dx, float *dy)
{
	if (!p || !g) return R15_PP_HIT_NONE;
	int n = p->ncells < 0 ? 0 : p->ncells > R15_PP_CELLS_MAX ? R15_PP_CELLS_MAX : p->ncells;
	for (int i = 0; i < n; i++)
		if (r15_pp_in(&g->cells[i], x, y)) return R15_PP_HIT_CELL + i;
	if (p->pad == R15_PP_PAD_STICK && p->stick) {
		float ddx = x - g->cx, ddy = y - g->cy, r = (float)R15_PP_WELL_R;
		if (ddx * ddx + ddy * ddy <= r * r) {
			r15_pp_clamp_tilt(ddx, ddy, dx, dy);
			return R15_PP_HIT_STICK;
		}
	}
	for (int i = 0; i < R15_PP_PARTS; i++)
		if ((p->shown & (1u << i)) && r15_pp_in(&g->parts[i], x, y)) return R15_PP_HIT_PART + i;
	return R15_PP_HIT_NONE;
}

/* A theme's own button pictures (btn_frame.png, btn_frame_active.png, both optional), one policy for layout and
 * drawing: a focused button uses the active picture, else the normal one; a focused button framed by the normal
 * picture still gets the theme's highlight; the connected bar is drawn only when the theme has no normal picture. */
typedef enum { R15_FRAME_NONE = 0, R15_FRAME_NORMAL = 1, R15_FRAME_ACTIVE = 2 } r15_frame_pick;
static inline r15_frame_pick r15_button_frame(bool active, bool has_normal, bool has_active)
{
	if (active && has_active) return R15_FRAME_ACTIVE;
	return has_normal ? R15_FRAME_NORMAL : R15_FRAME_NONE;
}
static inline bool r15_button_marked(bool active, r15_frame_pick pick) { return active && pick != R15_FRAME_ACTIVE; }
static inline bool r15_bar_linked(bool hand_drawn, bool has_normal_frame) { return hand_drawn && !has_normal_frame; }

/* Player's Customize > Button style override: -1 Theme, 0 Hand-drawn, 1 Clean. */
int r15_button_style_pref(void);
#define R15_BTN_PREF_HAND  0
#define R15_BTN_PREF_CLEAN 1

/* Perceived brightness 0..255 of a packed 0xAABBGGRR theme colour (dark paper: low, ink: high). */
static inline int r15_color_luma(uint32_t c)
{
	return (int)((77u * (c & 255u) + 150u * ((c >> 8) & 255u) + 29u * ((c >> 16) & 255u)) >> 8);
}

/* a blended `t`/255 of the way toward b (alpha of a kept). */
static inline uint32_t r15_color_mix(uint32_t a, uint32_t b, int t)
{
	uint32_t out = a & 0xff000000u;
	for (int sh = 0; sh < 24; sh += 8) {
		int ca = (int)((a >> sh) & 255u), cb = (int)((b >> sh) & 255u);
		out |= (uint32_t)(ca + (cb - ca) * t / 255) << sh;
	}
	return out;
}

/* Blue grid paper. Every strong horizontal line sits exactly on r15_rule_y(pack, i), the line a
 * row's text baseline rests on, so text stands on the grid for any row height (20..26) and rule
 * offset (30..38). The grid continues above the first rule in whole rows (r15_grid_first_strong),
 * and two fine lines split each row in thirds (r15_grid_sub_y: ~8 px cells). */
static inline int r15_grid_first_strong(int rule0, int row_h, int top)
{
	int y = rule0;
	while (row_h > 0 && y > top) y -= row_h;
	return y;
}

static inline int r15_grid_sub_y(int strong_y, int row_h, int k)
{
	return strong_y + (k * row_h + 1) / R15_GRID_SUBDIV;
}

#ifdef __3DS__
/* C2D/C3D renderers driven 100% by the active bb_theme_pack and theme_assets. */
void r15_chrome_draw_surface(const bb_theme_pack *pack, const r15_frame_geo *frame);
void r15_chrome_draw_rail(const bb_theme_pack *pack, const r15_frame_geo *frame,
                          const r15_rail_geo *rail, const r15_rail_action *actions,
                          int action_count);
void r15_chrome_draw_grid(const bb_theme_pack *pack, const r15_frame_geo *frame, const r15_rect *clip);
void r15_chrome_draw_highlight_at(const bb_theme_pack *pack, const r15_rect *band, float z);
void r15_chrome_draw_row_highlight(const bb_theme_pack *pack, const r15_rect *band);
void r15_chrome_draw_key_badge(const bb_theme_pack *pack, float cx, float cy,
                               float w, float h, float font_size, const char *label, float z);
void r15_chrome_draw_sketch_frame(const bb_theme_pack *pack, const r15_rect *r, float z, uint32_t color);
void r15_chrome_draw_scrollbar(const bb_theme_pack *pack, const r15_list_geo *list,
                               int total_rows, int scroll_row);
void r15_chrome_draw_az(const bb_theme_pack *pack, const r15_az_geo *az,
                        int active_letter, uint32_t populated_mask);
void r15_chrome_draw_play_panel(const bb_theme_pack *pack, const r15_play_panel *panel);
#endif

#ifdef __cplusplus
}
#endif

#endif /* BREADBOX_R15_CHROME_H */
