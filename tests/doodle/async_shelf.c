/* Host test of Cut B (app/ui/doodle.c): off-main-thread doodle scan/load, persistent index across shelf visits,
 * late ink arrival without loss, and pending-load protection against overwriting a new drawing. */
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "stubs.h"
#include "app_input.h"
#include "bb_memprobe.h"
#include "citro2d.h"
#include "cold_code.h"
#include "covers.h"
#include "devtools.h"
#include "doodle.h"
#include "input_transport.h"
#include "page_turn.h"
#include "r15_screens.h"
#include "safefile.h"
#include "theme.h"
#include "ui.h"
#include "ui_card_internal.h"
#include "ui_style.h"
#include "uisound.h"

/* Count SD opens on main thread vs background worker. */
static bool in_worker, fail_read, cancel_on_read, index_cancel;
static int erase_prompts, answer = 1;
static pthread_barrier_t card;
static bool delay_read;
static int main_opendir, worker_opendir, main_fopen, worker_fopen;
static char test_root[256];

extern DIR *__real_opendir(const char *name);
DIR *__wrap_opendir(const char *name)
{
	if (test_root[0] && !strncmp(name, test_root, strlen(test_root))) {
		if (in_worker) worker_opendir++;
		else main_opendir++;
	}
	return __real_opendir(name);
}

extern FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode)
{
	if (test_root[0] && !strncmp(path, test_root, strlen(test_root))) {
		if (in_worker) worker_fopen++;
		else main_fopen++;
	}
	if (delay_read && in_worker && *mode == 'r' && strstr(path, ".bbd")) {
		delay_read = false;
		pthread_barrier_wait(&card);
		pthread_barrier_wait(&card);
	}
	if (cancel_on_read && in_worker && *mode == 'r') index_cancel = true;
	if (fail_read && *mode == 'r' && strstr(path, ".bbd")) { errno = EIO; return NULL; }
	return __real_fopen(path, mode);
}

/* Deterministic visible-lane defer queue (1 slot, matches doodle.c's single in-flight job). */
static void (*queued_fn)(void *);
static void *queued_arg;
static bool defer_refuse;
static int defer_calls;

bool bb_index_defer_visible(void (*fn)(void *), void *arg)
{
	if (defer_refuse) return false;
	assert(!queued_fn);
	queued_fn = fn;
	queued_arg = arg;
	defer_calls++;
	return true;
}
bool bb_index_cancelled(void) { return index_cancel; }

static void run_worker_job(void)
{
	assert(queued_fn);
	void (*fn)(void *) = queued_fn;
	void *arg = queued_arg;
	queued_fn = NULL;
	queued_arg = NULL;
	in_worker = true;
	fn(arg);
	in_worker = false;
}

static void *slow_job(void *arg)
{
	(void)arg;
	run_worker_job();
	return NULL;
}

/* Minimal 3DS/UI stubs. */
static int linear_live, images;
static u8 *last_tile0;
static size_t last_tile0_size;
static u64 tick_now;

void *linearAlloc(size_t n) { linear_live++; return malloc(n); }
void linearFree(void *p) { if (p) { linear_live--; free(p); } }
size_t linearSpaceFree(void) { return 8u << 20; }
size_t bb_mem_heap_largest(void) { return 8u << 20; }
u64 svcGetSystemTick(void) { return tick_now += SYSCLOCK_ARM11 / 60; }
bool gspHasGpuRight(void) { return true; }
bool aptMainLoop(void) { return true; }
void svcSleepThread(s64 ns) { (void)ns; }
void svcStoreProcessDataCache(u32 handle, u32 address, u32 size) { (void)handle; (void)address; (void)size; }
void log_printf(const char *fmt, ...) { (void)fmt; }
bool covers_spine_trim(size_t want) { (void)want; return true; }
bool ui_page_navigate(page_route route) { (void)route; return false; }
void ui_begin(void) {}
void ui_page_present(bool dim, void (*top)(void *), void (*bottom)(void *), void *ud)
{
	(void)dim;
	if (top) top(ud);
	if (bottom) bottom(ud);
}
void ui_confirm_ok(const char *title, const char *message, bool show_game)
{
	(void)title; (void)message; (void)show_game;
	assert(!"unexpected confirm_ok");
}
int ui_confirm_pick_n(const char *title, const char *message, const char *const *answers, int n, int cancel)
{
	(void)title; (void)message; (void)answers; (void)n; (void)cancel;
	return 1;
}
int ui_confirm_pick_n_page(const char *title, const char *message, const char *const *answers, int n, int cancel, page_route open_r, page_route back_r)
{
	(void)title; (void)message; (void)answers; (void)n; (void)cancel; (void)open_r; (void)back_r;
	assert(n == 2 && cancel == 1 && !strcmp(answers[0], "Undo") && !strcmp(answers[1], "Keep"));
	erase_prompts++;
	return answer;
}
void ui_card_paper(paper_t *p) { memset(p, 0, sizeof(*p)); p->ink = 0xff202020u; p->paper = 0xffeeeeeeu; }
float ui_card_tilt(void) { return 0.0f; }
bool theme_is_room(void) { return true; }
const bb_theme_pack *theme_pack_active(void) { return NULL; }
u32 theme_alpha(u32 c, float a) { (void)a; return c; }
void sfx_new_frame(void) {}
void sfx_play(int e) { (void)e; }
void sfx_now(int e) { (void)e; }
void sfx_cancel(void) {}
void sfx_flush(void) {}
bool dev_tick(bool playing) { (void)playing; return false; }
int dev_ui_pending(void) { return 0; }
bool dev_transition(void) { return false; }
void r15_frame_active(r15_frame_geo *out)
{
	memset(out, 0, sizeof(*out));
	out->content = (r15_rect){ 0.0f, 0.0f, (float)UI_BOTTOM_SCREEN_WIDTH, (float)BAR_TOP };
	out->rail = (r15_rect){ 0.0f, (float)BAR_TOP, (float)UI_BOTTOM_SCREEN_WIDTH, (float)(240 - BAR_TOP) };
}
void r15_canvas_layout(const r15_frame_geo *frame, r15_rect *canvas_out) { *canvas_out = frame->content; }
bool r15_rect_contains(const r15_rect *r, float x, float y)
{
	return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}
int r15_doodle_touch_dispatch(int active_tool, bool can_undo, bool has_ink, bool notes_mode, float tx, float ty)
{
	(void)active_tool; (void)can_undo; (void)has_ink; (void)notes_mode; (void)tx; (void)ty;
	return -1;
}
void r15_draw_doodle_screen(int active_tool, bool can_undo, bool has_ink, bool notes_mode)
{
	(void)active_tool; (void)can_undo; (void)has_ink; (void)notes_mode;
}
bool C3D_TexInit(C3D_Tex *t, int w, int h, int format)
{
	*t = (C3D_Tex){ .data = linearAlloc((size_t)w * h), .size = (size_t)w * h, .fmt = format, .width = w, .height = h };
	if (w == UI_DOODLE_TILE_W) { last_tile0 = t->data; last_tile0_size = t->size; }
	return t->data != NULL;
}
void C3D_TexDelete(C3D_Tex *t)
{
	if (t->data == last_tile0) { last_tile0 = NULL; last_tile0_size = 0; }
	linearFree(t->data);
	t->data = NULL;
}
void C3D_TexSetFilter(C3D_Tex *t, int mag, int min) { (void)t; (void)mag; (void)min; }
void C3D_TexSetWrap(C3D_Tex *t, int s, int w) { (void)t; (void)s; (void)w; }
void C3D_DepthTest(bool on, int func, int mask) { (void)on; (void)func; (void)mask; }
void C3D_AlphaTest(bool on, int func, int ref) { (void)on; (void)func; (void)ref; }
void C2D_Flush(void) {}
void C2D_DrawTriangle(float x0, float y0, u32 c0, float x1, float y1, u32 c1, float x2, float y2, u32 c2, float z)
{
	(void)x0; (void)y0; (void)c0; (void)x1; (void)y1; (void)c1; (void)x2; (void)y2; (void)c2; (void)z;
}
void C2D_DrawLine(float x0, float y0, u32 c0, float x1, float y1, u32 c1, float w, float z)
{
	(void)x0; (void)y0; (void)c0; (void)x1; (void)y1; (void)c1; (void)w; (void)z;
}
void C2D_DrawRectSolid(float x, float y, float z, float w, float h, u32 c)
{
	(void)x; (void)y; (void)z; (void)w; (void)h; (void)c;
}
void C2D_PlainImageTint(C2D_ImageTint *tint, u32 colour, float blend) { (void)tint; (void)colour; (void)blend; }
void C2D_DrawImageAt(C2D_Image image, float x, float y, float z, const C2D_ImageTint *tint, float w, float h)
{
	(void)image; (void)x; (void)y; (void)z; (void)tint; (void)w; (void)h;
	images++;
}

/* Scripted input for edit() test. */
enum { SCRIPT_MAX = 16 };
static struct { u32 down, held; int x, y; } script[SCRIPT_MAX];
static int script_at;

void input_poll(void) { if (script_at + 1 < SCRIPT_MAX) script_at++; }
u32 input_keys_down(void) { return script[script_at].down; }
u32 input_keys_held(void) { return script[script_at].held; }
input_contact_t input_contact(void)
{
	bool t = (script[script_at].down | script[script_at].held) & KEY_TOUCH;
	return (input_contact_t){ script[script_at].x, script[script_at].y, t, t };
}

static void draw_bottom(void *ud)
{
	(void)ud;
	images = 0;
	doodle_page_next();
	doodle_layer(UI_CARD_Z_DOODLE);
}

static void seed_drawing(const char *page, float x, float y)
{
	doodle_t d;
	doodle_seg s;
	doodle_init(&d, page);
	doodle_pen(&d, DOODLE_SOFT, x, y, true, &s);
	doodle_pen(&d, DOODLE_SOFT, x + 20.0f, y, false, &s);
	doodle_pen_up(&d);
	assert(doodle_save(&d));
}

static u8 tile0_pixel_at(int x, int y)
{
	assert(last_tile0 && x >= 0 && x < UI_DOODLE_TILE_W && y >= 0 && y < DOODLE_H);
	u32 ux = (u32)x, uy = (u32)y, w = UI_DOODLE_TILE_W;
	u32 off = (((uy >> 3) * (w >> 3) + (ux >> 3)) << 6) |
		(ux & 1) | ((uy & 1) << 1) | ((ux & 2) << 1) | ((uy & 2) << 2) | ((ux & 4) << 2) | ((uy & 4) << 3);
	return last_tile0[off];
}

int main(void)
{
	const char *tmp = getenv("TMPDIR");
	snprintf(test_root, sizeof(test_root), "%s/doodle-async-XXXXXX", tmp && *tmp ? tmp : "/tmp");
	assert(mkdtemp(test_root));
	doodle_store_root(test_root);

	/* Seed two retail-named pages on disk, then reset index to unscanned (-1). */
	in_worker = true;
	seed_drawing("game/Crash Bandicoot (USA)", 40.0f, 40.0f);
	seed_drawing("game/Metroid Fusion (USA)", 120.0f, 100.0f);
	doodle_index_free();
	in_worker = false;
	main_opendir = worker_opendir = main_fopen = worker_fopen = defer_calls = 0;

	const doodle_page_draw page = { .bottom = draw_bottom };

	/* 1. Shelf first frame: zero main-thread SD I/O; work deferred onto visible lane; pencil waits for load. */
	assert(doodle_page_input(0, "game/Crash Bandicoot (USA)", &page) == 0);
	assert(main_opendir == 0 && main_fopen == 0);
	assert(queued_fn != NULL && defer_calls == 1);
	assert(!doodle_pencil_shown());
	draw_bottom(NULL);
	assert(images == 0);   /* first frame renders cleanly before late ink arrives */

	/* 2. Worker finishes -> frame 2 shows Crash Bandicoot's ink at (40..60, 40) and the pencil. */
	run_worker_job();
	assert(worker_opendir == 1 && worker_fopen >= 1);
	assert(doodle_page_input(0, "game/Crash Bandicoot (USA)", &page) == 0);
	assert(main_opendir == 0 && main_fopen == 0 && doodle_pencil_shown());
	draw_bottom(NULL);
	assert(images == 2 && tile0_pixel_at(50, 40) > 0 && tile0_pixel_at(200, 140) == 0);

	/* 3. Leave shelf and return: doodle index persists across doodle_release(). */
	doodle_release();
	assert(linear_live == 0);
	assert(doodle_index_count() == 2);

	/* Uninked page skips both SD and worker completely and is ready immediately thanks to persistent index. */
	assert(doodle_page_input(0, "game/Spyro the Dragon (USA)", &page) == 0);
	assert(main_opendir == 0 && main_fopen == 0 && queued_fn == NULL && defer_calls == 1);
	assert(doodle_pencil_shown());
	draw_bottom(NULL);
	assert(images == 0);

	/* Inked page defers only doodle_load (no second opendir scan); pencil waits until loaded. */
	int scans_before = worker_opendir;
	assert(doodle_page_input(0, "game/Metroid Fusion (USA)", &page) == 0);
	assert(main_opendir == 0 && main_fopen == 0 && queued_fn != NULL && !doodle_pencil_shown());
	run_worker_job();
	assert(worker_opendir == scans_before);
	assert(doodle_page_input(0, "game/Metroid Fusion (USA)", &page) == 0);
	assert(doodle_pencil_shown());
	draw_bottom(NULL);
	assert(images == 2 && tile0_pixel_at(130, 100) > 0);

	/* 4. Saved drawing MUST survive: while load is pending, pencil tap / draw / erase are refused;
	 * after the load lands, drawing adds to the saved strokes and persists BOTH old and new strokes. */
	char crash_path[SAFE_PATH_CAP];
	assert(doodle_path(crash_path, sizeof(crash_path), "game/Crash Bandicoot (USA)"));
	u8 old_bytes[DOODLE_FILE_BYTES];
	FILE *rf = __real_fopen(crash_path, "rb");
	assert(rf && fread(old_bytes, 1, sizeof(old_bytes), rf) == sizeof(old_bytes));
	fclose(rf);

	assert(doodle_page_input(0, "game/Crash Bandicoot (USA)", &page) == 0);
	assert(queued_fn != NULL && !doodle_pencil_shown());

	/* Tap on the pencil spot while pending: refused (KEY_TOUCH passes through; edit/erase unreachable). */
	memset(script, 0, sizeof(script));
	script_at = 0;
	script[0] = (typeof(script[0])){ KEY_TOUCH, KEY_TOUCH, (int)UI_DOODLE_PEN_CX, (int)UI_DOODLE_PEN_CY };
	assert(doodle_page_input(KEY_TOUCH, "game/Crash Bandicoot (USA)", &page) == KEY_TOUCH);
	assert(!doodle_pencil_shown());

	/* Disk file is untouched after the refused pending tap. */
	u8 check_bytes[DOODLE_FILE_BYTES];
	rf = __real_fopen(crash_path, "rb");
	assert(rf && fread(check_bytes, 1, sizeof(check_bytes), rf) == sizeof(check_bytes));
	fclose(rf);
	assert(!memcmp(old_bytes, check_bytes, sizeof(old_bytes)));

	/* Load arrives -> old (40..60, 40) stroke and pencil appear; drawing now keeps old + adds new (200..220, 140). */
	run_worker_job();
	assert(doodle_page_input(0, "game/Crash Bandicoot (USA)", &page) == 0);
	assert(doodle_pencil_shown() && tile0_pixel_at(50, 40) > 0 && tile0_pixel_at(210, 140) == 0);

	memset(script, 0, sizeof(script));
	script_at = 0;
	script[0] = (typeof(script[0])){ KEY_TOUCH, KEY_TOUCH, (int)UI_DOODLE_PEN_CX, (int)UI_DOODLE_PEN_CY };
	/* script[1]: lift stylus so editor arms */
	script[2] = (typeof(script[0])){ KEY_TOUCH, KEY_TOUCH, 200, 140 };
	script[3] = (typeof(script[0])){ 0, KEY_TOUCH, 220, 140 };
	script[4] = (typeof(script[0])){ KEY_B, KEY_B, 0, 0 };
	assert(doodle_page_input(KEY_TOUCH, "game/Crash Bandicoot (USA)", &page) == 0);
	assert(tile0_pixel_at(50, 40) > 0 && tile0_pixel_at(210, 140) > 0);

	/* Reopen from disk and confirm BOTH old and new strokes were saved together. */
	doodle_release();
	assert(doodle_page_input(0, "game/Crash Bandicoot (USA)", &page) == 0);
	assert(queued_fn != NULL && !doodle_pencil_shown());
	run_worker_job();
	assert(doodle_page_input(0, "game/Crash Bandicoot (USA)", &page) == 0);
	draw_bottom(NULL);
	assert(doodle_pencil_shown() && images == 2 && tile0_pixel_at(50, 40) > 0 && tile0_pixel_at(210, 140) > 0);

	/* 5. Clear all drawings -> Keep while a load is pending must NOT drop the pending load. */
	assert(doodle_page_input(0, "game/Metroid Fusion (USA)", &page) == 0);
	assert(queued_fn != NULL && !doodle_pencil_shown());
	doodle_clear_all_ask(false);   /* stub returns 1 (Keep) */
	run_worker_job();
	assert(doodle_page_input(0, "game/Metroid Fusion (USA)", &page) == 0);
	draw_bottom(NULL);
	assert(doodle_pencil_shown() && images == 2 && tile0_pixel_at(130, 100) > 0);

	/* 6. Enqueue refused (worker stopped): pencil stays hidden, tap refused; loads once worker accepts again. */
	defer_refuse = true;
	assert(doodle_page_input(0, "game/Crash Bandicoot (USA)", &page) == 0);
	assert(queued_fn == NULL && !doodle_pencil_shown());
	memset(script, 0, sizeof(script));
	script_at = 0;
	script[0] = (typeof(script[0])){ KEY_TOUCH, KEY_TOUCH, (int)UI_DOODLE_PEN_CX, (int)UI_DOODLE_PEN_CY };
	assert(doodle_page_input(KEY_TOUCH, "game/Crash Bandicoot (USA)", &page) == KEY_TOUCH);
	assert(!doodle_pencil_shown());
	defer_refuse = false;
	assert(doodle_page_input(0, "game/Crash Bandicoot (USA)", &page) == 0);
	assert(queued_fn != NULL);
	run_worker_job();
	assert(doodle_page_input(0, "game/Crash Bandicoot (USA)", &page) == 0);
	assert(doodle_pencil_shown() && tile0_pixel_at(50, 40) > 0 && tile0_pixel_at(210, 140) > 0);

	/* 7. Worker cancelled mid-flight: stays pending and hidden, re-queues once active again. */
	index_cancel = true;
	assert(doodle_page_input(0, "game/Metroid Fusion (USA)", &page) == 0);
	assert(queued_fn != NULL && !doodle_pencil_shown());
	run_worker_job();
	index_cancel = false;
	assert(doodle_page_input(0, "game/Metroid Fusion (USA)", &page) == 0);
	assert(queued_fn != NULL && !doodle_pencil_shown());
	run_worker_job();
	assert(doodle_page_input(0, "game/Metroid Fusion (USA)", &page) == 0);
	assert(doodle_pencil_shown() && tile0_pixel_at(130, 100) > 0);

	/* Hold fopen until after switching pages. Neither a tap nor the stale worker can edit the new page. */
	assert(!pthread_barrier_init(&card, NULL, 2));
	delay_read = true;
	pthread_t reader;
	assert(!doodle_page_input(0, "game/Crash Bandicoot (USA)", &page));
	assert(!pthread_create(&reader, NULL, slow_job, NULL));
	pthread_barrier_wait(&card);
	script_at = 0;
	assert(doodle_page_input(KEY_TOUCH, "game/Metroid Fusion (USA)", &page) == KEY_TOUCH);
	assert(!doodle_pencil_shown());
	pthread_barrier_wait(&card);
	assert(!pthread_join(reader, NULL));
	pthread_barrier_destroy(&card);
	assert(!doodle_page_input(0, "game/Metroid Fusion (USA)", &page) && !doodle_pencil_shown());
	run_worker_job();
	assert(!doodle_page_input(0, "game/Metroid Fusion (USA)", &page) && doodle_pencil_shown());
	assert(tile0_pixel_at(130, 100) > 0 && tile0_pixel_at(50, 40) == 0);

	/* 8. Rapid page switch + doodle_release while a job is still pending: zero UAF, zero leak. */
	assert(doodle_page_input(0, "game/Crash Bandicoot (USA)", &page) == 0);
	assert(queued_fn != NULL);
	assert(doodle_page_input(0, "game/Metroid Fusion (USA)", &page) == 0);
	run_worker_job();   /* stale Crash job completes -> discarded; next input kicks Metroid load */
	assert(doodle_page_input(0, "game/Metroid Fusion (USA)", &page) == 0);
	assert(queued_fn != NULL);
	doodle_release();   /* state_p freed while Metroid job is still queued */
	assert(linear_live == 0);
	run_worker_job();   /* must not touch freed state_p */
	doodle_release_menu();   /* collects finished job and frees index_hash before game launch */
	assert(linear_live == 0 && !queued_fn && doodle_index_count() == -1);

	/* Five earlier strokes. A new stroke can be undone immediately. Keep protects all five. */
	seed_drawing("collection", 20, 20);
	doodle_t original, after;
	assert(doodle_load(&original, "collection"));
	for (int i = 0; i < 4; i++) {
		doodle_seg dot;
		assert(doodle_pen(&original, DOODLE_SOFT, 50 + i, 60, true, &dot));
		doodle_pen_up(&original);
	}
	assert(original.strokes == 5 && doodle_save(&original));
	assert(doodle_page_input(0, "collection", &page) == 0);
	run_worker_job();
	assert(doodle_page_input(0, "collection", &page) == 0 && doodle_pencil_shown());
	memset(script, 0, sizeof(script));
	script_at = 0;
	script[0] = (typeof(script[0])){ KEY_TOUCH, KEY_TOUCH, (int)UI_DOODLE_PEN_CX, (int)UI_DOODLE_PEN_CY };
	script[2] = (typeof(script[0])){ KEY_TOUCH, KEY_TOUCH, 120, 120 };
	script[4].down = KEY_Y;
	script[6].down = KEY_Y;
	script[8].down = KEY_B;
	assert(doodle_page_input(KEY_TOUCH, "collection", &page) == 0 && erase_prompts == 1);
	assert(doodle_load(&after, "collection") && !memcmp(original.file, after.file, sizeof(after.file)));

	/* One yes permits successive Undos for this visit only. */
	answer = 0;
	script_at = 0;
	script[2] = (typeof(script[0])){ KEY_Y, 0, 0, 0 };
	assert(doodle_page_input(KEY_TOUCH, "collection", &page) == 0 && erase_prompts == 2);
	assert(doodle_load(&original, "collection") && original.strokes == 2);
	answer = 1;
	script_at = 0;
	script[4].down = KEY_B;
	assert(doodle_page_input(KEY_TOUCH, "collection", &page) == 0 && erase_prompts == 3);
	assert(doodle_load(&after, "collection") && !memcmp(original.file, after.file, sizeof(after.file)));
	doodle_release();

	/* Even when the card recovers before Done, a failed load cannot authorize a write or delete. */
	assert(doodle_page_input(0, "collection", &page) == 0);
	cancel_on_read = true;
	run_worker_job();
	assert(index_cancel);
	index_cancel = cancel_on_read = false;
	assert(doodle_page_input(0, "collection", &page) == 0 && !doodle_pencil_shown() && queued_fn);
	fail_read = true;
	run_worker_job();
	assert(!doodle_load(&after, "collection") && after.blocked);
	fail_read = false;
	script_at = 0;
	assert(doodle_page_input(KEY_TOUCH, "collection", &page) == KEY_TOUCH && !doodle_pencil_shown());
	doodle_seg seg;
	assert(doodle_pen(&after, DOODLE_SOFT, 50, 40, true, &seg));
	assert(!doodle_save(&after));
	assert(doodle_undo(&after) && !doodle_save(&after));
	doodle_init(&after, "collection");   /* stale negative listing */
	assert(doodle_pen(&after, DOODLE_SOFT, 50, 40, true, &seg) && !doodle_save(&after));
	assert(doodle_undo(&after) && !doodle_save(&after));
	assert(doodle_load(&after, "collection") && !memcmp(original.file, after.file, sizeof(after.file)));
	doodle_release_menu();

	puts("PASS doodle async_shelf: 0 main-thread SD before first frame, persistent index, late ink, saved-drawing protection");
	return 0;
}
