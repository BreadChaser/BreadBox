/* The PS1 postcard board and pause card scan: the real systems/ps1/savestates.c with statefile.c,
 * postcard_files.c, safefile.c and history.c, and the real card touch and move code (postcards.c pc_input,
 * components/postcards.inc pc_layout). Only drawing, sound and the console are stand-ins.
 *  1. The board's first frame costs one folder listing; the Auto-saves and Memory cards pages are read
 *     when they open.
 *  2. Fault injection, every slot x every press (A, tap, X) x both boards x three faults where the listing
 *     says empty but a read by name says used or cannot say: Save asks Replace?, X asks Delete?, Load only
 *     shows the slot, and the board never hands back a save or a load before an answer. Save on a slot
 *     read empty earlier reads it again at the press (the file appeared after that read).
 *  3. A press on a slot not read yet is never lost (read first, then as on trunk); a tap on another moves.
 *  4. states_slot_used keeps nothing between calls: a write shows at once.
 *  5. The pause card scan (states_slots_scan): one listing, and its X target confirmed by name; a file the
 *     listing missed, or a name the SD card cannot answer for, is never the X target.
 *  6. Memory cards: a real copy in the history is restored on the page's first use, while slots still fill.
 *  7. A read error is trunk's answer (used, Save asks first); names in any letter case are listed.
 *  8. Pictures stay with their own slot and page; closing mid-fill and another game keep nothing.
 *  9. Loading opens on the newest save, moving once; any press first cancels the move.
 *  a. The real screen hand-over (ui_swap_keys, ui_moved, ui_resume_sample from ui.c, a 60 Hz clock): a Save
 *     press held back while the board dims still meets the read by name when it is let through (a file or
 *     an SD error that arrives during the dim asks Replace?); a move during the dim calls the Save off; a
 *     press buffered while the board comes back meets the slot it lands on. (From the independent review of
 *     fd1876ad, probe_ps1_swap.c, cases A-G.) */
#define BB_MENU_SCRIPT
#include "postcards.h"
#include "bb_loading.h"
#include "theme.h"
#include "ui_list.h"
#include "ui_motion.h"
#include "ui_style.h"
#include "devtools.h"
#include "savestates.h"
#include "statefile.h"
#include "bb_slots.h"
#include "ui_words.h"
#include "safefile.h"
#include "postcard_files.h"
#include "history.h"
#include "memory_cards.h"
#include "cold_code.h"
#include "app_paths.h"
#include "app_input.h"
#include "uisound.h"
#include "ui_card_slide.h"
#include "../../core/libpcsxcore/psxcommon.h"
#include "../../core/libpcsxcore/r3000a.h"
#include "../../core/libpcsxcore/gpu.h"
#include "../../core/include/psemu_plugin_defs.h"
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
#ifndef GPU_RGB565
#define GPU_RGB565 2
#endif
#ifndef GPU_LINEAR
#define GPU_LINEAR 1
#endif

/* ---- the SD card: counters and faults ---- */
DIR *__real_opendir(const char *);
struct dirent *__real_readdir(DIR *);
int __real_stat(const char *, struct stat *);
FILE *__real_fopen(const char *, const char *);
size_t __real_fread(void *, size_t, size_t, FILE *);
static struct {
	unsigned opendir_calls, stat_calls, fopen_calls;
	char hide[64];       /* the listing leaves out this name and its siblings */
	char fail_stat[64];  /* a stat of a path ending in this name fails with EIO */
	bool fail_opendir;
} io;
static void io_reset(void) { memset(&io, 0, sizeof(io)); }
static bool fail_card_listing_once, room_layout;
static bool ends_with(const char *s, const char *suf)
{
	size_t ls = strlen(s), lf = strlen(suf);
	return lf && ls >= lf && !strcmp(s + ls - lf, suf) && (ls == lf || s[ls - lf - 1] == '/');
}
DIR *__wrap_opendir(const char *p)
{
	__atomic_add_fetch(&io.opendir_calls, 1, __ATOMIC_RELAXED);
	if (fail_card_listing_once && ends_with(p, "cards-gameA")) {
		fail_card_listing_once = false;
		errno = EIO;
		return NULL;
	}
	if (io.fail_opendir) { errno = EIO; return NULL; }
	return __real_opendir(p);
}
struct dirent *__wrap_readdir(DIR *d)
{
	struct dirent *e;
	size_t n = strlen(io.hide);
	while ((e = __real_readdir(d)) && n && !strncmp(e->d_name, io.hide, n) && (!e->d_name[n] || e->d_name[n] == '.'))
		;
	return e;
}
#include "frame_pace.h"
static void (*fopen_hook)(const char *, const char *);
static void (*post_fopen_hook)(const char *, const char *);
int __wrap_stat(const char *p, struct stat *st)
{
	__atomic_add_fetch(&io.stat_calls, 1, __ATOMIC_RELAXED);
	pace_main_io();
	pace_count_io(p);
	if (io.fail_stat[0] && ends_with(p, io.fail_stat)) { errno = EIO; return -1; }
	return __real_stat(p, st);
}
FILE *__wrap_fopen(const char *p, const char *m)
{
	__atomic_add_fetch(&io.fopen_calls, 1, __ATOMIC_RELAXED);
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
struct PcsxSaveFuncs SaveFuncs;
PcsxConfig Config;
int padToggleAnalog(unsigned int index) { (void)index; return 0; }
bool __real_retro_serialize(void *data, size_t size) { (void)data; (void)size; return false; }
bool __real_retro_unserialize(const void *data, size_t size) { (void)data; (void)size; return false; }
void log_printf(const char *fmt, ...) { (void)fmt; }
static const theme_t dummy_theme = {0};
const theme_t *theme(void) { return &dummy_theme; }
bool theme_is_room(void) { return room_layout; }
/* Section j: a dialog that ends because HOME > Close was chosen: from then on the app is closing and the GPU right is gone. */
static bool app_closing, close_in_dialog;
static unsigned frames_at_close, gpu_after_close;
static void dialog_closes(void);
bool aptMainLoop(void) { return !app_closing && pace_apt_loop(); }
bool aptShouldClose(void) { return app_closing; }
bool gspHasGpuRight(void) { return !app_closing; }
size_t linearSpaceFree(void) { return 32 * 1024 * 1024; }
static u64 fake_tick = 1000;
static bool swap_real;   /* section a: the real hand-over code and one clock step per frame */
u64 svcGetSystemTick(void) { if (!swap_real) fake_tick += 4468724; return fake_tick; }
static bool quit_when_held;
bool dev_tick(bool p) { (void)p; return quit_when_held && pace_held(); }
int dev_ui_pending(void) { return 0; }
void dev_tick_keys(void) {}
static bool loading_paused;
static unsigned picker_pauses, paused_polls;
void bb_loading_pause(bool pause)
{
	assert(pause != loading_paused);
	loading_paused = pause;
	if (pause) picker_pauses++;
}
void input_poll(void)
{
	if (loading_paused) paused_polls++;
	if (swap_real) fake_tick += SYSCLOCK_ARM11 / 60;
}
/* app/ui/ui.c's hand-over, renamed real_* so the other sections keep their pass-through */
u32 ui_resume_pending;
static u32 swap_keys, swap_buffer, swap_token, swap_buffer_token, swap_buffer_tick, swap_enter_tick;
static u64 pause_closed_tick;
void sfx_default(int s) { (void)s; }
void sfx_flush(void) {}void sfx_new_frame(void){}void sfx_page_turn(void){}
#ifndef PSX3D_COLD
#define PSX3D_COLD
#endif
#include "ui-swap-real.inc"
static void swap_reset(void)
{
	ui_resume_pending = 0;
	swap_keys = swap_buffer = swap_token = swap_buffer_token = swap_buffer_tick = swap_enter_tick = 0;
	pause_closed_tick = 0;
}

/* One press per frame: '.' none, a x b, d u l r L R, t = tap the selected slot, T<n> = tap slot n (hex). */
static const char *script = "";
static size_t script_pos;
static int touch_card = -1;
static u32 held_keys;
static void (*on_put)(void);
static unsigned gate_frames;
static const pc_view *board_view;
static u32 next_keys(void)
{
	touch_card = -1;
	if (!script[script_pos]) return KEY_B;
	char c = script[script_pos++];
	switch (c) {
	case 'a': return KEY_A;
	case 'x': return KEY_X;
	case 'b': return KEY_B;
	case 'R': return KEY_R;
	case 'L': return KEY_L;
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
	case 'T': { char h = script[script_pos++]; touch_card = h <= '9' ? h - '0' : h - 'a' + 10; return KEY_TOUCH; }
	default: return 0;
	}
}
u32 input_keys_down(void) { return next_keys(); }
u32 input_keys_held(void) { return held_keys; }
static void pc_layout(const pc_view *v, int i, float *x, float *y, float *w, float *h, float *tilt);
void hidTouchRead(touchPosition *tp)
{
	float x, y, w, h, t;
	pc_layout(board_view, touch_card == -2 ? board_view->sel : touch_card, &x, &y, &w, &h, &t);
	tp->px = (u16)lroundf(x);
	tp->py = (u16)lroundf(y);
}
u32 ui_moved(u32 k) { return swap_real ? real_moved(k) : k & ~KEY_A; }
u32 ui_bar_input(const ui_button_t *b, int n, u32 k) { (void)b; (void)n; return k; }
static bool touch_backups;
static u32 states_bar_touch(const ui_button_t *bar, int n, bool backup, bool empty, int rows, int *sel, u32 k)
{
	(void)empty;
	if (!touch_backups || !backup || !(k & KEY_TOUCH) || touch_card < 0 || touch_card >= rows)
		return ui_bar_input(bar, n, k);
	if (*sel == touch_card)
		return (k & ~KEY_TOUCH) | KEY_A;
	*sel = touch_card;
	return k & ~KEY_TOUCH;
}
u32 ui_swap_keys(u32 k, u32 plays) { return swap_real ? real_swap_keys(k, plays) : k; }
u32 ui_motion_clock(void)
{
	static u32 fast_clock;
	return swap_real ? motion_now() : (fast_clock += 400);
}
u32 ui_list_input(const flist_t *fl, int n, int *sel, u32 k, bool w)
{
	(void)fl; (void)w;
	if (!n) return k & ~KEY_A;
	if ((k & KEY_DOWN) && *sel + 1 < n) (*sel)++;
	if ((k & KEY_UP) && *sel > 0) (*sel)--;
	return k;
}
u32 ui_card_input_ends(const flist_t *fl, int n, int *sel, u32 k) { return ui_list_input(fl, n, sel, k, false); }
u32 ui_card_input_from(const flist_t *fl, int n, int first, int *sel, u32 k) { return ui_list_input(fl, n, sel, *sel <= first ? k & ~KEY_UP : k, false); }
u32 ui_list_input_wrap(const flist_t *fl, int n, int *sel, u32 k, bool h) { return ui_list_input(fl, n, sel, k, h); }
void flist_update(flist_t *fl, int sel, int n, int rows) { (void)fl; (void)sel; (void)n; (void)rows; }
void ui_card_update(flist_t *fl, int sel, int n) { (void)fl; (void)sel; (void)n; }
void ui_pause_frame(void) {}
void ui_begin(void) {}
void sfx_play(int s) { (void)s; }
void sfx_now(int s) { (void)s; }
void sfx_cancel(void) {}
void sfx_card_closes(void) {}
static unsigned ok_asked;
void ui_confirm_ok(const char *t, const char *b, bool keep) { (void)t; (void)b; (void)keep; ok_asked++; dialog_closes(); }
static bool confirm_answer;
static unsigned confirm_asked;
bool ui_confirm_action(const char *t, const char *b, const char *a, bool k) { (void)t; (void)b; (void)a; (void)k; confirm_asked++; dialog_closes(); return app_closing ? false : confirm_answer; }
bool ui_confirm_destructive_action(const char *t, const char *b, const char *a, bool k) { return ui_confirm_action(t, b, a, k); }
bool video_snapshot(u16 *px, int w, int h) { memset(px, 0x33, (size_t)w * (size_t)h * 2); return true; }
void video_gpu_idle(void) { gpu_after_close += app_closing; }
bool C3D_TexInit(C3D_Tex *tex, u16 w, u16 h, int fmt) { gpu_after_close += app_closing; (void)fmt; tex->size = (u32)w * (u32)h * 2; tex->data = calloc(1, tex->size); return tex->data != NULL; }
void C3D_TexFlush(C3D_Tex *tex) { (void)tex; gpu_after_close += app_closing; }
void C3D_TexSetFilter(C3D_Tex *tex, int mag, int min) { (void)tex; (void)mag; (void)min; }
void C3D_TexDelete(C3D_Tex *tex) { free(tex->data); tex->data = NULL; tex->size = 0; }
/* One memory card group with one copy in the history (when cards_group is set). */
static char cards_group[600];
bool cards_backup_group(int card, char *group, size_t gl, char *ext, size_t el, const char **label)
{
	if (card || !cards_group[0]) return false;
	snprintf(group, gl, "%s", cards_group);
	snprintf(ext, el, ".mcd");
	*label = "Memory card 1";
	return true;
}
#define CARDS_COLD
#include "ps1-card-list.inc"
static bool card_unreadable;
int cards_copy_saves(card_copy_t *copy) { return copy->saves = card_unreadable && copy->e.kind == HIST_CARD_SESSION ? -1 : 3; }
int cards_saves_now(int card) { (void)card; return 0; }
bool breadbox_import_busy(void) { return false; }
void bb_continue_present_top(const char *t, C3D_Tex *tex, float w, float h, u32 s) { (void)t; (void)tex; (void)w; (void)h; (void)s; }
void bb_continue_present_card(const char *t, C3D_Tex *tex, float w, float h, u32 s, const char *sys, bool older, const char *note) { (void)t; (void)tex; (void)w; (void)h; (void)s; (void)sys; (void)older; (void)note; }
const ui_button_t bb_continue_bar[4] = {0};
int bb_continue_input(u32 k, bool older) { (void)k; (void)older; return 0; }
static const char *last_notice;
void pc_card_clear(pc_card *c) { memset(c, 0, sizeof(*c)); }
void pc_open(pc_view *v, bool saving, bool cont, const char *title, const char *stamp)
{
	memset(v, 0, sizeof(*v)); v->saving = saving; v->has_continue = cont; v->game = title; v->stamp = stamp;
	board_view = v;
}
void pc_close(pc_view *v) { (void)v; }
void pc_notice(pc_view *v, const char *text) { v->notice = text; v->notice_t = 2.5f; last_notice = text; }
void pc_animate(pc_view *v, int anim, int card) { v->anim = anim; v->anim_card = card; }
bool pc_animating(const pc_view *v) { return v->anim != PC_ANIM_NONE; }
void pc_tick(pc_view *v, float dt) { (void)dt; v->anim = PC_ANIM_NONE; }
#include "postcards-controller.inc"   /* production pc_layout, pc_hit, selectable, neighbour, pc_input */

#define PS1_STATE_SIZE 0x440000u
static bool ps1_head_ok(const void *h) { return !strncmp(h, "STv4 PCSX", 9); }
static bool delete_format_main_only;
safe_format_t emu_state_format(void)
{
 if (delete_format_main_only) assert(pace_on_main());
 return (safe_format_t){ PS1_STATE_SIZE, 32, ps1_head_ok };
}
safe_format_t emu_prepare_state_load(void) { return emu_state_format(); }

#define FRAMES 64
static unsigned frame_count;
static struct { int sel, page; bool replace, toss, used_sel; u32 phase_before, phase_after; } seen[FRAMES];
static unsigned f0_opendir, f0_stat, f0_fopen;
static u16 seen_slot_px[12], seen_ring0_px;
static void draw_tex(C3D_Tex *t, float x, float y, float w, float h, float z) { (void)t; (void)x; (void)y; (void)w; (void)h; (void)z; }
static void draw_preview(C3D_Tex *t, int sel, const char *e, const char *l) { (void)t; (void)sel; (void)e; (void)l; }
static void draw_top(void *ud);
static void draw_bottom(void *ud) { (void)ud; }
static void resume_top(void *ud) { (void)ud; }
static void resume_bottom(void *ud) { (void)ud; }
void video_present_vsync(bool keep, void (*top)(void *), void (*bot)(void *), void *ud)
{
	(void)keep; (void)bot;
	u32 before = 0, after = 0;
	if (swap_real) {   /* as platform/3ds/video.c: every present samples the hand-over */
		u32 st = __atomic_load_n(&ui_resume_pending, __ATOMIC_ACQUIRE);
		before = st >> 24;
		if (st) (void)real_resume_sample(st);
		after = __atomic_load_n(&ui_resume_pending, __ATOMIC_ACQUIRE) >> 24;
	}
	unsigned f = frame_count;
	if (top) top(ud);
	if (f < FRAMES) { seen[f].phase_before = before; seen[f].phase_after = after; }
	pace_frame_end();
}

#include "ps1-savestates-real.inc"
#include "../menu_overlay/board_host.inc"
static void dialog_closes(void) { if (close_in_dialog) { app_closing = true; frames_at_close = frame_count; } }

static void (*on_present)(unsigned f);
static bool saw_deleting_held, saw_deleting_any, deleting_moved, deleting_page_changed, deleting_bar_nonzero;
static int deleting_sel_first;
static void draw_top(void *ud)
{
	browser_t *b = ud;
	if (frame_count == 0) { f0_opendir = io.opendir_calls; f0_stat = io.stat_calls; f0_fopen = io.fopen_calls; }
	bool is_del = slot_view.notice && !strcmp(slot_view.notice, "Deleting...");
	if (is_del) {
		saw_deleting_held |= pace_held();
		if (!saw_deleting_any) deleting_sel_first = b->sel;
		else if (b->sel != deleting_sel_first) deleting_moved = true;
		if (b->page != STATES_PAGE_SLOTS) deleting_page_changed = true;
		if (slot_view.nbar != 0) deleting_bar_nonzero = true;
		saw_deleting_any = true;
	}
	if (frame_count < FRAMES)
		seen[frame_count] = (typeof(seen[0])){ b->sel, b->page, b->confirm && !b->confirm_delete, b->confirm && b->confirm_delete, b->slot[b->sel].used };
	for (int i = 0; i < SLOTS; i++)
		if (b->slot[i].tex_ok && b->slot[i].tex.data) seen_slot_px[i] = ((const u16 *)b->slot[i].tex.data)[0];
	if (b->ring_n > 0 && b->slot[PC_CONTINUE].tex_ok && b->slot[PC_CONTINUE].tex.data) seen_ring0_px = ((const u16 *)b->slot[PC_CONTINUE].tex.data)[0];
	if (on_present) on_present(frame_count);
	frame_count++;
}

static void write_file(const char *path, const void *data, size_t n)
{
	FILE *f = __real_fopen(path, "wb");
	assert(f && fwrite(data, 1, n, f) == n && !fclose(f));
}
static void write_state(const char *path, u8 tag)
{
	u8 buf[64] = {0};
	memcpy(buf, "STv4 PCSX v5.0", 14);
	buf[32] = tag;
	write_file(path, buf, sizeof(buf));
}
static void write_thm(const char *path, u16 color, u32 saved_at)
{
	u8 *file = malloc(THM_SIZE);
	assert(file);
	thm_hdr_t h = { THM_MAGIC, TW, TH, saved_at };
	memcpy(file, &h, sizeof(h));
	u16 *px = (u16 *)(file + sizeof(h));
	for (int i = 0; i < TW * TH; i++) px[i] = color;
	write_file(path, file, THM_SIZE);
	free(file);
}
static char dir[4096];
static void seed(const char *game, int slot, u8 tag, u16 color, u32 at)
{
	char p[4400], t[4400];
	snprintf(p, sizeof(p), "%s/%s.st%d", dir, game, slot);
	snprintf(t, sizeof(t), "%s.thm", p);
	write_state(p, tag);
	write_thm(t, color, at);
}
static int run_board(bool saving, const char *prefix, int *slot, int sel, const char *keys, states_pick_t *pick)
{
	*slot = sel;
	swap_reset();
	frame_count = 0; memset(seen, 0, sizeof(seen)); last_notice = NULL;
	script = keys; script_pos = 0;
	return states_run(saving, prefix, "Game", slot, pick);
}
static const char *appear_game; static int appear_slot; static unsigned appear_frame;
static void move_slot(const char *game, int slot, bool aside)
{
	static const char *const ext[] = { "", ".thm" };
	char a[4400], b[4400];
	for (unsigned i = 0; i < 2; i++) {
		snprintf(a, sizeof(a), "%s/%s.st%d%s", dir, game, slot, ext[i]);
		snprintf(b, sizeof(b), "%s/aside/%s.st%d%s", dir, game, slot, ext[i]);
		assert(aside ? !rename(a, b) : !rename(b, a));
	}
}
static void appear_after_frame0(unsigned f) { if (f == appear_frame) move_slot(appear_game, appear_slot, false); }

/* The selection moved at most once, ends on want, and never left it after reaching it. */
static void check_settled(int want, const char *what)
{
	unsigned moves = 0;
	for (unsigned f = 1; f < frame_count && f < FRAMES; f++) moves += seen[f].sel != seen[f - 1].sel;
	int last = seen[(frame_count < FRAMES ? frame_count : FRAMES) - 1].sel;
	if (moves > 1 || last != want) { fprintf(stderr, "FAIL newest, %s: ended on %d (want %d), %u moves\n", what, last, want, moves); assert(0); }
}
static unsigned newest_game;
static const char *newest_eio;   /* this slot's name answers EIO in the next case: used, no date */
/* dates[i] 0: no date (no picture file, and the state file's own time is 0) */
static void newest_case(const char *what, int n, const int *slots, const u32 *dates, int open, bool saving, const char *keys, int want)
{
	char game[16], prefix[4200], p[4400];
	snprintf(game, sizeof(game), "n%u", newest_game++);
	snprintf(prefix, sizeof(prefix), "%s/%s", dir, game);
	for (int i = 0; i < n; i++) {
		if (dates[i]) seed(game, slots[i], (u8)(0x60 + i), 0x6666, dates[i]);
		else {
			snprintf(p, sizeof(p), "%s.st%d", prefix, slots[i]); write_state(p, (u8)(0x60 + i));
			struct utimbuf zero = {0, 0}; assert(!utime(p, &zero));
		}
	}
	io_reset();
	if (newest_eio) { snprintf(io.fail_stat, sizeof(io.fail_stat), "%s%s", game, newest_eio); newest_eio = NULL; }
	int s; states_pick_t pick = { .page = STATES_PAGE_SLOTS };
	assert(run_board(saving, prefix, &s, open, keys, &pick) == -1);
	check_settled(want, what);
}
/* 9. Loading opens on the newest save (trunk's rule) without a wait: the board opens on its first listed slot
 *    and moves once, silently, when every date is read; any press or touch first keeps it where it is. */
static void newest_cases(void)
{
	static const char idle[] = "................b";
	{ int c[] = {6}; u32 d[] = {1000}; newest_case("1 save", 1, c, d, 0, false, idle, 6); }
	{ int c[] = {2, 5, 9}; u32 d[] = {300, 900, 600}; newest_case("3 saves", 3, c, d, 0, false, idle, 5); }
	{ int c[] = {1, 4, 8}; u32 d[] = {100, 800, 800}; newest_case("equal dates: the first", 3, c, d, 0, false, idle, 4); }
	{ int c[] = {2, 6, 9}; u32 d[] = {0, 0, 50}; newest_case("no date counts as oldest", 3, c, d, 0, false, idle, 9); }
	{ int c[] = {3, 7}; u32 d[] = {0, 0}; newest_case("no dates at all: the first", 2, c, d, 0, false, idle, 3); }
	{ int c[] = {2, 6, 9}; u32 d[] = {0, 40, 50}; newest_eio = ".st2";
	  newest_case("a name that answers EIO is used but has no date", 3, c, d, 0, false, idle, 9); }
	{ int c[11]; u32 d[11]; for (int i = 0; i < 11; i++) { c[i] = i + 1; d[i] = 1000u + (u32)((i * 7) % 11); }
	  newest_case("11 saves, slot 1 free", 11, c, d, 0, false, idle, 4); }
	{ int c[12]; u32 d[12]; for (int i = 0; i < 12; i++) { c[i] = i; d[i] = 2000u + (u32)i; }
	  newest_case("12 saves: the last-used slot holds one (trunk keeps it)", 12, c, d, 0, false, idle, 0);
	  newest_case("12 saves, last used slot 7", 12, c, d, 7, false, idle, 7); }
	{ int c[] = {2, 5, 9}; u32 d[] = {300, 900, 600}; newest_case("the last-used slot holds one", 3, c, d, 2, false, idle, 2); }
	{ int c[] = {2, 5, 9}; u32 d[] = {300, 900, 600}; newest_case("a press on frame 0 cancels the move", 3, c, d, 0, false, "y...............b", 2); }
	{ int c[] = {2, 5, 9}; u32 d[] = {300, 900, 600}; newest_case("a press before the dates are read cancels it", 3, c, d, 0, false, ".y..............b", 2); }
	{ int c[] = {2, 5, 9}; u32 d[] = {300, 900, 600}; newest_case("a move press cancels it", 3, c, d, 0, false, ".r..............b", 3); }
	{ int c[] = {2, 5, 9}; u32 d[] = {300, 900, 600}; newest_case("a tab switch cancels it", 3, c, d, 0, false, ".R.L............b", 2); }
	{ int c[] = {2, 5, 9}; u32 d[] = {300, 900, 600}; newest_case("Save never moves", 3, c, d, 0, true, idle, 0); }
}


/* a. The real screen hand-over. */
static u8 read_tag(const char *game, int slot)
{
	char p[4400]; u8 buf[64] = {0};
	snprintf(p, sizeof(p), "%s/%s.st%d", dir, game, slot);
	FILE *f = __real_fopen(p, "rb");
	assert(f && __real_fread(buf, 1, sizeof(buf), f) == sizeof(buf) && !fclose(f));
	return buf[32];
}
static void remove_slot(const char *game, int slot)
{
	char p[4400];
	snprintf(p, sizeof(p), "%s/%s.st%d", dir, game, slot); unlink(p);
	snprintf(p, sizeof(p), "%s/%s.st%d.thm", dir, game, slot); unlink(p);
}
static const char *cb_game, *cb_fail_stat;
static int cb_slot;
static u8 cb_tag;
static unsigned cb_frame;
static void cb_seed_on_frame(unsigned f) { if (f == cb_frame) seed(cb_game, cb_slot, cb_tag, 0x7777, 5000); }
static void cb_eio_on_frame(unsigned f) { if (f == cb_frame) snprintf(io.fail_stat, sizeof(io.fail_stat), "%s", cb_fail_stat); }
static bool seen_any(bool replace, bool toss)
{
	for (unsigned f = 0; f < frame_count && f < FRAMES; f++) if ((replace && seen[f].replace) || (toss && seen[f].toss)) return true;
	return false;
}
static void swap_probes(void)
{
	char prefix[4200];
	snprintf(prefix, sizeof(prefix), "%s/game", dir);
	int slot; states_pick_t pick = { .page = STATES_PAGE_SLOTS };
	swap_real = true;

	/* A repeat before the Replace wait expires cannot even start the fade. */
	io_reset();
	seed("game", 0, 0xA0, 0x8888, 6000);
	assert(run_board(true, prefix, &slot, 0, "a.a.....................bb", &pick) == -1);
	assert(seen_any(true, false) && read_tag("game", 0) == 0xA0);
	for (unsigned f = 0; f < frame_count && f < FRAMES; f++) assert(!seen[f].phase_before);
	remove_slot("game", 0);

	/* A. Save on a free slot; the file appears during the dim (frame 3): the read when the press is let through asks. */
	io_reset();
	cb_game = "game"; cb_slot = 0; cb_tag = 0xA1; cb_frame = 3; on_present = cb_seed_on_frame;
	int r = run_board(true, prefix, &slot, 0, "a.........................bb", &pick);
	on_present = NULL;
	assert(r == -1 && read_tag("game", 0) == 0xA1);
	bool saw_out = false, saw_in = false, saw_settled = false;
	for (unsigned f = 0; f < frame_count && f < FRAMES; f++) {
		saw_out |= seen[f].phase_before == UI_MOTION_PHASE_OUT;
		saw_in |= seen[f].phase_after == UI_MOTION_PHASE_IN;
		saw_settled |= saw_in && seen[f].phase_after == 0;
	}
	assert(saw_out && seen_any(true, false) && saw_in && saw_settled);
	remove_slot("game", 0);

	/* B. Save on a free slot; its .bak name starts answering EIO during the dim: asks. */
	io_reset();
	cb_frame = 3; cb_fail_stat = "game.st0.bak"; on_present = cb_eio_on_frame;
	r = run_board(true, prefix, &slot, 0, "a.........................bb", &pick);
	on_present = NULL; io_reset();
	assert(r == -1 && seen_any(true, false));

	/* C. The file appears during the dim and A or X comes on frames 7..9 (9 is the frame the dim ends): asks. */
	for (int mash_x = 0; mash_x < 2; mash_x++)
		for (int k = 7; k <= 9; k++) {
			io_reset();
			cb_game = "game"; cb_slot = 0; cb_tag = 0xC1; cb_frame = 3; on_present = cb_seed_on_frame;
			char s[40];
			memset(s, '.', 28); s[0] = 'a'; s[k] = mash_x ? 'x' : 'a'; s[28] = 'b'; s[29] = 'b'; s[30] = 0;
			r = run_board(true, prefix, &slot, 0, s, &pick);
			on_present = NULL;
			assert(r == -1 && read_tag("game", 0) == 0xC1 && seen_any(true, true));
			remove_slot("game", 0);
		}

	/* D. A move or a tap on another slot during the dim calls the Save off. */
	io_reset();
	assert(run_board(true, prefix, &slot, 0, "a...r...............b", &pick) == -1 && slot == 1);
	assert(run_board(true, prefix, &slot, 0, "a...T1..............b", &pick) == -1 && slot == 1);

	/* E. A pressed while the board comes back (buffered), then a move onto slot 1, which the listing leaves out
	 *    but holds a save: the the buffered A meets the Replace question of slot 0 and is held back by its wait; an A after the move meets slot 1's read and asks. */
	io_reset();
	seed("game", 1, 0xE1, 0x8888, 6000);
	snprintf(io.hide, sizeof(io.hide), "game.st1");
	cb_game = "game"; cb_slot = 0; cb_tag = 0xE0; cb_frame = 3; on_present = cb_seed_on_frame;
	r = run_board(true, prefix, &slot, 0, "a..........ar......a....................bb", &pick);
	on_present = NULL; io_reset();
	assert(r == -1 && slot == 1 && read_tag("game", 1) == 0xE1);
	bool slot1_asked = false;
	for (unsigned f = 0; f < frame_count && f < FRAMES; f++) slot1_asked |= seen[f].sel == 1 && seen[f].replace;
	assert(slot1_asked);
	remove_slot("game", 0); remove_slot("game", 1);

	/* F. Only a .bak or .tmp name answers EIO, no file: Save asks, X asks, Load shows. */
	static const char *const sibs[] = { "game.st3.bak", "game.st3.tmp" };
	static const char *const seqs[] = { "a...bb", "t...bb", "x...bb" };
	for (int si = 0; si < 2; si++)
		for (int saving = 1; saving >= 0; saving--)
			for (int pi = 0; pi < 3; pi++) {
				io_reset();
				snprintf(io.fail_stat, sizeof(io.fail_stat), "%s", sibs[si]);
				r = run_board(saving, prefix, &slot, 3, seqs[pi], &pick);
				io_reset();
				bool used = false;
				for (unsigned f = 0; f < frame_count && f < FRAMES; f++) used |= seen[f].used_sel;
				assert(r == -1 && used);
				if (saving && pi < 2) assert(seen_any(true, false));
				if (pi == 2) assert(seen_any(false, true));
			}

	/* G. Delete a slot (the second X comes after the Toss question's wait), its file comes back, then Save on it: the read by name asks. */
	io_reset();
	seed("game", 4, 0x44, 0x4444, 7000);
	/* The second X waits 560 ms from the first drawn question. The file comes back three frames after it. */
	enum { WAIT = 38 };
	cb_game = "game"; cb_slot = 4; cb_tag = 0x49; cb_frame = 3 + WAIT; on_present = cb_seed_on_frame;
	r = run_board(true, prefix, &slot, 4, "x......................................x...a....................bb", &pick);
	on_present = NULL;
	assert(r == -1 && read_tag("game", 4) == 0x49);
	bool cleared = false, reasked = false;
	for (unsigned f = 0; f < frame_count && f < FRAMES; f++) {
		cleared |= f >= 2 + WAIT && f <= 4 + WAIT && !seen[f].used_sel;
		reasked |= f >= 5 + WAIT && seen[f].replace;
	}
	assert(cleared && reasked);
	remove_slot("game", 4);
	swap_real = false;
}


/* Keep the first slot reader inside fread through another presented frame. */
static const int budget_slots[] = {1, 3, 5, 7, 9, 11};
static bool budget_filled, budget_live_frame;
static void watch_budget(unsigned f)
{
	(void)f;
	if (pace_held()) {
		assert(!seen_slot_px[budget_slots[0]]);
		budget_live_frame = true;
		pace_release(false);
	}
	for (unsigned i = 0; i < sizeof(budget_slots) / sizeof(*budget_slots); i++)
		if (!seen_slot_px[budget_slots[i]]) return;
	budget_filled = true;
	script = "b"; script_pos = 0;
}
static void budget_ps1(void)
{
	char prefix[4200];
	snprintf(prefix, sizeof(prefix), "%s/slow", dir);
	for (int i = 0; i < 6; i++) seed("slow", budget_slots[i], (u8)(0x70 + i), (u16)(0x7100 + i), 1000 + i);
	static char keys[64];
	memset(keys, '.', sizeof(keys) - 2); keys[sizeof(keys) - 2] = 'b';
	memset(seen_slot_px, 0, sizeof(seen_slot_px));
	budget_filled = budget_live_frame = false; on_present = watch_budget;
	pace_count_begin("slow.st");
	pace_gate("slow.st1.thm");
	int s; states_pick_t pick = { .page = STATES_PAGE_SLOTS };
	assert(run_board(false, prefix, &s, 1, keys, &pick) == -1);
	pace_normal(); on_present = NULL;
	assert(budget_filled && budget_live_frame && !pace_overlaps);
	assert(!pace_main_lookups && pace_worker_lookups > 0 && pace_worker_lookups <= 90);
	pace_count_begin(NULL); pace_gate(NULL);
}

/* c. A direction held into its repeat across a board reopen: the one move to the newest is off. */
static void held_ps1(void)
{
	char prefix[4200];
	snprintf(prefix, sizeof(prefix), "%s/held", dir);
	int slots[] = {1, 6, 9}; u32 dates[] = {300, 600, 900};   /* slot 9 is the newest */
	for (int i = 0; i < 3; i++) seed("held", slots[i], (u8)(0x80 + i), 0x8888, dates[i]);
	int s; states_pick_t pick = { .page = STATES_PAGE_SLOTS };
	assert(run_board(false, prefix, &s, 0, "H..............................b", &pick) == -1);
	assert(run_board(false, prefix, &s, 0, ".......h...................b", &pick) == -1);
	int highest = 0;
	bool moved = false;
	for (unsigned f = 0; f < frame_count && f < FRAMES; f++) { if (seen[f].sel > highest) highest = seen[f].sel; moved |= seen[f].sel != seen[0].sel; }
	held_keys = 0;
	if (highest >= 9) { fprintf(stderr, "FAIL held: the board jumped to slot %d\n", highest); assert(0); }
	assert(moved);   /* the held repeat did move the selection: the test did not pass by losing input */
}


/* d. Home, sleep, exit, closing and game quit while a slot is being read (the reader held inside slot 5's
 *    picture read): the save barrier and the system's suspend work, registered before the board, find no read
 *    in flight. */
static void suspend_ps1(void)
{
	char prefix[4200];
	snprintf(prefix, sizeof(prefix), "%s/susp", dir);
	seed("susp", 2, 0x92, 0x9292, 100); seed("susp", 5, 0x95, 0x9595, 200);
	static const APT_HookType events[] = { APTHOOK_ONSUSPEND, APTHOOK_ONSLEEP, APTHOOK_ONEXIT };
	static const char *const names[] = { "Home", "sleep", "exit", "closing", "quit" };
	for (int e = 0; e < 5; e++) {

		pace_gate("susp.st5.thm");
		unsigned runs = pace_barrier_runs;
		if (e < 3) pace_apt_when_held = events[e];
		quit_when_held = e == 4;
		gate_frames = 0;
		int s; states_pick_t pick = { .page = STATES_PAGE_SLOTS };
		assert(run_board(false, prefix, &s, 2, e < 3 ? "..G.........b" : e == 4 ? "..G...b" : "..Gb", &pick) == -1);
		pace_apt_when_held = -1;
		quit_when_held = false;
		pace_normal();
		if (e < 3) assert(pace_barrier_runs > runs);
		if (pace_overlaps) { fprintf(stderr, "FAIL suspend: %s ran while a slot was being read\n", names[e]); assert(0); }
	}
	pace_gate(NULL);
}

/* e. A save changed in its slot after the board showed it: the press acts on what is there now. */
static char fresh_prefix[4200];
static unsigned fresh_frame;
static u8 fresh_tag; static u16 fresh_color; static u32 fresh_at;
static void fresh_write(u8 tag, u16 color, u32 at)
{
	char p[4400], t[4400];
	snprintf(p, sizeof(p), "%s.st2", fresh_prefix); snprintf(t, sizeof(t), "%s.thm", p);
	write_state(p, tag); write_thm(t, color, at);
}
static void fresh_swap(unsigned f) { if (f == fresh_frame) fresh_write(fresh_tag, fresh_color, fresh_at); }
static bool fresh_case(const char *what, bool saving, const char *keys, unsigned swap_at)
{
	fresh_write(0x33, 0x3333, 2000);   /* what the board will show */
	fresh_tag = 0x22; fresh_color = 0x2222; fresh_at = 1000; fresh_frame = swap_at;
	on_present = fresh_swap;
	int s; states_pick_t pick = { .page = STATES_PAGE_SLOTS };
	int r = run_board(saving, fresh_prefix, &s, 2, keys, &pick);
	on_present = NULL;
	char p[4400]; snprintf(p, sizeof(p), "%s.st2", fresh_prefix);
	bool acted = r != -1 || access(p, F_OK) != 0;
	if (acted) fprintf(stderr, "FAIL fresh: %s acted on a slot that had changed\n", what);
	return acted;
}
static void fresh_unlink(void)
{
	char p[4400], t[4400];
	snprintf(p, sizeof(p), "%s.st2", fresh_prefix); snprintf(t, sizeof(t), "%s.thm", p);
	unlink(p); unlink(t);
}
static unsigned press_io_frame, press_stat_before, press_fopen_before, press_stat_after, press_fopen_after;
static void watch_press_io(unsigned f)
{
	if (f == press_io_frame - 1) { press_stat_before = io.stat_calls; press_fopen_before = io.fopen_calls; }
	if (f == press_io_frame) { press_stat_after = io.stat_calls; press_fopen_after = io.fopen_calls; }
}
static void fresh_write_same_mtime(u8 tag, u16 color, u32 at)
{
	char p[4400], t[4400];
	snprintf(p, sizeof(p), "%s.st2", fresh_prefix); snprintf(t, sizeof(t), "%s.thm", p);
	write_state(p, tag); write_thm(t, color, at);
	struct utimbuf ut = { (time_t)at, (time_t)at };
	assert(!utime(p, &ut) && !utime(t, &ut));
}
static void fresh_swap_same(unsigned f) { if (f == fresh_frame) fresh_write_same_mtime(fresh_tag, fresh_color, fresh_at); }
static bool fresh_same_case(const char *what, bool saving, const char *keys, unsigned swap_at)
{
	fresh_write_same_mtime(0x55, 0x5555, 2000);
	fresh_tag = 0x44; fresh_color = 0x5555; fresh_at = 2000; fresh_frame = swap_at;
	on_present = fresh_swap_same;
	int s; states_pick_t pick = { .page = STATES_PAGE_SLOTS };
	int r = run_board(saving, fresh_prefix, &s, 2, keys, &pick);
	on_present = NULL;
	char p[4400]; snprintf(p, sizeof(p), "%s.st2", fresh_prefix);
	bool acted = r != -1 || access(p, F_OK) != 0 || read_tag("fresh", 2) != 0x44;
	if (acted) fprintf(stderr, "FAIL fresh: %s acted on same-meta swapped slot\n", what);
	return acted;
}
static void write_sealed_ps1_state(const char *path, u8 tag, u32 saved_at, u32 id_val)
{
	u8 *buf = calloc(1, PS1_STATE_SIZE);
	assert(buf);
	memcpy(buf, "STv4 PCSX v5.0", 14);
	buf[64] = tag;
	state_trailer_t tr; memset(&tr, 0, sizeof(tr));
	memcpy(tr.magic, "PSX3Dsv1", 8); tr.version = 1; tr.data_len = 1024; tr.saved = saved_at; tr.id = id_val;
	memcpy(buf + PS1_STATE_SIZE - sizeof(tr), &tr, sizeof(tr));
	assert(state_seal(buf, PS1_STATE_SIZE));
	write_file(path, buf, PS1_STATE_SIZE);
	free(buf);
	struct utimbuf ut = { (time_t)saved_at, (time_t)saved_at };
	assert(!utime(path, &ut));
}
static char sealed_p1[4400], sealed_p2[4400], sealed_cur[4400];
static void copy_raw_file(const char *from, const char *to, u32 mtime)
{
	FILE *a = __real_fopen(from, "rb"), *b = __real_fopen(to, "wb");
	assert(a && b);
	u8 buf[65536]; size_t n;
	while ((n = __real_fread(buf, 1, sizeof(buf), a)) > 0) assert(fwrite(buf, 1, n, b) == n);
	fclose(a); assert(!fclose(b));
	struct utimbuf ut = { (time_t)mtime, (time_t)mtime };
	assert(!utime(to, &ut));
}
static void fresh_swap_sealed(unsigned f) { if (f == fresh_frame) copy_raw_file(sealed_p2, sealed_cur, 2000); }
static bool fresh_sealed_case(const char *what, bool saving, const char *keys, unsigned swap_at)
{
	copy_raw_file(sealed_p1, sealed_cur, 2000);
	char t[4400]; snprintf(t, sizeof(t), "%s.thm", sealed_cur);
	write_thm(t, 0x5555, 2000);
	fresh_frame = swap_at; on_present = fresh_swap_sealed;
	int s; states_pick_t pick = { .page = STATES_PAGE_SLOTS };
	int r = run_board(saving, fresh_prefix, &s, 2, keys, &pick);
	on_present = NULL;
	bool acted = r != -1 || access(sealed_cur, F_OK) != 0;
	if (acted) fprintf(stderr, "FAIL fresh: %s acted on same-meta sealed slot\n", what);
	return acted;
}
static unsigned ps1_mid_writes, ps1_inflight_stats;
static void ps1_mid_swap(const char *p, const char *m)
{
	(void)p;
	if (strchr(m, 'w') || strchr(m, '+')) { copy_raw_file(sealed_p2, sealed_cur, 2000); ps1_mid_writes++; }
	else fopen_hook = ps1_mid_swap;
}
static void ps1_mid_arm(unsigned f) { if (f == 6) fopen_hook = ps1_mid_swap; }
static bool ps1_saw_write;
static void ps1_mid_swap_after_compare(const char *p, const char *m)
{
	if (strchr(m, 'w') || strchr(m, '+')) { if (strstr(p, ".toss")) ps1_saw_write = true; post_fopen_hook = ps1_mid_swap_after_compare; return; }
	size_t n = strlen(sealed_cur);
	if (ps1_saw_write && !strncmp(p, sealed_cur, n) && (!p[n] || (strstr(p + n, ".toss-journal/") && !strstr(p + n, "/prepared")))) {
		char tmp[4600]; snprintf(tmp, sizeof(tmp), "%s.ext", sealed_cur);
		copy_raw_file(sealed_p2, tmp, 2000);
		assert(!rename(tmp, sealed_cur));
		ps1_mid_writes++;
		return;
	}
	post_fopen_hook = ps1_mid_swap_after_compare;
}
static void ps1_mid_arm_compare(unsigned f) { if (f == 6) { ps1_saw_write = false; post_fopen_hook = ps1_mid_swap_after_compare; } }
static void ps1_inflight_mark(void) { ps1_inflight_stats = __atomic_load_n(&io.stat_calls, __ATOMIC_RELAXED); }
static void fresh_ps1(void)
{
	snprintf(fresh_prefix, sizeof(fresh_prefix), "%s/fresh", dir);
	bool a1 = fresh_case("Load", false, "......a...b", 4);
	bool a2 = fresh_case("Delete", true, "....x....x...bb", 7);
	bool a3 = fresh_case("Replace", true, "....a....a...bb", 7);
	/* In-flight case: slot disappears while its reader is held in fread; A must re-read and not hand back Load. */
	fresh_write(0x33, 0x3333, 2000);

	pace_gate("fresh.st2.thm");
	gate_frames = 0; on_put = fresh_unlink;
	int s; states_pick_t pick = { .page = STATES_PAGE_SLOTS };
	int r_inf = run_board(false, fresh_prefix, &s, 2, ".GPa...b", &pick);
	on_put = NULL; pace_normal();
	unsigned ov = pace_overlaps;
	pace_gate(NULL);
	bool a4 = r_inf != -1 || ov != 0;
	if (a4) fprintf(stderr, "FAIL fresh: in-flight Load acted on removed slot (r=%d ov=%u)\n", r_inf, ov);
	/* the press after the slot was shown as it is now acts on it */
	fresh_write(0x22, 0x2222, 1000);
	assert(run_board(false, fresh_prefix, &s, 2, "..a", &pick) == STATES_PAGE_SLOTS && s == 2);
	assert(!a1 && !a2 && !a3 && !a4);

	/* Same-metadata swap: legacy/raw state files with identical mtime and thumbnail. */
	bool r1 = fresh_same_case("same-meta raw Load", false, "......a...b", 4);
	bool r2 = fresh_same_case("same-meta raw Delete", true, "....x....x...bb", 7);
	bool r3 = fresh_same_case("same-meta raw Replace", true, "....a....a...bb", 7);
	assert(!r1 && !r2 && !r3);

	/* Same-metadata swap for full-size sealed PS1 states + handoff token checks. */
	snprintf(sealed_cur, sizeof(sealed_cur), "%s.st2", fresh_prefix);
	snprintf(sealed_p1, sizeof(sealed_p1), "%s/sealed1.bin", dir);
	snprintf(sealed_p2, sizeof(sealed_p2), "%s/sealed2.bin", dir);
	write_sealed_ps1_state(sealed_p1, 0x55, 2000, 0x101);
	write_sealed_ps1_state(sealed_p2, 0x44, 2000, 0x101);   /* even same id & saved: payload CRC distinguishes */
	bool e1 = fresh_sealed_case("same-meta sealed Load", false, "......a...b", 4);
	bool e2 = fresh_sealed_case("same-meta sealed Delete", true, "....x....x...bb", 7);
	bool e3 = fresh_sealed_case("same-meta sealed Replace", true, "....a....a...bb", 7);
	assert(!e1 && !e2 && !e3);

	/* Direct handoff checks (emu.c path): token from preview rejects swapped sealed state on load & backup. */
	copy_raw_file(sealed_p1, sealed_cur, 2000);
	char t[4400]; snprintf(t, sizeof(t), "%s.thm", sealed_cur);
	write_thm(t, 0x5555, 2000);
	pick = (states_pick_t){ .page = STATES_PAGE_SLOTS };
	assert(run_board(false, fresh_prefix, &s, 2, "....a", &pick) == STATES_PAGE_SLOTS && pick.token.kind == STATES_TOKEN_SEALED);
	u8 *b1 = malloc(PS1_STATE_SIZE), *b2 = malloc(PS1_STATE_SIZE);
	assert(b1 && b2);
	FILE *f1 = __real_fopen(sealed_p1, "rb"), *f2 = __real_fopen(sealed_p2, "rb");
	assert(f1 && __real_fread(b1, 1, PS1_STATE_SIZE, f1) == PS1_STATE_SIZE && !fclose(f1));
	assert(f2 && __real_fread(b2, 1, PS1_STATE_SIZE, f2) == PS1_STATE_SIZE && !fclose(f2));
	assert(states_token_matches_buf(b1, PS1_STATE_SIZE, SAFE_CURRENT, &pick.token));
	assert(!states_token_matches_buf(b2, PS1_STATE_SIZE, SAFE_CURRENT, &pick.token));
	free(b1); free(b2);
	copy_raw_file(sealed_p2, sealed_cur, 2000);
	hist_entry_t he;
	assert(states_backup_slot_expected(sealed_cur, "fresh", &he, &pick.token) == -2);

	/* Opening Replace? (1st A) or Delete? (1st X) on an already-shown slot does zero SD I/O. */
	copy_raw_file(sealed_p1, sealed_cur, 2000);
	io_reset(); press_io_frame = 4; on_present = watch_press_io;
	assert(run_board(true, fresh_prefix, &s, 2, "....a..bb", &pick) == -1 && seen[4].replace);
	on_present = NULL;
	assert(press_stat_after == press_stat_before && press_fopen_after == press_fopen_before);
	/* F4: normal PS1 fill uses states_list_slots present masks (0 stat() in state_probe; only 1 stat() in thumb_read). */
	assert(__atomic_load_n(&io.stat_calls, __ATOMIC_RELAXED) == 1);
	io_reset(); press_io_frame = 4; on_present = watch_press_io;
	assert(run_board(true, fresh_prefix, &s, 2, "....x..bb", &pick) == -1 && seen[4].toss);
	on_present = NULL;
	assert(press_stat_after == press_stat_before && press_fopen_after == press_fopen_before);

	/* F2 on PS1: save swapped in during Delete's own archive must NOT be unlinked. */
	copy_raw_file(sealed_p1, sealed_cur, 2000);
	ps1_mid_writes = 0; fopen_hook = NULL; on_present = ps1_mid_arm;
	assert(run_board(true, fresh_prefix, &s, 2, "....x....x...bb", &pick) == -1);
	on_present = NULL; fopen_hook = NULL;
	assert(ps1_mid_writes == 1 && access(sealed_cur, F_OK) == 0);
	{
		u8 *a = malloc(PS1_STATE_SIZE), *b = malloc(PS1_STATE_SIZE);
		assert(a && b);
		FILE *fa = __real_fopen(sealed_cur, "rb"), *fb = __real_fopen(sealed_p2, "rb");
		assert(fa && fb && __real_fread(a, 1, PS1_STATE_SIZE, fa) == PS1_STATE_SIZE &&
		       __real_fread(b, 1, PS1_STATE_SIZE, fb) == PS1_STATE_SIZE && !memcmp(a, b, PS1_STATE_SIZE));
		fclose(fa); fclose(fb); free(a); free(b);
	}

	/* F2 rename pin on PS1: swap sealed_p2 into sealed_cur atomically WHILE matches_archived holds the open
	 * handle to sealed_p1. Without rename(name, .toss), unlink(name) deletes sealed_p2 and this fails. */
	copy_raw_file(sealed_p1, sealed_cur, 2000);
	ps1_mid_writes = 0; post_fopen_hook = NULL; on_present = ps1_mid_arm_compare;
	assert(run_board(true, fresh_prefix, &s, 2, "....x....x...bb", &pick) == -1);
	on_present = NULL; post_fopen_hook = NULL;
	assert(ps1_mid_writes == 1 && access(sealed_cur, F_OK) == 0);
	{
		u8 *a = malloc(PS1_STATE_SIZE), *b = malloc(PS1_STATE_SIZE);
		assert(a && b);
		FILE *fa = __real_fopen(sealed_cur, "rb"), *fb = __real_fopen(sealed_p2, "rb");
		assert(fa && fb && __real_fread(a, 1, PS1_STATE_SIZE, fa) == PS1_STATE_SIZE &&
		       __real_fread(b, 1, PS1_STATE_SIZE, fb) == PS1_STATE_SIZE && !memcmp(a, b, PS1_STATE_SIZE));
		fclose(fa); fclose(fb); free(a); free(b);
	}

	/* F3 on PS1: pressing 1st A (Replace?) on a slot currently in flight reuses the read (0 extra stat calls). */
	copy_raw_file(sealed_p1, sealed_cur, 2000);
	write_thm(t, 0x5555, 2000);
	io_reset(); pace_gate("fresh.st2.thm"); gate_frames = 0;
	on_put = ps1_inflight_mark;
	assert(run_board(true, fresh_prefix, &s, 2, ".GPa..bb", &pick) == -1);
	on_put = NULL; pace_normal(); pace_gate(NULL);
	{ bool saw_rep = false; for (unsigned f = 0; f < frame_count && f < FRAMES; f++) saw_rep |= seen[f].replace; assert(saw_rep); }
	assert(__atomic_load_n(&io.stat_calls, __ATOMIC_RELAXED) == ps1_inflight_stats);
	unlink(sealed_p1); unlink(sealed_p2);
}

/* f. Delete on a slot already read while another slot is being read: the board waits for that read before it
 *    touches any file. */
static void delete_during_read_ps1(void)
{
	char prefix[4200], p[4400];
	snprintf(prefix, sizeof(prefix), "%s/toss", dir);
	seed("toss", 2, 0xa2, 0xa2a2, 100); seed("toss", 5, 0xa5, 0xa5a5, 200);

	pace_gate("toss.st5.thm");
	gate_frames = 0;
	int s; states_pick_t pick = { .page = STATES_PAGE_SLOTS };
	assert(run_board(true, prefix, &s, 2, "..Gx..x.W..b", &pick) == -1);
	pace_normal();
	unsigned overlaps = pace_overlaps;
	pace_gate(NULL);
	if (overlaps) { fprintf(stderr, "FAIL delete: the board touched files while a slot was being read\n"); assert(0); }
	snprintf(p, sizeof(p), "%s.st2", prefix);
	assert(access(p, F_OK) != 0);   /* the delete happened */
}

static bool barrier_fired_ps1;
static void assert_toss_settled_ps1(APT_HookType hook)
{
	assert(hook == APTHOOK_ONSLEEP && bb_later_idle());
	barrier_fired_ps1 = true;
}

/* i. Async Delete on PS1: frame budget under slow SD, visible "Deleting..." notice,
 *    safe input hold (D-pad/L/R/A/X/B ignored while in flight), and clean settle on close and suspend. */
static void hold_delete_queue(void *path)
{
 FILE *f = fopen(path, "rb");
 char byte;
 assert(f && fread(&byte, 1, 1, f) == 1 && !fclose(f));
}

static void queued_ps1_delete(void)
{
 char prefix[PATH_LEN], path[PATH_LEN];
 assert(snprintf(prefix, sizeof(prefix), "%s/queued-delete", dir) < (int)sizeof(prefix));
 seed("queued-delete", 2, 0xa2, 0xa2a2, 100);
 slot_path(path, sizeof(path), prefix, 2, false);
 states_token_t token;
 u32 saved;
 assert(state_probe(prefix, 2, &saved, &token, true, 0));
 pace_gate("queued-delete.st2");
 bb_later(BB_JOB_STATE, hold_delete_queue, path);
 pace_wait_held();
 assert(pace_held());
 ps1_delete_job del = {0};
 bool deleting = false;
 delete_format_main_only = true;
 ps1_delete_start(&del, &deleting, prefix, 2, &token);
 prefix[0] = 0;  /* the original buffer belongs to the caller */
 bb_save_settle();
 delete_format_main_only = false;
 assert(deleting && bb_later_done(&del.task) && del.change.result == POSTCARD_KEPT);
 assert(pace_overlaps == 0 && !postcard_present(path));
 pace_gate(NULL);
}

static void async_delete_ps1(void)
{
	char prefix[4200], p[4400];
	snprintf(prefix, sizeof(prefix), "%s/adel", dir);
	seed("adel", 2, 0xb2, 0xb2b2, 100); seed("adel", 3, 0xb3, 0xb3b3, 200); seed("adel", 4, 0xb4, 0xb4b4, 300);
	int s; states_pick_t pick = { .page = STATES_PAGE_SLOTS };

	/* 1. Delete starts its file work off-thread and presents the busy notice before completion. */
	saw_deleting_held = saw_deleting_any = deleting_moved = deleting_page_changed = deleting_bar_nonzero = false;
	states_deleted = (states_deleted_t){0};
	pace_count_begin(".toss");
	pace_gate(".toss");
	gate_frames = 0;
	assert(run_board(false, prefix, &s, 2, "......x..xGUW..b", &pick) == -1);
	pace_normal();
	assert(gate_frames < 20000 && pace_gate_done && !pace_overlaps);
	assert(!pace_main_lookups && pace_worker_lookups > 0);
	pace_count_begin(NULL); pace_gate(NULL);
	assert(saw_deleting_held && saw_deleting_any && !deleting_moved && !deleting_page_changed && !deleting_bar_nonzero);
	snprintf(p, sizeof(p), "%s.st2", prefix);
	assert(access(p, F_OK) != 0 && states_deleted.done && states_deleted.slot == 2);

	/* 2. Safe input hold while Delete is gated in flight: r/l/R/L/a/x/b all ignored until done. */
	saw_deleting_any = deleting_moved = deleting_page_changed = deleting_bar_nonzero = false;

	pace_gate(".toss");
	gate_frames = 0;
	assert(run_board(false, prefix, &s, 3, "....x..xGrlRLaxbUW..b", &pick) == -1);
	pace_normal();
	assert(gate_frames < 20000 && pace_overlaps == 0 && saw_deleting_any && !deleting_moved && !deleting_page_changed && !deleting_bar_nonzero);
	pace_gate(NULL);
	snprintf(p, sizeof(p), "%s.st3", prefix);
	assert(access(p, F_OK) != 0);
	snprintf(p, sizeof(p), "%s.st4", prefix);
	assert(access(p, F_OK) == 0);

	/* 3. Close/exit while Delete is gated in flight: bb_save_settle settles before returning. */
	seed("adel", 2, 0xc2, 0xc2c2, 400);
	states_deleted = (states_deleted_t){0};

	pace_gate(".toss");
	gate_frames = 0; quit_when_held = true;
	assert(run_board(false, prefix, &s, 2, "....x..xG.....", &pick) == -1);
	quit_when_held = false;
	pace_normal();
	snprintf(p, sizeof(p), "%s.st2", prefix);
	assert(gate_frames < 20000 && pace_overlaps == 0 && access(p, F_OK) != 0 && states_deleted.done && states_deleted.slot == 2);
	pace_gate(NULL);

	/* The older system hook observes the worker already drained. */

	pace_gate(".toss-journal/");
	pace_apt_when_held = APTHOOK_ONSLEEP;
	gate_frames = 0; barrier_fired_ps1 = false; pace_on_barrier = assert_toss_settled_ps1;
	assert(run_board(false, prefix, &s, 4, "......x..x.W..b", &pick) == -1);
	pace_on_barrier = NULL;
	pace_apt_when_held = -1;
	pace_normal();
	assert(pace_overlaps == 0);
	pace_gate(NULL);
	snprintf(p, sizeof(p), "%s.st4", prefix);
	assert(barrier_fired_ps1 && access(p, F_OK) != 0);
}

/* g. A direction already held when the board opens: no move to the newest. */
static void held_at_open_ps1(void)
{
	char prefix[4200];
	snprintf(prefix, sizeof(prefix), "%s/heldo", dir);
	int slots[] = {1, 6, 9}; u32 dates[] = {300, 600, 900};
	for (int i = 0; i < 3; i++) seed("heldo", slots[i], (u8)(0x84 + i), 0x8484, dates[i]);
	held_keys = KEY_RIGHT;
	int s; states_pick_t pick = { .page = STATES_PAGE_SLOTS };
	assert(run_board(false, prefix, &s, 0, "......h..........b", &pick) == -1);
	held_keys = 0;
	for (unsigned f = 0; f < frame_count && f < FRAMES; f++)
		if (seen[f].sel >= 9) { fprintf(stderr, "FAIL held at open: the board jumped to slot %d\n", seen[f].sel); assert(0); }
}

/* h. Two states' trailers read at once (a board's reader and the menu, the auto-save writer or the importer):
 *    each read keeps its own trailer. statefile.c is built with its memcpy routed here: the first thread to
 *    copy a trailer waits until the second has copied its own, then both finish; each must still see its own
 *    sound trailer. */
static int trailer_race, trailer_arrived, trailer_finished;
static __thread int trailer_met;
static pthread_mutex_t trailer_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t trailer_cond = PTHREAD_COND_INITIALIZER;
void *pace_memcpy(void *d, const void *src, size_t n)
{
	void *r = memcpy(d, src, n);
	if (__atomic_load_n(&trailer_race, __ATOMIC_ACQUIRE) && n == sizeof(state_trailer_t) && !trailer_met) {
		trailer_met = 1;
		pthread_mutex_lock(&trailer_lock);
		if (++trailer_arrived == 1) {
			while (trailer_arrived < 2 && !trailer_finished)
				pthread_cond_wait(&trailer_cond, &trailer_lock);
			assert(trailer_arrived == 2);
		} else
			pthread_cond_broadcast(&trailer_cond);
		pthread_mutex_unlock(&trailer_lock);
	}
	return r;
}
struct trailer_job { unsigned char *buf; size_t size; unsigned want_len; bool seal, ok; };
static void *trailer_worker(void *arg)
{
	struct trailer_job *j = arg;
	if (j->seal) {
		j->ok = state_seal(j->buf, j->size);
	} else {
		state_trailer_t t; bool crc_ok = false;
		j->ok = state_trailer_read(j->buf, j->size, &crc_ok, &t) && crc_ok && t.data_len == j->want_len;
	}
	pthread_mutex_lock(&trailer_lock);
	assert(trailer_met);
	trailer_finished++;
	pthread_cond_broadcast(&trailer_cond);
	pthread_mutex_unlock(&trailer_lock);
	return NULL;
}
static unsigned char *unsealed_state(size_t size, unsigned data_len, unsigned seed_byte)
{
	unsigned char *b = malloc(size);
	assert(b);
	for (size_t i = 0; i < size; i++) b[i] = (unsigned char)(i * seed_byte + 7);
	state_trailer_t t; memset(&t, 0, sizeof(t));
	memcpy(t.magic, "PSX3Dsv1", 8); t.version = 1; t.data_len = data_len;
	memcpy(b + size - sizeof(t), &t, sizeof(t));
	return b;
}
static unsigned char *sealed_state(size_t size, unsigned data_len, unsigned seed_byte)
{
	unsigned char *b = unsealed_state(size, data_len, seed_byte);
	assert(state_seal(b, size));
	return b;
}
static void trailer_race_ps1(void)
{
	/* Case 1: two concurrent state_trailer_read calls (e.g. reader + delete) rendezvous on the trailer copy. */
	struct trailer_job a = { sealed_state(8192, 3000, 3), 8192, 3000, false, false };
	struct trailer_job b = { sealed_state(8192, 5000, 5), 8192, 5000, false, false };
	trailer_arrived = trailer_finished = 0;
	__atomic_store_n(&trailer_race, 1, __ATOMIC_RELEASE);
	pthread_t ta, tb;
	assert(!pthread_create(&ta, NULL, trailer_worker, &a));
	assert(!pthread_create(&tb, NULL, trailer_worker, &b));
	pthread_join(ta, NULL); pthread_join(tb, NULL);
	__atomic_store_n(&trailer_race, 0, __ATOMIC_RELEASE);
	free(a.buf); free(b.buf);
	if (!a.ok || !b.ok) { fprintf(stderr, "FAIL trailer: one read saw the other's trailer (%d %d)\n", a.ok, b.ok); assert(0); }

	/* Case 2: board reader validating while pause autosave writer runs state_seal. */
	struct trailer_job r = { sealed_state(8192, 3000, 3), 8192, 3000, false, false };
	struct trailer_job s = { unsealed_state(8192, 5000, 5), 8192, 5000, true, false };
	trailer_arrived = trailer_finished = 0;
	__atomic_store_n(&trailer_race, 1, __ATOMIC_RELEASE);
	assert(!pthread_create(&ta, NULL, trailer_worker, &r));
	assert(!pthread_create(&tb, NULL, trailer_worker, &s));
	pthread_join(ta, NULL); pthread_join(tb, NULL);
	__atomic_store_n(&trailer_race, 0, __ATOMIC_RELEASE);
	state_trailer_t t; bool crc_ok = false;
	bool sealed_ok = s.ok && state_trailer_read(s.buf, s.size, &crc_ok, &t) && crc_ok && t.data_len == 5000;
	free(r.buf); free(s.buf);
	if (!r.ok || !sealed_ok) { fprintf(stderr, "FAIL trailer: reader raced autosave state_seal (%d %d)\n", r.ok, sealed_ok); assert(0); }
}

/* 2. The listing says empty, a read by name says used or cannot say. */
static void fault_injection(void)
{
	static const char *const press[] = { ".a...bb", ".t...bb", ".x...bb" };
	char aside[4200];
	snprintf(aside, sizeof(aside), "%s/aside", dir);
	assert(!mkdir(aside, 0700));
	unsigned runs = 0, fails = 0, failed[2][3][3] = {{{0}}}, reread_failed = 0;
	static const char *const fault_name[] = { "left out of the listing", "name answers EIO", "appeared after the listing" };
	static const char *const press_name[] = { "A", "tap", "X" };
	for (int slot = 0; slot < SLOTS; slot++) {
		char game[16], name[64], prefix[4200];
		snprintf(game, sizeof(game), "f%d", slot);
		snprintf(prefix, sizeof(prefix), "%s/%s", dir, game);
		snprintf(name, sizeof(name), "%s.st%d", game, slot);
		seed(game, slot, (u8)(0x40 + slot), 0x4444, 4000);
		for (int fault = 0; fault < 3; fault++)
			for (int saving = 1; saving >= 0; saving--)
				for (int p = 0; p < 3; p++) {
					io_reset(); on_present = NULL;
					if (fault == 0) snprintf(io.hide, sizeof(io.hide), "%s", name);
					if (fault == 1) { move_slot(game, slot, true); snprintf(io.fail_stat, sizeof(io.fail_stat), "%s", name); }
					if (fault == 2) { move_slot(game, slot, true); appear_game = game; appear_slot = slot; appear_frame = 0; on_present = appear_after_frame0; }
					int s; states_pick_t pick = { .page = STATES_PAGE_SLOTS };
					int r = run_board(saving, prefix, &s, slot, press[p], &pick);
					on_present = NULL; io_reset();
					if (fault == 1) move_slot(game, slot, false);
					bool asked = false, toss = false, shown = false;
					for (unsigned f = 0; f < frame_count && f < FRAMES; f++) {
						assert(seen[f].sel == slot);
						asked |= seen[f].replace; toss |= seen[f].toss; shown |= seen[f].used_sel;
					}
					char path[4400]; u8 now[64] = {0};
					snprintf(path, sizeof(path), "%s.st%d", prefix, slot);
					FILE *f = __real_fopen(path, "rb");
					assert(f && __real_fread(now, 1, 64, f) == 64 && !fclose(f));
					bool ok = (!saving || p == 2 || asked) && (p != 2 || toss) && shown
						&& r == -1   /* no save and no load handed back */
						&& now[32] == 0x40 + slot;
					failed[saving][p][fault] += !ok;
					if (!ok && fails++ < 6)
						fprintf(stderr, "FAIL slot %d, %s board, %s, %s: asked %d toss %d shown %d result %d\n", slot,
							saving ? "Save" : "Load", press_name[p], fault_name[fault], asked, toss, shown, r);
					runs++;
				}
		/* Save on an empty slot reads it again at the press, even when it was read empty before (by X here):
		 * the file appears between that read and the Save. */
		for (int p = 0; p < 2; p++) {
			io_reset();
			move_slot(game, slot, true); appear_game = game; appear_slot = slot; appear_frame = 1; on_present = appear_after_frame0;
			int s; states_pick_t pick = { .page = STATES_PAGE_SLOTS };
			int r = run_board(true, prefix, &s, slot, p ? ".x.t...bb" : ".x.a...bb", &pick);
			on_present = NULL;
			bool asked = false;
			for (unsigned f = 3; f < frame_count && f < FRAMES; f++) asked |= seen[f].replace;
			bool ok = asked && !seen[1].toss && r == -1;
			if (!ok && fails++ < 6) fprintf(stderr, "FAIL slot %d, Save board, %s, appeared after an earlier read: asked %d result %d\n",
				slot, press_name[p], asked, r);
			reread_failed += !ok;
			runs++;
		}
	}
	if (reread_failed) fprintf(stderr, "  Save after an earlier read: %u of 24 failed\n", reread_failed);
	if (fails) {
		fprintf(stderr, "%u of %u board runs failed; failed %ss of 12 per board, press and fault:\n", fails, runs, "slot");
		for (int saving = 1; saving >= 0; saving--)
			for (int p = 0; p < 3; p++)
				fprintf(stderr, "  %s %-3s  %2u %2u %2u   (%s / %s / %s)\n", saving ? "Save" : "Load", press_name[p],
					failed[saving][p][0], failed[saving][p][1], failed[saving][p][2], fault_name[0], fault_name[1], fault_name[2]);
	}
	assert(!fails && runs == SLOTS * (3 * 2 * 3 + 2));
}

/* Run only some sections: check_x 2,5 (the default is all). */
static const char *only;
static bool want(int n)
{
	if (!only) return true;
	for (const char *c = only; *c; c++) if (*c == (n < 10 ? '0' + n : 'a' + n - 10)) return true;   /* sections 1-9, a-j */
	return false;
}

/* j. A nested dialog that returns because the app is closing (HOME > Close): the board goes to its cleanup at
 * once: no frame, no picture upload, no GPU wait after the dialog. Both dialogs: Cards "Put this memory card
 * back?" and the failed-delete notice. */
static void close_in_dialogs_ps1(void)
{
	char prefix[4200], p[4400], group[600];
	int s; states_pick_t pick = { .page = STATES_PAGE_SLOTS };
	snprintf(prefix, sizeof(prefix), "%s/closeA", dir);
	seed("closeA", 2, 0xd2, 0xd2d2, 1000); seed("closeA", 3, 0xd3, 0xd3d3, 1100); seed("closeA", 4, 0xd4, 0xd4d4, 1200);

	/* Cards page, A on the card */
	snprintf(group, sizeof(group), "cards-closeA");
	snprintf(cards_group, sizeof(cards_group), "%s", group);
	assert(history_next(group, HIST_CARD_SESSION, ".mcd", 7100, p, sizeof(p)));
	static u8 card[128 * 1024]; memset(card, 0x5b, sizeof(card));
	write_file(p, card, sizeof(card));
	history_added(group, p);
	confirm_answer = false; confirm_asked = 0;
	assert(run_board(false, prefix, &s, 2, "Ra..........", &pick) == -1 && confirm_asked == 1);   /* the fixture reaches the dialog */
	for (int round = 0; round < 2; round++) {
		confirm_asked = 0; gpu_after_close = 0; app_closing = false; close_in_dialog = true;
		assert(run_board(false, prefix, &s, 2, round ? "R.a.........." : "Ra..........", &pick) == -1);
		assert(confirm_asked == 1 && app_closing);
		if (frame_count != frames_at_close || gpu_after_close) {
			fprintf(stderr, "FAIL close in Cards question: %u frames after, %u GPU calls after\n", frame_count - frames_at_close, gpu_after_close);
			assert(0);
		}
		close_in_dialog = false; app_closing = false;
	}
	cards_group[0] = 0;

	/* the failed delete: the history folder of this game is a plain file, so the archive step cannot finish */
	char hist_dir[4400];
	snprintf(hist_dir, sizeof(hist_dir), "%s/history/closeA", dir);
	snprintf(p, sizeof(p), "%s/history", dir); mkdir(p, 0777);
	{ FILE *f = fopen(hist_dir, "w"); assert(f); fputs("x", f); fclose(f); }
	ok_asked = 0;
	assert(run_board(false, prefix, &s, 2, "....x..x..........", &pick) == -1);
	assert(ok_asked == 1);   /* the fixture makes the delete fail */
	snprintf(p, sizeof(p), "%s.st2", prefix);
	assert(access(p, F_OK) == 0);
	ok_asked = 0; gpu_after_close = 0; close_in_dialog = true;
	assert(run_board(false, prefix, &s, 2, "....x..x..........", &pick) == -1);
	assert(ok_asked == 1 && app_closing);
	if (frame_count != frames_at_close || gpu_after_close) {
		fprintf(stderr, "FAIL close in the failed-delete notice: %u frames after, %u GPU calls after\n", frame_count - frames_at_close, gpu_after_close);
		assert(0);
	}
	close_in_dialog = false; app_closing = false;
	assert(!unlink(hist_dir));
}

#include "ps1_strip.inc"

#include "button_pick.h"
int main(int argc, char **argv)
{
	only = argc > 1 ? argv[1] : NULL;
	pace_start();
	/* Both Back and selection must unfreeze the launch clock after reading the key. */
	hist_entry_t point = {0};
	for (unsigned i = 0; i < 2; i++) {
		script = i ? "a" : "b";
		script_pos = 0;
		assert(ps1_pick_older(&point, 1, NULL) == (i ? 0 : -1));
		assert(!loading_paused && picker_pauses == i + 1 && paused_polls == i + 1);
	}
	char hist[4200], prefix[4200], prefixB[4200], p[4400];
	assert(test_mkdtemp(dir, sizeof(dir), "bb-pof-ps1"));
	snprintf(hist, sizeof(hist), "%s/history", dir);
	history_set_root(hist);
	snprintf(prefix, sizeof(prefix), "%s/gameA", dir);
	snprintf(prefixB, sizeof(prefixB), "%s/gameB", dir);
	seed("gameA", 2, 0x22, 0x2222, 1000);
	seed("gameA", 5, 0x55, 0x5555, 9000);
	int slot; states_pick_t pick = { .page = STATES_PAGE_SLOTS };

	if (want(1)) {
	/* 1. First frame: one listing (no ring, no cards), no stat, no open; the selection never moves. */
	io_reset();
	assert(run_board(false, prefix, &slot, 0, ".....b", &pick) == -1);
	assert(f0_opendir == 1 && f0_stat == 0 && f0_fopen == 0);
	assert(seen[0].sel == 2);          /* the first listed slot at once */
	check_settled(5, "first open");    /* then once to the newest (slot 5, 9000 against 1000) */

	}
	if (want(3)) {
	/* 3. Presses on a slot not read yet: A on frame 0 loads the selected slot; a tap on it too. */
	io_reset();
	assert(run_board(false, prefix, &slot, 5, "a", &pick) == STATES_PAGE_SLOTS && slot == 5);
	assert(run_board(false, prefix, &slot, 2, "t", &pick) == STATES_PAGE_SLOTS && slot == 2);
	/* A tap on another slot not read yet moves to it, nothing else; a second tap uses it. */
	assert(run_board(false, prefix, &slot, 2, "T5T5", &pick) == STATES_PAGE_SLOTS && slot == 5 && seen[0].sel == 5);
	/* X asks Delete? and Save asks Replace? on frame 0; B takes them back. */
	assert(run_board(true, prefix, &slot, 5, "x.bb", &pick) == -1 && seen[0].toss && !seen[2].toss);
	assert(run_board(true, prefix, &slot, 2, "a.bb", &pick) == -1 && seen[0].replace);
	/* Save on a slot with nothing there writes at once (the caller saves), after a read by name. */
	io_reset();
	assert(run_board(true, prefix, &slot, 7, "a", &pick) == STATES_PAGE_SLOTS && slot == 7 && io.stat_calls > 0);

	}
	if (want(4)) {
	/* 4. states_slot_used keeps nothing between calls. */
	for (int i = 0; i < SLOTS; i++) { snprintf(p, sizeof(p), "%s.st%d", prefix, i); (void)states_slot_used(p); }
	seed("gameA", 8, 0x88, 0x8888, 1200);
	snprintf(p, sizeof(p), "%s.st8", prefix);
	assert(states_slot_used(p));
	assert(!unlink(p)); snprintf(p, sizeof(p), "%s.st8.thm", prefix); assert(!unlink(p));
	snprintf(p, sizeof(p), "%s.st8", prefix);
	assert(!states_slot_used(p));

	}
	if (want(5)) {
	/* 5. The pause card scan. */
	{
		int used, free_card;
		states_slots_scan(prefixB,&used,&free_card);
  assert(used==1 && free_card==0);
  states_slots_scan(prefix,&used,&free_card);
  assert(used==3 && free_card==0);
  io_reset();
		count_postcards(prefixB, &used, &free_card);   /* nothing saved: one listing, one name asked */
		assert(used == 0 && free_card == 0 && io.opendir_calls == 1 && io.stat_calls <= 3);
		io_reset();
		count_postcards(prefix, &used, &free_card);
		assert(used == 2 && free_card == 0);
		seed("gameA", 0, 0x10, 0x1010, 1500);   /* a write shows at the next scan */
		count_postcards(prefix, &used, &free_card);
		assert(used == 3 && free_card == 1);
		io_reset(); snprintf(io.hide, sizeof(io.hide), "gameA.st0");   /* the listing misses slot 0 */
		count_postcards(prefix, &used, &free_card);
		assert(free_card == 1 && used >= 3);
		snprintf(p, sizeof(p), "%s.st0", prefix); assert(!unlink(p));
		snprintf(p, sizeof(p), "%s.st0.thm", prefix); assert(!unlink(p));
		io_reset(); snprintf(io.fail_stat, sizeof(io.fail_stat), "gameA.st0");   /* slot 0's name answers EIO */
		count_postcards(prefix, &used, &free_card);
		assert(free_card == 1 && used == 3);
		io_reset(); io.fail_opendir = true;   /* no listing: every slot by name */
		count_postcards(prefix, &used, &free_card);
		assert(used == 2 && free_card == 0 && io.stat_calls >= SLOTS);
		io_reset();
		/* names in any letter case */
		char a[4400], b[4400];
		snprintf(a, sizeof(a), "%s.st5", prefix); snprintf(b, sizeof(b), "%s.st5.BAK", prefix);
		assert(!rename(a, b));
		u32 mask; u8 pres[SLOTS];
		assert(states_list_slots(prefix, &mask, pres) && (mask >> 5 & 1) && pres[5] == (1u << SAFE_BACKUP));
		assert(!rename(b, a));
		snprintf(b, sizeof(b), "%s.ST6.Tmp", prefix); write_state(b, 0x66);
		assert(states_list_slots(prefix, &mask, pres) && (mask >> 6 & 1) && pres[6] == (1u << SAFE_TEMP));
		assert(!unlink(b));
	}

	}
	if (want(6)) {
	/* 6. Memory cards: the page's first use restores a real copy while the slots still fill. */
	{
		char path[600], group[600];
		snprintf(group, sizeof(group), "cards-gameA");
		snprintf(cards_group, sizeof(cards_group), "%s", group);
		assert(history_next(group, HIST_CARD_SESSION, ".mcd", 7000, path, sizeof(path)));
		static u8 card[128 * 1024]; memset(card, 0x5a, sizeof(card));
		write_file(path, card, sizeof(card));
		history_added(group, path);
  for(int room=0;room<2;room++){
   room_layout=room;
   fail_card_listing_once=true;
   assert(run_board(false,prefix,&slot,2,"Rab",&pick)==-1);
   assert(!fail_card_listing_once && sheet_result==BACKUP_BACK && strstr(sheet_words,"Unavailable"));
   confirm_answer=true;confirm_asked=0;
   assert(run_board(false,prefix,&slot,2,"Ra",&pick)==STATES_PAGE_CARDS);
   assert(confirm_asked==1 && pick.page==STATES_PAGE_CARDS);
   assert(sheet_result==BACKUP_GAME && !strcmp(pick.entry.path,path));
  }
  room_layout=false;card_unreadable=true;confirm_asked=0;
  assert(run_board(false,prefix,&slot,2,"Rab",&pick)==-1 && !confirm_asked);
  card_unreadable=false;
  confirm_answer = false; cards_group[0] = 0;
		pick = (states_pick_t){ .page = STATES_PAGE_SLOTS };
	}

	}
	if (want(7)) {
	/* 7. A read error is trunk's answer: used, and Save asks first. */
	io_reset(); snprintf(io.fail_stat, sizeof(io.fail_stat), "gameA.st2");
	assert(run_board(true, prefix, &slot, 2, ".a.bb", &pick) == -1 && seen[1].replace);
	io_reset();

	}
	if (want(8)) {
	/* 8. Pictures stay with their slot and page: Auto-saves opened mid-fill, then back to Slots. */
	seed("gameA", 0, 0x10, 0x1111, 2000);
	seed("gameA", 1, 0x11, 0x3333, 3000);
	{
		char rp[512], rtp[540];
		assert(history_next("gameA", HIST_TIMER, ".st0", 5000, rp, sizeof(rp)));
		write_sealed_ps1_state(rp,0x20,5000,1); snprintf(rtp, sizeof(rtp), "%s.thm", rp); write_thm(rtp, 0x9999, 5000);
		history_added("gameA", rp);
	}
	memset(seen_slot_px, 0, sizeof(seen_slot_px)); sheet_pixel = 0;
	io_reset();
	assert(run_board(false, prefix, &slot, 0, "R.....L........b", &pick) == -1);
	assert(sheet_result == BACKUP_POSTCARDS && sheet_pixel == 0x9999);
	assert(seen_slot_px[0] == 0x1111 && seen_slot_px[1] == 0x3333 && seen_slot_px[2] == 0x2222 && seen_slot_px[5] == 0x5555);
	/* Auto-saves answers at once while slots still fill. */
	pick = (states_pick_t){ .page = STATES_PAGE_SLOTS };
	assert(run_board(false, prefix, &slot, 0, "Ra", &pick) == STATES_PAGE_RING && pick.page==STATES_PAGE_RING && sheet_result == BACKUP_STATE);
	/* Closing mid-fill, then another game: nothing of the first shows. */
	pick = (states_pick_t){ .page = STATES_PAGE_SLOTS };
	assert(run_board(false, prefix, &slot, 0, "b", &pick) == -1);
	memset(seen_slot_px, 0, sizeof(seen_slot_px));
	assert(run_board(false, prefixB, &slot, 0, "..ab", &pick) == -1);
	for (int i = 0; i < SLOTS; i++) assert(!seen_slot_px[i]);

	}
	if (want(9))
		newest_cases();
	if (want(10))
		swap_probes();
	if (want(11))
		budget_ps1();
	if (want(12))
		held_ps1();
	if (want(13)) suspend_ps1();
	if (want(14)) fresh_ps1();
	if (want(15)) delete_during_read_ps1();
	if (want(16)) held_at_open_ps1();
	if (want(17)) trailer_race_ps1();
	if (want(18)) { async_delete_ps1(); queued_ps1_delete(); held_postcard(); }
	if (want(19)) close_in_dialogs_ps1();
	if (want(20)) strip_tap_ps1();
	if (want(2))
		fault_injection();
	puts("PASS ps1 postcard-open-fast suite");
	return 0;
}
