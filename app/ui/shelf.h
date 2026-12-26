// BreadBox bookshelf home (room themes, theme.h theme_room_t). The shelf is a
// fixed layout: one bookcase in a room, a shelf per system plus Favorites,
// game boxes spine-out; the chosen box is pulled out, turned and held up.
// shelf.c is the controller (content, navigation, launch); shelf_scene.c
// paints the room, the bookcase, the boxes and the desk (artwork, like
// scene.c); components/shelf.inc composes the screens with the shared bar.
// Approved design: UI mock js/breadbox-r8.js, variant A (the hand).
#pragma once
#include "app_policy.h"
#include "ui_destination.h"
#include <stdbool.h>
#include <stddef.h>
#include <time.h>
#include <3ds.h>
#include "bb_system.h"
#include "theme.h"
#include "room.h"

#include "library_model.h"
#include <citro2d.h>
#include "ui_style.h"
#include "ui_fit.h"
#include "ui_marquee.h"
#define SHELF_TITLE BB_LIBRARY_TITLE
typedef bb_library_game shelf_box;
typedef bb_library_row shelf_row;
enum { SHELF_REGION_US, SHELF_REGION_PAL, SHELF_REGION_JP };
// Jewel case thickness (mm): North America / Japan one disc, PAL one disc, two or more discs.
#define SHELF_CASE_SINGLE 10.5f
#define SHELF_CASE_PAL 17.0f
#define SHELF_CASE_MULTI 25.0f
// Close-up: the row's tallest box fills about 200 px, a PS1 spine is 22 px.
// Spine edges and sizes sit on that scale's pixel grid (lay_out), so a
// settled camera shows every spine at whole pixels.
#define SHELF_CLOSE_PX 200.0f
#define SHELF_CLOSE_MAX 1.6f

enum { SHELF_ALL, SHELF_ONE };

enum { SHELF_SORT_AZ=BB_LIBRARY_SORT_AZ, SHELF_SORT_RECENT=BB_LIBRARY_SORT_RECENT, SHELF_SORT_MOST=BB_LIBRARY_SORT_MOST, SHELF_SORTS=BB_LIBRARY_SORTS };

typedef struct {
	shelf_row *rows;
	int nrows;
	float row_gap, case_w, case_top;
	// navigation and motion (seconds, slots)
	float t;
	int level, row;          // SHELF_ALL / SHELF_ONE, the shelf in use
	int hsel;                // shelf picked in the all-shelves view
	float hcur, hcv;
	int sel[8];              // chosen box per shelf
	float cur, cv;           // camera position along the shelf (slot units)
	float zoom, zfrom, zto, zt0;
	float pull, pfrom, pto, pt0, pdur;
	int prow, pidx;          // the pulled box
	bool arm;                // take the box out once the shelf settles
	float last_move, play_t0;
	int sort, total;
	char last_title[SHELF_TITLE];
	const char *notice;      // one-line card notice ("Collection updated")
	float notice_t;
	int side, turn_from;     // the box in the hand: 0 front, 1 spine, 2 back, 3 the open edge (L / R, round and round)
	int turn_steps;          // the turn from turn_from to side, in quarters: + R, - L (2 / -2: the back to the front)
	float turn_t0;
	int rev;                 // the take-out (1) or put-back (2) under way played backwards from rev_t (s)
	float rev_t;
	bool sped;              // the rest of a take-out at 1.5x
	int turn_queued;        // L / R pressed during the lift or a turn, added up (-2..2): turned once the box is still
	bool turn_home;         // Front pressed during a turn: back to the front once it is still
	unsigned layout;         // changes whenever the boxes move (shelf_scene rebuilds its far shelves)
} shelf_view;


void shelf_draw_with_cover_status(const shelf_view *view);
void shelf_log_leave(const shelf_view *view,int result);
bool shelf_present_scan_error(void);

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* Save Slots: the game card's slot leaves with the path the shelf hands back (*slot: the chosen pill, else 0 = the Active
 * slot); set only when a game is handed back. */
#define SHELF_SLOT_OUT , unsigned *slot
#define SHELF_SLOT(x) , (x)
/* a game handed back: its card's slot with it, marked as the card's start (0x20: BBP_LAUNCH_CARD) */
#define SHELF_SLOT_HANDED(slot) (*(slot) = shelf_card_slot() | 0x20u)
unsigned shelf_card_slot(void);
#else
#define SHELF_SLOT_OUT
#define SHELF_SLOT(x)
#define SHELF_SLOT_HANDED(slot) ((void)0)
#endif
int shelf_run(char *path, size_t cap SHELF_SLOT_OUT);
int shelf_run_destination(char *path, size_t cap, const ui_destination *entry SHELF_SLOT_OUT);
const void *shelf_picked(void);
void shelf_release(void);
void shelf_kept_colors_seat(void);   // at launch, after the menu textures are free
// A game of `s` was just played (path as launched): the next shelf_run opens that game's shelf
// with the game selected, never the shelf the camera was left at.
void shelf_played(const bb_system_t *s, const char *path);
void shelf_show(const bb_system_t *s, const char *path);   // the same, and the Collection opens on that game (dev remote)
void shelf_new_visit(void);   // the player chose Collection in the Room: the next shelf_run opens on the systems
void shelf_continue_visit(void);  // Home Continue returns to the resumed game
void shelf_build_now(void);   // the shelves from the library now (the first visit then opens without that wait)
// The Library inside a room's bookcase (room file with a case): one scene with the room.
// shelf_preload_step() builds what the Library needs, one part per call (the shelves,
// the spine atlases, the hands), so opening it never waits; true once all is there.
bool shelf_preload_step(void);
void shelf_preload_end(bool stay_in_menu);
void shelf_library_changed(void);
bool shelf_wall_pose(room_pose *out);   // the bookcase's wall view now (false: not in a room / not built)

// shelf_scene.c
const shelf_box *shelf_pulled_box(const shelf_view *v);
void shelf_scene_top(const shelf_view *v);
#ifdef __3DS__
void shelf_art_options(shelf_view *, const bb_system_t *, const bb_catalog_item *, void (*)(void *));
#endif
void shelf_scene_preview(int face, const uint8_t *pixels, bool automatic);
void shelf_scene_art_changed(void);
void shelf_scene_bottom(const shelf_view *v);
void shelf_scene_backdrop(bool bottom);      // other menus in a room theme
void shelf_scene_desk(void);                 // the list looks' Continue postcard: the desk's colour, bottom screen
// The room's bottom screen: the desk and one paper index card (UI mock R9/R10).
// Data only; every place of the room fills one (home.inc) and this draws it.
#define SHELF_CARD_ROWS 6
typedef struct { const char *label, *value; bool on, star; u8 icon; } shelf_card_row;   // icon: a UI_ICON_* in the margin
typedef struct {
	const char *title, *hint;      // the big line, the small line at the bottom
	shelf_card_row row[SHELF_CARD_ROWS];
	int nrows;
	bool list;                     // rows to pick from (big names, counts) instead of label / value fields
	u8 page, pages;                // page dots on the foot line, right (pages > 1): page 1..pages is filled
} shelf_card;
void shelf_scene_card(const shelf_card *c);
float shelf_scene_line_width(const char *s);   // a card line's width at its size (what fits UI_ROOM_TEXT_R - UI_ROOM_TEXT_X)
// The cold start's picture on the top screen (k 0..1): the room fades up out of the dark, the lamp first.
float bb_library_strip_length(const shelf_row *row);
float shelf_scene_strip_position(const shelf_row *row,float x);
int shelf_scene_strip_hit(const shelf_view *v, float x, float y);   // box under a strip touch, -1
float shelf_scene_category_scroll(void);
int shelf_scene_card_hit(const shelf_view *v, float x, float y);    // catalogue row, -1
#include "letter_strip.h"
// the letters written on the Room game card: those with games, a window of `shown` from `from` round `cur`
typedef struct { int n, cur, from, shown; int letter[BB_LETTERS], game[BB_LETTERS]; } shelf_card_letters_t;
bool shelf_card_letters_on(const shelf_view *v);   // the Room game card shows its letters (shelf_card.c)
bool shelf_card_letters(const shelf_view *v, ui_text_fn text);   // draws them (card coordinates): shown?
int shelf_card_facts(const shelf_box *b, time_t now, char lines[2][UI_ROOM_FACTS_MAX]);   // "Played 12 h 30 min", "Last played Nov 18": how many
int shelf_card_facts_shown(const shelf_box *b, time_t now, const char **one, const char **two);   // the same, formatted once per change
const ui_marquee_t *shelf_card_title(const shelf_view *v);   // the selected game's title line (ui_marquee.h), measured on a change
void shelf_card_title_draw(const shelf_view *v, ui_text_fn text);
bool shelf_card_details(const shelf_view *v, ui_text_fn text, const char *note, u32 note_ink);   // true if the notice takes the stamp's line
int shelf_card_letter_hit(const shelf_view *v, float x, float y);   // a letter under a touch (card coordinates): its first game, -1
void shelf_card_sketch(const shelf_view *v);   // the row's games as one-line bars on the game card
int shelf_room_letter_hit(const shelf_view *v, float x, float y);   // the game card's letter strip: that letter's first game, -1
bool shelf_r15_draw_bottom(const shelf_view *v) __attribute__((weak));
u32 shelf_r15_touch(shelf_view *v, u32 k, void (*draw_top)(void *)) __attribute__((weak));
int shelf_r15_card_keys(shelf_view *v, u32 *kp, u32 *heldp, void (*draw_top)(void *)) __attribute__((weak));
bool shelf_r15_rescan_held(const shelf_view *v) __attribute__((weak));   // a held touch on the wall's Rescan tab only
void shelf_borrow_rows(void (*call)(void *), void *ud);   // run call with the shelf's rows kept (shelf_release leaves them)
bool shelf_rows_borrowed(void);
void shelf_scene_frame(const shelf_view *v);  // after covers_pump(): spine baking at the next frame start
void shelf_scene_release(void);
void shelf_scene_grain_release(void);   /* game launch only, after the library index drained */
bool shelf_scene_prepare(void);              // the spine atlases and the desk's textures
bool shelf_scene_wall_pose(const shelf_view *v, room_pose *out);
bool shelf_scene_in_room(void);               // the room is loaded with its bookcase (else no Library: shelf_run leaves)
void shelf_scene_begin(const shelf_view *v, bool returning);  // the Library comes on (shelf_run)
extern bool shelf_scene_launch_settled;   // the launch used the visible spines in their final state
extern bool shelf_scene_launch;   // the Library was left for a game (not for Home): its shelf is kept for the return
bool shelf_scene_settled(const shelf_view *v);   // the Room shelf's visible spines all final (no frame submitted; may upload a texture: GPU right needed)
bool shelf_scene_prime(const shelf_view *v);   // prepare visible spines behind the held LCD frame
bool shelf_scene_hands(void);                // the 3D hands hold the box (room theme with hands.bbh)
bool shelf_scene_case_ready(const shelf_view *v);   // the chosen box's cover, back and case texture are made (A waits for it)
float shelf_scene_launch_seconds(const shelf_view *v);   // Play to the game: the case opening, then black
// the hands' clip length for the box (action "pick" / "putback"; dflt without hands)
float shelf_scene_clip_seconds(const shelf_view *v, const char *action, float dflt);
// Enqueue the owned kept-box read before longer Continue metadata probes.
void shelf_restore_request(void);

#if defined(BB_UI_FIXTURES) || defined(BB_UI_TRACE_HOST)
void shelf_scene_library_targets(const shelf_view *v);
#endif
#ifdef BB_UI_FIXTURES
void shelf_scene_ready_report(const shelf_view *v, char *out, size_t cap);   // the visible spines at a return's uncover
#endif
