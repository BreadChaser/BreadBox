#include "bb_loading.h"
#include "ui_trace_views.h"
/* BreadBox bookshelf controller (room themes): content, navigation, motion and
 * launch. Painting is shelf_scene*.c; the screens are components/shelf.inc.
 * Motion follows the approved mock (js/breadbox-r8.js) step for step: a
 * spring-damped camera along the shelf, a box that comes out by itself when
 * the shelf settles, a shared, eased dolly between all shelves and one shelf. */
#include "app_policy.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "theme.h"
#include "app_paths.h"
#include "app_log.h"
#include "app_config.h"
#include "settings_ui.h"
#include "bb_platform.h"
#include "platform_video.h"
#include "app_input.h"
#include "ui_pause.h"
#include "ui.h"
#include "page_turn.h"
#include "page_present_alias.h"
#include "library.h"
#include "covers.h"
#include "uisound.h"
#include "playlog.h"
#include "games_dir.h"
#include "app_main.h"
#include "bb_settings.h"
#include "bb_update.h"
#include "home_presentation.h"
#include "bb_registry.h"
#include "bb_index.h"
#include "devtools.h"
#include "shelf.h"
#include "collection_search.h"
#include "bb_card_postcards.h"
#include "library_model.h"
#include "cold_code.h"
#include "list_look.h"
#include "shelf_geometry.h"
#include "shelf_input.h"
#include "covers_match.h"
#include "safefile.h"
#include "bb_datapack.h"
#include "ui_motion.h"
#include "ui_follow.h"
#include "doodle.h"
#include "bb_after_game.h"
#include "shelf_color_cache.h"
#include "shelf_colors.h"
#include "shelf_workers.h"
#include "home_image.h"

#define DT (1.0f / 120)
#define SLOT_X0 40.0f       // first spine edge on every shelf, mm
#define ROW_GAP_MIN 180.0f  // board to board, mm (the mock's three shelves)
#define CASE_W_MIN 640.0f
#define MAX_ROWS 8

static shelf_view view;
static const ui_destination *entry_scene BB_LATE_BSS;   // borrowed only during one synchronous present
static shelf_row rows[MAX_ROWS];
static shelf_box *boxes;
static int nboxes, box_capacity;
static unsigned generation;
static bool favorite_rebuild_pending;

const void *shelf_picked(void) { return NULL; }

static float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static float ease(float x) { return ui_motion_ease(x); }
static float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static float rnd(int i) { float x = sinf(i * 127.1f + 311.7f) * 43758.5453f; return x - floorf(x); }

static BB_MENU_CODE void lay_out_row(int r, bool keep_scale)
{
	shelf_row *row = &rows[r];
	bb_library_sort(row, view.sort);
	row->hmax = 0;
	for (int i = 0; i < row->n; i++) row->hmax = fmaxf(row->hmax, row->box[i].h);
	if (!keep_scale) row->s = row->hmax > 0 ? fminf(SHELF_CLOSE_MAX, SHELF_CLOSE_PX / row->hmax) : SHELF_CLOSE_MAX;
	const float s = row->s;
	float x = SLOT_X0;
	for (int i = 0; i < row->n; i++) {
		shelf_box *b = &row->box[i];
		float gap = 1.2f + rnd(r * 50 + i) * 1.6f;
		// whole close-up pixels: left edge, thickness and height
		float left = roundf((x + gap) * s) / s;
		b->t = fmaxf(1, roundf(b->t * s)) / s;
		b->h = roundf(b->h * s) / s;
		b->x = left + b->t / 2;
		x = left + b->t;
	}
	row->hmax = 0;   // now on the grid too
	for (int i = 0; i < row->n; i++) row->hmax = fmaxf(row->hmax, row->box[i].h);
	row->end = x;
}

static void lay_out(void)
{
 float maxh = 0, end = CASE_W_MIN - 60;
 for (int r = 0; r < view.nrows; r++) {
  lay_out_row(r, false);
  maxh = fmaxf(maxh, rows[r].hmax);
  end = fmaxf(end, rows[r].end);
 }
	view.row_gap = maxh + 43 > ROW_GAP_MIN ? maxh + 43 : ROW_GAP_MIN;
	view.case_w = end + 60;
	view.case_top = view.nrows * view.row_gap;
	for (int r = 0; r < view.nrows; r++)
		rows[r].base = (view.nrows - 1 - r) * view.row_gap;
	view.layout++;
}

// After play or a catalog rebuild, keep the return target by system and catalog path.
// Use the systems wall until that shelf publishes. Clear the target on player navigation,
// a settled scan without it, or a failed scan. Later builds keep the chosen box by key.
static struct { const bb_system_t *sys; char *path; bool open; unsigned scans; } ret BB_LATE_BSS;   // path: heap, a 512 byte static would not fit the late zeroed window
// the game a shelf started: its system and catalog path (the path a system reports back can differ: a disc list)
static const bb_system_t *launched_sys;
static char launched_path[512];
static void return_set(const bb_system_t *s, const char *path, bool open, unsigned scans)
{
	ret.sys = s; ret.open = open; ret.scans = scans;
	free(ret.path);
	ret.path = strdup(path ? path : "");   // out of memory: no path, the shelf returns to the system
}
// The path goes with it: a copy made after a game split the Old 3DS's largest free block for the next game.
static BB_MENU_CODE void return_clear(void) { ret.sys = NULL; free(ret.path); ret.path = NULL; }
static u64 view_place(void)   // where the player is: a key that changes any of it ends a pending return
{
	return (u64)view.level << 48 | (u64)view.hsel << 40 | (u64)view.row << 32 | (u64)view.sort << 24 |
	       (u32)(view.nrows ? view.sel[view.row] : 0);
}
static int row_of(const bb_system_t *s, int fallback)
{
	for (int r = 0; r < view.nrows; r++) if (rows[r].system == s) return r;
	return fallback < view.nrows ? fallback : view.nrows - 1;
}
// Each shelf's chosen box, by system, also while that shelf is missing from a build.
static const bb_system_t *sel_sys[MAX_ROWS];
static int sel_box[MAX_ROWS], nsel;
static bool sel_clamped[MAX_ROWS], list_unseen;   // list_unseen: rebuilt, not yet presented (shelf_unseen_keys)
static char sel_key[MAX_ROWS][sizeof(((shelf_box *)0)->key)];
static void sel_remember(const bb_system_t *s, int box, const char *key)
{
 int i;
 for (i = 0; i < nsel; i++) if (sel_sys[i] == s) break;
 if (i == nsel) { if (nsel == MAX_ROWS) return; sel_sys[nsel++] = s; }
 sel_box[i] = box;
 snprintf(sel_key[i], sizeof(sel_key[i]), "%s", key);
}
static int sel_recall(const bb_system_t *s)
{
	for (int i = 0; i < nsel; i++) if (sel_sys[i] == s) {
  for (int r = 0; r < view.nrows; r++) if (rows[r].system == s)
   for (int k = 0; k < rows[r].n; k++)
    if (sel_key[i][0] && !strcmp(rows[r].box[k].key, sel_key[i])) return k;
  return sel_box[i];
 }
	return 0;
}
static void sel_capture(int r)
{
	// A partial catalog's temporary clamp is not a new player choice.
	int edge = rows[r].n ? rows[r].n - 1 : 0;
	if (!sel_clamped[r] || view.sel[r] != edge)
		sel_remember(rows[r].system, view.sel[r], rows[r].n ? rows[r].box[view.sel[r]].key : "");
}
// Reserve the smallest complete shelves first if the full catalog does not fit.
// The star copies share this allocation. Every published game can be starred without moving a box.
static int reserve_boxes(void)
{
 const bb_system_t *order[BB_MAX_SYSTEMS];
 int sizes[BB_MAX_SYSTEMS], total=0;
 int n=(int)bb_system_display_order(order,BB_MAX_SYSTEMS,true);
 for(int i=0;i<n;i++) {
  int size=bb_system_library_count(order[i]), j=i;
  total+=size;
  while(j && sizes[j-1]>size){sizes[j]=sizes[j-1];j--;}
  sizes[j]=size;
 }
 // No pointers into the old block survive selection and colour capture.
 for(;;) {
  int want=total?2*total:1;
  if(boxes && box_capacity==want)return total;
  free(boxes);
  boxes=calloc(want,sizeof(*boxes));
  box_capacity=boxes?want:0;
  if(boxes)return total;
  view.notice="Low memory. Some shelves are hidden."; view.notice_t=view.t;
  if(!n)return 0;
  total-=sizes[--n];
 }
}

static void build(void)
{
	favorite_rebuild_pending=false; // this build satisfies any deferred Favorite geometry
	// The set of shelves can change between builds: after a game the other systems' libraries are
	// still loading. Keep the current shelf, each shelf's chosen box (also of a shelf missing for a
	// while) and the pulled box by system, never by position (a PlayStation game used to come back
	// on the Game Boy Advance shelf).
	search_restore(&view);
	int nkeep = view.nrows;
	for (int r = 0; r < nkeep; r++) if (rows[r].box) sel_capture(r);
	const bb_system_t *row_sys = nkeep ? rows[view.row].system : NULL, *hsel_sys = nkeep ? rows[view.hsel].system : NULL,
		*prow_sys = nkeep && view.prow < nkeep ? rows[view.prow].system : NULL;
	int keep_row = nkeep ? view.row : -1, keep_hsel = view.hsel, keep_prow = view.prow;
	bb_catalog_item open_item = {0};   // the open shelf's chosen game, by its catalog path (rows change in a build)
	if (row_sys && view.level == SHELF_ONE && rows[view.row].n)   // Favorites has no system of its own
		bb_library_item(row_sys, rows[view.row].box[view.sel[view.row]].row, &open_item);
	// The library as it is before it is read: a publication during the build (the index worker) leaves it stale, so
	// the next poll builds again. Taken after the build, a GBA list published mid-build was never shown (2026-11-27).
	const unsigned key = library_key();
	shelf_colors_remember(boxes, nboxes);   // the colours learnt so far stay with their games
 int available=reserve_boxes();
 if(!boxes) {
  nboxes=view.total=view.nrows=view.row=view.hsel=view.prow=0;
  view.level=SHELF_ALL; view.pull=view.pto=0;
  search_reset();shelf_library_changed();
  return;
 }
 nboxes=bb_library_build(rows,MAX_ROWS,boxes,box_capacity,available,&view.nrows,&view.total,
  view.last_title,sizeof(view.last_title),shelf_geometry_fill);
	shelf_colors_apply(boxes, nboxes);
	lay_out();
	if (nkeep) {
		for (int r = 0; r < view.nrows; r++) view.sel[r] = sel_recall(rows[r].system);
		view.row = row_of(row_sys, keep_row);
		view.hsel = row_of(hsel_sys, keep_hsel);
		if (view.hsel != keep_hsel) view.hcur = view.hsel;   // same shelf, new position: no glide
		view.prow = row_of(prow_sys, keep_prow);
		if (view.level == SHELF_ONE && row_sys && row_of(row_sys, -1) < 0) {   // its system is read in again
			view.level = SHELF_ALL; view.zoom = view.zfrom = view.zto = 0; view.zt0 = -10; view.arm = false;
			if (!ret.sys)
				return_set(row_sys, open_item.path[0] ? open_item.path : row_sys == launched_sys ? launched_path : "",
				           true, bb_index_scans());
		}
	}
	for (int r = 0; r < view.nrows; r++) {
		sel_clamped[r] = view.sel[r] >= rows[r].n;
		if (view.sel[r] >= rows[r].n) view.sel[r] = rows[r].n ? rows[r].n - 1 : 0;
		if (view.sel[r] < 0) view.sel[r] = 0;
	}
	view.rows = rows;
	if (view.pull > 0 && (view.prow >= view.nrows || view.pidx >= rows[view.prow].n)) view.pull = view.pto = 0;
	generation = key;
	search_rebuilt(&view);
}

// Keep the system rows, cover hints and spine cells. Removing a Favorite
// while looking at that row must also keep the scale of its baked spines.
static BB_MENU_CODE void refresh_favorites(void)
{
 shelf_row *fav = &rows[0];
 if (view.row != 0) sel_capture(0);
 shelf_colors_remember(fav->box, fav->n);
 nboxes = bb_library_favorites(fav, boxes, view.total, box_capacity);
 shelf_colors_apply(fav->box, fav->n);
 lay_out_row(0, view.row == 0);
 if (view.row != 0) view.sel[0] = sel_recall(NULL);
 if (view.sel[0] >= fav->n) view.sel[0] = fav->n ? fav->n - 1 : 0;
}

static void pull(float to, float dur) { view.pfrom = view.pull; view.pto = to; view.pt0 = view.t; view.pdur = dur > .05f ? dur : .05f; view.rev = 0; view.sped = false; }
// The take-out and the put-back run at the hands' clip lengths (squeezed they snap); any key
// during one acts at once without a cut: it reverses from where it is, or hurries the rest.
static float progress(void) { return view.pdur > 0 ? clampf((view.t - view.pt0) / view.pdur, 0, 1) : 1; }
static bool taking_out(void) { return view.pto == 1 && progress() < 1 && view.rev != 2; }
static bool putting_back(void) { return view.pto == 0 && view.pull > .002f && progress() < 1; }
/* A on a box: 0 not yet; 1 out without the hands; 2 out with them. The hands' file is read by the later thread and the menu thread never reads it (that was a 319 ms
 * frame): loaded, the take-out waits for the case's texture too (its budgeted frames: it is not baked in one frame when the hands draw); still loading, it waits for
 * the load up to UI_SHELF_HANDS_WAIT_S, then goes without and does not wait again in this menu (the load goes on in the background: the next box may use it). */
static BB_MENU_CODE int take_out_state(const shelf_row *wr, float waited)
{
	bool cover_ready = covers_takeout_ready(wr->box[view.sel[view.row]].cover) || waited > UI_SHELF_COVER_WAIT_S;
	if (!theme_is_room() || room_hands_failed()) return cover_ready ? 1 : 0;
	if (room_hands_loaded()) {
		if (shelf_scene_case_ready(&view) && cover_ready) return 2;
		return waited > UI_SHELF_HANDS_WAIT_S ? 1 : 0;
	}
	if (room_hands_late()) return cover_ready ? 1 : 0;
	if (waited <= UI_SHELF_HANDS_WAIT_S) return 0;
	room_hands_set_late();
	return 1;
}

// the cover of the box taken out: when its full-size picture is on screen, "cover full-res for hands: N ms" (0 = it was ready)
static struct { int cover1; u64 t0; } hands_cover BB_LATE_BSS;
static void take_out(bool requested)
{
	if (!ui_page_navigate(requested ? PAGE_BOX_OPEN : PAGE_BOX_AUTO) && requested) sfx_play(SFX_SELECT);   /* the box in the hand: its card turns in */
	view.prow = view.row; view.pidx = view.sel[view.row];
	hands_cover.cover1 = rows[view.row].box[view.sel[view.row]].cover + 1;
	hands_cover.t0 = svcGetSystemTick();
	view.side = view.turn_from = view.turn_steps = 0;
	view.turn_queued = 0; view.turn_home = false;
	pull(1, shelf_scene_clip_seconds(&view, "pick", 1.05f)); view.arm = false;
}
// the box in the hand is turning (shelf_input.h shelf_turn_side): the next turn waits for it
static bool turning(void) { return view.turn_steps && view.t - view.turn_t0 < UI_MOTION_TURN_S; }
// turn the box in the hand `steps` quarters (+ R, - L) from where it is
static void turn(int steps)
{
	if (!steps) return;
	view.turn_from = view.side;
	view.side = shelf_turn_side(view.side, steps);
	view.turn_steps = steps;
	view.turn_t0 = view.t;
	sfx_play(SFX_MOVE);
}
// go on toward `to` with a clip of `len` s already `at` s in: the clip and the pull both carry on
static void resume(float to, float len, float at)
{
	float was = view.pull;
	pull(to, len);
	float k = clampf(at / view.pdur, 0, 1), e = ease(k);
	view.pt0 = view.t - k * view.pdur;
	if (e < .999f) view.pfrom = (was - to * e) / (1 - e);   // lerp(pfrom, to, e) == was
}
static void put_back(float speed)
{
	hands_cover.cover1 = 0;
	ui_page_navigate(PAGE_BOX_BACK);   /* the box goes back: the shelf's card turns back in */
	view.turn_queued = false;
	if (taking_out()) {   // half way out: the same way back, from where it is
		float back = progress() * shelf_scene_clip_seconds(&view, "pick", 1.05f);
		pull(0, back / speed);
		view.rev = 1;
		view.rev_t = back;
		return;
	}
	float len = shelf_scene_clip_seconds(&view, "putback", .7f);
	if (view.pto == 1 && view.rev == 2 && progress() < 1) {   // a put-back taken back: on with it from there
		resume(0, len, view.rev_t * (1 - progress()));
		view.pdur /= speed; view.pt0 = view.t - (view.t - view.pt0) / speed;
		return;
	}
	pull(0, len / speed);
}
static void hurry(void)   // the rest of this take-out / put-back at 1.5x, from where it is
{
	if (view.sped) return;
	float k = progress();
	view.pdur /= 1.5f;
	view.pt0 = view.t - k * view.pdur;
	view.sped = true;
}
static void take_back_out(void)   // A during a put-back: it comes back out the way it went
{
	if (!ui_page_navigate(PAGE_BOX_RETAKE)) sfx_play(SFX_SELECT);
	if (view.rev == 1) {   // a take-out going back: forward again from where it is
		resume(1, shelf_scene_clip_seconds(&view, "pick", 1.05f), view.rev_t * (1 - progress()));
		return;
	}
	float back = progress() * shelf_scene_clip_seconds(&view, "putback", .7f);
	pull(1, back);
	view.rev = 2;
	view.rev_t = back;
}

static void step(float dt)
{
	shelf_view *w = &view;
	w->t += dt;
	ui_motion_settle(&w->cur, &w->cv, w->sel[w->row], UI_MOTION_SETTLE_RATE, dt);
	ui_motion_settle(&w->hcur, &w->hcv, w->hsel, UI_MOTION_SETTLE_RATE, dt);
	w->zoom = lerpf(w->zfrom, w->zto, ease((w->t - w->zt0) / UI_MOTION_CAMERA_S));   // the UI mock's walk up to a shelf
	w->pull = lerpf(w->pfrom, w->pto, ease((w->t - w->pt0) / w->pdur));
	// stop and it comes out by itself after UI_SHELF_AUTO_TAKEOUT_S (disabled: the case would come out
	// too quickly; the selected box only tips out, A takes it)
	if (UI_SHELF_AUTO_TAKEOUT_S > 0 && w->arm && w->level == SHELF_ONE && w->zoom > .99f && w->pto == 0 && w->pull < .002f &&
	    w->t - w->last_move > UI_SHELF_AUTO_TAKEOUT_S && fabsf(w->cur - w->sel[w->row]) < .03f && rows[w->row].n)
		take_out(false);
}

// The Room animates the camera while input follows the current list.
static void walk(float to)
{
	if (!theme_is_room()) view.zoom = to;
	view.zfrom = view.zoom; view.zto = to; view.zt0 = view.t;
}
static void open_shelf(int r)
{
	ui_page_navigate(PAGE_SHELF_OPEN);   /* the wall's card turns to the system's shelf card as the camera walks in */
	view.level = SHELF_ONE; view.row = r; view.cur = view.sel[r]; view.cv = 0;
	walk(1); view.arm = true; view.last_move = view.t + UI_MOTION_CAMERA_S;
}
static void to_all(void)
{
	ui_page_navigate(PAGE_SHELF_BACK);   /* and back to the wall's card */
	view.level = SHELF_ALL; view.hsel = view.row; view.hcur = view.row; view.hcv = 0;
	walk(0);
	log_printf("shelf: walk back row=%d selected=%d games=%d\n", view.row, view.sel[view.row], rows[view.row].n);
}

static float want_out = -1;   // when A asked for the selected box (-1: not)
static ui_follow follow BB_LATE_BSS, follow_back BB_LATE_BSS;   // the one repeat of that A (or of the B that puts it back), kept until the box is out (in); ui_follow.h
static int want_row, want_idx;   // which box it was
static void follow_off(void) { want_out = -1; ui_follow_cancel(&follow); ui_follow_cancel(&follow_back); }   // leaving the shelf's box screen: no repeat press is kept for later
// Restart the frame clock after a card, HOME or a dialog, preserving the stall rule.
static void clock_restart(u64 *last) { follow_off(); *last = svcGetSystemTick(); }
// Sleep and HOME are told by the system via the app-owned APT hook (shelf_home_stub.c).
// shelf_played: the game that just ended, as the system reports it, until the next visit begins (visit_begin)
static struct { const bb_system_t *sys; char path[512]; unsigned scans; } played;
// Navigation always belongs to the chosen shelf. B returns to the bookcase;
// choosing another shelf there is the deliberate way to change systems.
static void move(int d, int sound)
{
	shelf_row *r = &rows[view.row];
	if (!r->n) return;
	int i = view.sel[view.row] + d;
	i = i < 0 ? 0 : i >= r->n ? r->n - 1 : i;
	if (i == view.sel[view.row]) { view.cv = d < 0 ? -.7f : .7f; return; }   // the end: the shelf leans, silent
	if (view.pto == 1) put_back(1.5f);
	view.sel[view.row] = i; view.last_move = view.t; view.arm = true;
	sfx_play(sound);
}

static bool favorite_pending;
static void favorite(void)
{
	// Removing a held Favorite must finish its return before rebuilding the row.
	if (view.row == 0 && (view.pto == 1 || view.pull > .002f)) {
		if (view.pto == 1) put_back(1);
		favorite_pending = true; return;
	}
	shelf_row *r = &rows[view.row];
	if (!r->n) return;
	shelf_box *b = &r->box[view.sel[view.row]];
 if(!bb_library_favorite(boxes,nboxes,b))return;
 // A new catalog must still go through the publication drain.
 if(generation != library_key())favorite_rebuild_pending=true;
 else refresh_favorites();
	sfx_play(SFX_SELECT);
}

// the box a game was started from: launched_sys and launched_path, beside the pending return (ret)
// Opening Collection from Home shows the systems. A game started from a shelf or Continue comes back to its shelf.
static struct { bool launched_here : 1, shown : 1, fresh : 1; } visit;   // one byte: the data after it keeps its place
// A game that can't start says why, once, through the shared dialog.
// The game the list is on (the list themes play and set it up from the list: no box is taken out there).
static const shelf_box *chosen_box(void)
{
	return view.level == SHELF_ONE && rows[view.row].n ? &rows[view.row].box[view.sel[view.row]] : NULL;
}
#define SHELF_LAUNCH_TITLE "Can't start this game"
static void draw_top(void *unused);
static const char *launch_why;   // why the last launch() failed
static bool launch(char *path, size_t cap)
{
	const shelf_box *b = theme_is_room() ? shelf_pulled_box(&view) : chosen_box();
	launch_why = BB_LIBRARY_LAUNCH_GONE;
	if (!b) return false;
	bb_card_postcards_drain("Opening game", draw_top);
 int row=-1;
 bool ok=bb_library_launch(b,path,cap,&launch_why,&row);
	if (!ok) bb_card_postcards_clear();
	else {
		bb_catalog_item item = {0};
		bb_library_item(b->system, row, &item);
		launched_sys = b->system;
		snprintf(launched_path, sizeof(launched_path), "%s", item.path);
		visit.launched_here = true;
	}
	return ok;
}

static const ui_button_t *bar(int *count)
{
 static ui_button_t buttons[BB_LIBRARY_ACTIONS];
 int phase=view.level==SHELF_ALL ? BB_LIBRARY_SYSTEMS : !theme_is_room() ? BB_LIBRARY_LIST
  : view.pto==1 || view.pull>.002f ? BB_LIBRARY_HELD : BB_LIBRARY_GAMES;
 const char *primary=phase!=BB_LIBRARY_HELD ? NULL : favorite_pending ? "Returning..." : view.pto==0 ? "Take out"
  : progress()<1 ? (view.sped ? "Lifting..." : "Lift faster") : view.side ? "Front" : "Play";
 bool has_game = view.level != SHELF_ALL && rows[view.row].n;
 bool on = has_game && rows[view.row].box[view.sel[view.row]].fav;
 *count = bb_library_actions(phase, on, primary, buttons, BB_LIBRARY_ACTIONS);
 if (!has_game && phase != BB_LIBRARY_SYSTEMS) {
  *count = 1;   // Back
  if (phase == BB_LIBRARY_GAMES) buttons[(*count)++] = buttons[2];   // Sort
 }
 return buttons;
}

static void draw_top(void *unused);
#ifdef __3DS__
static u32 shelf_bar_input(u32 keys) { return (keys & KEY_TOUCH) ? shelf_r15_touch(&view, keys, draw_top) : keys; }
#else
static u32 shelf_bar_input(u32 keys) { int count; const ui_button_t *buttons = bar(&count); return ui_bar_input(buttons, count, keys); }
#endif

// A check that could not read part of the card says so once per check, through the shared dialog.
// Only a real read error: a slow or big card always finishes, and a memory limit keeps the games found before
// (bb_index.h). No counts: the player can't act on them.
static bool built, stats_stale;
static int stats_at;
// A return rebuild can wait for an in-flight cover read. Favorite/sort may
// rebuild the same catalog meanwhile; cancelling that wait must give its
// pause back, even though the generation now matches and no rebuild runs.
static bool cover_drain_pending;
static bool cover_drain(bool needed)
{
 if (!needed) {
  if (cover_drain_pending) covers_resume();
  cover_drain_pending=false;
  return false;
 }
 cover_drain_pending=true;
 return covers_stop();
}
// App-owned shelf_scene_launch_settled (read by spine_kept.c in BreadBox.elf).

// After a game: the played box's play time and date, once the index is back (no rebuild):
// found by its path (started from the shelf, the TV's Continue or remotely), 16 boxes a frame
static const bb_system_t *stats_sys;
static char stats_path[512];
static const char *bare(const char *p) { return strncmp(p, "sdmc:", 5) ? p : p + 5; }   // the same file either way
static void refresh_played(void)
{
	if (!stats_stale || !bb_index_complete()) return;
	for (int n = 0; n < 16 && stats_at < nboxes; n++, stats_at++) {
		shelf_box *b = &boxes[stats_at];
		bb_catalog_item item;
		if (!stats_sys || b->system != stats_sys || !bb_library_item(b->system, b->row, &item) || strcasecmp(bare(item.path), bare(stats_path))) continue;
		bb_library_key(b->system, &item);
		b->last = playlog_last(item.key);
		b->seconds = playlog_seconds(item.key);
		log_printf("shelf: %s played, last %lu, %lu s in all\n", b->title, (unsigned long)b->last, (unsigned long)b->seconds);
		for (int i = 0; i < nboxes; i++)   // its Favorites copy
			if (i != stats_at && boxes[i].system == b->system && boxes[i].row == b->row) { boxes[i].last = b->last; boxes[i].seconds = b->seconds; }
		stats_at = nboxes;
	}
	if (stats_at >= nboxes) stats_stale = false;
}
// the library has changed and settled: still a while, not still filling up after a game
static bool library_settled(int still)
{
	return still >= 30 && (bb_system_total() >= view.total || bb_index_complete());
}

static bool first_view_started;
static void first_view(void)
{
	if (first_view_started) return;
	first_view_started = true;
	view.level = SHELF_ALL; view.hsel = view.nrows > 1 ? 1 : 0; view.hcur = view.hsel;
	view.zoom = view.zfrom = view.zto = 0; view.zt0 = -10; view.pt0 = -10; view.pdur = 1; view.play_t0 = -10;
}
static void ensure_built(void)
{
 if(shelf_colors_restore(&view, boxes, nboxes, built, generation)){first_view();return;}
	if (!built || generation != library_key()) { build(); built = boxes != NULL; }
	first_view();
}
static int preload_step;   // 0 the shelves, 1 the spine atlases, 2 the hands, 3 all there
static bool preload_pause;
static u64 preload_waiting;
/* Quiet-frame preloading can span frames, but never owns a pause in a child menu. */
void shelf_preload_end(bool stay_in_menu)
{
 if(preload_pause && stay_in_menu)covers_resume();
 preload_pause=false;preload_waiting=0;
}
void shelf_library_changed(void){built=false;}
bool shelf_preload_step(void)
{
	static int still;
	int step = preload_step;
	static unsigned seen;
 if(room_pace_return_pending()){shelf_preload_end(true);return false;}

	// the library publishes system by system, game by game: build once it has been still a while
	unsigned key = library_key();
	still = key == seen ? still + 1 : 0;
	seen = key;
	if (shelf_colors_restore(&view, boxes, nboxes, built, generation)) {shelf_preload_end(true); if(step==0)preload_step = 1; return false; }   // back from a game: as they were
	refresh_played();
	if (step == 0 || (step == 3 && (!built || generation != key))) {   // the shelves, once the library index has settled
		if (!library_settled(still)) {shelf_preload_end(true);return false;}
		// Opening the GBA library drains the covers' worker (covers_library_begin), which on a cold card
		// sits in a download or a decode for seconds: 2621 froze the room 5.2 s on its first start. Ask it to stop
		// (never waits: the room goes on drawing); the shelves are built on the frame it has stopped.
		preload_pause=true;
		if (!covers_stop()) {
			if (!preload_waiting) preload_waiting = svcGetSystemTick();
			return false;
		}
		u64 t0 = svcGetSystemTick();
		ensure_built();
		u64 waited=preload_waiting ? t0-preload_waiting : 0;
		shelf_preload_end(true);
		log_printf("shelf: %d boxes on %d shelves built in %lu ms (%lu ms after the covers were asked to stop)\n", nboxes, view.nrows,
			(unsigned long)((svcGetSystemTick() - t0) / (SYSCLOCK_ARM11 / 1000)),
			(unsigned long)(waited / (SYSCLOCK_ARM11 / 1000)));
		if (step == 0) preload_step = boxes ? 1 : 0;
		return false;
	}
	if (step == 1) { if(theme_is_room())shelf_scene_prepare(); preload_step = 2; return false; }
	if (step == 2) { if (!theme_is_room() || room_hands_preload_step()) preload_step = 3; return false; }   // a part a frame
	return built && generation == library_key();
}
bool shelf_wall_pose(room_pose *out)
{
	if (!view.rows || !view.nrows) return false;   // the shelves' layout is kept while their boxes are given to a game
	return shelf_scene_wall_pose(&view, out);
}
BB_MENU_CODE void shelf_build_now(void)
{
 if (view.rows || boxes) return;
 build(); built = boxes != NULL;
}

static void draw_top(void *unused);
static void draw_bottom(void *unused);

// Back from a screen of its own: the key that closed it must not act here too.
static void settle_input(void)
{
	input_poll();
}

static const char *sort_names[SHELF_SORTS] = { "Sorted A to Z", "Recently played first", "Most played first" };

void shelf_played(const bb_system_t *s, const char *path)
{
	played.sys = s; played.scans = bb_index_scans();   // a scan finished after this one knows what the game left
	snprintf(played.path, sizeof(played.path), "%s", path ? path : "");
	stats_sys = s;   // its box's play time, wherever it was started from (refresh_played)
	snprintf(stats_path, sizeof(stats_path), "%s", path ? path : "");
	stats_at = 0;
	stats_stale = true;
}
void shelf_show(const bb_system_t *s, const char *path) { shelf_played(s, path); visit.shown = true; }   // the dev remote: open on this game
void shelf_new_visit(void) { visit.fresh = true; }   // the player chose Collection in the Room
BB_MENU_CODE void shelf_continue_visit(void) { visit.shown = true; }

#define SHELF_RETURN_MAX_TICKS (3ULL * SYSCLOCK_ARM11)
// While covered, wait for the return target and visible spines. Reveal the available art at the deadline.
#define SHELF_RETURN_ART_TICKS (SYSCLOCK_ARM11)
#define SHELF_RETURN_PARTIAL_TICKS (SHELF_RETURN_MAX_TICKS - SYSCLOCK_ARM11 / 2)

/* The active row can be ready while another adapter is still restoring its
 * catalog. The other rows determine the cubby layout and camera too. */
static BB_MENU_CODE bool shelf_adapters_final(void)
{
 for (unsigned i = 0; i < bb_system_count; i++) {
		const bb_shell_ops *ops = bb_systems[i]->shell;
		if (ops && ops->library_final && !ops->library_final()) return false;
	}
	return true;
}
static BB_MENU_CODE bool return_catalog_ready(void)
{
	// The shelf as it is published now has the same games as the one we left: showing it now shows what the
	// rescan will show (the colours come with the games), whatever the publication count says.
	if (shelf_colors_catalog_matches(&view, boxes, nboxes, generation)) return true;
	const bb_index_status_t status = bb_index_status();
	if (status == BB_INDEX_ERROR || status == BB_INDEX_LIMITED) return true;
	if (status == BB_INDEX_SCANNING || !bb_index_complete()) return false;
	return shelf_adapters_final();
}

static BB_MENU_CODE void return_place(shelf_view *v, int row, int at, bool open)
{
	v->row = v->hsel = v->hcur = row; v->hcv = 0;
	v->level = open ? SHELF_ONE : SHELF_ALL;
	if (at >= 0) v->sel[row] = at;
	v->cur = v->sel[row]; v->cv = 0;
	v->zoom = v->zfrom = v->zto = open ? 1 : 0; v->zt0 = -10; v->arm = false;
	return_clear();
}

// Once it is clear that the game won't appear, place the camera on what's available.
static void return_try(bool arriving, bool expired)
{
	if (!ret.sys) return;
	const bool current = generation == library_key();
	const bb_shell_ops *ops = ret.sys->shell;
	const bb_index_status_t ended = bb_index_status();
	const bool scanned = bb_index_scans() != ret.scans ||
	                     (arriving && ended != BB_INDEX_SCANNING && !bb_index_busy());
	const bool final = scanned && (ended == BB_INDEX_ERROR || ended == BB_INDEX_LIMITED ||
	                   (arriving && ended == BB_INDEX_IDLE) ||
	                   (current && (ops && ops->library_final ? ops->library_final() : bb_index_complete())));
	const bool fallback = final || expired;
	const int r = row_of(ret.sys, -1);
	if (!current || r < 0 || !rows[r].n) {
		if (fallback) return_place(&view, r >= 0 ? r : row_of(ret.sys, view.hsel), -1, false);
		return;
	}
	int at = -1;
	if (ret.open && ret.path && ret.path[0]) {
		for (int i = 0; i < rows[r].n && at < 0; i++) {
			bb_catalog_item item;
			if (bb_library_item(ret.sys, rows[r].box[i].row, &item) && !strcmp(item.path, ret.path)) at = i;
		}
		if (at < 0 && !fallback) return;
	}
	if (at < 0 && ret.open) {
		u32 newest = 0;
		for (int i = 0; i < rows[r].n; i++) if (rows[r].box[i].last > newest) { newest = rows[r].box[i].last; at = i; }
	}
	return_place(&view, r, at, ret.open);
}

// Home opens on systems. Return from a game, Continue or the dev remote opens on that game.
static bool visit_begin(void)
{
	bool returning = played.sys != NULL;
	if (played.sys) {   // a game ended: where it returns
		const bool mine = visit.launched_here && played.sys == launched_sys;
		return_set(played.sys, mine ? launched_path : played.path, visit.shown || (mine && !visit.fresh), played.scans);
		played.sys = NULL;
		ui_swap_enter();   // every return from a game: the picture appears on the first ready frame
	}
	if (ret.sys ? !ret.open : visit.fresh) {   // the systems screen, the returning system chosen
		int at = view.level == SHELF_ALL ? view.hsel : view.row;
		view.level = SHELF_ALL; view.row = view.hsel = view.hcur = ret.sys ? row_of(ret.sys, at) : at; view.hcv = 0;
		view.zoom = view.zfrom = view.zto = 0; view.zt0 = -10; view.arm = false;
	}
	want_out = -1;   // a box asked for in an earlier visit is not taken out in this one
	room_hands_late_clear();   // this visit's first box may wait for the hands again
	ui_follow_cancel(&follow);
	ui_follow_cancel(&follow_back);
	visit.launched_here = visit.shown = visit.fresh = false;
	if (!returning) return_try(false, false);
	return returning;
}

static BB_MENU_CODE int shelf_publications(bool launching,bool *publication_changed,bool refresh_requested,
                                          bool *hands_ready,bool *remote_settings,u64 *last,u64 logic0,bool returning,
                                          bool allow_partial)
{
		// Every visit follows publication, including a scan started in the room.
		// Let a cold shelf pick up new lists twice a second, with the box put back.
		bool published = bb_index_poll(true);
        (*publication_changed) |= published; // Adapter presentation can finish after shared counts stop changing.
		if(refresh_requested && bb_index_status()!=BB_INDEX_SCANNING && view.notice && !strcmp(view.notice,"Checking collection...")) {
			view.notice=(bb_index_status() == BB_INDEX_ERROR) ? NULL : "Collection checked";view.notice_t=view.t;   // an early stop has its card
		}
		if (!returning && !launching && view.pull < .002f && shelf_present_scan_error()) {
			if (!aptMainLoop() || !gspHasGpuRight()) return 0;   // closed inside the card: no more drawing
			settle_input(); clock_restart(last);
		}
		if (covers_home_frame()) { clock_restart(last); return -2; }   // HOME: held back while the covers use the network (as at Home)
		u64 l1 = svcGetSystemTick();
		if (dev_tick(false)) return 3;
		if (dev_ui_take() == DEV_UI_SETTINGS) *remote_settings = true;
		int saves = bb_platform_saves(BB_SAVES_MENU);   // the last game's save could not be written: ask
		if (saves == BB_SAVES_CLOSE) return 0;
		if (saves == BB_SAVES_SUSPENDED) { follow_off(); return -2; }
		if (saves == BB_SAVES_ASKED || saves == BB_SAVES_WAITING) { settle_input(); clock_restart(last); }
		// the library changed: the shelves again, once the covers' worker has paused (never
		// waited for here: it may be in a download, a stalled frame of half a second)
		static unsigned seen_key, still;
		static u64 partial_at BB_LATE_BSS;
		// A rescan publishes the sorted catalog in batches after the index count
        // has settled. Keep the prior shelf until publication goes quiet.
        still = !published && library_key() == seen_key ? still + 1 : 0;
		seen_key = library_key();
		bool partial = !bb_index_complete() && bb_index_busy() &&
		               logic0 - partial_at >= SYSCLOCK_ARM11 / 2;
		u64 l2 = svcGetSystemTick();
		if(theme_is_room())room_scene_library_follow(false);   // the bookcase follows the library here too
		u64 l3 = svcGetSystemTick();
		shelf_colors_restore(&view, boxes, nboxes, built, generation);
		shelf_colors_covers_changed(boxes, nboxes);
		refresh_played();
		u64 l4 = svcGetSystemTick();
		if (l4 - logic0 > SYSCLOCK_ARM11 / 125)   // over 8 ms: which part (the pace line only says "logic")
			log_printf("shelf: logic %.1f ms: library %.1f, remote %.1f, bookcase %.1f, played %.1f\n", (l4 - logic0) * 1000.0 / SYSCLOCK_ARM11,
				(l1 - logic0) * 1000.0 / SYSCLOCK_ARM11, (l2 - l1) * 1000.0 / SYSCLOCK_ARM11, (l3 - l2) * 1000.0 / SYSCLOCK_ARM11, (l4 - l3) * 1000.0 / SYSCLOCK_ARM11);
		if (!returning && theme_is_room() && !(*hands_ready)) {
			u64 h0 = svcGetSystemTick();
			bool still_shelf = view.pull < .002f && view.pto == 0 && fabsf(view.cv) < .3f && fabsf(view.zoom - view.zto) < .002f;
			// a still shelf has time to spare; on the Old 3DS 1 ms: with the chosen box's case being
			// made (warm_case, ~1.5 ms) 3 ms took its 4 ms drawing + 7.5 ms GPU past the frame (33 ms)
			room_hands_prepare_ms(still_shelf && g_new3ds ? 3 : 1);
			(*hands_ready) = room_hands_preload_step();
			room_pace_add(ROOM_PACE_PRELOAD, svcGetSystemTick() - h0);
		}
		const bool rebuild = (search_results() || (view.pull < .002f && view.pto == 0)) && want_out < 0 && !launching &&
		                     (*publication_changed || generation != library_key()) &&
		                     (allow_partial || returning || partial || library_settled(still));
		if (returning) cover_drain_pending=false;   // the first presented frame releases the pause
		if (cover_drain(rebuild)) {
			// the covers' slots point at the old list: let them go. Not covers_reset(): that is the
			// user's rescan (Y), it forgets the database's misses and writes them to the SD card on
			// this thread (174 ms in Azahar, once after every game)
			u64 t0 = svcGetSystemTick();
			if (!covers_library_try_begin()) return -2;
			covers_library_end();
			build(); (*publication_changed)=false; favorite_rebuild_pending=false; follow_off(); list_unseen = true;   // no row input (and no A kept for the old list) until one frame of the new list is out
			partial_at=logic0;
			if (returning) cover_drain_pending=false;
			else cover_drain(false);
			if(refresh_requested){view.notice="Collection updated";view.notice_t=view.t;}
			log_printf("shelf: the library changed (%u games), shelves made again in %.1f ms\n", (unsigned)bb_system_total(),
				(svcGetSystemTick() - t0) * 1000.0 / SYSCLOCK_ARM11);
		}
		if (!returning) return_try(false, false);   // an open shelf can disappear during a rescan
 return -1;
}

static PSX3D_COLD u32 shelf_touch(u32 k)
{
#ifndef __3DS__
		if (k & KEY_TOUCH) {
			touchPosition tp;
			hidTouchRead(&tp);
			if (tp.py < BAR_TOP) {
				int hit;
				if (view.level == SHELF_ONE) {   // a box, a letter (-2: one without games), else the card: A
					hit = theme_is_room() ? shelf_scene_strip_hit(&view, tp.px, tp.py) : list_look_library_hit(&view, tp.px, tp.py);
					if (hit == -1 && theme_is_room()) hit = shelf_room_letter_hit(&view, tp.px, tp.py);
					if (hit >= 0 && hit != view.sel[view.row]) {
						if (view.pto == 1) put_back(1.5f);
						view.sel[view.row] = hit; view.last_move = view.t; view.arm = true;
						k = ui_moved(k);   // a tap on another game with A: the move only
					} else if (theme_is_room() ? hit == -1 : hit >= 0 && list_look_library_in_rows(&view, tp.py)) k |= KEY_A;   // the Room's card; a list's chosen row again
				} else if (view.level == SHELF_ALL && (hit = (theme_is_room()?shelf_scene_card_hit(&view,tp.px,tp.py):list_look_library_hit(&view,tp.px,tp.py))) >= 0) {
					if (hit == view.hsel) k |= KEY_A; else { view.hsel = hit; k = ui_moved(k); }
				}
			}
		}
#endif
 return k;
}

static PSX3D_COLD int shelf_system_keys(u32 k,u32 held,shelf_repeat *repeat,shelf_hold *rescan_hold,bool *refresh_requested)
{
			shelf_browse_step(repeat, 0, 0, view.t);
			const int was_hsel = view.hsel;
			if (k & (KEY_UP | KEY_LEFT | KEY_CPAD_UP | KEY_CPAD_LEFT)) {
				if (view.hsel > 0) { view.hsel--; sfx_play(SFX_MOVE); } else view.hcv -= .7f;
			}
			if (k & (KEY_DOWN | KEY_RIGHT | KEY_CPAD_DOWN | KEY_CPAD_RIGHT)) {
				if (view.hsel < view.nrows - 1) { view.hsel++; sfx_play(SFX_MOVE); } else view.hcv += .7f;
			}
			if (view.hsel != was_hsel) k = ui_moved(k);   // a step with A: the move only
			if (k & KEY_A) { open_shelf(view.hsel); sfx_play(SFX_SELECT); }
			if (k & KEY_B) {
				ui_page_navigate(PAGE_COLLECTION_BACK);
				sfx_play(SFX_BACK);
				return 4;
			}
			if (k & KEY_X) {
				view.sort = (view.sort + 1) % SHELF_SORTS; build();
				view.notice = sort_names[view.sort]; view.notice_t = view.t; sfx_play(SFX_SELECT);
			}
			// Rescan is a deliberate hold, including a held touch on its existing tab.
			if(k & KEY_Y){view.notice="Hold Y to rescan";view.notice_t=view.t;}
			u32 rescan_keys = held | (k & KEY_Y);
#if BB_DEV_REMOTE
            extern bool dev_collection_rescan_held(void) __attribute__((weak));
            if(dev_collection_rescan_held && dev_collection_rescan_held())rescan_keys|=KEY_Y;
#endif
			if (held & KEY_TOUCH) rescan_keys |= shelf_r15_rescan_held ? (shelf_r15_rescan_held(&view) ? KEY_Y : 0) : (shelf_bar_input(KEY_TOUCH) & KEY_Y);
			if (shelf_hold_action(rescan_hold, (rescan_keys & KEY_Y) != 0, view.t)) {
				if(!covers_stop_wait()){covers_resume();return -1;} covers_reset();
				shelf_colors_forget(&view, boxes, nboxes);
				bb_games_dir_retry();
				library_result loaded=library_load_result(g_cfg.games_dir,true);
                if (!aptMainLoop()) return 0; // lifecycle takes ownership of the pause
                covers_resume(); // staying in the menu, including empty/cancel results
                if(loaded==LIBRARY_EMPTY && !bb_system_total()){return 5;}
                if(loaded==LIBRARY_CANCELLED){view.notice=NULL;return -1;}
				*refresh_requested=true;
				view.notice = "Checking collection..."; view.notice_t = view.t; sfx_play(SFX_SELECT);
			}

			return -1;
}

// The box in the hand is the one a repeat press is about (a move puts it back and selects another), else the selection.
static __attribute__((noinline)) BB_MENU_CODE u32 follow_object(void)
{
	const bool hand = view.pto == 1 || view.pull >= .02f;
	return hand ? (u32)view.prow << 16 | (u32)view.pidx : (u32)view.row << 16 | (u32)view.sel[view.row];
}
// A while the box is asked for or coming out: kept once, applied when it is out (A, A = take out, play); B the same
// while it goes back in (B, B = put back, then the wall). Returns this poll's keys with the repeats taken out / put in.
static __attribute__((noinline)) BB_MENU_CODE u32 follow_keys(u32 k, u32 shoulder, bool moved)
{
	const u32 object = follow_object();
	const bool waiting = want_out >= 0;
	const bool forward = waiting || (view.pto == 1 && progress() < 1);
	if (forward && (k & KEY_A) && view.pto == 1) hurry();   // the bar's "Lift faster": the rest at 1.5x, and the press is kept too
	// The asset wait has its own deadline. Age the repeat from the lift, when ui_follow_stage starts its clock.
	if (forward) k = ui_follow_filter(&follow, k | shoulder, moved, object, waiting ? want_out : view.t) & ~(KEY_L | KEY_R);
	const bool play_now = ui_follow_due(&follow, forward, k | shoulder, moved, object, view.t);
	const bool leaving = putting_back();
	if (leaving && (k & KEY_B)) hurry();
	if (leaving) k = ui_follow_filter(&follow_back, k | shoulder, moved, object, view.t) & ~(KEY_L | KEY_R);
	const bool back_now = ui_follow_due(&follow_back, leaving, k | shoulder, moved, object, view.t);
	if (play_now) k |= KEY_A;
	if (back_now) k |= KEY_B;
	return k;
}

// Rows kept while a screen opened from the shelf still draws it: the shelf is not freed under it when that screen starts a
// game session (shelf_release). A count, so a borrowing call may open another.
static int rows_borrowed;
BB_MENU_CODE void shelf_borrow_rows(void (*call)(void *), void *ud) { rows_borrowed++; call(ud); rows_borrowed--; }
BB_MENU_CODE bool shelf_rows_borrowed(void) { return rows_borrowed > 0; }
typedef struct { const bb_system_t *system; const bb_catalog_item *item; void (*draw_top)(void *); } options_call;
static BB_MENU_CODE void options_open(void *ud)
{
	const options_call *c = ud;
	bb_card_postcards_drain("Options", c->draw_top);
#ifdef __3DS__
	shelf_art_options(&view, c->system, c->item, c->draw_top);
#else
	bb_settings_game(c->system, c->item->path, c->item->key, c->item->title, c->draw_top, NULL);
#endif
}
static BB_MENU_CODE bool shelf_game_keys(u32 k,u32 held,shelf_repeat *repeat,shelf_hold *rescan_hold,bool *launching,bool *postcard)
{
		*postcard = false;
		const int card_rc = shelf_r15_card_keys ? shelf_r15_card_keys(&view, &k, &held, draw_top) : 0;
		if (card_rc >= 2) {
			if (card_rc == 3) { *postcard = true; view.play_t0 = view.t; *launching = true; sfx_play(SFX_LAUNCH); }
			else settle_input();
			return true;
		}
		if (search_card()) held &= ~(KEY_LEFT | KEY_RIGHT | KEY_CPAD_LEFT | KEY_CPAD_RIGHT);
		const int was_row=view.row,was_sel=view.sel[view.row];
		const u32 shoulder = (k | held) & (KEY_L | KEY_R);   // turns and pages use them up below; for a kept repeat they still are another key (held too: a tap between two polls leaves only the hold)
		// one shelf
		{
			// All directions browse this shelf; bumpers page only while browsing.
			shelf_hold_action(rescan_hold, false, view.t);
			if (!theme_is_room() && !search_card()) { view.pull = view.pfrom = view.pto = 0; want_out = -1; }   // a box the Room left out or asked for (the theme changed in Settings)
			static shelf_repeat shoulder;
			bool out = view.pto == 1 || view.pull > .002f;
			// The list themes' A-Z list: Left / Right step letters as L / R do (the list itself runs up and down).
			const u32 sideways = KEY_LEFT | KEY_RIGHT | KEY_CPAD_LEFT | KEY_CPAD_RIGHT;
			u32 side = !theme_is_room() && !out && view.sort == SHELF_SORT_AZ ? sideways : 0;
			int delta = shelf_browse_step(repeat, k & ~side, held & ~side, view.t);
			if (delta) move(delta, SFX_MOVE);
			if (!out) {   // A to Z: the next / previous letter (stops at the ends); another order: five games
				u32 as_l = KEY_LEFT | KEY_CPAD_LEFT, as_r = KEY_RIGHT | KEY_CPAD_RIGHT;
				u32 kd = k | (k & side & as_l ? KEY_L : 0) | (k & side & as_r ? KEY_R : 0);
				u32 hd = held | (held & side & as_l ? KEY_L : 0) | (held & side & as_r ? KEY_R : 0);
				unsigned lr = shelf_shoulder_step(&shoulder, kd, hd, view.t);
				int d = lr & KEY_L ? -1 : 1;
				if (lr && view.sort == SHELF_SORT_AZ) move(bb_library_letter_jump(&rows[view.row], view.sel[view.row], d) - view.sel[view.row], SFX_JUMP);
				else if (lr) move(d * UI_SHELF_PAGE, SFX_JUMP);
				k &= ~(KEY_L | KEY_R);
			}
			if (k & (KEY_L | KEY_R)) {
				if (out) {
					if (theme_is_room() && !shelf_scene_hands()) {
						view.notice = "Turning is unavailable in this theme"; view.notice_t = view.t; sfx_play(SFX_ERROR);
					} else if (progress() < 1 || turning()) {   // after the lift / this turn, the same way
						int q = view.turn_queued + shelf_turn_steps(k);
						view.turn_queued = q > 2 ? 2 : q < -2 ? -2 : q;
						view.turn_home = false;
					} else turn(shelf_turn_steps(k));
				}
				// A rotation at either endpoint is still a rotation, never a page.
				k &= ~(KEY_L | KEY_R);
			}
		}
		const bool moved = view.row != was_row || view.sel[view.row] != was_sel || card_rc == 1;
		if (moved) k = ui_moved(k);   // a step, a repeat or a jump with A: the move only
		// A while the box is asked for or coming out: kept once, applied when it is out (A, A = take out, play).
		// The object is the box in the hand while one is out (a move puts it back and selects another), else the selection.
		k = follow_keys(k, shoulder, moved);
		const u32 object = follow_object();
		if ((k & KEY_A) && !theme_is_room()) {   // the list themes: A plays the chosen game (PSX3D v0.5.2), no box to take out
			if (rows[view.row].n) { view.play_t0 = view.t; *launching = true; sfx_play(SFX_LAUNCH); k &= ~(KEY_B | KEY_Y | KEY_X); }   // this game: nothing else pressed with A may change the list under it
			else sfx_cancel();
		} else if (k & KEY_A) {
			if (putting_back()) {   // the box in the hand is coming back: A brings it out again only while it is the selected one
				if (view.prow == view.row && view.pidx == view.sel[view.row]) { take_back_out(); ui_follow_begin(&follow, KEY_A, object, view.t); }
				else hurry();   // a move put another box back: let it in first, the next A takes the selected one out
			}
			else if (view.pto == 0 && view.pull < .02f && rows[view.row].n && want_out < 0) { want_out = view.t; want_row = view.row; want_idx = view.sel[view.row]; ui_follow_begin(&follow, KEY_A, (u32)view.row << 16 | (u32)view.sel[view.row], view.t); sfx_cancel(); }   // its cover first
			else if (view.pto == 1 && view.pull > .98f && (view.side || view.turn_queued) && turning()) { view.turn_home = true; view.turn_queued = 0; }   // Front after this turn
			else if (view.pto == 1 && view.pull > .98f && view.side) turn(shelf_turn_home(view.side));
			else if (view.pto == 1 && view.pull > .98f) { view.play_t0 = view.t; *launching = true; sfx_play(SFX_LAUNCH); }
			else if (!rows[view.row].n) sfx_cancel();   // an empty shelf: nothing to take
		}
		// While A waits, warm the case even if the full-size cover is still on its way.
		// After the cover deadline the case can use the art available now.
		// B cancels the request even on the frame its cover becomes ready.
		if (want_out >= 0 && !(k & KEY_B)) {
			const shelf_row *wr = &rows[view.row];
			if (view.row != want_row || view.sel[view.row] != want_idx || view.level != SHELF_ONE || !wr->n || view.pto != 0) want_out = -1;
			else {
				int out = take_out_state(wr, view.t - want_out);
				if (out) {
					log_printf("shelf: take-out after %.0f ms, hands %d\n", (view.t - want_out) * 1000, out == 2);
					room_hands_pull(out == 2);
					want_out = -1; take_out(true);
					ui_follow_stage(&follow, view.t);   // the repeat's life counts from the lift, not from the cover wait
					if (follow.kept) hurry();           // a repeat made during the cover wait hurries the lift too
				}
			}
		}
		if (k & KEY_B) {
			if (want_out >= 0) want_out = -1;
			else if (view.pto == 1) { put_back(1); view.arm = false; ui_follow_begin(&follow_back, KEY_B, object, view.t); }   // half way out: back the same way
			else if (putting_back()) hurry();
			else if (view.pull < .02f) to_all();
			sfx_play(SFX_BACK);
		}
		if (k & KEY_Y) favorite();
		if (k & KEY_X) {
			const shelf_box *out = !theme_is_room() ? chosen_box() : (view.pto == 1 || view.pull > .002f) ? shelf_pulled_box(&view) : NULL;
			if (out) {
                bb_catalog_item item;
                if(bb_library_resolve(out,&item)>=0) {
                    options_call oc = { out->system, &item, draw_top };
                    shelf_borrow_rows(options_open, &oc);
                }
                settle_input(); return true;
            }
			else if (!theme_is_room()) sfx_cancel();   // a list without games: no game for Options (Sort is on the systems' bar)
			else {
				view.sort = (view.sort + 1) % SHELF_SORTS; build();
				view.notice = sort_names[view.sort]; view.notice_t = view.t; sfx_play(SFX_SELECT);
			}
		}
 return false;
}

// Request the chosen shelf's nearest spines first, then the neighboring shelves.
// Rebuild the request only when its selection, shelf or boxes change.
static BB_MENU_CODE void shelf_cover_hint(void)
{
	if (view.nrows <= 0 || view.row < 0 || view.row >= view.nrows) return;
	int sel = view.sel[view.row];
	unsigned key = (((unsigned)view.row * 65599u + (unsigned)sel) * 65599u + (unsigned)view.level) * 65599u + view.layout;
	if (!covers_hint_stale(key)) return;
	int ids[COVER_HINT_MAX_ASK], n = 0;
	for (int d = 0; d < view.nrows && n < COVER_HINT_MAX_ASK; d++)
		for (int side = 0; side < 2 && n < COVER_HINT_MAX_ASK; side++) {
			int r = view.row + (side ? -d : d);
			if (r < 0 || r >= view.nrows || (side && !d)) continue;
			const shelf_row *row = &rows[r];
			int at = view.sel[r] < row->n ? view.sel[r] : 0;
			for (int o = 0; o < row->n && n < COVER_HINT_MAX_ASK; o++)
				for (int sd = 0; sd < 2 && n < COVER_HINT_MAX_ASK; sd++) {
					int i = at + (sd ? -o : o);
					if ((sd && !o) || i < 0 || i >= row->n || row->box[i].cover < 0) continue;
					ids[n++] = row->box[i].cover;
				}
		}
	covers_hint(ids, n, key);
}

static __attribute__((noinline, section(".bb_menu.text.shelf_poll_datapack")))
void shelf_poll_datapack(bool launching, const ui_destination *entry)
{
	if (!launching && !entry && !input_keys_held() && view.pull < .002f &&
	    fabsf(view.zoom - view.zto) <= .002f && fabsf(view.cv) <= 1.5f)
		datapack_poll();
}

static BB_MENU_CODE void shelf_present(bool launching, u64 logic0, const ui_destination *entry)
{
	if (view.pto == 0 && view.pull <= .002f) room_hands_pull(true);   // the without-hands choice ends at put-back
	if (launching && !bb_loading_active()) {
		const shelf_box *box = chosen_box();
		if (box) bb_loading_begin(box->title, box->key);
	}
	shelf_cover_hint();
	if (!launching) covers_collection_start();
	if (hands_cover.cover1 > 0 && covers_full(hands_cover.cover1 - 1)) {
		log_printf("cover full-res for hands: %lu ms\n", (unsigned long)((svcGetSystemTick() - hands_cover.t0) / (SYSCLOCK_ARM11 / 1000)));
		hands_cover.cover1 = 0;
	}
	if (rows[view.row].n && view.level == SHELF_ONE)
		covers_focus(rows[view.row].box[view.sel[view.row]].cover);
	covers_pump();
	shelf_poll_datapack(launching, entry);
	if (theme_is_room()) shelf_scene_frame(&view);
	music_update();
	const char *moment = launching ? "library start" : view.pull > .002f ? "library hands"
		: fabsf(view.zoom - view.zto) > .002f ? "library walk" : fabsf(view.cv) > 1.5f ? "library scroll"
		: view.level == SHELF_ALL ? "library wall" : "library shelf";
	room_pace_add(ROOM_PACE_LOGIC, svcGetSystemTick() - logic0);
	room_pace_hook();
	room_pace_frame(moment);

	// Draw the bookcase at 1x, where the spine textures are baked.
	entry_scene = entry;
	ui_wants_plain = true;
	video_room_plain(true);
	ui_room_eyes = theme_is_room();   // the room's bookcase: 3D also on the Old 3DS (video.c)
	video_present_vsync(false, draw_top, draw_bottom, NULL);
	ui_room_eyes = false;
	entry_scene = NULL;
	video_room_plain(false);
	ui_wants_plain = false;
}

#ifdef BB_UI_FIXTURES
// Test-hook builds: what a covered return had at its uncover, to time it on a console.
static void return_ready_log(u64 art, bool expired)
{
	char what[200];
	shelf_scene_ready_report(&view, what, sizeof(what));
	log_printf("return ready: %u ms after the game, art wait %lu ms%s, kept colors %s; %s\n", room_pace_return_ms(),
	           (unsigned long)(art / (SYSCLOCK_ARM11 / 1000)),
	           expired ? " (cover deadline)" : art >= SHELF_RETURN_ART_TICKS ? " (art cap)" : "",
	           shelf_colors_ready(built) ? "back" : "not back", what);
}
#endif

static BB_MENU_CODE bool shelf_first_frame(bool returning, bool allow_partial, bool expired,
                                          bool publication_changed, u64 now, u64 *art_started)
{
	const bool catalog_ready = !returning || expired ||
	    (!publication_changed && generation == library_key() && (allow_partial || return_catalog_ready()));
	if (returning && catalog_ready) return_try(true, expired);
	if (!catalog_ready || (returning && ret.sys)) {
		// Keep the opaque handoff while catalog adapters are still publishing.
		*art_started = 0;
		return false;
	}
	if (!*art_started) {
		if (returning && theme_is_room()) room_scene_library_follow(true);
		shelf_scene_begin(&view, returning);
		if (returning) { covers_priming(true); if (view.nrows && theme_is_room()) covers_spine_return(view.rows[view.row].system); covers_resume(); }   // its needs first
		*art_started = now;
	}
	bool ready = !returning || !theme_is_room() || expired || now - *art_started >= SHELF_RETURN_ART_TICKS ||   // kept shelf: its own colours
	             ((shelf_colors_ready(built) || covers_spine_kept_for(view.row < view.nrows ? view.rows[view.row].system : NULL)) && shelf_scene_prime(&view));
	covers_priming(returning && !ready);   // until the reveal the cover lanes serve this shelf's spines only
#ifdef BB_UI_FIXTURES
	if (ready && returning && theme_is_room()) return_ready_log(now - *art_started, expired);
#endif
	return ready;
}

// The page here that can be drawn on (doodle.h): the Room's game card ("game/<key>") or Collection card, the list looks'
// shelf ("shelf/<system>", "shelf" for the systems).
// Use the same bookcase presentation as the shelf.
static BB_MENU_CODE void shelf_doodle_frame(void *ud, bool on)
{
	(void)ud;
	ui_wants_plain = on;
	video_room_plain(on);
	ui_room_eyes = on && theme_is_room();
}
static BB_MENU_CODE u32 shelf_doodle_input(u32 k)
{
	char key[DOODLE_KEY_MAX * 3];
	const shelf_row *row = view.nrows ? &view.rows[view.row] : NULL;
	const char *page = view.level == SHELF_ALL || row ? doodle_shelf_name(key, sizeof(key), theme_is_room(), view.level == SHELF_ALL,
		row && row->n ? row->box[view.sel[view.row]].key : NULL, row && row->system ? row->system->id : NULL) : NULL;
	static const doodle_page_draw shelf_page = { draw_top, draw_bottom, shelf_doodle_frame, NULL };
	return doodle_page_input(k, page, &shelf_page);
}

static BB_MENU_CODE bool shelf_launch_ready(bool *launching,bool *launch_out,bool postcard)
{
 /* Keep the case on the top LCD through launch. Lists are ready immediately. */
 bool ready=view.t-view.play_t0 > (theme_is_room()?shelf_scene_launch_seconds(&view):0);
 if(postcard || ready)input_poll();
 if(postcard && ((input_keys_down()|input_keys_held())&KEY_B)) {
  bb_card_postcards_clear();
  bb_loading_end();
  *launching=*launch_out=false;
  view.play_t0=-10;
  ui_swap_enter();
  ui_page_navigate(PAGE_POSTCARDS_BACK);
  return false;
 }
 return ready;
}

static BB_MENU_CODE void shelf_leave(int result, bool publication_changed, bool raised)
{
	if (result != 1) bb_loading_end();
	bb_card_postcards_drain("Collection", draw_top);
	if (result != 1) bb_card_postcards_clear();
	datapack_pause_validation();
	// A consumed adapter notice must survive leaving before the rebuild gate opens.
	if (publication_changed) shelf_library_changed();
	if (!raised) room_pace_priority(false);
	aptSetHomeAllowed(true);   // a hold from the last frame never outlives the Library
	ui_wants_3d = false;
	if(result != 1 && aptMainLoop() && gspHasGpuRight())cover_drain(false);
	else cover_drain_pending=false; // transfer the pause to gameplay / APT; do not wake a job
	// Returning to the same room keeps its music playing. Avoid clearing and
	// immediately re-enqueuing the DSP wave buffer at the shelf/home handoff.
	return_clear();
 covers_priming(false);
 bool room = theme_is_room();
 bool art_final = room && view.level != SHELF_ALL && aptMainLoop() && gspHasGpuRight() && shelf_scene_settled(&view);
 shelf_scene_launch = result == 1 && room;
 bool settled_launch = shelf_scene_launch && art_final && !publication_changed &&
                       built && generation == library_key() && bb_index_status() == BB_INDEX_COMPLETE && shelf_adapters_final();
 bb_shelf_set_launch_settled(settled_launch);
 shelf_colors_prepare_capture(shelf_scene_launch, settled_launch);
 if (result != 1 && art_final) {
  shelf_scene_launch = true;   // while the cover worker takes a snapshot of this shelf
  covers_spine_note_shelf();
  shelf_scene_launch = false;
 }
	room_hands_pull(true);   // the Room can use the hands even if the box was still out
	doodle_release();   // the page closes: its drawing's memory goes with it
	if (result != 1 && result != 4) music_play(false);
	shelf_log_leave(&view,result);
 search_close();
}

static inline void shelf_after_first_frame(bool returning, u64 entered)
{
	// Music shares the serial queue with the optional folder move.
	// Keep final saves first, but let the player hear the shelf before the move.
	music_stream();
	if (returning) {covers_resume(); bb_after_game_reveal();}   // a deferred drain can outlast the cover
	shelf_colors_queue_save();
	log_printf("shelf: first frame %lu ms after opening\n", (unsigned long)((svcGetSystemTick() - entered) / (SYSCLOCK_ARM11 / 1000)));
}

BB_MENU_CODE int shelf_run_destination(char *path, size_t cap, const ui_destination *entry SHELF_SLOT_OUT)
{
	// If restore had to wait for the GPU, let Home finish preparing the look first.
	if (theme_is_room() && !shelf_scene_in_room()) return 4;
	shelf_preload_end(false); // the Library takes over the worker pause
	u64 entered = svcGetSystemTick();
	bool first_frame = true;
	// built once and kept (shelf_preload_step); after a game the boxes as they were (the
	// played one in front), made again from the library once it has settled
	ensure_built();
	if (!boxes) return 0;
	view.pull = view.pfrom = view.pto = 0; view.play_t0 = -10;
	favorite_pending = false;
	search_labels();
	bool returning = visit_begin();
	u64 art_started = 0;
	bool raised = room_pace_priority(true);   // already raised by the room: it puts it back
	if (theme_is_room()) shelf_scene_prepare();   // the Room makes its textures before the first frame
	ui_wants_3d = theme_is_room() && video_room_3d();   // the room's bookcase in 3D also on the Old (30 fps)
	music_play(true);
	if (!returning) covers_resume();
	bool hands_ready = false;
	u64 last = svcGetSystemTick();
	float acc = 0;
	int result = 0;
	bool launching = false, launch_out = false, postcard = false;
	bool remote_settings = false;
	bool refresh_requested=false, publication_changed=false;
	shelf_hold rescan_hold = {0};
	shelf_repeat repeat = {0};
	u32 frame_keys = 0; u64 frame_view = 0;   // this frame's keys and the view before them (a pending return)
	room_pace_restart();
	bb_shelf_apt_hook_ensure();
	(void)bb_shelf_apt_suspended_take();
	while (aptMainLoop()) {
		if (bb_shelf_apt_suspended_take()) follow_off();
		if (!gspHasGpuRight()) { svcSleepThread(10000000LL); continue; }
		u64 logic0 = svcGetSystemTick();
		const bool covered_return = returning && first_frame;
		// A cold scan can outlast the handoff. Give its published games time to settle
		// and paint the requested box before the final deadline.
		const bool allow_partial = covered_return && logic0 - entered >= SHELF_RETURN_PARTIAL_TICKS;
		const bool expired = covered_return && logic0 - entered >= SHELF_RETURN_MAX_TICKS;
		if (!expired) {
			const unsigned layout = view.layout;
			int publication = shelf_publications(launching, &publication_changed, refresh_requested,
			                                     &hands_ready, &remote_settings, &last, logic0, covered_return, allow_partial);
			if (view.layout != layout) art_started = 0;
			if (publication == -2) continue;
			if (publication >= 0) { result = publication; break; }
		}
		if (first_frame && !shelf_first_frame(returning, allow_partial, expired, publication_changed, logic0, &art_started)) {
			input_poll();
			gspWaitForVBlank();
			continue;
		}
		u64 now = svcGetSystemTick();
		float elapsed = (float)(now - last) / SYSCLOCK_ARM11;
		last = now;
		if (elapsed > .5f) follow_off();   // the console slept or HOME was used: a repeat kept before it is stale
		acc += elapsed > .1f ? .1f : elapsed;
		while (acc >= DT) { step(DT); acc -= DT; }
		bool camera_arriving = entry != NULL;
		if (entry) {
			entry->tick(entry->userdata, fminf(elapsed, .1f));
			if (entry->settled(entry->userdata)) entry = NULL;
		}
		// the L / R (and Front) pressed during the lift or a turn, once the box is still: one turn, the presses added up
		if ((view.turn_queued || view.turn_home) && view.pto == 1 && progress() >= 1 && !turning()) {
			int steps = view.turn_home ? shelf_turn_home(view.side) : view.turn_queued;
			view.turn_queued = 0; view.turn_home = false;
			if (steps) turn(steps);
		}
		if (launching) {
			if (shelf_launch_ready(&launching,&launch_out,postcard)) {
				u32 edge=launch_out ? 0 : UI_SWAP_REMOTE;
				launch_out=true;
				if(!(ui_swap_keys(edge,UI_SWAP_MENU)&UI_SWAP_REMOTE))goto present;
				launch_out=false;
				ui_swap_launch_cover();
				result = launch(path, cap) ? 1 : 0;
				if (result) { SHELF_SLOT_HANDED(slot); if (postcard) bb_card_postcards_handoff(path); break; }
				bb_loading_end();
				launching = false;
				view.play_t0 = -10;
				ui_confirm_action(SHELF_LAUNCH_TITLE, launch_why, "A  Back", false);
				if (!aptMainLoop() || !gspHasGpuRight()) break;   // closed inside the card: no more drawing
				settle_input(); clock_restart(&last);
			}
			goto present;
		}
		input_poll();
		// Back can cancel the arrival. A or a tap still belongs to the page the player saw.
		u32 allowed = shelf_unseen_keys(list_unseen, ui_page_entry_blocked(PAGE_COLLECTION_OPEN, camera_arriving) ? KEY_B : ~0u, KEY_B);
		u32 k = shelf_doodle_input(input_keys_down() & allowed), held = input_keys_held() & allowed;
		frame_keys = k; frame_view = view_place();   // a key that changes the view ends a pending return (present)
		k = search_results() ? search_touch(&view, k) : shelf_bar_input(k);
		if (remote_settings) { k |= UI_SWAP_REMOTE; remote_settings = false; }
		k = ui_swap_keys(k, UI_SWAP_MENU);
		if (k & (UI_SWAP_REMOTE | KEY_SELECT)) {
			follow_off();   // Settings opened: a repeat kept for the box would play it when Settings closes
            bool was_room = theme_is_room();
            settings_ui_run(false, draw_top);
            if (!theme_is_room() && !search_card() && !search_results()) view.pull = view.pfrom = view.pto = 0;
            if (!aptMainLoop()) break;
            if (settings_ui_take_folders()) {
                if (!ui_page_turn_pending(PAGE_WELCOME_FOLDERS)) ui_page_navigate(PAGE_SETTINGS_FOLDERS);
                result = 2; break;
            }
            if (was_room != theme_is_room()) {
                entry = NULL;
                if (theme_is_room()) shelf_scene_begin(&view, false);
            }
            settle_input(); clock_restart(&last); goto present;
        }
		if (k & KEY_START) {
			search_restore(&view);
			ui_page_navigate(PAGE_COLLECTION_BACK);
			follow_off();
			// Finish the requested metadata change before leaving; no returning box is drawn again.
			if (favorite_pending) { view.pull = 0; favorite_pending = false; favorite(); }
			result = 0; break;
		}
		if (favorite_pending) {
			if (view.pull < .002f) { favorite_pending = false; favorite(); }
			else if (k & KEY_B) hurry();
			goto present;
		}   // closes the shelf: home.c goes back to the room, never out of the app
        if (search_keys(&view, &k, held)) { follow_off(); goto present; }
        k=shelf_touch(k);
        if(view.level==SHELF_ALL) {
            follow_off();   // the systems wall: no box is out, nothing is kept
            int action=shelf_system_keys(k,held,&repeat,&rescan_hold,&refresh_requested);
            if(action>=0){result=action;break;}
            goto present;
        }
        if(shelf_game_keys(k,held,&repeat,&rescan_hold,&launching,&postcard))clock_restart(&last);
	present:
		if (frame_keys && view_place() != frame_view) { return_clear(); } frame_keys = 0;   // the player moved: it stands
		// every path here may follow a dialog that HOME > Close ended: no covers, scene or present after it
		if (!aptMainLoop() || !gspHasGpuRight()) break;
		shelf_present(launching, logic0, entry); list_unseen = false;
		if (first_frame) {   // opening the Library must not wait: the first frame right away
			first_frame = false;
			shelf_after_first_frame(returning, entered);
		}
	}
	shelf_leave(result, publication_changed, raised);
	return result;
}

BB_MENU_CODE int shelf_run(char *path, size_t cap SHELF_SLOT_OUT) { return shelf_run_destination(path, cap, NULL SHELF_SLOT(slot)); }

// Before a game: everything the shelves hold goes to it (heap: the boxes; VRAM and linear:
// the spine atlases). Which shelves there are and each one's chosen box stay, so they are
// built again just as they were, in the background at home or when the shelf opens.
BB_MENU_CODE void shelf_release(void)
{
 shelf_colors_cancel_restore();
 shelf_scene_release();
 // Pull from game returns to the live card without re-entering shelf_run.
 // Drop the GPU resources, but keep the rows and selection its backdrop still borrows.
 if (shelf_rows_borrowed()) return;
 return_clear();   // the game that starts sets the next return; nothing of the shelf's stays on the heap
	shelf_colors_keep(&view, boxes, nboxes, built, generation);
	for (int r = 0; r < view.nrows; r++) {
		sel_capture(r);
		rows[r].box = NULL;
		rows[r].n = 0;
	}
	free(boxes);
	boxes = NULL; box_capacity = 0;
	view.rows = NULL;
	nboxes = 0;
	built = false;
	shelf_colors_release();   // made again from the kept boxes after the game
	view.pull = view.pfrom = view.pto = 0;
	preload_step = 0;preload_pause=false;preload_waiting=0;
}

BB_MENU_CODE void shelf_state_save(bb_home_persist *out)
{
	if (!out) return;
	for (int r = 0; r < view.nrows && r < MAX_ROWS; r++)
		if (rows[r].box) sel_capture(r);
	out->shelf_view_level = view.level;
	out->shelf_view_row = view.row;
	out->shelf_view_hsel = view.hsel;
	out->shelf_view_sort = view.sort;
	out->shelf_view_nrows = view.nrows;
	memcpy(out->shelf_view_sel, view.sel, sizeof(out->shelf_view_sel));
	for (int i = 0; i < MAX_ROWS; i++)
		out->shelf_row_sys[i] = rows[i].system;
	out->shelf_visit_shown = visit.shown;
	out->shelf_visit_fresh = visit.fresh;
	out->shelf_visit_launched_here = visit.launched_here;
	out->shelf_first_started = first_view_started;
	out->shelf_played_sys = played.sys;
	out->shelf_played_scans = played.scans;
	memcpy(out->shelf_played_path, played.path, sizeof(out->shelf_played_path));
	out->shelf_stats_sys = stats_sys;
	memcpy(out->shelf_stats_path, stats_path, sizeof(out->shelf_stats_path));
	out->shelf_stats_stale = stats_stale;
	out->shelf_launched_sys = launched_sys;
	memcpy(out->shelf_launched_path, launched_path, sizeof(out->shelf_launched_path));
	out->shelf_nsel = nsel;
	for (int i = 0; i < MAX_ROWS; i++) {
		out->shelf_sel_sys[i] = sel_sys[i];
		out->shelf_sel_box[i] = sel_box[i];
		out->shelf_sel_clamped[i] = sel_clamped[i];
		snprintf(out->shelf_sel_key[i], sizeof(out->shelf_sel_key[i]), "%s", sel_key[i]);
	}
}

BB_MENU_CODE void shelf_state_restore(const bb_home_persist *in)
{
	if (!in) return;
	view.level = in->shelf_view_level;
	view.row = in->shelf_view_row;
	view.hsel = in->shelf_view_hsel;
	view.sort = in->shelf_view_sort;
	view.nrows = in->shelf_view_nrows < 0 ? 0 : in->shelf_view_nrows > MAX_ROWS ? MAX_ROWS : in->shelf_view_nrows;
	memcpy(view.sel, in->shelf_view_sel, sizeof(view.sel));
	for (int i = 0; i < MAX_ROWS; i++)
		rows[i].system = in->shelf_row_sys[i];
	visit.shown = in->shelf_visit_shown;
	visit.fresh = in->shelf_visit_fresh;
	visit.launched_here = in->shelf_visit_launched_here;
	first_view_started = in->shelf_first_started;
	played.sys = in->shelf_played_sys;
	played.scans = in->shelf_played_scans;
	memcpy(played.path, in->shelf_played_path, sizeof(played.path));
	stats_sys = in->shelf_stats_sys;
	memcpy(stats_path, in->shelf_stats_path, sizeof(stats_path));
	stats_stale = in->shelf_stats_stale;
	launched_sys = in->shelf_launched_sys;
	memcpy(launched_path, in->shelf_launched_path, sizeof(launched_path));
	return_clear();   /* visit_begin() recomputes return target from played + launched_* + visit.launched_here */
	nsel = in->shelf_nsel < 0 ? 0 : in->shelf_nsel > MAX_ROWS ? MAX_ROWS : in->shelf_nsel;
	for (int i = 0; i < MAX_ROWS; i++) {
		sel_sys[i] = in->shelf_sel_sys[i];
		sel_box[i] = in->shelf_sel_box[i];
		sel_clamped[i] = in->shelf_sel_clamped[i];
		snprintf(sel_key[i], sizeof(sel_key[i]), "%s", in->shelf_sel_key[i]);
	}
}
#include "components/shelf.inc"
