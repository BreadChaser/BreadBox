/* Scripted Theme-picker scroll test running the REAL production select_appearance(),
 * appearance(), menu_look_apply(), and room_scene_style() with a per-frame draw hook.
 * Verifies:
 *   1. Fast scroll over 5 theme steps + rest -> 0 reloads during scroll, 1 reload at settle, 0 on A confirm.
 *   2. Rest on each step (3 rests) -> 1 reload per rest (3 total).
 *   3. Failed reload on settle -> 1 attempt only (0 retries across 30 idle frames), previous style kept,
 *      theme rolled back, normal notice shown once; retries once when selection changes or re-enters.
 *   4. Rapid Day -> Night -> Day bounce (< 20 frames) -> 0 reloads.
 * Extracted snippets (appearance.inc, room_style.inc) are generated from live sources by box-light.py. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "app_config.h"
#include "cold_code.h"
#include "menu_look.h"
#include "room.h"
#include "theme.h"
#include "theme_pack.h"

psx3d_config g_cfg;
bool ui_wants_3d;

/* Minimal settings_state matching fields read by appearance(). */
typedef struct { bool theme_picker; } settings_state;
typedef struct { int unused; } flist_t;
enum { PAGE_THEME_OPEN = 1, PAGE_THEME_BACK = 2 };
#define UI_LIST_ROWS 8
#define UI_SWAP_MENU 0

static bool room_open = true;
static bool style_switch_ok = true;
static unsigned room_opens;
static unsigned reload_attempts;
static unsigned reload_successes;
static unsigned notices;
static unsigned frames_drawn;

/* Minimal room state matching room_scene_style() in app/ui/room_scene.c. */
static struct {
	bool ok;
	int style;
	int nstyles;
	room_file f;
} S;
static char want_id[16];
static int last_n;
static int last_sec[1];

int room_style_find(const room_file *f, const char *id)
{
	(void)f;
	if (!id || !strcmp(id, "day")) return 0;
	if (!strcmp(id, "night")) return 1;
	return -1;
}
bool room_style_use(room_file *f, int i) { f->gen++; (void)i; return true; }
static void library_apply(const int *sec, int n) { (void)sec; (void)n; }
static void room_walls_restyle(const room_file *f) { (void)f; }

static bool style_switch(int target)
{
	reload_attempts++;
	if (!style_switch_ok) return false;
	reload_successes++;
	(void)target;
	return true;
}

#include "room_style.inc"

/* Platform/menu stubs for menu_look_apply() and appearance(). */
bool aptShouldClose(void) { return false; }
bool aptMainLoop(void) { return true; }
bool gspHasGpuRight(void) { return true; }
bool bb_session_active(void) { return false; }
bool video_room_3d(void) { return true; }
void video_gpu_idle(void) {}
bool room_scene_open(void)
{
	room_opens++;
	room_open = true;
	S.ok = true;
	const char *init_id = want_id[0] ? want_id : theme()->id;
	int st = room_style_find(&S.f, init_id);
	S.style = st >= 0 && st < S.nstyles ? st : 0;
	return true;
}
const room_file *room_scene_file(void) { return room_open ? &S.f : NULL; }
void room_scene_release(void) { room_open = false; S.ok = false; }
void room_scene_library_follow(bool now) { (void)now; }
bool shelf_scene_prepare(void) { return true; }
void shelf_scene_release(void) {}
bool ui_confirm_action(const char *t, const char *m, const char *a, bool g)
{ (void)t; (void)m; (void)a; (void)g; notices++; return true; }

extern void room_look_changed(void) __attribute__((weak));
extern void theme_assets_load_preview(const bb_theme_pack *) __attribute__((weak));
extern void theme_assets_release_preview(void) __attribute__((weak));

#include "../../app/ui/menu_look.c"

/* Scripted key feed: one u32 key mask per frame. */
static u32 script_keys[256];
static int script_len, script_pos;

static void script_reset(void) { script_len = 0; script_pos = 0; }
static void script_push(u32 key, int idle_after)
{
	assert(script_len < 256);
	script_keys[script_len++] = key;
	for (int i = 0; i < idle_after; i++) {
		assert(script_len < 256);
		script_keys[script_len++] = 0;
	}
}

static bool bb_settings_visible(void) { return true; }
static bool bb_settings_turn(void) { return script_pos < script_len; }
static bool dev_tick(bool wait) { (void)wait; return false; }
static int dev_ui_pending(void) { return 0; }
static void input_poll(void) {}
static u32 input_keys_down(void) { return script_pos < script_len ? script_keys[script_pos++] : KEY_B; }
static void ui_page_navigate(int p) { (void)p; }
static void ui_swap_enter(void) {}
static u32 ui_swap_keys(u32 k, int m) { (void)m; return k; }
void config_user_changed(const char *k) { (void)k; }
void config_save(void) {}

static u32 step_sel(int count, int *sel, u32 keys)
{
	if (keys & KEY_DDOWN) *sel = (*sel + 1) % count;
	if (keys & KEY_DUP) *sel = (*sel + count - 1) % count;
	return keys;
}
static u32 ui_card_input(flist_t *l, int c, int *sel, u32 k) { (void)l; return step_sel(c, sel, k); }
static u32 ui_list_input_wrap(flist_t *l, int c, int *sel, u32 k, bool w) { (void)l; (void)w; return step_sel(c, sel, k); }
static void ui_card_update(flist_t *l, int sel, int c) { (void)l; (void)sel; (void)c; }
static void flist_update(flist_t *l, int sel, int c, int r) { (void)l; (void)sel; (void)c; (void)r; }

/* Frame present hook: room draw() runs every frame here (verified by box-light.py
 * NOT to call room_scene_style). */
void settings_appearance_present(settings_state *s, flist_t *l, int sel, int orig)
{
	(void)s; (void)l; (void)sel; (void)orig;
	frames_drawn++;
}

#include "appearance.inc"

int main(void)
{
	int day = theme_default();
	int night = theme_from_saved_id("night");
	assert(day == 0 && night == 1);

	S.ok = true;
	S.nstyles = 2;
	S.style = 0; /* Day */
	room_open = true;
	theme_select(day);

	settings_state st = {0};

	/* Case 1: Fast scroll across 5 theme steps (Day->Night->PSX3D->Simple->PSX3D->Night,
	 * 2 frames between taps), then rest 25 frames on Night, then press A to confirm.
	 * Must produce 0 reloads during scroll, 1 reload when settled on Night, 0 extra on A. */
	reload_attempts = reload_successes = notices = frames_drawn = 0;
	script_reset();
	script_push(KEY_DDOWN, 2); /* Night */
	script_push(KEY_DDOWN, 2); /* PSX3D */
	script_push(KEY_DDOWN, 2); /* Simple */
	script_push(KEY_DUP,   2); /* PSX3D */
	script_push(KEY_DUP,  25); /* Night + rest >= 20 frames -> 1 reload */
	script_push(KEY_A,     0); /* Confirm already-settled Night -> 0 extra reloads */
	appearance(&st);
	assert(reload_attempts == 1 && reload_successes == 1);
	assert(S.style == 1 && g_cfg.theme == night && theme_saved_index() == night);
	assert(notices == 0 && frames_drawn >= 30);

	/* Case 2: Rest on each theme step (Night -> Day -> Night -> Day, 25 idle frames each).
	 * Must produce exactly 1 reload per rest (3 total), then A confirms with 0 extra. */
	reload_attempts = reload_successes = notices = 0;
	script_reset();
	script_push(KEY_DUP,   25); /* Day + rest -> reload #1 */
	script_push(KEY_DDOWN, 25); /* Night + rest -> reload #2 */
	script_push(KEY_DUP,   25); /* Day + rest -> reload #3 */
	script_push(KEY_A,      0); /* Confirm Day -> 0 extra */
	appearance(&st);
	assert(reload_attempts == 3 && reload_successes == 3);
	assert(S.style == 0 && g_cfg.theme == day && theme_saved_index() == day);

	/* Case 3: Failure on settled reload -> exactly 1 attempt (NOT retried across 30 idle
	 * frames!), room stays Day, theme rolled back to Day, notice shown once. */
	reload_attempts = reload_successes = notices = 0;
	style_switch_ok = false;
	script_reset();
	script_push(KEY_DDOWN, 55); /* Night, settles at frame 20 (fails once), then 35 idle frames */
	script_push(KEY_B,      0); /* Cancel back to Day (already Day -> 0 reloads) */
	appearance(&st);
	assert(reload_attempts == 1 && reload_successes == 0);
	assert(S.style == 0 && g_cfg.theme == day && theme_saved_index() == day);
	assert(notices == 1);

	/* Case 3b: After re-entering Theme picker with failure cleared, reload succeeds once. */
	reload_attempts = reload_successes = notices = 0;
	style_switch_ok = true;
	script_reset();
	script_push(KEY_DDOWN, 25); /* Night -> succeeds */
	script_push(KEY_A,      0);
	appearance(&st);
	assert(reload_attempts == 1 && reload_successes == 1 && S.style == 1);

	/* Case 4: Rapid bounce Night -> Day -> Night within < 20 frames -> 0 reloads. */
	reload_attempts = reload_successes = notices = 0;
	script_reset();
	script_push(KEY_DUP,    4); /* Day (deferred) */
	script_push(KEY_DDOWN, 25); /* Back to Night (already S.style == 1) */
	script_push(KEY_B,      0);
	appearance(&st);
	assert(reload_attempts == 0 && reload_successes == 0 && S.style == 1);

	/* Case 5: Cold boot / shortcut return with saved Night theme (room closed, want_id empty).
	 * Must seed want_id before room_scene_open() so Night loads directly in 1 open and 0 switches. */
	room_scene_release();
	want_id[0] = 0;
	S.style = 0;
	room_opens = reload_attempts = reload_successes = notices = 0;
	theme_select(night);
	assert(menu_look_apply(g_cfg.theme, MENU_LOOK_RESUME));
	assert(room_opens == 1 && reload_attempts == 0 && S.style == 1 && !strcmp(want_id, "night"));

	/* Case 6: Settings > Customize > Reset (while on Night) -> 1 switch back to Day. */
	room_opens = reload_attempts = reload_successes = notices = 0;
	assert(select_appearance(theme_default(), MENU_LOOK_SELECT));
	assert(room_opens == 0 && reload_attempts == 1 && reload_successes == 1);
	assert(S.style == 0 && g_cfg.theme == day && theme_saved_index() == day);

	/* Case 7: Return from a game with Night theme (room_scene_release then bb_platform_restore_menu).
	 * Must reopen directly into Night in 1 open and 0 extra style switches. */
	assert(select_appearance(night, MENU_LOOK_SELECT));
	room_scene_release();
	room_opens = reload_attempts = reload_successes = notices = 0;
	assert(menu_look_apply(g_cfg.theme, MENU_LOOK_RESUME));
	assert(room_opens == 1 && reload_attempts == 0 && S.style == 1 && !strcmp(want_id, "night"));

	/* Case 8: Switch from Simple look -> Night theme (room closed, want_id was "night").
	 * Must reopen into Night cleanly and end on S.style == 1. */
	int simple = theme_from_saved_id("simple");
	assert(select_appearance(simple, MENU_LOOK_SELECT));
	assert(!room_open && !S.ok);
	room_opens = reload_attempts = reload_successes = notices = 0;
	assert(select_appearance(night, MENU_LOOK_SELECT));
	assert(room_opens == 1 && reload_attempts == 0 && S.style == 1 && !strcmp(want_id, "night"));

	/* Case 9: Switch from Simple look -> Day theme while want_id was "night".
	 * Reopens and switches once to Day (S.style == 0). */
	assert(select_appearance(simple, MENU_LOOK_SELECT));
	assert(!room_open && !S.ok);
	room_opens = reload_attempts = reload_successes = notices = 0;
	assert(select_appearance(day, MENU_LOOK_SELECT));
	assert(room_opens == 1 && reload_attempts == 1 && reload_successes == 1 && S.style == 0 && !strcmp(want_id, "day"));

	puts("room style settle: PASS (fast 5-step=1, 3 rests=3, fail=1 attempt + 0 retries, rapid bounce=0, boot/reset/return/simple->night=1 load each)");
	return 0;
}
