// Execute the actual bookshelf controller (app/ui/shelf.c) under sanitizers
// with two fake systems: shelves from the registry, layout, sort, favorites,
// the settle-then-take-out motion, put back, and the launch path. Painting
// (shelf_scene.c) is replaced by checks on the view it is given.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "theme.h"
#include "app_log.h"
#include "app_config.h"
#include "settings_ui.h"
#include "bb_platform.h"
#include "platform_video.h"
#include "app_input.h"
#include "ui_pause.h"
#include "ui.h"
#include "library.h"
#include "covers.h"
#include "uisound.h"
#include "playlog.h"
#include "games_dir.h"
#include "app_main.h"
#include "devtools.h"
#include "bb_index.h"
#include "bb_registry.h"
#include "shelf.h"
#include "bb_card_postcards.h"
void bb_card_postcards_clear(void) {}
void bb_card_postcards_leave(void) {}
void bb_card_postcards_drain(const char *title,void (*top)(void *)) { (void)title; (void)top; }
void bb_card_postcards_handoff(const char *path) { (void)path; }
#define SYSCLOCK_ARM11 268123480ULL
psx3d_config g_cfg;
bool ui_wants_3d, ui_wants_plain, ui_room_eyes, g_new3ds = true;
static u64 clock_ticks;
static u64 svcGetSystemTick(void) { return clock_ticks; }

// ---- two systems with catalogs (titles out of order on purpose)
static const char *const ps_titles[] = { "Tekken 3", "Ace Combat 2", "Silent Hill", "Crash Bandicoot" };
static const char *const gb_titles[] = { "Metroid Fusion", "Advance Wars" };
static int large_sizes[5], allocation_limit;
static int gb_count=2,gb_prepend,ps_count=4;
static bool gb_renamed;   // Metroid Fusion renamed on the card (its path changes)
static int ps_fail;   // the next launches fail
static bool ps_catalog(int row, bb_catalog_item *o)
{
	if (large_sizes[0]) {
  snprintf(o->title,sizeof(o->title),"Sample %04d",row);
  snprintf(o->key,sizeof(o->key),"sample-%04d",row);
  snprintf(o->path,sizeof(o->path),"game/%04d.gba",row);
  return true;
 }
 if (row < 0 || row >= ps_count) return false;
	snprintf(o->title, sizeof(o->title), "%s", ps_titles[row]);
	snprintf(o->key, sizeof(o->key), "%s", ps_titles[row]);
	snprintf(o->path, sizeof(o->path), "ps/%s.cue", ps_titles[row]);
	o->cover_id = row;
	o->discs = ps_fail == 1 ? 2 : 0;   // the second failing launch: a two-disc game (its disc list can't be written)
	return true;
}
static int ps_launched = -1;
static bool ps_launch(int row, char *p, size_t n) { if (ps_fail) { ps_fail--; return false; } ps_launched = row; snprintf(p, n, "ps-launch/%d", row); return true; }
static bool gb_catalog(int row, bb_catalog_item *o)
{
	if (large_sizes[0]) return ps_catalog(row,o);
 if (row < 0 || row >= gb_count) return false;
 int original=row-gb_prepend;
 const char *title=original>=0 && original<2 ? gb_titles[original] : "A new game";
 if(gb_renamed && original==0)title="Metroid Fusion (Rev 1)";
	snprintf(o->title, sizeof(o->title), "%s", title);
	snprintf(o->key, sizeof(o->key), "gba:%s", title);
	snprintf(o->path, sizeof(o->path), "gb/%s.gba", title);
	o->cover_id = 65536 * 2 + row;
	return true;
}
static bool gb_final = true, ps_final = true;   // each system's own list final for the current scan
static bool gb_list_final(void) { return gb_final; }
static bool ps_list_final(void) { return ps_final; }
static const bb_shell_ops ps_ops = { .catalog = ps_catalog, .launch = ps_launch, .library_final = ps_list_final },
	gb_ops = { .catalog = gb_catalog, .library_final = gb_list_final };
static const bb_package jewel = { .width = 142, .height = 125, .depth = 10.5f, .style = BB_PACKAGE_CASE };
static bb_system_t sys_ps = { .id = "ps1", .name = "PlayStation", .short_name = "PS1", .release_year = 2002, .release_month = 1, .shell = &ps_ops, .package = &jewel },
	sys_gb = { .id = "gba", .name = "Game Boy Advance", .short_name = "GBA", .release_year = 2001, .release_month = 3, .shell = &gb_ops };   // no package: a plain carton
// (fake dates: the PlayStation stand-in is the newer system here, so its shelf is row 1; real order is in order.c)
static bb_system_t extra[3];
const bb_system_t *const bb_systems[] = { &sys_ps, &sys_gb, extra, extra+1, extra+2 };
const unsigned bb_system_count = 5;
static int reload_at;   // the Game Boy Advance library may still be loading after a game
static int reload_count = 2, reload2_at, reload2_count, reload2_prepend;   // what it publishes; a second step
static int ps_reload_at;   // the PlayStation library read in again: back at that frame
static bool index_scanning;   // a scan under way: its publications so far are partial
static unsigned index_gen = 1;
static bool real_order;   // PlayStation older than Game Boy Advance, as on the real registry
int bb_system_library_count(const bb_system_t *s) { if(large_sizes[0])for(int i=0;i<5;i++)if(bb_systems[i]==s)return large_sizes[i];
 return s == &sys_ps ? ps_count : s == &sys_gb ? gb_count : 0; }
int bb_system_cover_id(const bb_system_t *s, int i) { (void)s; return i; }
bool bb_index_get(const bb_system_t *s, int i, char *p, size_t n, bb_entry *e) { (void)s; (void)i; (void)p; (void)n; (void)e; return false; }
unsigned bb_index_generation(void) { return index_gen; }
bool bb_index_busy(void) { return index_scanning || reload_at || ps_reload_at; }
bool bb_index_complete(void) { return !index_scanning; }
static bool closing, close_in_settings, close_in_load, close_in_system, close_load_success;
static int system_settings;
static void system_settings_run(const bb_system_t *s) { (void)s; system_settings++; if(close_in_system)closing=true; }
// ---- play log and favorites (keys as the shelf builds them: "<system>:<key>")
static char favs[320][64];
static int nfavs;
static bool publish_mid_build;   // the index publishes GBA while the shelf is being built (same games: no new generation)
int playlog_favourite_count(void) {return nfavs;}
bool playlog_favourite(const char *k) { if (publish_mid_build) { publish_mid_build = false; gb_count = 2; } for (int i = 0; i < nfavs; i++) if (!strcmp(favs[i], k)) return true; return false; }
bool playlog_toggle_favourite(const char *k)
{
	for (int i = 0; i < nfavs; i++)
		if (!strcmp(favs[i], k)) { memmove(favs[i], favs[i + 1], (size_t)(nfavs - i - 1) * sizeof(favs[0])); nfavs--; return false; }
	snprintf(favs[nfavs++], sizeof(favs[0]), "%s", k);
	return true;
}
u32 playlog_last(const char *k) { return !strcmp(k, "ps1:Silent Hill") ? 2000 : !strcmp(k, "gba:Advance Wars") ? 1000 : 0; }
u32 playlog_seconds(const char *k) { return !strcmp(k, "ps1:Tekken 3") ? 9000 : 0; }

// ---- input script: one key set per frame; time advances 1/60 s per frame
static u32 script[512], held_script[512];
static int nscript, at, frames;
static void press(u32 k, int idle) { held_script[nscript] = 0; script[nscript++] = k; for (int i = 0; i < idle; i++) { held_script[nscript] = 0; script[nscript++] = 0; } }
static void hold(u32 k, int count) { int start = nscript; press(k, count - 1); for (int i = start; i < nscript; i++) held_script[i] = k; }
// HOME > Close: once `closing` is set aptMainLoop() is false and nothing may be drawn or presented
static int after_close;   // draw / present / cover calls made after the close
bool aptMainLoop(void) { if (closing) return false; assert(++frames < 4000); return true; }
bool gspHasGpuRight(void) { return !closing; }
void svcSleepThread(int64_t ns) { (void)ns;assert(0); }
bool dev_tick(bool g) { (void)g; return false; }
static int ui_request;
int dev_ui_take(void) { int r = ui_request; ui_request = 0; return r; }
bool bb_index_poll(bool refresh) {(void)refresh;return false;}
static bb_index_status_t scan_status = BB_INDEX_COMPLETE;
static unsigned scans;
bb_index_status_t bb_index_status(void){return scan_status;}
unsigned bb_index_scans(void){return scans;}
// the shared dialog: what the Library told the player
static int cards;
static char card_title[64], card_text[256], card_first[256];
bool ui_confirm_action(const char *t, const char *m, const char *a, bool g)
{ assert(!g && !strcmp(a, "A  Back")); if (!cards++) snprintf(card_first, sizeof card_first, "%s", m); snprintf(card_title, sizeof card_title, "%s", t); snprintf(card_text, sizeof card_text, "%s", m); return true; }
static library_result rescan_result=LIBRARY_LOADED;
bool bb_games_dir_retry(void) { return false; }
library_result library_load_result(const char *r,bool b){(void)r;(void)b;if(close_in_load){closing=true;return close_load_success?LIBRARY_LOADED:LIBRARY_CANCELLED;}return rescan_result;}
bool library_load(const char *r,bool b){return library_load_result(r,b)==LIBRARY_LOADED;}
static u32 down, held;
void input_poll(void) { held = at < nscript ? held_script[at] : 0; down = at < nscript ? script[at++] : KEY_START; }
u32 input_keys_down(void) { return down; }
u32 ui_moved(u32 keys) { return keys & ~KEY_A; }   /* ui.c: a move with A is the move only */
u32 input_keys_held(void) { return held; }
u32 ui_bar_input(const ui_button_t *b, int n, u32 k) { assert(b && n > 0 && n <= BB_LIBRARY_ACTIONS); return k; }
static void record(const char *);
#define PAINT_OWN_BAR
void ui_bar_draw(const ui_button_t *b,int n){assert(b && n>0 && n<=BB_LIBRARY_ACTIONS);for(int i=0;i<n;i++)record(b[i].label);}
u32 ui_swap_keys(u32 keys,u32 mask) { (void)mask;return keys; }
void ui_begin(void) {}
static int swap_enters;
void ui_swap_enter(void) { swap_enters++; }
void ui_swap_cover(void) {}
void ui_swap_launch_cover(void) {}
static bool loading;
bool bb_loading_active(void) { return loading; }
bool bb_loading_visible(void) { return false; }
void bb_loading_bottom(void *unused) { (void)unused; assert(0); }
void bb_loading_begin(const char *title,const char *path) { (void)title;(void)path;loading=true; }
void bb_loading_end(void) { loading=false; }
static bool music_queued;
void music_stream(void) { music_queued = true; }
void ui_motion_shade(float alpha, int width) { (void)alpha; (void)width; }
void ui_menu_top(void *ud) { (void)ud; }
void home_slow_banner(void) {}
static int notice_draws;
void bb_update_draw_notice(void) { notice_draws++; }
static void draw_top(void *);
bool ui_confirm_notice(const char *t,const char *m,const char *a,const char *b,bool g)
{
 (void)b;
 return ui_confirm_action(t,m,a,g);
}
#include "menu_look.h"
static int settings_calls;
static bool settings_to_room;
bool settings_ui_run(bool g, void (*t)(void *))
{
 assert(!g && t==draw_top);
 if (settings_to_room && !menu_look_apply(theme_default(), MENU_LOOK_SELECT))
  menu_look_room_notice();
 t(NULL);
 settings_calls++;
 if (close_in_settings) closing = true;
 return false;
}
bool settings_ui_take_folders(void) { return false; }
static touchPosition scripted_touch;
void hidTouchRead(touchPosition *p) { *p=scripted_touch; }
static unsigned sound_hash;
void sfx_play(int s) {sound_hash=(sound_hash^(unsigned)(s+1))*16777619u;}
void sfx_cancel(void) {}
static int music_stops;
void music_play(bool on) { if (!on) music_stops++; }
size_t linearSpaceFree(void) { return 2 * 1024 * 1024; }
void music_update(void) {}
static bool covers_paused, import_paused, defer_cover_drain;
void covers_resume(void) { covers_paused = import_paused = false; }
bool covers_stop(void) { covers_paused = import_paused = true; return true; }
bool covers_stop_wait(void) { return covers_stop(); }
static int invalidations;
void covers_reset(void) { invalidations++; }
bool covers_library_begin(void) {return true;}
bool covers_library_try_begin(void)
{
 invalidations++;
	if (!defer_cover_drain) return true;
	defer_cover_drain = false;
	clock_ticks += 3 * SYSCLOCK_ARM11;
	return false;
}
void covers_library_end(void) {}
void covers_pump(void) { after_close += closing; }
static int focused = -1;
void covers_focus(int g) { focused = g; }
void covers_hint(const int *games, int n, unsigned key) { (void)games; (void)n; (void)key; }
bool covers_hint_stale(unsigned key) { (void)key; return false; }
int covers_offline_frames(void) { return 0; }
int covers_list_preload_reach(void) { return 0; }
void covers_preload(int g) { (void)g; }
void ui_notice_offline(int frames) { (void)frames; }
static bool full_cover_ready = true;
bool covers_full(int g) { (void)g; return full_cover_ready; }
bool covers_takeout_ready(int g) { return covers_full(g); }
static unsigned thumbs_made;   // small covers made (downloads, fills)
unsigned covers_thumbs_made(void) { return thumbs_made; }
void covers_priming(bool on) { (void)on; }
void covers_spine_return(const struct bb_system *sys) { (void)sys; }
static const struct bb_system *kept_shelf_sys;   // the shelf kept at the last launch (spine_kept.c)
bool covers_spine_kept_for(const struct bb_system *sys) { return sys && sys == kept_shelf_sys; }
bool shelf_scene_launch, shelf_scene_launch_settled;
void bb_shelf_set_launch_settled(bool settled) { shelf_scene_launch_settled = settled; }
void bb_shelf_apt_hook_ensure(void) {}
bool bb_shelf_apt_suspended_take(void) { return false; }
void covers_spine_note_shelf(void) {}
#include "../../app/ui/theme.c"
#include "../../app/ui/look_theme.c"
#include "../../app/ui/home_model.c"
// painting: the view must stay consistent every frame
static const shelf_view *seen;
void shelf_scene_frame(const shelf_view *v) { seen = v; after_close += closing; }
static int prime_frames;
static unsigned scene_layout;
bool shelf_scene_settled(const shelf_view *v) { (void)v; return !prime_frames; }
bool shelf_scene_prime(const shelf_view *v)
{
	if (!prime_frames) return true;
	assert(scene_layout == v->layout && !covers_paused && !import_paused);
	prime_frames--;
	return false;
}
void shelf_scene_top(const shelf_view *v)
{
	// a library that changes is shown once it has settled (half a second): until then the shelves as they were
	if (real_order) assert(v->rows[0].system == NULL && ((v->nrows == 2 && v->rows[1].system == &sys_ps) || (v->nrows == 3 && v->rows[1].system == &sys_gb)));
	else assert(v->nrows == 3 && v->rows[0].system == NULL && v->rows[1].system == &sys_ps && v->rows[2].system == &sys_gb);
	assert(v->zoom >= -1e-3f && v->zoom <= 1.001f && v->pull >= -1e-3f && v->pull <= 1.001f && isfinite(v->cur));
	for (int r = 0; r < v->nrows; r++) {
		assert(v->sel[r] >= 0 && (v->rows[r].n == 0 || v->sel[r] < v->rows[r].n));
		for (int i = 1; i < v->rows[r].n; i++)   // spines in order, never overlapping
			assert(v->rows[r].box[i].x - v->rows[r].box[i].t / 2 > v->rows[r].box[i - 1].x + v->rows[r].box[i - 1].t / 2);
	}
}
void shelf_scene_bottom(const shelf_view *v) { (void)v; }
void shelf_scene_release(void) {}
void shelf_scene_grain_release(void) {}
bool shelf_scene_hands(void) { return false; }   // the 2D hand: no hands.bbh in the host test
// the room's bookcase (the Library); without it shelf_run leaves to the main menu at once
static bool in_room = true;
static bool room_available;
static unsigned room_prepares, room_cases, shelf_begins;
bool shelf_scene_prepare(void) { room_prepares++; return true; }
static int preset_polls;
bool aptShouldClose(void) { return closing; }
bool bb_session_active(void) { return false; }
void video_gpu_idle(void) { assert(!closing); }
bool room_scene_open(void) { return in_room = room_available; }
const room_file *room_scene_file(void) { static const room_file file={0}; return in_room ? &file : NULL; }
bool room_scene_style(const char *id) { assert(in_room && !strcmp(id, theme()->id)); return true; }
void room_scene_release(void) { in_room = false; }
void room_scene_library_follow(bool now) { room_cases += now; }
#include "../../app/ui/menu_look.c"
// HOME held back during cover downloads (covers_home_frame, tested in tests/app/covers): the Library runs it every
// frame, a frame that went HOME draws nothing more, and leaving never keeps HOME held
static int home_frames, home_go;
static bool home_allowed = true;
static bool check_reveal_pause, resumed_at_reveal;
bool covers_home_frame(void)
{
	if (check_reveal_pause) {
		resumed_at_reveal = !covers_paused && !import_paused;
		check_reveal_pause = false;
	}
	home_frames++;
	if (home_go) { home_go--; home_allowed = false; return true; }
	return false;
}
void aptSetHomeAllowed(bool on) { home_allowed = on; }
void datapack_poll(void) { preset_polls++; }
void datapack_pause_validation(void) {}
bool shelf_scene_in_room(void) { return in_room; }
bool shelf_scene_wall_pose(const shelf_view *v, room_pose *out) { (void)v; (void)out; return in_room; }
void video_room_plain(bool on) { (void)on; }
// the shelves are kept between openings and built again when the library changes: here the
// test's library is its counts, its order and the release years
static bool empty_total;
int bb_system_total(void) { if(empty_total)return 0;return ps_count + gb_count + gb_prepend * 100 + gb_renamed * 1000 + (real_order ? 1000 : 0) + sys_ps.release_year * 7; }
void log_printf(const char *fmt, ...) { (void)fmt; }
bool room_hands_preload_step(void) { return true; }
static u64 hands_ready_at;
static unsigned hands_fallbacks;
bool room_hands_loaded(void) { return clock_ticks >= hands_ready_at; }
bool room_hands_failed(void) { return false; }
bool room_hands_late(void) { return false; }
void room_hands_set_late(void) {}
void room_hands_late_clear(void) {}
void room_hands_pull(bool with) { hands_fallbacks += !with; }
void room_hands_prepare_ms(float ms) { (void)ms; }
void room_pace_frame(const char *label) { (void)label; }
void room_pace_add(int part, uint64_t ticks) { (void)part; (void)ticks; }
void room_pace_hook(void) {}
void room_pace_restart(void) {}
bool room_pace_return_pending(void) {return false;}
bool bb_index_cancelled(void) {return false;}
static bool defer_runs;   /* the index worker is idle: a deferred job (the kept boxes read) runs at once */
/* The biggest block shelf.c makes inside a deferred job (the kept boxes' read after a game). */
static size_t deferred_peak;
static bool in_deferred;
static bool defer_held;   /* the index worker busy (the library's load, the return's card writes): a job waits */
bool bb_index_defer_visible(void (*fn)(void *),void *arg) {if(defer_held)return true;if(!defer_runs)return false;in_deferred=true;fn(arg);in_deferred=false;return true;}
bool bb_index_defer_low(void (*fn)(void *),void *arg) {return bb_index_defer_visible(fn,arg);}
int bb_platform_saves(int moment) { (void)moment; return 0; }
bool room_pace_priority(bool on) { (void)on; return false; }
float shelf_scene_launch_seconds(const shelf_view *v) { (void)v; return .9f; }
float shelf_scene_clip_seconds(const shelf_view *v, const char *action, float dflt) { (void)v; (void)action; return dflt; }
bool shelf_scene_case_ready(const shelf_view *v) { (void)v; return true; }
bool video_room_3d(void) { return g_new3ds; }
#ifndef SHELF_HIT_TEST
int shelf_scene_strip_hit(const shelf_view *v, float x, float y) { (void)v; (void)x; (void)y; return -1; }
int shelf_scene_card_hit(const shelf_view *v, float x, float y) { (void)v; (void)x; (void)y; return -1; }
float shelf_scene_strip_position(const shelf_row *r,float x){return 12+(x-40)/fmaxf(r->end-40,400)*296;}
int shelf_room_letter_hit(const shelf_view *v, float x, float y) { (void)v; (void)x; (void)y; return -1; }
#endif
const shelf_box *shelf_pulled_box(const shelf_view *v)
{
	if (v->pull <= .002f || v->prow >= v->nrows || v->pidx >= v->rows[v->prow].n) return NULL;
	return &v->rows[v->prow].box[v->pidx];
}
#define SHELF_HIT_EXTERNAL
#include "../looks/paint.h"
static const ui_button_t *bar(int *count);
static void (*frame_hook)(void);   /* runs at every presented frame (defined after shelf.c) */
static unsigned covered_waits;
static bool waiting_covered;
static void next_refresh(void)
{
	clock_ticks += SYSCLOCK_ARM11 / 60;
	if (ps_reload_at && frames >= ps_reload_at) { ps_count = 4; index_gen++; scans++; ps_reload_at = 0; index_scanning = false; }
	if (reload_at && frames >= reload_at) {   // that library finished loading (or, with a second step, published part)
		const bool second = reload_count == -1;
		gb_count = second ? reload2_count : reload_count; if (second) gb_prepend = reload2_prepend;
		index_gen++; reload_at = second ? 0 : reload2_at; reload2_at = 0;
		if (!reload_at) { reload_count = 2; scans++; index_scanning = false; } else reload_count = -1;
	}
}
void gspWaitForVBlank(void)
{
	covered_waits++;
	waiting_covered = true;
	if (frame_hook) frame_hook();
	waiting_covered = false;
	next_refresh();
}
void video_present_vsync(bool g, void (*t)(void *), void (*b)(void *), void *u)
{
	(void)g;
	if (frame_hook) frame_hook();
	after_close += closing;
 ndrawn=0;
	t(u);
	b(u);
 int nbar;
 const ui_button_t *actions=bar(&nbar);
 for(int i=0;i<nbar;i++)assert(saw(actions[i].label));
	next_refresh();
}

#include "../../app/ui/list_look.c"

#include "../../app/ui/library_actions.c"
#include "../../app/ui/library_model.c"
#include "../../app/ui/shelf_geometry.c"
#include "../../app/ui/shelf_color_cache.c"
static int sc_restore_done, sc_restore_n;
static box_color *sc_restore_data;
static void sc_restore_work(void *unused)
{
	(void)unused;
	int n = 0;
	box_color *data = bb_index_cancelled() ? NULL : shelf_color_cache_read(&n);
	if (bb_index_cancelled()) { free(data); data = NULL; n = 0; }
	sc_restore_n = n;
	sc_restore_data = data;
	__atomic_store_n(&sc_restore_done, 2, __ATOMIC_RELEASE);
}
bool bb_shelf_colors_defer_restore(void)
{
	if (__atomic_load_n(&sc_restore_done, __ATOMIC_ACQUIRE) != 0) return false;
	__atomic_store_n(&sc_restore_done, 1, __ATOMIC_RELEASE);
	if (!bb_index_defer_visible(sc_restore_work, NULL)) {
		__atomic_store_n(&sc_restore_done, 0, __ATOMIC_RELEASE);
		return false;
	}
	return true;
}
int bb_shelf_colors_restore_poll(void **out_data, int *out_n)
{
	int st = __atomic_load_n(&sc_restore_done, __ATOMIC_ACQUIRE);
	if (st == 2) {
		if (out_data) *out_data = sc_restore_data;
		if (out_n) *out_n = sc_restore_n;
		sc_restore_data = NULL;
		sc_restore_n = 0;
		__atomic_store_n(&sc_restore_done, 0, __ATOMIC_RELEASE);
	}
	return st;
}
void bb_shelf_colors_restore_cancel(void)
{
	free(sc_restore_data);
	sc_restore_data = NULL;
	sc_restore_n = 0;
	__atomic_store_n(&sc_restore_done, 0, __ATOMIC_RELEASE);
}
static bool sc_kept_valid, sc_kept_saved;
static int sc_kept_nboxes, sc_kept_nrows;
static unsigned sc_kept_generation;
static uint64_t sc_kept_games;
void bb_shelf_colors_kept_save(bool saved, int nboxes, int nrows, unsigned generation, uint64_t games)
{
	sc_kept_valid = true;
	sc_kept_saved = saved;
	sc_kept_nboxes = nboxes;
	sc_kept_nrows = nrows;
	sc_kept_generation = generation;
	sc_kept_games = games;
}
bool bb_shelf_colors_kept_load(bool *saved, int *nboxes, int *nrows, unsigned *generation, uint64_t *games)
{
	if (!sc_kept_valid) return false;
	sc_kept_valid = false;
	if (saved) *saved = sc_kept_saved;
	if (nboxes) *nboxes = sc_kept_nboxes;
	if (nrows) *nrows = sc_kept_nrows;
	if (generation) *generation = sc_kept_generation;
	if (games) *games = sc_kept_games;
	return true;
}
/* Every heap block shelf.c makes: none may outlive shelf_release, the menu's release before a game. A block kept
 * through the game sits wherever the menu's big temporary blocks left room and splits the Old 3DS's largest free
 * block (the pending return's path did, 2026-11-30). */
static void *shelf_blocks[4096];
static int shelf_lines[4096], shelf_nblocks;
static void *shelf_track(void *p, int line)
{
	(void)line;
	if (p) { assert(shelf_nblocks < 4096); shelf_lines[shelf_nblocks] = line; shelf_blocks[shelf_nblocks++] = p; }
	return p;
}
static void shelf_untrack(void *p)
{
	for (int i = 0; i < shelf_nblocks; i++)
		if (shelf_blocks[i] == p) { shelf_nblocks--; shelf_blocks[i] = shelf_blocks[shelf_nblocks]; shelf_lines[i] = shelf_lines[shelf_nblocks]; return; }
}
static void shelf_alive_report(void) { for (int i = 0; i < shelf_nblocks; i++) fprintf(stderr, "shelf.c:%d block alive\n", shelf_lines[i]); }
static void shelf_size(size_t n) { if (in_deferred && n > deferred_peak) deferred_peak = n; }
static void *shelf_malloc(size_t n, int line) { shelf_size(n); return shelf_track(malloc(n), line); }
static void *shelf_calloc(size_t a, size_t b, int line) { shelf_size(a * b); if(allocation_limit && a*b>(size_t)allocation_limit)return NULL; return shelf_track(calloc(a, b), line); }
static void *shelf_realloc(void *p, size_t n, int line)
{
	uintptr_t was = (uintptr_t)p;
	void *q = realloc(p, n);
	if (q) { shelf_untrack((void *)was); shelf_track(q, line); }
	return q;
}
static char *shelf_strdup(const char *t, int line) { return shelf_track(strdup(t), line); }
static void shelf_free(void *p) { shelf_untrack(p); free(p); }
#define malloc(n) shelf_malloc(n, __LINE__)
#define calloc(a, b) shelf_calloc(a, b, __LINE__)
#define realloc(p, n) shelf_realloc(p, n, __LINE__)
#define strdup(t) shelf_strdup(t, __LINE__)
#define free(p) shelf_free(p)
void bb_setup_draw_selected_cover(int game){(void)game;}
void covers_collection_start(void){}
#include "../../app/ui/shelf_colors.c"
#include "bb_after_game.h"
#define bb_after_game_reveal() assert(music_queued)
#include "../../app/ui/search_match.c"
#include "../../app/ui/collection_search.c"
#include "../../app/ui/shelf.c"
#undef bb_after_game_reveal
#undef malloc
#undef calloc
#undef realloc
#undef strdup
#undef free
#include "../../app/ui/shelf_presentation.c"
#include "game_options.inc"

void shelf_scene_begin(const shelf_view *v, bool returning)
{
	if (returning) assert(!ret.sys);
	shelf_begins++;
	scene_layout = v->layout;
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
unsigned shelf_card_slot(void){return 0;}   /* shelf_card.c's (Save Slots): the Active slot here */
#endif
static bool new_visit;   // this run: the player chose Collection in the Room
static int run(char *path) {
 music_queued=false;
 if(new_visit)shelf_new_visit();
 new_visit=false;
 at=frames=0;closing=false;after_close=0;unsigned slot=0;(void)slot;int result=shelf_run(path,256 SHELF_SLOT(&slot));   /* folder builds: the card's slot too */
 if(getenv("BB_EQ_TRACE")) {
  printf("TRACE result=%d level=%d row=%d hsel=%d sort=%d held=%d settings=%d game_settings=%d cards=%d sound=%u favs=%d",result,view.level,view.row,view.hsel,view.sort,(int)view.pto,settings_calls,system_settings,cards,sound_hash,nfavs);
  for(int i=0;i<view.nrows;i++)printf(" | %s:%d:%d",view.rows[i].name,view.rows[i].n,view.sel[i]);
  puts("");
 }
 return result;
}

/* Leaving a game returns to the shelf it was started from with that game selected, also while that system's library
   is read in again after the game (the display holds the cover until then), for
   several games in a row on both systems (the owner's playtest, 2026-11-22: GBA games quit to the PlayStation
   shelf); a game started elsewhere (Home, Continue) returns to the systems screen with its own system chosen. */
static const bb_system_t *watch_sys;   /* while set: no frame shows another system's shelf */
static int wrong_frames;
static bool first_expected_frame;
static int watch_count;
static const char *watch_title;   /* while set: that system's shelf, when shown, has this game selected */
static void watch_frame(void)
{
	if (waiting_covered || !watch_sys) return;
	const shelf_row *row = &view.rows[view.row];
	if (view.level != SHELF_ONE || view.zoom != 1 || row->system != watch_sys || !row->n ||
	    (watch_count && row->n != watch_count) ||
	    (watch_title && strcmp(row->box[view.sel[view.row]].title, watch_title))) wrong_frames++;
	else if (!wrong_frames) first_expected_frame = true;
}
static void publish_during_prime(void)
{
	if (!waiting_covered) {
		// Check the worker state before the next publication can change it.
		check_reveal_pause = true;
		frame_hook = NULL;
	} else if (prime_frames == 2 && gb_count == 2) {
		gb_count = 3;
		gb_prepend = 1;
		index_gen++;
	}
}

static void return_with_cover_drain(char *path, bool deferred)
{
	shelf_continue_visit();
	shelf_played(&sys_gb, "gb/Metroid Fusion.gba");
	covers_stop();   // the game paused both workers
	defer_cover_drain = deferred;
	resumed_at_reveal = false;
	prime_frames = 3;
	frame_hook = publish_during_prime;
	nscript = 0;
	press(0, 10);
	assert(run(path) == 0);
	assert(gb_count == 3 && !defer_cover_drain && resumed_at_reveal);
	assert(prime_frames == (deferred ? 2 : 0));
	frame_hook = NULL;
	prime_frames = 0;
	gb_count = 2;
	gb_prepend = 0;
	index_gen++;
	nscript = 0;
	assert(run(path) == 0);
}

/* After a game the boxes come back with the colours they had (kept on the card), also when the library was
   published again during the game, and the first uncovered frame already shows them. A rebuild keeps them too. */
/* games named A... have no cover: no colour, known to have none */
static u32 color_of(const shelf_box *b) { return b->title[0] == 'A' ? 0 : 0xff000000u | (u32)(b->system == &sys_gb ? 0x10000 : 0x20000) | (u32)(strlen(b->title) * 77); }
static u32 accent_of(const shelf_box *b) { return color_of(b) ? ~color_of(b) : 0; }
static int colors_checked, colors_missing;
static void colors_at_first_frame(void)
{
	if (waiting_covered || colors_checked) return;
	assert(access(CACHE_FILE, F_OK));   // first frame is still before the write
	colors_checked++;
	for (int i = 0; i < nboxes; i++)
		if (boxes[i].color != color_of(&boxes[i]) || boxes[i].accent != accent_of(&boxes[i]) || boxes[i].nocover != !color_of(&boxes[i])) colors_missing++;
}
static void check_cache_files(const box_color *all, int count)
{
 int loaded = 0;
 assert(!rename(CACHE_FILE, CACHE_FILE ".bak"));   // interruption between the two renames
 box_color *roundtrip = shelf_color_cache_read(&loaded);
 assert(roundtrip && loaded == count && access(CACHE_FILE ".bak", F_OK));
 for (int i = 0; i < loaded; i++) {
  const box_color *expected = bsearch(&roundtrip[i], all, count, sizeof(*all), color_cmp);
  assert(expected && expected->color == roundtrip[i].color && expected->accent == roundtrip[i].accent);
  assert(expected->nocover == roundtrip[i].nocover && expected->logo == roundtrip[i].logo);
 }
 free(roundtrip);
 struct stat before, after;
 assert(!stat(CACHE_FILE, &before));
 assert(shelf_color_cache_queue(all, count, true));
 assert(!stat(CACHE_FILE, &after) && after.st_ino == before.st_ino);
 box_color kept = all[0];   // genuine game removal, or an early capture of the same row
 assert(shelf_color_cache_queue(&kept, 1, false));
 assert(!stat(CACHE_FILE, &after) && after.st_ino == before.st_ino);
 assert(shelf_color_cache_queue(&kept, 1, true));
 roundtrip = shelf_color_cache_read(&loaded);
 assert(roundtrip && loaded == 1 && !color_cmp(roundtrip, &kept));
 free(roundtrip);

 color_cache bad = { CACHE_MAGIC, 1, system_signature() };
 shelf_box old095[3] = {{0}};
 for (int legacy = 0; legacy < 2; legacy++) {
  FILE *out = fopen(CACHE_FILE, "wb");
  assert(out);
  assert(legacy ? fwrite(old095, sizeof(old095), 1, out) == 1 : fwrite(&bad, sizeof(bad), 1, out) == 1);
  assert(!fclose(out));
  assert(!shelf_color_cache_read(&loaded) && !loaded);
  assert(shelf_color_cache_queue(all, count, true));
  roundtrip = shelf_color_cache_read(&loaded);
  assert(roundtrip && loaded == count);
  free(roundtrip);
 }
}

static void release_while_borrowed(void *ud) { (void)ud; assert(shelf_rows_borrowed()); shelf_release(); assert(boxes && view.rows); }
static void return_keeps_colors(char *path)
{
	char dir[512], cwd[512];
	assert(getcwd(cwd, sizeof(cwd)));   // an absolute folder: the clean-up below names files from inside it
	assert((size_t)snprintf(dir, sizeof(dir), "%.400s/shelf-colors-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : cwd) < sizeof(dir));
	assert(mkdtemp(dir) && chdir(dir) == 0);
	assert(mkdir("sdmc:", 0777) == 0 && mkdir("sdmc:/3ds", 0777) == 0 && mkdir(PSX3D_DIR, 0777) == 0);
	assert(mkdir(BBP_CACHE_DIR, 0777) == 0);
	assert(mkdir(BBP_SHELF_DIR, 0777) == 0);
	defer_runs = true;
	nscript = 0; press(0, 10); assert(run(path) == 0);
	for (int i = 0; i < nboxes; i++) { boxes[i].color = color_of(&boxes[i]); boxes[i].accent = accent_of(&boxes[i]); boxes[i].nocover = !boxes[i].color; }
	// the library published again (same games): the shelves are made again and keep their colours
	index_gen++; colors_checked = colors_missing = 0; frame_hook = NULL;
	nscript = 0; press(0, 40); assert(run(path) == 0);
	for (int i = 0; i < nboxes; i++) assert(boxes[i].color == color_of(&boxes[i]) && boxes[i].nocover == !color_of(&boxes[i]));
	// a game, during which the library is published again: the kept colours come back before the uncover,
	// and so does "its logo is on the card" (a return waits only for those)
	char logo_key[sizeof(boxes[1].key)];
	strcpy(logo_key, boxes[1].key);
	boxes[1].logo = true;
	capture_colors = settled_colors = true;
	shelf_release();
	shelf_kept_colors_seat();
	assert(!shelf_nblocks && access(CACHE_FILE, F_OK));
	index_gen++;
	shelf_continue_visit();
	shelf_played(&sys_gb, "gb/Metroid Fusion.gba");
	covers_stop();
	frame_hook = colors_at_first_frame;
	deferred_peak = 0;
	nscript = 0; press(0, 10); assert(run(path) == 0);
	frame_hook = NULL;
	assert(colors_checked == 1 && !colors_missing);
	assert(!deferred_peak);   // kept colours came from linear memory, no card read
 check_cache_files(colors.v, colors.n);
	for (int i = 0; i < nboxes; i++) assert(boxes[i].logo == !strcmp(boxes[i].key, logo_key));
	// the read finished but shelf_colors_restore() has not taken it yet: the colours are not on the shelf.
	kept.saved = true; restore_done = 2; restore_data = calloc(1, sizeof(shelf_box));
	assert(!shelf_colors_ready(built));
	free(restore_data); restore_data = NULL; restore_done = 0; kept.saved = false;
	// A held-Y rescan forgets the learnt colours: a changed cover or a removed game is not painted from memory.
	view.level = SHELF_ALL; view.zoom = view.zfrom = view.zto = 0; view.pull = view.pto = 0;
	// The same games (no rebuild follows): the boxes on screen lose them at once and their cells are made again.
	unsigned layout = view.layout;
	nscript = 0; hold(KEY_Y, 90); press(0, 90);
	assert(run(path) == 0);
	for (int i = 0; i < nboxes; i++) assert(!boxes[i].color && !boxes[i].accent && !boxes[i].nocover);
	assert(view.layout != layout);
	assert(!colors.n);
	capture_colors = settled_colors = true;  // the Room has settled again with the deleted art absent
	shelf_release(); shelf_kept_colors_seat();
	index_gen++; shelf_continue_visit(); shelf_played(&sys_gb, "gb/Metroid Fusion.gba"); covers_stop();
	nscript = 0; press(0, 10); assert(run(path) == 0);
	struct stat cleared;
	assert(!stat(CACHE_FILE, &cleared) && (size_t)cleared.st_size == file_size(0));
	bool can_replace = false;
	color_cache *empty = read_cache(&can_replace);
	assert(empty && can_replace && !empty->count);
	free(empty);
	// A small cover made for a box off screen: its "no cover" is stale, here and in what is kept for after a game.
	boxes[0].nocover = true; thumbs_made++;
	nscript = 0; press(0, 2); assert(run(path) == 0);
	assert(!boxes[0].nocover);
	// A Favorites copy is the same game: its colour wins over the other copy's "no cover", in either order.
	{
		shelf_box pair[2] = { boxes[0], boxes[0] };
		pair[0].color = pair[0].accent = 0; pair[0].nocover = true;
		pair[1].color = 0xff123456; pair[1].accent = 0xff654321; pair[1].nocover = false;
		pair[0].logo = true; pair[1].logo = false;   // either copy's logo is the game's
		shelf_colors_remember(pair, 2);
		shelf_box probe = boxes[0];
		probe.color = probe.accent = 0; probe.nocover = false;
		shelf_colors_apply(&probe, 1);
		assert(probe.color == 0xff123456 && !probe.nocover && probe.logo);
		shelf_colors_remember(&pair[0], 1);   // a later "no cover" never replaces a colour
		probe.color = probe.accent = 0; probe.nocover = false;
		shelf_colors_apply(&probe, 1);
		assert(probe.color == 0xff123456);
		shelf_free(colors.v); colors.v = NULL; colors.n = 0;
	}
	// A game known only by its logo on the card (no colour yet) stays known when a small cover is made.
	{
		shelf_box only = boxes[0];
		only.color = only.accent = 0; only.nocover = false; only.logo = true;
		shelf_colors_remember(&only, 1);
		thumbs_made++;
		shelf_colors_covers_changed(boxes, nboxes);
		shelf_box probe = boxes[0];
		probe.color = probe.accent = 0; probe.logo = false;
		shelf_colors_apply(&probe, 1);
		assert(probe.logo);
		shelf_free(colors.v); colors.v = NULL; colors.n = 0;
	}
	assert(!remove(CACHE_FILE));
	// A game launched before the shelf learnt any colour (Home Continue right after the background build):
	// the kept boxes come back without colours, so a box still waits for its small cover.
	return_set(&sys_gb, "gb/Metroid Fusion.gba", true, 0);   // a return still pending when the next game starts
	shelf_release();
	assert(!ret.sys && !ret.path);
	shelf_alive_report();
	assert(!shelf_nblocks);   // after a game's return: nothing of the shelf's rides into the next game
	index_gen++;
	shelf_continue_visit(); shelf_played(&sys_gb, "gb/Metroid Fusion.gba"); covers_stop();
	nscript = 0; press(0, 10); assert(run(path) == 0);
	for (int i = 0; i < nboxes; i++) assert(!boxes[i].color && !boxes[i].nocover);   /* nothing known: a spine waits for its small cover */
	{   /* A screen opened from the shelf (Options, the card's shortcut screen) may start a game session, which releases the
	       menu: with the rows borrowed the shelf it still draws stays, and the guard ends with the call. */
		const shelf_row *keep = view.rows;
		assert(boxes && keep && !shelf_rows_borrowed());
		shelf_borrow_rows(release_while_borrowed, NULL);
		assert(boxes && view.rows == keep && !shelf_rows_borrowed());
	}
	defer_runs = false;
	char file[600];
	snprintf(file, sizeof(file), "%s/%s", dir, CACHE_FILE);
	remove(file);
	snprintf(file, sizeof(file), "%s/" BBP_SHELF_DIR, dir); rmdir(file);
	snprintf(file, sizeof(file), "%s/" BBP_CACHE_DIR, dir); rmdir(file);
	snprintf(file, sizeof(file), "%s/" PSX3D_DIR, dir); rmdir(file);
	snprintf(file, sizeof(file), "%s/sdmc:/3ds", dir); rmdir(file);
	snprintf(file, sizeof(file), "%s/sdmc:", dir); rmdir(file);
	assert(chdir(cwd) == 0 && rmdir(dir) == 0);
}
/* The covered return waits for the spines' final look (readiness), not for a fixed quarter second; a look that
   never gets ready is shown at the one-second cap. */
static void return_waits_for_art(char *path, int frames_needed, bool capped)
{
	shelf_continue_visit();
	shelf_played(&sys_gb, "gb/Metroid Fusion.gba");
	covers_stop();
	prime_frames = frames_needed;
	nscript = 0; press(0, 10); assert(run(path) == 0);
	if (capped) assert(prime_frames > 0 && prime_frames <= frames_needed - 55 && prime_frames >= frames_needed - 66);
	else assert(prime_frames == 0);
	prime_frames = 0;
}

/* A return to the shelf kept at its launch: its spines' colours are in the kept block, so the reveal does not wait for
   the library worker's colour read (on the Old 3DS behind the library's load and the return's card writes, 1.1-1.5 s).
   The same return with nothing kept for that shelf (a Home Continue, another system's) waits for it, to the cap. */
static void return_takes_kept_shelf(char *path)
{
	for (int kept_for = 0; kept_for < 4; kept_for++) {
		shelf_continue_visit();
		shelf_played(&sys_gb, "gb/Metroid Fusion.gba");
		covers_stop();
		kept_shelf_sys = kept_for == 0 || kept_for == 3 ? &sys_gb : kept_for == 1 ? &sys_ps : NULL;
		kept.saved = true; restore_done = 0; bb_shelf_colors_restore_cancel();   // kept boxes, their read held
		defer_held = true;
		prime_frames = kept_for == 3 ? 200 : 6;   // 3: a kept shelf whose spines never get final
		nscript = 0; press(0, 10); assert(run(path) == 0);
		assert(!shelf_colors_ready(built));   // the worker's read never came
		if (kept_for == 0) assert(prime_frames == 0);   // shown once its spines were final: no wait for the read
		else if (kept_for == 3) assert(prime_frames >= 200 - 66 && prime_frames <= 200 - 55);   // primed, then the cap showed it
		else assert(prime_frames == 6);   // never primed: the one-second cap showed it
		defer_held = false; kept_shelf_sys = NULL; prime_frames = 0;
		kept.saved = false; restore_done = 0; bb_shelf_colors_restore_cancel();
	}
}

static void publish_ps_during_slow_scan(void)
{
	if (!ps_count && frames >= 40) {
		ps_count = 4;
		index_gen++;
	}
	watch_frame();
}
/* One rule for the systems list: A opens the shelf that was highlighted when A was pressed, and what is highlighted
   is the row the keys act on. Random key scripts (with the library republishing in the middle) must never open a
   shelf other than the one shown just before. */
static const bb_system_t *focus_shown;   /* the system of the highlighted row, as of the last presented frame */
static int focus_level = -1, focus_opened, focus_bad;
static void focus_frame(void)
{
	if (view.hsel >= view.nrows) return;
	if (focus_level == SHELF_ALL && view.level == SHELF_ONE) {
		focus_opened++;
		if (rows[view.row].system != focus_shown) focus_bad++;
	}
	focus_level = view.level;
	focus_shown = rows[view.hsel].system;
}
static void focus_fuzz(unsigned seed, char *path)
{
	static const u32 pool[] = { 0, 0, 0, KEY_UP, KEY_DOWN, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_A, KEY_A, KEY_B, KEY_L, KEY_R, KEY_X,
		KEY_DOWN | KEY_A, KEY_UP | KEY_A };
	for (unsigned run_no = 0; run_no < 200; run_no++) {
		unsigned s = seed * 7919u + run_no * 104729u + 1;
		nscript = 0;
		for (int i = 0; i < 60; i++) {
			s = s * 1103515245u + 12345u;
			press(pool[(s >> 16) % (sizeof(pool) / sizeof(pool[0]))], (s >> 8) % 3 == 0 ? (int)((s >> 4) % 20) : 0);
		}
		press(KEY_START, 0);
		if ((s >> 12) % 2) { reload_at = 5 + (int)((s >> 3) % 80); reload_count = 3; }   /* a library publishing in the middle */
		to_all(); view.hsel = 1 + (int)(run_no % 2);
		focus_level = SHELF_ALL; focus_shown = rows[view.hsel].system;
		frame_hook = focus_frame;
		run(path);
		frame_hook = NULL;
		reload_at = 0; reload_count = 2; gb_count = 2; gb_prepend = 0;
	}
	assert(focus_opened > 100 && focus_bad == 0);
}
/* publications in a fixed order (the frame hook): the played system's partial list, the shared scan complete while
   that list is not final, then the system's full list, final */
static const bb_system_t *order_sys;
static int order_step;
static void ordered_publications(void)
{
	watch_frame();
	if (!order_sys) return;
	if (order_step == 0 && frames >= 20) {   /* partial: GBA "A new game" at row 0 / PS1 the first three games */
		if (order_sys == &sys_gb) { gb_prepend = 1; gb_count = 1; gb_final = false; } else { ps_count = 3; ps_final = false; }
		index_gen++; order_step = 1;
	} else if (order_step == 1 && frames >= 40) {   /* the shared scan is complete; the system's own list is not */
		scans++; index_scanning = false; order_step = 2;
	} else if (order_step == 2 && frames >= 120) {   /* the system publishes the rest: GBA Metroid at row 0 */
		if (order_sys == &sys_gb) { gb_prepend = 0; gb_count = 3; gb_final = true; } else { ps_count = 4; ps_final = true; }
		index_gen++; order_step = 3;
	}
}
/* the retry's scan completes when its publication lands (a COMPLETE status from then on) */
static void retry_completes(void)
{
	if (!reload_at && scan_status != BB_INDEX_COMPLETE && gb_count) { scan_status = BB_INDEX_COMPLETE; gb_final = true; }
}
enum { FROM_SHELF, FROM_HOME };
static void play_and_quit(char *path, const bb_system_t *s, int game, int from, int reload, bool early_key, bool started)
{
	int r = row_of(s, -1);
	assert(r > 0);
	bb_catalog_item item;
	if (from == FROM_SHELF) {   /* as launch() records it, after the player chose the box (also after a letter jump) */
		view.level = SHELF_ONE; view.row = view.hsel = r; view.sel[r] = game; view.zoom = view.zfrom = view.zto = 1;
		assert(bb_library_item(s, rows[r].box[game].row, &item));
		launched_sys = s;
		snprintf(launched_path, sizeof(launched_path), "%s", item.path);
		visit.launched_here = true;
	} else {
		view.level = SHELF_ALL; view.row = view.hsel = 1; view.zoom = view.zfrom = view.zto = 0;   /* not on its shelf */
		assert(bb_library_item(s, game, &item));
	}
	view.pull = view.pfrom = view.pto = 0;
	shelf_release();   /* before every game: the shelves give their memory to it */
	if (reload) { gb_count = s == &sys_gb ? 0 : gb_count; index_gen++; reload_at = reload; }   /* read in again */
	if (started) shelf_played(s, item.path);   /* a start that failed reports nothing (main.c) */
	nscript = 0;
	if (early_key) { press(0, 2); press(KEY_RIGHT, 0); }
	for (int i = 0; i < 200; i++) script[nscript++] = 0;
	watch_sys = from == FROM_SHELF && started ? s : NULL;
	watch_title = watch_sys ? item.title : NULL;
	unsigned waits = covered_waits;
	wrong_frames = 0; frame_hook = watch_frame;
	assert(run(path) == 0);
	frame_hook = NULL; watch_sys = NULL; watch_title = NULL;
	assert(!wrong_frames);
	if (reload && s == &sys_gb && started) assert(covered_waits > waits);
	const shelf_row *row = &view.rows[from == FROM_SHELF ? view.row : view.hsel];
	assert(row->system == s);   /* its own system, never another (nor the first) */
	if (from == FROM_SHELF) {
		assert(view.level == SHELF_ONE && view.zoom == 1);
		assert(!strcmp(row->box[view.sel[view.row]].title, item.title));   /* that game selected */
	} else assert(view.level == SHELF_ALL);
}
static void return_to_played_system(char *path)
{
	sys_ps.release_year = 2000; real_order = true; gb_count = 2; reload_at = 0; index_gen++;
	nscript = 0; assert(run(path) == 0 && view.nrows == 3);
	/* A cached copy of the whole catalog can be revealed during its rescan. */
	kept.nrows = view.nrows; kept.nboxes = nboxes; kept.generation = generation; kept.games = boxes_games(&view, boxes, nboxes, true);
	scan_status = BB_INDEX_SCANNING;
	assert(return_catalog_ready());
	index_gen++;
	assert(!return_catalog_ready());   /* not built from what is published now */
	/* The index publishes the same games again (after a game, before its scan ends): once built, it is the
	   shelf we left, whatever the publication count (the White waited ~0.5 s for every list here). */
	build();
	assert(generation == library_key() && generation != kept.generation && return_catalog_ready());
	/* other games: not the shelf we left */
	gb_count = 3; index_gen++; build();
	assert(!return_catalog_ready());
	gb_count = 2; index_gen++; build();
	kept.nrows = 0; scan_status = BB_INDEX_COMPLETE;
	nscript = 0; assert(run(path) == 0);
	/* the last game of an earlier session was a PlayStation one: the saved Continue names it; it plays no part */
	snprintf(g_cfg.last_game_path, sizeof(g_cfg.last_game_path), "ps/Silent Hill.cue");
	struct { const bb_system_t *s; int game, from, reload; bool key, started; } seq[] = {
		{ &sys_gb, 1, FROM_SHELF, 0, false, true },    /* the first GBA return */
		{ &sys_gb, 0, FROM_SHELF, 0, false, true },    /* the next ones */
		{ &sys_gb, 1, FROM_SHELF, 20, false, true },   /* its library read in again after the game */
		{ &sys_gb, 0, FROM_SHELF, 20, true, true },    /* ... and a key pressed before it is back */
		{ &sys_ps, 3, FROM_SHELF, 0, false, true },    /* mixed systems: a PlayStation game in between */
		{ &sys_ps, 0, FROM_SHELF, 20, false, true },   /* the other library read in again: its shelf stays */
		{ &sys_gb, 1, FROM_SHELF, 20, true, true },    /* back to GBA */
		{ &sys_gb, 1, FROM_SHELF, 20, false, false },  /* a start that failed: the same shelf and game */
		{ &sys_ps, 3, FROM_SHELF, 0, false, false },
		{ &sys_gb, 1, FROM_SHELF, 20, true, false },   /* a failed start, Right while GBA is read in: still opens */
		{ &sys_gb, 0, FROM_HOME, 20, true, true },     /* started from Home / Continue: the systems, its system */
		{ &sys_ps, 1, FROM_HOME, 0, false, true },
		{ &sys_gb, 1, FROM_SHELF, 0, true, true },     /* and from its shelf again afterwards */
	};
	for (unsigned k = 0; k < sizeof(seq) / sizeof(*seq); k++)
		play_and_quit(path, seq[k].s, seq[k].game, seq[k].from, seq[k].reload, seq[k].key, seq[k].started);
	/* A during the cover can't open another shelf or take out the selected game. */
	{
		int r = row_of(&sys_gb, -1);
		view.level = SHELF_ONE; view.row = view.hsel = r; view.sel[r] = 1;
		bb_catalog_item item; assert(bb_library_item(&sys_gb, rows[r].box[1].row, &item));
		launched_sys = &sys_gb; snprintf(launched_path, sizeof(launched_path), "%s", item.path);
		visit.launched_here = true;
		shelf_release(); gb_count = 0; index_gen++; reload_at = 60;
		shelf_played(&sys_gb, item.path);
		nscript = 0; press(0, 40); press(KEY_A, 0);
		for (int i = 0; i < 200; i++) script[nscript++] = 0;
		assert(run(path) == 0 && view.level == SHELF_ONE && view.rows[view.row].system == &sys_gb && !view.pto);
	}
	/* Metroid Fusion quit; the rescan finds a new game sorted ahead of it (its catalog row moves): a partial
	   publication with only the new game does not use the return up; when Metroid is published it is selected by
	   its path, not by its old row */
	{
		int r = row_of(&sys_gb, -1);
		view.level = SHELF_ONE; view.row = view.hsel = r;
		for (int i = 0; i < rows[r].n; i++) if (!strcmp(rows[r].box[i].title, "Metroid Fusion")) view.sel[r] = i;
		bb_catalog_item item; assert(bb_library_item(&sys_gb, rows[r].box[view.sel[r]].row, &item));
		launched_sys = &sys_gb; snprintf(launched_path, sizeof(launched_path), "%s", item.path); visit.launched_here = true;
		shelf_release(); gb_count = 0; gb_prepend = 1; index_gen++; index_scanning = true;
		shelf_played(&sys_gb, item.path);
		reload_at = 20; reload_count = 1;       /* partial: "A new game" only */
		reload2_at = 120; reload2_count = 3; reload2_prepend = 1;   /* complete: the new game, Metroid, Advance Wars */
		watch_sys = &sys_gb; wrong_frames = 0; frame_hook = watch_frame;
		nscript = 0; for (int i = 0; i < 300; i++) script[nscript++] = 0;
		assert(run(path) == 0 && !wrong_frames);
		frame_hook = NULL; watch_sys = NULL;
		const shelf_row *row = &view.rows[view.row];
		assert(view.level == SHELF_ONE && row->system == &sys_gb && row->n == 3);
		assert(!strcmp(row->box[view.sel[view.row]].title, "Metroid Fusion"));
		gb_prepend = 0; gb_count = 2; index_gen++;
		nscript = 0; assert(run(path) == 0);
	}
	/* the played game renamed on the card while it ran: the scan after the quit completes without it (the return waits
	   on its system's shelf until then), then that shelf with the one played last chosen */
	{
		int r = row_of(&sys_gb, -1);
		view.level = SHELF_ONE; view.row = view.hsel = r; view.sel[r] = 0;
		bb_catalog_item item; assert(bb_library_item(&sys_gb, rows[r].box[0].row, &item));
		launched_sys = &sys_gb; snprintf(launched_path, sizeof(launched_path), "%s", item.path); visit.launched_here = true;
		shelf_release();
		shelf_played(&sys_gb, item.path);           /* reported first */
		gb_renamed = true; index_gen++; index_scanning = true;
		reload_at = 60; reload_count = 2;           /* that scan completes later, in this visit */
		nscript = 0; for (int i = 0; i < 200; i++) script[nscript++] = 0;
		watch_sys = &sys_gb; wrong_frames = 0; frame_hook = watch_frame;
		assert(run(path) == 0 && !wrong_frames && view.level == SHELF_ONE && view.rows[view.row].system == &sys_gb);
		frame_hook = NULL; watch_sys = NULL;
		assert(!strcmp(view.rows[view.row].box[view.sel[view.row]].title, "Advance Wars"));   /* played last */
		gb_renamed = false; index_gen++; nscript = 0; assert(run(path) == 0);
	}
	/* A and B during the cover don't act on the new shelf. */
	{
		int r = row_of(&sys_gb, -1);
		view.level = SHELF_ONE; view.row = view.hsel = r; view.sel[r] = 1;
		bb_catalog_item item; assert(bb_library_item(&sys_gb, rows[r].box[1].row, &item));
		launched_sys = &sys_gb; snprintf(launched_path, sizeof(launched_path), "%s", item.path); visit.launched_here = true;
		shelf_release(); gb_count = 0; index_gen++; reload_at = 120;
		shelf_played(&sys_gb, item.path);
		nscript = 0; press(0, 40); press(KEY_A, 40); press(KEY_B, 0);
		for (int i = 0; i < 200; i++) script[nscript++] = 0;
		assert(run(path) == 0 && view.level == SHELF_ONE && view.rows[view.row].system == &sys_gb);
		gb_count = 2;
	}
	/* the played system's scan completes empty: the return is over; a later scan in the same visit bringing that
	   system back changes nothing */
	{
		int r = row_of(&sys_gb, -1);
		view.level = SHELF_ONE; view.row = view.hsel = r; view.sel[r] = 0;
		launched_sys = &sys_gb; snprintf(launched_path, sizeof(launched_path), "gb/Metroid Fusion.gba"); visit.launched_here = true;
		shelf_release(); gb_count = 0; index_gen++;
		shelf_played(&sys_gb, "gb/Metroid Fusion.gba");
		scans++;            /* the scan after the game is complete: no GBA shelf */
		reload_at = 100;    /* a later scan brings GBA back */
		nscript = 0; for (int i = 0; i < 250; i++) script[nscript++] = 0;
		assert(run(path) == 0 && view.nrows == 3 && view.level == SHELF_ALL);
	}
	/* after a PlayStation game the index comes back from its cache with the same games, so its generation is kept;
	   its publication lands while the shelf is being built (GBA not counted yet when the systems were listed, counted
	   when the build ended): the shelf is made again once it has settled, the GBA shelf is not lost (2026-11-27) */
	{
		int r = row_of(&sys_ps, -1);
		view.level = SHELF_ONE; view.row = view.hsel = r; view.sel[r] = 0;
		bb_catalog_item item; assert(bb_library_item(&sys_ps, rows[r].box[0].row, &item));
		launched_sys = &sys_ps; snprintf(launched_path, sizeof(launched_path), "%s", item.path); visit.launched_here = true;
		shelf_release(); gb_count = 0; publish_mid_build = true;   /* index_gen unchanged */
		shelf_played(&sys_ps, item.path);
		nscript = 0; for (int i = 0; i < 120; i++) script[nscript++] = 0;
		assert(run(path) == 0 && !publish_mid_build && gb_count == 2);
		assert(view.nrows == 3 && row_of(&sys_gb, -1) >= 0 && rows[row_of(&sys_gb, -1)].n == 2);
	}
	/* a PlayStation shelf that disappears while its library is read in again and comes back in the same visit: that
	   shelf, that game, no other system's shelf meanwhile */
	{
		int r = row_of(&sys_ps, -1);
		view.level = SHELF_ONE; view.row = view.hsel = r; view.sel[r] = 2;
		bb_catalog_item item; assert(bb_library_item(&sys_ps, rows[r].box[2].row, &item));
		launched_sys = &sys_ps; snprintf(launched_path, sizeof(launched_path), "%s", item.path); visit.launched_here = true;
		shelf_release(); ps_count = 0; index_gen++; index_scanning = true;
		shelf_played(&sys_ps, item.path);
		ps_reload_at = 40;
		nscript = 0; for (int i = 0; i < 200; i++) script[nscript++] = 0;
		watch_sys = &sys_ps; wrong_frames = 0; frame_hook = watch_frame;
		assert(run(path) == 0 && !wrong_frames);
		frame_hook = NULL; watch_sys = NULL;
		assert(view.level == SHELF_ONE && view.rows[view.row].system == &sys_ps);
		assert(!strcmp(view.rows[view.row].box[view.sel[view.row]].title, item.title));
	}
	/* a partial publication puts "A new game" where the next one puts Metroid (catalog rows move): the selection follows
	   the path through each build, never a row index, and Metroid is chosen once the scan is complete */
	{
		int r = row_of(&sys_gb, -1);
		view.level = SHELF_ONE; view.row = view.hsel = r; view.sel[r] = 0;
		launched_sys = &sys_gb; snprintf(launched_path, sizeof(launched_path), "gb/Metroid Fusion.gba"); visit.launched_here = true;
		shelf_release(); gb_count = 0; index_gen++; index_scanning = true;
		shelf_played(&sys_gb, "gb/Metroid Fusion.gba");
		gb_prepend = 1; reload_at = 20; reload_count = 1;                 /* partial: row 0 "A new game" */
		reload2_at = 90; reload2_count = 3; reload2_prepend = 0;          /* row 0 Metroid, row 2 "A new game" */
		nscript = 0; for (int i = 0; i < 260; i++) script[nscript++] = 0;
		watch_sys = &sys_gb; watch_title = "Metroid Fusion"; wrong_frames = 0; frame_hook = watch_frame;
		assert(run(path) == 0 && !wrong_frames);   /* never another game selected on its shelf, not even for a frame */
		frame_hook = NULL; watch_sys = NULL; watch_title = NULL;
		const shelf_row *row = &view.rows[view.row];
		assert(view.level == SHELF_ONE && row->system == &sys_gb && row->n == 3);
		assert(!strcmp(row->box[view.sel[view.row]].title, "Metroid Fusion"));
		gb_prepend = 0; gb_count = 2; index_gen++; nscript = 0; assert(run(path) == 0);
	}
	/* Metroid is on the first partial publication, but the first visible frame
	   must already include the boxes from the next publication. */
	{
		int r = row_of(&sys_gb, -1);
		view.level = SHELF_ONE; view.row = view.hsel = r; view.sel[r] = 0;
		launched_sys = &sys_gb; snprintf(launched_path, sizeof(launched_path), "gb/Metroid Fusion.gba"); visit.launched_here = true;
		shelf_release(); gb_count = 0; gb_prepend = 0; index_gen++; index_scanning = true;
		shelf_played(&sys_gb, "gb/Metroid Fusion.gba");
		reload_at = 20; reload_count = 1;                                 /* partial: Metroid only */
		reload2_at = 90; reload2_count = 3; reload2_prepend = 1;          /* "A new game", Metroid, Advance Wars */
		nscript = 0; for (int i = 0; i < 260; i++) script[nscript++] = 0;
		watch_sys = &sys_gb; watch_title = "Metroid Fusion"; watch_count = 3;
		frame_hook = watch_frame; first_expected_frame = false; wrong_frames = 0;
		prime_frames = theme_is_room() ? 3 : 0;
		assert(run(path) == 0 && first_expected_frame && !wrong_frames);
		assert(!prime_frames);
		frame_hook = NULL; watch_sys = NULL; watch_title = NULL; watch_count = 0;
		const shelf_row *row = &view.rows[view.row];
		assert(view.level == SHELF_ONE && row->system == &sys_gb && row->n == 3);
		assert(!strcmp(row->box[view.sel[view.row]].title, "Metroid Fusion"));
		gb_prepend = 0; gb_count = 2; index_gen++; nscript = 0; assert(run(path) == 0);
	}
	/* Rebuild during priming, then exercise a drain that outlasts the cover. */
	if (theme_is_room()) {
		return_with_cover_drain(path, false);
		return_with_cover_drain(path, true);
	}

	/* Metroid quit; GBA publishes a partial list with "A new game"; the SHARED scan finishes
	   before GBA publishes Metroid (its own list not final yet); then GBA publishes Metroid at that game's old row.
	   Never "A new game" chosen, not even for a frame: the return waits for GBA's own final list */
	{
		int r = row_of(&sys_gb, -1);
		view.level = SHELF_ONE; view.row = view.hsel = r; view.sel[r] = 0;
		launched_sys = &sys_gb; snprintf(launched_path, sizeof(launched_path), "gb/Metroid Fusion.gba"); visit.launched_here = true;
		shelf_release(); gb_count = 0; index_gen++; index_scanning = true;
		shelf_played(&sys_gb, "gb/Metroid Fusion.gba");
		order_sys = &sys_gb; order_step = 0; frame_hook = ordered_publications;
		nscript = 0; for (int i = 0; i < 300; i++) script[nscript++] = 0;
		watch_sys = &sys_gb; watch_title = "Metroid Fusion"; wrong_frames = 0;
		assert(run(path) == 0 && !wrong_frames);
		frame_hook = NULL; watch_sys = NULL; watch_title = NULL; order_sys = NULL;
		const shelf_row *row = &view.rows[view.row];
		assert(view.level == SHELF_ONE && row->system == &sys_gb && !strcmp(row->box[view.sel[view.row]].title, "Metroid Fusion"));
		gb_prepend = 0; gb_count = 2; index_gen++; nscript = 0; assert(run(path) == 0);
	}
	/* The played game comes back early, while the card scan takes longer than the reveal deadline. */
	{
		const int r = row_of(&sys_ps, -1);
		view.level = SHELF_ONE; view.row = view.hsel = r; view.sel[r] = 0;
		bb_catalog_item item; assert(bb_library_item(&sys_ps, rows[r].box[0].row, &item));
		launched_sys = &sys_ps; snprintf(launched_path, sizeof(launched_path), "%s", item.path);
		visit.launched_here = true;
		shelf_release(); ps_count = 0; index_gen++; index_scanning = true;
		scan_status = BB_INDEX_SCANNING; ps_final = false;
		shelf_played(&sys_ps, item.path);
		watch_sys = &sys_ps; watch_title = item.title; first_expected_frame = false; wrong_frames = 0;
		frame_hook = publish_ps_during_slow_scan;
		nscript = 0; press(0, 220);
		const unsigned waits = covered_waits;
		assert(run(path) == 0 && first_expected_frame && !wrong_frames && index_scanning);
		assert(covered_waits - waits < 180);
		frame_hook = NULL; watch_sys = NULL; watch_title = NULL;
		scan_status = BB_INDEX_COMPLETE; index_scanning = false; ps_final = true;
	}
	/* the mirror for the PlayStation: its partial list lacks the game when the shared scan finishes; then it publishes */
	{
		int r = row_of(&sys_ps, -1);
		view.level = SHELF_ONE; view.row = view.hsel = r; view.sel[r] = 0;
		bb_catalog_item item; assert(bb_library_item(&sys_ps, 3, &item));   /* Crash Bandicoot, the last catalog row */
		for (int i = 0; i < rows[r].n; i++) if (rows[r].box[i].row == 3) view.sel[r] = i;
		launched_sys = &sys_ps; snprintf(launched_path, sizeof(launched_path), "%s", item.path); visit.launched_here = true;
		shelf_release(); ps_count = 0; index_gen++; index_scanning = true;
		shelf_played(&sys_ps, item.path);
		order_sys = &sys_ps; order_step = 0; frame_hook = ordered_publications;
		nscript = 0; for (int i = 0; i < 300; i++) script[nscript++] = 0;
		watch_sys = &sys_ps; watch_title = item.title; wrong_frames = 0;
		assert(run(path) == 0 && !wrong_frames);
		frame_hook = NULL; watch_sys = NULL; watch_title = NULL; order_sys = NULL;
		const shelf_row *row = &view.rows[view.row];
		assert(view.level == SHELF_ONE && row->system == &sys_ps && !strcmp(row->box[view.sel[view.row]].title, item.title));
	}
	/* Metroid quit; the SD scan fails before it finds any game; the player holds Y to retry; GBA then publishes
	   "A new game" first: the failed scan ended the return (it could not tell where Metroid is), nothing opens by
	   itself */
	{
		int r = row_of(&sys_gb, -1);
		view.level = SHELF_ONE; view.row = view.hsel = r; view.sel[r] = 0;
		launched_sys = &sys_gb; snprintf(launched_path, sizeof(launched_path), "gb/Metroid Fusion.gba"); visit.launched_here = true;
		shelf_release(); gb_count = 0; index_gen++;
		shelf_played(&sys_gb, "gb/Metroid Fusion.gba");
		scans++; scan_status = BB_INDEX_ERROR;   /* the scan after the game ended in an SD error, no games: */
		gb_final = false;                         /* the index is not complete, so neither is GBA's list */
		/* the retry (Y held, or any later scan): "A new game" published first; no key here, so only the failed scan
		   can have ended the return */
		nscript = 0; for (int i = 0; i < 330; i++) script[nscript++] = 0;
		gb_prepend = 1; reload_at = 200; reload_count = 1;
		frame_hook = retry_completes;
		assert(run(path) == 0);
		frame_hook = NULL;
		assert(!(view.level == SHELF_ONE && view.rows[view.row].system == &sys_gb));   /* no GBA shelf opened by itself */
		assert(!ret.sys);
		scan_status = BB_INDEX_COMPLETE; gb_final = true; gb_prepend = 0; gb_count = 2; index_gen++; nscript = 0; assert(run(path) == 0);
	}
	/* Home Continue can play a game absent from a capped or stalled catalog.
	   The cover must clear and the revealed GBA shelf must take Back and Start. */
	{
		shelf_continue_visit();
		shelf_played(&sys_gb, "gb/Outside the published catalog.gba");
		gb_final = false;
		nscript = 0; press(0, 240); press(KEY_B, 10); press(KEY_START, 0);
		watch_sys = &sys_gb; wrong_frames = 0; first_expected_frame = false; frame_hook = watch_frame;
		unsigned waits = covered_waits;
		assert(run(path) == 0 && view.level == SHELF_ALL && rows[view.hsel].system == &sys_gb);
		assert(covered_waits > waits && covered_waits - waits <= 181);
		assert(first_expected_frame);
		frame_hook = NULL; watch_sys = NULL; gb_final = true;
	}
	/* X during the cover doesn't change the sort or cancel the return. */
	{
		int r = row_of(&sys_gb, -1);
		view.level = SHELF_ONE; view.row = view.hsel = r; view.sel[r] = 0;
		launched_sys = &sys_gb; snprintf(launched_path, sizeof(launched_path), "gb/Metroid Fusion.gba"); visit.launched_here = true;
		shelf_release(); gb_count = 0; index_gen++;
		shelf_played(&sys_gb, "gb/Metroid Fusion.gba");
		reload_at = 80;
		nscript = 0; press(0, 30); press(KEY_X, 0); for (int i = 0; i < 200; i++) script[nscript++] = 0;
		assert(run(path) == 0 && view.nrows == 3 && view.level == SHELF_ONE && view.rows[view.row].system == &sys_gb);
		assert(view.sort == SHELF_SORT_AZ);
		view.sort = SHELF_SORT_AZ;
	}
	/* the real start through the keys (the Room's taken-out box, a list's game) on the GBA shelf, then its return */
	{
		int r = row_of(&sys_gb, -1);
		view.level = SHELF_ONE; view.row = view.hsel = r; view.sel[r] = 1; view.zoom = view.zfrom = view.zto = 1;
		view.pull = view.pfrom = view.pto = 0;
		const bool list = !theme_is_room();
		nscript = 0;
		if (list) press(KEY_A, 0); else { press(0, 70); press(KEY_A, 100); press(KEY_A, 70); }
		assert(run(path) == 1 && launched_sys == &sys_gb && !strcmp(launched_path, "gb/Metroid Fusion.gba"));
		shelf_release(); gb_count = 0; index_gen++; reload_at = 20;
		shelf_played(&sys_gb, "gb/Metroid Fusion (prepared).gba");   /* the system may report another path */
		nscript = 0; press(0, 2); press(KEY_RIGHT, 0); for (int i = 0; i < 200; i++) script[nscript++] = 0;
		assert(run(path) == 0 && view.level == SHELF_ONE && view.rows[view.row].system == &sys_gb);
		assert(!strcmp(view.rows[view.row].box[view.sel[view.row]].title, "Metroid Fusion"));
	}
	g_cfg.last_game_path[0] = 0;
	sys_ps.release_year = 2002; real_order = false; reload_at = 0; gb_count = 2; index_gen++;
	nscript = 0; assert(run(path) == 0);
}

static void relaunch_after_hands_wait(char *path)
{
	if (!theme_is_room()) return;
	view.sort = SHELF_SORT_AZ;
	build();
	for (int fallback = 0; fallback < 2; fallback++) {
		shelf_show(&sys_gb, "gb/Metroid Fusion.gba");
		hands_ready_at = clock_ticks + (fallback ? SYSCLOCK_ARM11 * 4 : SYSCLOCK_ARM11 * 3 / 10);   /* inside the hands wait (UI_SHELF_HANDS_WAIT_S), or past it */
		unsigned before = hands_fallbacks;
		nscript = 0;
		press(0, 4);
		press(KEY_LEFT, 4);      /* Advance Wars on the shelf that just returned */
		press(KEY_A, fallback ? 125 : 2);   /* a repeat early, or well into the wait */
		press(KEY_A, 300);       /* keep the repeat even if the hands wait runs out */
		assert(run(path) == 1 && !strcmp(path, "gb/Advance Wars.gba"));
		assert(hands_fallbacks == before + (unsigned)fallback);
	}
	hands_ready_at = 0;
	puts("PASS: a rapid same-shelf relaunch survives a late or timed-out hands load");
}

static void delayed_take_out(void)
{
 shelf_view before = view;
 page_turn_host_t turns = page_turn_host;
 const unsigned original_sound = sound_hash;
 shelf_repeat repeat = {0};
 shelf_hold rescan = {0};
 bool launching = false, postcard = false;
 view.level = SHELF_ONE;
 view.row = 1;
 page_turn_host = (page_turn_host_t){0};

 full_cover_ready = false;
 shelf_game_keys(KEY_A, 0, &repeat, &rescan, &launching, &postcard);
 assert(want_out >= 0 && view.pto == 0 && sound_hash == original_sound && !page_turn_host.opened);
 step(1.0f / 60.0f);
 full_cover_ready = true;
 shelf_game_keys(0, 0, &repeat, &rescan, &launching, &postcard);
 assert(want_out < 0 && view.pto == 1 && page_turn_host.opened == 1 && !launching && !postcard);
 page_turn_host_frame(draw_bottom);
 assert(page_turn_host.started[0] == 1 && page_turn_host.sounds == 1);

 step(.2f);
 shelf_game_keys(KEY_B, 0, &repeat, &rescan, &launching, &postcard);
 assert(view.pto == 0 && page_turn_host.closed == 1);
 page_turn_host_frame(draw_bottom);
 step(.02f);
 assert(putting_back());
 shelf_game_keys(KEY_A, 0, &repeat, &rescan, &launching, &postcard);
 assert(view.pto == 1 && page_turn_host.opened == 2 && !launching && !postcard);
 page_turn_host_frame(draw_bottom);
 assert(page_turn_host.started[0] == 2 && page_turn_host.started[1] == 1 && page_turn_host.sounds == 3);

 view = before;
 page_turn_host = turns;
 sound_hash = original_sound;
 follow = follow_back = (ui_follow){0};
}

typedef struct { unsigned ticks, draws; } entry_probe;
static void entry_tick(void *ud, float dt)
{
 entry_probe *probe = ud;
 assert(dt >= 0 && dt <= .1f);
 probe->ticks++;
}
static bool entry_settled(void *ud) { return ((entry_probe *)ud)->ticks == 3; }
static void entry_draw(void *ud)
{
 entry_probe *probe = ud;
 assert(page_turn_host.started[0] == 1 && page_turn_host.sounds == 1);
 probe->draws++;
}
static void collection_entry(char *path, size_t cap)
{
 entry_probe probe = {0};
 const ui_destination entry = { .userdata = &probe, .tick = entry_tick, .settled = entry_settled, .draw_top = entry_draw };
 at = frames = nscript = 0;
 closing = false;
 press(0, 4);
 press(KEY_B, 0);
 theme_select_look(BB_LOOK_ROOM);
 in_room = true;
 shelf_new_visit();
 page_turn_host = (page_turn_host_t){0};
 ui_page_navigate(PAGE_COLLECTION_OPEN);
 unsigned slot = 0;
 (void)slot;
 assert(shelf_run_destination(path, cap, &entry SHELF_SLOT(&slot)) == 4);
 assert(probe.ticks == 3 && probe.draws == 2 && page_turn_host.started[0] == 1);
}

static void collection_look_change(char *path, int original, bool success)
{
 in_room = false;
 room_available = success;
 settings_to_room = true;
 theme_select(original);
 unsigned before_cases = room_cases, before_prepares = room_prepares, before_begins = shelf_begins;
 cards = nscript = 0;
 view.level = SHELF_ALL;
 press(KEY_SELECT, 3);
 press(KEY_B, 0);
 assert(run(path) == 4);
 assert(theme_is_room() == success && in_room == success);
 assert(theme_saved_index() == (success ? theme_default() : original));
 assert(room_cases == before_cases + success && room_prepares == before_prepares + success);
 assert(shelf_begins == before_begins + 1 + success);
 assert(cards == !success);
 if (!success) assert(strstr(card_title, "open its room"));
 settings_to_room = false;
 theme_select(original);
 in_room = false;
}
static const char *const tag_test_files[] = {
	"nes/\xe4\xb8\x89\xe7\x9b\xae\xe7\xab\xa5\xe5\xad\x90.nes",
	"nes/\xe4\xb8\x89\xe7\x9b\xae\xe7\xab\xa5\xe5\xad\x90[\xe6\x97\xa0\xe9\x99\x90HP].nes",
	"nes/Super Mario Bros (USA) [!].nes",
	"sfc/Super Mario World.sfc",
	"sfc/Super Mario World [Kaizo].sfc",
	"nes/Game (USA) (v1.0).nes",
	"nes/Game (USA) (v1.1).nes",
};
static const char *const tag_test_exts[] = { ".nes", ".sfc", NULL };
static bool tag_test_catalog(int row, bb_catalog_item *o)
{
	if (row < 0 || row >= (int)(sizeof(tag_test_files) / sizeof(tag_test_files[0]))) return false;
	memset(o, 0, sizeof(*o));
	const char *base = strrchr(tag_test_files[row], '/') + 1;
	snprintf(o->path, sizeof(o->path), "%s", tag_test_files[row]);
	snprintf(o->title, sizeof(o->title), "%s", base);
	snprintf(o->key, sizeof(o->key), "tag:%d", row);
	return true;
}
static bool valid_utf8(const char *s)
{
	const unsigned char *p = (const unsigned char *)s;
	while (*p) {
		if (*p < 0x80) { p++; continue; }
		int need = (*p & 0xe0) == 0xc0 ? 1 : (*p & 0xf0) == 0xe0 ? 2 : (*p & 0xf8) == 0xf0 ? 3 : -1;
		if (need < 0) return false;
		p++;
		for (int i = 0; i < need; i++) {
			if ((*p & 0xc0) != 0x80) return false;
			p++;
		}
	}
	return true;
}
static void test_title_disambiguation(void)
{
	static const bb_shell_ops tag_ops = { .catalog = tag_test_catalog };
	static const bb_system_t tag_sys = { .id = "nes", .name = "NES", .extensions = tag_test_exts, .shell = &tag_ops };
	enum { N = (int)(sizeof(tag_test_files) / sizeof(tag_test_files[0])) };
	bb_library_game games[N];
	bb_library_row row = { .system = &tag_sys, .box = games, .n = N };
	for (int i = 0; i < N; i++) {
		bb_catalog_item item;
		assert(tag_test_catalog(i, &item));
		bb_library_fill(&games[i], &tag_sys, i, &item);
		shelf_frame_title(games[i].title, sizeof(games[i].title), tag_test_exts);
	}
	disambiguate_row_titles(&row, &tag_sys);
	// CJK bracket tag collision (GitHub issue #24)
	assert(!strcmp(games[0].title, "\xe4\xb8\x89\xe7\x9b\xae\xe7\xab\xa5\xe5\xad\x90"));
	assert(!strcmp(games[1].title, "\xe4\xb8\x89\xe7\x9b\xae\xe7\xab\xa5\xe5\xad\x90 [\xe6\x97\xa0\xe9\x99\x90HP]"));
	assert(valid_utf8(games[0].title) && valid_utf8(games[1].title));
	// Unique single ROM keeps clean title without [!] or (USA)
	assert(!strcmp(games[2].title, "Super Mario Bros"));
	// ASCII hack collision
	assert(!strcmp(games[3].title, "Super Mario World"));
	assert(!strcmp(games[4].title, "Super Mario World [Kaizo]"));
	// Shared (USA) tag omitted; distinguishing (v1.0)/(v1.1) kept
	assert(!strcmp(games[5].title, "Game (v1.0)"));
	assert(!strcmp(games[6].title, "Game (v1.1)"));
	// UTF-8 boundary safety when appending tag suffix near capacity
	for (size_t cap = 4; cap <= 32; cap++) {
		char buf[32];
		snprintf(buf, sizeof(buf), "\xe4\xb8\x89\xe7\x9b\xae\xe7\xab\xa5\xe5\xad\x90\xe4\xb8\x89\xe7\x9b\xae");
		append_tag_suffix(buf, cap, "[\xe6\x97\xa0\xe9\x99\x90HP]");
		assert(strlen(buf) < cap && valid_utf8(buf));
	}
	puts("PASS: title collision disambiguation preserves CJK UTF-8 [...] tags while keeping unique titles clean");
}

#include "search.inc"
static void star_every_game(int n)
{
 // Stars from a removed card must not count against the live allocation.
 nfavs=7;
 for(int i=0;i<nfavs;i++)snprintf(favs[i],sizeof(favs[i]),"removed:%d",i);
 memset(large_sizes,0,sizeof(large_sizes));
 large_sizes[0]=n;
 build();
 assert(view.total==n && rows[0].n==0);
 view.level=SHELF_ONE;view.row=1;view.pto=view.pull=0;
 unsigned layout=view.layout;
 shelf_box *base=boxes;
 for(int i=0;i<n;i++) {
  boxes[i].spine=i%32;boxes[i].logo=true;boxes[i].color=0xff000000u+i;
 }
 shelf_box *saved=malloc(n*sizeof(*saved));assert(saved);
 memcpy(saved,boxes,n*sizeof(*saved));
 for(int pass=0;pass<2;pass++)for(int i=0;i<n;i++) {
  view.sel[1]=i;
  favorite();
  assert(base==boxes && view.layout==layout && rows[1].box==base);
  assert(rows[0].n==(pass?n-1-i:i+1));
  saved[i].fav=!pass;
  assert(!memcmp(saved,boxes,n*sizeof(*saved)));
  for(int j=0;j<rows[0].n;j++) {
   const shelf_box *b=&rows[0].box[j],*original=&saved[pass?i+1+j:j];
   assert(b->row==original->row && b->cover==original->cover && b->color==original->color);
  }
 }
 free(saved);nfavs=0;view.level=SHELF_ALL;
}

static void large_shelves(void)
{
 shelf_release();
 nfavs=0;sys_ps.release_year=2002;view.sort=SHELF_SORT_AZ;
 star_every_game(6);star_every_game(300);
 const int counts[]={1023,1024,1025,5000};
 for(int j=0;j<4;j++) {
  int n=counts[j];
  for(int i=0;i<5;i++)large_sizes[i]=n/5+(i<n%5);
  build();
  assert(view.total==n && view.nrows==6 && box_capacity==2*n);
  for(int r=1;r<6;r++)assert(rows[r].n==bb_system_library_count(rows[r].system));
  collection_search found={0};
  assert(search_collect(&found,&view,"sample",false) && found.count==n);
  shelf_free(found.hit);
 }
 view.level=SHELF_ONE;view.row=1;view.sel[1]=800;
 large_sizes[0]=1025;build();assert(view.sel[1]==800 && rows[1].n==1025);
 large_sizes[0]=700;build();assert(view.sel[1]==699);
 large_sizes[4]++; // Force a new allocation. Reusing the existing block needs no memory.
 allocation_limit=3400*sizeof(*boxes);
 build();
 assert(view.total==1700 && view.nrows==3 && view.notice);
 for(int r=1;r<view.nrows;r++)assert(rows[r].n==bb_system_library_count(rows[r].system));
 allocation_limit=0;shelf_release();
 puts("Five shelves, live insert/remove, low memory and Search through 5000 games PASS");
}
int main(int argc,char **argv)
{
 for(int i=0;i<3;i++)extra[i]=sys_gb;
 extra[0].id="a";extra[1].id="b";extra[2].id="c";
	test_title_disambiguation();
 test_search();
 test_search_scale();
 assert(argc==2);g_cfg.theme=theme_from_saved_id(argv[1]);
 for(int available=0;available<2;available++) {
  int count=bb_home_count(available);
  for(int i=0;i<count;i++) {
   const bb_home_place *place=bb_home_at(i,available);
   assert(place && bb_home_find(place->action)==place);
   if(place->place>=0)assert(bb_home_place_at(place->place)==place);
   assert(!place->needs_continue || available);
   printf("PLACE %s %s\n",argv[1],place->name);
  }
  assert(!bb_home_at(count,available));
 }

	char path[256];
	// A room that failed to load (after a game, out of memory) leaves the Library before its first frame,
	// to the main menu (4), which shows the room's error card; nothing is built, played or drawn
	in_room = false;
	nscript = 0;
	if (theme_is_room()) {
		assert(run(path) == 4 && frames == 0 && !boxes && !view.nrows && music_stops == 0 && !seen && !preset_polls && !home_frames);
		in_room = true;
	}   // both list looks run their entire route with the Room unavailable
	nfavs = 0;
	// Empty Favorites exposes only controls that can act, in each look.
	nscript = 0;
	press(KEY_UP, 0);
	press(KEY_A, 45);
	press(KEY_A | KEY_Y, 0);
	press(KEY_START, 0);
	assert(run(path) == 0 && view.level == SHELF_ONE && view.row == 0 && !rows[0].n);
	assert(saw("Back") && !saw("Favorite") && !saw("Take out") && !saw("Play") && !saw("Options"));
	assert(saw("Sort") == theme_is_room());
	to_all();
	view.hsel = 1;
	snprintf(favs[nfavs++], sizeof(favs[0]), "ps1:Silent Hill");   // keys without a system get "ps1:" added
	build();
	// all shelves; B goes back to the main menu
	nscript = 0;
	press(KEY_B, 0);
	assert(run(path) == 4);
	const bb_system_t *order[BB_MAX_SYSTEMS];
	assert(bb_system_display_order(order, BB_MAX_SYSTEMS, true) == 2 && rows[0].system == NULL);
	assert(rows[1].system == order[0] && rows[2].system == order[1] && order[0] == &sys_ps);   // shelves follow the shared order
	assert(view.nrows == 3 && rows[0].n == 1 && rows[1].n == 4 && rows[2].n == 2 && view.total == 6);
	assert(!strcmp(rows[1].box[0].title, "Ace Combat 2") && !strcmp(rows[1].box[3].title, "Tekken 3"));   // A to Z
	assert(!strcmp(rows[0].box[0].title, "Silent Hill") && rows[0].box[0].system == &sys_ps);
	// package, plain carton: sizes on the close-up's pixel grid, within half a pixel
	assert(fabsf(rows[1].box[0].t - SHELF_CASE_SINGLE) <= .5f / rows[1].s && fabsf(rows[2].box[0].t - 24) <= .5f / rows[2].s);
	assert(fabsf(rows[2].box[0].h - 125) <= .5f / rows[2].s && rows[1].s == SHELF_CLOSE_MAX && fabsf(rows[2].hmax - rows[2].box[0].h) < 1e-3f);
	for (int r = 0; r < view.nrows; r++)
		for (int i = 0; i < rows[r].n; i++) {
			const shelf_box *b = &rows[r].box[i];
			float s = rows[r].s, e[3] = { (b->x - b->t / 2) * s, b->t * s, b->h * s };
			for (int k = 0; k < 3; k++) assert(fabsf(e[k] - roundf(e[k])) < 1e-3f);
			assert(b->h * s <= SHELF_CLOSE_PX + .5f);
		}
	assert(region_of("sdmc:/roms/ps/Tekken 3 (USA).bin") == SHELF_REGION_US && region_of("x/Ridge Racer (Europe) (En,Fr).cue") == SHELF_REGION_PAL);
	assert(region_of("x/Ridge Racer (Japan).cue") == SHELF_REGION_JP && region_of("x/Mario (E).gba") == SHELF_REGION_PAL && region_of("plain.bin") == SHELF_REGION_US);
	{   // A product code in the name, multi-disc sets, the jewel case's thickness, cartons as packaged
		char sn[12];
		assert(serial_of("x/Final Fantasy VII [SCUS-94163].cue", sn) && !strcmp(sn, "SCUS-94163"));
		assert(serial_of("x/SLPS_012.34.bin", sn) && !strcmp(sn, "SLPS-01234") && serial_of("SCES 00344 Wipeout.cue", sn) && !strcmp(sn, "SCES-00344"));
		assert(!serial_of("x/Tekken 3 (USA).cue", sn) && !serial_of("x/XSLUS-00594.cue", sn) && !serial_of("x/SLUS-005941.cue", sn));
		assert(serial_region("SLES-00001") == SHELF_REGION_PAL && serial_region("SLUS-00594") == SHELF_REGION_US && serial_region("SLPM-86001") == SHELF_REGION_JP);
		static const struct { const char *path; int discs; float t; u8 region; } cases[] = {
			{ "x/Tekken 3 (USA).cue", 1, SHELF_CASE_SINGLE, SHELF_REGION_US },
			{ "x/Ridge Racer (Japan).cue", 1, SHELF_CASE_SINGLE, SHELF_REGION_JP },
			{ "x/Ridge Racer (Europe).cue", 1, SHELF_CASE_PAL, SHELF_REGION_PAL },
			{ "x/Metal Gear Solid (USA) (Disc 1).cue", 2, SHELF_CASE_MULTI, SHELF_REGION_US },
			{ "x/Metal Gear Solid (Europe) (Disc 1).bin", 0, SHELF_CASE_MULTI, SHELF_REGION_PAL },
			{ "x/Final Fantasy VIII (Japan).m3u", 2, SHELF_CASE_MULTI, SHELF_REGION_JP },   // the PS1 catalog counts a playlist as 2+
			{ "x/Tomb Raider (Disk 2).cue", 1, SHELF_CASE_MULTI, SHELF_REGION_US },
			{ "x/Wipeout [SCES-00010] (USA).cue", 1, SHELF_CASE_PAL, SHELF_REGION_PAL },   // the code wins over the tag
		};
		for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
			bb_catalog_item it = { .discs = cases[i].discs };
			snprintf(it.title, sizeof(it.title), "Game");
			snprintf(it.path, sizeof(it.path), "%s", cases[i].path);
			shelf_box b;
			shelf_geometry_fill(&b, &sys_ps, 0, &it, 1);
			assert(b.t == cases[i].t && b.region == cases[i].region);
			b.system = &sys_gb;
			shelf_geometry_fill(&b, &sys_gb, 0, &it, 1);   // a carton keeps its package's depth
			assert(b.t == 24 && b.discs == (cases[i].discs ? cases[i].discs : 1));
		}
	}
	unsigned layout = view.layout;
	assert(view.row_gap >= 180 - .01f && view.case_top == 3 * view.row_gap && rows[0].base > rows[1].base);
	assert(!strcmp(view.last_title, "Silent Hill") && !strcmp(rows[2].box[0].tag, "GBA\xc2\xb7" "02"));
	// open the PlayStation shelf (row 1 is picked first), scroll right once, settle: the box only
	// tips out; A takes it out, A again plays it through the
	// system's launch
	// The list themes (PSX3D v0.5.2's list): no box to take out. A on a game plays it, X is its Options, and
	// nothing waits for a camera: a key right after another counts.
	const bool list = !theme_is_room();
	if (!list) delayed_take_out();
	nscript = 0;
	press(KEY_A, list ? 0 : 70);              // a list: the very next frame's key already moves in the opened list
	press(list ? KEY_DOWN : KEY_RIGHT, 120);   // (a list's Left / Right step letters)
	assert(UI_SHELF_AUTO_TAKEOUT_S == 0);
	if (!list) press(KEY_A, 100);
	press(KEY_A, 70);
	// the launch fails twice first: each time one card says why (the game is gone; then its disc list
	// can't be written), the box stays in the hands; A again plays it
	press(KEY_A, 70);
	press(KEY_A, 70);
	ps_fail = 2;
	assert(run(path) == 1 && cards == 2 && !strcmp(card_title, "Can't start this game"));
	assert(strstr(card_first, "can't find this game") && strstr(card_text, "disc list") && strstr(card_text, "SD card"));
	assert(view.level == SHELF_ONE && view.row == 1 && view.sel[1] == 1);
	assert(list ? view.pto == 0 && view.pull == 0 : view.prow == 1 && view.pidx == 1);
	assert(!strcmp(rows[1].box[1].title, "Crash Bandicoot") && ps_launched == 3 && !strcmp(path, "ps-launch/3"));   // catalog row
	// the pulled box was focused for its full cover
	assert(focused == rows[1].box[1].cover);
	// B puts the box back, B again returns to all shelves, B leaves
	// (a list: B to the systems and B again on the very next frame leaves; the second B is never lost)
	nscript = 0;
	if (list) { press(KEY_B, 0); press(KEY_B, 0); }
	else { press(KEY_A, 70); press(KEY_B, 60); press(KEY_B, 70); press(KEY_B, 0); }
	assert(run(path) == 4 && view.level == SHELF_ALL && view.pull < .01f);
	// Down with A in one poll on a game shelf: the move only (ui_moved); nothing launches, no box comes out
	{
		const int launched = ps_launched, kept_sel = view.sel[1], kept_hsel = view.hsel;
		nscript = 0;
		press(KEY_A, list ? 0 : 70);   // into the shelf
		press(KEY_DOWN | KEY_A, 70);
		press(KEY_START, 0);
		assert(run(path) == 0 && ps_launched == launched && view.pto == 0 && view.level == SHELF_ONE && view.sel[1] != kept_sel);
		nscript = 0;
		press(KEY_B, list ? 0 : 70);
		press(KEY_B, 0);
		assert(run(path) == 4 && view.level == SHELF_ALL);
		view.sel[1] = kept_sel; view.hsel = kept_hsel;   /* the rest of the script starts where it did */
	}
	{   // the random scripts may star games, sort and move; the rest of this test starts from where it was
		char kept_favs[sizeof(favs)];
		memcpy(kept_favs, favs, sizeof(favs));
		const int kept_nfavs = nfavs, kept_sort = view.sort, kept_row = view.row;
		int kept_sel[8];
		memcpy(kept_sel, view.sel, sizeof(kept_sel));
		const unsigned kept_gen = index_gen, kept_scans = scans;
		focus_fuzz(1, path);
		index_gen = kept_gen; scans = kept_scans; index_scanning = false;
		memcpy(favs, kept_favs, sizeof(favs));
		nfavs = kept_nfavs; view.sort = kept_sort; view.row = kept_row;
		memcpy(view.sel, kept_sel, sizeof(kept_sel));
		build();
	}
	to_all();
	view.hsel = 1;
	// The systems list is already visible while the Room camera backs away.
	if (!list) {
		nscript = 0;
		press(KEY_A, 45);
		press(KEY_B, 15);
		press(KEY_DOWN | KEY_A, 15);   // the visible move wins over A
		press(KEY_A, 0);
		press(KEY_START, 0);
		assert(run(path) == 0 && view.level == SHELF_ONE && view.row == 2);
		to_all();
		view.hsel = 1;
	}
	// A while the shelf is still opening (its walk up): the box comes out all the same
	nscript = 0;
	press(KEY_A, 20);
	if (!list) press(KEY_A, 100);
	press(KEY_START, 0);
	assert(run(path) == 0 && view.level == SHELF_ONE && view.pto == (list ? 0 : 1));
	nscript = 0;
	press(KEY_B, 80);
	press(KEY_B, 70);
	press(KEY_B, 0);
	assert(run(path) == 4 && view.level == SHELF_ALL && view.pull < .01f);
 // The layout is the atlas and cover hint key. Neither a star nor its
 // removal may discard a loaded spine, logo or cover on the open shelf.
 {
  int before = invalidations, count = rows[0].n;
  unsigned key = view.layout;
  int old = view.row;
  view.row = 1;
  shelf_box *b = &rows[1].box[view.sel[1]];
  shelf_box saved = *b;
  b->spine = 7; b->logo = true;
  for (int i = 0; i < 2; i++) {
   favorite();
   assert(b->fav == (i ? saved.fav : !saved.fav));
   assert(rows[0].n == count + (i ? 0 : saved.fav ? -1 : 1));
   assert(view.layout == key && invalidations == before);
   assert(b->spine == 7 && b->logo && b->cover == saved.cover && b->x == saved.x);
  }
  *b = saved;
  view.row = old;
 }
	// Y on a box adds it to Favorites; X sorts every shelf (recently played first)
	nscript = 0;
	press(KEY_A, 70);
	press(KEY_LEFT, 40);
	press(KEY_Y, 10);
	system_settings = 0;
	if (list) { press(KEY_X, 10); press(KEY_B, 0); }   // a list: X is the game's Options; Sort is on the systems' bar
	press(KEY_X, 10);
	press(KEY_START, 0);
	assert(run(path) == 0 && system_settings == (list ? 1 : 0));
	// one X: recently played first (Silent Hill was played last), on every shelf
	assert(rows[0].n == 2 && !strcmp(rows[0].box[0].title, "Silent Hill") && !strcmp(rows[0].box[1].title, "Ace Combat 2"));
	assert(view.sort == SHELF_SORT_RECENT && !strcmp(rows[1].box[0].title, "Silent Hill") && rows[1].box[0].fav);
	assert(view.layout != layout && !ui_wants_plain);   // the far shelves are made again; 1x only while drawing
	// a carton system without its own launch starts the catalog path
	nscript = 0;
	if (!list) press(KEY_B, 70);
	press(KEY_DOWN, 10);
	press(KEY_A, 70);
	if (!list) press(KEY_A, 140);
	press(KEY_A, 70);
	int r = run(path);
	assert(r == 1 && !strncmp(path, "gb/", 3));
	assert(preset_polls > 0);   // a downloaded preset pack is installed in the Library (its only main-thread step)
	assert(home_frames > 0 && home_allowed);
	// the room does the glides: B from all shelves leaves at once
	nscript = 0;
	press(KEY_B, 70);   // from the GBA shelf to all shelves
	press(KEY_B, 0);    // leave
	r = run(path);
	assert(r == 4);
	{   // HOME pressed during a download: that frame went to the HOME Menu, the Library goes on after it
		int before = home_frames;
		home_go = 1; nscript = 0; press(KEY_B, 0);
		assert(run(path) == 4 && home_frames >= before + 2 && !home_go && home_allowed);
	}
	{   // only a read error says so, once per scan, no counts; a memory limit (the earlier games stay)
		// and a complete check say nothing
		int before = cards;
		scan_status = BB_INDEX_LIMITED; scans = 1;
		nscript = 0; press(0, 2); press(KEY_B, 0);
		assert(run(path) == 4 && cards == before);
		scan_status = BB_INDEX_ERROR; scans = 2;
		nscript = 0; press(0, 2); press(KEY_B, 0);
		assert(run(path) == 4 && cards == before + 1 && !strcmp(card_title, "Some games may be missing") && strstr(card_text, "couldn't read part"));
		nscript = 0; press(0, 2); press(KEY_B, 0);
		assert(run(path) == 4 && cards == before + 1);   // the same scan: told already
		for (const char *c = card_text; *c; c++) assert(!(*c >= '0' && *c <= '9'));
		scan_status = BB_INDEX_COMPLETE; scans = 3;
		nscript = 0; press(0, 2); press(KEY_B, 0);
		assert(run(path) == 4 && cards == before + 1);
	}
	shelf_build_now();   // built already: nothing changes
	assert(view.nrows == 3);
	// A game from the folder browser opens systems with its system chosen.
	view.level = SHELF_ALL; view.row = view.hsel = 2; view.zoom = view.zfrom = view.zto = 0;
	shelf_played(&sys_gb, "gb/Metroid Fusion.gba");
	nscript = 0;
	int reveals = swap_enters;
	assert(run(path) == 0 && view.level == SHELF_ALL && view.rows[view.hsel].system == &sys_gb && view.zoom == 0);
	assert(swap_enters == reveals + 1);   // also this return from a game arms the ready-frame reveal (it stayed pink on the Old 3DS)
	shelf_continue_visit();
	shelf_played(&sys_gb, "gb/Metroid Fusion.gba");
	nscript = 0; watch_sys = &sys_gb; watch_title = "Metroid Fusion"; wrong_frames = 0; frame_hook = watch_frame;
	assert(run(path) == 0 && !wrong_frames && view.level == SHELF_ONE && view.rows[view.row].system == &sys_gb);
	frame_hook = NULL; watch_sys = NULL; watch_title = NULL;
	view.level = SHELF_ONE; view.row = view.hsel = 1; view.zoom = view.zfrom = view.zto = 1;
	nscript = 0;
	assert(run(path) == 0 && view.level == SHELF_ONE);   // a round trip inside one visit (Settings, a failed start) keeps the shelf
	want_out = 1; nscript = 0; new_visit = true;
	assert(run(path) == 0 && view.level == SHELF_ALL && view.hsel == 1 && view.zoom == 0 && want_out < 0);   // from the Room: the systems, no box asked for
	// a game started on a shelf comes back to that shelf; the same start followed by another game played does not
	view.level = SHELF_ALL; view.row = view.hsel = 1; view.zoom = view.zfrom = view.zto = 0;
	visit.launched_here = true; launched_sys = &sys_ps; snprintf(launched_path, sizeof(launched_path), "ps/Tekken 3.cue");
	shelf_played(&sys_ps, "ps/Tekken 3.cue");
	nscript = 0;
	assert(run(path) == 0 && view.level == SHELF_ONE && view.rows[view.row].system == &sys_ps && !visit.launched_here);
	// the system may report the played game under another path than the one launched (a disc list, a prepared copy)
	view.level = SHELF_ALL; view.row = view.hsel = 1; view.zoom = view.zfrom = view.zto = 0;
	visit.launched_here = true;
	shelf_played(&sys_ps, "ps/Tekken 3 (prepared).m3u");
	nscript = 0; reveals = swap_enters;
	assert(run(path) == 0 && view.level == SHELF_ONE && view.rows[view.row].system == &sys_ps && swap_enters == reveals + 1);
	visit.launched_here = true;
	shelf_played(&sys_gb, "gb/Metroid Fusion.gba");
	nscript = 0;
	assert(run(path) == 0 && view.level == SHELF_ALL && view.rows[view.hsel].system == &sys_gb);
	// the remote's selection is used once: Start, then Collection from the Room, opens on the systems
	shelf_show(&sys_ps, "ps/Tekken 3.cue");
	nscript = 0;
	assert(run(path) == 0 && view.level == SHELF_ONE);
	nscript = 0; new_visit = true;
	assert(run(path) == 0 && view.level == SHELF_ALL);
	// after a game started from a shelf (or shown by the dev remote) the shelf opens
	// THAT game's shelf with the game selected, put back in its place
	for (int pass = 0; pass < 3; pass++) {
		const bb_system_t *sys = pass == 1 ? &sys_ps : &sys_gb;
		const char *played = pass == 0 ? "gb/Metroid Fusion.gba" : pass == 1 ? "ps/Tekken 3.cue" : "";
		view.level = SHELF_ALL; view.row = view.hsel = pass == 1 ? 2 : 1; view.zoom = view.zfrom = view.zto = 0;
		view.pull = view.pfrom = view.pto = 0;
		shelf_show(sys, played);
		nscript = 0;
		int swaps = swap_enters;
		assert(run(path) == 0);   // START: leaves at once
		assert(swap_enters == swaps + 1); // every game return arms the shared ready-frame reveal
		const shelf_row *row = &view.rows[view.row];
		assert(view.level == SHELF_ONE && row->system == sys && view.hsel == view.row && view.zoom == 1 && view.pull < .01f);
		const shelf_box *b = &row->box[view.sel[view.row]];
		if (pass == 0) assert(b->row == 0 && !strcmp(b->title, "Metroid Fusion"));          // by its path
		if (pass == 1) assert(b->row == 0 && !strcmp(b->title, "Tekken 3"));
		if (pass == 2) assert(!strcmp(b->title, "Advance Wars"));                          // no path: the one played last
	}
	// A PlayStation game ends while the Game Boy Advance library (the shelf before it, as on the real
	// registry) is still loading: the shelf first has only PlayStation, then Game Boy Advance appears
	// in front of it. The shelf and the game stay PlayStation's (on the Old 3DS this came back on the
	// Game Boy Advance shelf at its first box).
	sys_ps.release_year = 2000; real_order = true;
	nscript = 0;
	assert(run(path) == 0 && view.rows[1].system == &sys_gb);   // the real order, every shelf loaded
	view.sel[1] = 1;   // the player's box on the Game Boy Advance shelf
	char gb_chosen[SHELF_TITLE];
	strcpy(gb_chosen, view.rows[1].box[1].title);
	gb_count = 0; reload_at = 20;
	view.level = SHELF_ALL; view.row = view.hsel = 1; view.zoom = view.zfrom = view.zto = 0;
	view.pull = view.pfrom = view.pto = 0;
	shelf_show(&sys_ps, "ps/Crash Bandicoot.cue");
	nscript = 0;
	for (int i = 0; i < 60; i++) script[nscript++] = 0;   // no key: START only after the reload
	assert(run(path) == 0 && index_gen == 2 && view.nrows == 3);
	assert(view.rows[view.row].system == &sys_ps); // later publication appears during this visit, preserving the chosen system
	reload_at = 0; nscript = 0;
	assert(run(path) == 0 && view.nrows == 3); // next visit retains the completed catalog
	{
		const shelf_row *row = &view.rows[view.row];
		assert(view.level == SHELF_ONE && row->system == &sys_ps && view.row == 2 && view.hsel == 2);
		assert(!strcmp(row->box[view.sel[view.row]].title, "Crash Bandicoot"));
		assert(view.rows[1].system == &sys_gb);
		// the Game Boy Advance shelf was missing for a while: its chosen box is still the player's
		assert(!strcmp(view.rows[1].box[view.sel[1]].title, gb_chosen));
	}
	// Continue ends a Game Boy Advance game while that library is still loading: the systems screen, and
	// Game Boy Advance becomes the chosen system when its shelf appears (not the shelf that happened to be there)
	gb_count = 0; build(); assert(view.nrows == 2);
	view.level = SHELF_ALL; view.row = view.hsel = 1; view.zoom = view.zfrom = view.zto = 0;
	reload_at = 20;
	shelf_played(&sys_gb, "gb/Metroid Fusion.gba");
	nscript = 0;
	for (int i = 0; i < 60; i++) script[nscript++] = 0;
	assert(run(path) == 0 && view.nrows == 3);
	assert(view.level == SHELF_ALL && view.rows[view.hsel].system == &sys_gb);
	reload_at = 0;
	view.row = view.hsel = row_of(&sys_ps, 2);   // the cases below continue from the PlayStation shelf
	// The room handoff keeps the music's existing DSP wave buffer; other exits stop it.
	view.level = SHELF_ALL; view.zoom = view.zfrom = view.zto = 0;
	nscript = 0; press(KEY_B, 0);
	int stops = music_stops;
	assert(run(path) == 4 && music_stops == stops);
	nscript = 0;
	assert(run(path) == 0 && music_stops == stops + 1);
	sys_ps.release_year = 2002; real_order = false; reload_at = 0;
	nscript = 0;
	assert(run(path) == 0 && view.rows[view.row].system == &sys_ps);   // back to the test order, still on that shelf
	// ... and only once: a later visit keeps the camera where the player left it
	view.level = SHELF_ALL; view.row = view.hsel = 1; view.zoom = view.zfrom = view.zto = 0;
	nscript = 0;
	assert(run(path) == 0 && view.level == SHELF_ALL && view.row == 1);
	// Explicit rescan returns the usable old list. A presentation arriving
	// much later (after raw validation completed) still refreshes this visit.
	real_order=true;sys_ps.release_year=2000;gb_count=0;index_gen++;reload_at=0;nscript=0;
	assert(run(path)==0 && view.nrows==2);
	view.level=SHELF_ALL;view.zoom=view.zfrom=view.zto=0;view.pull=view.pto=0;
	// Hold for 1.5 s; publish after the scan has returned (two apt polls per frame).
	nscript=0;hold(KEY_Y,90);press(0,90);reload_at=280;
	assert(run(path)==0 && view.nrows==3 && rows[1].system==&sys_gb);
	reload_at=0;
	// Standing Library Settings gate: wall, browsing and held box; SELECT and remote.
	for(int context=0;context<3;context++)for(int remote=0;remote<2;remote++) {
		view.level=context?SHELF_ONE:SHELF_ALL;view.row=view.hsel=1;
		view.pull=view.pto=context==2?1:0;view.pt0=-10;view.pdur=.1f;
		view.prow=1;view.pidx=0;settings_calls=0;ui_request=remote?DEV_UI_SETTINGS:0;
		nscript=0;press(remote?0:KEY_SELECT,3);
		assert(run(path)==0 && settings_calls==1);
	}
	view.level=SHELF_ALL;view.pull=view.pto=0;
	{   // HOME > Close inside Settings, its dialogs (About / Credits) or a rescan: out at once, nothing drawn after it
		nscript = 0; press(0, 3); settings_calls = 0; ui_request = DEV_UI_SETTINGS; close_in_settings = true;   // the remote's Settings
		assert(run(path) == 0 && settings_calls == 1 && after_close == 0);
		nscript = 0; press(KEY_SELECT, 3); settings_calls = 0; close_in_settings = true;   // SELECT: Settings on the bookcase
		view.level = SHELF_ALL;
		assert(run(path) == 0 && settings_calls == 1 && after_close == 0);
		close_in_settings = false; close_in_load = true;
		nscript = 0; hold(KEY_Y, 90);   // Hold Y: rescan, the close comes while it polls
		assert(run(path) == 0 && closing && after_close == 0);
		close_load_success = true;
		nscript = 0; hold(KEY_Y, 90);   // retained games: successful scan result while closing
		assert(run(path) == 0 && closing && after_close == 0);
		close_load_success = false;
		close_in_load = false;
		view.level = SHELF_ONE; view.row = view.hsel = 1;
		view.zoom = view.zfrom = view.zto = 1;
		view.pull = view.pfrom = view.pto = 1;
		close_in_system = true; system_settings = 0;
		nscript = 0; if (!list) press(KEY_A, 120); press(KEY_X, 3);
		assert(run(path) == 0 && system_settings == 1 && after_close == 0);
		close_in_system = false;
		view.level = SHELF_ALL; view.zoom = view.zfrom = view.zto = 0;
		view.pull = view.pfrom = view.pto = 0;
		nscript = 0; press(KEY_B, 0);   // and the same shelf still works afterwards
		assert(run(path) == 4 && after_close == 0);
	}
	if (list) {   // the list themes' own corners
        int original = g_cfg.theme;
        collection_look_change(path, original, false);
        collection_look_change(path, original, true);
		// X on a list without games: no game for Options, and the order stays (Sort is on the systems' bar)
		nfavs = 0; view.sort = SHELF_SORT_AZ; build(); assert(rows[0].n == 0);
		view.level = SHELF_ONE; view.row = view.hsel = 0; view.zoom = view.zfrom = view.zto = 1; system_settings = 0;
		nscript = 0; press(KEY_X, 3); press(KEY_A, 3); press(KEY_START, 0);
		assert(run(path) == 0 && view.sort == SHELF_SORT_AZ && system_settings == 0);
		// a box the Room had asked for when the theme changed: forgotten, B and B again still leave
		view.level = SHELF_ONE; view.row = view.hsel = 1; want_out = view.t;
		nscript = 0; press(KEY_B, 0); press(KEY_B, 0);
		assert(run(path) == 4 && want_out < 0);
		// A with Y on a Favorite: the game under A starts, and Y does not take it off the list first
		snprintf(favs[nfavs++], sizeof(favs[0]), "ps1:Silent Hill"); snprintf(favs[nfavs++], sizeof(favs[0]), "ps1:Ace Combat 2");
		build(); assert(rows[0].n == 2);
		view.level = SHELF_ONE; view.row = view.hsel = 0; view.sel[0] = 0; view.zoom = view.zfrom = view.zto = 1;
		char first[sizeof(rows[0].box[0].title)]; snprintf(first, sizeof(first), "%s", rows[0].box[0].title); int want = rows[0].box[0].row;
		nscript = 0; press(KEY_A | KEY_Y, 10); ps_fail = 0;
		assert(run(path) == 1 && nfavs == 2 && rows[0].n == 2 && !strcmp(rows[0].box[0].title, first) && ps_launched == want);
		view.level = SHELF_ALL; view.zoom = view.zfrom = view.zto = 0; view.play_t0 = -10;
	}
	favorite_rebuild_pending=true;build();assert(!favorite_rebuild_pending); // a sort/rebuild consumes deferred Favorite work
 // A temporary clamp does not replace the chosen stable identity.
 view.pull=view.pto=0;view.sort=SHELF_SORT_AZ;gb_count=2;gb_prepend=0;build();
 int gbrow=row_of(&sys_gb,1);
 view.sel[gbrow]=1; // Metroid Fusion; its catalog row survives a partial publication.
 char chosen[sizeof(boxes[0].key)];snprintf(chosen,sizeof(chosen),"%s",rows[gbrow].box[1].key);
 gb_count=1;build();assert(sel_recall(&sys_gb)==0);
 gb_count=0;build();assert(view.nrows==2);
 gb_count=2;build();gbrow=row_of(&sys_gb,1);
 assert(!strcmp(rows[gbrow].box[view.sel[gbrow]].key,chosen));
 // Insertion before the selection changes positions, never the selected game.
 gb_prepend=1;gb_count=3;build();gbrow=row_of(&sys_gb,1);
 assert(view.sel[gbrow]==2 && !strcmp(rows[gbrow].box[view.sel[gbrow]].key,chosen));
 bb_library_game selected=rows[gbrow].box[view.sel[gbrow]];
 bb_catalog_item resolved;assert(bb_library_resolve(&selected,&resolved)==1);
 gb_prepend=0;gb_count=2;
 assert(bb_library_resolve(&selected,&resolved)==0);
 char identity_path[128];const char *why;int live=-1;
 assert(bb_library_launch(&selected,identity_path,sizeof(identity_path),&why,&live));
 assert(live==0 && strstr(identity_path,"Metroid Fusion"));
 gb_count=0;assert(!bb_library_launch(&selected,identity_path,sizeof(identity_path),&why,&live) && live==-1);
 gb_count=2;
 shelf_view before_switch=view;
 for(int look=0;look<BB_LOOK_COUNT;look++) {
  theme_select_look(look);
  assert(!memcmp(&view,&before_switch,sizeof(view)));
  int notices_before=notice_draws;draw_top(NULL);assert(notice_draws==notices_before+1);
 }
 puts("PASS: runtime look changes retain library level, system, game and selection");

#ifdef SHELF_HIT_TEST
 /* A held case keeps the card's touch-to-start action; the Room's card also has its mini shelf. A list has
    no held case: a tap on another game chooses it, a tap on the chosen game plays it, and the section name,
    the letters and the empty space under a short list never start a game. */
 for(int look=0;look<BB_LOOK_COUNT;look++) {
  theme_select_look(look);view.level=SHELF_ONE;view.row=1;view.sel[1]=0;view.pull=view.pto=look==BB_LOOK_ROOM;
  if(look==BB_LOOK_ROOM) {
   scripted_touch=(touchPosition){160,100};
   assert(shelf_touch(KEY_TOUCH)&KEY_A);
   scripted_touch=(touchPosition){(int)shelf_scene_strip_position(&rows[1],rows[1].box[1].x),
                                UI_ROOM_SHELF_STRIP_Y+UI_ROOM_SHELF_STRIP_H/2};
   assert(!(shelf_touch(KEY_TOUCH)&KEY_A) && view.sel[1]==1);
   continue;
  }
  int first=UI_LIST_TOP+UI_LIST_ROW*2;   /* under the section name and the letters */
  scripted_touch=(touchPosition){160,first+UI_LIST_ROW+2};
  assert(!(shelf_touch(KEY_TOUCH|KEY_A)&KEY_A) && view.sel[1]==1);   /* another game tapped with A: chosen, not started */
  view.sel[1]=0;
  assert(!(shelf_touch(KEY_TOUCH)&KEY_A) && view.sel[1]==1);
  assert((shelf_touch(KEY_TOUCH)&KEY_A) && view.sel[1]==1);
  for(int y=UI_LIST_TOP;y<first;y+=UI_LIST_ROW/2){scripted_touch=(touchPosition){4,y};assert(!(shelf_touch(KEY_TOUCH)&KEY_A));}
  view.sel[1]=1;
  scripted_touch=(touchPosition){160,first+UI_LIST_ROW*rows[1].n+2};
  assert(!(shelf_touch(KEY_TOUCH)&KEY_A) && view.sel[1]==1);
 }
#endif
	return_to_played_system(path);
	g_cfg.theme = theme_from_saved_id(argv[1]);
	relaunch_after_hands_wait(path);
	collection_entry(path, sizeof(path));
	if (theme_is_room()) {
		return_waits_for_art(path, 45, false);   // 0.75 s of priming: was cut at 0.25 s
		return_waits_for_art(path, 200, true);
		return_takes_kept_shelf(path);
		return_keeps_colors(path);
		puts("PASS: a return waits for the spines' final look (capped at 1 s) and keeps the colours across a game and a rebuild");
	}
	large_shelves();
 printf("shelf controller: rows, layout, sort, favorites, settle-and-take-out, put back, launch, leave at once, preset install: PASS\n");
	return 0;
}
