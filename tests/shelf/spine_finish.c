/* Run the real atlas bake with GPU calls captured on the host. */
#include "shelf_scene_internal.h"
#include "spine_finish.h"
#include "bb_packages.h"
#include "../../systems/ps1/ps1_spine_logos.h"
#include "spine_kept.h"
static bool test_room_look = true;

shelf_scene_res shelf_scene_state;
shelf_scene_flow shelf_scene_flowed;
C3D_Mtx shelf_scene_view_saved;
const shelf_view *shelf_scene_view;
int shelf_auto_face = -1;
const u32 shelf_scene_placeholder_pal[8][2];

static room_file room;
static C3D_RenderTarget target = { .frameBuf = { .width = ATLAS, .height = ATLAS } };
static C3D_Tex *texture;
static C3D_Tex game_logo;
static bool logo_ready, logo_lowres, rotated, jewel_logo;
static unsigned logo_quads, titles;
static u8 logo_light = 115, logo_publisher = 1;
static u32 expected_keyline = 0xfffffbf8;
static const char *expected_credit = "Nintendo";
static const char *parsed_text;
static float vertices[4][2], coords[4][2];
static u32 grain_color, base_color, finish_stock;
static unsigned calls, solids, relief, quads, letters, allocations, flushes, frees;
static bool inside_finish, fail_alloc;
static int expected_kind;
static u32 expected_seed, expected_inlay;
static const char *release_name;
static int expected_cover = 65536;   // the box under test: 65536 + row for a system, the row itself for a library row
static unsigned offers;
static bool spine_held;   // a drawing holds the memory the logos gave (covers_spine_trim)
bool covers_spine_held(void) { return spine_held; }
static bool offered;
static const shelf_box *box_under_test;

bool C3D_TexInitWithParams(C3D_Tex *tex, C3D_TexCube *cube, C3D_TexInitParams params)
{
	assert(!cube && !params.onVram && params.format == GPU_L8);
	assert(params.width == 32 && params.height == 32 && params.maxLevel == 0);
	assert(!texture);
	if (fail_alloc) return false;
	tex->width = params.width;
	tex->height = params.height;
	tex->size = tex->width * tex->height;
	tex->data = calloc(1, tex->size);
	assert(tex->data);
	texture = tex;
	allocations++;
	return true;
}
void C3D_TexFlush(C3D_Tex *tex)
{
	assert(tex == texture);
	assert(tex->param == (GPU_TEXTURE_WRAP_S(GPU_REPEAT) | GPU_TEXTURE_WRAP_T(GPU_REPEAT)));
	flushes++;
}
void C3D_TexDelete(C3D_Tex *tex)
{
	assert(tex == texture);
	free(tex->data);
	texture = NULL;
	frees++;
}

void shelf_scene_tquad(C3D_Tex *tex, const float p[4][2], const float uv[4][2], const u32 c[4])
{
	if (tex == &game_logo) {
		// A jewel case sets its PlayStation head before the game logo.
		assert(logo_ready && !inside_finish && calls == 1 && quads == 1 && letters == (jewel_logo ? 1u : 0u));
		assert(p[0][0] < p[1][0] && p[0][1] < p[2][1]);
		assert(uv[0][0] == uv[1][0] && uv[0][0] < uv[2][0] && uv[0][1] < uv[1][1]);
		u32 expected = !logo_quads && expected_keyline ? expected_keyline : 0xffffffff;
		for (int i = 0; i < 4; i++) assert(c[i] == expected);
		logo_quads++;
		return;
	}
	assert(inside_finish && tex == texture);
	for (int i = 1; i < 4; i++) assert(c[i] == c[0]);
	memcpy(vertices, p, sizeof(vertices));
	memcpy(coords, uv, sizeof(coords));
	grain_color = c[0];
	quads++;
}
void shelf_scene_solid4(const float p[4][2], const u32 c[4])
{
	if (inside_finish) {
		assert(p[0][0] >= vertices[0][0] && p[0][1] >= vertices[0][1]);
		assert(p[2][0] <= vertices[2][0] && p[2][1] <= vertices[2][1]);
		static const int gains[] = { -1, -1, 1, 1 };
		assert(relief < sizeof(gains) / sizeof(gains[0]));
		assert(gains[relief] * (ch(c[0], 0) - ch(finish_stock, 0)) > 0);
		if (relief == 1) assert(ch(c[0], 0) < ch(finish_stock, 0) * .75f);
		if (relief == 2) {
			assert(p[0][0] == vertices[0][0] && p[0][1] == vertices[0][1]);
			assert(p[2][1] - p[0][1] <= 5 * K);
		}
		relief++;
	} else if (!solids) base_color = c[0];
	solids++;
}
void __real_spine_finish(float x, float y, float w, float h, int kind, u32 stock, u32 seed);
void __wrap_spine_finish(float x, float y, float w, float h, int kind, u32 stock, u32 seed)
{
	assert(!letters && !calls && solids);
	assert(kind == expected_kind && seed == expected_seed);
	if (kind == SPINE_FINISH_CARTON) assert(stock == base_color);
	if (expected_inlay) assert(kind == SPINE_FINISH_INLAY && stock == expected_inlay);
	finish_stock = stock;
	calls++;
	inside_finish = true;
	__real_spine_finish(x, y, w, h, kind, stock, seed);
	inside_finish = false;
	assert(quads == 1);
	int inset = kind == SPINE_FINISH_INLAY ? K : 0;
	assert(vertices[0][0] == x + inset && vertices[0][1] == y + inset);
	assert(vertices[2][0] == x + w - inset && vertices[2][1] == y + h - inset);
	assert(relief == (kind == SPINE_FINISH_CARTON ? 4u : 0u));
	assert((grain_color >> 24) == (kind == SPINE_FINISH_CARTON ? 255u : 32u));
	assert(coords[1][0] - coords[0][0] == (w - inset * 2) / (kind == SPINE_FINISH_CARTON ? 64 : 32));
}

static int grain_sample(float u, float v)
{
	unsigned x = (int)floorf(u * 32) & 31;
	unsigned y = (int)floorf((1 - v) * 32) & 31;
	return ((const u8 *)texture->data)[texel(x, y, 32)];
}
static void check_golden(void)
{
	finish_stock = 0xffb56c30;
	inside_finish = true;
	__real_spine_finish(0, 0, 40, 200, SPINE_FINISH_CARTON, finish_stock, 0);
	inside_finish = false;
	u32 hash = 2166136261u;
	int sum[3] = {0}, green_min = 63, green_max = 0;
	for (int y = 0; y < 32; y++)
		for (int x = 0; x < 32; x++) {
			float u = (x + .5f) / 32, v = 1 - (y + .5f) / 32;
			int l = grain_sample(u, v);
			assert(l == grain_sample(u + 1, v - 1));
			int q[3] = { (ch(grain_color, 0) * l + 127) / 255 >> 3,
				(ch(grain_color, 1) * l + 127) / 255 >> 2,
				(ch(grain_color, 2) * l + 127) / 255 >> 3 };
			for (int i = 0; i < 3; i++) sum[i] += q[i];
			if (q[1] < green_min) green_min = q[1];
			if (q[1] > green_max) green_max = q[1];
			hash = (hash ^ (q[0] << 11 | q[1] << 5 | q[2])) * 16777619u;
		}
	assert(hash == 0x92a61215 && green_max - green_min >= 3);
	for (int i = 0; i < 3; i++) {
		int flat = ch(finish_stock, i) >> (i == 1 ? 2 : 3);
		assert(abs(sum[i] - 1024 * flat) < 512);  // < half an RGB565 level
	}
	for (int y = 0; y < 32; y++)
		for (int x = 0; x < 32; x++) {
			float u = coords[0][0] + (x + .5f) / 32;
			float v = coords[0][1] - (y + .5f) / 32;
			assert(grain_sample(u, v) == grain_sample(u + 1, v - 1));
		}
}

void shelf_scene_spine_title(const char *title, float cx, float mid, float y0,
	float len, float w, float most, u32 ink, u32 outline)
{
	(void)title; (void)cx; (void)mid; (void)y0; (void)len; (void)w; (void)most;
	assert(calls == 1 && quads == 1 && (ink >> 24) == 255 && !outline);
	titles++;
	letters++;
}
void shelf_scene_jewel_title(const char *title, float cx, float mid, float y0,
	float len, float w, u32 ink)
{
	shelf_scene_spine_title(title, cx, mid, y0, len, w, 15, ink, 0);
}

bool bb_library_item(const bb_system_t *s, int row, bb_catalog_item *out)
{
	(void)s; (void)row;
	memset(out, 0, sizeof(*out));
	out->cover_id = expected_cover;
	strcpy(out->path, "roms/example");
	return true;
}
void bb_library_key(const bb_system_t *s, bb_catalog_item *out)
{ (void)s; strcpy(out->key, box_under_test->key); }
static int card_state, due_state;
bool covers_spine_kept_color(const char *key, uint32_t *color, uint32_t *accent, bool *nocover)
{ (void)key; (void)color; (void)accent; (void)nocover; return false; }
int covers_spine_on_card(int game) { (void)game; return card_state; }
static unsigned spine_due_calls;
int covers_spine_due(int game, unsigned layout) { (void)game; (void)layout; spine_due_calls++; return due_state; }
void covers_spine_offer(int game, const char *path, unsigned layout, unsigned frame, unsigned rank)
{
	(void)layout; (void)frame; (void)rank;
	assert(game == expected_cover && !strcmp(path, "roms/example"));
	offers++;
	offered = true;
}
bool covers_spine_get(int game, unsigned layout, unsigned frame, unsigned rank,
                      C3D_Tex **tex, Tex3DS_SubTexture *sub, u8 *brightness, u8 *publisher, bool *lowres)
{
	(void)layout; (void)frame; (void)rank;
	assert(game == expected_cover);
	if (!offered) return false;   // nothing asked for yet: the shelf offers it
	if (logo_ready) {
		*tex = &game_logo;
		*sub = (Tex3DS_SubTexture){ .width = 42, .height = 22, .top = 1, .right = .66f, .bottom = .66f };
		*brightness = logo_light;
		*publisher = logo_publisher;
		*lowres = logo_lowres;
	}
	return true;
}

static const char *publisher_name(u8 id) { return id == 1 ? "Nintendo" : NULL; }

static void bake_next(shelf_box *box)
{
	calls = solids = relief = quads = letters = 0;
	expected_seed = hashc(box->key);
	shelf_scene_state.frame++;
	shelf_scene_bake_pending();
	assert(calls == 1 && letters > 0);
	shelf_scene_state.frame++;
	shelf_scene_bake_pending();
	assert(calls == 1);   // a settled cell is reused
}

static void bake_logo(void)
{
 unsigned draws = expected_keyline ? 2 : 1;
 logo_quads = calls = solids = relief = quads = letters = titles = 0;
 shelf_scene_state.frame++;
 shelf_scene_bake_pending();
 assert(logo_quads == draws && !titles && letters == 1 && shelf_scene_state.cell[0].game_logo);
 shelf_scene_state.frame++;
 shelf_scene_bake_pending();
 assert(logo_quads == draws && calls == 1);
}

int main(void)
{
	static const bb_package gba = BB_PACKAGE_GBA_CARTON, gb = BB_PACKAGE_GB_CARTON;
	static const bb_package ps1 = BB_PACKAGE_JEWEL_CASE;
	static const bb_spine_art cart_spine = { .publisher_name = publisher_name };
	static const bb_spine_art gb_spine = {0};
	static const bb_system_t systems[] = {
		{.id = "gba", .spine_art = &cart_spine, .package = &gba},
		{.id = "gb", .spine_art = &gb_spine, .package = &gb},
		{.id = "gbc", .package = &gb},
		{.id = "ps1", .spine_art = &gb_spine, .package = &ps1},
		/* the shipped PlayStation: game logos only with PS1_SPINE_LOGOS */
		{.id = "ps1", .spine_art = PS1_SPINE_LOGOS ? &gb_spine : NULL, .package = &ps1},
	};
	shelf_box box = { .system = &systems[0], .t = gba.depth, .h = gba.height,
		.accent = 0xffb56c30, .key = "GBA-123", .title = "Example", .cover = 65536 };
	shelf_row row = { .box = &box, .n = 1, .hmax = box.h, .s = 1.6f };
	shelf_view view = { .rows = &row, .nrows = 1, .level = SHELF_ONE, .zoom = 1 };
	box_under_test = &box;
	shelf_scene_view = &view;
	{   /* a game started from a list look keeps no shelf, though a Room view (a stale one) is still set */
		spine_kept_color kept[4];
		const struct bb_system *sys = (const struct bb_system *)1;
		bool launch = shelf_scene_launch, ready = shelf_scene_state.ready;
		shelf_scene_launch = shelf_scene_state.ready = true;
		row.system = &systems[0];
		test_room_look = false;
		assert(shelf_scene_keep_colors(kept, 4, &sys) == 0 && !sys);
		row.system = NULL;
		test_room_look = true;
		shelf_scene_launch = launch;
		shelf_scene_state.ready = ready;
	}
	shelf_scene_state.cell_row = -1;
	shelf_scene_state.atlases = 1;
	shelf_scene_state.atlas_rt[0] = &target;

	fail_alloc = true;
	assert(!spine_finish_open() && !texture && !flushes);
	spine_finish_close();
	fail_alloc = false;
	assert(spine_finish_open() && spine_finish_open());
	assert(allocations == 1 && flushes == 1);

	expected_kind = SPINE_FINISH_CARTON;
	check_golden();
	bake_next(&box);
	float first[2] = {coords[0][0], coords[0][1]};
	view.layout++;
	bake_next(&box);
	assert(first[0] == coords[0][0] && first[1] == coords[0][1]);

	// A local legacy hit appears first, then a full-size result repaints it once.
	logo_ready = logo_lowres = true;
	bake_logo();
	assert(shelf_scene_state.cell[0].game_logo == 1);
	logo_lowres = false;
	bake_logo();
	assert(shelf_scene_state.cell[0].game_logo == 2);
	// A drawing took the logos' memory: the painted spine does not ask for its logo again until the drawing lets go.
	logo_ready = offered = false;
	unsigned asked = offers;
	spine_held = true;
	shelf_scene_state.frame++;
	shelf_scene_bake_pending();
	assert(offers == asked && shelf_scene_state.cell[0].game_logo == 2);
	spine_held = false;
	shelf_scene_state.frame++;
	shelf_scene_bake_pending();
	assert(offers == asked + 1);
	logo_ready = true;

	// A dark logo already contrasts with the stock. An unknown publisher uses the band label.
	view.layout++;
	logo_light = 0;
	logo_publisher = 0;
	expected_keyline = 0;
	expected_credit = gba.band_label;
	bake_logo();

	// A light logo on pale stock needs a dark keyline.
	view.layout++;
	box.accent = 0xffdddddd;
	logo_light = 220;
	logo_publisher = 1;
	expected_keyline = 0xff080808;
	expected_credit = "Nintendo";
	bake_logo();
	logo_ready = false;
	box.accent = 0xffb56c30;

	view.layout++;
	box.system = &systems[1];
	box.t = gb.depth;
	strcpy(box.key, "GB-456");
	bake_next(&box);
	assert(first[0] != coords[0][0] || first[1] != coords[0][1]);

	view.layout++;
	box.system = &systems[2];
	strcpy(box.key, "GBC-457");
	bake_next(&box);

	view.layout++;
	box.system = &systems[3];
	box.t = ps1.depth;
	strcpy(box.key, "PS1-789");
	expected_kind = SPINE_FINISH_INLAY;
	bake_next(&box);

	view.layout++;
	box.region = SHELF_REGION_JP;
	bake_next(&box);

	view.layout++;
	box.region = SHELF_REGION_PAL;
	release_name = "Example (Europe) (Platinum)";
	expected_inlay = 0xffc2bcb8;
	bake_next(&box);

	view.layout++;
	box.region = SHELF_REGION_US;
	release_name = "Example (USA) (Greatest Hits)";
	expected_inlay = 0xff2abf3f;
	bake_next(&box);

	// A library row (cover id 0: the shell's own rows) is offered to the logo lane like any other box.
	view.layout++;
	release_name = NULL;
	expected_inlay = 0;
	box.cover = expected_cover = 0;
	offered = false;
	offers = 0;
	bake_next(&box);
	assert(offers == 1);

	// A PlayStation logo takes the title's place on the black inlay and settles the cell like a carton's.
	view.layout++;
	release_name = NULL;
	expected_inlay = 0;
	jewel_logo = logo_ready = true;
	logo_lowres = false;
	logo_light = 200;
	logo_publisher = 0;
	expected_keyline = 0;
	bake_logo();
	assert(shelf_scene_state.cell[0].game_logo == 2);

	// A light logo on the Japanese white card gets the dark keyline.
	view.layout++;
	box.region = SHELF_REGION_JP;
	logo_light = 230;
	expected_keyline = 0xff080808;
	bake_logo();
	jewel_logo = logo_ready = false;

	// The shipped PlayStation keeps the full title: no logo is offered, waited for or drawn on its spines.
	view.layout++;
	box.system = &systems[4];
	box.region = SHELF_REGION_US;
	offered = false;
	offers = spine_due_calls = 0;
	titles = 0;
	bake_next(&box);
	assert(!offers && titles == 1);
	assert(shelf_scene_game_logo_final(&box, shelf_scene_cell_of(&box)) && !spine_due_calls);

	// A carton's logo still being read: a covered return waits when it is on the card or not known yet (the listing
	// not finished, the covers busy), never when the card has none.
	box.system = &systems[0];
	box.logo = false;
	due_state = 1;
	card_state = 1;  assert(!shelf_scene_game_logo_final(&box, shelf_scene_cell_of(&box)));
	card_state = -1; assert(!shelf_scene_game_logo_final(&box, shelf_scene_cell_of(&box)));
	card_state = 0;  assert(shelf_scene_game_logo_final(&box, shelf_scene_cell_of(&box)));
	due_state = card_state = 0;

	spine_finish_close();
	spine_finish_close();
	assert(frees == 1 && !texture);
	assert(spine_finish_open() && allocations == 2 && flushes == 2);
	spine_finish_close();
	assert(frees == 2);
	puts("spine finish: golden RGB565 grain, material geometry, lettering order and atlas reuse");
}

u64 svcGetSystemTick(void) { return 0; }
const room_file *room_scene_file(void) { return &room; }
int room_case_sections(const room_file *f) { assert(f == &room); return 1; }
int shelf_scene_visible_spines(int r, int *indices, int cap)
{
	assert(r == 0 && cap > 0);
	shelf_scene_state.visible.target[0] = *indices = 0;
	shelf_scene_state.visible.target_n = 1;
	return 1;
}
int shelf_scene_cells_needed(const shelf_row *row) { return row->n + 2; }
C3D_Tex *covers_small(int game, Tex3DS_SubTexture *sub) { (void)game; (void)sub; return NULL; }
bool covers_release_name(int game, char *out, size_t cap)
{
	(void)game;
	if (!release_name || strlen(release_name) >= cap) return false;
	strcpy(out, release_name);
	return true;
}
const u32 *covers_logo(const bb_system_t *sys, int *w, int *h)
{
	(void)sys; (void)w; (void)h;
	return NULL;
}
bool covers_logo_due(const bb_system_t *sys)
{
	(void)sys;
	return false;
}
bool covers_return_waits(void) { return false; }
bool theme_is_room(void) { return test_room_look; }
/* shelf_scene_live (shelf_scene.c): this harness makes the scene's parts itself; a list look is not live */
bool shelf_scene_live(void) { return shelf_scene_view && test_room_look; }
void covers_return_offered(void) {}
bool covers_small_settled(int game) { (void)game; return true; }
int covers_small_known(int game)
{
	(void)game;
	return -1;
}
void C3D_DepthTest(bool enable, GPU_TESTFUNC fn, GPU_WRITEMASK mask)
{
	(void)enable; (void)fn; (void)mask;
}
void C2D_Flush(void) {}
bool C3D_FrameDrawOn(C3D_RenderTarget *rt) { assert(rt == &target); return true; }
void C2D_SceneSize(u32 width, u32 height, bool tilt)
{
	assert(width == ATLAS && height == ATLAS && !tilt);
}
Result svcStoreProcessDataCache(Handle process, u32 addr, u32 size)
{
	(void)process; (void)addr; (void)size;
	assert(false);  // no logo upload during these bakes
	return 0;
}
void log_printf(const char *fmt, ...) { (void)fmt; }
void C2D_TextBufClear(C2D_TextBuf buf) { (void)buf; }
const char *C2D_TextFontParse(C2D_Text *text, C2D_Font font, C2D_TextBuf buf, const char *s)
{
	(void)text; (void)font; (void)buf;
	parsed_text = s;
	return s + strlen(s);
}
void C2D_TextOptimize(const C2D_Text *text) { (void)text; }
void C2D_TextGetDimensions(const C2D_Text *text, float sx, float sy, float *w, float *h)
{
	(void)text;
	if (w) *w = 40 * sx;
	if (h) *h = 30 * sy;
}
void C2D_ViewSave(C3D_Mtx *view) { (void)view; }
void C2D_ViewRestore(const C3D_Mtx *view) { (void)view; rotated = false; }
void C2D_ViewTranslate(float x, float y) { (void)x; (void)y; }
void C2D_ViewRotate(float angle) { assert(angle != 0); rotated = true; }
void C2D_DrawText(const C2D_Text *text, u32 flags, float x, float y, float z, float sx, float sy, ...)
{
	(void)text; (void)flags; (void)x; (void)y; (void)z; (void)sx; (void)sy;
	assert(calls == 1 && quads == 1);
	if (logo_ready && !jewel_logo) {
		assert(!strcmp(parsed_text, expected_credit));
		assert(rotated == !logo_publisher);
		if (logo_publisher) {
			float cx = (vertices[0][0] + vertices[2][0]) / 2;
			float h = vertices[2][1] - vertices[0][1];
			assert(fabsf(x + 20 * sx - cx) <= 1);
			assert(y > vertices[0][1] + h * .85f && y + 30 * sy < vertices[2][1]);
		}
	}
	letters++;
}
