#include "shelf_scene_internal.h"
#include "spine_caps.h"
#include "spine_finish.h"
#include "ui_pause.h"
#include "ui_trace.h"
#include "look_style.h"
#include "scene.h"

// a render target must be in VRAM; the second atlas only if it fits
static void atlases_make(void)
{
	for (shelf_scene_state.atlases = 0; shelf_scene_state.atlases < ATLASES; shelf_scene_state.atlases++) {
		C3D_Tex *a = &shelf_scene_state.atlas[shelf_scene_state.atlases];
		if (!C3D_TexInitVRAM(a, ATLAS, ATLAS, GPU_RGB565)) break;
		C3D_TexSetFilter(a, GPU_LINEAR, GPU_LINEAR);
		C3D_TexSetWrap(a, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
		if (!(shelf_scene_state.atlas_rt[shelf_scene_state.atlases] = C3D_RenderTargetCreateFromTex(a, GPU_TEXFACE_2D, 0, -1))) { C3D_TexDelete(a); break; }
	}
}
// the case's back (not needed to run: without it the back is the cover, darker)
static void back_make(void)
{
	for (int size = 256; size >= 128 && !shelf_scene_case_back.rt; size /= 2) {
		if (!C3D_TexInitVRAM(&shelf_scene_case_back.tex, size, size, GPU_RGB565)) continue;
		C3D_TexSetFilter(&shelf_scene_case_back.tex, GPU_LINEAR, GPU_LINEAR);
		C3D_TexSetWrap(&shelf_scene_case_back.tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
		if ((shelf_scene_case_back.rt = C3D_RenderTargetCreateFromTex(&shelf_scene_case_back.tex, GPU_TEXFACE_2D, 0, -1))) shelf_scene_case_back.size = size;
		else C3D_TexDelete(&shelf_scene_case_back.tex);
	}
}
static void back_release(void);
BB_MENU_CODE bool shelf_scene_prepare_gpu_now(void)
{
	if (!scene_menu_may_build("shelf")) return false;   // not tried: made after the game
	shelf_scene_state.tried = true;
	u64 t0 = svcGetSystemTick();
	const char *step = "grain";
	if (!C3D_TexInit(&shelf_scene_state.grain, GRAIN_W, GRAIN_H, GPU_L8)) goto fail;
	shelf_scene_grain_start(&shelf_scene_state.grain);
	C3D_TexSetFilter(&shelf_scene_state.grain, GPU_LINEAR, GPU_LINEAR);
	C3D_TexSetWrap(&shelf_scene_state.grain, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	svcStoreProcessDataCache(CUR_PROCESS_HANDLE, (u32)shelf_scene_state.grain.data, shelf_scene_state.grain.size);
	step = "lights";
	if (!shelf_scene_radial(&shelf_scene_state.glow, false) || !shelf_scene_radial(&shelf_scene_state.dark, true)) goto fail;
	step = "spines";
	atlases_make();
	// the case's back in what is left (128 px: 256 costs the second atlas; made first and the atlases
	// deleted and made again when they did not fit, the first frame hung in Azahar)
	back_make();
	if (!shelf_scene_state.atlases) goto fail;
#ifndef BB_SHELF_FLAT_LOOK
	spine_finish_open();
#endif
	step = "far shelves";
	step = "text";
	shelf_scene_state.text = C2D_TextBufNew(1024);
	shelf_scene_state.cache = C2D_TextBufNew(2048);
	if (!shelf_scene_state.text || !shelf_scene_state.cache) goto fail;
	shelf_scene_state.cell_row = -1;
	shelf_scene_state.ready = true;
	log_printf("shelf: ready in %u ms (linear free %u KB, %d spine atlases, back %d px, VRAM free %u KB)\n",
		(unsigned)((svcGetSystemTick() - t0) / (SYSCLOCK_ARM11 / 1000)), (unsigned)(linearSpaceFree() / 1024), shelf_scene_state.atlases, shelf_scene_case_back.size,
		(unsigned)(vramSpaceFree() / 1024));
	return true;
fail:
	log_printf("shelf: %s failed (linear free %u KB)\n", step, (unsigned)(linearSpaceFree() / 1024));
	shelf_scene_release();
	shelf_scene_state.tried = true;
	return false;
}

bool shelf_scene_prepare(void) { return theme_room(theme()) && shelf_scene_prepare_gpu(); }

// The held case's back: no real back scans, so one is
// made in the style of the system's real ones for the chosen box: GBA the cover's colour with
// the system band, PS1 a dark insert with the spine strips; the title, two screens cut from the
// cover, blurb lines, a blank rating box. No codes, no numbers. One 256 x 256 render target
// (128 x 128 if VRAM is short), made at the start of a frame when the chosen box changes or its
// full-size cover arrives (~1-2 ms, once).
static void back_release(void)
{
	if (shelf_scene_case_back.rt) C3D_RenderTargetDelete(shelf_scene_case_back.rt);
	if (shelf_scene_case_back.tex.data) C3D_TexDelete(&shelf_scene_case_back.tex);
	memset(&shelf_scene_case_back, 0, sizeof(shelf_scene_case_back));
}
BB_MENU_CODE void shelf_scene_release(void)
{
	back_release();
	spine_caps_release();
#ifndef BB_SHELF_FLAT_LOOK
	spine_finish_close();
#endif
	for (int i = 0; i < ATLASES; i++) {
		if (shelf_scene_state.atlas_rt[i]) C3D_RenderTargetDelete(shelf_scene_state.atlas_rt[i]);
		if (shelf_scene_state.atlas[i].data) C3D_TexDelete(&shelf_scene_state.atlas[i]);
	}
	if (shelf_scene_state.cache) C2D_TextBufDelete(shelf_scene_state.cache);
	// grain_job owns CPU bytes: no wait for a cancelled/background read here.
	if (shelf_scene_state.grain.data) C3D_TexDelete(&shelf_scene_state.grain);
	if (shelf_scene_state.glow.data) C3D_TexDelete(&shelf_scene_state.glow);
	if (shelf_scene_state.dark.data) C3D_TexDelete(&shelf_scene_state.dark);
	for (int i = 0; i < LOGOS; i++) if (shelf_scene_state.logos[i].ok) C3D_TexDelete(&shelf_scene_state.logos[i].tex);
	if (shelf_scene_state.text) C2D_TextBufDelete(shelf_scene_state.text);
	memset(&shelf_scene_state, 0, sizeof(shelf_scene_state));
	shelf_scene_forget();   // released is a state: no view, no launch, cell_row -1, the camera seeded again
}

// ---------------------------------------------------------------- drawing primitives
static C2Di_Context *tex_mode(C3D_Tex *t, unsigned vertices)
{
	return scene_reserve(vertices, vertices / 4 * 6, C2DiF_Mode_ImageMult, t);
}
// 2D textured quad (TL, TR, BR, BL), texture rect in texture coords.
void shelf_scene_tquad(C3D_Tex *t, const float p[4][2], const float uv[4][2], const u32 c[4])
{
	C2Di_Context *ctx = tex_mode(t, 4);
	if (!ctx) return;
	C2Di_Vertex *v = scene_quad(ctx);   // order: 0 TL, 1 TR, 2 BL, 3 BR
	scene_vertex(&v[0], p[0][0], p[0][1], Z, uv[0][0], uv[0][1], 0, 1, c[0]);
	scene_vertex(&v[1], p[1][0], p[1][1], Z, uv[1][0], uv[1][1], 0, 1, c[1]);
	scene_vertex(&v[2], p[3][0], p[3][1], Z, uv[3][0], uv[3][1], 0, 1, c[3]);
	scene_vertex(&v[3], p[2][0], p[2][1], Z, uv[2][0], uv[2][1], 0, 1, c[2]);
}
void shelf_scene_solid4(const float p[4][2], const u32 c[4])
{
	C2Di_Context *ctx = scene_reserve(4, 6, C2DiF_Mode_Solid, NULL);
	if (!ctx) return;
	C2Di_Vertex *v = scene_quad(ctx);
	scene_vertex(&v[0], p[0][0], p[0][1], Z, 0, 0, 0, 0, c[0]);
	scene_vertex(&v[1], p[1][0], p[1][1], Z, 0, 0, 0, 0, c[1]);
	scene_vertex(&v[2], p[3][0], p[3][1], Z, 0, 0, 0, 0, c[3]);
	scene_vertex(&v[3], p[2][0], p[2][1], Z, 0, 0, 0, 0, c[2]);
}
static void tri(float ax, float ay, u32 a, float bx, float by, u32 b, float cx, float cy, u32 c)
{
	scene_solid_triangle(NULL, ax, ay, a, bx, by, b, cx, cy, c, Z);
}
static void poly(float (*p)[2], int n, u32 c0, u32 c1, float gx0, float gy0, float gx1, float gy1)
{
	float cx = 0, cy = 0;
	for (int i = 0; i < n; i++) { cx += p[i][0]; cy += p[i][1]; }
	cx /= n; cy /= n;
	float gx = gx1 - gx0, gy = gy1 - gy0, gl = gx * gx + gy * gy;
#define AT(x, y) shelf_scene_mix(c0, c1, gl > 0 ? clampf(((x) - gx0) * gx / gl + ((y) - gy0) * gy / gl, 0, 1) : 0)
	u32 cc = AT(cx, cy);
	for (int i = 0; i < n; i++) {
		int j = (i + 1) % n;
		tri(cx, cy, cc, p[i][0], p[i][1], AT(p[i][0], p[i][1]), p[j][0], p[j][1], AT(p[j][0], p[j][1]));
	}
#undef AT
}
static void sprite(C3D_Tex *t, float cx, float cy, float rx, float ry, u32 c)
{
	const float p[4][2] = { { cx - rx, cy - ry }, { cx + rx, cy - ry }, { cx + rx, cy + ry }, { cx - rx, cy + ry } };
	const float uv[4][2] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } };
	const u32 cc[4] = { c, c, c, c };
	shelf_scene_tquad(t, p, uv, cc);
}

// Parsed text kept from frame to frame: the card and the plates change rarely,
// so most frames only draw their glyphs. Long one-off strings use R.text.
const C2D_Text *shelf_scene_text_get(const char *s, C2D_Text *tmp)
{
	if (!shelf_scene_state.cache || !s || !*s) return NULL;
	size_t n = strlen(s);
	if (n >= sizeof(shelf_scene_state.tc[0].s)) {
		if (!C2D_TextFontParse(tmp, NULL, shelf_scene_state.text, s)) return NULL;
		C2D_TextOptimize(tmp);
		return tmp;
	}
	u32 h = hashc(s);
	for (int i = 0; i < shelf_scene_state.tcn; i++)
		if (shelf_scene_state.tc[i].hash == h && !strcmp(shelf_scene_state.tc[i].s, s)) return &shelf_scene_state.tc[i].t;
	if (shelf_scene_state.tcn == TEXT_CACHE || !C2D_TextFontParse(&shelf_scene_state.tc[shelf_scene_state.tcn].t, NULL, shelf_scene_state.cache, s)) {
		C2D_TextBufClear(shelf_scene_state.cache);
		shelf_scene_state.tcn = 0;
		if (!C2D_TextFontParse(&shelf_scene_state.tc[0].t, NULL, shelf_scene_state.cache, s)) return NULL;
	}
	C2D_TextOptimize(&shelf_scene_state.tc[shelf_scene_state.tcn].t);
	shelf_scene_state.tc[shelf_scene_state.tcn].hash = h;
	memcpy(shelf_scene_state.tc[shelf_scene_state.tcn].s, s, n + 1);
	return &shelf_scene_state.tc[shelf_scene_state.tcn++].t;
}
// y is the text's baseline: the room's 3D labels were placed with .82 of their size; on ruled paper (between
// card_begin and card_end) the loaded font's own baseline (UI_PAPER_TOP), so the letters stand on the ruled lines
static bool text_on_paper;
void shelf_scene_text_at(float x, float y, float px, u32 c, u32 flags, const char *s)
{
	C2D_Text tmp;
	const C2D_Text *t = shelf_scene_text_get(s, &tmp);
	float top = text_on_paper ? UI_PAPER_TOP(y, text_px(px)) : y - px * .82f;
	if (t) C2D_DrawText(t, C2D_WithColor | flags, x, top, Z, text_px(px), text_px(px), c);
}

// One line on the shared fit policy (ui_fit.h): px, or smaller down to min_px, then cut between whole characters
// with "..." (a long game name or path never turns into micro text). flags: 0 or C2D_AlignRight (x is the right edge).
static void text_fit_at(float x, float y, float width, float px, float min_px, u32 c, u32 flags, const char *s)
{
	float scale;
	const char *t = ui_fit_ex(NULL, s, text_px(px), text_px(min_px), width, &scale);
	if (t[0]) shelf_scene_text_at(x, y, scale / text_px(1), c, flags, t);
}
static void text_fit(float x, float y, float width, float px, float min_px, u32 c, const char *s) { text_fit_at(x, y, width, px, min_px, c, 0, s); }
// The shared card header's text (ui_card_header): one line, any font, at the scene's depth, parsed into the
// scene's own per-draw buffer (the shelf loop never clears the shared one ui_text_ex uses).
static void header_text(C2D_Font font, float x, float y, float size, u32 c, u32 flags, const char *s)
{
	C2D_Text t;
	C2D_TextBufClear(shelf_scene_state.text);
	if (!s || !*s || !C2D_TextFontParse(&t, font, shelf_scene_state.text, s)) return;
	C2D_TextOptimize(&t);
	C2D_DrawText(&t, C2D_WithColor | flags, x, y, Z, size, size, c);
}
// a card's header row: its title on the red rule (the pause and settings card's own routine and metrics)
static void card_title(const char *title, float width)
{
	ui_card_header(header_text, UI_ROOM_TEXT_X, UI_ROOM_TEXT_X + width, UI_ROOM_RULE_Y, title, NULL, shelf_scene_room->ink, with_alpha(shelf_scene_room->rule, 1));
}
// The longest head of s (bytes) that fits width at px: broken after a space when one fits, else between whole
// characters (a title without spaces, Japanese). 0 when s fits whole.
static size_t text_break(const char *s, float width, float px)
{
	if (text_w(px, s) <= width) return 0;
	char tmp[SHELF_TITLE + 8];
	size_t best = 0, best_space = 0, n = strlen(s);
	if (n >= sizeof(tmp)) n = sizeof(tmp) - 1;
	for (size_t i = 1; i <= n; i++) {
		if (i < n && ((unsigned char)s[i] & 0xc0) == 0x80) continue;
		memcpy(tmp, s, i); tmp[i] = 0;
		if (text_w(px, tmp) > width) break;
		best = i;
		if (i < n && s[i] == ' ') best_space = i;
	}
	return best_space ? best_space : best;
}
// Helper text over up to `lines` lines (broken at spaces, between characters if it must), the last one cut with
// "..." when the text is longer; returns the lines used.
static int text_lines(float x, float y, float step, float width, float px, int lines, u32 c, const char *s)
{
	char line[SHELF_TITLE + 8];
	int used = 0;
	while (*s && used < lines) {
		size_t cut = used + 1 < lines ? text_break(s, width, px) : 0;
		if (!cut) { text_fit(x, y + step * used++, width, px, UI_ROOM_MIN_PX, c, s); break; }
		ui_fit_copy(line, sizeof(line), s, cut);
		shelf_scene_text_at(x, y + step * used++, px, c, 0, line);
		s += cut;
		while (*s == ' ') s++;
	}
	return used;
}


static float uv_u(int r, float f) { return (shelf_scene_grain_region[r][0] + f * shelf_scene_grain_region[r][2]) / GRAIN_W; }
static float uv_v(int r, float f) { return 1 - (shelf_scene_grain_region[r][1] + f * shelf_scene_grain_region[r][3]) / GRAIN_H; }
// The shelf paints back to front: no depth buffer reads or writes (GPU fill time).
static void depth_off(bool off)
{
	C2D_Flush();
	if (off) C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	else C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
}
// ---------------------------------------------------------------- the desk (bottom screen)
static void desk(void)
{
 if(!theme_is_room()){rect(0,0,320,240,shelf_scene_room->desk);return;}
	// the desk grain twice, one above the other (no vertical stretch)
	for (int i = 0; i < 2; i++) {
		float y = i * 120;
		const float p[4][2] = { { 0, y }, { 320, y }, { 320, y + 120 }, { 0, y + 120 } };
		const float uv[4][2] = { { uv_u(G_DESK, 0), uv_v(G_DESK, 0) }, { uv_u(G_DESK, 1), uv_v(G_DESK, 0) },
			{ uv_u(G_DESK, 1), uv_v(G_DESK, 1) }, { uv_u(G_DESK, 0), uv_v(G_DESK, 1) } };
		const u32 c[4] = { shelf_scene_room->desk, shelf_scene_room->desk, shelf_scene_room->desk, shelf_scene_room->desk };
		shelf_scene_tquad(&shelf_scene_state.grain, p, uv, c);
	}
	sprite(&shelf_scene_state.glow, 70, 40, 260, 260, with_alpha(shelf_scene_room->light, .16f));
	sprite(&shelf_scene_state.dark, 120, 90, 330, 330, with_alpha(0xff000000, .5f));
}
// a paper card, turned by ang about its centre; the caller draws on it in card coordinates
static C3D_Mtx card_saved;
static void card_begin(float x, float y, float w, float h)
{
 C2D_ViewSave(&card_saved);
 C2D_ViewTranslate(UI_HEADER_LEFT-UI_ROOM_TEXT_X,y);
 text_on_paper=true;
 look_rule(UI_ROOM_TEXT_X,UI_ROOM_RULE_Y+UI_LOOK_HEAD_GAP,w-UI_ROOM_TEXT_X,UI_LOOK_HEAD_STROKE,UI_LOOK_HEAD_RULE_H);
 (void)x;(void)h;
}
static void card_end(void) { text_on_paper = false; C2D_ViewRestore(&card_saved); }
static void star(float x, float y, float r, u32 c)
{
	float p[10][2];
	for (int i = 0; i < 10; i++) {
		float a = -PI / 2 + i * PI / 5, rr = i % 2 ? r * .45f : r;
		p[i][0] = x + cosf(a) * rr; p[i][1] = y + sinf(a) * rr;
	}
	poly(p, 10, c, c, 0, 0, 0, 0);
}
static void stamp(float x, float y, float a)
{
	C2D_ViewSave(&shelf_scene_view_saved);
	C2D_ViewTranslate(x, y);
	C2D_ViewRotate(-.22f);
	u32 c = with_alpha(shelf_scene_room->stamp, a);
	float o[2][4] = { { -38, -12, 76, 24 }, { -34, -9, 68, 18 } };
	for (int k = 0; k < 2; k++) {
		float lw = k ? 1 : 2, X = o[k][0], Y = o[k][1], W = o[k][2], Hh = o[k][3];
		rect(X, Y, W, lw, c); rect(X, Y + Hh - lw, W, lw, c); rect(X, Y, lw, Hh, c); rect(X + W - lw, Y, lw, Hh, c);
	}
	shelf_scene_text_at(-6, 5, 11, c, C2D_AlignCenter, "FAVORITE");
	star(26, 1, 4, c);
	for (int i = 0; i < 40; i++) rect(-40 + rnd(i + 5) * 80, -14 + rnd(i + 9) * 28, 1.5f, 1.5f, with_alpha(shelf_scene_room->paper, .3f + rnd(i) * .5f));
	C2D_ViewRestore(&shelf_scene_view_saved);
}
#define strip_x shelf_scene_strip_position
static flist_t category_paper;
float shelf_scene_category_scroll(void){return category_paper.scroll;}

#if defined(BB_UI_FIXTURES) || defined(BB_UI_TRACE_HOST)
PSX3D_COLD void shelf_scene_library_targets(const shelf_view *v)
{
 int n=v->level==SHELF_ALL?v->nrows:v->rows[v->row].n;
 if(v->level==SHELF_ALL) {
  for(int i=0;i<n;i++)ui_trace_target(i,0,UI_ROOM_CARD_ROWS_Y+(int)((i-category_paper.scroll)*UI_CARD_ROW),320,UI_CARD_ROW);
 } else {
  const shelf_row *r=&v->rows[v->row];
  for(int i=0;i<n;i++) {
   float x=strip_x(r,r->box[i].x);
   int left=i?(int)ceilf((x+strip_x(r,r->box[i-1].x))/2):0;
   int right=i+1<n?(int)ceilf((x+strip_x(r,r->box[i+1].x))/2):320;
   ui_trace_target(i,left,UI_ROOM_SHELF_STRIP_Y,right-left,UI_ROOM_SHELF_STRIP_H);
  }
 }
}
#endif

static void shelf_bottom(const shelf_view *v);
void shelf_scene_bottom(const shelf_view *v)
{
	shelf_scene_room = theme_room(theme());
	if (!shelf_scene_room || !shelf_scene_prepare_gpu()) {   // a failed prepare releases: the view is set after it
		C2D_DrawRectSolid(0, 0, Z, 320, 240, theme()->surface);
		return;
	}
	shelf_scene_view = v;
	u64 t0 = svcGetSystemTick();
	C2D_TextBufClear(shelf_scene_state.text);
	shelf_bottom(v);
	u64 dt = svcGetSystemTick() - t0;
	shelf_scene_state.ticks[1] += dt;
	room_pace_add(ROOM_PACE_BOTTOM, dt);
	if (dt > shelf_scene_state.peak[1]) shelf_scene_state.peak[1] = dt;
	if (!shelf_scene_state.since) shelf_scene_state.since = t0;
	if (++shelf_scene_state.frames >= 300) {
		double ms = 1000.0 / SYSCLOCK_ARM11;
		C2Di_Context *ctx = C2Di_GetContext();
		log_printf("shelf: top %.2f ms per frame (peak %.2f, %s), bottom %.2f ms (peak %.2f), %u vertices, %u frames in %.1f s\n",
			shelf_scene_state.ticks[0] * ms / shelf_scene_state.frames, shelf_scene_state.peak[0] * ms, shelf_scene_state.eyes ? "both eyes" : "one eye", shelf_scene_state.ticks[1] * ms / shelf_scene_state.frames, shelf_scene_state.peak[1] * ms,
			(unsigned)ctx->vtxBufPos, (unsigned)shelf_scene_state.frames, (t0 - shelf_scene_state.since) * ms / 1000);
		shelf_scene_state.ticks[0] = shelf_scene_state.ticks[1] = shelf_scene_state.peak[0] = shelf_scene_state.peak[1] = 0;
		shelf_scene_state.frames = shelf_scene_state.eyes = 0;
		shelf_scene_state.since = t0;
	}
}

// a list row's highlight and pointer (the catalog, the place card's lists): the shared highlighter stroke behind the
// row's text from x0 to x1 (drawn out when the row becomes the selection; `site` tells the two lists apart), and
// the pointer at its capitals
static void list_mark(float y, float x0, float x1, int row, int site)
{
	static int marked = -1;
	static u64 since;
	u64 now = svcGetSystemTick();
	if (marked != site * 256 + row) { marked = site * 256 + row; since = now; }
	float progress = (float)(now - since) / SYSCLOCK_ARM11 / UI_MARK_DRAW_S;
	if (!theme_is_room()) { look_select(x0 - UI_ROOM_LIST_PAD, y - UI_PAPER_LINE + 1, x1 - x0 + UI_ROOM_LIST_PAD * 2, UI_PAPER_LINE, Z); return; }
	ui_mark_row(x0, x1, y, row, progress, 1, Z);
	float m = y - UI_PAPER_CAP / 2.0f;
	tri(UI_ROOM_TEXT_X - 16, m - 5, 0xff1c5a8a, UI_ROOM_TEXT_X - 8, m, 0xff1c5a8a, UI_ROOM_TEXT_X - 16, m + 5, 0xff1c5a8a);
}
// the width text_fit draws s at
static float text_fit_w(float width, float px, float min_px, const char *s)
{
	float scale;
	const char *t = ui_fit_ex(NULL, s, text_px(px), text_px(min_px), width, &scale);
	return t[0] ? ui_text_width(NULL, scale, t) : 0;
}
// an info row: the label from the left, its value right-aligned (the label keeps at least UI_ROOM_LABEL_MAX of
// the line when both are long; both are fitted at the floor and cut with "...")
static void info_row(float y, const char *l, const char *v, u32 c)
{
	const float tw = UI_ROOM_TEXT_R - UI_ROOM_TEXT_X;
	if (!v) { if (l) text_fit(UI_ROOM_TEXT_X, y, tw, UI_ROOM_LINE_PX, UI_ROOM_MIN_PX, c, l); return; }
	float lw = l ? text_w(UI_ROOM_LINE_PX, l) : 0, vw = text_w(UI_ROOM_VALUE_PX, v), room_v = tw - UI_ROOM_GAP - fminf(lw, tw * UI_ROOM_LABEL_MAX);
	if (vw > room_v) vw = room_v;
	if (l) text_fit(UI_ROOM_TEXT_X, y, tw - UI_ROOM_GAP - vw, UI_ROOM_LINE_PX, UI_ROOM_MIN_PX, c, l);
	text_fit_at(UI_ROOM_TEXT_R, y, vw, UI_ROOM_VALUE_PX, UI_ROOM_MIN_PX, c, C2D_AlignRight, v);
}
typedef struct {
 const shelf_view *view;
 ui_fit_line help[UI_ROOM_CARD_ROWS];
} category_sheet;

static void category_row(int i,void *ud,ui_card_row_t *row)
{
 const category_sheet *sheet=ud;
 const shelf_view *v=sheet->view;
 if(i>=v->nrows) {
  *row=(ui_card_row_t){.label=sheet->help[i-v->nrows]};
  return;
 }
 *row=(ui_card_row_t){.label=v->rows[i].name,.icon=v->rows[i].system?UI_ICON_NONE:UI_ICON_STAR};
}

static void category_card(const shelf_view *v)
{
 category_sheet sheet;
 sheet.view=v;
 const char *note=v->notice && v->t-v->notice_t<2.5f?v->notice:NULL;
 int rows=v->nrows, selected=rows?v->hsel:-1;
 char last[PATH_LEN + 32];
 if(!note && bb_unreadable_dir[0]) {
  char tail[24 * 4 + 8];
  ui_path_tail(tail,sizeof(tail),bb_unreadable_dir,24);
  snprintf(last, sizeof(last), "Can't read: %s", tail);
  note=last;
 }
 if(!v->total && rows<UI_ROOM_CARD_ROWS) {
  char where[96];
  ui_empty_help(where,sizeof(where),g_cfg.games_dir,true);
  const float width=UI_CARD_X+UI_CARD_W-UI_CARD_RIGHT-UI_CARD_TEXT_X-UI_CARD_NUDGE;
  rows+=ui_fit_lines(NULL,note?note:where,UI_CARD_ROW_SIZE,UI_CARD_ROW_SIZE,width,
                     UI_ROOM_CARD_ROWS-rows,sheet.help,NULL);
  note=NULL;
 }
 ui_card_t card={.title="Collection",.notice=note};
 ui_card_update(&category_paper,selected,rows);
 ui_card_draw(&category_paper,rows,selected,category_row,&sheet,&card);
}

static void shelf_game_art(void *ud)
{
 const shelf_view *v=ud;
 const shelf_row *row=&v->rows[v->row];
 shelf_card_title_draw(v,header_text);
 shelf_card_sketch(v);
 const bool letters=shelf_card_letters(v,header_text);
 const char *note=NULL;
 u32 ink=shelf_scene_room->ink_soft;
 if(v->notice && v->t-v->notice_t<2.5f){note=v->notice;ink=shelf_scene_room->rule;}
 else if(!letters) {
  bool out=v->pto==1 || v->pull>.002f;
  note=out?(shelf_scene_hands_open()?UI_HINT_LR_TURN:NULL):UI_HINT_LR_JUMP;
 }
 bool wrapped=shelf_card_details(v,header_text,note,ink);
 if(!wrapped && row->box[v->sel[v->row]].fav)
  stamp(UI_ROOM_CARD_STAMP_X,UI_ROOM_CARD_STAMP_Y,.82f);
}

static void shelf_bottom(const shelf_view *v)
{
 if(v->level==SHELF_ALL || !v->nrows) {
  category_card(v);
  return;
 }
 const shelf_row *row=&v->rows[v->row];
 if(!row->n)ui_room_card_text("Nothing here yet",NULL,"Games you star wait here for you.",0);
 else ui_room_card_art(NULL,shelf_game_art,(void *)v);   // the title too: shelf_card_title_draw, one line, scrolling when long
}

// The cold start (k 0..1): the room comes up out of the dark, the lamp first. The black cover has a
// lit disc round the floor lamp that grows until it holds the whole screen (10 x 6 quads of 40 px,
// each corner's alpha from its distance to the lamp).
void shelf_scene_intro(float k)
{
	if (k >= 1) return;
	const float lx = 150, ly = 62, soft = 150;
	float r = soft + 20 + ui_motion_ease(k) * 300;   // lit round the lamp from the first frame, the farthest corner (307 px from it) at the end
	float a[7][11];
	for (int j = 0; j < 7; j++)
		for (int i = 0; i < 11; i++) {
			float x = i * 40, y = j * 40, d = sqrtf((x - lx) * (x - lx) + (y - ly) * (y - ly));
			a[j][i] = clampf((d - (r - soft)) / soft, 0, 1);
		}
	for (int j = 0; j < 6; j++)
		for (int i = 0; i < 10; i++) {
			float x = i * 40, y = j * 40;
			const float p[4][2] = { { x, y }, { x + 40, y }, { x + 40, y + 40 }, { x, y + 40 } };
			u32 c[4] = { with_alpha(0xff000000, a[j][i]), with_alpha(0xff000000, a[j][i + 1]),
				with_alpha(0xff000000, a[j + 1][i + 1]), with_alpha(0xff000000, a[j + 1][i]) };
			shelf_scene_solid4(p, c);
		}
}

// The app's first picture, drawn as soon as the screens work, long before the room can be: the dark
// with the floor lamp's glow where the lamp will be (shelf_scene_intro(0) over the lamp's warm light),
// the desk's dark wood below. The room's own lamp-first fade-up takes over from the same picture.
void shelf_scene_dawn(bool top)
{
	if (!top) {
		rect(0, 0, 320, 240, shelf_scene_rgba(26, 15, 8, 255));
		return;
	}
	rect(0, 0, 400, 240, shelf_scene_rgba(112, 68, 30, 255));
	shelf_scene_intro(0);
}

// The room's bottom screen (shelf.h shelf_card): the desk, one card, as R8's
// catalogue card above, so the room and the bookshelf share one look.
// The focused place's sign at home (UI mock R10 focusTag): a paper tag hanging over the
// place on a thread, its name and one line, swaying a little; k fades it in.
typedef struct { const shelf_card *card; ui_fit_line hint[2]; } place_sheet;
static void place_sheet_row(int i,void *ud,ui_card_row_t *row)
{
 const place_sheet *sheet=ud;
 const shelf_card *c=sheet->card;
 if(i>=c->nrows) {*row=(ui_card_row_t){.label=sheet->hint[i-c->nrows]};return;}
 *row=(ui_card_row_t){.label=c->row[i].label,.value=c->row[i].value,
                       .icon=c->row[i].star?UI_ICON_STAR:c->row[i].icon};
}

static void draw_place_sheet(const shelf_card *c)
{
 static flist_t paper;
 char counter[24];
 const char *scope=NULL;
 if(c->pages>1){snprintf(counter,sizeof(counter),"%u / %u",(unsigned)c->page,(unsigned)c->pages);scope=counter;}
 place_sheet sheet={.card=c};
 float size=UI_TEXT_FLOOR;
 int hints=c->hint?ui_fit_lines(NULL,c->hint,size,size,UI_CARD_X+UI_CARD_W-UI_CARD_RIGHT-UI_CARD_TEXT_X,2,sheet.hint,&size):0;
 int selected=-1;
 for(int i=0;i<c->nrows;i++)if(c->row[i].on)selected=i;
 ui_card_update(&paper,selected,c->nrows+hints);
 const ui_card_t card={.title=c->title,.eyebrow_right=scope};
 ui_card_draw(&paper,c->nrows+hints,selected,place_sheet_row,&sheet,&card);
}

void shelf_scene_card(const shelf_card *c)
{
 if(theme_is_room()){draw_place_sheet(c);return;}
	shelf_scene_room = theme_room(theme());
	if (!shelf_scene_room || !shelf_scene_prepare_gpu()) {
		C2D_DrawRectSolid(0, 0, Z, 320, 240, theme()->surface);
		return;
	}
	u32 ink = shelf_scene_room->ink, soft = shelf_scene_room->ink_soft;
	const float tw = UI_ROOM_TEXT_R - UI_ROOM_TEXT_X;
	C2D_TextBufClear(shelf_scene_state.text);
	depth_off(true);
	desk();
	card_begin(UI_ROOM_CARD_X, UI_ROOM_CARD_Y, UI_ROOM_CARD_W, UI_ROOM_CARD_H);
	card_title(c->title,tw);
	for (int i = 0; c->pages > 1 && i < c->pages; i++) {   // the page dots on the foot line: this page filled, the others rings
		float x = UI_ROOM_TEXT_R - (c->pages - 1 - i) * UI_ROOM_DOT_STEP - UI_ROOM_DOT_R, y = UI_ROOM_DOT_Y;
		C2D_DrawCircleSolid(x, y, Z, UI_ROOM_DOT_R, ink);
		if (i + 1 != c->page) C2D_DrawCircleSolid(x, y, Z, UI_ROOM_DOT_R - 1.2f, shelf_scene_room->paper);
	}
	float y = UI_ROOM_ROWS_Y;
	for (int i = 0; i < c->nrows && i < SHELF_CARD_ROWS; i++) {
		const char *l = c->row[i].label, *v = c->row[i].value;
		if (c->list) {   // R8's catalogue rows
			bool on = c->row[i].on;
			float x = UI_ROOM_TEXT_X + (c->row[i].star ? UI_ROOM_STAR_W : 0);
			float vw = v ? text_w(UI_ROOM_VALUE_PX, v) + UI_ROOM_GAP : 0;
			if (on) list_mark(y, UI_ROOM_TEXT_X, v ? UI_ROOM_TEXT_R : x + (l ? text_fit_w(UI_ROOM_TEXT_R - vw - x, UI_ROOM_ROW_PX, UI_ROOM_MIN_PX, l) : 0), i, 1);
			if (c->row[i].star) star(UI_ROOM_TEXT_X + 6, y - UI_ROOM_STAR_UP, UI_ROOM_STAR_R, on ? ink : soft);
			if (l) text_fit(x, y, UI_ROOM_TEXT_R - vw - x, UI_ROOM_ROW_PX, UI_ROOM_MIN_PX, on ? ink : soft, l);
			if (v) shelf_scene_text_at(UI_ROOM_TEXT_R, y, UI_ROOM_VALUE_PX, soft, C2D_AlignRight, v);
			y += UI_ROOM_LIST_STEP;
		} else {
			if (c->row[i].icon)   // the row's icon in the margin, centred on its capitals
				ui_icon_draw(c->row[i].icon, UI_ROOM_MARGIN_X / 2.0f, y - UI_PAPER_CAP / 2.0f, UI_ROOM_ICON_PX, soft, shelf_scene_room->paper);
			info_row(y, l, v, soft);
			y += UI_ROOM_LINE_STEP;
		}
	}
	if (c->hint && y <= UI_ROOM_HINT_Y - UI_ROOM_LINE_STEP)   // up to two lines (the empty library's help), ending on the foot line
		text_lines(UI_ROOM_TEXT_X, text_break(c->hint, tw, UI_ROOM_HINT_PX) ? UI_ROOM_HINT_Y - UI_ROOM_LINE_STEP : UI_ROOM_HINT_Y, UI_ROOM_LINE_STEP, tw, UI_ROOM_HINT_PX, 2, soft, c->hint);
	card_end();
	depth_off(false);
}

PSX3D_COLD float shelf_scene_line_width(const char *s)
{ return theme_is_room()?ui_text_width(NULL,UI_CARD_ROW_SIZE,s):text_w(UI_ROOM_LINE_PX,s); }

// The desk under the list looks' Continue postcard (postcards.inc): the theme's desk colour, else its surface.
// Nothing is written to the depth buffer: what is drawn next lies on it.
void shelf_scene_desk(void)
{
	shelf_scene_room = theme_room(theme());
	depth_off(true);
	C2D_DrawRectSolid(0, 0, Z, 320, 240, shelf_scene_room ? shelf_scene_room->desk : theme()->surface);
	depth_off(false);
}

// Other menus in a room theme (settings, dialogs): the room's wall above and
// the desk below, with the lamp's light.
void shelf_scene_backdrop(bool bottom)
{
	shelf_scene_room = theme_room(theme());
	if (!shelf_scene_room || !shelf_scene_prepare_gpu()) {
		C2D_DrawRectSolid(0, 0, Z, bottom ? 320 : 400, 240, theme()->surface);
		return;
	}
	if (bottom) {
		desk();
		rect(0, 0, 320, 240, 0x40000000);
		return;
	}
	const float p[4][2] = { { 0, 0 }, { 400, 0 }, { 400, 240 }, { 0, 240 } };
	const float uv[4][2] = { { uv_u(G_WALL, 0), uv_v(G_WALL, 0) }, { uv_u(G_WALL, 1), uv_v(G_WALL, 0) },
		{ uv_u(G_WALL, 1), uv_v(G_WALL, 1) }, { uv_u(G_WALL, 0), uv_v(G_WALL, 1) } };
	const u32 c[4] = { shelf_scene_shade(shelf_scene_room->wall, .8f), shelf_scene_shade(shelf_scene_room->wall, .8f), shelf_scene_shade(shelf_scene_room->wall, .7f), shelf_scene_shade(shelf_scene_room->wall, .7f) };
	shelf_scene_tquad(&shelf_scene_state.grain, p, uv, c);
	vgrad(0, 206, 400, 34, shelf_scene_shade(shelf_scene_room->floor, .6f), shelf_scene_shade(shelf_scene_room->floor, .4f));
	rect(0, 204, 400, 4, shelf_scene_room->skirting);
	sprite(&shelf_scene_state.glow, 90, 70, 300, 300, with_alpha(shelf_scene_room->light, .3f));
	sprite(&shelf_scene_state.dark, 160, 100, 340, 340, shelf_scene_room->shade);
}
