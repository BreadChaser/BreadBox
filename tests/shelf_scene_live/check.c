/* The Room's shelf scene when it is not there: every entry point of the shelf scene and the kept shelf, called in
 * every state the scene can be in, under ASan/UBSan, where a read through a NULL or released view faults (the 3DS
 * stopped on one). The real shelf_scene.c, shelf_scene_spines.c, shelf_scene_draw.c and spine_kept.c run; the room
 * file is the shipped one. Each cell runs in its own process from a fresh boot: a fault names its cell and the rest
 * still run. A scene that is not live answers as documented in shelf_scene.c (shelf_scene_live). */
#include "shelf_scene_internal.h"
#include "ui_line.h"

/* This harness exercises scene lifetimes without loading fonts. */
C2D_Font ui_line_face(C2D_Font font, const char **line, float *size, float *y, char *buf)
{
	(void)line; (void)size; (void)y; (void)buf;
	return font;
}
#include "spine_caps.h"
#include "covers_internal.h"
#include "spine_kept.h"
#include "bb_registry.h"
#include "games_dir.h"
#include "dev_switches.h"
#include <sys/wait.h>
#include <unistd.h>

bool shelf_scene_live(void);   // shelf_scene.c
#pragma weak shelf_scene_live   // (absent in older sources: the same check runs on them)
const char *__asan_default_options(void) { return "detect_leaks=0:abort_on_error=0"; }

// ---- the world around the scene: a look, the room file, the GPU
static bool look_room = true, room_loaded = true, gpu_fails;
static room_file room;
static room_case_plan plan;
bool theme_is_room(void) { return look_room; }
const room_file *room_scene_file(void) { return room_loaded ? &room : NULL; }
const room_case_plan *room_scene_case_plan(void) { return room_loaded ? &plan : NULL; }
static theme_room_t room_colors;
static theme_t the_theme = { .room = &room_colors };
const theme_t *theme(void) { return &the_theme; }
bool scene_menu_may_build(const char *what) { (void)what; return true; }
static unsigned caps_tex_live;
bool C3D_TexInit(C3D_Tex *t, u16 w, u16 h, int fmt)
{
	if (gpu_fails) return false;
	u32 bytes = fmt == GPU_RGBA8 ? (u32)w * h * 4 : fmt == GPU_RGB565 ? (u32)w * h * 2 : fmt == GPU_A4 ? ((u32)w * h + 1) / 2 : (u32)w * h;
	void *buf = calloc(1, bytes ? bytes : 4);
	assert(buf);
	*t = (C3D_Tex){ buf, bytes, w, h };
	if (fmt == GPU_LA4 && w == 256 && h == 128) caps_tex_live++;
	return true;
}
bool C3D_TexInitVRAM(C3D_Tex *t, u16 w, u16 h, int fmt) { return C3D_TexInit(t, w, h, fmt); }
void C3D_TexDelete(C3D_Tex *t)
{
	if (t->data && t->width == 256 && t->height == 128 && t->size == 256u * 128u && caps_tex_live) caps_tex_live--;
	free(t->data);
	t->data = NULL;
}
static C3D_RenderTarget target;
C3D_RenderTarget *C3D_RenderTargetCreateFromTex(C3D_Tex *t, int face, int level, int depth) { (void)t; (void)face; (void)level; (void)depth; return &target; }
static int text_buffer;
C2D_TextBuf C2D_TextBufNew(unsigned n) { (void)n; return &text_buffer; }
static unsigned page_fills;   // the plain page colour drawn where the scene would be
void C2D_DrawRectSolid(float x, float y, float z, float w, float h, u32 c) { (void)x; (void)y; (void)z; (void)c; page_fills += w >= 320 && h >= 240; }
bool shelf_scene_radial(C3D_Tex *t, bool dark) { (void)dark; return C3D_TexInit(t, 64, 64, GPU_A8); }
bool room_hands_loaded(void) { return true; }
hands_shelf_clip hands_for_shelf(const hands_file *f, int kind, bool mittens, const hands_shelf_state *s) { (void)f; (void)kind; (void)mittens; (void)s; return (hands_shelf_clip){ 0 }; }
const hands_clip *hands_clip_for(const hands_file *f, const char *action, int kind, bool mittens) { (void)f; (void)action; (void)kind; (void)mittens; return NULL; }
void hands_track_set(hands_track *t, const hands_clip *c, float at, float now) { (void)t; (void)c; (void)at; (void)now; }
bool room_hands_case_warm(const room_hands_case *c, u64 budget) { (void)c; (void)budget; return true; }
float ui_text_width(C2D_Font font, float size, const char *s) { (void)font; return size * strlen(s) / 2; }
float ui_face_baseline(int face) { (void)face; return 0; }
const char *ui_fit_ex(C2D_Font font, const char *s, float size, float min, float width, float *out_size) { (void)font; (void)min; (void)width; *out_size = size; return s; }
float shelf_scene_strip_position(const shelf_row *row, float x) { (void)row; return x; }
static u64 ticks;
u64 svcGetSystemTick(void) { return ticks += 1000; }
size_t linearSpaceFree(void) { return 1 << 20; }
size_t vramSpaceFree(void) { return 1 << 20; }
int LightLock_TryLock(LightLock *l) { (void)l; return 0; }
void *linearAlloc(size_t n) { return calloc(1, n); }
void linearFree(void *p) { free(p); }
psx3d_config g_cfg;
void (*video_pre_draw)(void);
int ui_eye;
float ui_parallax;
char bb_unreadable_dir[PATH_LEN];
const short shelf_scene_grain_region[G_COUNT][4];
static bb_system_t system_one = { .name = "Fixture" };
const bb_system_t *const bb_systems[] = { &system_one };
const unsigned bb_system_count = 1;
static covers_core_t core;
covers_core_t *covers_core = &core;
LightLock covers_list_lock;
LightEvent covers_wake;
atomic_bool covers_quit, covers_paused;
bool sw_nocovers;
bool shelf_scene_launch_settled;

// ---- one shelf of eight jewel cases in the room's first cubby
static shelf_box boxes[8];
static shelf_row rows[1];
static shelf_view view;
static void shelf_make(void)
{
	float x = 0;
	for (int i = 0; i < 8; i++) {
		boxes[i] = (shelf_box){ .system = &system_one, .row = i, .cover = i, .x = x + 7.25f, .w = 142, .h = 125, .t = 10.5f, .color = i & 1 ? 0xff336699 : 0 };
		snprintf(boxes[i].key, sizeof(boxes[i].key), "game%d", i);
		snprintf(boxes[i].title, sizeof(boxes[i].title), "Game %d", i);
		x += 12.5f;
	}
	rows[0] = (shelf_row){ .system = &system_one, .name = "Fixture", .box = boxes, .n = 8, .end = x, .hmax = 125, .s = 2 };
	view = (shelf_view){ .rows = rows, .nrows = 1, .t = 10, .level = SHELF_ONE, .row = 0, .zoom = 1, .zto = 1, .cur = 3, .layout = 1 };
	view.sel[0] = 3;
	room_section sec = { ROOM_SPINE_JEWEL, 8, 10.5f };
	room_case_plan_make(&room, &sec, 1, &plan);
}

// ---- the states
enum { BOOT, FAILED, PREPARED, LIVE, RELEASED, LIST_AFTER_ROOM, ROOM_AFTER_LIST, CAPPED_RETURN, EXPIRED_RETURN, NO_ROOM_FILE, STATES };
static const char *const state_name[STATES] = { "boot, before any prepare", "prepare failed", "prepared, no frame drawn", "live",
	"released after a visit", "list look after a Room visit", "Room look after a list look", "capped return (made, not primed)",
	"expired return (not made)", "Room look without its room file" };
static void frame(void)
{
	shelf_scene_frame(&view);
	if (video_pre_draw) video_pre_draw();   // the frame start: spine bakes
	shelf_scene_top(&view);
	shelf_scene_bottom(&view);
}
static void visit(void)
{
	assert(shelf_scene_prepare());
	shelf_scene_begin(&view, false);
	for (int i = 0; i < 3; i++) { view.t += .033f; frame(); }
}
static void enter(int s)
{
	switch (s) {
	case BOOT: break;
	case FAILED: gpu_fails = true; assert(!shelf_scene_prepare()); assert(shelf_scene_state.tried && !shelf_scene_state.ready); break;
	case PREPARED: assert(shelf_scene_prepare()); break;
	case LIVE: {
		visit(); shelf_scene_launch = true;
		// really live: the real camera sees the shelf's spines and they are baked into cells
		if (shelf_scene_live) assert(shelf_scene_live());
		int idx[ROOM_BOXES], n = shelf_scene_visible_spines(0, idx, ROOM_BOXES), cells = 0;
		assert(n > 0);
		for (int i = 0; i < n; i++) cells += shelf_scene_cell_of(&boxes[idx[i]]) >= 0;
		assert(cells > 0);
		break;
	}
	case RELEASED:
		visit(); shelf_scene_launch = true;
		assert(spine_caps_title("Atlas", 8, 103, 26, 154, 0xfff6f9fb));
		assert(caps_tex_live == 1);
		shelf_scene_release();
		// released is a state: nothing of the visit is left to read
		assert(!shelf_scene_view && !shelf_scene_launch && shelf_scene_state.cell_row == -1 && !shelf_scene_state.ready && !caps_tex_live);
		break;
	case LIST_AFTER_ROOM: visit(); shelf_scene_launch = true; look_room = false; break;
	case ROOM_AFTER_LIST: look_room = false; shelf_scene_begin(&view, false); look_room = true; break;
	case CAPPED_RETURN: visit(); shelf_scene_launch = true; shelf_scene_release(); assert(shelf_scene_prepare()); shelf_scene_begin(&view, true); break;
	case EXPIRED_RETURN: visit(); shelf_scene_launch = true; shelf_scene_release(); shelf_scene_begin(&view, true); break;
	case NO_ROOM_FILE: room_loaded = false; assert(shelf_scene_prepare()); shelf_scene_begin(&view, false); break;
	}
}

// ---- the entry points: what each answers when the scene is not live
static bool live_now(int s) { return s == LIVE; }
#define ABSENT(s) (!live_now(s))
static void ep_in_room(int s) { (void)s; (void)shelf_scene_in_room(); }
static void ep_hands(int s) { (void)s; (void)shelf_scene_hands(); }
static void ep_clip_seconds(int s) { (void)s; assert(shelf_scene_clip_seconds(&view, "pick", 1.25f) == 1.25f); }
static void ep_launch_seconds(int s) { (void)s; assert(shelf_scene_launch_seconds(&view) >= 0); }
static void ep_pulled_box(int s) { (void)s; assert(!shelf_pulled_box(&view)); }
static void ep_cells_needed(int s) { (void)s; assert(shelf_scene_cells_needed(&rows[0]) >= 0); }
static void ep_wall_pose(int s)
{
	(void)s;
	const shelf_view *was = shelf_scene_view;
	room_pose p;
	assert(shelf_scene_wall_pose(&view, &p) == room_loaded && shelf_scene_view == was);   // Home: the view it borrows is given back
}
static void ep_begin(int s) { (void)s; shelf_scene_begin(&view, false); shelf_scene_begin(&view, true); }
static void ep_settled(int s) { bool v = shelf_scene_settled(&view); if (ABSENT(s)) assert(!v); }
static void ep_prime(int s)
{
	(void)s;
	bool v = shelf_scene_prime(&view);   // seeds the scene itself (its own frame): no answer is owed but no fault
	if (!shelf_scene_state.ready) assert(v);   // nothing made: nothing to wait for
}
static void ep_visible_spines(int s) { int idx[ROOM_BOXES]; int n = shelf_scene_visible_spines(0, idx, ROOM_BOXES); if (ABSENT(s)) assert(n == 0); }
static void ep_case_ready(int s)
{
	bool v = shelf_scene_case_ready(&view);
	// not made (failed, list look, no room file, released): nothing to wait for; made, not drawn yet: wait for the first frame
	if (ABSENT(s)) assert(v == !(shelf_scene_state.ready && room_loaded && look_room));
}
static void ep_top(int s) { unsigned was = page_fills; shelf_scene_top(&view); if (!shelf_scene_state.ready) assert(page_fills > was); (void)s; }
static void ep_bottom(int s) { (void)s; shelf_scene_bottom(&view); }
static void ep_home_draws(int s)
{
	(void)s;
	shelf_card card = { .title = "Card", .nrows = 1 };
	card.row[0] = (shelf_card_row){ .label = "Row", .value = "Value" };
	shelf_scene_card(&card);
	(void)shelf_scene_line_width("A line"); shelf_scene_desk(); shelf_scene_backdrop(true); shelf_scene_backdrop(false);
	(void)shelf_scene_category_scroll();
}
static void ep_frame_start(int s) { (void)s; if (video_pre_draw) video_pre_draw(); }
static void ep_active_row(int s) { int r = shelf_scene_active_row(); if (ABSENT(s)) assert(r == -1); }
static void ep_cell_of(int s) { for (int i = 0; i < 8; i++) { int c = shelf_scene_cell_of(&boxes[i]); if (ABSENT(s)) assert(c == -1); } }
static void ep_finals(int s) { for (int i = 0; i < 8; i++) { bool m = shelf_scene_mark_final(&boxes[i], 0), g = shelf_scene_game_logo_final(&boxes[i], 0); if (ABSENT(s)) assert(!m && !g); } }
static void ep_keep_colors(int s)
{
	spine_kept_color out[32];   // spine_kept.c SPINE_KEPT_MAX
	const bb_system_t *sys = &system_one;
	int n = shelf_scene_keep_colors(out, 32, &sys);
	if (ABSENT(s)) assert(n == 0 && !sys);
}
static void ep_bake_pending(int s) { (void)s; shelf_scene_bake_pending(); }
static void ep_release(int s) { (void)s; shelf_scene_release(); shelf_scene_release(); assert(!shelf_scene_view && shelf_scene_state.cell_row == -1 && !caps_tex_live); }
static void ep_spine_caps_title(int s)
{
	unsigned before = caps_tex_live;
	bool ascii = spine_caps_title("CTR - Crash Team Racing", 8, 103, 26, 154, 0xfff6f9fb);
	bool accented = spine_caps_title("Pok\xc3\xa9mon", 8, 103, 26, 154, 0xfff6f9fb);
	bool fallback = spine_caps_title("\xe3\x83\x89\xe3\x83\xa9\xe3\x82\xaf\xe3\x82\xa8", 8, 103, 26, 154, 0xfff6f9fb);
	bool empty = spine_caps_title("", 8, 103, 26, 154, 0xfff6f9fb) || spine_caps_title(NULL, 8, 103, 26, 154, 0xfff6f9fb);
	assert(!fallback && !empty);
	if (ABSENT(s)) assert(!ascii && !accented && caps_tex_live == before);
	else assert(ascii && accented && caps_tex_live == 1);
}
static void ep_spine_caps_release(int s)
{
	(void)s;
	spine_caps_release();
	spine_caps_release();
	assert(!caps_tex_live);
}
static void ep_jewel_title(int s)
{
	unsigned before = caps_tex_live;
	shelf_scene_jewel_title("Harvest Moon - Back to Nature", 8, 103, 26, 154, 17, 0xfff6f9fb);
	shelf_scene_jewel_title("\xe3\x83\x89\xe3\x83\xa9\xe3\x82\xaf\xe3\x82\xa8", 8, 103, 26, 154, 17, 0xfff6f9fb);
	shelf_scene_jewel_title(NULL, 8, 103, 26, 154, 17, 0xfff6f9fb);
	shelf_scene_spine_title("Game", 8, 103, 26, 154, 24, 15, 0xfff6f9fb, 0);
	if (ABSENT(s)) assert(caps_tex_live == before);
}
static void ep_prepare(int s) { (void)s; (void)shelf_scene_prepare(); }
static void ep_kept(int s)
{
	(void)s;
	char path[64];
	u32 color, accent;
	bool nocover;
	spine_kept_path("Fixture", path, sizeof(path));
	covers_spine_keep(); covers_spine_note_shelf(); covers_spine_return(&system_one); (void)spine_kept_read(&system_one);
	(void)covers_spine_kept_color("game1", &color, &accent, &nocover); (void)spine_pack_wants_read(); (void)spine_pack_wants_write();
	spine_pack_read(); spine_pack_write(); spine_kept_settle(); covers_spine_files_forget(); covers_spine_kept_free();
}
#ifdef BB_UI_FIXTURES
static void ep_ready_report(int s)
{
	char what[200];
	shelf_scene_ready_report(&view, what, sizeof(what));
	if (ABSENT(s)) assert(!strncmp(what, "spines 0: baked 0,", 18) && strstr(what, "logos painted 0 of 0"));
}
static void ep_library_targets(int s) { (void)s; shelf_scene_library_targets(&view); }
#endif
static const struct { const char *name; void (*run)(int); } entries[] = {
	{ "shelf_scene_in_room", ep_in_room }, { "shelf_scene_hands", ep_hands }, { "shelf_scene_clip_seconds", ep_clip_seconds },
	{ "shelf_scene_launch_seconds", ep_launch_seconds }, { "shelf_pulled_box", ep_pulled_box }, { "shelf_scene_cells_needed", ep_cells_needed },
	{ "shelf_scene_wall_pose (Home)", ep_wall_pose }, { "shelf_scene_begin", ep_begin }, { "shelf_scene_settled (leave)", ep_settled },
	{ "shelf_scene_prime (return)", ep_prime }, { "shelf_scene_visible_spines", ep_visible_spines },
	{ "shelf_scene_case_ready (A)", ep_case_ready }, { "shelf_scene_top (draw, Settings preview)", ep_top }, { "shelf_scene_bottom", ep_bottom },
	{ "Home and dialog draws", ep_home_draws }, { "frame start (pre_draw)", ep_frame_start }, { "shelf_scene_active_row", ep_active_row },
	{ "shelf_scene_cell_of", ep_cell_of }, { "shelf_scene_mark_final / game_logo_final", ep_finals },
	{ "shelf_scene_keep_colors (launch)", ep_keep_colors }, { "shelf_scene_bake_pending", ep_bake_pending },
	{ "shelf_scene_release", ep_release }, { "shelf_scene_prepare", ep_prepare }, { "kept shelf (spine_kept.c)", ep_kept },
	{ "spine_caps_title", ep_spine_caps_title }, { "spine_caps_release", ep_spine_caps_release },
	{ "shelf_scene_jewel_title / spine_title", ep_jewel_title },
#ifdef BB_UI_FIXTURES
	{ "shelf_scene_ready_report (return report, logo counter)", ep_ready_report }, { "shelf_scene_library_targets (remote)", ep_library_targets },
#endif
};

int main(int argc, char **argv)
{
	assert(argc == 2);
	shelf_box first = {.key = "one", .cover = 7, .row = 2}, second = first;
	strcpy(second.key, "two");
	assert(back_who(&first) != back_who(&second));
	second = first;
	second.row++;
	assert(back_who(&first) != back_who(&second));
	FILE *f = fopen(argv[1], "rb");
	assert(f);
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	rewind(f);
	void *data = malloc(size);
	assert(data && fread(data, 1, size, f) == (size_t)size);
	fclose(f);
	char err[80];
	assert(room_parse(&room, data, size, err, sizeof(err)));
	shelf_make();
	const int n = sizeof(entries) / sizeof(*entries);
	int failed = 0;
	for (int s = 0; s < STATES; s++)
		for (int e = 0; e < n; e++) {
			fflush(stdout);
			pid_t pid = fork();
			assert(pid >= 0);
			if (!pid) { enter(s); entries[e].run(s); _exit(0); }
			int status;
			waitpid(pid, &status, 0);
			if (!WIFEXITED(status) || WEXITSTATUS(status)) {
				printf("FAIL  %-34s x %s\n", state_name[s], entries[e].name);
				failed++;
			}
		}
	free(data);
	if (failed) { printf("Shelf scene states: %d of %d cells FAIL\n", failed, STATES * n); return 1; }
	printf("Shelf scene states: %d states x %d entry points, no fault, every absent scene answered as documented PASS\n", STATES, n);
	return 0;
}
