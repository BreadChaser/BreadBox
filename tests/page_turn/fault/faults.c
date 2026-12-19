/* Fault injection on the real app/ui/page_turn.c (a copy built next to the stub headers in this folder): every allocation and
 * hook fallback, one scenario per process (the turn's state block is a static pointer).
 *   state-null      calloc fails for the state block: no turn, the plain present, nothing dereferenced
 *   work-null       the work block fails: plain frame
 *   linear-second   linearAlloc fails for the second picture: the first is given back, plain frame
 *   fade-release    pagetop=fade: releasing the menu puts video_pre_draw back
 *   frag-heap       plenty of heap free in total, no block large enough: no back art is read (the largest free block decides)
 *   frag-linear     linear memory between the old floor and the curl's own floor: no back art (one floor for both)
 *   roomy           the same with room to spare: the art is read once (control for the two above) */
#include <assert.h>
#include <sys/stat.h>
#include "stubs.h"
#include "platform_video.h"
#include "theme.h"
#include "page_turn.h"
#include "bb_system.h"
#include "ui_style.h"
#include "ui_guard.h"
#include "uisound.h"
#include "r15_chrome.h"

const bb_theme_pack *theme_pack_active(void) { return NULL; }

size_t f_linear_free = 8u << 20, f_heap_largest = 8u << 20, f_heap_total = 8u << 20;
static float last_open;
int f_linear_fail_after = -1, f_calloc_fail, f_later_reads, f_flushes, f_present, f_pre_draw_calls, f_curls, f_linear_live, f_heap_live, f_sounds, f_copies;
int f_effects[SFX_COUNT];
static float anim_scale = 1.0f;
static bool session;
static u32 bottom_pixel;
u32 *video_menu_bottom_pixels(void) { return &bottom_pixel; }
bool bb_session_active(void) { return session; }
bool sw_framelog;
void (*video_pre_draw)(void);
static u64 tick;
static int top_calls, bottom_calls;
static struct { const void *target; int draw_count; } snapshots[2];
static const void *curl_picture, *still_picture;
static page_curl_look curl_sheet;
static bool curl_clip;
static int stills;
static bool frame_clock_only;

extern void *__real_calloc(size_t, size_t);
extern void __real_free(void *);
static int calloc_calls;   /* f_calloc_fail = N: the Nth calloc and every one after it fails */
void *__wrap_calloc(size_t n, size_t m) { if (f_calloc_fail > 0 && ++calloc_calls >= f_calloc_fail) return NULL; void *p = __real_calloc(n, m); if (p) f_heap_live++; return p; }
void __wrap_free(void *p) { if (p) f_heap_live--; __real_free(p); }   /* the heap blocks of this file and the harness (the art buffer is taken with calloc here too): live ones are counted */
void sfx_now(int event) { f_effects[event]++; if (event == SFX_TAB) f_sounds++; }
static void ui_trace_request(int event) { (void)event; }
#include "sound_queue.inc"
void *linearAlloc(size_t n)
{
	if (f_linear_fail_after == 0) return NULL;
	if (f_linear_fail_after > 0) f_linear_fail_after--;
	f_linear_live++;
	return malloc(n);
}
void linearFree(void *p) { f_linear_live--; __real_free(p); }
size_t linearSpaceFree(void) { return f_linear_free; }
uint32_t bb_heap_available(void) { return (uint32_t)f_heap_total; }   /* the free total: counts every hole */
size_t bb_mem_heap_largest(void) { return f_heap_largest; }          /* the largest block malloc could return */
void log_printf(const char *fmt, ...) { (void)fmt; }
void C2D_Flush(void) { f_flushes++; }
u32 C2D_Color32(u8 r, u8 g, u8 b, u8 a) { return (u32)r | (u32)g << 8 | (u32)b << 16 | (u32)a << 24; }
void C3D_SyncTextureCopy(u32 *in, u32 indim, u32 *out, u32 outdim, u32 size, u32 flags)
{
 if (in == video_menu_bottom_pixels()) {
  assert(size == UI_BOTTOM_SCREEN_WIDTH * UI_SCREEN_HEIGHT * sizeof(u32));
  snapshots[f_copies % 2].target = out;
  snapshots[f_copies % 2].draw_count = bottom_calls;
 }
 f_copies++;
}
static C3D_Context ctx = { { (void *)&ctx, 240, 400 } };
C3D_Context *C3Di_GetContext(void) { return &ctx; }
void C3D_TexDelete(C3D_Tex *t) { linearFree(t->data); t->data = NULL; }
Tex3DS_Texture Tex3DS_TextureImport(const void *in, size_t n, C3D_Tex *tex, void *a, bool b) { (void)in; (void)n; (void)tex; (void)a; (void)b; return NULL; }
const Tex3DS_SubTexture *Tex3DS_GetSubTexture(Tex3DS_Texture t, size_t i) { (void)t; (void)i; return NULL; }
void Tex3DS_TextureFree(Tex3DS_Texture t) { (void)t; }
u64 svcGetSystemTick(void) { return frame_clock_only ? tick : (tick += SYSCLOCK_ARM11 / 60); }
static bool f_gpu_right = true;
bool gspHasGpuRight(void) { return f_gpu_right; }
bool aptMainLoop(void) { return true; }
void video_gpu_idle(void) {}
float theme_anim_scale(void) { return anim_scale; }
static theme_t th = { .bar = 0xff303030u, .shadow = 0xff000000u, .surface = 0xffeeeeeeu };
static theme_room_t rm = { 0xff202020u };
bool theme_is_room(void) { return true; }
const theme_t *theme(void) { return &th; }
const theme_room_t *theme_room(const theme_t *t) { (void)t; return &rm; }
u32 theme_alpha(u32 c, float a) { (void)a; return c; }
void ui_card_paper(paper_t *p) { memset(p, 0, sizeof(*p)); }
float ui_card_tilt(void) { return 0; }
void page_curl_draw(C3D_Tex *pic, float open, const page_curl_look *look)
{
 assert(curl_clip);
 curl_picture = pic->data;
 curl_sheet = *look;
 last_open = open;
 f_curls++;
}
void page_picture_still(C3D_Tex *pic)
{
 assert(curl_clip);
 still_picture = pic->data;
 stills++;
}
void page_clip(bool on) { curl_clip = on; }
void page_fan(C3D_Tex *tex, u32 mode, int n, const float pos[][2], const float uv[][2], const u32 *colour) { (void)tex; (void)mode; (void)n; (void)pos; (void)uv; (void)colour; }
static struct { void (*fn)(void *); void *arg; } later_q[64];
static int later_n;
void bb_later(int kind, void (*fn)(void *), void *arg) { (void)kind; assert(later_n < 64); later_q[later_n].fn = fn; later_q[later_n++].arg = arg; }
static void read_run(void *arg) { bb_later_file *r = arg; if (r->state != BB_LATER_QUEUED) return; r->buf = calloc(1, 16); r->size = 16; r->state = BB_LATER_DONE; }
void f_later_run(void) { for (int i = 0; i < later_n; i++) later_q[i].fn(later_q[i].arg); later_n = 0; }
void bb_later_read(int kind, bb_later_file *r) { r->state = BB_LATER_QUEUED; f_later_reads++; bb_later(kind, read_run, r); }
int bb_later_state(bb_later_file *r) { return r->state; }
void bb_later_cancel(bb_later_file *r) { if (r->state == BB_LATER_QUEUED) r->state = BB_LATER_FAILED; }
extern int __real_stat(const char *path, struct stat *st);
int __wrap_stat(const char *path, struct stat *st)
{ return strstr(path, "page_back_") ? 0 : __real_stat(path, st); }   /* the RomFS has art */

/* the app's own present: runs the passes it is given */
void video_present_vsync(bool show_game, void (*draw_top)(void *), void (*draw_bottom)(void *), void *ud)
{
	(void)show_game;
	f_present++;
	if (video_pre_draw) { f_pre_draw_calls++; video_pre_draw(); }
	if (draw_top) draw_top(ud);
	if (draw_bottom) draw_bottom(ud);
}
static void page_a(void *ud) { (void)ud; bottom_calls++; }
static void top_a(void *ud) { (void)ud; top_calls++; }
static void frames(int n)
{
	for (int i = 0; i < n; i++) {
		if (frame_clock_only) tick += SYSCLOCK_ARM11 / 60;
		ui_page_present(false, top_a, page_a, NULL);
	}
}

static void whole_page(void)
{
 frames(1);
 const r15_rect rails[] = {
  { 0, 0, R15_RAIL_W, UI_SCREEN_HEIGHT },
  { UI_BOTTOM_SCREEN_WIDTH - R15_RAIL_W, 0, R15_RAIL_W, UI_SCREEN_HEIGHT }
 };
 const page_route routes[] = { PAGE_SETTINGS_OPEN, PAGE_SETTINGS_BACK };
 for (int i = 0; i < 2; i++) {
  int old = f_copies % 2, copies = f_copies, draws = bottom_calls, blits = stills;
  assert(ui_page_navigate(routes[i]));
  frames(1);

  assert(!curl_clip);
  assert(curl_sheet.x0 == 0 && curl_sheet.y0 == 0 && curl_sheet.tilt == 0);
  assert(curl_sheet.w == UI_BOTTOM_SCREEN_WIDTH && curl_sheet.h == UI_SCREEN_HEIGHT);
  for (int side = 0; side < 2; side++) {
   const r15_rect *rail = &rails[side];
   assert(rail->x >= curl_sheet.x0 && rail->y >= curl_sheet.y0);
   assert(rail->x + rail->w <= curl_sheet.x0 + curl_sheet.w);
   assert(rail->y + rail->h <= curl_sheet.y0 + curl_sheet.h);
  }
  assert(f_copies == copies + 2 && bottom_calls == draws + 1);
  assert(snapshots[old].draw_count == draws && snapshots[old ^ 1].draw_count == draws + 1);
  assert(curl_picture == snapshots[old ^ i].target);
  assert(stills == blits + i);
  if (i) assert(still_picture == snapshots[old].target);
  frames(30);
 }
 ui_page_turn_release();
}

int main(int argc, char **argv)
{
	assert(argc == 2);
	const char *s = argv[1];
	if (!strcmp(s, "whole-page")) {
		whole_page();
	} else if (!strcmp(s, "state-null")) {
		f_calloc_fail = 1;
		assert(ui_page_turn_switch("pageturn=curl"));   /* the switches live in a small static now: they need no heap block */
		ui_page_navigate(PAGE_SETTINGS_OPEN);
		int before = f_present;
		frames(3);
		assert(f_present == before + 3 && top_calls == 3 && f_curls == 0);   /* the plain present, its top pass kept */
		assert(!ui_page_turn_busy());
		ui_page_turn_release();
	} else if (!strcmp(s, "no-gpu-right")) {
		/* HOME > Close while a question is open: the GPU right is gone, the question has returned, its caller presents
		 * once more. Nothing may reach the video layer, with or without a page turn armed. */
		frames(2);
		int before = f_present, tops = top_calls, bottoms = bottom_calls;
		f_gpu_right = false;
		ui_page_navigate(PAGE_QUESTION_BACK);
		frames(5);
		assert(f_present == before && top_calls == tops && bottom_calls == bottoms && f_curls == 0);
		f_gpu_right = true;   /* the right is back (HOME returned): frames go out again */
		frames(2);
		assert(f_present == before + 2);
		ui_page_turn_release();
	} else if (!strcmp(s, "work-null")) {
		f_calloc_fail = 2;                    /* the state block is had, the work block and every later one is not */
		frames(2);
		ui_page_navigate(PAGE_SETTINGS_OPEN);
		frames(20);
		assert(f_curls == 0 && f_linear_live == 0);
		ui_page_turn_release();
	} else if (!strcmp(s, "linear-second")) {
		frames(2);
		ui_page_navigate(PAGE_SETTINGS_OPEN);
		f_linear_fail_after = 1;              /* the first picture is had, the second is not */
		frames(20);
		assert(f_curls == 0 && f_linear_live == 0);   /* the first one given back */
		ui_page_turn_release();
		assert(f_linear_live == 0);
	} else if (!strcmp(s, "fade-release")) {
		assert(ui_page_turn_switch("pagetop=fade"));
		frames(3);                            /* the top target is seen */
		void (*mine)(void) = NULL;
		assert(video_pre_draw == mine);
		ui_page_navigate(PAGE_SETTINGS_OPEN);
		assert(video_pre_draw != NULL);       /* the top snapshot hook is installed for the first turn frame */
		ui_page_turn_release();               /* the menu closes before that frame is drawn */
		assert(video_pre_draw == NULL);       /* and it is not left behind */
		frames(2);
		ui_page_navigate(PAGE_SETTINGS_OPEN);
		assert(video_pre_draw != NULL);
		ui_page_navigate(PAGE_NOTICE_OPEN);   /* a notice interrupts before the first frame */
		assert(video_pre_draw == NULL);
		frames(1);
		assert(!f_linear_live && !f_copies && !f_sounds);
		ui_page_turn_release();
	} else if (!strcmp(s, "frag-heap") || !strcmp(s, "frag-linear") || !strcmp(s, "roomy")) {
		f_heap_total = 16u << 20;             /* plenty free in total */
		if (!strcmp(s, "frag-heap")) f_heap_largest = 256u << 10;          /* ... and no block of a megabyte */
		if (!strcmp(s, "frag-linear")) f_linear_free = UI_PAGE_BACK_LINEAR + UI_PAGE_TURN_LINEAR_KEEP + 64u * 1024;   /* above the old floor, below the curl's */
		frames(4);
		if (!strcmp(s, "roomy")) assert(f_later_reads == 1);
		else assert(f_later_reads == 0);
	} else if (!strcmp(s, "release-all")) {
		/* nothing of the turn stays in the heap or in linear memory when the menu closes (a game starts next) */
		frames(2);
		ui_page_navigate(PAGE_SETTINGS_OPEN);
		frames(6);
		assert(f_linear_live > 0 && f_heap_live > 0);   /* a turn is playing: the pictures, the work block, the state, the back's read */
		f_later_run();
		ui_page_turn_release();
		f_later_run();
		assert(f_linear_live == 0 && f_heap_live == 0);
		assert(!ui_page_turn_busy());
	} else if (!strcmp(s, "reopen-race")) {
		/* a menu reopens while the first one's read still waits in the later queue behind a slow write: each read has its own record */
		frames(3);
		assert(f_later_reads == 1);
		ui_page_turn_release();               /* the first read is taken back, still queued */
		frames(3);                            /* the second menu chooses and queues its own */
		assert(f_later_reads == 2);
		f_later_run();                        /* the later thread now passes both (ASan sees any record touched after it is gone) */
		frames(2);
		ui_page_turn_release();
		f_later_run();
		assert(f_linear_live == 0 && f_heap_live == 0);
	} else if (!strcmp(s, "sound-once")) {
		frames(2);
		assert(ui_page_navigate(PAGE_SETTINGS_OPEN) && f_sounds == 0 && turn_arm);   /* asked: the press's own sound waits */
		frames(1);
		assert(f_sounds == 1 && !turn_arm);                                  /* the turn's first frame: its sound, once */
		frames(12);
		assert(f_sounds == 1);
		ui_page_turn_release();
	} else if (!strcmp(s, "sound-reverse")) {
		frames(2);
		ui_page_navigate(PAGE_SETTINGS_OPEN);
		frames(4);
		assert(f_sounds == 1);
		assert(ui_page_navigate(PAGE_SETTINGS_BACK) && f_sounds == 1); /* the next turn sounds when drawn */
		frames(12);
		assert(f_sounds == 2);
		ui_page_turn_release();
	} else if (!strcmp(s, "same-frame")) {
		frames(2);
		ui_page_navigate(PAGE_SETTINGS_OPEN);
		assert(ui_page_navigate(PAGE_SETTINGS_BACK) && turn_arm);
		frames(20);
		assert(f_sounds == 1 && f_curls > 0 && !ui_page_turn_busy());
		ui_page_turn_release();
	} else if (!strcmp(s, "routes")) {
		static const struct { page_route route; int dir; bool sound; } routes[] = {
#define PAGE_ROUTE(id, from, to, cause, dir, sound) { PAGE_##id, PAGE_TURN_##dir, sound },
#include "page_routes.inc"
#undef PAGE_ROUTE
		};
		assert(sizeof(routes) / sizeof(*routes) == PAGE_ROUTE_COUNT);
		for (unsigned i = 0; i < PAGE_ROUTE_COUNT; i++) {
			int before = f_sounds, curls = f_curls;
			ui_page_turn_release();
			f_later_run();
			bool turns = routes[i].dir != PAGE_TURN_NEVER;
			assert(ui_page_navigate(routes[i].route) == turns);
			assert(ui_page_turn_pending(routes[i].route) == turns);
			frames(1);
			if (turns) assert((last_open < .5f) == (routes[i].dir == PAGE_TURN_IN));
			frames(20);
			assert(f_sounds - before == routes[i].sound);
			assert((f_curls > curls) == turns);
			assert(!ui_page_turn_busy() && f_linear_live == 0);
		}
		ui_page_turn_release();
		f_later_run();
		assert(!f_heap_live);
	} else if (!strcmp(s, "reopen-turn")) {
		const page_route reopen[] = { PAGE_CONTINUE_OPEN, PAGE_OLDER_OPEN, PAGE_SETTINGS_FOLDERS, PAGE_WELCOME_FOLDERS, PAGE_COLLECTION_OPEN };
		frames(1);
		for (unsigned i = 0; i < sizeof(reopen) / sizeof(*reopen); i++) {
			ui_page_turn_release();
			assert(ui_page_navigate(reopen[i]));
			int before = f_sounds;
			frames(1);
			assert(f_sounds == before + 1 && ui_page_turn_busy());
		}
		ui_page_turn_release();
		f_later_run();
		assert(!f_linear_live && !f_heap_live);
	} else if (!strcmp(s, "launch-paths")) {
		const page_route before_launch[] = { PAGE_QUESTION_OPEN, PAGE_CONTINUE_OPEN, PAGE_OLDER_OPEN, PAGE_FOLDERS_OPEN, PAGE_BOX_OPEN };
		session = true;  /* no art reads while pre-game questions and the pause use the game's memory */
		for (unsigned i = 0; i < sizeof(before_launch) / sizeof(*before_launch); i++) {
			frames(1);
			ui_page_navigate(before_launch[i]);
			frames(4);
			assert(f_linear_live == 2 && f_heap_live > 0);
			ui_page_game_started();
			assert(!f_linear_live && !f_heap_live && !f_later_reads);
		}
		ui_page_navigate(PAGE_CONTINUE_OPEN);
		frames(2);
		ui_page_navigate(PAGE_CONTINUE_BACK);
		ui_page_game_started();   /* the shared runner reports Back too */
		assert(ui_page_turn_pending(PAGE_CONTINUE_BACK));
		frames(20);
		ui_page_turn_release();
		assert(!f_linear_live && !f_heap_live);
	} else if (!strcmp(s, "psx3d")) {
		anim_scale = 0;
		assert(ui_page_turn_switch("pageturn=curl"));
		frames(1);
		for (int i = 0; i < PAGE_ROUTE_COUNT; i++) assert(!ui_page_navigate(i));
		frames(20);
		assert(!f_curls && !f_sounds && !f_linear_live && !f_later_reads);
		ui_page_turn_release();
	} else if (!strcmp(s, "sound-never-start")) {
		frames(2);
		ui_page_navigate(PAGE_SETTINGS_OPEN);
		f_linear_free = 1024;                                    /* the pictures cannot be had: the page simply changes */
		frames(3);
		assert(f_sounds == 0 && !turn_arm && f_curls == 0);    /* no turn, so no turn sound, and the press's own sound is released */
		ui_page_turn_release();
	} else if (!strcmp(s, "chained-turn")) {
		/* one more page the same way while a turn plays: its first page is the clean live picture, not the screen mid-curl */
		frames(2);
		ui_page_navigate(PAGE_SETTINGS_OPEN);
		frames(1);
		int first = f_copies;                                    /* the turn's first frame took the screen (frozen) and the live picture */
		assert(first == 2);
		frames(5);
		first = f_copies;
		assert(ui_page_navigate(PAGE_SETTINGS_OPEN));
		frames(1);
		assert(f_copies - first == 1 && f_sounds == 2);         /* the chained turn's first frame copies only the live picture */
		ui_page_turn_release();
	} else if (!strcmp(s, "rapid-entries")) {
		frame_clock_only = true;
		assert(ui_page_navigate(PAGE_COLLECTION_OPEN));
		frames(2);
		assert(ui_page_entry_blocked(PAGE_COLLECTION_OPEN, true));
		frames(18);
		assert(ui_page_entry_blocked(PAGE_COLLECTION_OPEN, true));  /* room camera still arriving after the curl */
		assert(!ui_page_entry_blocked(PAGE_COLLECTION_OPEN, false));
		assert(ui_page_navigate(PAGE_SETTINGS_OPEN));
		frames(5);
		assert(ui_page_entry_blocked(PAGE_SETTINGS_OPEN, false));
		frames(20);
		assert(!ui_page_entry_blocked(PAGE_SETTINGS_OPEN, false));
		ui_page_turn_release();
	} else if (!strcmp(s, "rapid-destructive")) {
		frame_clock_only = true;
		for (int prompt = 0; prompt < 2; prompt++) {   /* Reset and Start over use the same arrival route */
			ui_guard_t guard = {0};
			assert(ui_page_navigate(PAGE_DESTRUCTIVE_OPEN));
			for (unsigned i = 0; i <= 45; i++) {
				unsigned age = 0;
				if (ui_page_turn_busy()) ui_guard_arm(&guard, 0);
				else age = ui_guard_age(&guard, i * 1000 / 60);
				if (i == 2 || i == 20) assert(ui_guard_keys(KEY_A | KEY_B, age, UI_GUARD_DESTRUCTIVE_TICKS) == KEY_B);
				if (i == 45) assert(ui_guard_keys(KEY_A, age, UI_GUARD_DESTRUCTIVE_TICKS) == KEY_A);
				frames(1);
			}
		}
		ui_page_turn_release();
		f_later_run();
	} else if (!strcmp(s, "rapid-pause-reopen")) {
		for (int action = 0; action < 2; action++) {   /* reset, then undo and reopen Pause */
			frames(1);
			assert(ui_page_navigate(PAGE_QUESTION_BACK));
			frames(1);
			assert(ui_page_turn_busy());
			assert(!ui_page_navigate(PAGE_GAME_RESUME));
			assert(!ui_page_navigate(PAGE_PAUSE_OPEN));
			int shown = bottom_calls, curls = f_curls;
			frames(1);
			assert(bottom_calls == shown + 1 && f_curls == curls && !f_linear_live);
		}
		ui_page_turn_release();
		f_later_run();
	} else if (!strcmp(s, "drawings") || !strcmp(s, "drawings-psx3d")) {
		bool curls = !strcmp(s, "drawings");
		anim_scale = curls ? 1.0f : 0.0f;
		assert(ui_page_turn_switch("pageback=never"));
		assert(ui_page_navigate(PAGE_SETTINGS_OPEN) == curls);
		frames(1);
		assert(ui_page_turn_busy() == curls && f_linear_live == (curls ? 2 : 0));
		f_drawings(curls);
		assert(!ui_page_turn_busy() && !f_linear_live && !f_heap_live);
		int before = f_curls, sounds = f_sounds;
		frames(20);   /* Done must never send the question's closing curl to Settings. */
		assert(f_curls == before && f_sounds == sounds);
		ui_page_turn_release();
	} else
		assert(!"unknown scenario");
	printf("page-turn faults %s: ok\n", s);
	return 0;
}
