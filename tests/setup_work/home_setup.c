#include <assert.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <3ds.h>
#include "app_config.h"
#include "app_input.h"
#include "app_main.h"
#include "bb_datapack.h"
#include "bb_index.h"
#include "bb_registry.h"
#include "bb_setup.h"
#include "bb_setup_view.h"
#include "covers.h"
#include "devtools.h"
#include "games_dir.h"
#include "home_presentation.h"
#include "platform_video.h"
#include "shelf.h"
#include "ui_pause.h"
#include "uisound.h"

psx3d_config g_cfg;
static bool apt_running = true, gpu_right = true;
static bb_index_status_t scan;
static bool dev_tick_ret = false;
static int dev_pending_ret = DEV_UI_NONE;
static u32 keys_down_val = 0;
static int dev_tick_calls = 0, dev_tick_keys_calls = 0, dev_pending_calls = 0;
static int input_polls = 0, presents = 0, sfx_plays = 0, video_presents = 0;
static int loop_budget = 0;
static bb_setup_page last_view = (bb_setup_page)-1;

bool aptMainLoop(void) { return apt_running && loop_budget-- > 0; }
bool gspHasGpuRight(void) { return gpu_right; }
void bb_setup_saves_start(void) {}
void bb_setup_read_saves(bb_setup_save_progress *out) { *out=(bb_setup_save_progress){.state=BB_WORK_DONE}; }
bb_index_status_t bb_index_scan_progress(char *folder,size_t cap,unsigned *found,bool *cache)
{
	assert(!folder && !cap);
	*found=8;
	*cache=false;
	return scan;
}
void bb_setup_view_draw(bb_setup_page page, const ui_button_t *back) { (void)back; last_view = page; }
bool covers_home_frame(void) { return false; }
void covers_collection_start(void) {}
void datapack_poll(void) {}
void input_poll(void) { input_polls++; }
u32 input_keys_down(void) { return keys_down_val; }
u32 ui_bar_input(const ui_button_t *b, int n, u32 k) { (void)b; (void)n; return k; }
u32 ui_swap_keys(u32 k, u32 mode) { (void)mode; return k; }
void ui_begin(void) {}
void video_present_vsync(bool s, void (*top)(void *), void (*bot)(void *), void *ctx)
{
	(void)s;
	if (top) top(ctx);
	if (bot) bot(ctx);
	video_presents++;
}
void sfx_play(int event) { (void)event; sfx_plays++; }
void music_update(void) {}
void music_stream(void) {}
void boot_mark(const char *what) { (void)what; }
static char logged[512];
static size_t logged_len;
void log_printf(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(logged + logged_len, sizeof(logged) - logged_len, fmt, ap);
	va_end(ap);
	if (n > 0) logged_len += (size_t)n < sizeof(logged) - logged_len ? (size_t)n : sizeof(logged) - logged_len - 1;
}
int bb_system_total(void) { return 0; }
bb_games_dir_probe bb_games_dir_discover_poll(void) { return BB_GAMES_DIR_IDLE; }
bool bb_index_poll(bool bg) { (void)bg; return false; }
void shelf_library_changed(void) {}

bool dev_tick(bool playing)
{
	assert(!playing);
	dev_tick_calls++;
	return dev_tick_ret;
}
void dev_tick_keys(void) { dev_tick_keys_calls++; }
int dev_ui_pending(void)
{
	dev_pending_calls++;
	return dev_pending_ret;
}

static void reset_counters(void)
{
	dev_tick_calls = dev_tick_keys_calls = dev_pending_calls = 0;
	input_polls = presents = sfx_plays = video_presents = 0;
	dev_tick_ret = false;
	dev_pending_ret = DEV_UI_NONE;
	keys_down_val = 0;
	gpu_right = true;
	apt_running = true;
}

#include "ui_motion.h"
static u64 tick = 100;
static float room_intro;
static int refreshes, rooms, blacks;
u64 svcGetSystemTick(void) { return tick; }
bool theme_is_room(void) { return true; }
void room_scene_library_follow(bool now) { assert(now); refreshes++; }
void ui_motion_shade(float alpha, int width) { assert(alpha == 1 && width == 400); blacks++; }
#include "home_boot.inc"
static void room_top(void) { assert(room_intro > 0); rooms++; }
static void draw_list_top(void) { assert(false); }

static void fake_present(void (*bottom)(void *))
{
	if (room_intro < 1) room_intro = home_boot_progress();
	draw_top(NULL);
	presents++;
	if (bottom) bottom(NULL);
}

static void fake_top(void *ctx) { (void)ctx; }

int main(void)
{
	bool seen = false, first = true;

	/* Not held and never seen: returns false immediately without touching dev_tick. */
	reset_counters();
	assert(!home_setup_frame(&seen, &first, fake_present));
	assert(!seen && dev_tick_calls == 0 && dev_tick_keys_calls == 0 && presents == 0);

	draw_top(NULL);
	assert(blacks == 1 && !rooms && !refreshes);
	/* Back closes the visible Setup while the uncached index is still scanning. */
	reset_counters();
	scan = BB_INDEX_SCANNING;
	bb_setup_arm(true, false);
	assert(home_setup_frame(&seen, &first, fake_present));
	assert(seen && !first && last_view == BB_SETUP_VIEW_READY);
	assert(blacks == 2 && !rooms && refreshes == 1);
	tick += 200;
	assert(home_setup_frame(&seen, &first, fake_present));
	assert(rooms == 1 && room_intro > 0 && room_intro < 1);
	tick += 200;
	assert(home_setup_frame(&seen, &first, fake_present));
	assert(rooms == 2 && room_intro == 1 && refreshes == 1 && last_view == BB_SETUP_VIEW_READY);
	keys_down_val = KEY_B;
	assert(home_setup_frame(&seen, &first, fake_present));
	assert(!seen && sfx_plays == 1 && scan == BB_INDEX_SCANNING);
	assert(!home_setup_frame(&seen, &first, fake_present));
	assert(presents == 3);

	/* Migration still has exclusive access while it waits for the complete catalog. */
	reset_counters();
	bb_setup_arm(true, true);
	keys_down_val = KEY_B;
	dev_tick_ret = true;
	dev_pending_ret = DEV_UI_SETTINGS;
	assert(home_setup_frame(&seen, &first, fake_present));
	assert(seen && !first);
	assert(dev_tick_keys_calls == 1 && dev_tick_calls == 0 && dev_pending_calls == 0);
	assert(presents == 1 && last_view == BB_SETUP_VIEW_HELD);

	/* After held work finishes (waiting for dismissal): services dev_tick(false) and logs ready once. */
	reset_counters();
	logged[0] = 0; logged_len = 0;
	scan = BB_INDEX_COMPLETE;
	assert(home_setup_frame(&seen, &first, fake_present));
	assert(seen && dev_tick_calls == 1 && dev_tick_keys_calls == 0 && dev_pending_calls == 1);
	assert(presents == 1 && last_view == BB_SETUP_VIEW_READY);
	assert(strcmp(logged, "setup: ready\n") == 0);
	/* Second ready frame does not duplicate the ready mark. */
	assert(home_setup_frame(&seen, &first, fake_present));
	assert(strcmp(logged, "setup: ready\n") == 0);
	/* Pressing B leaves Setup and logs done. */
	keys_down_val = KEY_B;
	assert(home_setup_frame(&seen, &first, fake_present));
	assert(!seen && strcmp(logged, "setup: ready\nsetup: done\n") == 0);
	seen = true;
	keys_down_val = 0;

	/* Remote load/command (dev_tick returns true) dismisses Setup and hands back to Home. */
	reset_counters();
	scan = BB_INDEX_SCANNING;
	bb_setup_arm(true, false);
	dev_tick_ret = true;
	assert(!home_setup_frame(&seen, &first, fake_present));
	assert(!seen && dev_tick_calls == 1 && dev_tick_keys_calls == 0 && presents == 0 && input_polls == 0);

	/* Pending UI request (dev_ui_pending != 0) also dismisses Setup and hands back to Home. */
	reset_counters();
	seen = true;
	dev_pending_ret = DEV_UI_LIBRARY;
	assert(!home_setup_frame(&seen, &first, fake_present));
	assert(!seen && dev_tick_calls == 1 && dev_pending_calls == 1 && presents == 0 && input_polls == 0);

	/* Background work screen exits immediately when dev_tick(false) or dev_ui_pending() triggers. */
	reset_counters();
	loop_budget = 4;
	dev_tick_ret = true;
	bb_background_work_open(fake_top, NULL);
	assert(dev_tick_calls == 1 && video_presents == 0);

	reset_counters();
	loop_budget = 4;
	dev_pending_ret = DEV_UI_SETTINGS;
	bb_background_work_open(fake_top, NULL);
	assert(dev_tick_calls == 1 && dev_pending_calls == 1 && video_presents == 0);

	/* Normal Background work frame ticks dev_tick(false) and presents when idle. */
	reset_counters();
	loop_budget = 1;
	bb_background_work_open(fake_top, NULL);
	assert(dev_tick_calls == 1 && dev_pending_calls == 1 && video_presents == 1);
	assert(last_view == BB_SETUP_VIEW_BACKGROUND);

	/* Pressing B exits Background work after servicing dev_tick(false). */
	reset_counters();
	loop_budget = 4;
	keys_down_val = KEY_B;
	bb_background_work_open(fake_top, NULL);
	assert(dev_tick_calls == 1 && dev_pending_calls == 1 && video_presents == 0);
	return 0;
}
