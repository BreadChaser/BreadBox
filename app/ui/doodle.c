/* Drawings on the notebook pages, the app's part (doodle.h): the shown page's drawing in a layer of two A8 textures in
 * linear memory (the CPU writes them there and flushes; never VRAM), the pencil in the sheet's corner, and drawing:
 * a loop of its own over the page, so a tap while drawing can never reach the page's rows. Its look is
 * components/doodle.inc. Nothing here runs in a game: pause pages, questions, warnings and the keyboard never name a
 * page. Every allocation that fails leaves the page as it is, without its drawing or its pencil. */
#include <stdlib.h>
#include <string.h>
#include "question_text.h"
#include <3ds.h>
#include <citro2d.h>
#include "cold_code.h"
#include "doodle.h"
#include "covers.h"
#include "app_input.h"
#include "app_log.h"
#include "input_transport.h"
#include "page_turn.h"
#include "theme.h"
#include "r15_screens.h"
#include "ui.h"
#include "ui_card_internal.h"
#include "ui_style.h"
#include "uisound.h"
#include "bb_memprobe.h"
#include "devtools.h"
#include "room_workers.h"
BB_MENU_OBJECT_TEXT_CONST;

enum { TRAY_SOFT = DOODLE_TAB_SOFT, TRAY_SHARP = DOODLE_TAB_SHARP, TRAY_ERASER = DOODLE_TAB_ERASER, TRAY_UNDO = DOODLE_TAB_UNDO,
       TRAY_DONE = DOODLE_TAB_DONE, TRAY_TABS = DOODLE_TABS };

typedef struct {
	doodle_t *d;                   // the shown page's drawing (heap), NULL when none is held
	char key[DOODLE_KEY_MAX];      // the page it belongs to ("" none)
	C3D_Tex tex[2];                // the layer: 256 + 64 columns, 256 rows (200 used)
	bool tex_ok, has_ink;          // the textures exist; the layer holds pencil
	bool ready;                    // key's drawing is in the layer (or proved absent): the pencil may show
	bool pending;                  // off-main-thread scan/load is still owed for S.key
	bool next;                     // the next shared paper draw shows the page (doodle_page_next), one draw only
	bool editing;
	int tool;
} doodle_state;

#ifdef __arm__
#include "bb_index.h"
#else
extern bool bb_index_defer_visible(void (*fn)(void *), void *arg) __attribute__((weak));
extern bool bb_index_cancelled(void) __attribute__((weak));
static void *heap_alloc(size_t n) { return calloc(1, n); }
#endif

typedef bb_doodle_job doodle_job;

// The state lives in linear memory from the first page that names itself until the screen closes; only this small
// record stays static (the late zeroed state has no room to spare in every build).
// Ownership: while D.work != NULL, the worker thread owns doodle_store's index_hash.
static struct {
	doodle_state *state;
	doodle_job *work;
	unsigned gen;
} D;
#define state_p (D.state)
#define S (*D.state)
static void cancel(void)
{
	D.gen++;
	if (state_p) S.pending = false;
}
static bool state(void)
{
	if (state_p) return true;
#ifndef __arm__
	doodle_set_memory(heap_alloc, free);   // host faults.c counts calloc/free
#endif
	if (!(state_p = linearAlloc(sizeof(*state_p)))) return false;
	memset(state_p, 0, sizeof(*state_p));
	return true;
}

static const u16 tile_w[2] = { UI_DOODLE_TILE_W, UI_DOODLE_TILE2_W };

static inline u32 texel(u32 x, u32 y, u32 w)   // 8x8 tiles, Morton order inside each (rows top down)
{
	return (((y >> 3) * (w >> 3) + (x >> 3)) << 6) |
		(x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3);
}
static u8 *texel_at(int x, int y)
{
	const int t = x >= UI_DOODLE_TILE_W;
	return (u8 *)S.tex[t].data + texel((u32)(x - t * UI_DOODLE_TILE_W), (u32)y, tile_w[t]);
}
static u8 layer_get(void *ctx, int x, int y) { (void)ctx; return *texel_at(x, y); }
static void layer_set(void *ctx, int x, int y, u8 v) { (void)ctx; *texel_at(x, y) = v; if (v) S.has_ink = true; }
static doodle_raster raster(void) { return (doodle_raster){ layer_get, layer_set, NULL, DOODLE_W, DOODLE_H, -1, -1, 0 }; }

// The rows a change touched, written back from the CPU's cache so the GPU reads them (whole 8-row tile rows).
static void layer_flush(const doodle_raster *r)
{
	if (r->x1 < r->x0) return;
	for (int t = 0; t < 2; t++) {
		const int left = t * UI_DOODLE_TILE_W, right = left + tile_w[t] - 1;
		if (r->x1 < left || r->x0 > right) continue;
		const u32 row = (u32)tile_w[t] * 8, from = (u32)(r->y0 >> 3) * row, to = (u32)((r->y1 >> 3) + 1) * row;
		svcStoreProcessDataCache(CUR_PROCESS_HANDLE, (u32)S.tex[t].data + from, to - from);
	}
}

static void tex_free(void)
{
	if (!S.tex_ok) return;
	C3D_TexDelete(&S.tex[0]);
	C3D_TexDelete(&S.tex[1]);
	S.tex_ok = false;
}
static bool tex_make(void)
{
	for (int t = 0; t < 2; t++) {
		if (!C3D_TexInit(&S.tex[t], tile_w[t], UI_DOODLE_TEX_H, GPU_A8)) {
			if (t) C3D_TexDelete(&S.tex[0]);
			return false;
		}
		C3D_TexSetFilter(&S.tex[t], GPU_LINEAR, GPU_LINEAR);
		C3D_TexSetWrap(&S.tex[t], GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	}
	S.tex_ok = true;
	return true;
}
static void layer_clear(void)
{
	for (int t = 0; t < 2; t++) {
		memset(S.tex[t].data, 0, S.tex[t].size);
		svcStoreProcessDataCache(CUR_PROCESS_HANDLE, (u32)S.tex[t].data, S.tex[t].size);
	}
	S.has_ink = false;
}
static void layer_render(void)
{
	layer_clear();
	doodle_raster r = raster();
	doodle_render(&r, S.d);
	layer_flush(&r);
}

static bool memory_ok(void)
{
	// linear memory short, the heap not: an open shelf's spine logos make room (already painted)
	const uint32_t heap = (uint32_t)bb_mem_heap_largest();
	if (doodle_memory_ok(heap, (uint32_t)linearSpaceFree())) return true;
	if (!doodle_memory_ok(heap, DOODLE_LINEAR_WANT)) return false;
	covers_spine_trim(DOODLE_LINEAR_WANT);
	return doodle_memory_ok(heap, (uint32_t)linearSpaceFree());
}

// Keeps (or makes) what drawing on this page needs: the drawing in memory and the layer's textures.
static bool hold(void)
{
	if (S.d && S.tex_ok) return true;
	if (!memory_ok()) return false;
	if (!S.d) {
		if (!(S.d = linearAlloc(sizeof(*S.d)))) return false;
		doodle_init(S.d, S.key);
	}
	if (!S.tex_ok) {
		if (!tex_make()) { linearFree(S.d); S.d = NULL; return false; }
		layer_clear();
	}
	return true;
}
static void drop(void)
{
	tex_free();
#ifndef __arm__
	if (S.d)
#endif
	linearFree(S.d);
	S.d = NULL;
	S.has_ink = false;
	covers_spine_trim(0);   // the logos may come back
}

#if !(defined(__arm__) && defined(BB_HOME_IMAGE_BUILD))
static bool load_cancelled(void)
{
#ifdef __arm__
	return bb_index_cancelled();
#else
	return bb_index_cancelled && bb_index_cancelled();
#endif
}

static void load_worker(void *arg)
{
	doodle_job *j = arg;
	int st = -1;
	if (!load_cancelled()) {
		if (doodle_index_count() < 0) doodle_index_scan();
		st = 1 + (doodle_index_maybe(j->key) && doodle_load(&j->d, j->key));
		if (j->d.blocked) st = -2;
		if (load_cancelled()) st = -1;
	}
	__atomic_store_n(&j->st, st, __ATOMIC_RELEASE);
}
#endif

static void load_poll(bool wait)
{
	doodle_job *j = D.work;
	if (!j) return;
	int st;
	while (!(st = __atomic_load_n(&j->st, __ATOMIC_ACQUIRE))) {
#ifdef __arm__
		if (!wait) return;
		svcSleepThread(1000000LL);
#else
		(void)wait;
		return;
#endif
	}
	D.work = NULL;
	if (state_p && j->gen == D.gen && st != -1) {
		S.pending = false;
		S.ready = st > 0;
		if (st > 1) {
			if (hold()) { *S.d = j->d; layer_render(); }
			else { drop(); S.ready = false; }
		}
	}
	free(j);
}

// The page changed: defer SD scan/load off the main menu thread so the shelf's first frame never waits on SD.
static void page_open(const char *page)
{
	char key[DOODLE_KEY_MAX];
	doodle_key_norm(page, key);
	if (strcmp(S.key, key)) {
		strcpy(S.key, key);
		cancel();
		if (S.d) doodle_init(S.d, key);
		if (S.has_ink) layer_clear();
#ifndef __arm__
		if (!bb_index_defer_visible) {
			S.ready = false;
			if (doodle_index_count() < 0) doodle_index_scan();
			if (!doodle_index_maybe(key)) { S.ready = true; return; }
			if (!hold()) { drop(); return; }
			if (!doodle_load(S.d, key) && S.d->blocked) return;
			layer_render();
			S.ready = true;
			return;
		}
#endif
		S.ready = false;
		S.pending = true;
	}
	if (!S.pending || D.work) return;
	if (!doodle_index_maybe(S.key)) { S.pending = false; S.ready = true; return; }
	doodle_job *j = calloc(1, sizeof(*j));
	if (!j) return;
	j->gen = D.gen;
	strcpy(j->key, S.key);
#if defined(__arm__) && defined(BB_HOME_IMAGE_BUILD)
	if (bb_doodle_load_defer(j)) D.work = j;
	else free(j);
#else
	if (bb_index_defer_visible(load_worker, j)) D.work = j;
	else free(j);
#endif
}

void doodle_page_next(void)
{
	if (!state_p) return;
	S.next = true;
	// Only a page with ink needs holes in the depth of its glyphs and icons.
	// The bottom scene has begun. doodle_layer flushes the paper before restoring.
	if (S.ready && S.tex_ok && S.has_ink) C3D_AlphaTest(true, GPU_GREATER, 0);
}

// 1 while the shown page is ready for its pencil (the layer draws it on the page's next paper draw). The Round 15
// screens ask through io (doodle_pencil_shown) and keep their headers and slot pills clear of where it stands.
int doodle_pencil_shown(void) { return state_p && S.ready; }

// The shared paper's call (ui_card.c, the list look): this draw belongs to the page named in the input step.
static bool take_page(void)
{
	if (!state_p) return false;
	const bool named = S.next;
	S.next = false;
	return named && S.ready;
}

void doodle_release(void)
{
	cancel();
	load_poll(false);
	if (!state_p || S.editing) return;
	drop();
	linearFree(state_p);   // index_hash stays across shelf visits; freed on menu release
	state_p = NULL;
}

void doodle_release_menu(void)
{
	doodle_release();
	load_poll(true);
	doodle_index_free();
}

// ---------------------------------------------------------------- drawing on the page
typedef struct { const doodle_page_draw *page; unsigned earlier; } page_draw;
static void tray_draw(int tool);
// The frame calls both screens with the same pointer: each wrapper hands the page its own.
static void editor_top(void *ud)
{
	const doodle_page_draw *p = ((const page_draw *)ud)->page;
	p->top(p->ud);
}
static void editor_bottom(void *ud)
{
	const doodle_page_draw *p = ((const page_draw *)ud)->page;
	p->bottom(p->ud);
	tray_draw(S.tool);
}

// The GPU may be used now: the app is running and holds it (HOME, sleep and a closing app take it away).
static bool gpu_ok(void) { return aptMainLoop() && gspHasGpuRight(); }

static void present(page_draw *p)
{
	if (!gspHasGpuRight()) return;
	const doodle_page_draw *d = p->page;
	if (d->frame) d->frame(d->ud, true);
	ui_begin();
	ui_page_present(false, d->top ? editor_top : NULL, editor_bottom, p);
	if (d->frame) d->frame(d->ud, false);
}

// A short message as a question with one answer, only while the GPU is ours (never drawn between frames).
static void tell(const char *title)
{
	if (gpu_ok()) ui_confirm_ok(title, "", false);
}

// The paper the pencil may touch: the Room's sheet, or the whole page above the bar in the list looks.
static void canvas_point(int px, int py, float *x, float *y)
{
#ifdef __3DS__
	r15_frame_geo frame;
	r15_rect cv;
	r15_frame_active(&frame);
	r15_canvas_layout(&frame, &cv);
	float clamped_x = fminf(fmaxf((float)px, cv.x), cv.x + cv.w);
	float clamped_y = fminf(fmaxf((float)py, cv.y), cv.y + cv.h);
	*x = fminf(fmaxf(clamped_x, 0.0f), (float)(DOODLE_W - 1));
	*y = fminf(fmaxf(clamped_y, 0.0f), (float)(DOODLE_H - 1));
#else
	touchPosition t = { (u16)px, (u16)py };
	if (theme_is_room()) {
		const float a = -ui_card_tilt(), mx = UI_CARD_X + UI_CARD_W / 2.0f, my = UI_CARD_Y + UI_CARD_H / 2.0f;
		const float dx = t.px - mx, dy = t.py - my;
		*x = mx + dx * cosf(a) - dy * sinf(a);
		*y = my + dx * sinf(a) + dy * cosf(a);
		*x = fminf(fmaxf(*x, UI_CARD_X + UI_DOODLE_INSET), UI_CARD_X + UI_CARD_W - UI_DOODLE_INSET);
		*y = fminf(fmaxf(*y, UI_CARD_Y + UI_DOODLE_INSET), UI_CARD_Y + UI_CARD_H - UI_DOODLE_INSET);
	} else {
		*x = (float)t.px;
		*y = fminf((float)t.py, BAR_TOP - UI_DOODLE_INSET);
	}
#endif
}

// Where the pencil stands on this screen: inside the content pane's top-right edge, clear of both the border
// and whichever side carries the rail. The tap box is the same around it.
static void doodle_pencil_pos(float *cx, float *cy)
{
	r15_frame_geo frame;
	r15_frame_active(&frame);
	*cy = UI_DOODLE_PEN_CY;
	*cx = frame.content.w > 0.0f
		? frame.content.x + frame.content.w - UI_DOODLE_PEN_RIGHT_INSET
		: UI_DOODLE_PEN_CX;
}
static bool pencil_tap(int x, int y)
{
	float cx, cy;
	doodle_pencil_pos(&cx, &cy);
	return fabsf((float)x - cx) <= UI_DOODLE_PEN_HIT_X && fabsf((float)y - cy) <= UI_DOODLE_PEN_HIT_Y;
}

#define GPU_AWAY_SLEEP_NS 10000000LL   // HOME or sleep took the GPU: look again in 10 ms (shelf.c does the same)
static void wait_release(page_draw *p)
{
	while (aptMainLoop()) {
		if (!gspHasGpuRight()) { svcSleepThread(GPU_AWAY_SLEEP_NS); continue; }
		if (dev_tick(false)) return;
		input_poll();
		if (!(input_keys_held() & KEY_TOUCH)) return;
		present(p);
	}
}

static void erase_sound(void)
{
	sfx_cancel();   // use Toss for the erase itself and let the closing page play its own sound
	sfx_now(SFX_TOSS);
}

static bool confirm_erase(page_draw *p, bool undoing)
{
	if (!gpu_ok()) return false;
	const char *answers[] = { undoing ? "Undo" : Q_ERASE, Q_KEEP };
	bool yes = ui_confirm_pick_n_page(Q_ERASE_PAGE_TITLE, "", answers, 2, 1,
	                                PAGE_DRAWINGS_ERASE_OPEN, PAGE_DRAWINGS_ERASE_BACK) == 0;
	wait_release(p);
	if (yes) p->earlier = 0;   // this visit may now reach strokes present when the pencil opened
	return yes;
}

static void erase_page(page_draw *p)
{
	if (!confirm_erase(p, false)) return;
	doodle_clear(S.d);
	layer_clear();
	erase_sound();
}

static void undo(page_draw *p)
{
	if (p->earlier && S.d->strokes <= p->earlier && !confirm_erase(p, true)) return;
	if (!doodle_undo(S.d)) return;
	layer_render();
	sfx_play(SFX_BACK);
}

static void edit(page_draw *p)
{
	ui_page_navigate(PAGE_DRAWINGS_ENTER);   // free an incoming turn's pictures before taking the pencil's memory
	if (!hold()) { covers_spine_trim(0); tell("Not enough memory to draw here"); return; }   // the logos may come back
	static const doodle_keys keys = { KEY_TOUCH, KEY_B, KEY_Y, KEY_L, KEY_R, KEY_X };
	doodle_editor e;
	doodle_editor_open(&e);
	p->earlier = S.d->strokes;
	S.editing = true;
	sfx_new_frame();
	sfx_play(SFX_SELECT);
	u64 worst = 0;            // the costliest frame's drawing (pen, brush, flush), for the log at the end
	unsigned worst_px = 0, draws = 0;
	while (aptMainLoop()) {
		if (!gspHasGpuRight()) { svcSleepThread(GPU_AWAY_SLEEP_NS); continue; }
		// the dev remote: answered while drawing; a screen or a game it asks for ends drawing (saved first)
		if (dev_tick(false) || dev_ui_pending() || dev_transition()) break;
		input_poll();
		sfx_flush();
		sfx_new_frame();
		const input_contact_t c = input_contact();
		u32 down = input_keys_down();
		u32 held = input_keys_held();
		int step_x = c.x, step_y = c.y;
#ifdef __3DS__
		r15_frame_geo r15_f;
		r15_frame_active(&r15_f);
		if (((down | held) & KEY_TOUCH) && r15_rect_contains(&r15_f.rail, (float)c.x, (float)c.y)) {
			if (down & KEY_TOUCH) {
				_Static_assert((int)TRAY_SOFT == (int)R15_DOODLE_TOOL_SOFT && (int)TRAY_SHARP == (int)R15_DOODLE_TOOL_FINE &&
				               (int)TRAY_ERASER == (int)R15_DOODLE_TOOL_ERASER, "doodle tool ids match r15");
				int rh = r15_doodle_touch_dispatch(e.tool, !doodle_empty(S.d), S.has_ink, false, (float)c.x, (float)c.y);
				if ((unsigned)rh < 3) { S.tool = e.tool = rh; sfx_play(SFX_TAB); }
				else if (rh == 3) undo(p);
				else if (rh == 4) { erase_page(p); if (!aptMainLoop()) break; }
				else if (rh == 5) goto done_release;
			}
			doodle_pen_up(S.d);
			present(p);
			continue;
		}
		// A tap on the pencil itself puts it down: drawing ends here, the page stays as it is.
		if ((down & KEY_TOUCH) && pencil_tap(c.x, c.y)) goto done_release;
		if (step_y >= DOODLE_H) step_y = DOODLE_H - 1;
#endif
		bool first;
		const int act = doodle_editor_step(&e, &keys, down, held, step_x, step_y, &first);
		S.tool = e.tool;
		if (e.lift) doodle_pen_up(S.d);
		if (act == DOODLE_DO_DONE) { done_release: wait_release(p); break; }
		if (act == DOODLE_DO_UNDO) undo(p);
		else if (act == DOODLE_DO_TOOL) sfx_play(SFX_TAB);
		else if (act == DOODLE_DO_ERASE_PAGE) { erase_page(p); if (!aptMainLoop()) break; }
		else if (act == DOODLE_DO_DRAW) {
			float x, y;
			canvas_point(c.x, c.y, &x, &y);
			doodle_seg seg;
			const u64 t0 = svcGetSystemTick();
			if (doodle_pen(S.d, e.tool, x, y, first, &seg)) {
				doodle_raster r = raster();
				doodle_stamp(&r, &seg);
				layer_flush(&r);
				if (r.visited > worst_px) worst_px = r.visited;
			}
			const u64 spent = svcGetSystemTick() - t0;
			if (spent > worst) worst = spent;
			draws++;
		}
		present(p);
	}
	doodle_pen_up(S.d);
	S.editing = false;
	ui_page_navigate(PAGE_DRAWINGS_DONE);
	log_printf("doodle: %u frames, worst %u us, %u px, heap %uK, linear %uK\n", draws,
		(unsigned)(worst / (SYSCLOCK_ARM11 / 1000000)), worst_px, (unsigned)(bb_mem_heap_largest() / 1024),
		(unsigned)(linearSpaceFree() / 1024));
	if (S.d->changed && (load_poll(true), !doodle_save(S.d))) {   // the strokes stay in memory: the next Done tries again
		log_printf("doodle: %s not saved\n", S.key);
		tell("Drawing not saved");
	}
	if (gpu_ok()) sfx_play(SFX_BACK);
}

u32 doodle_page_input(u32 keys, const char *key, const doodle_page_draw *page)
{
	load_poll(false);
	if (!key || !doodle_store_ready()) {
		cancel();
		if (state_p) { S.ready = false; S.key[0] = 0; S.next = false; }
		return keys;
	}
	if (!state()) return keys;   // no memory: the page as it is, no drawing, no pencil
	page_open(key);
	if (!(keys & KEY_TOUCH) || !S.ready || !page || !page->bottom) return keys;
	const input_contact_t c = input_contact();
	if (!pencil_tap(c.x, c.y)) return keys;
	page_draw p = { .page = page };
	edit(&p);
	if (gpu_ok()) input_poll();   // the keys that ended drawing act nowhere else
	return 0;
}

void doodle_load_wait(void)
{
	load_poll(true);
}

void doodle_cleared(void)
{
	if (!state_p) return;
	if (S.d) doodle_init(S.d, S.key);
	if (S.tex_ok) layer_clear();
}

#ifndef BB_HOME_IMAGE_BUILD
void doodle_clear_all_ask(bool show_game)
{
	if (!doodle_store_ready() || !state()) return;
	load_poll(true);
	if (doodle_index_count() < 0) doodle_index_scan();
	const int n = doodle_index_count();
	if (!gpu_ok()) return;
	if (n == 0) { ui_confirm_ok("No drawings", "", show_game); return; }
	static const char *const answers[] = { Q_ERASE_ALL, Q_KEEP };
	if (ui_confirm_pick_n(Q_ERASE_ALL_TITLE, "", answers, 2, 1) != 0) return;
	doodle_clear_all();
	if (S.d) doodle_init(S.d, S.key);
	if (S.tex_ok) layer_clear();
	erase_sound();
}
#endif

#ifndef BB_HOME_IMAGE_BUILD
// The pages' names (their strings live here, in the layout's gaps).
static const char *const settings_pages[] = { "top", "customize", "hands", "systems", "system", "advanced", "collection", "about" };
const char *doodle_settings_name(char *out, size_t size, const char *game, int page, const char *system)
{
	const char *name = page >= 0 && page < (int)(sizeof(settings_pages) / sizeof(*settings_pages)) ? settings_pages[page] : "page";
	const char *sys = system ? system : "";
	if (game) snprintf(out, size, "game-settings/%s/%s%s%s", game, name, *sys ? "/" : "", sys);
	else snprintf(out, size, "settings/%s%s%s", name, *sys ? "/" : "", sys);
	return out;
}
const char *doodle_shelf_name(char *out, size_t size, bool room, bool systems, const char *game, const char *system)
{
	if (systems) return room ? "collection" : "shelf";
	if (room) { if (!game) return NULL; snprintf(out, size, "game/%s", game); }
	else snprintf(out, size, "shelf/%s", system ? system : "favorites");
	return out;
}
const char *doodle_clear_all_label(void) { return "Clear all drawings"; }
const char *doodle_clear_all_desc_key(void) { return "app.clear_drawings"; }
#endif

#include "components/doodle.inc"
