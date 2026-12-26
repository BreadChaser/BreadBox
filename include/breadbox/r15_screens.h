/* Unified bottom-screen layouts, rail action builders, touch hit-testing,
 * and C2D renderers for Home, Continue, Shelf Hover, Game Card, In-Game Play,
 * Pause, Settings, Notes, and Doodle.
 * Pure C99 layout/state API with zero 3DS SDK dependencies on host. */
#ifndef BREADBOX_R15_SCREENS_H
#define BREADBOX_R15_SCREENS_H

#include "r15_chrome.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __3DS__
#include <3ds.h>
#define R15_KEY_A      KEY_A
#define R15_KEY_B      KEY_B
#define R15_KEY_SELECT KEY_SELECT
#define R15_KEY_START  KEY_START
#define R15_KEY_RIGHT  (KEY_RIGHT | KEY_CPAD_RIGHT)
#define R15_KEY_LEFT   (KEY_LEFT | KEY_CPAD_LEFT)
#define R15_KEY_UP     (KEY_UP | KEY_CPAD_UP)
#define R15_KEY_DOWN   (KEY_DOWN | KEY_CPAD_DOWN)
#define R15_KEY_R      KEY_R
#define R15_KEY_L      KEY_L
#define R15_KEY_X      KEY_X
#define R15_KEY_Y      KEY_Y
#elif defined(__arm__) && defined(BB_RESIDENT_MODULE_BUILD)
/* Matches libctru <3ds/services/hid.h> BIT(n) layout (verified by _Static_assert on __3DS__). */
#define R15_KEY_A      (1u << 0)
#define R15_KEY_B      (1u << 1)
#define R15_KEY_SELECT (1u << 2)
#define R15_KEY_START  (1u << 3)
#define R15_KEY_RIGHT  ((1u << 4) | (1u << 28))
#define R15_KEY_LEFT   ((1u << 5) | (1u << 29))
#define R15_KEY_UP     ((1u << 6) | (1u << 30))
#define R15_KEY_DOWN   ((1u << 7) | (1u << 31))
#define R15_KEY_R      (1u << 8)
#define R15_KEY_L      (1u << 9)
#define R15_KEY_X      (1u << 10)
#define R15_KEY_Y      (1u << 11)
#define R15_KEY_TOUCH  (1u << 20)
#else
#define R15_KEY_A      (1u << 0)
#define R15_KEY_B      (1u << 1)
#define R15_KEY_SELECT (1u << 2)
#define R15_KEY_START  (1u << 3)
#define R15_KEY_RIGHT  (1u << 4)
#define R15_KEY_LEFT   (1u << 5)
#define R15_KEY_UP     (1u << 6)
#define R15_KEY_DOWN   (1u << 7)
#define R15_KEY_R      (1u << 8)
#define R15_KEY_L      (1u << 9)
#define R15_KEY_X      (1u << 10)
#define R15_KEY_Y      (1u << 11)
#define R15_KEY_TOUCH  (1u << 20)
#endif

/* Portable icon tokens mapped to UI_ICON_* on 3DS via r15_icon_to_ui(). */
enum {
	R15_ACT_ICON_NONE = 0,
	R15_ACT_ICON_OPEN = 1,
	R15_ACT_ICON_SHARE = 2,
	R15_ACT_ICON_RESCAN = 3,
	R15_ACT_ICON_EXIT = 4,
	R15_ACT_ICON_PLAY = 5,
	R15_ACT_ICON_BACK = 6,
	R15_ACT_ICON_STAR = 7,
	R15_ACT_ICON_SORT = 8,
	R15_ACT_ICON_SLIDERS = 9,
	R15_ACT_ICON_SAVE = 10,
	R15_ACT_ICON_LOAD = 11,
	R15_ACT_ICON_REWIND = 12,
	R15_ACT_ICON_FF = 13,
	R15_ACT_ICON_PAUSE = 14,
	R15_ACT_ICON_CHANGE = 15,
	R15_ACT_ICON_RESET = 16,
	R15_ACT_ICON_TRASH = 17,
	R15_ACT_ICON_PLUS = 18,
	R15_ACT_ICON_DISC = 19,
	R15_ACT_ICON_FOLDER = 20,
	R15_ACT_ICON_CHECK = 21,
	R15_ACT_ICON_CROSS = 22
};

int r15_icon_to_ui(int icon);

enum {
	R15_HOME_ROWS = 5,
	R15_HOME_TAB_CONTINUE = 0,
	R15_HOME_TAB_COLLECTION = 1,
	R15_HOME_TAB_SHARE = 2,
	R15_HOME_TAB_SETTINGS = 3,
	R15_HOME_TAB_COUNT = 4,
	R15_HOME_PAGE_MAX_ROWS = 6,
	R15_SLOT_PILL_COUNT = 3,
	R15_GAME_CARD_ROWS = 4,
	R15_SETTINGS_VISIBLE_ROWS = 7,
	R15_PAUSE_VISIBLE_ROWS = 7,
	R15_NOTES_TOOL_PENCIL = 0,
	R15_NOTES_TOOL_ERASER = 1,
	R15_DOODLE_TOOL_SOFT = 0,
	R15_DOODLE_TOOL_FINE = 1,
	R15_DOODLE_TOOL_ERASER = 2
};

/* Save Slots act on the card only with per-game folders. Without them the slot pills, the game card's
 * "Save slots" and "Import save" rows and the Continue rail's Slots button are left out (they would do nothing, or
 * start the card-wide PSX3D import from one press); the layout keeps its four ruled rows, so the rows that remain
 * stand where they did. */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#define R15_SAVE_SLOTS 1
/* Home's slot switch (L/R, its pills, the Slots screen's pick): off until the owner decides whether switching stays on
 * Home at all (2026-12-10). Off: Home shows and continues the Active slot of the last game, with its own picture. */
#define HOME_SLOT_SWITCH 0
#define HOME_CONT_SLOT_VAR static unsigned home_cont_slot BB_MENU_DATA = 0
/* Home's Continue plays the Active slot only while it is the one Home showed (0x10: BBP_LAUNCH_SHOWN). */
#define HOME_LAUNCH_SET(out, chosen, pill, shown) ((out)->slot = (shown) ? (shown) | 0x10u : 0)
#define R15_SLOT_PICKED(flag) ((flag) = true, bb_save_slots_forget())   /* a pick or the screen: read the slots again later */
#define R15_SLOTS_EARLIER(sys) ((sys) && (sys)->shell ? (sys)->shell->earlier_saves : NULL)
struct bb_system;
/* The card's pills: the slot a game continues (its Active slot), read once per game (bb_slot_look.c); 0 while not known
 * (not looked yet, or unreadable). Home's pills take theirs from the Continue check itself (home_continue_worker.h).
 * bb_save_slots_forget: the one route for a change of the slots (a launch, a slot action); its epoch tells Home. */
int bb_save_slots_active(const struct bb_system *system, const char *path, const char *key, bool *occupied);
bool bb_save_slots_stop_look(void);
void bb_save_slots_forget(void);
unsigned bb_save_slots_epoch(void);

#else
#define R15_SAVE_SLOTS 0
#define HOME_SLOT_SWITCH 0
#define HOME_CONT_SLOT_VAR struct home_cont_slot_unused
#define HOME_LAUNCH_SET(out, chosen, pill, shown) ((void)0)
#define R15_SLOT_PICKED(flag) ((void)0)
#define R15_SLOTS_EARLIER(sys) NULL
#endif
enum {
	R15_GC_ROW_CONTINUE = 0,
	R15_GC_ROW_POSTCARD = 1,
#if R15_SAVE_SLOTS
	R15_GC_ROW_SLOTS = 2,
	R15_GC_ROW_IMPORT = -1,   /* the card-wide PSX3D import: Settings, or Import inside Save slots (two steps) */
	R15_GC_ROWS_SHOWN = 3,
	R15_CONTINUE_RAIL_COUNT = 4,
	R15_GC_ROW_SHORTCUT = 3,  /* the Home Menu shortcut row: last, only where the shortcut screen exists */
	R15_GC_ROWS_MAX = 4
#else
	R15_GC_ROW_SLOTS = -1,
	R15_GC_ROW_IMPORT = -1,   /* the card-wide PSX3D import stays in Settings ("Import again from PSX3D") */
	R15_GC_ROWS_SHOWN = 2,
	R15_CONTINUE_RAIL_COUNT = 3,
	R15_GC_ROW_SHORTCUT = 2,
	R15_GC_ROWS_MAX = 3
#endif
};
/* Place the shared star before the value (0) or before the label (1). */
#define R15_MARK_AT_LABEL 0

/* Named drawing tokens for components/r15_screens.inc (zero raw numeric literals). */
#define R15_SCR_Z_CARD        0.21f
#define R15_SCR_Z_PHOTO       0.25f
#define R15_SCR_Z_TAPE        0.29f
#define R15_SCR_Z_PILL        0.30f
#define R15_SCR_Z_BADGE       0.35f
#define R15_SCR_Z_TEXT        0.44f
#define R15_SCR_DOODLE_RESERVE 34.0f  // the page's pencil (doodle.h) stands at the page's top-right: headers and slot pills keep this far clear of it while it shows
#define R15_SCR_TITLE_FONT    0.740f
#define R15_SCR_TITLE_MIN     0.590f
#define R15_SCR_SUB_FONT      0.536f
#define R15_SCR_ROW_FONT      0.644f
#define R15_SCR_VAL_FONT      0.590f
#define R15_SCR_PILL_FONT     0.46f
#define R15_SCR_TAG_FONT      0.33f
#define R15_SCR_ACTION_BADGE_SZ   15.0f
#define R15_SCR_ACTION_BADGE_FONT 0.34f
#define R15_SCR_ACTION_GAP        6.0f
#define R15_SCR_HOME_HERO_LINE    1
#define R15_SCR_HOME_TITLE_LINE   2
#define R15_SCR_HOME_SUB_LINE     3
#define R15_SCR_HOME_LIST_LINE    5
#define R15_HOME_MENU_ROWS        3
#define R15_HOME_RAIL_BASE_COUNT  3
#define R15_SCR_HOME_HL_PAD       2.0f
#define R15_SCR_SHELF_TITLE_LINE  1
#define R15_SCR_SHELF_META_LINE   2
#define R15_SCR_SHELF_LIST_LINE   4
#define R15_SHELF_VISIBLE_ROWS    5
#define R15_SCR_POPUP_Z_VEIL      0.40f
#define R15_SCR_POPUP_Z_SHADOW    0.43f
#define R15_SCR_POPUP_Z_CARD      0.46f
#define R15_SCR_POPUP_Z_BTN_BG    0.50f
#define R15_SCR_POPUP_Z_BTN_FRAME 0.54f
#define R15_SCR_POPUP_Z_BADGE     0.58f
#define R15_SCR_POPUP_ALPHA_VEIL  135
#define R15_SCR_POPUP_ALPHA_SHAD  84
#define R15_SCR_POPUP_SHADOW_OFF  3.0f
#define R15_SCR_POPUP_BORDER_W    2.0f
#define R15_SCR_POPUP_PAD_X       14.0f
#define R15_SCR_POPUP_TITLE_Y     10.0f
#define R15_SCR_POPUP_RULE_Y      32.0f
#define R15_SCR_POPUP_BODY_Y      36.0f
#define R15_SCR_POPUP_BODY_STEP   16.0f
#define R15_SCR_POPUP_BODY_LINES  3
#define R15_SCR_POPUP_BADGE_SZ    14.0f
#define R15_SCR_POPUP_BADGE_PAD   6.0f
#define R15_SCR_POPUP_LINE_CAP    52
#define R15_SCR_POLAROID_PAD  3.0f
#define R15_SCR_POLAROID_BOT  8.0f
#define R15_SCR_TAPE_W        26.0f
#define R15_SCR_TAPE_H        7.0f
#define R15_SCR_TAPE_LIFT     3.0f
#define R15_SCR_BADGE_PAD     2.0f
#define R15_SCR_TAG_W         22.0f
#define R15_SCR_TAG_H         12.0f
#define R15_SCR_OUTLINE_W     1.0f
#define R15_SCR_HEADER_PAD_X  8.0f
#define R15_SCR_HEADER_LIFT   0.0f
#define R15_SCR_TEXT_GAP      10.0f
#define R15_SCR_MARK_SIZE     14.0f   /* the new-mark star: the shared icon's own 1:1 size */
#define R15_SCR_VAL_MAX_FRAC  0.48f

/* A short left label lends its spare width to the value. A long one
 * keeps the normal split, with the same gap in either case. */
static inline float r15_right_room(float width, float label)
{
 float spare = width - label - R15_SCR_TEXT_GAP - R15_HALF_F;  /* allow for rounding the fitted advance */
 float split = width * R15_SCR_VAL_MAX_FRAC;
 return spare > split ? spare : split;
}

#define R15_SCR_TAIL_CAP      512
#define R15_SCR_ALPHA_TAPE    215
#define R15_SCR_ALPHA_DIM     175
#define R15_SCR_ALPHA_SHADOW  48
#define R15_SCR_SHADOW_OFF    2.0f
#define R15_SCR_SKETCH_RING   18.0f
#define R15_SCR_META_STEP     18.0f
enum r15_load_event { R15_LOAD_BEGIN, R15_LOAD_REPORT, R15_LOAD_DRAW,
                      R15_LOAD_PAUSE, R15_LOAD_RESUME, R15_LOAD_END,
                      R15_LOAD_DUE, R15_LOAD_HOLD };
#define R15_SCR_GLINT_W       3.0f
#define R15_SCR_LOAD_MAX      1000.0f
#define R15_SCR_PROG_BAR_H    8.0f
#define R15_SCR_PROG_BAR_PAD  10.0f
#define R15_SCR_PROG_INDET_FRAC 0.30f
#define R15_SCR_PROG_MAX      100.0f
#define R15_SCR_PROG_MOVING_START (-2)
#define R15_SCR_PROG_MSG_LINE 1
#define R15_SCR_PROG_BAR_LINE 3
#define R15_BAR_MAX_BUTTONS   6

/* Strict shelf/game-card artwork priority:
 * 1) Last-played snapshot + active slot tag when played
 * 2) Front box art when unplayed
 * 3) Hand-drawn placeholder sketch ONLY when neither exists */
typedef enum {
	R15_ART_SNAPSHOT = 0,
	R15_ART_COVER = 1,
	R15_ART_SKETCH = 2
} r15_art_source;

r15_art_source r15_shelf_art_source(bool has_snapshot, bool has_cover);

/* 1. Home + Navigable 4-Tab Sidebar */
typedef struct {
	bool has_continue;
	r15_rect polaroid;
	r15_rect polaroid_img;
	r15_rect slot_tag;
	r15_rect meta_box;
	r15_rect action_bar;
	r15_rect action_secondary;
	int action_line;
	r15_list_geo list;
} r15_home_geo;

void r15_home_tab_actions(r15_rail_action out[R15_RAIL_SLOTS_STANDARD],
                          int active_tab, bool has_continue);
void r15_home_rail_actions(r15_rail_action out[R15_RAIL_SLOTS_STANDARD],
                           bool can_open, bool can_share, bool can_scan);
void r15_home_layout(const bb_theme_pack *pack, const r15_frame_geo *frame,
                     bool has_continue, r15_home_geo *out);
void r15_home_layout_active(int active_tab, bool has_continue, r15_frame_geo *frame,
                            r15_home_geo *home,
                            r15_rail_action actions[R15_RAIL_SLOTS_STANDARD]);
bool r15_home_continue_hit(const r15_home_geo *geo, float x, float y);

/* 2. Home -> Continue view (recent list + active Save Slot tabs 1 | 2 | 3) */
typedef struct {
	r15_rect header;
	r15_rect slot_pills[R15_SLOT_PILL_COUNT];
	r15_rect preview;
	r15_rect preview_img;
	r15_rect slot_tag;
	r15_list_geo list;
} r15_continue_geo;

void r15_continue_rail_actions(r15_rail_action out[R15_RAIL_SLOTS_STANDARD],
                               bool has_selection);
void r15_continue_layout(const bb_theme_pack *pack, const r15_frame_geo *frame,
                         r15_continue_geo *out);
void r15_continue_layout_active(bool has_selection, r15_frame_geo *frame,
                                r15_continue_geo *cont,
                                r15_rail_action actions[R15_RAIL_SLOTS_STANDARD]);
int r15_slot_pills_hit(const r15_rect pills[R15_SLOT_PILL_COUNT], float x, float y);

/* 3. Shelf Hover (4-slot rail + taped photo card + scrolling A-Z thumb index + game list) */
typedef struct {
	r15_rect header;
	r15_rect photo_card;
	r15_rect photo_img;
	r15_rect slot_tag;
	r15_rect title_band;
	r15_rect meta_band;
	bool has_az;
	r15_az_geo az;
	r15_list_geo list;
} r15_shelf_geo;

void r15_shelf_rail_actions(r15_rail_action out[R15_RAIL_SLOTS_STANDARD],
                            bool has_game, bool is_favorite, bool can_sort);
void r15_shelf_layout(const bb_theme_pack *pack, const r15_frame_geo *frame,
                      bool has_az_strip, r15_shelf_geo *out);

/* 4. Game Card (Save Slot pills 1 | 2 | 3 + Polaroid + 4 ruled action rows) */
typedef struct {
	r15_rect header;
	r15_rect slot_pills[R15_SLOT_PILL_COUNT];
	r15_rect polaroid;
	r15_rect polaroid_img;
	r15_rect slot_tag;
	r15_list_geo list;
} r15_game_card_geo;

void r15_game_card_rail_actions(r15_rail_action out[R15_RAIL_SLOTS_STANDARD],
                                bool is_favorite);
void r15_game_card_layout(const bb_theme_pack *pack, const r15_frame_geo *frame,
                          r15_game_card_geo *out);

/* 5. In-Game Play Screen: the dark play panel (r15_chrome.h r15_play_panel). The bar's Pause cell is
 * always cell 0. Drawn with the active theme's play_* tokens; a touch answers r15_play_panel_hit. */
void r15_play_panel_draw(const r15_play_panel *panel);
/* The panel's rectangles, for a caller that keeps them with its model (touches: r15_play_panel_hit, inline). */
void r15_play_panel_geometry(const r15_play_panel *panel, r15_play_panel_geo *out);

/* 6. Pause Screen (8 ruled rows + Option 2a compact 6-row rail, Resume locked at slot 5) */
void r15_pause_rail_actions(r15_rail_action out[R15_RAIL_SLOTS_COMPACT],
                            bool can_load, bool rewind_available,
                            bool fast_forward_active, bool has_cheats);
void r15_pause_layout(const bb_theme_pack *pack, const r15_frame_geo *frame,
                      r15_list_geo *list_out);

/* 7. Settings / Customize / Cheats (tight 8-row ruled list + 4-slot rail, Back locked at slot 3) */
int r15_settings_rail_actions(r15_rail_action out[R15_RAIL_SLOTS_STANDARD],
                              const char *primary_label, bool can_clear,
                              const char *clear_label, bool can_reset);
void r15_settings_layout(const bb_theme_pack *pack, const r15_frame_geo *frame,
                         r15_list_geo *list_out);

/* 8. Notes & Doodle (Option 2a compact 6-row tool rail, Back locked at slot 5) */
void r15_notes_rail_actions(r15_rail_action out[R15_RAIL_SLOTS_COMPACT],
                            int active_tool, bool can_undo, bool has_ink);
void r15_doodle_rail_actions(r15_rail_action out[R15_RAIL_SLOTS_COMPACT],
                             int active_tool, bool can_undo, bool has_ink);
void r15_canvas_layout(const r15_frame_geo *frame, r15_rect *canvas_out);

/* Shared UI helpers: Save Slot short badge ("S1".."S3") and non-redundant eyebrow filter. */
const char *r15_slot_badge(int slot_number);
const char *r15_header_eyebrow(const char *title, const char *eyebrow);

/* Pure C99 live touch dispatchers used by all bottom-screen controllers. */
uint32_t r15_home_touch_dispatch(int active_tab, bool has_continue,
                                 uint32_t secondary_key, float x, float y,
                                 int *tab_hit_out, bool *continue_hit_out);

typedef struct {
	int next_tab;
	bool moved;
	bool activate;
	bool open_recent;
	bool trigger_rescan;
	bool open_settings;
	bool open_share;
	bool quit;
} r15_home_nav_result;

static inline int r15_home_rail_count(int active_tab, bool has_continue)
{
	return (active_tab == R15_HOME_TAB_CONTINUE && has_continue)
	       ? R15_RAIL_SLOTS_STANDARD : R15_HOME_RAIL_BASE_COUNT;
}

static inline r15_home_nav_result r15_home_nav_step(int cur_tab, bool has_continue,
                                                    uint32_t keys, int touch_tab_hit,
                                                    uint32_t touch_keys)
{
	r15_home_nav_result r = { cur_tab, false, false, false, false, false, false, false };
	if (touch_tab_hit >= 0 && touch_tab_hit < R15_HOME_TAB_COUNT) {
		r.next_tab = touch_tab_hit;
		if (touch_tab_hit != cur_tab) { r.moved = true; return r; }
		if (touch_keys & R15_KEY_A) keys |= R15_KEY_A;
	} else {
		keys |= touch_keys;
	}
	if (keys & R15_KEY_START) { r.quit = true; return r; }
	if (keys & (R15_KEY_UP | R15_KEY_LEFT | R15_KEY_L)) {
		r.next_tab = (cur_tab + R15_HOME_TAB_COUNT - 1) % R15_HOME_TAB_COUNT;
		r.moved = true; return r;
	}
	if (keys & (R15_KEY_DOWN | R15_KEY_RIGHT | R15_KEY_R)) {
		r.next_tab = (cur_tab + 1) % R15_HOME_TAB_COUNT;
		r.moved = true; return r;
	}
	if (keys & R15_KEY_X) {
		if (cur_tab == R15_HOME_TAB_CONTINUE && has_continue) r.open_recent = true;
		else { r.next_tab = R15_HOME_TAB_SETTINGS; r.open_settings = true; }
		return r;
	}
	if (keys & R15_KEY_Y) {
		r.trigger_rescan = true;
		return r;
	}
	if (keys & R15_KEY_A) r.activate = true;
	return r;
}
uint32_t r15_continue_touch_dispatch(bool has_selection, float x, float y,
                                     int *slot_pill_out, int *row_hit_out);
uint32_t r15_shelf_touch_dispatch(bool has_game, bool is_favorite, bool can_sort,
                                  bool has_az, int active_letter, uint32_t populated_mask,
                                  int total_rows, int selected_row, float x, float y,
                                  int *az_letter_out, bool *card_hit_out, int *row_hit_out);
uint32_t r15_game_card_touch_dispatch(bool is_favorite, float x, float y,
                                      int *slot_pill_out, int *row_hit_out);
uint32_t r15_pause_touch_dispatch(bool can_load, bool rewind_available,
                                  bool fast_forward_active, bool has_cheats,
                                  float x, float y, int *rail_idx_out, int *row_hit_out);
#define R15_SCOPE_HEIGHT 32.0f
#define R15_SCOPE_GAP 4.0f
#define R15_SCOPE_LEFT 0.43f
#define R15_SCOPE_CHECK 12.0f
int r15_scope_tabs(const char *,const char *,bool,bool,int,int);
uint32_t r15_settings_touch_dispatch(const char *primary_label, bool can_clear,
                                     const char *clear_label, bool can_reset,
                                     float x, float y, int *row_hit_out);
int r15_doodle_touch_dispatch(int active_tool, bool can_undo, bool has_ink,
                              bool notes_mode, float x, float y);

/* Row descriptor shared by live screen renderers on 3DS and tests. */
typedef struct {
	const char *label;
	const char *value;
	bool heading;
	bool dim;
	uint8_t accent_value;   /* false/0 plain, true/1 accent colored, R15_VALUE_PATH: accent, and a path: too wide, the card drops its start ("...") and keeps its end */
} r15_row_view;
#define R15_VALUE_PATH 2
#define R15_VALUE_NEW 3   /* plain value ink plus the shared star icon beside the row ("new in this version") */
#define R15_VALUE_FOLDER 4   /* leading folder icon before the label, plain value ink */

/* Navigable-sidebar Home page view rendered on the notebook right page. */
typedef struct {
	int active_tab;          /* R15_HOME_TAB_CONTINUE .. R15_HOME_TAB_SETTINGS */
	bool has_continue;
	const char *heading;     /* "Continue" / "Collection" / "Share" / "Settings" */
	const char *right_meta;  /* "Slot 1" / "58 games" / "Wi-Fi" / "v0.9.6" */
	const void *cont_img;    /* C2D_Image* or NULL */
	int active_slot;         /* 1..3 */
	const char *cont_title;  /* wrapped onto up to 2 ruled lines beside polaroid */
	const char *cont_sub;    /* e.g. "PS1 · 8h 20m" */
	r15_row_view rows[R15_HOME_PAGE_MAX_ROWS];
	int row_count;
	int row_start_line;      /* ruled line index for rows[0] */
	const char *primary_action;    /* 3rd lower-preview line (e.g. "Saved 12m ago" / "v0.9.6 · Up to date") */
	const char *secondary_badge;   /* "X" / "Y" / NULL */
	const char *secondary_action;  /* "Recent" / "Rescan" / NULL */
	uint32_t secondary_key;        /* R15_KEY_X / R15_KEY_Y / 0 */
} r15_home_page_view;

/* Portable bar-button descriptor mapped onto the 4-slot A+C rail (Back locked at slot 3). */
typedef struct {
	uint32_t key;
	const char *label;
	uint8_t icon;   /* UI_ICON_* on 3DS (passed directly into r15_rail_action.icon_id) */
	uint8_t flags;
} r15_bar_button;
#include "ui_rail_flags.h"

/* The first button marks a question. Make room for the words before centering icons. */
static inline void r15_bar_labels(r15_frame_geo *frame, const r15_bar_button *bar, int n)
{
 if (n > 0 && (bar[0].flags & R15_BAR_ANSWERS)) frame->show_labels = true;
}

typedef void (*r15_row_fn)(int index, void *ud, r15_row_view *out);

#define R15_THEME_PICKER_MAX_ROWS 4
#define R15_ROW_LINE_CHARS        40

int r15_bar_card_rail_actions(const r15_bar_button *bar, int nbar,
                              r15_rail_action *out);
void r15_bar_card_layout(const bb_theme_pack *pack, const r15_frame_geo *frame,
                         bool has_notice, r15_list_geo *list_out);
int r15_bar_card_scroll(int nrows, int visible_rows, int sel, int scroll_override);
uint32_t r15_bar_card_touch_dispatch(const r15_bar_button *bar, int nbar,
                                     bool has_notice, int nrows, int *sel,
                                     int max_visible, float x, float y);

typedef struct {
	r15_rect card;
	r15_rect btn[2];
} r15_confirm_popup_geo;

void r15_confirm_popup_layout(r15_confirm_popup_geo *out);
int r15_confirm_popup_hit(float x, float y);

#ifdef __3DS__
/* C2D drawing primitives & live full-screen renderers (components/r15_screens.inc). */
void r15_draw_header(const bb_theme_pack *pack, const r15_frame_geo *frame,
                     const char *title, const char *eyebrow);
void r15_draw_header_bounded(const bb_theme_pack *pack, const r15_rect *header,
                             const char *title, const char *eyebrow, float right_reserve);
void r15_draw_list_rows(const bb_theme_pack *pack, const r15_list_geo *list,
                        const r15_row_view *rows, int row_count,
                        int scroll_row, int selected_row);
void r15_draw_slot_pills(const bb_theme_pack *pack,
                         const r15_rect pills[R15_SLOT_PILL_COUNT],
                         int active_slot, const bool occupied[R15_SLOT_PILL_COUNT]);
void r15_draw_polaroid(const bb_theme_pack *pack, const r15_rect *card,
                       const r15_rect *img_box, const r15_rect *slot_tag,
                       r15_art_source source, const void *c2d_img_or_null,
                       int active_slot, const char *caption);

/* Live full-screen renderers called directly by Home, Shelf, Pause, Settings, Doodle, Play. */
void r15_draw_home_screen(const r15_home_page_view *view);
void r15_draw_continue_screen(const char *title, const void *cont_img, int active_slot,
                              const bool occupied[R15_SLOT_PILL_COUNT],
                              const r15_row_view *rows, int row_count, int selected_row);
void r15_draw_shelf_screen(const char *header_title, const char *eyebrow,
                           r15_art_source art_src, const void *art_img, int active_slot,
                           const char *game_title, const char *meta_line,
                           bool has_game, bool is_favorite, bool can_sort,
                           bool has_az, int active_letter, uint32_t populated_mask,
                           const r15_row_view *rows, r15_row_fn row_cb, void *ud,
                           int row_count, int selected_row);
void r15_draw_game_card_screen(const char *title, r15_art_source art_src, const void *art_img,
                               int active_slot, const bool occupied[R15_SLOT_PILL_COUNT],
                               bool is_favorite, const r15_row_view *rows, int row_count,
                               int selected_row);
void r15_draw_pause_screen(const char *title, const char *notice_line,
                           bool can_load, bool rewind_available,
                           bool fast_forward_active, bool has_cheats,
                           r15_row_fn row_cb, void *ud, int row_count,
                           int scroll_row, int selected_row);
void r15_draw_settings_screen(const char *title, const char *eyebrow,
                              const char *primary_label, bool can_clear,
                              const char *clear_label, bool can_reset,
                              const r15_row_view *rows, int row_count,
                              int scroll_row, int selected_row);
void r15_draw_doodle_screen(int active_tool, bool can_undo, bool has_ink, bool notes_mode);
void r15_draw_bar_card_screen(const char *title, const char *eyebrow,
                              const char *notice,
                              const r15_row_view *rows, r15_row_fn row_cb, void *ud,
                              int nrows, int scroll_row, int sel,
                              int max_visible,
                              const r15_bar_button *bar, int nbar);
/* 0..100 fills the bar. -1 centers the busy segment, -2 through -102 position it left to right. */
void r15_draw_progress_screen(const char *title, const char *message,
                              int percent, bool can_cancel);
void r15_draw_confirm_popup(const char *title, const char *message,
                            const char *yes_label, const char *no_label,
                            int lit, bool has_bg);

/* App-side 3DS adapters: accept ui_button_t + flist_t and ALWAYS call ui_card_mark_drawn(). */
typedef struct {
	int tab;                 /* R15_HOME_TAB_CONTINUE .. R15_HOME_TAB_SETTINGS */
	bool has_continue, continue_answered;
	int home_slot;
	void *cont_tex;          /* C3D_Tex* (256x192 subtex built inside r15_home_draw_live) or NULL */
	const char *cont_title;
	const char *cont_stamp;
	const char *cont_sys_id;
	const char *cont_save;
	uint32_t cont_saved;
} r15_home_live_state;
void r15_home_draw_live(const r15_home_live_state *st);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
void r15_continue_occupied(unsigned used);   /* the Continue check's occupied slots (home_continue.inc) */
#endif
void r15_continue_draw_live(const char *title, void *cont_tex, int active_slot,
                            const char *sys_id, const char *save_name, bool has_continue);

struct ui_button;
void r15_tag_bar_draw(const struct ui_button *bar, int nbar);
void r15_bar_card_draw(const void *flist, const char *title, const char *eyebrow,
                       const char *notice, const r15_row_view *rows, int nrows, int sel,
                       const struct ui_button *bar, int nbar);
void r15_bar_card_draw_cb(const void *flist, const char *title, const char *eyebrow,
                          const char *notice, int nrows, int sel,
                          r15_row_fn row_cb, void *ud,
                          const struct ui_button *bar, int nbar);
void r15_bar_card_draw_cb_max(const void *flist, const char *title, const char *eyebrow,
                              const char *notice, int nrows, int sel, int max_visible,
                              r15_row_fn row_cb, void *ud,
                              const struct ui_button *bar, int nbar);
uint32_t r15_bar_card_touch(const struct ui_button *bar, int nbar, bool has_notice,
                            int nrows, int *sel, uint32_t keys);
uint32_t r15_bar_card_touch_max(const struct ui_button *bar, int nbar, bool has_notice,
                                int nrows, int *sel, int max_visible, uint32_t keys);
/* Rail only: the key of the bar button under a point, or 0. Never touches rows or selection. */
uint32_t r15_bar_card_touch_rail(const struct ui_button *bar, int nbar, float x, float y);
/* On a progress card that shows Cancel (r15_draw_progress_screen with can_cancel): a tap on Cancel is B. */
uint32_t r15_progress_touch(uint32_t keys);

#endif

/* Dialog text on the bar card: words wrapped to the card's body font and row width, one page of rows at a time.
 * Every question, notice and help page uses these rows with its buttons on either side. */
enum { R15_DIALOG_LINES = 6, R15_DIALOG_LINE_CHARS = 64 };
typedef struct {
	char line[R15_DIALOG_LINES][R15_DIALOG_LINE_CHARS];
	int n, page, pages;
} r15_dialog_t;
float r15_dialog_text_width(void);                    /* room for a row's words */
float r15_dialog_measure(const char *s);              /* width of s as a row draws it */
/* Wraps text into rows of `stride` bytes: stores rows first..first+max-1 in out, returns the rows counted (at least
 * first+max when max rows were stored and more may follow). max < 0 counts every row and stores none. */
int r15_dialog_wrap(const char *text, char *out, int stride, int first, int max);
void r15_dialog_open(r15_dialog_t *d, const char *text);               /* page 0, pages counted */
void r15_dialog_goto(r15_dialog_t *d, const char *text, int page);
#ifdef __3DS__
void r15_dialog_draw(const r15_dialog_t *d, const char *title, const struct ui_button *bar, int nbar);
#endif

#ifdef __cplusplus
}
#endif

#endif /* BREADBOX_R15_SCREENS_H */
