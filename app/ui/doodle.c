/* Drawings on the notebook pages, the app's part (doodle.h): the shown page's drawing in a layer of two A8 textures in
 * linear memory (the CPU writes them there and flushes; never VRAM), the pencil in the sheet's corner, and drawing:
 * a loop of its own over the page, so a tap while drawing can never reach the page's rows. Its look is
 * components/doodle.inc. Nothing here runs in a game: pause pages, questions, warnings and the keyboard never name a
 * page. Every allocation that fails leaves the page as it is, without its drawing or its pencil. */
#include <stdlib.h>
#include <string.h>
#include <3ds.h>
#include <citro2d.h>
#include "cold_code.h"
#include "doodle.h"
#include "app_input.h"
#include "app_log.h"
#include "input_transport.h"
#include "page_turn.h"
#include "theme.h"
#include "ui.h"
#include "ui_card_internal.h"
#include "ui_style.h"
#include "uisound.h"
#include "bb_memprobe.h"
#include "devtools.h"
BB_MENU_OBJECT_TEXT_CONST;

enum { TRAY_SOFT = DOODLE_TAB_SOFT, TRAY_SHARP = DOODLE_TAB_SHARP, TRAY_ERASER = DOODLE_TAB_ERASER, TRAY_UNDO = DOODLE_TAB_UNDO,
       TRAY_DONE = DOODLE_TAB_DONE, TRAY_TABS = DOODLE_TABS };

typedef struct {
	doodle_t *d;                   // the shown page's drawing (heap), NULL when none is held
	char key[DOODLE_KEY_MAX];      // the page it belongs to ("" none)
	C3D_Tex tex[2];                // the layer: 256 + 64 columns, 256 rows (200 used)
	bool tex_ok, has_ink;          // the textures exist; the layer holds pencil
	bool ready;                    // key's drawing is in the layer (or proved absent): the pencil may show
	bool listed;                   // the folder has been listed once
	bool next;                     // the next shared paper draw shows the page (doodle_page_next), one draw only
	bool editing;
	int tool;
} doodle_state;
// The state lives on the heap from the first page that names itself until the menu closes: only this pointer is
// static (the late zeroed state has no room to spare in every build).
static doodle_state *state_p;
#define S (*state_p)
static bool state(void)
{
	if (state_p) return true;
	doodle_set_memory(linearAlloc, linearFree);   // the state, the strokes and the listing: linear, beside the layer
	if (!(state_p = doodle_alloc(sizeof(*state_p)))) return false;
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
	if (S.tex_ok) return true;
	if (!C3D_TexInit(&S.tex[0], UI_DOODLE_TILE_W, UI_DOODLE_TEX_H, GPU_A8)) return false;
	if (!C3D_TexInit(&S.tex[1], UI_DOODLE_TILE2_W, UI_DOODLE_TEX_H, GPU_A8)) { C3D_TexDelete(&S.tex[0]); return false; }
	for (int t = 0; t < 2; t++) {
		C3D_TexSetFilter(&S.tex[t], GPU_LINEAR, GPU_LINEAR);
		C3D_TexSetWrap(&S.tex[t], GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	}
	S.tex_ok = true;
	return true;
}
static void layer_clear(void);
static bool tex_new(void)   // new textures start as clean paper
{
	const bool had = S.tex_ok;
	if (!tex_make()) return false;
	if (!had) layer_clear();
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

static bool memory_ok(void) { return doodle_memory_ok((uint32_t)bb_mem_heap_largest(), (uint32_t)linearSpaceFree()); }

// Keeps (or makes) what drawing on this page needs: the drawing in memory and the layer's textures.
static bool hold(void)
{
	if (S.d && S.tex_ok) return true;
	if (!memory_ok()) return false;
	if (!S.d) {
		if (!(S.d = doodle_alloc(sizeof(*S.d)))) return false;
		doodle_init(S.d, S.key);
	}
	if (!tex_new()) { doodle_release_block(S.d); S.d = NULL; return false; }
	return true;
}
static void drop(void)
{
	tex_free();
	doodle_release_block(S.d);
	S.d = NULL;
	S.has_ink = false;
}

// The page changed: its drawing is read now, between frames (one file of 8 KiB; pages without one never touch the
// SD card once the folder was listed). The pencil shows only when drawing could start here.
static void page_open(const char *page)
{
	char key[DOODLE_KEY_MAX];
	doodle_key_norm(page, key);
	if (!strcmp(S.key, key)) return;   // this page was opened already (even when it could not be shown)
	memcpy(S.key, key, sizeof(key));
	S.ready = false;
	if (!S.listed) { doodle_index_scan(); S.listed = true; }
	if (!doodle_index_maybe(key)) {
		if (S.d) doodle_init(S.d, key);
		if (S.tex_ok && S.has_ink) layer_clear();
		S.ready = true;   // nothing to read; the memory is checked when the pencil is tapped
		return;
	}
	if (!hold()) { drop(); return; }   // no room: no drawing shown, no pencil
	if (!doodle_load(S.d, key)) doodle_init(S.d, key);
	layer_render();
	S.ready = true;
}

void doodle_page_next(void) { if (state_p) S.next = true; }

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
	doodle_index_free();
	if (!state_p || S.editing) return;
	drop();
	doodle_release_block(state_p);   // listed again next time: the folder may change meanwhile
	state_p = NULL;
}

// ---------------------------------------------------------------- drawing on the page
typedef struct { const doodle_page_draw *page; } page_draw;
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

static void erase_page(page_draw *p)
{
	if (!gpu_ok()) return;
	static const char *const answers[] = { "Erase", "Keep" };
	if (ui_confirm_pick_n_page("Erase this page's drawing?", "", answers, 2, 1,
	                           PAGE_DRAWINGS_ERASE_OPEN, PAGE_DRAWINGS_ERASE_BACK) != 0) { wait_release(p); return; }
	doodle_clear(S.d);
	layer_clear();
	erase_sound();
	wait_release(p);
}

static void undo(void)
{
	if (!doodle_undo(S.d)) return;
	layer_render();
	sfx_play(SFX_BACK);
}

static void edit(page_draw *p)
{
	if (!S.ready) return;
	ui_page_navigate(PAGE_DRAWINGS_ENTER);   // free an incoming turn's pictures before taking the pencil's memory
	if (!hold()) { tell("Not enough memory to draw here"); return; }
	static const doodle_keys keys = { KEY_TOUCH, KEY_B, KEY_Y, KEY_L, KEY_R };
	doodle_editor e;
	doodle_editor_open(&e);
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
		bool first;
		const int act = doodle_editor_step(&e, &keys, input_keys_down(), input_keys_held(), c.x, c.y, &first);
		S.tool = e.tool;
		if (e.lift) doodle_pen_up(S.d);
		if (act == DOODLE_DO_DONE) { wait_release(p); break; }
		if (act == DOODLE_DO_UNDO) undo();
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
	log_printf("doodle: %u drawing frames, worst %u us (%u pixels looked at), heap largest %uK, linear %uK\n", draws,
		(unsigned)(worst / (SYSCLOCK_ARM11 / 1000000)), worst_px, (unsigned)(bb_mem_heap_largest() / 1024),
		(unsigned)(linearSpaceFree() / 1024));
	if (S.d->changed && !doodle_save(S.d)) {   // the strokes stay in memory: the next Done tries again
		log_printf("doodle: %s not saved\n", S.key);
		tell("Drawing not saved");
	}
	if (gpu_ok()) sfx_play(SFX_BACK);
}

u32 doodle_page_input(u32 keys, const char *key, const doodle_page_draw *page)
{
	if (!key || !doodle_store_ready()) { if (state_p) { S.ready = false; S.key[0] = 0; S.next = false; } return keys; }
	if (!state()) return keys;   // no memory: the page as it is, no drawing, no pencil
	page_open(key);
	if (!(keys & KEY_TOUCH) || !S.ready || !page || !page->bottom) return keys;
	const input_contact_t c = input_contact();
	if (!doodle_pencil_hit(c.x, c.y)) return keys;
	page_draw p = { page };
	edit(&p);
	if (gpu_ok()) input_poll();   // the keys that ended drawing act nowhere else
	return 0;
}

void doodle_clear_all_ask(bool show_game)
{
	if (!doodle_store_ready() || !state()) return;
	if (!S.listed) { doodle_index_scan(); S.listed = true; }
	const int n = doodle_index_count();
	if (!gpu_ok()) return;
	if (n == 0) { ui_confirm_ok("No drawings", "", show_game); return; }
	static const char *const answers[] = { "Erase all", "Keep" };
	if (ui_confirm_pick_n("Erase every drawing?", "", answers, 2, 1) != 0) return;
	doodle_clear_all();
	if (S.d) doodle_init(S.d, S.key);
	if (S.tex_ok) layer_clear();
	erase_sound();
}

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

#include "components/doodle.inc"
