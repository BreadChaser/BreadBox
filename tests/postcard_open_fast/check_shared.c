/* The shared postcard board (GBA, Game Boy): the real app/ui/bb_pause.c slots_run with the real save service
 * (bb_save.c, safefile.c, postcard_files.c, history.c) and the real card touch and move code (postcards.c
 * pc_input, components/postcards.inc pc_layout). Only drawing, sound and the console are stand-ins.
 *  1. The board's first frame costs one folder listing: no stat, no open.
 *  2. Fault injection, every slot x every press (A, tap, X) x both boards x three faults where the listing
 *     says free but a read by name says used or cannot say (the listing left the file out; the SD card
 *     answers the name with an error; the file appeared after the listing): Save asks Replace?, X asks
 *     Toss?, Load only shows the card, and nothing is written before an answer. Save on a card read free
 *     earlier reads it again at the press (the file appeared after that read).
 *  3. A press on a card not read yet is never lost: A and a tap on the selected card act as on trunk
 *     (the card is read first), a tap on another card moves to it.
 *  4. One picture buffer for the whole board, as on trunk; a failed allocation never blocks or corrupts.
 *  5. The listing counts .bak / .tmp names in any letter case (the SD card's names are not case-sensitive).
 *  6. A read error is trunk's answer: the card is used and Save asks first; a sibling name's error keeps
 *     the readable copy's picture and date (the Continue question shows them).
 *  7. The selection never moves on its own; closing mid-fill and another game keep nothing. */
#define BB_MENU_SCRIPT
#include <citro2d.h>
#include "bb_pause.h"
#include "bb_save.h"
#include "bb_slots.h"
#include "postcards.h"
#include "ui_words.h"
#include "ui_list.h"
#include "ui_pause.h"
#include "ui_motion.h"
#include "ui_style.h"
#include "devtools.h"
#include "theme.h"
#include "history.h"
#include "app_input.h"
#include "uisound.h"
#include "ui_card_slide.h"
#include "../common/test_tmpdir.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

#ifndef SYSCLOCK_ARM11
#define SYSCLOCK_ARM11 268111856ULL
#endif

/* ---- the SD card: counters and faults ---- */
DIR *__real_opendir(const char *);
struct dirent *__real_readdir(DIR *);
int __real_stat(const char *, struct stat *);
FILE *__real_fopen(const char *, const char *);
size_t __real_fread(void *, size_t, size_t, FILE *);
static struct {
	unsigned opendir_calls, stat_calls, fopen_calls;
	char hide[64];          /* the listing leaves out this name and its siblings (name, name.*) */
	char fail_stat[64];     /* a stat of a path ending in this name fails with EIO */
	unsigned linear_calls;
	int linear_fail_after;  /* -1: never; n: calls after the first n fail */
} io = { .linear_fail_after = -1 };
static void io_reset(void) { memset(&io, 0, sizeof(io)); io.linear_fail_after = -1; }
static bool ends_with(const char *s, const char *suf)
{
	size_t ls = strlen(s), lf = strlen(suf);
	return lf && ls >= lf && !strcmp(s + ls - lf, suf) && (ls == lf || s[ls - lf - 1] == '/');
}
DIR *__wrap_opendir(const char *p) { __atomic_add_fetch(&io.opendir_calls, 1, __ATOMIC_RELAXED); return __real_opendir(p); }
struct dirent *__wrap_readdir(DIR *d)
{
	struct dirent *e;
	size_t n = strlen(io.hide);
	while ((e = __real_readdir(d)) && n && !strncmp(e->d_name, io.hide, n) && (!e->d_name[n] || e->d_name[n] == '.'))
		;
	return e;
}
#include "frame_pace.h"
static unsigned main_io;
static void (*fopen_hook)(const char *, const char *);
static void (*post_fopen_hook)(const char *, const char *);
int __wrap_stat(const char *p, struct stat *st)
{
	__atomic_add_fetch(&io.stat_calls, 1, __ATOMIC_RELAXED);
	if (pthread_equal(pthread_self(), pace_main)) __atomic_add_fetch(&main_io, 1, __ATOMIC_RELAXED);
	pace_main_io();
	pace_count_io(p);
	if (io.fail_stat[0] && ends_with(p, io.fail_stat)) { errno = EIO; return -1; }
	return __real_stat(p, st);
}
FILE *__wrap_fopen(const char *p, const char *m)
{
	__atomic_add_fetch(&io.fopen_calls, 1, __ATOMIC_RELAXED);
	if (pthread_equal(pthread_self(), pace_main)) __atomic_add_fetch(&main_io, 1, __ATOMIC_RELAXED);
	pace_main_io();
	pace_count_io(p);
	if (__atomic_load_n(&fopen_hook, __ATOMIC_ACQUIRE)) {
		void (*h)(const char *, const char *) = __atomic_exchange_n(&fopen_hook, NULL, __ATOMIC_ACQ_REL);
		if (h) h(p, m);
	}
	FILE *f = __real_fopen(p, m);
	if (f && __atomic_load_n(&post_fopen_hook, __ATOMIC_ACQUIRE)) {
		void (*h)(const char *, const char *) = __atomic_exchange_n(&post_fopen_hook, NULL, __ATOMIC_ACQ_REL);
		if (h) h(p, m);
	}
	if (m[0] == 'r') pace_gate_open(p, f);
	return f;
}
size_t __wrap_fread(void *ptr, size_t sz, size_t n, FILE *f) { pace_gate_read(f); return __real_fread(ptr, sz, n, f); }

/* ---- the console and UI around the board ---- */
void log_printf(const char *fmt, ...) { (void)fmt; }
bool breadbox_import_busy(void) { return false; }
bool aptMainLoop(void) { return pace_apt_loop(); }
bool aptShouldClose(void) { return false; }
bool gspHasGpuRight(void) { return true; }
size_t linearSpaceFree(void) { return 32 * 1024 * 1024; }
uint32_t bb_heap_available(void) { return 32 * 1024 * 1024; }
void *linearAlloc(size_t n)
{
	unsigned call = io.linear_calls++;
	if (io.linear_fail_after >= 0 && call >= (unsigned)io.linear_fail_after) return NULL;
	return malloc(n);
}
void linearFree(void *p) { free(p); }
static u64 fake_tick = 1000;
u64 svcGetSystemTick(void) { fake_tick += 4468724; return fake_tick; }
static bool quit_when_held;
bool dev_tick(bool p) { (void)p; return quit_when_held && pace_held(); }
void dev_tick_keys(void) {}
void input_poll(void) {}
bool theme_is_room(void) { return false; }

/* One press per frame: '.' none, a x b, d u l r, t = tap the selected card, T<n> = tap card n (hex). */
static const char *script = "";
static size_t script_pos;
static int touch_card = -1;
static u32 held_keys;
static void (*on_put)(void);
static unsigned gate_frames;
static const pc_view *board_view;
static bool keep_stamp;
static unsigned stamp_frames;
static u32 next_keys(void)
{
	touch_card = -1;
	if (!script[script_pos]) return KEY_B;
	char c = script[script_pos++];
	switch (c) {
	case 'a': return KEY_A;
	case 'x': return KEY_X;
	case 'b': return KEY_B;
	case 'd': return KEY_DOWN;
	case 'u': return KEY_UP;
	case 'r': return KEY_RIGHT;
	case 'l': return KEY_LEFT;
	case 'y': return KEY_Y;
	case 'H': held_keys = KEY_RIGHT; return 0;   /* hold right from here on */
	case 'h': held_keys = 0; return 0;
	case 'P': if (on_put) on_put(); return 0;
	case 'G':   /* frames go on until the reader is held at the gate (bounded) */
		if (!pace_held() && ++gate_frames < 20000) script_pos--;
		return 0;
	case 'U': pace_release(false); return 0;
	case 'W':
		if (board_view && board_view->notice && ++gate_frames < 20000) script_pos--;
		return 0;
	case 't': touch_card = -2; return KEY_TOUCH;   /* the selection when the touch is read */
	case 'm': touch_card = -3; return KEY_TOUCH;   /* the detailed gameplay Menu, while the board owns the touch */
	case 'S':
		if (board_view->anim != PC_ANIM_STAMP && ++gate_frames < 20000) script_pos--;
		return 0;
	case 'T': { char h = script[script_pos++]; touch_card = h <= '9' ? h - '0' : h - 'a' + 10; return KEY_TOUCH; }
	default: return 0;
	}
}
u32 input_keys_down(void) { return next_keys(); }
u32 input_keys_held(void) { return held_keys; }
static void pc_layout(const pc_view *v, int i, float *x, float *y, float *w, float *h, float *tilt);
void hidTouchRead(touchPosition *tp)
{
	if (touch_card == -3) {
		*tp = (touchPosition){ UI_PLAY_DETAIL_MENU_X + UI_PLAY_DETAIL_MENU_W / 2, UI_PLAY_DETAIL_MENU_Y + UI_PLAY_DETAIL_MENU_H / 2 };
		return;
	}
	float x, y, w, h, t;
	pc_layout(board_view, touch_card == -2 ? board_view->sel : touch_card, &x, &y, &w, &h, &t);
	tp->px = (u16)lroundf(x);
	tp->py = (u16)lroundf(y);
}
u32 ui_moved(u32 k) { return k & ~KEY_A; }
u32 ui_bar_input(const ui_button_t *b, int n, u32 k) { (void)b; (void)n; return k; }
u32 ui_header_back(u32 k) { return k; }
u32 ui_swap_keys(u32 k, u32 plays) { (void)plays; return k; }
void ui_swap_enter(void) {}
void ui_question_open(void) { ui_swap_enter(); }
u32 ui_question_swap_keys(u32 k, u32 m) { return ui_swap_keys(k, m); }
bool ui_question_aside(void) { return bb_save_continue_aside(); }
void ui_swap_cover(void) {}
bool ui_swap_closing(void) { return false; }
u32 ui_list_input(const flist_t *fl, int n, int *sel, u32 k, bool w) { (void)fl; (void)n; (void)sel; (void)w; return k; }
u32 ui_list_input_wrap(const flist_t *fl, int n, int *sel, u32 k, bool h) { return ui_list_input(fl, n, sel, k, h); }
u32 ui_card_input(const flist_t *fl, int n, int *sel, u32 k) { (void)fl; (void)n; (void)sel; return k; }
void flist_update(flist_t *fl, int sel, int n, int rows) { (void)fl; (void)sel; (void)n; (void)rows; }
void ui_card_update(flist_t *fl, int sel, int n) { (void)fl; (void)sel; (void)n; }
void ui_pause_frame(void) {}
void ui_pause_motion(float d) { (void)d; }
bool ui_pause_open(void) { return true; }
void ui_begin(void) {}
void sfx_play(int s) { (void)s; }
void sfx_now(int s) { (void)s; }
void sfx_cancel(void) {}
void sfx_card_closes(void) {}
void ui_confirm_ok(const char *t, const char *b, bool keep) { (void)t; (void)b; (void)keep; }
bool ui_confirm_action(const char *t, const char *b, const char *a, bool k) { (void)t; (void)b; (void)a; (void)k; return false; }
int ui_confirm_pick_n(const char *t, const char *b, const char *const *answers, int n, int lit) { (void)t; (void)b; (void)answers; (void)n; (void)lit; return 0; }
void ui_postcard_saved(unsigned slot) { (void)slot; }
void ui_postcard_failure(unsigned slot, bool c, bool s) { (void)slot; (void)c; (void)s; }
void ui_postcard_failure_sync(bool c) { (void)c; }
void ui_postcard_failure_restore(void) {}
void ui_game_blank(void *ud) { (void)ud; }
void bb_continue_present_top(const char *t, C3D_Tex *tex, float w, float h, u32 s) { (void)t; (void)tex; (void)w; (void)h; (void)s; }
void bb_continue_present_card(const char *t, C3D_Tex *tex, float w, float h, u32 s, const char *sys, bool older, const char *note) { (void)t; (void)tex; (void)w; (void)h; (void)s; (void)sys; (void)older; (void)note; }
u32 ui_resume_pending;
bool sw_framelog;
#include "bb_feature_ui.h"
bb_controls bb_active_controls;
bool bb_controls_ui(bb_controls *c, bool g) { (void)c; (void)g; return false; }
bool bb_cheats_ui(const bb_cheat_ops *c, bool g) { (void)c; (void)g; return false; }
void bb_settings_run(const struct bb_system *s, const bb_settings_context *c, void (*top)(void *), void *ud) { (void)s; (void)c; (void)top; (void)ud; }
int dev_ui_pending(void) { return 0; }
int dev_ui_take(void) { return 0; }
bool ui_pause_close(void) { return true; }
u32 ui_swap_pause_keys(u32 k) { return k; }
u32 ui_swap_confirm_keys(u32 k, u32 m) { (void)m; return k; }
u32 ui_swap_confirm_keys_for(u32 k, bool d, u32 m) { (void)d; (void)m; return k; }
u32 ui_motion_clock(void) { static u32 t; return t += 400; }   /* the guard clock: a destructive confirm passes on the third poll */
void bb_pause_scene_set(const char *t, void (*b)(float *), void (*g)(void *)) { (void)t; (void)b; (void)g; }
void bb_setting_set(const bb_system_t *s, unsigned i, int v) { (void)s; (void)i; (void)v; }
void bb_setting_reset(const bb_system_t *s, unsigned i) { (void)s; (void)i; }
void bb_controls_run(const bb_system_t *s) { (void)s; }
void bb_cheats_run(const bb_system_t *s) { (void)s; }
void bb_feature_ui_run(void) {}
void playlog_pause(bool p) { (void)p; }

/* ---- the board's pictures and frames (drawing is not under test) ---- */
void pc_card_clear(pc_card *c) { free(c->full); memset(c, 0, sizeof(*c)); }
bool pc_picture(pc_card *c, const u16 *px, unsigned w, unsigned h)
{
	free(c->full);
	c->full = malloc((size_t)w * h * 2);
	if (!c->full) return false;
	memcpy(c->full, px, (size_t)w * h * 2);
	c->fw = w; c->fh = h;
	c->tex = &c->own;
	return true;
}
void pc_open(pc_view *v, bool saving, bool cont, const char *title, const char *stamp)
{
	memset(v, 0, sizeof(*v));
	v->saving = saving; v->has_continue = cont; v->game = title; v->stamp = stamp;
	board_view = v;
}
void pc_close(pc_view *v)
{
	for (int i = 0; i < PC_CARDS; i++) pc_card_clear(&v->card[i]);
	pc_card_clear(&v->now);
}
static const char *last_notice;
void pc_notice(pc_view *v, const char *text) { v->notice = text; v->notice_t = 2.5f; last_notice = text; }
void pc_animate(pc_view *v, int anim, int card)
{
	v->anim = anim;
	v->anim_card = card;
	if (anim == PC_ANIM_STAMP && keep_stamp) stamp_frames = 4;
}
bool pc_animating(const pc_view *v) { return v->anim != PC_ANIM_NONE; }
void postcards_top(void *ud) { (void)ud; }
void postcards_bottom(void *ud) { (void)ud; }
void pc_tick(pc_view *v, float dt)
{
	(void)dt;
	if (stamp_frames) stamp_frames--;
	else v->anim = PC_ANIM_NONE;
}
#include "postcards-controller.inc"   /* production pc_layout, pc_hit, selectable, neighbour, pc_input */

#define FRAMES 64
static unsigned frame_count;
static struct { int sel; bool replace, toss, used_sel, pic_sel, tossing; } seen[FRAMES];
static unsigned f0_opendir, f0_stat, f0_fopen;
static void (*on_present)(pc_view *v, unsigned f);
static bool saw_tossing_held, saw_tossing_any, tossing_moved, tossing_bar_nonzero;
static int tossing_sel_first;
void video_present_vsync(bool keep, void (*top)(void *), void (*bot)(void *), void *ud)
{
 if(!bot){assert(!keep && top);top(ud);return;}
	pc_view *v = ud;
	if (frame_count == 0) { f0_opendir = io.opendir_calls; f0_stat = io.stat_calls; f0_fopen = io.fopen_calls; }
	bool is_tossing = v->notice && !strcmp(v->notice, "Tossing...");
	if (is_tossing) {
		saw_tossing_held |= pace_held();
		if (!saw_tossing_any) tossing_sel_first = v->sel;
		else if (v->sel != tossing_sel_first) tossing_moved = true;
		if (v->nbar != 0) tossing_bar_nonzero = true;
		saw_tossing_any = true;
	}
	if (frame_count < FRAMES)
		seen[frame_count] = (typeof(seen[0])){ v->sel, v->confirm_replace, v->confirm_delete, v->card[v->sel].used, v->card[v->sel].full != NULL, is_tossing };
	if (on_present) on_present(v, frame_count);
	frame_count++;
	pace_frame_end();
}
static void draw_pause(void *ud) { (void)ud; }
static void draw_paused_top(void *ud) { (void)ud; }
static void draw_confirm(void *ud) { (void)ud; }
static void game_in_glass(void *ud) { (void)ud; }
static void draw_settings(void *ud) { (void)ud; }
static void draw_continue_top(void *ud) { (void)ud; }
static void draw_continue(void *ud) { (void)ud; }

#include "bb-pause-real.inc"

/* ---- a small game ---- */
static uint8_t core_state[512];
static uint16_t pic_color = 0x1234;
static uint8_t thumb_mem[BB_THUMB_BYTES];
static unsigned save_calls, load_calls;
static bool reject_quick_load;
static const char *refusal_reason, *session_refusal;
const char *bb_state_refusal(const bb_system_t *system, const void *core, size_t len, const char **brief)
{
	(void)system; (void)core; (void)len; (void)brief;
	return refusal_reason;
}
const char *bb_state_session_refusal(const bb_system_t *system, const void *core, size_t len, const char **brief)
{
	(void)system; (void)core; (void)len; (void)brief;
	return session_refusal;
}
#include "quick_wait.h"
static size_t core_size_cb(void) { return sizeof(core_state); }
static bool core_save_cb(void *buf, size_t cap, size_t *out) { quick_writing(); (void)cap; memcpy(buf, core_state, sizeof(core_state)); *out = sizeof(core_state); save_calls++; return true; }
static bb_state_result core_load_cb(const void *buf, size_t len, bool keep) { (void)len; (void)keep; if(reject_quick_load)return BB_STATE_DAMAGED; memcpy(core_state, buf, sizeof(core_state)); load_calls++; return BB_STATE_OK; }
static bool core_pic_cb(uint16_t *px, unsigned *w, unsigned *h) { *w = 16; *h = 16; for (unsigned i = 0; i < 256; i++) px[i] = pic_color; return true; }
static void game_pause_cb(bool p) { (void)p; }
static void game_rebase_cb(void) {}
static void game_reset_cb(void) {}
static bool game_settings_cb(void) { return false; }
static const bb_save_ops save_ops = { .state_size = core_size_cb, .state_save = core_save_cb, .state_load = core_load_cb, .state_magic = "BBSTATE1" };
static const bb_system_t test_sys = { .id = "gba", .short_name = "GBA", .save = &save_ops };
static char dir[4096];

static void start_game_for(const bb_system_t *system, const char *name, uint32_t id)
{
	static char sbase[4200], bpath[4200];
	snprintf(sbase, sizeof(sbase), "%s/%s", dir, name);
	snprintf(bpath, sizeof(bpath), "%s/%s.sav", dir, name);
	bb_save_config sc = { .system = system, .key = name, .state_base = sbase, .battery_path = bpath,
		.identity = id, .content_bytes = sizeof(core_state), .notice = bb_pause_notice,
		.picture = core_pic_cb, .picture_buffer = thumb_mem };
	char err[128];
	assert(bb_save_begin(&sc, err, sizeof(err)));
	bb_pause_config pc = { .system = system, .title = name, .pause = game_pause_cb,
		.rebase = game_rebase_cb, .reset = game_reset_cb, .settings = game_settings_cb };
	bb_pause_begin(&pc);
}
static void start_game(const char *name, uint32_t id) { start_game_for(&test_sys, name, id); }
static void end_game(void) { assert(bb_save_end(false)); bb_save_settle(); }
static void seed(int card, uint8_t tag)
{
	memset(core_state, tag, sizeof(core_state)); pic_color = (uint16_t)(tag * 0x0101);
	assert(bb_save_state(bb_slot_file(card), true)); bb_save_settle();
}
static int run_board(bool saving, int sel, const char *keys)
{
	state_slot = (unsigned)sel;
	frame_count = 0; memset(seen, 0, sizeof(seen)); last_notice = NULL;
	script = keys; script_pos = 0;
	return slots_run(saving);
}

/* A slot's files, moved aside and back (the file "appears" after the listing), and their bytes. */
static const char *const sidecar[] = { "", ".thm", ".time" };
static void slot_name(char *out, size_t n, const char *game, int card) { snprintf(out, n, "%s.state%u", game, bb_slot_file(card)); }
static void move_slot(const char *game, int card, bool aside)
{
	char name[96], a[4400], b[4400];
	slot_name(name, sizeof(name), game, card);
	for (unsigned i = 0; i < 3; i++) {
		snprintf(a, sizeof(a), "%s/%s%s", dir, name, sidecar[i]);
		snprintf(b, sizeof(b), "%s/aside/%s%s", dir, name, sidecar[i]);
		if (aside) assert(!rename(a, b) || i);
		else assert(!rename(b, a) || i);
	}
}
static size_t file_bytes(const char *path, uint8_t *out, size_t cap)
{
	FILE *f = __real_fopen(path, "rb");
	if (!f) return 0;
	size_t n = __real_fread(out, 1, cap, f);
	fclose(f);
	return n;
}
static const char *appear_game; static int appear_card; static unsigned appear_frame;
static void appear_after_frame0(pc_view *v, unsigned f) { (void)v; if (f == appear_frame) move_slot(appear_game, appear_card, false); }

/* 2. The listing says free, a read by name says used or cannot say. */
static void fault_injection(void)
{
	static const char *const press[] = { ".a...bb", ".t...bb", ".x...bb" };
	char aside[4200];
	snprintf(aside, sizeof(aside), "%s/aside", dir);
	assert(!mkdir(aside, 0700));
	unsigned runs = 0, fails = 0, failed[2][3][3] = {{{0}}}, reread_failed = 0;
	static const char *const fault_name[] = { "left out of the listing", "name answers EIO", "appeared after the listing" };
	static const char *const press_name[] = { "A", "tap", "X" };
	for (int card = 0; card < PC_SLOTS; card++) {
		char game[16], name[96], path[4400];
		snprintf(game, sizeof(game), "f%d", card);
		start_game(game, 0x3000u + (unsigned)card);
		seed(card, (uint8_t)(0x40 + card));
		slot_name(name, sizeof(name), game, card);
		snprintf(path, sizeof(path), "%s/%s", dir, name);
		static uint8_t before[4096], after[4096];
		size_t n = file_bytes(path, before, sizeof(before));
		assert(n > 0);
		for (int fault = 0; fault < 3; fault++)
			for (int saving = 1; saving >= 0; saving--)
				for (int p = 0; p < 3; p++) {
					io_reset();
					on_present = NULL;
					if (fault == 0) snprintf(io.hide, sizeof(io.hide), "%s", name);   /* left out of the listing */
					if (fault == 1) { move_slot(game, card, true); snprintf(io.fail_stat, sizeof(io.fail_stat), "%s", name); }   /* the name answers EIO */
					if (fault == 2) { move_slot(game, card, true); appear_game = game; appear_card = card; appear_frame = 0; on_present = appear_after_frame0; }
					save_calls = load_calls = 0;
					memset(core_state, 0xEE, sizeof(core_state));
					int r = run_board(saving, card, press[p]);
					on_present = NULL;
					io_reset();
					if (fault == 1) move_slot(game, card, false);
					bool asked = false, toss = false, shown = false;
					for (unsigned f = 0; f < frame_count && f < FRAMES; f++) {
						assert(seen[f].sel == card);   /* the selection never moved */
						asked |= seen[f].replace; toss |= seen[f].toss; shown |= seen[f].used_sel;
					}
					bool ok = (!saving || p == 2 || asked)   /* Save on it: Replace? */
						&& (p != 2 || toss)                /* X on it: Toss? */
						&& shown                           /* it is drawn used once read */
						&& r == SLOTS_BACK && save_calls == 0 && load_calls == 0   /* nothing written, nothing loaded */
						&& file_bytes(path, after, sizeof(after)) == n && !memcmp(before, after, n);
					failed[saving][p][fault] += !ok;
					if (!ok && fails++ < 6)
						fprintf(stderr, "FAIL card %d, %s board, %s, %s: asked %d toss %d shown %d result %d saves %u loads %u\n", card,
							saving ? "Save" : "Load", press_name[p], fault_name[fault], asked, toss, shown, r, save_calls, load_calls);
					runs++;
				}
		/* Save on a free card reads it again at the press, even when it was read free before (by X here):
		 * the file appears between that read and the Save. */
		for (int p = 0; p < 2; p++) {
			io_reset(); save_calls = load_calls = 0;
			move_slot(game, card, true); appear_game = game; appear_card = card; appear_frame = 1; on_present = appear_after_frame0;
			int r = run_board(true, card, p ? ".x.t...bb" : ".x.a...bb");
			on_present = NULL;
			bool asked = false;
			for (unsigned f = 3; f < frame_count && f < FRAMES; f++) asked |= seen[f].replace;
			bool ok = asked && !seen[1].toss && r == SLOTS_BACK && save_calls == 0 &&
				file_bytes(path, after, sizeof(after)) == n && !memcmp(before, after, n);
			if (!ok && fails++ < 6) fprintf(stderr, "FAIL card %d, Save board, %s, appeared after an earlier read: asked %d result %d saves %u\n",
				card, press_name[p], asked, r, save_calls);
			reread_failed += !ok;
			runs++;
		}
		end_game();
	}
	if (reread_failed) fprintf(stderr, "  Save after an earlier read: %u of 24 failed\n", reread_failed);
	if (fails) {
		fprintf(stderr, "%u of %u board runs failed; failed %ss of 12 per board, press and fault:\n", fails, runs, "card");
		for (int saving = 1; saving >= 0; saving--)
			for (int p = 0; p < 3; p++)
				fprintf(stderr, "  %s %-3s  %2u %2u %2u   (%s / %s / %s)\n", saving ? "Save" : "Load", press_name[p],
					failed[saving][p][0], failed[saving][p][1], failed[saving][p][2], fault_name[0], fault_name[1], fault_name[2]);
	}
	assert(!fails && runs == PC_SLOTS * (3 * 2 * 3 + 2));
	/* The question is real: answering it saves over the card that was found (once, through the writer). */
	start_game("f3", 0x3003u);
	char name[96]; slot_name(name, sizeof(name), "f3", 3);
	io_reset(); snprintf(io.hide, sizeof(io.hide), "%s", name);
	save_calls = 0;
	int r = run_board(true, 3, ".a...a............");
	bb_save_settle();
	io_reset();
	assert(r != SLOTS_BACK && save_calls == 1);
	end_game();
}

/* The selection moved at most once, ends on want, and never left it after reaching it. */
static void check_settled(int want, const char *what)
{
	unsigned moves = 0;
	for (unsigned f = 1; f < frame_count && f < FRAMES; f++) moves += seen[f].sel != seen[f - 1].sel;
	int last = seen[(frame_count < FRAMES ? frame_count : FRAMES) - 1].sel;
	if (moves > 1 || last != want) { fprintf(stderr, "FAIL newest, %s: ended on %d (want %d), %u moves\n", what, last, want, moves); assert(0); }
}

/* A card's date (0: none: its .time no longer matches the state and its picture is gone). */
static void set_date(const char *game, int card, uint32_t saved)
{
	char p[4400]; uint32_t stamp[2];
	snprintf(p, sizeof(p), "%s/%s.state%u.time", dir, game, bb_slot_file(card));
	FILE *f = __real_fopen(p, "rb"); assert(f && __real_fread(stamp, 1, 8, f) == 8 && !fclose(f));
	if (saved) stamp[1] = saved; else stamp[0] ^= 1;
	f = __real_fopen(p, "wb"); assert(f && fwrite(stamp, 1, 8, f) == 8 && !fclose(f));
	if (!saved) { snprintf(p, sizeof(p), "%s/%s.state%u.thm", dir, game, bb_slot_file(card)); assert(!unlink(p)); }
}
static unsigned newest_game;
static void newest_case(const char *what, int n, const int *cards, const uint32_t *dates, int open, bool saving, const char *keys, int want)
{
	char game[16]; snprintf(game, sizeof(game), "n%u", newest_game++);
	start_game(game, 0x5000u + newest_game);
	for (int i = 0; i < n; i++) { seed(cards[i], (uint8_t)(0x60 + i)); set_date(game, cards[i], dates[i]); }
	io_reset(); load_calls = save_calls = 0;
	assert(run_board(saving, open, keys) == SLOTS_BACK && load_calls == 0 && save_calls == 0);
	check_settled(want, what);
	end_game();
}
/* 8. Loading opens on the newest postcard (trunk's rule) without a wait: the board opens on its first listed
 *    card and moves once, silently, when every date is read; any press or touch first keeps it where it is. */
static void newest_cases(void)
{
	static const char idle[] = "................b";
	{ int c[] = {6}; uint32_t d[] = {1000}; newest_case("1 postcard", 1, c, d, 0, false, idle, 6); }
	{ int c[] = {2, 5, 9}; uint32_t d[] = {300, 900, 600}; newest_case("3 postcards", 3, c, d, 0, false, idle, 5); }
	{ int c[] = {1, 4, 8}; uint32_t d[] = {100, 800, 800}; newest_case("equal dates: the first", 3, c, d, 0, false, idle, 4); }
	{ int c[] = {2, 6, 9}; uint32_t d[] = {0, 0, 50}; newest_case("no date counts as oldest", 3, c, d, 0, false, idle, 9); }
	{ int c[] = {3, 7}; uint32_t d[] = {0, 0}; newest_case("no dates at all: the first", 2, c, d, 0, false, idle, 3); }
	{ int c[11]; uint32_t d[11]; for (int i = 0; i < 11; i++) { c[i] = i + 1; d[i] = 1000u + (uint32_t)((i * 7) % 11); }
	  newest_case("11 postcards, slot 1 free", 11, c, d, 0, false, idle, 4); }   /* dates 1000, 1007, 1003, 1010, ...: card 4 */
	{ int c[12]; uint32_t d[12]; for (int i = 0; i < 12; i++) { c[i] = i; d[i] = 2000u + (uint32_t)i; }
	  newest_case("12 postcards: the last-used slot holds one (trunk keeps it)", 12, c, d, 0, false, idle, 0);
	  newest_case("12 postcards, last used slot 7", 12, c, d, 7, false, idle, 7); }
	{ int c[12]; uint32_t d[12]; for (int i = 0; i < 12; i++) { c[i] = i; d[i] = i == 0 ? 0 : 3000u - (uint32_t)i * 10u; }
	  newest_case("12 postcards, last used slot 1 has no date (trunk keeps it)", 12, c, d, 0, false, idle, 0); }
	{ int c[] = {2, 5, 9}; uint32_t d[] = {300, 900, 600}; newest_case("the last-used slot holds one", 3, c, d, 2, false, idle, 2); }
	{ int c[] = {2, 5, 9}; uint32_t d[] = {300, 900, 600}; newest_case("a press on frame 0 cancels the move", 3, c, d, 0, false, "y...............b", 2); }
	{ int c[] = {2, 5, 9}; uint32_t d[] = {300, 900, 600}; newest_case("a press before the dates are read cancels it", 3, c, d, 0, false, ".y..............b", 2); }
	{ int c[] = {2, 5, 9}; uint32_t d[] = {300, 900, 600}; newest_case("a move press cancels it", 3, c, d, 0, false, ".r..............b", 3); }
	{ int c[] = {2, 5, 9}; uint32_t d[] = {300, 900, 600}; newest_case("Save never moves", 3, c, d, 0, true, idle, 0); }
}


/* Keep the first card reader inside fread through another presented frame. */
static const int budget_cards[] = {1, 3, 5, 7, 9, 11};
static bool budget_filled, budget_live_frame;
static void watch_budget(pc_view *v, unsigned f)
{
	(void)f;
	if (pace_held()) {
		assert(!v->card[budget_cards[0]].full);
		budget_live_frame = true;
		pace_release(false);
	}
	for (unsigned i = 0; i < sizeof(budget_cards) / sizeof(*budget_cards); i++)
		if (!v->card[budget_cards[i]].full) return;
	budget_filled = true;
	script = "b"; script_pos = 0;
}
static void budget_shared(void)
{
	start_game("slow", 0x7000u);
	for (int i = 0; i < 6; i++) seed(budget_cards[i], (uint8_t)(0x70 + i));
	static char keys[64];
	memset(keys, '.', sizeof(keys) - 2); keys[sizeof(keys) - 2] = 'b';
	budget_filled = budget_live_frame = false; on_present = watch_budget;
	pace_count_begin("slow.state");
	char gate[64]; snprintf(gate, sizeof(gate), "slow.state%u.thm", bb_slot_file(budget_cards[0]));
	pace_gate(gate);
	assert(run_board(false, 1, keys) == SLOTS_BACK);
	pace_normal(); on_present = NULL;
	assert(budget_filled && budget_live_frame && !pace_overlaps);
	assert(!pace_main_lookups && pace_worker_lookups > 0 && pace_worker_lookups <= 72);
	pace_count_begin(NULL); pace_gate(NULL);
	end_game();
}

/* b. A direction held into its repeat across a board reopen moves the selection with no new press: the one
 *    move to the newest is off for that board too, so the selection never jumps away from where it was moved. */
static void held_shared(void)
{
	start_game("held", 0x7100u);
	int cards[] = {1, 6, 9}; uint32_t dates[] = {300, 600, 900};   /* card 9 is the newest */
	for (int i = 0; i < 3; i++) { seed(cards[i], (uint8_t)(0x80 + i)); set_date("held", cards[i], dates[i]); }
	assert(run_board(false, 0, "H..............................b") == SLOTS_BACK);   /* held into repeat, closed still held */
	assert(run_board(false, 0, ".......h...................b") == SLOTS_BACK);       /* reopened with it held, then let go */
	int highest = 0;
	bool moved = false;
	for (unsigned f = 0; f < frame_count && f < FRAMES; f++) { if (seen[f].sel > highest) highest = seen[f].sel; moved |= seen[f].sel != seen[0].sel; }
	held_keys = 0;
	if (highest >= 9) { fprintf(stderr, "FAIL held: the board jumped to card %d\n", highest); assert(0); }
	assert(moved);   /* the held repeat did move the selection: the test did not pass by losing input */
	end_game();
}


/* c. Home, sleep, exit, closing and game quit while a card is being read: the reader is held inside the
 *    picture read of card 5; the save barrier and the systems' suspend work (registered before the board, as
 *    at startup) must find no read in flight. Also: Continue changed during Home must be shown before Load
 *    acts on it, even on the very first frame back. */
static void copy_slot(const char *from, const char *to);
static char susp_cur[4400], susp_alt[4400], susp_keep[4400];
static void susp_write_continue(APT_HookType type)
{
	if (type == APTHOOK_ONSUSPEND) copy_slot(susp_alt, susp_cur);
}
static void susp_fire_home(pc_view *v, unsigned f)
{
	(void)v;
	if (f == 3) { pace_apt_fire(APTHOOK_ONSUSPEND); pace_apt_fire(APTHOOK_ONRESTORE); }
}
static void suspend_shared(void)
{
	start_game("susp", 0x7200u);
	seed(2, 0x92); seed(5, 0x95);
	char gate[64]; snprintf(gate, sizeof(gate), "susp.state%u.thm", bb_slot_file(5));
	static const APT_HookType events[] = { APTHOOK_ONSUSPEND, APTHOOK_ONSLEEP, APTHOOK_ONEXIT };
	static const char *const names[] = { "Home", "sleep", "exit", "closing", "quit" };
	for (int e = 0; e < 5; e++) {

		pace_gate(gate);
		unsigned runs = pace_barrier_runs;
		if (e < 3) pace_apt_when_held = events[e];
		quit_when_held = e == 4;
		gate_frames = 0;
		int want_r = e == 4 ? SLOTS_QUIT : SLOTS_BACK;
		assert(run_board(false, 2, e < 3 ? "..G.........b" : e == 4 ? "..G...b" : "..Gb") == want_r);
		pace_apt_when_held = -1;
		quit_when_held = false;
		pace_normal();
		if (e < 3) assert(pace_barrier_runs > runs);
		if (pace_overlaps) { fprintf(stderr, "FAIL suspend: %s ran while a card was being read\n", names[e]); assert(0); }
	}
	pace_gate(NULL);
	end_game();
	/* Continue changed during Home: an immediate A on wakeup must only show the new Continue, not load it. */
	start_game("suspc", 0x7210u);
	snprintf(susp_cur, sizeof(susp_cur), "%s/suspc.state%u", dir, (unsigned)BB_SLOT_CONTINUE);
	snprintf(susp_alt, sizeof(susp_alt), "%s/suspc-alt", dir);
	snprintf(susp_keep, sizeof(susp_keep), "%s/suspc-keep", dir);
	memset(core_state, 0x22, sizeof(core_state)); pic_color = 0x2222;
	assert(bb_save_state(BB_SLOT_CONTINUE, true)); bb_save_settle();
	copy_slot(susp_cur, susp_alt);
	memset(core_state, 0x33, sizeof(core_state)); pic_color = 0x3333;
	assert(bb_save_state(BB_SLOT_CONTINUE, true)); bb_save_settle();
	copy_slot(susp_cur, susp_keep);
	pace_on_barrier = susp_write_continue; on_present = susp_fire_home;
	load_calls = 0;
	int r = run_board(false, 0, "....a..b");
	pace_on_barrier = NULL; on_present = NULL;
	if (r != SLOTS_BACK || load_calls) { fprintf(stderr, "FAIL suspend: Continue acted on stale card after Home\n"); assert(0); }
	copy_slot(susp_keep, susp_cur);
	pace_on_barrier = susp_write_continue; on_present = susp_fire_home;
	memset(core_state, 0xEE, sizeof(core_state)); load_calls = 0;
	assert(run_board(false, 0, "....a.a.") == PC_CONTINUE && load_calls == 1 && core_state[0] == 0x22);
	pace_on_barrier = NULL; on_present = NULL;
	end_game();
}

/* d. A postcard changed on the card after the board showed it: the press acts on what is there now. The first
 *    press on the changed card (Load, Toss's question and answer, Replace's answer) only shows it. */
static void copy_file(const char *from, const char *to)
{
	static unsigned char buf[1 << 17];
	FILE *a = __real_fopen(from, "rb"), *b = __real_fopen(to, "wb");
	assert(a && b);
	size_t n;
	while ((n = __real_fread(buf, 1, sizeof(buf), a)) > 0) assert(fwrite(buf, 1, n, b) == n);
	fclose(a); assert(!fclose(b));
}
static void copy_slot(const char *from, const char *to)
{
	static const char *const ext[] = { "", ".thm", ".time" };
	for (int i = 0; i < 3; i++) {
		char a[4400], b[4400];
		snprintf(a, sizeof(a), "%s%s", from, ext[i]); snprintf(b, sizeof(b), "%s%s", to, ext[i]);
		copy_file(a, b);
	}
}
static char fresh_cur[4400], fresh_alt[4400], fresh_keep[4400];
static unsigned fresh_frame;
static void fresh_swap(pc_view *v, unsigned f) { (void)v; if (f == fresh_frame) copy_slot(fresh_alt, fresh_cur); }
static void fresh_case(const char *what, bool saving, const char *keys, unsigned swap_at, bool *acted)
{
	static uint8_t before[4096], after[4096];
	size_t want_n = file_bytes(fresh_alt, before, sizeof(before));
	assert(want_n > 0);
	copy_slot(fresh_keep, fresh_cur);   /* the card holds the postcard the board will show */
	fresh_frame = swap_at; on_present = fresh_swap;
	save_calls = load_calls = 0;
	int r = run_board(saving, 2, keys);
	on_present = NULL;
	bb_save_settle();
	size_t got_n = file_bytes(fresh_cur, after, sizeof(after));
	bool disk_changed = got_n != want_n || memcmp(before, after, want_n) != 0;
	*acted = r != SLOTS_BACK || load_calls || disk_changed || !bb_save_exists(bb_slot_file(2));
	if (*acted) fprintf(stderr, "FAIL fresh: %s acted on a card that had changed (r=%d loads=%u disk=%d)\n", what, r, load_calls, disk_changed);
}
static void fresh_unlink(void)
{
	static const char *const ext[] = { "", ".bak", ".thm", ".thm.bak", ".time", ".time.bak" };
	for (int i = 0; i < 6; i++) {
		char p[4400];
		snprintf(p, sizeof(p), "%s%s", fresh_cur, ext[i]);
		unlink(p);
	}
}
static void set_same_thumb_and_time(const char *game, int card, uint32_t saved)
{
	char p[4400]; uint32_t stamp[2];
	snprintf(p, sizeof(p), "%s/%s.state%u.time", dir, game, bb_slot_file(card));
	FILE *f = __real_fopen(p, "rb"); assert(f && __real_fread(stamp, 1, 8, f) == 8 && !fclose(f));
	stamp[1] = saved;
	f = __real_fopen(p, "wb"); assert(f && fwrite(stamp, 1, 8, f) == 8 && !fclose(f));
	snprintf(p, sizeof(p), "%s/%s.state%u.thm", dir, game, bb_slot_file(card));
	struct { char magic[8]; uint32_t crc, saved, played; uint16_t w, h; } th;
	f = __real_fopen(p, "rb+"); assert(f && __real_fread(&th, 1, sizeof(th), f) == sizeof(th));
	th.saved = saved; th.played = 1234;
	assert(!fseek(f, 0, SEEK_SET) && fwrite(&th, 1, sizeof(th), f) == sizeof(th) && !fclose(f));
	struct utimbuf ut = { (time_t)saved, (time_t)saved };
	snprintf(p, sizeof(p), "%s/%s.state%u", dir, game, bb_slot_file(card));
	assert(!utime(p, &ut));
}
static unsigned press_io_frame, press_stat_before, press_fopen_before, press_stat_after, press_fopen_after;
static void watch_press_io(pc_view *v, unsigned f)
{
	(void)v;
	if (f == press_io_frame - 1) { press_stat_before = io.stat_calls; press_fopen_before = io.fopen_calls; }
	if (f == press_io_frame) { press_stat_after = io.stat_calls; press_fopen_after = io.fopen_calls; }
}
static unsigned mio_at[FRAMES + 1];
static void watch_mio(pc_view *v, unsigned f) { (void)v; if (f < FRAMES) mio_at[f] = __atomic_load_n(&main_io, __ATOMIC_RELAXED); }
static unsigned mid_writes;
static void mid_swap_shared(const char *p, const char *m)
{
	(void)p;
	if (strchr(m, 'w') || strchr(m, '+')) { copy_slot(fresh_alt, fresh_cur); mid_writes++; }
	else fopen_hook = mid_swap_shared;
}
static void mid_arm_shared(pc_view *v, unsigned f) { (void)v; if (f == 6) fopen_hook = mid_swap_shared; }
static bool mid_saw_write;
static void mid_swap_after_compare(const char *p, const char *m)
{
	if (strchr(m, 'w') || strchr(m, '+')) { mid_saw_write = true; post_fopen_hook = mid_swap_after_compare; return; }
	size_t n = strlen(fresh_cur);
	if (mid_saw_write && !strncmp(p, fresh_cur, n) && (!p[n] || (strstr(p + n, ".toss-journal/") && !strstr(p + n, "/prepared")))) {
		char tmp[4600]; snprintf(tmp, sizeof(tmp), "%s.ext", fresh_cur);
		FILE *in = __real_fopen(fresh_alt, "rb"), *out = __real_fopen(tmp, "wb");
		assert(in && out);
		uint8_t buf[4096]; size_t k;
		while ((k = __real_fread(buf, 1, sizeof(buf), in)) > 0) assert(fwrite(buf, 1, k, out) == k);
		fclose(in); assert(!fclose(out));
		assert(!rename(tmp, fresh_cur));
		mid_writes++;
		return;
	}
	post_fopen_hook = mid_swap_after_compare;
}
static void mid_arm_compare_shared(pc_view *v, unsigned f) { (void)v; if (f == 6) { mid_saw_write = false; post_fopen_hook = mid_swap_after_compare; } }
static unsigned inflight_stats_before;
static void inflight_mark_shared(void) { inflight_stats_before = __atomic_load_n(&io.stat_calls, __ATOMIC_RELAXED); }
static void fresh_shared(void)
{
	start_game("fresh", 0x7300u);
	snprintf(fresh_cur, sizeof(fresh_cur), "%s/fresh.state%u", dir, bb_slot_file(2));
	snprintf(fresh_alt, sizeof(fresh_alt), "%s/fresh-alt", dir);
	snprintf(fresh_keep, sizeof(fresh_keep), "%s/fresh-keep", dir);
	seed(2, 0x22); set_date("fresh", 2, 1000);
	copy_slot(fresh_cur, fresh_alt);   /* another postcard for the same card */
	seed(2, 0x33); set_date("fresh", 2, 2000);
	copy_slot(fresh_cur, fresh_keep);
	bool a1, a2, a3;
	fresh_case("Load", false, "......a...b", 4, &a1);              /* shown, changed, A */
	fresh_case("Toss", true, "....x....x...bb", 7, &a2);           /* question, changed, answer */
	fresh_case("Replace", true, "....a....a........bb", 7, &a3);   /* question, changed, answer */
	/* In-flight case: card disappears while its reader is held in fread; A must re-read and not load it. */
	copy_slot(fresh_keep, fresh_cur);
	char gate[64]; snprintf(gate, sizeof(gate), "fresh.state%u.thm", bb_slot_file(2));

	pace_gate(gate);
	gate_frames = 0; on_put = fresh_unlink; load_calls = 0;
	int r_inf = run_board(false, 2, ".GPa...b");
	on_put = NULL; pace_normal();
	unsigned ov = pace_overlaps;
	pace_gate(NULL);
	bool a4 = r_inf != SLOTS_BACK || load_calls != 0 || ov != 0;
	if (a4) fprintf(stderr, "FAIL fresh: in-flight Load acted on removed card (r=%d loads=%u ov=%u)\n", r_inf, load_calls, ov);
	/* the press after the card was shown as it is now acts on it */
	memset(core_state, 0xEE, sizeof(core_state)); load_calls = 0;
	copy_slot(fresh_alt, fresh_cur);
	assert(run_board(false, 2, "..a.") == 2 && load_calls == 1 && core_state[0] == 0x22);
	assert(!a1 && !a2 && !a3 && !a4);

	/* Same-metadata swap: two saves from different core states (0x55 vs 0x44)
	 * with identical thumbnail pixels, play time, saved timestamp and file mtime. */
	memset(core_state, 0x44, sizeof(core_state)); pic_color = 0x5555;
	assert(bb_save_state(bb_slot_file(2), true)); bb_save_settle();
	set_same_thumb_and_time("fresh", 2, 2000);
	copy_slot(fresh_cur, fresh_alt);
	static uint8_t alt_bytes[4096], cur_bytes[4096];
	size_t alt_n = file_bytes(fresh_alt, alt_bytes, sizeof(alt_bytes));
	assert(alt_n > 0);
	memset(core_state, 0x55, sizeof(core_state)); pic_color = 0x5555;
	assert(bb_save_state(bb_slot_file(2), true)); bb_save_settle();
	set_same_thumb_and_time("fresh", 2, 2000);
	copy_slot(fresh_cur, fresh_keep);
	bool s1, s2, s3;
	memset(core_state, 0xEE, sizeof(core_state));
	fresh_case("same-meta Load", false, "......a...b", 4, &s1);
	assert(!s1 && core_state[0] == 0xEE);
	fresh_case("same-meta Toss", true, "....x....x...bb", 7, &s2);
	assert(!s2 && file_bytes(fresh_cur, cur_bytes, sizeof(cur_bytes)) == alt_n && !memcmp(cur_bytes, alt_bytes, alt_n));
	memset(core_state, 0xEE, sizeof(core_state));
	fresh_case("same-meta Replace", true, "....a....a........bb", 7, &s3);
	assert(!s3 && file_bytes(fresh_cur, cur_bytes, sizeof(cur_bytes)) == alt_n && !memcmp(cur_bytes, alt_bytes, alt_n));

	/* Corrupted payload keeping the exact same 32-byte header swapped in before 2nd A:
	 * numbered_write's full payload validation must reject it as stale and leave disk bytes intact;
	 * after the stale refresh resolves the slot to RAW, confirming Toss on the refreshed card works (no livelock). */
	copy_slot(fresh_keep, fresh_cur);
	size_t keep_n = file_bytes(fresh_keep, alt_bytes, sizeof(alt_bytes));
	assert(keep_n > 64);
	alt_bytes[48] ^= 0xFF;   /* corrupt payload without changing 32-byte header */
	{
		FILE *f = __real_fopen(fresh_alt, "wb");
		assert(f && fwrite(alt_bytes, 1, keep_n, f) == keep_n && !fclose(f));
	}
	fresh_frame = 7; on_present = fresh_swap;
	memset(core_state, 0xEE, sizeof(core_state));
	assert(run_board(true, 2, "....a....a........bb") == SLOTS_BACK);
	on_present = NULL; bb_save_settle();
	assert(file_bytes(fresh_cur, cur_bytes, sizeof(cur_bytes)) == keep_n && !memcmp(cur_bytes, alt_bytes, keep_n));
	/* No livelock on a corrupted card: first Toss triggers stale refresh -> RAW, second Toss deletes it cleanly. */
	assert(run_board(true, 2, "....x..xW..x..xW..b") == SLOTS_BACK);
	assert(!bb_save_exists(bb_slot_file(2)));

	/* Unverifiable identity (sibling .bak returns EIO -> TOKEN_NONE): Load refreshes instead of loading. */
	copy_slot(fresh_keep, fresh_cur);
	io_reset(); snprintf(io.fail_stat, sizeof(io.fail_stat), "fresh.state%u.bak", bb_slot_file(2));
	load_calls = 0; memset(core_state, 0xEE, sizeof(core_state));
	assert(run_board(false, 2, "....a...b") == SLOTS_BACK && load_calls == 0 && core_state[0] == 0xEE);
	io_reset();

	/* Opening Replace? (1st A), confirming Replace (2nd A), and Toss? (1st X) on a settled card do zero main-thread SD I/O. */
	copy_slot(fresh_keep, fresh_cur);
	io_reset(); __atomic_store_n(&main_io, 0, __ATOMIC_RELAXED); memset(mio_at, 0, sizeof(mio_at));
	on_present = watch_mio;
	assert(run_board(true, 2, "....a....a........b") >= 0 && seen[4].replace);
	on_present = NULL; bb_save_settle();
	assert(mio_at[4] == mio_at[3] && mio_at[9] == mio_at[8]);
	copy_slot(fresh_keep, fresh_cur);
	io_reset(); press_io_frame = 4; on_present = watch_press_io;
	assert(run_board(true, 2, "....x..bb") == SLOTS_BACK && seen[4].toss);
	on_present = NULL;
	assert(press_stat_after == press_stat_before && press_fopen_after == press_fopen_before);

	/* F2: a save swapped in during Toss's own archive (first write-mode open of the answer) must NOT be deleted. */
	seed(2, 0x66); set_date("fresh", 2, 3000);
	copy_slot(fresh_cur, fresh_alt);
	seed(2, 0x77); set_date("fresh", 2, 4000);
	alt_n = file_bytes(fresh_alt, alt_bytes, sizeof(alt_bytes));
	assert(alt_n > 64);
	mid_writes = 0; fopen_hook = NULL; on_present = mid_arm_shared;
	assert(run_board(true, 2, "....x....x...bb") == SLOTS_BACK);
	on_present = NULL; fopen_hook = NULL; bb_save_settle();
	assert(mid_writes == 1 && bb_save_exists(bb_slot_file(2)));
	assert(file_bytes(fresh_cur, cur_bytes, sizeof(cur_bytes)) == alt_n && !memcmp(cur_bytes, alt_bytes, alt_n));

	/* F2 rename pin: swap a new save (0x88) into fresh_cur atomically WHILE matches_archived holds the open handle
	 * to the old copy (0x77). Without rename(name, .toss), unlink(name) deletes 0x88 and this assertion fails. */
	seed(2, 0x88); set_date("fresh", 2, 5000);
	copy_slot(fresh_cur, fresh_alt);
	seed(2, 0x77); set_date("fresh", 2, 4000);
	alt_n = file_bytes(fresh_alt, alt_bytes, sizeof(alt_bytes));
	assert(alt_n > 64);
	mid_writes = 0; post_fopen_hook = NULL; on_present = mid_arm_compare_shared;
	assert(run_board(true, 2, "....x....x...bb") == SLOTS_BACK);
	on_present = NULL; post_fopen_hook = NULL; bb_save_settle();
	assert(mid_writes == 1 && bb_save_exists(bb_slot_file(2)));
	assert(file_bytes(fresh_cur, cur_bytes, sizeof(cur_bytes)) == alt_n && !memcmp(cur_bytes, alt_bytes, alt_n));

	/* F3: pressing 1st A (Replace?) on a card currently in flight joins and reuses that read (0 extra stat calls). */
	copy_slot(fresh_keep, fresh_cur);
	io_reset(); pace_gate(gate); gate_frames = 0;
	on_put = inflight_mark_shared;
	assert(run_board(true, 2, ".GPa..bb") == SLOTS_BACK);
	on_put = NULL; pace_normal(); pace_gate(NULL);
	{ bool saw_rep = false; for (unsigned f = 0; f < frame_count && f < FRAMES; f++) saw_rep |= seen[f].replace; assert(saw_rep); }
	assert(__atomic_load_n(&io.stat_calls, __ATOMIC_RELAXED) == inflight_stats_before);
	end_game();
}

/* e. Toss on a card already read while another card is being read: the board waits for that read before it
 *    touches any file (the reader is held inside card 5's picture read). */
static void toss_during_read_shared(void)
{
	start_game("toss", 0x7400u);
	seed(2, 0xa2); seed(5, 0xa5);
	char gate[64]; snprintf(gate, sizeof(gate), "toss.state%u.thm", bb_slot_file(5));

	pace_gate(gate);
	gate_frames = 0;
	assert(run_board(false, 2, "..Gx..x.W..b") == SLOTS_BACK);
	pace_normal();
	unsigned overlaps = pace_overlaps;
	pace_gate(NULL);
	if (overlaps) { fprintf(stderr, "FAIL toss: the board touched files while a card was being read\n"); assert(0); }
	assert(!bb_save_exists(bb_slot_file(2)));   /* the toss happened */
	end_game();
}

static bool barrier_fired_shared;
static void assert_toss_settled_shared(APT_HookType hook)
{
	assert(hook == APTHOOK_ONSUSPEND && bb_later_idle());
	barrier_fired_shared = true;
}

/* g. Async Toss on the save worker: frame budget under slow SD, visible "Tossing..." notice,
 *    safe input hold (D-pad/A/X/B ignored while in flight), and clean settle on close and suspend. */
static void queued_gb_toss_and_save(void)
{
 static const bb_system_t gb = { .id = "gb", .short_name = "Game Boy", .save = &save_ops };
 start_game_for(&gb, "queue-gb", 0x7601u);
 seed(2, 0xb2); seed(3, 0xb3);
 unsigned slot = (unsigned)bb_slot_file(2), other = (unsigned)bb_slot_file(3), captures = save_calls;
 bb_slot_info shown, following;
 assert(bb_save_slot_info(slot, &shown, NULL) && shown.used);
 assert(bb_save_slot_info(other, &following, NULL) && following.used);
 bb_numbered_delete del, second;
 bb_numbered_save saving;
 bool stale;
 pace_gate(".toss-journal/");
 assert(bb_save_delete_start_expected(&del, slot, &shown.token, &stale));
 pace_wait_held();
 assert(pace_held() && save_calls == captures);
 assert(bb_save_delete_start_expected(&second, other, &following.token, &stale));
 memset(core_state, 0xd2, sizeof(core_state));
 assert(bb_save_numbered_start(&saving, slot, NULL));
 bb_save_settle();
 assert(bb_later_done(&del.task) && del.deleted && bb_later_done(&saving.task) && saving.saved);
 assert(bb_later_done(&second.task) && second.deleted && !bb_save_exists(other));
 assert(pace_overlaps == 0 && save_calls == captures + 1);
 pace_gate(NULL);
 memset(core_state, 0, sizeof(core_state));
 assert(bb_save_state(slot, false) && core_state[0] == 0xd2);
 end_game();
}

static void async_toss_shared(void)
{
	start_game("atoss", 0x7600u);
	seed(2, 0xb2); seed(3, 0xb3); seed(4, 0xb4);
	/* 1. Toss starts its file work off-thread and presents the busy notice before completion. */
	saw_tossing_held = saw_tossing_any = tossing_moved = tossing_bar_nonzero = false;
	pace_count_begin(".toss");
	pace_gate(".toss");
	gate_frames = 0;
	assert(run_board(false, 2, "......x..xGUW..b") == SLOTS_BACK);
	pace_normal();
	assert(gate_frames < 20000 && pace_gate_done && !pace_overlaps);
	assert(!pace_main_lookups && pace_worker_lookups > 0);
	pace_count_begin(NULL); pace_gate(NULL);
	assert(saw_tossing_held && saw_tossing_any && !tossing_moved && !tossing_bar_nonzero);
	assert(!bb_save_exists(bb_slot_file(2)) && undo_delete);

	/* 2. Safe input hold while Toss is gated in flight: r/l/a/x/b are ignored until worker finishes. */
	saw_tossing_any = tossing_moved = tossing_bar_nonzero = false;

	pace_gate(".toss");
	gate_frames = 0;
	assert(run_board(false, 3, "....x..xGrlaxbUW..b") == SLOTS_BACK);
	pace_normal();
	assert(gate_frames < 20000 && pace_overlaps == 0 && saw_tossing_any && !tossing_moved && !tossing_bar_nonzero);
	pace_gate(NULL);
	assert(!bb_save_exists(bb_slot_file(3)) && bb_save_exists(bb_slot_file(4)));

	/* 3. Close/exit while Toss is gated in flight: bb_save_settle completes cleanly before returning. */
	seed(2, 0xc2);

	pace_gate(".toss");
	gate_frames = 0; quit_when_held = true; undo_delete = false;
	assert(run_board(false, 2, "....x..xG.....") == SLOTS_QUIT);
	quit_when_held = false;
	pace_normal();
	assert(gate_frames < 20000 && pace_overlaps == 0 && !bb_save_exists(bb_slot_file(2)) && undo_delete);
	pace_gate(NULL);

	/* The older system hook observes the worker already drained. */

	pace_gate(".toss-journal/");
	pace_apt_when_held = APTHOOK_ONSUSPEND;
	gate_frames = 0; barrier_fired_shared = false; pace_on_barrier = assert_toss_settled_shared;
	assert(run_board(false, 4, "......x..x.W..b") == SLOTS_BACK);
	pace_on_barrier = NULL;
	pace_apt_when_held = -1;
	pace_normal();
	assert(pace_overlaps == 0);
	pace_gate(NULL);
	assert(barrier_fired_shared && !bb_save_exists(bb_slot_file(4)));
	end_game();
}

/* f. A direction already held when the board opens (no new press on the board): no move to the newest. */
static void held_at_open_shared(void)
{
	start_game("heldo", 0x7500u);
	int cards[] = {1, 6, 9}; uint32_t dates[] = {300, 600, 900};
	for (int i = 0; i < 3; i++) { seed(cards[i], (uint8_t)(0x84 + i)); set_date("heldo", cards[i], dates[i]); }
	held_keys = KEY_RIGHT;
	assert(run_board(false, 0, "......h..........b") == SLOTS_BACK);
	held_keys = 0;
	for (unsigned f = 0; f < frame_count && f < FRAMES; f++)
		if (seen[f].sel >= 9) { fprintf(stderr, "FAIL held at open: the board jumped to card %d\n", seen[f].sel); assert(0); }
	end_game();
}

static bool pic2, pic5;
static void watch_pictures(pc_view *v, unsigned f) { (void)f; pic2 |= v->card[2].full != NULL; pic5 |= v->card[5].full != NULL; }

/* Run only some sections: check_x 2,5 (the default is all). */
static const char *only;
static bool want(int n)
{
	if (!only) return true;
	for (const char *c = only; *c; c++) if (*c == (n < 10 ? '0' + n : 'a' + n - 10)) return true;   /* sections 1-9, a... */
	return false;
}

static backup_result restore_test_action=BACKUP_POSTCARDS;
#include "quick_gba.h"
int main(int argc, char **argv)
{
	only = argc > 1 ? argv[1] : NULL;
	pace_start();
	char hist[4200];
	assert(test_mkdtemp(dir, sizeof(dir), "bb-pof-shared"));
	snprintf(hist, sizeof(hist), "%s/history", dir);
	history_set_root(hist);
	if (want(1)) {
  const char *systems[]={"gba","gb","nes"};
  quick_system=test_sys;
  for(unsigned s=0;s<3;s++){quick_system.id=systems[s];quick_script();quick_then_pause();end_game();bb_session_end();}
 }

	/* Overwrite and Toss must each retain the picture of the displaced state. */
	start_game("oldpic", 0x2222u);
	seed(2, 0x22);
	seed(2, 0x33);
	hist_entry_t oldpic;
	static uint16_t pixels[256 * 192];
	assert(history_list("gba-oldpic", false, &oldpic, 1) == 1 && oldpic.kind == HIST_SAVE);
	assert(history_picture(&oldpic, pixels) && pixels[96 * 256 + 128] == 0x2222);
	assert(bb_save_delete(bb_slot_file(2)));
	assert(history_list("gba-oldpic", false, &oldpic, 1) == 1 && oldpic.kind == HIST_DELETE);
	assert(history_picture(&oldpic, pixels) && pixels[96 * 256 + 128] == 0x3333);
	end_game();

	start_game("gameA", 0x1111u);
	seed(2, 0x22);
	seed(5, 0x55);
	set_date("gameA", 2, 5000); set_date("gameA", 5, 4000);   /* card 2 is the newest: the Load board stays on it */
	save_calls = 0;

	if (want(1)) {
	/* 1. First frame: one listing, no stat, no open; the selection stays where it opened. */
	io_reset(); load_calls = 0;
	assert(run_board(false, 0, ".....b") == SLOTS_BACK);
	assert(f0_opendir == 1 && f0_stat == 0 && f0_fopen == 0);
	assert(load_calls == 0);
	for (unsigned f = 0; f < frame_count; f++) assert(seen[f].sel == 2);   /* the first listed card, never moved */
	assert(seen[2].pic_sel);   /* read after the first frame */

	}
	if (want(3)) {
	/* 3. Presses on a card not read yet act as on trunk. A on frame 0 loads the selected card. */
	io_reset(); load_calls = 0; memset(core_state, 0xEE, sizeof(core_state));
	assert(run_board(false, 2, "a.") == 2 && load_calls == 1 && core_state[0] == 0x22);
	/* A tap on the selected card on frame 0 uses it. */
	io_reset(); load_calls = 0; memset(core_state, 0xEE, sizeof(core_state));
	assert(run_board(false, 5, "t.") == 5 && load_calls == 1 && core_state[0] == 0x55);
	/* A tap on another card not read yet moves to it, nothing else; a second tap uses it. */
	io_reset(); load_calls = 0; memset(core_state, 0xEE, sizeof(core_state));
	assert(run_board(false, 2, "T5T5.") == 5 && load_calls == 1 && core_state[0] == 0x55);
	assert(seen[0].sel == 5);
	/* X on frame 0 asks Toss? (the card is read first); B takes it back; nothing is tossed. */
	io_reset();
	assert(run_board(true, 5, "x.bb") == SLOTS_BACK && seen[0].toss && seen[1].toss && !seen[2].toss);
	assert(bb_save_exists(bb_slot_file(5)));
	/* Save on frame 0 on a listed card asks Replace?. */
	io_reset(); save_calls = 0;
	assert(run_board(true, 2, "a.bb") == SLOTS_BACK && seen[0].replace && save_calls == 0);
	/* No Continue point: the strip is not there. Up from the top row and a tap where it would be never reach it. */
	assert(!bb_save_continue_present(BB_SLOT_CONTINUE));
	io_reset();
	assert(run_board(false, 2, "..u.u.uTc..b") == SLOTS_BACK);
	for (unsigned f = 0; f < frame_count && f < FRAMES; f++) assert(seen[f].sel >= 0 && seen[f].sel < PC_SLOTS);
	/* The same with a Toss question up: the question never makes the hidden strip a target either. */
	io_reset();
	assert(run_board(false, 2, "x.u.u.uTc..bb") == SLOTS_BACK);
	for (unsigned f = 0; f < frame_count && f < FRAMES; f++) assert(seen[f].sel >= 0 && seen[f].sel < PC_SLOTS);

	}
	if (want(4)) {
	/* 4. One picture buffer for the board, as on trunk; failed allocations never block or corrupt. */
	io_reset();
	assert(run_board(false, 2, "........b") == SLOTS_BACK && io.linear_calls == 1);
	io_reset(); io.linear_fail_after = 1;   /* the buffer is there, every later allocation fails */
	frame_count = 0;
	pic2 = pic5 = false;
	on_present = watch_pictures;
	assert(run_board(false, 2, "......b") == SLOTS_BACK);
	on_present = NULL;
	assert(pic2 && pic5);   /* every read card has its picture */
	io_reset(); io.linear_fail_after = 0;   /* no buffer at all: the board works without pictures */
	load_calls = 0; memset(core_state, 0xEE, sizeof(core_state));
	assert(run_board(false, 5, "..a.") == 5 && load_calls == 1 && core_state[0] == 0x55);
	io_reset();

	}
	if (want(5)) {
	/* 5. Names in any letter case. */
	{
		char a[4400], b[4400];
		snprintf(a, sizeof(a), "%s/gameA.state%u", dir, bb_slot_file(5));
		snprintf(b, sizeof(b), "%s/gameA.state%u.BAK", dir, bb_slot_file(5));
		assert(!rename(a, b));
		assert(bb_save_slots_present() >> bb_slot_file(5) & 1);
		assert(!rename(b, a));
		snprintf(b, sizeof(b), "%s/gameA.state%u.Tmp", dir, bb_slot_file(7));
		FILE *f = __real_fopen(b, "wb"); assert(f); fputs("x", f); fclose(f);
		assert(bb_save_slots_present() >> bb_slot_file(7) & 1);
		assert(!unlink(b));
	}

	}
	if (want(6)) {
	/* 6. A read error is trunk's answer: used, and Save asks first. */
	io_reset(); snprintf(io.fail_stat, sizeof(io.fail_stat), "gameA.state%u", bb_slot_file(2)); save_calls = 0;
	assert(run_board(true, 2, ".a.bb") == SLOTS_BACK && seen[1].replace && save_calls == 0);
	io_reset();
	}
	if (want(17)) {
		/* Keep one Menu tap during the stamp. The board returns to
		 * Pause after the write, with slot 2 committed exactly once. */
		io_reset(); save_calls = 0; gate_frames = 0;
		keep_stamp = true;
		assert(run_board(true, 1, "aSm.....b") == SLOTS_MENU);
		keep_stamp = false;
		assert(gate_frames < 20000 && save_calls == 1 && bb_save_exists(bb_slot_file(1)));
	}
	if (want(9)) {
	/* 9. An error on a sibling name keeps the readable copy's picture and date (the Continue question). */
	{
		static uint16_t px[BB_THUMB_MAX_W * BB_THUMB_MAX_H];
		bb_slot_info in;
		snprintf(io.fail_stat, sizeof(io.fail_stat), "gameA.state%u.bak", bb_slot_file(5));
		assert(bb_save_slot_info(bb_slot_file(5), &in, px));
		io_reset();
		assert(in.used && in.w == 16 && in.h == 16 && in.saved && px[0] == 0x5555);
	}

	}
	bool live = true;
	if (want(7)) {
	live = false;
	/* 7. Closing mid-fill, then another game: nothing of the first game shows. */
	assert(run_board(false, 0, "b") == SLOTS_BACK);
	end_game();
	start_game("gameB", 0x2222u);
	load_calls = 0;
	assert(run_board(false, 2, "..a.b") == SLOTS_BACK && load_calls == 0);
	end_game();

	}
	if (want(8)) {
		if (live) { end_game(); live = false; }
		newest_cases();
	}
	if (want(9)) {
		/* 9. Back out of the Load board after a refused card: the card's three-line strip shows the reason's one-line
		 *    form, any other notice as it is (the board itself shows the whole reason) */
		static const char why[] = "This save point was made with the GBA BIOS file. Put gba_bios.bin back in /3ds/BreadBox/bios/ to load it.";
		bb_save_refuse(why, "Needs the GBA BIOS file it was made with.");
		bb_pause_notice(why);
		assert(!strcmp(pause_notice(), "Needs the GBA BIOS file it was made with."));
		bb_pause_notice("Quick loaded.");
		assert(!strcmp(pause_notice(), "Quick loaded."));
		bb_save_refuse(why, NULL); bb_pause_notice(why);
		assert(!strcmp(pause_notice(), why));   /* no one-line form: the whole reason */
		bb_save_refuse(NULL, NULL);

		if (live) { end_game(); live = false; }
		start_game("gameRefusal", 0x9999u);
		seed(2, 0x22);
		undo_ready = true;
		save_calls = load_calls = 0;
		refusal_reason = why;
		assert(run_board(false, 2, "....a...b") == SLOTS_BACK);
		assert(bb_save_refusal() == why && undo_ready && !save_calls && !load_calls);
		refusal_reason = NULL;
		const char *region = "Postcard uses another NES region.";
		session_refusal = region;
		assert(run_board(false, 2, "....a...b") == SLOTS_BACK);
		assert(bb_save_refusal() == region && bb_save_runnable() && undo_ready && !save_calls && !load_calls);
		session_refusal = NULL;
		end_game();
	}
	if (want(10)) {
		if (live) { end_game(); live = false; }
		budget_shared();
	}
	if (want(11)) {
		if (live) { end_game(); live = false; }
		held_shared();
	}
	if (want(12)) { if (live) { end_game(); live = false; } suspend_shared(); }
	if (want(13)) { if (live) { end_game(); live = false; } fresh_shared(); }
	if (want(14)) { if (live) { end_game(); live = false; } toss_during_read_shared(); }
	if (want(15)) { if (live) { end_game(); live = false; } held_at_open_shared(); }
	if (want(16)) { if (live) { end_game(); live = false; } async_toss_shared(); queued_gb_toss_and_save(); }
	if (want(2)) {
		if (live) end_game();
		fault_injection();
	}
	puts("PASS shared postcard-open-fast suite");
	return 0;
}

#include "backup_sheet.h"
backup_result backup_open(const backup_request *r){if(!r)return BACKUP_READY;assert(!r->ps1);if(restore_test_action!=BACKUP_POSTCARDS)strcpy(r->choice->path,"picked");return restore_test_action;}
bool bb_save_restore_backup(bool game,const hist_entry_t *choice)
{ assert(choice->path[0]);return restore_test_action==(game?BACKUP_GAME:BACKUP_STATE); }
