#include "shelf_scene_internal.h"
#include "spine_finish.h"
#include "spine_paper.h"
#include "spine_kept.h"
#include "spine_direction.h"
#include "spine_recipe.h"
#include "box_faces.h"
#include "box_rows.h"
#include "covers_match.h"
#include "look_theme.h"
#include "box_fallback.h"
// The 0.9.5 look (A1 stock, B2 finish and light) is the default; BB_SHELF_FLAT_LOOK builds trunk's flat spines.
#ifdef BB_SHELF_FLAT_LOOK
#define LOOK_FN
#else
#define LOOK_FN BB_MENU_CODE   /* functions the look grows: placed in the layout gaps (cold_code.h) */
#endif

static int room_lookahead(int r, const int *visible, int n);
static int room_target_spines(int r, int *indices, int cap);
// ---------------------------------------------------------------- close-up spine cells
// The shelf whose real spines are built: the one the camera is close to.
// In the room the highlighted section's spines are baked already on the wall view.
BB_MENU_CODE int shelf_scene_active_row(void)
{
	if (!shelf_scene_live() || !shelf_scene_view->nrows) return -1;
	return shelf_scene_view->level == SHELF_ALL && shelf_scene_view->zoom < .01f ? (shelf_scene_view->hsel < shelf_scene_view->nrows ? shelf_scene_view->hsel : -1) : shelf_scene_view->row < shelf_scene_view->nrows ? shelf_scene_view->row : -1;
}
static int px_of(float mm, float s) { return (int)lroundf(mm * s); }
// Keep enough cells for the draw bound, a held case, and lookahead.
// Oversized rows use compact title strips rather than starving visible spines.
static void cells_for(int r)
{
	if (!shelf_scene_live()) return;
	unsigned key = shelf_scene_view->layout;
	if (shelf_scene_state.cell_row == r && shelf_scene_state.cell_key == key) return;
	const shelf_row *row = &shelf_scene_view->rows[r];
	float tmax = 1;
	for (int i = 0; i < row->n; i++) tmax = fmaxf(tmax, row->box[i].t);
	shelf_scene_state.cw = K * px_of(tmax, row->s);
	shelf_scene_state.ch = K * px_of(row->hmax, row->s);
	if (shelf_scene_state.cw < K) shelf_scene_state.cw = K;
	if (shelf_scene_state.cw > ATLAS) shelf_scene_state.cw = ATLAS;
	// Favorites can be empty, including when walking back to the wall.
	// Keep the atlas divisor valid even when that row has no box height.
	if (shelf_scene_state.ch < K) shelf_scene_state.ch = K;
	if (shelf_scene_state.ch > ATLAS) shelf_scene_state.ch = ATLAS;
	int rows = ATLAS / shelf_scene_state.ch;
	int need = shelf_scene_cells_needed(row);   // what one cubby can show of this shelf
	int need_cols = (need + rows * shelf_scene_state.atlases - 1) / (rows * shelf_scene_state.atlases);
	int limit = ATLAS / need_cols;
	shelf_scene_state.compact = shelf_scene_state.cw > limit;
	if (shelf_scene_state.compact) shelf_scene_state.cw = limit;
	shelf_scene_state.cols = ATLAS / shelf_scene_state.cw;
	shelf_scene_state.per_atlas = shelf_scene_state.cols * (ATLAS / shelf_scene_state.ch);
	shelf_scene_state.cells = shelf_scene_state.per_atlas * shelf_scene_state.atlases;
	if (shelf_scene_state.cells > MAX_CELLS) shelf_scene_state.cells = MAX_CELLS;
	assert(shelf_scene_state.cells >= need);
	memset(shelf_scene_state.cell, 0, sizeof(shelf_scene_state.cell));
	shelf_scene_state.cell_row = r;
	shelf_scene_state.cell_key = key;
}
// a valid cell's helpers (spine_width, cell_rect, shelf_scene_spine_uv): only for a cell shelf_scene_cell_of gave, behind shelf_scene_live()
static int spine_width(const shelf_box *b) { int w = K * px_of(b->t, shelf_scene_view->rows[shelf_scene_state.cell_row].s); return w < shelf_scene_state.cw ? w : shelf_scene_state.cw; }
int shelf_scene_cell_of(const shelf_box *b)
{
	if (!shelf_scene_live() || shelf_scene_state.cell_row < 0 || shelf_scene_state.cell_row != shelf_scene_active_row()) return -1;   // cells belong to one shelf
	for (int i = 0; i < shelf_scene_state.cells; i++)
		if (shelf_scene_state.cell[i].system == b->system && shelf_scene_state.cell[i].row == b->row && shelf_scene_state.cell[i].used) return i;
	return -1;
}
static void cell_rect(int c, int *x, int *y)
{
	int k = c % shelf_scene_state.per_atlas;
	*x = k % shelf_scene_state.cols * shelf_scene_state.cw;
	*y = k / shelf_scene_state.cols * shelf_scene_state.ch;
}
// a box's spine in its cell: whole close-up pixels, K texels each
void shelf_scene_spine_uv(int cell, const shelf_box *b, float *u0, float *v0, float *u1, float *v1)
{
	int x, y;
	float s = shelf_scene_view->rows[shelf_scene_state.cell_row].s;
	cell_rect(cell, &x, &y);
	*u0 = (float)x / ATLAS;
	*u1 = (float)(x + spine_width(b)) / ATLAS;
	// render targets keep the first framebuffer row at the texture's top
	*v0 = 1 - (float)y / ATLAS;
	*v1 = 1 - (float)(y + K * px_of(b->h, s)) / ATLAS;
}


// ---------------------------------------------------------------- spine bake
static int cell_for(const shelf_box *b)
{
	(void)b;
	int lru = 0;
	for (int i = 0; i < shelf_scene_state.cells; i++) {
		if (!shelf_scene_state.cell[i].used) return i;
		if (shelf_scene_state.cell[i].used < shelf_scene_state.cell[lru].used) lru = i;
	}
	return shelf_scene_state.cells && shelf_scene_state.cell[lru].used != shelf_scene_state.frame ? lru : -1;
}
// A colour with its HSL lightness kept in [lo, hi] (hue and saturation kept).
static u32 clamp_lightness(u32 c, float lo, float hi)
{
	float r = ch(c, 0) / 255.0f, g = ch(c, 1) / 255.0f, b = ch(c, 2) / 255.0f;
	float mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b)), l = (mx + mn) / 2, d = mx - mn;
	if (l >= lo && l <= hi) return c;
	float sat = d > 0 ? fminf(1, d / (1 - fabsf(2 * l - 1))) : 0, h = 0;   // h in sixths of the circle
	if (d > 0) h = mx == r ? fmodf((g - b) / d + 6, 6) : mx == g ? (b - r) / d + 2 : (r - g) / d + 4;
	l = clampf(l, lo, hi);
	float C = (1 - fabsf(2 * l - 1)) * sat, X = C * (1 - fabsf(fmodf(h, 2) - 1)), m = l - C / 2, o[3] = { 0, 0, 0 };
	switch ((int)h % 6) {
	case 0: o[0] = C; o[1] = X; break;
	case 1: o[0] = X; o[1] = C; break;
	case 2: o[1] = C; o[2] = X; break;
	case 3: o[1] = X; o[2] = C; break;
	case 4: o[0] = X; o[2] = C; break;
	default: o[0] = C; o[2] = X; break;
	}
	return shelf_scene_rgba((o[0] + m) * 255 + .5f, (o[1] + m) * 255 + .5f, (o[2] + m) * 255 + .5f, ch(c, 3));
}
// The cover's colours in one pass over every other texel of the picture (the top-left
// part of the texture): b->color its average (box sides, plain spines), b->accent its
// dominant saturated colour (carton spines): twelve hue bins weighted by saturation x
// value, the top bin's weighted mean, lightness kept in 18-82 %; a grey cover: its average.
#define HUE_BINS 12
#ifndef BB_SHELF_FLAT_LOOK
// ---------------------------------------------------------------- the spine's stock (A1, spine_paper.c)
BB_MENU_CODE static int paper_family(const shelf_box *b)
{
	const bb_package *pk = box_package(b);
	if (!pk || pk->style == BB_PACKAGE_CASE) return SPINE_PAPER_JEWEL;
	return pk->band_label ? SPINE_PAPER_GBA : SPINE_PAPER_GB;
}
BB_MENU_CODE static u32 abgr(uint32_t rgb) { return shelf_scene_rgba(rgb >> 16, (rgb >> 8) & 255, rgb & 255, 255); }
// A box's stock (0xRRGGBB): its known side, its cover's edge (`edge`, 0: no cover yet), else its system's paper.
// The covers' name is asked only where a side or an edition can be known by it (Game Boy Advance, PlayStation):
// a Game Boy name would come from the index, under its lock.
BB_MENU_CODE static uint32_t box_stock(const shelf_box *b, uint32_t edge)
{
	int family = paper_family(b);
	char name[256];
	bool named = family != SPINE_PAPER_GB && covers_release_name(b->cover, name, sizeof(name));
	return spine_paper(family, b->region, named ? name : NULL, edge);
}
#endif
LOOK_FN static void average_color(shelf_box *b, C3D_Tex *t, const Tex3DS_SubTexture *s)
{
	const u16 *px = t->data;
	u32 w = (u32)(s->right * t->width + .5f), h = (u32)((1 - s->bottom) * t->height + .5f), r = 0, g = 0, bl = 0, k = 0;
	float bin[HUE_BINS][4] = { { 0 } }, total = 0;
	for (u32 y = 0; y < h && y < t->height; y += 2)
		for (u32 x = 0; x < w && x < t->width; x += 2, k++) {
			u16 c = px[texel(x, y, t->width)];
			int cr = (c >> 11) & 31, cg = (c >> 5) & 63, cb = c & 31;
			r += cr; g += cg; bl += cb;
			float fr = cr / 31.0f, fg = cg / 63.0f, fb = cb / 31.0f;
			float mx = fmaxf(fr, fmaxf(fg, fb)), mn = fminf(fr, fminf(fg, fb)), d = mx - mn;
			if (d <= 0) continue;
			float wt = d;   // saturation (d / mx) x value (mx)
			float hh = mx == fr ? fmodf((fg - fb) / d + 6, 6) : mx == fg ? (fb - fr) / d + 2 : (fr - fg) / d + 4;
			int i = (int)(hh * HUE_BINS / 6) % HUE_BINS;
			bin[i][0] += wt; bin[i][1] += wt * fr; bin[i][2] += wt * fg; bin[i][3] += wt * fb;
			total += wt;
		}
	b->nocover = false;
	if (k) b->color = shelf_scene_rgba(r * 255 / 31 / k, g * 255 / 63 / k, bl * 255 / 31 / k, 255);
	if (!b->color) b->color = 0xff010101;
	int top = 0;
	for (int i = 1; i < HUE_BINS; i++) if (bin[i][0] > bin[top][0]) top = i;
	u32 a = k && total > .06f * k && bin[top][0] > 0
		? shelf_scene_rgba(bin[top][1] / bin[top][0] * 255, bin[top][2] / bin[top][0] * 255, bin[top][3] / bin[top][0] * 255, 255) : b->color;
	b->accent = clamp_lightness(a, .18f, .82f) | 0xff000000u;
#ifndef BB_SHELF_FLAT_LOOK
	// a carton's printed stock (A1): from the colour of its cover's edges, on this same small copy
	if (paper_family(b) != SPINE_PAPER_JEWEL) b->accent = abgr(box_stock(b, spine_edge_stock(px, t->width, w, h)));
#endif
}
static float even(float v) { return K * roundf(v / K); }   // whole close-up pixels
#define INK_CENTER .48f    // where the middle of the letters sits in the line box, from its top
// The maker's logo of a system, as a small texture, once it is on the SD card
// (covers_logo: fetched through the cover downloader, never part of the app).
// NULL until then and offline: spines then carry the maker's name as plain text.
static const logo_t *logo_of(const bb_system_t *sys)
{
	if (!shelf_scene_live() || !sys || !sys->logo_url) return NULL;   // a released scene makes no texture
	logo_t *free_slot = NULL;
	for (int i = 0; i < LOGOS; i++) {
		if (shelf_scene_state.logos[i].system == sys) return shelf_scene_state.logos[i].ok ? &shelf_scene_state.logos[i] : NULL;
		if (!shelf_scene_state.logos[i].system && !free_slot) free_slot = &shelf_scene_state.logos[i];
	}
	int w, h;
	const u32 *px = free_slot ? covers_logo(sys, &w, &h) : NULL;   // the first call asks the downloader
	if (!px) return NULL;
	int tw = 8, th = 8;
	while (tw < w) tw <<= 1;
	while (th < h) th <<= 1;
	if (!C3D_TexInit(&free_slot->tex, tw, th, GPU_RGBA8)) return NULL;
	free_slot->system = sys;
	u32 *d = free_slot->tex.data;
	memset(d, 0, (size_t)tw * th * 4);
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) d[texel(x, y, tw)] = px[y * w + x];
	C3D_TexSetFilter(&free_slot->tex, GPU_LINEAR, GPU_LINEAR);
	C3D_TexSetWrap(&free_slot->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	svcStoreProcessDataCache(CUR_PROCESS_HANDLE, (u32)free_slot->tex.data, free_slot->tex.size);
	free_slot->u = (float)w / tw;
	free_slot->v = 1 - (float)h / th;   // the picture sits in the texture's top left, as the covers do
	free_slot->aspect = (float)w / h;
	free_slot->ok = true;
	return free_slot;
}
// What the card can still bring for a spine's game logo (covers_spine_due); 0 for a system without game logos.
// (behind shelf_scene_live(), as spine_offer, spine_art_get, bake, room_target_spines and room_lookahead: their callers ask first)
BB_MENU_CODE static int spine_due(const shelf_box *b)
{
	return b->cover < 0 || !b->system->spine_art ? 0 : covers_spine_due(b->cover, shelf_scene_view->layout);
}
// Its game logo is on the card: seen this session (kept with the colours) or listed in the spine cache.
BB_MENU_CODE static bool spine_on_card(const shelf_box *b)
{
	return b->logo || (b->cover >= 0 && b->system->spine_art && covers_spine_on_card(b->cover) != 0);   // unknown: wait
}
// The cell carries its system's final mark: the logo once it is decoded (asking for it, so a covered
// return primes it), else the name, final only when no logo file is still to be read from the card.
BB_MENU_CODE bool shelf_scene_mark_final(const shelf_box *b, int cell)
{
	if (!shelf_scene_live()) return false;
	if (logo_of(b->system)) return shelf_scene_state.cell[cell].logo;
	return !covers_logo_due(b->system);
}
// The cell carries its game logo's final look: the logo the card brought is baked, or none is coming from the card
// (a download is never waited for).
BB_MENU_CODE bool shelf_scene_game_logo_final(const shelf_box *b, int cell)
{
	if (!shelf_scene_live()) return false;
	if (!spine_on_card(b)) return true;   // only a logo on the card is waited for: never one that may not exist
	int due = spine_due(b);
	return !due || (due > 1 && shelf_scene_state.cell[cell].game_logo >= (due == 3 ? 1 : 2));
}
// the system's downloaded logo centred at cx, cy within w x h; false: none (yet)
static bool spine_logo(const bb_system_t *sys, float cx, float cy, float w, float h)
{
	const logo_t *l = logo_of(sys);
	if (!l) return false;
	float lw = w, lh = w / l->aspect;
	if (lh > h) { lh = h; lw = h * l->aspect; }
	const float p[4][2] = { { cx - lw / 2, cy - lh / 2 }, { cx + lw / 2, cy - lh / 2 }, { cx + lw / 2, cy + lh / 2 }, { cx - lw / 2, cy + lh / 2 } };
	const float uv[4][2] = { { 0, 1 }, { l->u, 1 }, { l->u, l->v }, { 0, l->v } };
	const u32 white[4] = { 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff };
	shelf_scene_tquad((C3D_Tex *)&l->tex, p, uv, white);
	return true;
}
// Rotated text down the spine (like the title) centred in [y0, y0 + len], at most px
// close-up pixels high; squeezed along the spine (to half) and then made smaller to fit.
// outline: a 1 px ring of that colour around the letters (0 none).
static void spine_text(const char *s, float cx, float y0, float len, float px, u32 ink, u32 outline)
{
	C2D_Text t;
	C2D_TextBufClear(shelf_scene_state.text);
	if (!s || !*s || !C2D_TextFontParse(&t, NULL, shelf_scene_state.text, s)) return;
	C2D_TextOptimize(&t);
	float sc = text_px(px * K), sx = 1, tw = 0;
	C2D_TextGetDimensions(&t, sc, sc, &tw, NULL);
	if (tw <= 0) return;
	if (tw > len) {
		float k = len / tw;
		if (k >= .5f) sx = k;
		else { sx = .5f; sc *= k / .5f; }
		tw = len;
	}
	float lh = 30 * sc, off = -even(lh * INK_CENTER);
	C2D_ViewSave(&shelf_scene_view_saved);
	C2D_ViewTranslate(cx, even(y0 + (len - tw) / 2));
	C2D_ViewRotate(PI / 2);
	if (outline)
		for (int d = 0; d < 4; d++)
			C2D_DrawText(&t, C2D_WithColor, (d == 0 ? -K : d == 1 ? K : 0), off + (d == 2 ? -K : d == 3 ? K : 0), Z, sc * sx, sc, outline);
	C2D_DrawText(&t, C2D_WithColor, 0, off, Z, sc * sx, sc, ink);
	C2D_ViewRestore(&shelf_scene_view_saved);
}
// Short text across the spine (upright), centred at cx, cy within w x h.
static void spine_across(const char *s, float cx, float cy, float w, float h, u32 ink)
{
	C2D_Text t;
	C2D_TextBufClear(shelf_scene_state.text);
	if (!C2D_TextFontParse(&t, NULL, shelf_scene_state.text, s)) return;
	C2D_TextOptimize(&t);
	float px = fminf(h / K * .9f, 9), sc = text_px(px * K), tw;
	C2D_TextGetDimensions(&t, sc, sc, &tw, NULL);
	if (tw > w * .86f) { sc *= w * .86f / tw; tw = w * .86f; }
	C2D_DrawText(&t, C2D_WithColor, even(cx - tw / 2), even(cy - 15 * sc), Z, sc, sc, ink);
}
// The maker's logo block at the head of a PlayStation spine (0-11 %): the downloaded
// logo, else the name as plain text down the spine like the title (nothing Sony shipped).
static void spine_head_block(const shelf_box *b, float x, float y, float w, float h, float scale, u32 ink)
{
	float cx = x + w / 2, top = h * .11f;
	if (!spine_logo(b->system, cx, y + top / 2, w * .8f * scale, top * .8f * scale))
		spine_text("PlayStation", cx, y + top * (.5f - .4f * scale), top * .8f * scale, fminf(w / K * .45f, 8) * scale, ink, 0);
}
// an opaque grey the RGB565 atlas holds exactly (v a multiple of 8)
static u32 grey565(unsigned v) { return 0xff000000u | v << 16 | v << 8 | v; }
// The black case's plastic in exact greys (room.h ROOM_JEWEL_*): four bands down, darker rounded sides
static void jewel_black(float x, float y, float w, float h)
{
	static const unsigned char mid[4] = ROOM_JEWEL_MID, side[4] = ROOM_JEWEL_SIDE;
	float l = even(w * .25f), r = even(w * .2f);
	for (int i = 0; i < 4; i++) {
		float y0 = y + even(h * i / 4), y1 = i == 3 ? y + h : y + even(h * (i + 1) / 4);
		rect(x, y0, l, y1 - y0, grey565(side[i]));
		rect(x + l, y0, w - l - r, y1 - y0, grey565(mid[i]));
		rect(x + w - r, y0, r, y1 - y0, grey565(side[i]));
	}
}
typedef struct {
	C3D_Tex *tex;
	Tex3DS_SubTexture sub;
	u8 light, publisher;
	bool lowres;
} spine_art;

BB_MENU_CODE static void spine_offer(const shelf_box *b, int rank)
{
	bb_catalog_item item;
	if (!bb_library_item(b->system, b->row, &item) || item.cover_id != b->cover) return;
	bb_library_key(b->system, &item);
	if (strcmp(item.key, b->key)) return;
	covers_spine_offer(b->cover, item.path, shelf_scene_view->layout, shelf_scene_state.frame, rank);
}

BB_MENU_CODE static bool spine_art_get(const shelf_box *b, int rank, spine_art *art)
{
	// A system without downloaded logos can still have a player's spine scan.
	if (b->cover < 0 || (!b->system->spine_art && !box_library_rows(b->system))) return true;
	return covers_spine_get(b->cover, shelf_scene_view->layout, shelf_scene_state.frame, rank,
	                        &art->tex, &art->sub, &art->light, &art->publisher, &art->lowres);
}

BB_MENU_CODE static bool spine_art_draw(const spine_art *art, float cx, float mid, float w, float h, u32 stock)
{
	if (!art->tex) return false;
	const Tex3DS_SubTexture *s = &art->sub;
	float scale = fminf(2, fminf((w - 2 * K) / s->height, h / s->width));
	if (!(scale > 0)) return false;
	// Keep the rotated quad on the atlas pixel grid. At native fit each source
	// texel lands once, before the perspective sampler reads the printed spine.
	float dx = fmaxf(1, roundf(scale * s->height)), dy = fmaxf(1, roundf(scale * s->width));
	float x = roundf(cx - dx / 2), y = roundf(mid - dy / 2);
	const float p[4][2] = { { x, y }, { x+dx, y }, { x+dx, y+dy }, { x, y+dy } };
	float uv[4][2] = { { s->left, s->bottom }, { s->left, s->top }, { s->right, s->top }, { s->right, s->bottom } };
	int paper = (54 * ch(stock, 0) + 183 * ch(stock, 1) + 19 * ch(stock, 2)) >> 8;
	if (abs(paper - art->light) < 48) {
		float step = s->top - s->bottom;
		u32 color = art->light >= 128 ? 0xff080808 : 0xfffffbf8;
		const u32 tint[4] = { color, color, color, color };
		for (int i = 0; i < 4; i++) uv[i][1] -= step;
		shelf_scene_tquad(art->tex, p, uv, tint);
		for (int i = 0; i < 4; i++) uv[i][1] += step;
	}
	const u32 white[4] = { 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff };
	shelf_scene_tquad(art->tex, p, uv, white);
	return true;
}

#ifdef BB_NES_STUDIO
#include "resident_module.h"

/* Keep the shelf atlas and GPU commands in the app. */

static BB_MENU_CODE
void upright_print(C3D_Tex *texture, float left, float bottom, float right, float top,
               float cx, float y, float w, float h, u32 underprint)
{
	float x = roundf(cx - w / 2);
	y = roundf(y);
	const float p[4][2] = {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}};
	float uv[4][2];
	bb_spine_logo_uv(left, bottom, right, top, uv);
	if (underprint) {
		const float step = top - bottom;
		const u32 tint[4] = {underprint, underprint, underprint, underprint};
		for (int i = 0; i < 4; i++) uv[i][1] -= step;
		shelf_scene_tquad(texture, p, uv, tint);
		for (int i = 0; i < 4; i++) uv[i][1] += step;
	}
	const u32 white[4] = {0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff};
	shelf_scene_tquad(texture, p, uv, white);
}

static BB_MENU_CODE
void upright_foot(const bb_spine_recipe_api *api, const bb_system_t *system, float cx, float y, float w, float h)
{
	const logo_t *mark = logo_of(system);
	if (!mark) return;
	bb_spine_oval_layout layout;
	if (!api->oval(mark->tex.data, mark->tex.width, mark->tex.height, mark->u, mark->v, y, w, h, &layout)) return;
	upright_print((C3D_Tex *)&mark->tex, 0, layout.uv_bottom, mark->u, 1, cx, layout.top, layout.width, layout.length, 0);
}

static __attribute__((noinline, section(".bb_menu.text.upright_stock")))
u32 upright_stock(const shelf_box *b, const bb_spine_recipe_api *api)
{
	const u32 stock = api ? api->stock(b->title, b->accent) : b->accent;
	if (stock) return stock;
#ifdef BB_SHELF_FLAT_LOOK
	return clamp_lightness(placeholder(b, 1), .18f, .82f);
#else
	return abgr(box_stock(b, 0));
#endif
}

static BB_MENU_CODE
bool upright_bake(shelf_box *b, const spine_art *art, float x, float y, float w, float h)
{
	const bb_resident_exports *exports = bb_resident_exports_get();
	const bb_spine_recipe_api *api = exports ? exports->spine_recipe : NULL;
	u32 stock = upright_stock(b, api);
	rect(x, y, w, h, stock);
	spine_finish(x, y, w, h, SPINE_FINISH_CARTON, stock, hashc(b->key));
	const float cx = x + w / 2;
	if (api) upright_foot(api, b->system, cx, y, w, h);
	const float head = y + h * .04f, room = h * .52f;
	if (art->tex) {
		const Tex3DS_SubTexture *sub = &art->sub;
		const bool recipe = art->publisher == BB_SPINE_RECIPE_ART;
		const float inset = bb_spine_title_width(w);
		float across = w - 2, length = room, natural_length = room;
		u32 underprint = 0;
		if (!recipe) {
			const float scale = fminf(2, fminf(inset / sub->height, room / sub->width));
			across = scale * sub->height;
			natural_length = scale * sub->width;
			length = bb_spine_logo_length(sub->width, sub->height, scale, room, 1);
			int paper = (54 * ch(stock, 0) + 183 * ch(stock, 1) + 19 * ch(stock, 2)) >> 8;
			if (abs(paper - art->light) < 64) underprint = art->light >= 128 ? 0xff080808 : 0xfffffbf8;
		}
		if (recipe || bb_spine_logo_readable(natural_length, inset)) {
			upright_print(art->tex, sub->left, sub->bottom, sub->right, sub->top, cx, head,
			              fmaxf(1, roundf(across)), fmaxf(1, roundf(length)), underprint);
			return true;
		}
	}
	u32 ink = stock == 0xff100e0e ? shelf_scene_rgba(242, 240, 234, 255) : shelf_carton_ink(stock);
	/* Long titles use smaller glyphs. Keep their thin sampled strokes
	 * without filling the counters in the normal-size lettering. */
	const bool thin = strlen(b->title) > 18;
	if (thin) {
		C2D_Flush();
		C3D_AlphaTest(true, GPU_GEQUAL, 0x18);
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
	}
	shelf_scene_spine_title(b->title, cx, head, head, room, w, 20, ink, 0);
	if (thin) {
		C2D_Flush();
		C3D_AlphaTest(false, GPU_ALWAYS, 0);
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
	}
	/* An unreadable cut has been handled. Rebake only if higher resolution art arrives. */
	return art->tex != NULL;
}
#endif

// One spine into its cell, K texels per close-up pixel. Jewel
// cases by the game's region: North America black, PAL black or dark blue with a PAL tag
// and a light foot band, Japan a white spine card with the product code at the foot.
// Cartons: a real spine scan when there is one, else one solid colour from the cover's
// dominant saturated colour. The game logo or title sits above the plain-text credit.
// No slot numbers on any box. Called with the atlas bound.
// Before a carton has cover colors, use the stock that its generated front prints on.
static __attribute__((noinline, section(".bb_menu.text.carton_stock"))) u32 carton_stock(const shelf_box *b)
{
	if (b->accent) return b->accent;
	const bb_package *package = box_package(b);
	box_front_style style = box_front_choose(package ? package->fallback_front : BOX_FRONT_NONE, b->color != 0, true);
	if (style == BOX_FRONT_CARTON) return BOX_FRONT_CHARCOAL_ABGR;
#ifdef BB_SHELF_FLAT_LOOK
	return clamp_lightness(placeholder(b, 1), .18f, .82f);
#else
	return abgr(box_stock(b, 0));
#endif
}

LOOK_FN static bool bake(shelf_box *b, int cell, const spine_art *art)
{
	const bb_package *pk = b->system->package;
	bool cased = pk && pk->style == BB_PACKAGE_CASE;
	float s = shelf_scene_view->rows[shelf_scene_state.cell_row].s;
	int cx0, cy0;
	cell_rect(cell, &cx0, &cy0);
	float x = cx0, y = cy0, w = spine_width(b), h = K * px_of(b->h, s), cx = x + w / 2;
	const spine_art drawn = {0};
	if (shelf_auto_face == BOX_SPINE && art->publisher == BOX_SCAN_ART && b == shelf_scene_pulled(shelf_scene_view))
		art = &drawn;
	if (art->tex && art->publisher == BOX_SCAN_ART) {
		rect(x, y, w, h, cased ? grey565(24) : carton_stock(b));
		const Tex3DS_SubTexture *sub = &art->sub;
		float length = sub->width - 2, across = sub->height - 2;
		float scale = fminf(w / across, h / length);
		float dx = across * scale / 2, dy = length * scale / 2, cy = y + h / 2;
		const float p[4][2] = {{cx-dx,cy-dy}, {cx+dx,cy-dy}, {cx+dx,cy+dy}, {cx-dx,cy+dy}};
		float du = 1.0f / art->tex->width, dv = 1.0f / art->tex->height;
		float r = sub->right - du, bottom = sub->bottom + dv;
		const float uv[4][2] = {{du,bottom}, {du,1-dv}, {r,1-dv}, {r,bottom}};
		const u32 white[4] = { 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff };
		shelf_scene_tquad(art->tex, p, uv, white);
		return true;
	}
	if (!cased) {
		u32 c = carton_stock(b);
		u32 ink = shelf_carton_ink(c);   // the higher-contrast ink on this stock
		rect(x, y, w, h, c);   // printed ink: no white wash or clipped highlight
#ifndef BB_SHELF_FLAT_LOOK
		spine_finish(x, y, w, h, SPINE_FINISH_CARTON, c, hashc(b->key[0] ? b->key : b->title));
#else
		u32 edge = shelf_scene_shade(c, .82f);   // the cardboard's folded long edges
		rect(x, y, K, h, edge);
		rect(x + w - K, y, K, h, edge);
#endif
		const bb_package *row = box_package(b);
		bool band = row && row->band_label;
		bool printed = spine_art_draw(art, cx, y + h * (band ? .44f : .5f), w, h * (band ? .76f : .9f), c);
		if (band) {
			if (!printed) shelf_scene_spine_title(b->title, cx, y + h * .44f, y + h * .08f, h * .72f, w, 15, ink, 0);
			const bb_spine_art *spine = b->system->spine_art;
			const char *publisher = printed && spine->publisher_name ? spine->publisher_name(art->publisher) : NULL;
			if (publisher) spine_across(publisher, cx, y + h * .91f, w - 2 * K, h * .10f, ink);
			else spine_text(row->band_label, cx, y + h * .83f, h * .15f, fminf(w / K * .28f, 10), ink, 0);
		} else if (!printed)
			shelf_scene_spine_title(b->title, cx, y + h * .5f, y + h * .05f, h * .9f, w, 20, ink, 0);
		return printed;
	}
	u32 ink = 0xfff6f9fb, dark = 0xff1a1a1a;
#ifdef BB_SHELF_FLAT_LOOK
	bool blue = b->region == SHELF_REGION_PAL && hashc(b->title) % 3 == 0;
	u32 inlay = 0;
#else
	// A1: the region's inlay; Platinum silver or Greatest Hits green only for a release that names that edition
	bool blue = false;
	uint32_t paper = b->region == SHELF_REGION_JP ? 0 : box_stock(b, 0);
	u32 inlay = paper && paper != SPINE_PAPER_INLAY ? abgr(paper) : 0;
	if (inlay) ink = shelf_carton_ink(inlay);
#endif
	if (b->region == SHELF_REGION_JP) vgrad(x, y, w, h, 0xffeef2f2, 0xffdce2e2);   // the white spine card
	else if (blue) vgrad(x, y, w, h, 0xff7a3a22, 0xff52220f);   // #1b2f6a
	else if (inlay) vgrad(x, y, w, h, inlay, shelf_scene_shade(inlay, .9f));
	bool black = b->region != SHELF_REGION_JP && !blue && !inlay;
	if (black) jewel_black(x, y, w, h);   // exact greys: no green in the RGB565 atlas (room.h)
	// the case's plastic: rounded shading across, lighter rails along both long edges
	else {
		const float q0[4][2] = { { x, y }, { x + w / 2, y }, { x + w / 2, y + h }, { x, y + h } };
		const u32 c0[4] = { 0x40000000, 0x06000000, 0x06000000, 0x40000000 };
		shelf_scene_solid4(q0, c0);
		const float q1[4][2] = { { x + w / 2, y }, { x + w, y }, { x + w, y + h }, { x + w / 2, y + h } };
		const u32 c1[4] = { 0x06000000, 0x38000000, 0x38000000, 0x06000000 };
		shelf_scene_solid4(q1, c1);
	}
	u32 stock = inlay ? inlay : black ? grey565(24) : 0xffe5eaea;
#ifndef BB_SHELF_FLAT_LOOK
	spine_finish(x, y, w, h, SPINE_FINISH_INLAY, stock, hashc(b->key[0] ? b->key : b->title));
#endif
	bool printed;   // the game's logo in the title's place (A1), else the complete title
	if (b->region == SHELF_REGION_JP) {
		spine_head_block(b, x, y, w, h, .75f, dark);
		printed = spine_art_draw(art, cx, y + h * .515f, w, h * .77f, 0xffeef2f2);
		if (!printed) shelf_scene_jewel_title(b->title, cx, y + h * .515f, y + h * .13f, h * .77f, w, 0xff181818);
		if (b->serial[0]) spine_text(b->serial, cx, y + h * .92f, h * .06f, fminf(w / K * .4f, 7), 0xff303030, 0);
		else rect(cx - even(w * .25f), y + even(h * .945f), 2 * even(w * .25f), 2 * K, 0xff303030);
		rect(x, y, K, h, 0x26000000);
		rect(x + w - K, y, K, h, 0x26000000);
	} else {
		spine_head_block(b, x, y, w, h, 1, ink);
		float t0 = .13f;
		if (b->region == SHELF_REGION_PAL) {
			spine_across("PAL", cx, y + h * .115f, w, h * .03f, ink);
			rect(x, y + even(h * .94f), w, even(h * .025f), 0xffd6dada);   // the publisher band, plain
			t0 = .15f;
		}
		printed = spine_art_draw(art, cx, y + h * (t0 + .90f) / 2, w, h * (.90f - t0), stock);
		if (!printed) shelf_scene_jewel_title(b->title, cx, y + h * (t0 + .90f) / 2, y + h * t0, h * (.90f - t0), w, ink);
		u32 rail = black ? grey565(ROOM_JEWEL_RAIL) : 0x30ffffff;
		rect(x, y, K, h, rail);
		rect(x + w - K, y, K, h, rail);
	}
	u32 edge = black ? grey565(ROOM_JEWEL_EDGE) : 0x1affffff;
	rect(x, y, w, K, edge);
	rect(x, y + h - K, w, K, edge);
	return printed;
}

#ifdef BB_NES_STUDIO
static BB_MENU_CODE
bool bake_studio_spine(shelf_box *b, int cell, const spine_art *art)
{
	const bb_package *package = b->system->package;
	if (!package || !package->upright_spine || art->publisher == BOX_SCAN_ART) return bake(b, cell, art);
	int x, y;
	cell_rect(cell, &x, &y);
	const float scale = shelf_scene_view->rows[shelf_scene_state.cell_row].s;
	return upright_bake(b, art, x, y, spine_width(b), K * px_of(b->h, scale));
}
#define BAKE_SPINE bake_studio_spine
#else
#define BAKE_SPINE bake
#endif

static BB_MENU_CODE int add_spine_candidates(int *visible, int count, const int *extra, int n)
{
	for (int j = 0; j < n && count < shelf_scene_state.cells - 2; j++) {
		int i = 0;
		while (i < count && visible[i] != extra[j]) i++;
		if (i == count) visible[count++] = extra[j];
	}
	return count;
}

// A game starts: the open row's visible boxes whose colours are known, for the kept shelf (spine_kept.c).
bool shelf_scene_launch BB_LATE_BSS;

// Only for a game started from the shelf (a Home Continue after leaving the Library keeps nothing: its view is stale),
// and only while the room's shelf is drawn (a list look has no spines to see).
BB_MENU_CODE int shelf_scene_keep_colors(spine_kept_color *out, int cap, const bb_system_t **sys)
{
	*sys = NULL;
	if (!shelf_scene_live() || !shelf_scene_launch || !shelf_scene_view->nrows) return 0;
	int r = shelf_scene_active_row();
	if (r < 0 || !shelf_scene_view->rows[r].n) return 0;
	*sys = shelf_scene_view->rows[r].system;
	int visible[ROOM_BOXES], n = shelf_scene_visible_spines(r, visible, ROOM_BOXES < cap ? ROOM_BOXES : cap), m = 0;
	for (int i = 0; i < n; i++) {
		const shelf_box *b = &shelf_scene_view->rows[r].box[visible[i]];
		if (!(b->color || b->nocover) || !b->key[0]) continue;
		out[m++] = (spine_kept_color){ covers_name_hash(b->key), b->color, b->accent, b->nocover && !b->color, b->cover };
	}
	return m;
}

// At the start of the next frame, before any screen target is bound: bake
// missing spines of the shelf in close-up and learn their cover colours.
BB_MENU_CODE void shelf_scene_bake_pending(void)
{
	if (!shelf_scene_live() || !shelf_scene_view->nrows) return;
	u64 start = svcGetSystemTick();
	int r = shelf_scene_active_row();
	if (r < 0 || !shelf_scene_view->rows[r].n) return;
	cells_for(r);
	int visible[2 * ROOM_BOXES + 2], nvisible = shelf_scene_visible_spines(r, visible, ROOM_BOXES);
	shelf_box *todo[BAKES_PER_FRAME];
	spine_art art[BAKES_PER_FRAME];
	enum { OFFERS_PER_FRAME = 4 };
	const u64 budget = SYSCLOCK_ARM11 * 3ull / 2000;
	int offered = 0;
	int ntodo = 0, colors = 0;
	shelf_row *row = &shelf_scene_view->rows[r];
	// The room list is shared with drawing: actual clamped camera, both eyes,
	// nearest screen center first. Never protect or bake hidden cubby boxes.
	int current[ROOM_BOXES];memcpy(current,visible,nvisible*sizeof(*current));
	int candidates = nvisible;
	{
        int target[ROOM_BOXES], ntarget=room_target_spines(r,target,ROOM_BOXES);
		// Reserve the close-up first on the wall. Large cubbies can fill the atlas.
		if (shelf_scene_view->zoom < .3f && ntarget) {
			memcpy(visible, target, ntarget * sizeof(*visible));
			candidates = add_spine_candidates(visible, ntarget, current, nvisible);
		} else {
			candidates = add_spine_candidates(visible, nvisible, target, ntarget);
		}
        for(int j=0;j<candidates;j++){int c=shelf_scene_cell_of(&row->box[visible[j]]);if(c>=0)shelf_scene_state.cell[c].used=shelf_scene_state.frame;}

		const shelf_box *held = shelf_scene_pulled(shelf_scene_view);
		if (held && (uintptr_t)held >= (uintptr_t)row->box &&
            (uintptr_t)held < (uintptr_t)(row->box + row->n) &&
            ((uintptr_t)held - (uintptr_t)row->box) % sizeof(*held) == 0) {
			int c=shelf_scene_cell_of(held);if(c>=0)shelf_scene_state.cell[c].used=shelf_scene_state.frame;
			int i=(int)(held-row->box);bool found=false;
			for(int j=0;j<candidates;j++)if(visible[j]==i)found=true;
			if(!found && i>=0 && i<row->n)visible[candidates++]=i;
		}
		int ahead = room_lookahead(r, visible, candidates);
		if (ahead >= 0) visible[candidates++] = ahead;
	}
	if (covers_return_waits()) {   // a waiting return: every visible spine's needs asked for at once (cheap: no budget)
		for (int k = 0; k < candidates; k++) {
			shelf_box *b = &row->box[visible[k]];
			if (b->system) logo_of(b->system);   // each box's mark (a Favorites row mixes systems)
			spine_art logo = {0};
			spine_art_get(b, k, &logo);
			if (!logo.tex) spine_offer(b, k);   // also when the list was busy for the look-up (an offer is a no-op if made)
			else b->logo = true;
			if (!b->color && !b->nocover) covers_spine_kept_color(b->key, &b->color, &b->accent, &b->nocover);
			if (!b->color && !b->nocover) covers_small_settled(b->cover);
		}
		covers_return_offered();   // the lanes start on them now, in their order
		start = svcGetSystemTick();   // the baking below keeps its own budget
	}
	for (int k = 0; k < candidates && svcGetSystemTick() - start < budget; k++) {
		shelf_box *b = &row->box[visible[k]];
		spine_art logo = {0};
		int painted = shelf_scene_cell_of(b);   // a drawing holds the logos' memory: a painted spine waits (covers_spine_trim)
		if (!spine_art_get(b, k, &logo) && offered < OFFERS_PER_FRAME &&
		    !(painted >= 0 && shelf_scene_state.cell[painted].game_logo == 2 && covers_spine_held())) {
			spine_offer(b, k);
			offered++;
		}
		if (logo.tex) b->logo = true;   // on the card from now on: a return after a game waits for it
		if (ntodo == BAKES_PER_FRAME) continue;
		if (!b->color && !b->nocover) covers_spine_kept_color(b->key, &b->color, &b->accent, &b->nocover);   // kept shelf
		if (!b->color && colors < 1) {
			Tex3DS_SubTexture s;
			C3D_Tex *t = covers_small(b->cover, &s);
			if (t) { average_color(b, t, &s); colors++; }
			else if (!b->nocover && covers_small_known(b->cover) == 0) b->nocover = true;   // no colour is coming
		}
		int c = shelf_scene_cell_of(b);
		if (c >= 0) {
			shelf_scene_state.cell[c].used = shelf_scene_state.frame;
			// Repaint only on a readiness transition. A painted cover and its tint
			// arrive separately; neither warrants a periodic rebake while waiting.
			Tex3DS_SubTexture sub;
			bool want_cover = !shelf_scene_state.cell[c].cover && covers_small(b->cover, &sub);
			bool want_tint = !shelf_scene_state.cell[c].tinted && b->color;
			bool want_logo = !shelf_scene_state.cell[c].logo && logo_of(b->system);
			bool want_game_logo = logo.tex && shelf_scene_state.cell[c].game_logo < (logo.lowres ? 1 : 2);
			if (!want_cover && !want_tint && !want_logo && !want_game_logo) continue;
		}
		art[ntodo] = logo;
		todo[ntodo++] = b;
	}
	{
        bool active=shelf_scene_view->zoom>.3f;
        int drawn=active?nvisible:0,baked=0;
        for(int j=0;j<drawn;j++)baked+=shelf_scene_cell_of(&row->box[current[j]])>=0;
        static int old_row=-1,old_cells=-1;static unsigned old_layout;
        static bool old_active,reported;static u32 missing_since;
        bool changed=old_row!=r || old_cells!=shelf_scene_state.cells || old_layout!=shelf_scene_view->layout || old_active!=active;
        if(changed || baked==drawn){missing_since=shelf_scene_state.frame;reported=false;}
        bool deficit=baked<drawn && shelf_scene_state.frame-missing_since>=60 && !reported;
        if(changed || deficit) {
            log_printf("shelf: cells=%d visible=%d baked=%d compact=%d row=%d cw=%d\n",shelf_scene_state.cells,drawn,baked,shelf_scene_state.compact,r,shelf_scene_state.cw);
            if(deficit) {
                reported=true;
                for(int j=0;j<drawn;j++)if(shelf_scene_cell_of(&row->box[current[j]])<0)
                    log_printf("shelf: missing box=%d title=%s reason=no-painted-cell zoom=%.3f\n",current[j],row->box[current[j]].title,shelf_scene_view->zoom);
            }
            int marked=0;
            if(changed && shelf_scene_state.compact)for(int j=0;j<row->n && marked<8;j++)if(K*px_of(row->box[j].t,row->s)>shelf_scene_state.cw && ++marked)
                log_printf("shelf: compact row=%d box=%d title=%s natural=%d cell=%d\n",r,j,row->box[j].title,K*px_of(row->box[j].t,row->s),shelf_scene_state.cw);
        }
        old_row=r;old_cells=shelf_scene_state.cells;old_layout=shelf_scene_view->layout;old_active=active;
    }
	if (!ntodo) return;
	int bound = -1;
	for (int i = 0; i < ntodo; i++) {
		if (svcGetSystemTick() - start > budget) break;
		shelf_box *b = todo[i];
		int c = shelf_scene_cell_of(b);
		Tex3DS_SubTexture s;
		C3D_Tex *cover = covers_small(b->cover, &s);
		if (c < 0 && (c = cell_for(b)) < 0) { log_printf("shelf: no cell cells=%d visible=%d row=%d\n",shelf_scene_state.cells,nvisible,r); break; }
		if (cover && !b->color && colors < 1) { average_color(b, cover, &s); colors++; }
		if (c / shelf_scene_state.per_atlas != bound) {
			bound = c / shelf_scene_state.per_atlas;
			C2D_SceneBegin(shelf_scene_state.atlas_rt[bound]);
			C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
		}
		bool printed = BAKE_SPINE(b, c, &art[i]);
		shelf_scene_state.cell[c].game_logo = printed ? (art[i].lowres ? 1 : 2) : 0;
		shelf_scene_state.cell[c].system = b->system;
		shelf_scene_state.cell[c].row = b->row;
		shelf_scene_state.cell[c].used = shelf_scene_state.frame;
		// Track the actual painted states, including the one eventual tint repaint.
		shelf_scene_state.cell[c].cover = cover != NULL;
		shelf_scene_state.cell[c].tinted = b->color != 0;
		shelf_scene_state.cell[c].logo = logo_of(b->system) != NULL;
	}
	if (bound < 0) return;
	C2D_Flush();
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
}
static int room_target_spines(int r,int *indices,int cap)
{
 int discard[ROOM_BOXES];shelf_scene_visible_spines(r,discard,ROOM_BOXES);
 int n=shelf_scene_state.visible.target_n<cap?shelf_scene_state.visible.target_n:cap;memcpy(indices,shelf_scene_state.visible.target,n*sizeof(*indices));return n;
}
// One immediate neighbor outside the visible interval, in the scroll direction.
// It is considered only after every visible candidate needs no bake.
static int room_lookahead(int r, const int *visible, int n)
{
 if (!n) return -1;
 int lo=visible[0],hi=lo;
 for(int j=1;j<n;j++){if(visible[j]<lo)lo=visible[j];if(visible[j]>hi)hi=visible[j];}
 float delta=shelf_scene_view->sel[r]-row_cur(r);
 static float previous;static int direction=1,old_row=-1;static unsigned layout;
 if(old_row!=r || layout!=shelf_scene_view->layout){previous=row_cur(r);direction=1;old_row=r;layout=shelf_scene_view->layout;}
 if(delta>.001f || row_cur(r)>previous+.001f)direction=1;
 else if(delta<-.001f || row_cur(r)<previous-.001f)direction=-1;
 previous=row_cur(r);
 int i=direction>0?hi+1:lo-1;
 return i>=0 && i<shelf_scene_view->rows[r].n && shelf_scene_flowed.cub[i]==shelf_scene_flowed.cub[visible[0]]?i:-1;
}
