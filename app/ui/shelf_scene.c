/* BreadBox bookshelf artwork (room themes). Paints the approved mock
 * (UI mock js/breadbox-r8.js, variant A) with Citro2D vertex batches: every
 * surface is a world-space quad (mm) projected through one camera, so the top
 * screen is drawn once per eye for the 3D slider. The room's colours come
 * from theme_room_t; wood, plaster and brass share one grey grain atlas that
 * is generated once and cached on the SD card, and the shelf's spines are
 * baked into one texture from the cover thumbnails. Menus only: everything
 * here is released before a game starts (shelf_scene_release). */
#include "shelf_scene_internal.h"
#include "look_theme.h"
#include "shelf_workers.h"
#include "covers_pack.h"
#include "library_model.h"
#include "box_faces.h"

shelf_scene_res shelf_scene_state;
bool shelf_scene_in_room(void) { return in_room(); }
C3D_Mtx shelf_scene_view_saved;   // around rotated text and artwork
shelf_scene_back shelf_scene_case_back;
const theme_room_t *shelf_scene_room;
const shelf_view *shelf_scene_view;
const u32 shelf_scene_placeholder_pal[8][2] = { { 0xff4a2a1d, 0xff3c6fe8 }, { 0xff35102b, 0xff7a30c2 }, { 0xff3a3a0f, 0xffa0b53f }, { 0xff0e1e3a, 0xff2c89d8 },
	{ 0xff3a2012, 0xffe07f4d }, { 0xff0f0f2c, 0xff2a3ad2 }, { 0xff122a1f, 0xff3abf8f }, { 0xff4a2630, 0xffe07a9d } };



// ---------------------------------------------------------------- the 3D hands
// The held box's clip class: cartons gba, jewel cases by thickness (ps1 / ps1p PAL / ps1d multi-disc)
static int hands_box(const shelf_box *b)
{
	const bb_package *pk = b->system ? b->system->package : NULL;
	return hands_box_class(!(pk && pk->style == BB_PACKAGE_CASE), b->t);
}
// With the room's hands (room_hands.c, hands.bbh) the chosen box is taken out,
// held, turned and opened by the UI mock's baked clips, in the box's slot.
static bool hands_now(hands_shelf_clip *hc, const shelf_box **box, float slot[3])
{
	if (!shelf_scene_view) return false;   // the frame path (hands_track_frame) runs before the camera is seeded: the view only
	const shelf_box *b = shelf_scene_pulled(shelf_scene_view);
	if (!b || !room_hands_open()) return false;
	int kind = hands_box(b);
	hands_shelf_state st = { shelf_scene_view->t, shelf_scene_view->pull, shelf_scene_view->pto, shelf_scene_view->pt0, shelf_scene_view->pdur, shelf_scene_view->play_t0 >= shelf_scene_view->pt0 ? shelf_scene_view->play_t0 : -1, shelf_scene_view->side, shelf_scene_view->turn_from, shelf_scene_view->turn_steps, shelf_scene_view->turn_t0,
		shelf_scene_view->rev, shelf_scene_view->rev_t };
	*hc = hands_for_shelf(room_hands_file(), kind, g_cfg.hand_glove == HAND_MITTENS, &st);
	if (!hc->clip) return false;
	*box = b;
	slot[0] = b->x; slot[1] = shelf_scene_view->rows[shelf_scene_view->prow].base; slot[2] = 4 + b->w / 2;   // the box standing in its slot
	return true;
}

/* The pulled box is drawn by the hands; without them (a take-out that did not wait for the file) it stays in its slot on the shelf: it never vanishes into a gap */
static BB_MENU_CODE bool box_in_hands(const shelf_box *b, const shelf_box *pulled) { return b == pulled && room_hands_file(); }
bool shelf_scene_hands(void) { return shelf_scene_hands_open(); }

float shelf_scene_clip_seconds(const shelf_view *v, const char *action, float dflt)
{
	const shelf_box *b = v->pto == 1 || v->pull > .002f ? shelf_scene_pulled(v) : NULL;
	if (!b && v->row < v->nrows && v->rows[v->row].n) b = &v->rows[v->row].box[v->sel[v->row]];
	if (!b || !shelf_scene_hands_open()) return dflt;
	const hands_clip *c = hands_clip_for(room_hands_file(), action, hands_box(b), g_cfg.hand_glove == HAND_MITTENS);
	return c ? (!strncmp(action, "turn", 4) ? UI_MOTION_TURN_S : UI_MOTION_CASE_S) : dflt;
}

float shelf_scene_launch_seconds(const shelf_view *v)
{
	const shelf_box *b = shelf_scene_pulled(v);
	if (!b || !shelf_scene_hands_open()) return .9f;
	const hands_clip *c = hands_clip_for(room_hands_file(), "open", hands_box(b), g_cfg.hand_glove == HAND_MITTENS);
	return c ? UI_MOTION_LAUNCH_S : .9f;
}




// ---------------------------------------------------------------- the held case's back
static C3D_Mtx back_view, back_text_view;
// text along a line from (x, y) at angle a (0 across, -PI/2 up), at most `len` long: smaller to
// 70 %, then squeezed
static void back_text(const char *s, float x, float y, float len, float px, u32 ink, float a)
{
	C2D_Text t;
	C2D_TextBufClear(shelf_scene_state.text);
	if (!s || !*s || !C2D_TextFontParse(&t, NULL, shelf_scene_state.text, s)) return;
	C2D_TextOptimize(&t);
	float sc = text_px(px), sx = 1, tw = 0;
	C2D_TextGetDimensions(&t, sc, sc, &tw, NULL);
	if (tw > len && tw > 0) {
		float k = len / tw;
		if (k >= .7f) sc *= k;
		else { sc *= .7f; sx = k / .7f; }
	}
	C2D_ViewSave(&back_text_view);
	C2D_ViewTranslate(x, y);
	if (a) C2D_ViewRotate(a);
	C2D_DrawText(&t, C2D_WithColor, 0, 0, Z, sc * sx, sc, ink);
	C2D_ViewRestore(&back_text_view);
}
// At frame start the previous batch is finished. Upload only into linear
// memory and draw the fitted result into the existing VRAM render target.
static C3D_Tex preview_tex;
static int preview_face = -1;
int shelf_auto_face = -1;
void shelf_scene_art_changed(void)
{
	bb_shelf_back_poll(NULL, NULL, NULL, NULL);
	shelf_scene_case_back.looked = false;
	shelf_scene_case_back.tier = 0;
	shelf_scene_state.cell_row = -1;
}

void shelf_scene_preview(int face, const uint8_t *pixels, bool automatic)
{
	if (preview_tex.data) {
		video_gpu_idle();
		C3D_TexDelete(&preview_tex);
		memset(&preview_tex, 0, sizeof(preview_tex));
	}
	preview_face = face;
	int next = automatic ? face : -1;
	if (shelf_auto_face != next) {
		shelf_auto_face = next;
		shelf_scene_art_changed();
	}
	if (!pixels) return;
	int width = face == BOX_SPINE ? 32 : COVER_TEX;
	if (!C3D_TexInit(&preview_tex, width, COVER_TEX, GPU_RGB565)) return;
	memcpy(preview_tex.data, pixels, width * COVER_TEX * 2);
	C3D_TexFlush(&preview_tex);
	C3D_TexSetFilter(&preview_tex, GPU_LINEAR, GPU_LINEAR);
	C3D_TexSetWrap(&preview_tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
}

static void back_lookup(const shelf_box *b, unsigned who)
{
	shelf_scene_back *back = &shelf_scene_case_back;
	unsigned generation = bb_index_generation();
	if (back->looked && back->checked == who && generation == back->generation) return;
	if (back->looked) back->tier = 0;
	if (back->scan.data) {
		C3D_TexDelete(&back->scan);
		memset(&back->scan, 0, sizeof(back->scan));
	}
	back->looked = false;
	bb_catalog_item item;
	if (shelf_auto_face == BOX_BACK) return;
	if (!bb_library_item(b->system, b->row, &item) || item.cover_id != b->cover) return;
	bb_library_key(b->system, &item);
	if (strcmp(item.key,b->key) || generation != bb_index_generation()) return;
	u8 *packed = NULL;
	if (!bb_shelf_back_poll(item.path, &packed, &back->width, &back->height)) return;
	if (generation != bb_index_generation()) { free(packed); return; }
	back->generation = generation;
	back->checked = who;
	back->looked = true;
	if (!packed) return;
	if (C3D_TexInit(&back->scan, COVER_TEX, COVER_TEX, GPU_RGB565)) {
		memcpy(back->scan.data, packed, COVER_PACK_BYTES);
		C3D_TexFlush(&back->scan);
		C3D_TexSetFilter(&back->scan, GPU_LINEAR, GPU_LINEAR);
		C3D_TexSetWrap(&back->scan, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
		back->tier = 0;
	}
	free(packed);
}

static void back_picture(const shelf_box *b)
{
	shelf_scene_back *back = &shelf_scene_case_back;
	float scale = fminf(b->w / back->width, b->h / back->height);
	float dx = 128 * scale * back->width / b->w, dy = 128 * scale * back->height / b->h;
	const float p[4][2] = {{128-dx,128-dy}, {128+dx,128-dy}, {128+dx,128+dy}, {128-dx,128+dy}};
	float u = (float)back->width / COVER_TEX, v = 1 - (float)back->height / COVER_TEX;
	const float uv[4][2] = {{0,1}, {u,1}, {u,v}, {0,v}};
	const u32 white[4] = { 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff };
	shelf_scene_tquad(&back->scan, p, uv, white);
}

// Made in 256 x 256 units (scaled to the target); the case layout's back half shows all of it
static bool back_bake(const shelf_box *b)
{
	if (!shelf_scene_live()) return false;
	Tex3DS_SubTexture cs;
	C3D_Tex *cover = covers_get(b->cover, &cs);
	unsigned who = back_who(b), tier = cover ? covers_full(b->cover) ? 3u : 2u : 1u;
	back_lookup(b, who);
	if (who == shelf_scene_case_back.who && tier == shelf_scene_case_back.tier) return true;
	const bb_package *pk = b->system->package;
	bool gba = !(pk && pk->style == BB_PACKAGE_CASE);
	u32 c0 = b->accent ? b->accent : box_color(b), white = 0xffffffff, paper = shelf_scene_rgba(244, 244, 240, 255);
	u32 bg = gba ? shelf_scene_shade(c0, .55f) : shelf_scene_rgba(22, 23, 27, 255);
	u32 lite = shelf_scene_rgba(fminf(255, ch(c0, 0) * 1.25f + 30), fminf(255, ch(c0, 1) * 1.25f + 30), fminf(255, ch(c0, 2) * 1.25f + 30), 255);
	C2D_SceneBegin(shelf_scene_case_back.rt);
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	C2D_ViewSave(&back_view);
	C2D_ViewScale(shelf_scene_case_back.size / 256.0f, shelf_scene_case_back.size / 256.0f);
	rect(0, 0, 256, 256, bg);
	if (shelf_scene_case_back.scan.data) { back_picture(b); goto finish_back; }
	vgrad(0, 0, 256, 256, with_alpha(white, gba ? 0 : .08f), with_alpha(0xff000000, .25f));
	float x0 = 10, x1 = 246;
	const bb_package *row = box_package(b);
	// a row that prints its system's name down a band (bb_packages.h); a carton without one: the art's colour edge to edge
	bool band = gba && row && row->band_label;
	if (band) {
		const float p[4][2] = { { 0, 0 }, { 30, 0 }, { 30, 256 }, { 0, 256 } };
		const u32 c[4] = { row->spine_head, row->band, row->band, row->spine_head };
		shelf_scene_solid4(p, c);
		back_text(row->band_label, 6, 246, 236, 14, shelf_scene_rgba(232, 226, 255, 255), -PI / 2);
		x0 = 40;
	} else if (!gba) {   // the insert's spine strips at both edges, the title down the left one
		for (int i = 0; i < 2; i++) {
			float x = i ? 240 : 0;
			rect(x, 0, 16, 256, shelf_scene_rgba(12, 12, 14, 255));
			rect(x + 5, 0, 1, 256, with_alpha(white, .14f));
		}
		back_text(b->title, 13, 10, 236, 8, shelf_scene_rgba(232, 232, 232, 255), PI / 2);
		x0 = 26; x1 = 230;
	}
	back_text(b->title, x0, 12, x1 - x0, 22, white, 0);
	rect(x0, 42, x1 - x0, 2, lite);
	// two screens cut from the cover art, white-framed
	float sw = (x1 - x0 - 10) / 2, sh = sw * .67f, sy = 54;
	static const float cut[2][2] = { { .15f, .25f }, { .55f, .55f } };
	for (int i = 0; i < 2; i++) {
		float sx = x0 + i * (sw + 10);
		rect(sx - 2, sy - 2, sw + 4, sh + 4, paper);
		if (!cover) { rect(sx, sy, sw, sh, shelf_scene_shade(bg, .7f)); continue; }
		float du = cs.right - cs.left, dv = cs.bottom - cs.top, u0 = cs.left + du * cut[i][0], v0 = cs.top + dv * cut[i][1];
		const float p[4][2] = { { sx, sy }, { sx + sw, sy }, { sx + sw, sy + sh }, { sx, sy + sh } };
		const float uv[4][2] = { { u0, v0 }, { u0 + du * .32f, v0 }, { u0 + du * .32f, v0 + dv * .24f }, { u0, v0 + dv * .24f } };
		const u32 c[4] = { white, white, white, white };
		shelf_scene_tquad(cover, p, uv, c);
	}
	// the blurb: lines, not text
	for (int i = 0; i < 7; i++) {
		float y = sy + sh + 16 + i * 9;
		if (y > 256 - 34) break;
		rect(x0, y, (x1 - x0) * (i == 6 ? .55f : .92f + .06f * sinf(i * 2.3f)), 3, with_alpha(white, .55f));
	}
	// the foot: a darker strip, a blank rating box, small marks (no codes, no numbers)
	rect(band ? 30 : gba ? 0 : 16, 230, 256 - (band ? 30 : gba ? 0 : 32), 26, with_alpha(0xff000000, .35f));
	rect(x0, 234, 14, 18, paper);
	for (int i = 0; i < 3; i++) rect(x0 + 24, 236 + i * 6, (x1 - x0) * .5f, 2, with_alpha(white, .5f));
finish_back:
	C2D_ViewRestore(&back_view);
	C2D_Flush();
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
	shelf_scene_case_back.who = who;
	shelf_scene_case_back.tier = tier;
	return true;
}
// the chosen box's back, made ahead while it is browsed (settled) or in the hands
static void back_pending(void)
{
	if (!shelf_scene_live()) return;
	if (!shelf_scene_case_back.rt || shelf_scene_view->level != SHELF_ONE || shelf_scene_view->row >= shelf_scene_view->nrows || !room_hands_loaded()) return;
	const shelf_box *b = shelf_scene_pulled(shelf_scene_view);
	if (!b) {
		const shelf_row *row = &shelf_scene_view->rows[shelf_scene_view->row];
		if (!row->n || fabsf(shelf_scene_view->cur - shelf_scene_view->sel[shelf_scene_view->row]) > .3f) return;
		b = &row->box[shelf_scene_view->sel[shelf_scene_view->row]];
	}
	back_bake(b);
}

// One-shot frame-start hook, chained after the cover uploads (covers_pump).
static void (*chained)(void);
static void pre_draw(void)
{
	void (*next)(void) = chained;
	video_pre_draw = next;
	chained = NULL;
	if (next) next();
	if (shelf_scene_live()) {
		u64 t0 = svcGetSystemTick();
		shelf_scene_grain_step();
		shelf_scene_bake_pending();
		back_pending();
		shelf_scene_state.ticks[1] += svcGetSystemTick() - t0;
		room_pace_add(ROOM_PACE_SPINES, svcGetSystemTick() - t0);
	}
}
void shelf_scene_clear_pre_draw(void)
{
	if (video_pre_draw == pre_draw) {
		video_pre_draw = chained;
		chained = NULL;
	}
}
static void room_step(void);
// the hands' clip changes blend (hands.h hands_track): fed once a frame, on the shelf's clock
static hands_track hands_tr;
static void hands_track_frame(void)
{
	// shelf_scene_frame only, which has just set the view (it seeds the camera after this)
	hands_shelf_clip hc;
	const shelf_box *hb;
	float slot[3];
	bool on = shelf_scene_pulled(shelf_scene_view) && room_hands_file() && hands_now(&hc, &hb, slot);
	hands_track_set(&hands_tr, on ? hc.clip : NULL, on ? hc.t : 0, shelf_scene_view->t);
	// Options pauses the shelf clock. A blend there would never leave the old grip.
	if (preview_face >= 0) hands_tr.from = NULL;
	room_hands_use_track(&hands_tr, shelf_scene_view->t);
}

static void warm_case(void);
void shelf_scene_frame(const shelf_view *v)
{
	shelf_scene_view = v;
	shelf_scene_state.frame++;
	hands_track_frame();
	if (in_room()) room_step();
	if (video_pre_draw != pre_draw) {
		chained = video_pre_draw;
		video_pre_draw = pre_draw;
	}
}

// ---------------------------------------------------------------- the room

// A bookend closes the right end of a shelf that is not full (never the left).
// Its place is on the shelf's boxes' own depth order: scene() paints it with
// them, by distance from the camera, so it never shows through a spine.
#define BOOKEND_H 110.0f


// ---------------------------------------------------------------- the pulled box and the hand
static void case_of(const shelf_box *b, room_hands_case *box, Tex3DS_SubTexture *cs);


// ---------------------------------------------------------------- the top screen
const shelf_box *shelf_pulled_box(const shelf_view *v) { return shelf_scene_pulled(v); }



// ---------------------------------------------------------------- the Library in the room
static struct {
	bool init;
	float t, hy, hv, camx, camy, camvx, camvy;
	int row, cub;
	unsigned layout;
	float t_run;         // when the Library came on (its labels fade in)
	float cub_t;         // when the cubby in view changed (its boxes fade in)
	room_box box[ROOM_BOXES];
} L = { .cub = -1 };

// The Room's shelf scene is live: the Room look, the view set by a Room frame, its GPU parts made, the camera seeded and
// the room file loaded. Every reader of the view, the cells, logos and atlases or the camera asks this first.
BB_MENU_CODE bool shelf_scene_live(void) { return shelf_scene_view && shelf_scene_state.ready && L.init && in_room() && theme_is_room(); }
// Released (shelf_scene_release): no view, no launch, no shelf's cells, the camera seeded again by the next Room frame.
BB_MENU_CODE void shelf_scene_forget(void)
{
	free(shelf_scene_flowed.lx);
	shelf_scene_flowed = (shelf_scene_flow){ .row = -1 };
	shelf_scene_view = NULL;
	shelf_scene_launch = false;
	shelf_scene_state.cell_row = -1;
	L.init = false;
}

static float row_total(const shelf_row *row) { return row->n ? row->end - X0 + 2 : 0; }

shelf_scene_flow shelf_scene_flowed = { .row = -1 };
// Keep layout-only projection work out of the cached per-frame flow path.
static PSX3D_COLD void row_camera_bounds(const shelf_row *row)
{
	room_case_geo g;
	// Compute the viewport limits only when the row layout changes. At an
	// end, leave 12 mm beyond the outer upright (or the last box's bookend),
	// including stereo disparity and the selected spine's forward tip.
	room_pose close = room_section_pose(room_scene_file(), 0, 0, row->hmax > 0 ? row->hmax : 130, 0, 0);
	float half = 200 * close.conv / F;
	// room_case_plan_make assigns exactly one cubby to each system row.
	room_case_section(room_scene_file(), shelf_scene_flowed.first, &g);
	float upright = g.xin0 - g.xl;
	float left = g.xl - upright, right = fminf(g.xr + upright, g.xin0 + shelf_scene_flowed.cw[0] + 10);
	float lo = left + half - 12, hi = right - half + 12;
	// A short row fits whole: one stable frame, with both ends visible.
	if (lo > hi) lo = hi = (left + right) / 2;
	shelf_scene_flowed.cam_lo = lo; shelf_scene_flowed.cam_hi = hi;
}
static bool flow(int r)
{
	const room_case_plan *p = room_scene_case_plan();
	if (!p || r < 0 || r >= p->nsec || r >= shelf_scene_view->nrows || p->count[r] <= 0) return false;
	const shelf_row *row = &shelf_scene_view->rows[r];
	if (shelf_scene_flowed.row == r && shelf_scene_flowed.layout == shelf_scene_view->layout && shelf_scene_flowed.base == row->box && shelf_scene_flowed.n == row->n && shelf_scene_flowed.k == p->count[r] && shelf_scene_flowed.first == p->first[r])
		return true;
	if (row->n > shelf_scene_flowed.capacity) {
		// One allocation, aligned floats followed by one cubby number per game.
		float *next = malloc((size_t)row->n * (sizeof(float) + 1));
		if (!next) return false;
		free(shelf_scene_flowed.lx);
		shelf_scene_flowed.lx = next;
		shelf_scene_flowed.cub = (unsigned char *)(next + row->n);
		shelf_scene_flowed.capacity = row->n;
	}
	shelf_scene_flowed.row = r; shelf_scene_flowed.layout = shelf_scene_view->layout; shelf_scene_flowed.base = row->box; shelf_scene_flowed.n = row->n; shelf_scene_flowed.k = p->count[r]; shelf_scene_flowed.first = p->first[r];
	room_case_geo g;
	room_case_section(room_scene_file(), shelf_scene_flowed.first, &g);
	float cap = fmaxf(g.inner - 2, row_total(row) / shelf_scene_flowed.k), x = 0;
	int j = 0;
	memset(shelf_scene_flowed.cw, 0, sizeof(shelf_scene_flowed.cw));
	for (int i = 0; i < row->n; i++) {
		const shelf_box *b = &row->box[i];
		float gap = i ? (b->x - b->t / 2) - (row->box[i - 1].x + row->box[i - 1].t / 2) : b->x - b->t / 2 - X0;
		gap = clampf(gap, .5f, 6);
		if (x > 0 && x + gap + b->t > cap && j < shelf_scene_flowed.k - 1) { shelf_scene_flowed.cw[j] = x + 2; j++; x = 0; }
		x += gap;
		shelf_scene_flowed.cub[i] = (unsigned char)j;
		shelf_scene_flowed.lx[i] = x + b->t / 2;
		x += b->t;
	}
	shelf_scene_flowed.cw[j] = x + 2;
	row_camera_bounds(row);
	return true;
}
// The cubby showing a shelf at camera position cur (boxes, fractional), its geometry and
// how far its boxes have slid (mm)
static bool row_place(int r, float cur, int *cubby, room_case_geo *g, float *off)
{
	const shelf_row *row = &shelf_scene_view->rows[r];
	if (!flow(r)) return false;
	*off = 0;
	*cubby = shelf_scene_flowed.first;
	if (!row->n) return room_case_section(room_scene_file(), *cubby, g);
	int n = row->n;
	int i = (int)clampf(roundf(cur), 0, n - 1), i0 = (int)clampf(floorf(cur), 0, n - 1), i1 = i0 + 1 < n ? i0 + 1 : i0;
	int j = shelf_scene_flowed.cub[i];
	float lc = shelf_scene_flowed.cub[i0] == shelf_scene_flowed.cub[i1] && shelf_scene_flowed.cub[i0] == j ? lerpf(shelf_scene_flowed.lx[i0], shelf_scene_flowed.lx[i1], clampf(cur - i0, 0, 1)) : shelf_scene_flowed.lx[i];
	*cubby = shelf_scene_flowed.first + j;
	if (!room_case_section(room_scene_file(), *cubby, g)) return false;
	*off = clampf(lc - g->inner / 2, 0, fmaxf(0, shelf_scene_flowed.cw[j] - g->inner));
	return true;
}
// a section's first cubby: its label, the wall view's row
static bool first_cubby(int r, room_case_geo *g)
{
	const room_case_plan *p = room_scene_case_plan();
	return p && r >= 0 && r < p->nsec && room_case_section(room_scene_file(), p->first[r], g);
}
static float hsel_base(void)
{
	room_case_geo g;
	return first_cubby(shelf_scene_view->hsel, &g) ? g.base : 0;
}
// Aim at the chosen box until the viewport reaches this row's upright/bookend.
static bool cam_target(int r, float *x, float *base)
{
	int c;
	room_case_geo g;
	float off;
	if (!row_place(r, shelf_scene_view->cur, &c, &g, &off)) return false;
	*base = g.base;
	*x = g.cx;
	const shelf_row *row = &shelf_scene_view->rows[r];
	if (row->n) {
		int i = (int)clampf(roundf(shelf_scene_view->cur), 0, (row->n) - 1);
		*x = clampf(g.xin0 + shelf_scene_flowed.lx[i] - off, shelf_scene_flowed.cam_lo, shelf_scene_flowed.cam_hi);
	}
	return true;
}
// once per frame: the wall's row spring, the camera along the shelf, scrolling speed
// It seeds the camera (L.init), so it and its helpers above (cam_target, row_place, flow, hsel_base) run on the view
// alone: only from shelf_scene_frame and shelf_scene_top, each right after setting the view.
static void room_step(void)
{
	if (!shelf_scene_view) return;
	float dt = L.init ? clampf(shelf_scene_view->t - L.t, 0, .1f) : 0;
	L.t = shelf_scene_view->t;
	float tx, ty;
	bool aim = shelf_scene_view->nrows && cam_target(shelf_scene_view->row < shelf_scene_view->nrows ? shelf_scene_view->row : 0, &tx, &ty);
	if (!L.init) {
		L.init = true;
		L.layout = shelf_scene_view->layout;
		L.hy = hsel_base();
		L.hv = 0;
		if (aim) { L.camx = tx; L.camy = ty; }
		L.camvx = L.camvy = 0;
		return;
	}
	// Catalog metadata (Favorite/sort) may rebuild the rows while the camera moves.
	// Preserve the current pose and let the same springs reach the new target.
	L.layout = shelf_scene_view->layout;
	ui_motion_settle(&L.hy, &L.hv, hsel_base(), UI_MOTION_SETTLE_RATE, dt);
	if (aim && shelf_scene_view->zoom <= .001f) { L.camx = tx; L.camy = ty; L.camvx = L.camvy = 0; }   // walking up starts at the right cubby
	else if (aim) {
		ui_motion_settle(&L.camx, &L.camvx, tx, UI_MOTION_SETTLE_RATE, dt);
		ui_motion_settle(&L.camy, &L.camvy, ty, UI_MOTION_SETTLE_RATE, dt);
	}
}

// every field of a pose eased linearly (here F is this file's focal length macro)
_Static_assert(sizeof(room_pose) == 9 * sizeof(float), "room_pose is nine floats");
static room_pose mix_lin(const room_pose *a, const room_pose *b, float k)
{
	room_pose p;
	const float *x = (const float *)a, *y = (const float *)b;
	float *o = (float *)&p;
	for (int i = 0; i < 9; i++) o[i] = lerpf(x[i], y[i], k);
	return p;
}

static int cubbies_used(void) { const room_case_plan *p = room_scene_case_plan(); return p ? p->used : 0; }

// the spine prints this shelf needs at once (shelf_frame.h): by its thinnest box and a cubby's width
int shelf_scene_cells_needed(const shelf_row *row)
{
	if (!shelf_scene_live()) return 0;   // (cells_for's, behind it already)
	room_case_geo g;
	float thinnest = 0;
	for (int i = 0; i < row->n; i++) if (!i || row->box[i].t < thinnest) thinnest = row->box[i].t;
	return shelf_frame_cells(row->n, thinnest, room_case_section(room_scene_file(), 0, &g) ? g.inner : 0, ROOM_BOXES + 2);
}

bool shelf_scene_wall_pose(const shelf_view *v, room_pose *out)
{
	if (!in_room()) return false;
	const shelf_view *keep = shelf_scene_view;
	shelf_scene_view = v;
	float hy = L.init ? L.hy : v->nrows ? hsel_base() : 0;
	*out = room_wall_pose(room_scene_file(), cubbies_used(), hy);
	shelf_scene_view = keep;
	return true;
}

// the pulled box's slot in the room: the box standing in its place, its spine plane
static bool room_slot(const shelf_box *b, float slot[3])
{
	if (!shelf_scene_live()) return false;
	int c;
	room_case_geo g;
	float off;
	int i = (int)(b - shelf_scene_view->rows[shelf_scene_view->prow].box);
	if (i < 0 || i >= shelf_scene_view->rows[shelf_scene_view->prow].n || !row_place(shelf_scene_view->prow, shelf_scene_view->prow == shelf_scene_view->row ? shelf_scene_view->cur : shelf_scene_view->pidx, &c, &g, &off)) return false;
	slot[0] = g.xin0 + shelf_scene_flowed.lx[i] - off; slot[1] = g.base; slot[2] = UI_SHELF_SPINE_Z_MM + b->w / 2;
	return true;
}

// a point of the room on this eye's screen (400x240); false behind the camera
static bool room_project(const room_pose *p, float eye, float x, float y, float z, float *sx, float *sy)
{
	float m[16];
	room_camera(p, eye, m, NULL, NULL, NULL);
	float c[4];
	for (int r = 0; r < 4; r++) c[r] = m[r * 4] * x + m[r * 4 + 1] * y + m[r * 4 + 2] * z + m[r * 4 + 3];
	if (c[3] < 30) return false;
	// the top screen is turned a quarter: clip x is screen up, clip y screen left
	*sx = 200 - 200 * c[1] / c[3];
	*sy = 120 - 120 * c[0] / c[3];
	return true;
}

// The wall's section labels (UI mock wallLabels), on each section's first cubby: readable on
// the wall view, the highlighted one lit; they fade as the camera closes in. A name only, no
// second line: the bottom card gives the counts.
static void wall_labels(const room_pose *p)
{
	if (!shelf_scene_live()) return;
	float a = (1 - ui_motion_ease(shelf_scene_view->zoom / .5f)) * ui_motion_ease((shelf_scene_view->t - L.t_run) / .4f);
	if (a <= .01f) return;
	float eye = ui_eye * (ui_parallax / 1.5f) * p->eye * .5f;
	for (int i = 0; i < shelf_scene_view->nrows; i++) {
		room_case_geo g;
		float x, y;
		if (!first_cubby(i, &g) || !room_project(p, eye, g.cx, g.top - 14, -8, &x, &y) || y < -10 || y > 250) continue;
		const shelf_row *row = &shelf_scene_view->rows[i];
		bool on = i == shelf_scene_view->hsel;
		// a paper label in a brass holder, as on a real cubby: the system's name, the chosen one lit
		const char *label = row->system ? row->system->name : "Favorites";
		float px = fit_px(label, 118, on ? 11.5f : 10), w = text_w(px, label) + 14, h = 14;
		u32 paper = on ? shelf_scene_room->paper : shelf_scene_shade(shelf_scene_room->paper, .68f);
		rect(x - w / 2 - 1.5f, y - 9.5f, w + 3, h + 3, with_alpha(shelf_scene_shade(shelf_scene_room->brass, on ? 1 : .72f), .96f * a));
		rect(x - w / 2, y - 8, w, h, with_alpha(paper, a));
		shelf_scene_text_at(x, y + 3.5f, px, with_alpha(shelf_scene_room->plate_ink, a), C2D_AlignCenter, label);
	}
}

BB_MENU_CODE void shelf_scene_begin(const shelf_view *v, bool returning)
{
	L.t_run = returning ? v->t - .4f : v->t;
	L.cub = returning ? -2 : -1;   // a returned cubby appears with the screen's reveal
	if (returning) {
		L.init = false;   // seed the camera from the resolved shelf before drawing it
	}
}

// What a visible spine still lacks before a covered return may show it (0: its final look).
enum { SPINE_NO_CELL = 1, SPINE_NO_COLOR = 2, SPINE_NOT_TINTED = 4, SPINE_NO_MARK = 8, SPINE_NO_GAME_LOGO = 16 };
static BB_MENU_CODE unsigned spine_missing(const shelf_box *b)
{
	if (!shelf_scene_live()) return SPINE_NO_CELL;
	int c = shelf_scene_cell_of(b);
	if (c < 0) return SPINE_NO_CELL;
	Tex3DS_SubTexture s;
	unsigned m = 0;
	// No colour (none kept through a game) and not known to have no cover: learnt from its small cover
	// (read again after a game) on a coming bake.
	if (!b->color && (!b->nocover || covers_small_known(b->cover) > 0) && (!covers_small_settled(b->cover) || covers_small(b->cover, &s)))
		m |= SPINE_NO_COLOR;
	if (b->color && !shelf_scene_state.cell[c].tinted) m |= SPINE_NOT_TINTED;
	if (!shelf_scene_mark_final(b, c)) m |= SPINE_NO_MARK;
	if (!shelf_scene_game_logo_final(b, c)) m |= SPINE_NO_GAME_LOGO;
	return m;
}

// Every visible spine of the open Room shelf has its final look. No frame is submitted, but a spine's state can upload
// a texture: call it with the GPU right. A list look (PSX3D, Simple) or a Room not drawn yet has no Room view: false.
BB_MENU_CODE bool shelf_scene_settled(const shelf_view *v)
{
	if (!shelf_scene_live()) return false;
	const int row = v->level == SHELF_ONE ? v->row : v->hsel;
	if (row >= v->nrows || !v->rows[row].n) return false;
	int visible[ROOM_BOXES], count = shelf_scene_visible_spines(row, visible, ROOM_BOXES);
	for (int i = 0; i < count; i++)
		if (spine_missing(&v->rows[row].box[visible[i]])) return false;
	return count > 0;
}

BB_MENU_CODE bool shelf_scene_prime(const shelf_view *v)
{
	const int row = v->level == SHELF_ONE ? v->row : v->hsel;
	if (row >= v->nrows || !v->rows[row].n || !shelf_scene_state.ready) return true;   // before the frame that seeds the camera: the made parts only
	covers_pump();
	shelf_scene_room = theme_room(theme());
	shelf_scene_frame(v);
	if (!shelf_scene_live()) return true;   // no Room scene to wait for (the room file did not load)
	video_gpu_frame_begin();
	video_gpu_wait_previous();
	pre_draw();
	video_hold();
	int visible[ROOM_BOXES], count = shelf_scene_visible_spines(row, visible, ROOM_BOXES);
	for (int i = 0; i < count; i++)
		if (spine_missing(&v->rows[row].box[visible[i]])) return false;
	return true;
}

#ifdef BB_UI_FIXTURES
// Test-hook builds: what the visible spines have at the uncover, to time a return on a console.
void shelf_scene_ready_report(const shelf_view *v, char *out, size_t cap)
{
	const int row = v->level == SHELF_ONE ? v->row : v->hsel;
	int n = 0, cells = 0, colors = 0, tinted = 0, marks = 0, logos = 0, painted = 0, exist = 0, unknown = 0;
	if (shelf_scene_live() && row < v->nrows && v->rows[row].n) {
		int visible[ROOM_BOXES];
		n = shelf_scene_visible_spines(row, visible, ROOM_BOXES);
		for (int i = 0; i < n; i++) {
			unsigned m = spine_missing(&v->rows[row].box[visible[i]]);
			cells += !(m & SPINE_NO_CELL);
			colors += !(m & (SPINE_NO_CELL | SPINE_NO_COLOR));
			tinted += !(m & (SPINE_NO_CELL | SPINE_NOT_TINTED));
			marks += !(m & (SPINE_NO_CELL | SPINE_NO_MARK));
			logos += !(m & (SPINE_NO_CELL | SPINE_NO_GAME_LOGO));
			// The game logo baked into the spine's cell now (what the next, uncovering frame draws), and whether the
			// game has one at all: seen this session or listed on the card (-1: not known this frame).
			const shelf_box *b = &v->rows[row].box[visible[i]];
			const int c = shelf_scene_cell_of(b);
			painted += c >= 0 && shelf_scene_state.cell[c].game_logo > 0;
			const int on = b->logo ? 1 : b->cover >= 0 && b->system && b->system->spine_art ? covers_spine_on_card(b->cover) : 0;
			exist += on > 0;
			unknown += on < 0;
		}
	}
	snprintf(out, cap, "spines %d: baked %d, colors %d, tinted %d, marks %d, game logos %d; small covers %s; logos painted %d of %d on the card (%d not known)",
	         n, cells, colors, tinted, marks, logos, covers_cached_art_ready() ? "read" : "not read", painted, exist, unknown);
}
#endif

// Only behind shelf_scene_live(): its callers (shelf_scene_visible_spines, room_top) ask first.
static room_pose room_cam(void)
{
	const room_file *f = room_scene_file();
	room_pose wall = room_wall_pose(f, cubbies_used(), L.hy);
	if (shelf_scene_view->zoom <= .0005f || shelf_scene_view->row >= shelf_scene_view->nrows) return wall;
	const shelf_row *row = &shelf_scene_view->rows[shelf_scene_view->row];
	float pk = ui_motion_ease((shelf_scene_view->pull - .3f) / .5f);
	room_pose close = room_section_pose(f, L.camx, L.camy, row->hmax > 0 ? row->hmax : 130, pk, 0);
	room_pose p = room_mix(&wall, &close, shelf_scene_view->zoom);
	// a box in the hands: the clip's own camera (straight on, a little from above)
	hands_shelf_clip hc;
	const shelf_box *hb;
	float slot[3], c[7], foot[3];
	if (hands_now(&hc, &hb, slot) && hc.camera_k > 0 && room_slot(hb, slot) && room_hands_camera(hc.clip, hc.t, c, foot)) {
		// a box larger than the clip's own: the camera stands back so far that it is framed as the clip's is
		const float thw[3] = { hb->t, hb->h, hb->w };
		shelf_frame_rig(c, foot, shelf_frame_scale(thw, hc.clip->thw));
		room_pose clip = { { c[0] + slot[0], c[1] + slot[1], c[2] + slot[2] }, { c[3] + slot[0], c[4] + slot[1], c[5] + slot[2] }, F, p.eye,
			fmaxf(c[5] - c[2], 1) };
		p = mix_lin(&p, &clip, hc.camera_k);
	}
	return p;
}

/* One visibility/order contract for the atlas scheduler and both stereo eyes.
 * Cubby coordinates alone are insufficient: an overfull cubby can contain 1024
 * boxes, while the clamped end camera sees neighbors away from the selection. */
// Reject offscreen x intervals before per-box projection. The two horizontal
// homogeneous clip planes are linear in x; maximizing over the row's y range
// makes this conservative even during the pitched glide and held-case camera.
static void room_spine_xrange(const float m[16], float base, float height, float *lo, float *hi)
{
 for(int side=-1;side<=1;side+=2) {
  float a=1.06f*m[12]+side*m[4], by=1.06f*m[13]+side*m[5];
  float c=(1.06f*m[14]+side*m[6])*UI_SHELF_SPINE_Z_MM+1.06f*m[15]+side*m[7];
  c+=fmaxf(by*base,by*(base+height));
  if(a>.000001f)*lo=fmaxf(*lo,-c/a);
  else if(a<-.000001f)*hi=fminf(*hi,-c/a);
 }
}
static bool room_spine_project(const float m[16],float x,float y,float *sx,float *sy)
{
 float w=m[12]*x+m[13]*y+m[14]*UI_SHELF_SPINE_Z_MM+m[15];if(w<30)return false;
 *sx=200-200*(m[4]*x+m[5]*y+m[6]*UI_SHELF_SPINE_Z_MM+m[7])/w;
 *sy=120-120*(m[0]*x+m[1]*y+m[2]*UI_SHELF_SPINE_Z_MM+m[3])/w;return true;
}
static int room_collect_pose(int r,const room_pose *p,int *indices,int cap,int *tested)
{
 int cubby;room_case_geo g;float off;
 if(!row_place(r,row_cur(r),&cubby,&g,&off))return 0;
 const shelf_row *row=&shelf_scene_view->rows[r];int cnt=row->n;
 float matrices[2][16],xmin=g.xl,xmax=g.xr,eye_lo=1e9f,eye_hi=-1e9f;
 for(int eye=0;eye<2;eye++) {
  float e=(eye?1:-1)*(ui_parallax/1.5f)*p->eye*.5f;
  room_camera(p,e,matrices[eye],NULL,NULL,NULL);
  float lo=-1e9f,hi=1e9f;room_spine_xrange(matrices[eye],g.base,row->hmax,&lo,&hi);
  eye_lo=fminf(eye_lo,lo);eye_hi=fmaxf(eye_hi,hi);
 }
 xmin=fmaxf(xmin,eye_lo);xmax=fminf(xmax,eye_hi);
 int cub=cubby-shelf_scene_flowed.first,lo=0,hi=cnt;
 while(lo<hi){int m=(lo+hi)/2;if(shelf_scene_flowed.cub[m]<cub)lo=m+1;else hi=m;}
 int first=lo;hi=cnt;
 while(lo<hi){int m=(lo+hi)/2;if(shelf_scene_flowed.cub[m]<=cub)lo=m+1;else hi=m;}
 int end=lo;lo=first;hi=end;
 while(lo<hi){int m=(lo+hi)/2;float right=g.xin0+shelf_scene_flowed.lx[m]-off+row->box[m].t/2;if(right<xmin)lo=m+1;else hi=m;}
 first=lo;lo=first;hi=end;
 while(lo<hi){int m=(lo+hi)/2;float left=g.xin0+shelf_scene_flowed.lx[m]-off-row->box[m].t/2;if(left<=xmax)lo=m+1;else hi=m;}
 end=lo;
 int n=0;float distances[64];if(cap>64)cap=64;
 for(int i=first;i<end;i++) {
  const shelf_box *b=&row->box[i];float x=g.xin0+shelf_scene_flowed.lx[i]-off;
  if(x-b->t/2<g.xl || x+b->t/2>g.xr)continue;
  (*tested)++;bool visible=false;float distance=1e9f;
  for(int eye=0;eye<2;eye++) {
   float a,y,z,y2;
   if(!room_spine_project(matrices[eye],x-b->t/2,g.base+b->h/2,&a,&y) ||
      !room_spine_project(matrices[eye],x+b->t/2,g.base+b->h/2,&z,&y2))continue;
   if(fmaxf(a,z)>=-12 && fminf(a,z)<=412 && y>=-24 && y<=264)visible=true;
   distance=fminf(distance,fabsf((a+z)/2-200));
  }
  if(!visible)continue;
  int at=n;while(at>0 && distance<distances[at-1])at--;
  if(at>=cap)continue;
  if(n<cap)n++;
  for(int j=n-1;j>at;j--){indices[j]=indices[j-1];distances[j]=distances[j-1];}
  indices[at]=i;distances[at]=distance;
 }
 return n;
}
static __attribute__((unused)) int room_collect_spines(int r, int *indices, int cap)
{
 room_pose p=room_cam();int tested=0;return room_collect_pose(r,&p,indices,cap,&tested);
}
static int room_collect_target(int r,int *indices,int cap,int *tested)
{
 int cubby;room_case_geo g;float off;
 if(!row_place(r,row_cur(r),&cubby,&g,&off))return 0;
 const shelf_row *row=&shelf_scene_view->rows[r];if(!row->n)return 0;
 int i=(int)clampf(roundf(row_cur(r)),0,(row->n)-1);
 float x=clampf(g.xin0+shelf_scene_flowed.lx[i]-off,shelf_scene_flowed.cam_lo,shelf_scene_flowed.cam_hi);
 room_pose p=room_section_pose(room_scene_file(),x,g.base,row->hmax>0?row->hmax:130,0,0);
 return room_collect_pose(r,&p,indices,cap,tested);
}

int shelf_scene_visible_spines(int r, int *indices, int cap)
{
 if (!shelf_scene_live()) return 0;
 if (!shelf_scene_state.visible.valid || shelf_scene_state.visible.frame!=shelf_scene_state.frame || shelf_scene_state.visible.row!=r || shelf_scene_state.visible.layout!=shelf_scene_view->layout) {
  u64 start=svcGetSystemTick();
  shelf_scene_state.visible.tested=0;room_pose p=room_cam();
  shelf_scene_state.visible.n=room_collect_pose(r,&p,shelf_scene_state.visible.indices,ROOM_BOXES,&shelf_scene_state.visible.tested);
  shelf_scene_state.visible.target_n=shelf_scene_view->zoom<.98f && shelf_scene_view->pull<.01f?room_collect_target(r,shelf_scene_state.visible.target,ROOM_BOXES,&shelf_scene_state.visible.tested):0;
  shelf_scene_state.visible.frame=shelf_scene_state.frame;shelf_scene_state.visible.row=r;shelf_scene_state.visible.layout=shelf_scene_view->layout;shelf_scene_state.visible.valid=true;
  static u64 total,peak;static unsigned samples;
  u64 dt=svcGetSystemTick()-start;total+=dt;if(dt>peak)peak=dt;
  if (++samples==300) {
   log_printf("shelf: visible list avg=%lu us peak=%lu us samples=%u row=%d boxes=%d tested=%d\n",
    (unsigned long)(total/(SYSCLOCK_ARM11/1000000)/samples),(unsigned long)(peak/(SYSCLOCK_ARM11/1000000)),samples,r,shelf_scene_view->rows[r].n,shelf_scene_state.visible.tested);
   total=peak=0;samples=0;
  }
 }
 int n=shelf_scene_state.visible.n<cap?shelf_scene_state.visible.n:cap;
 memcpy(indices,shelf_scene_state.visible.indices,n*sizeof(*indices));return n;
}

// the hands and the case in the room's camera (room_library.after)
// the case in the hands: the box's cover, its readable spine for the turned case
// Only behind shelf_scene_live(): warm_case, shelf_scene_case_ready and room_hands_cb ask first.
static void case_of(const shelf_box *b, room_hands_case *box, Tex3DS_SubTexture *cs)
{
	u64 c0 = svcGetSystemTick();
	C3D_Tex *cover = covers_get(b->cover, cs);
	room_pace_add(ROOM_PACE_COVER, svcGetSystemTick() - c0);
	*box = (room_hands_case){ b->cover * 4 + (cover != NULL) * 2, cover, cs, box_color(b), { b->t, b->h, b->w } };
	if (!cover) box->wait = covers_arriving(b->cover);   // the pencil dots: its cover is on its way
	box->side = side_color(b);
	const bb_package *pk = b->system->package;
	if (cover && !(pk && pk->style == BB_PACKAGE_CASE)) {
		// a carton's front is its whole cover: the picture keeps its proportions (a case's art sits behind its lid)
		float part[4] = { cs->left, cs->top, cs->right, cs->bottom };
		shelf_frame_cover(part, cs->width, cs->height, b->w, b->h);
		cs->left = part[0]; cs->top = part[1]; cs->right = part[2]; cs->bottom = part[3];
	}
	int c = shelf_scene_cell_of(b);
	if (c >= 0) {
		float u0, v0, u1, v1;
		shelf_scene_spine_uv(c, b, &u0, &v0, &u1, &v1);
		box->spine = cell_tex(c);
		box->spine_sub = (Tex3DS_SubTexture){ 0, 0, u0, v0, u1, v1 };
		box->cover_id += 1;
		shelf_scene_state.cell[c].used = shelf_scene_state.frame;
	}
	if ((cover || shelf_scene_case_back.scan.data) && shelf_scene_case_back.rt && shelf_scene_case_back.tier && shelf_scene_case_back.who == back_who(b)) {   // its back is made (maybe still with the small cover's screens)
		box->back = &shelf_scene_case_back.tex;
		box->back_sub = (Tex3DS_SubTexture){ (u16)shelf_scene_case_back.size, (u16)shelf_scene_case_back.size, 0, 1, 1, 0 };
	}
	if (preview_tex.data && b == shelf_scene_pulled(shelf_scene_view)) {
		Tex3DS_SubTexture sub = { preview_tex.width, preview_tex.height, 0, 1, 1, 0 };
		if (preview_face == BOX_FRONT) { box->cover = &preview_tex; *cs = sub; box->wait = false; }
		if (preview_face == BOX_BACK) { box->back = &preview_tex; box->back_sub = sub; }
		if (preview_face == BOX_SPINE) { box->spine = &preview_tex; box->spine_sub = sub; }
	}
}
// The chosen box's case is made ahead, ~1.5 ms a frame, while nothing is in the hands
static void warm_case(void)
{
	if (!shelf_scene_live()) return;
	if (!room_hands_loaded() || shelf_scene_view->level != SHELF_ONE || shelf_scene_view->zoom < .5f || shelf_scene_pulled(shelf_scene_view) ||
	    shelf_scene_view->row >= shelf_scene_view->nrows || !shelf_scene_view->rows[shelf_scene_view->row].n)
		return;
	const shelf_box *b = &shelf_scene_view->rows[shelf_scene_view->row].box[shelf_scene_view->sel[shelf_scene_view->row]];
	if (shelf_scene_cell_of(b) < 0) return;   // its spine first (the case shows it when turned)
	static Tex3DS_SubTexture cs;
	room_hands_case box;
	case_of(b, &box, &cs);   // its full-size cover is asked for here, the moment it is highlighted: first in this frame's order
	// the boxes beside it come next (asked after it, so they rank behind it): taking one of them out is then instant
	const shelf_row *row = &shelf_scene_view->rows[shelf_scene_view->row];
	int at = shelf_scene_view->sel[shelf_scene_view->row];
	int reach = covers_shelf_preload_reach();
	for (int d = 1; d <= reach; d++)
		for (int side = 0; side < 2; side++) {
			int i = at + (side ? -d : d);
			if (i >= 0 && i < row->n && row->box[i].cover >= 0)
				covers_preload(row->box[i].cover);
		}
	u64 t0 = svcGetSystemTick();
	room_hands_case_warm(&box, SYSCLOCK_ARM11 / 1000 * 3 / 2);
	room_pace_add(ROOM_PACE_PRELOAD, svcGetSystemTick() - t0);
}
// The case flies out in 1.1 s, so its cover, back and texture must be there when A is pressed:
// a late one showed the plain body or the cover darkened for a moment. Called while A waits (shelf.c want_out), it
// also gives the case texture a larger share of each frame. True when all three are made, or cannot be made.
bool shelf_scene_case_ready(const shelf_view *v)
{
	// No live scene: nothing to wait for when none is made (a failed prepare, a list look, no room file): the box comes
	// out at once. Made but not drawn yet (an A on the shelf's first frame): its first frame is next.
	if (!shelf_scene_live()) return !(shelf_scene_state.ready && in_room() && theme_is_room());
	if (!room_hands_loaded() || v->row >= v->nrows || !v->rows[v->row].n) return true;
	const shelf_box *b = &v->rows[v->row].box[v->sel[v->row]];
	if (shelf_scene_cell_of(b) < 0) return false;
	static Tex3DS_SubTexture cs;
	room_hands_case box;
	case_of(b, &box, &cs);
	unsigned tier = box.cover ? covers_full(b->cover) ? 3u : 2u : 1u;   // what back_bake makes for this cover now
	bool back = !shelf_scene_case_back.rt || (shelf_scene_case_back.who == back_who(b) && shelf_scene_case_back.tier == tier);
	return room_hands_case_warm(&box, SYSCLOCK_ARM11 / 1000 * 4) && back;
}

static void room_hands_cb(const float proj[16], void *ud)
{
	(void)ud;
	if (!shelf_scene_live()) return;
	hands_shelf_clip hc;
	const shelf_box *hb;
	float slot[3];
	const shelf_box *pulled = shelf_scene_pulled(shelf_scene_view);
	if (!pulled || !hands_now(&hc, &hb, slot) || !room_slot(pulled, slot)) return;
	float place[12] = { 1, 0, 0, slot[0], 0, 1, 0, slot[1], 0, 0, 1, slot[2] };
	float at[3] = { slot[0], slot[1] + pulled->h / 2, slot[2] - 200 }, to_cam[3] = { 0, .3f, -1 };
	room_scene_hands_light(at, to_cam);
	static Tex3DS_SubTexture cs;
	room_hands_case box;
	case_of(pulled, &box, &cs);
	box.yaw_mode = hc.yaw_mode; box.yaw = hc.yaw;
	u64 h0 = svcGetSystemTick();
	room_hands_draw(hc.clip, hc.t, place, proj, &box);
	room_pace_add(ROOM_PACE_HANDS, svcGetSystemTick() - h0);
	room_hands_light(NULL);
}

static BB_MENU_CODE void room_top(void)
{
	if (!shelf_scene_live()) return;
	room_pose p = room_cam();
	room_library lib = { .hsel = shelf_scene_view->level == SHELF_ALL || shelf_scene_view->zoom < .98f ? shelf_scene_view->hsel : -1, .wall = 1 - ui_motion_ease(shelf_scene_view->zoom), .cur = -1,
		.box = L.box, .after = room_hands_cb };
	int cr = shelf_scene_active_row(), cubby;
	room_case_geo g;
	float off;
	if (cr >= 0 && row_place(cr, row_cur(cr), &cubby, &g, &off)) {
		const shelf_row *row = &shelf_scene_view->rows[cr];
		const shelf_box *pulled = shelf_scene_pulled(shelf_scene_view);
		float zs = ui_motion_ease(shelf_scene_view->zoom);
		lib.cur = cubby;
		lib.lamp = ui_motion_ease((shelf_scene_view->zoom - .6f) / .3f);   // the lamp over the cubby: on as the camera arrives (~0.2 s)
		// Draw exactly the candidates the atlas scheduler considers visible.
		int n = 0, cnt = row->n, j = cubby - shelf_scene_flowed.first;
		int indices[ROOM_BOXES], count=shelf_scene_visible_spines(cr,indices,ROOM_BOXES);
		bool ready = count > 0;
		for(int k=0;k<count;k++) {
			int i=indices[k];
			const shelf_box *b = &row->box[i];
			float x = g.xin0 + shelf_scene_flowed.lx[i] - off;
			if (box_in_hands(b, pulled)) continue;
			float near = i == shelf_scene_view->sel[cr] && shelf_scene_view->level == SHELF_ONE ? ui_motion_ease(1 - fabsf(shelf_scene_view->cur - i) * 3) * zs * (1 - shelf_scene_view->pull) : 0;
			const bb_package *pk = b->system->package;
			bool cased = pk && pk->style == BB_PACKAGE_CASE;
			lib.plastic = cased;   // one system to a row (box_light.c)
			u32 col = box_color(b);
			room_box *o = &L.box[n++];
			*o = (room_box){ x, g.base, UI_SHELF_SPINE_Z_MM - UI_SHELF_TIP_MM * near, b->t, b->h, b->w, NULL, 0, 0, 0, 0,
				b->color ? shelf_scene_mix(col, 0xff000000, .25f) : shelf_scene_mix(placeholder(b, 1), placeholder(b, 0), .55f),
				side_color(b), 1 + (cased ? .35f : 0) * near };
			int c = shelf_scene_cell_of(b);
			if (c >= 0) {
				shelf_scene_spine_uv(c, b, &o->u0, &o->v0, &o->u1, &o->v1);
				o->spine = cell_tex(c);
				shelf_scene_state.cell[c].used = shelf_scene_state.frame;   // shared visible set: keep its cell
			} else ready = false;
		}
		// a row its system does not fill: a bookend after its last box (the right end only)
		// (oiled wood as the far view's, room_shelf_texture)
		if (n < ROOM_BOXES && cnt > 0 && shelf_scene_flowed.cub[cnt - 1] == j && shelf_scene_flowed.cw[j] + 6 + 4 <= g.inner)
			L.box[n++] = (room_box){ g.xin0 + shelf_scene_flowed.cw[j] + 2 + 3, g.base, UI_SHELF_SPINE_Z_MM, 6, BOOKEND_H, 120, NULL, 0, 0, 0, 0,
				0xff386496, 0xff284a70, 1 };
		lib.nbox = n;
		// Once the highlighted cubby is painted, keep those same boxes on the way in.
		// A late atlas can still fall back to the ordinary close-up after the glide.
		if (L.cub != cubby && (ready || shelf_scene_view->zoom >= .7f)) {
			L.cub_t = L.cub == -2 ? shelf_scene_view->t - .25f : shelf_scene_view->t;
			L.cub = cubby;
		}
		if (L.cub == cubby) lib.fade = ui_motion_ease((shelf_scene_view->t - L.cub_t) / .25f);
		if (lib.fade <= .001f && lib.lamp <= .001f) lib.cur = -1;
	} else
		L.cub = -1;
	room_scene_draw_library(&p, shelf_scene_view->t, &lib);
	room_scene_overlay_begin();
	u64 l0 = svcGetSystemTick();
	wall_labels(&p);
	room_pace_add(ROOM_PACE_LABELS, svcGetSystemTick() - l0);
	room_scene_overlay_end();
}

void shelf_scene_top(const shelf_view *v)
{
	shelf_scene_room = theme_room(theme());
	const bool made = shelf_scene_room && in_room() && shelf_scene_prepare_gpu() && v->nrows;   // a failed prepare releases: the view is set after it
	shelf_scene_view = v;
	if (made && !L.init) room_step();   // drawn before the shelf's first frame (Settings shows the Room over a list look): it seeds the camera
	if (made && shelf_scene_live()) {
		if (ui_eye <= 0) {
			C2D_TextBufClear(shelf_scene_state.text);
		}
		if (preview_face >= 0 && ui_eye <= 0 && video_pre_draw != pre_draw) shelf_scene_frame(v);
		if (ui_eye <= 0) warm_case();   // after the frame's covers_focus: its cover is asked for in rank
		u64 t0 = svcGetSystemTick();
		room_top();
		u64 dt = svcGetSystemTick() - t0;
		static u64 frame_top;
		frame_top = ui_eye <= 0 ? dt : frame_top + dt;
		shelf_scene_state.ticks[0] += dt;
		room_pace_add(ROOM_PACE_TOP, dt);
		if (frame_top > shelf_scene_state.peak[0]) shelf_scene_state.peak[0] = frame_top;
		shelf_scene_state.eyes += ui_eye != 0;
		return;
	}
	// No shelf to show yet: keep the page color.
	C2D_DrawRectSolid(0, 0, Z, 400, 240, theme()->surface);
}

#ifdef __3DS__
#include "box_picker.h"
#include "bb_settings.h"
static shelf_view *options_view;
static int before_options;
static void art_show(int face, const uint8_t *pixels, bool automatic)
{
	options_view->side = options_view->turn_from = face < 0 ? before_options : face;
	options_view->turn_steps = 0;
	shelf_scene_preview(face, pixels, automatic);
}

void shelf_art_options(shelf_view *v, const bb_system_t *sys, const bb_catalog_item *item, void (*draw)(void *))
{
	const bb_package *p = sys->package;
	options_view = v;
	before_options = v->side;
	box_target art = {item->cover_id, p ? p->width : 125, p ? p->height : 125,
	                  p ? p->depth : 16, art_show, shelf_scene_art_changed};
	bb_settings_game(sys, item->path, item->key, item->title, draw, &art);
	art_show(-1, NULL, false);
	options_view = NULL;
}
#endif
