/* The page curl on the touch screen (page_turn.h): two pictures of the screen, drawn curled by page_curl_draw.c.
 *
 * Frozen: the screen as it stood when a page opened or closed, copied from the bottom target during the next
 * frame's top pass (before the bottom is cleared). Live: the page drawn this frame, copied right after it is
 * drawn. Forward, the frozen page peels off over the live one; back, the live page folds in over the frozen one.
 * A new turn can start from the clean live picture. Both pictures sit in linear memory, taken for the turn
 * and freed at the first plain frame or at release. The page draws once a frame and keeps taking input. */
#include "uisound.h"
#include <3ds.h>
#include <citro2d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "scene_batch.h"
#include "page_curl_draw.h"
#include "ui_card_internal.h"
#include "ui_pause.h"
#include "bb_save.h"
#include "bb_registry.h"
#include "c3d_abi.h"
#include "page_turn.h"
#include "platform_video.h"
#include "look_theme.h"
#include "theme.h"
#include "theme_pack.h"
#include "dev_switches.h"
#include "app_log.h"
#include "cold_code.h"
#include "ui_style.h"

#define COLS UI_SCREEN_HEIGHT         /* the bottom target is rotated: columns are screen Y */
#define ROWS UI_BOTTOM_SCREEN_WIDTH
#define TEX_W 256
#define TEX_H 512
#define PIC_BYTES UI_PAGE_PIC_BYTES   /* only the rows the screen uses, and one tile row of margin (ui_style.h: the floors are built from it) */
#define Z 1.0f
#define LOOK_TABLE (PAGE_TURN_STYLES + 1)

/* Put the switch names and log lines in text gaps to leave read-only room for fixtures. */
static const char k_turn[] BB_MENU_TEXT_CONST = "pageturn=";
static const char k_slow[] BB_MENU_TEXT_CONST = "pageslow=";
static const char k_top[] BB_MENU_TEXT_CONST = "pagetop=";
static const char k_fade[] BB_MENU_TEXT_CONST = "fade";
static const char k_curl[] BB_MENU_TEXT_CONST = "pagecurl=";
static const char k_flat[] BB_MENU_TEXT_CONST = "flat";
static const char k_back[] BB_MENU_TEXT_CONST = "pageback=";
static const char k_always[] BB_MENU_TEXT_CONST = "always";
static const char k_never[] BB_MENU_TEXT_CONST = "never";
static const char k_back_file[] BB_MENU_TEXT_CONST = "romfs:/gfx/page_back_%c%02d.t3x";
static const char k_skip[] BB_MENU_TEXT_CONST = "page turn: skipped, linear free %uK\n";
static const char k_event[] BB_MENU_TEXT_CONST = "page turn: start %d\n";
static const char k_frame[] BB_MENU_TEXT_CONST = "frame: page-turn t=%ums dir=%d open=%.4f style=%d extra=%uus\n";
static const char k_missed[] BB_MENU_TEXT_CONST = "page turn: MISSED %p\n";

/* What a curl needs only while menus that curl are open: taken from the heap when the first curl starts and given
 * back when the menu closes (ui_page_turn_release), so it costs none of the image's scarce zeroed state. */
typedef struct {
 C3D_Tex pic[2];                 /* the frozen and live pictures (linear memory only while a curl moves) */
 C3D_Tex top_old; bool top_snap, top_fading; float top_t;   /* the top screen's last picture (pagetop=fade) */
 /* the next turn's back, read ahead in the background: id (page_back_pick), -1 none chosen yet */
 struct { bool reading, ready, chosen, shown; int id; struct back_rd *rd; Tex3DS_Texture t3x; C3D_Tex tex; C2D_Image art; } bk;
} page_work;

typedef struct {
 page_turn_state m;
 page_work *w;
 bool held, turning, snap, sound;
 int frozen, style;
 page_route route;
 u64 last_tick, extra_ticks;
 void (*top)(void *), (*bottom)(void *);
 /* where the top screen's picture is, for the cross-fade */
 u32 *top_buf; int top_w, top_h; bool top_seen;
 void (*saved_pre)(void);
 int back;           /* this turn's back (0 plain) */
 bool chain;         /* a turn armed while another of the same way plays: its first page is the clean live picture, not the screen mid-curl */
 page_track track;   /* the last page frame's page (a page change with no turn is logged) */
} page_state;
/* What outlives a menu (the dev switches, how many backs the RomFS has, the order of the backs): a few bytes, so that the heap block below can be given
 * back before a game starts and nothing of the turn sits in the middle of the heap while it runs. */
typedef struct {
 s8 style_set;       /* switch pageturn=: the style + 1, LOOK_TABLE or 0: each look's */
 u8 slow;            /* switch pageslow=: the turn this many times slower (clips) */
 bool top_fade;      /* switch pagetop=fade: the top screen cross-fades (UI_PAGE_TURN_TOP_FADE_S); cut: at once */
 bool flat;          /* switch pagecurl=flat: a sharp fold (no roll) */
 s8 back_mode;       /* switch pageback=: 0 the look decides (Room only), 1 ink every turn (clips), 2 never */
 s8 lights, collages; /* how many backs of each kind the RomFS has (counted at the first menu that curls) */
 bool counted;
 s8 back_last; u8 back_seq; uint32_t back_seed;   /* the last back shown, clips' order, the pick's seed */
} page_cfg;
static page_cfg cfg BB_LATE_BSS;
/* The turn's state is a small heap block taken the first time anything asks (a switch at startup, the first page frame): static
 * zeroed state is scarce (the Game Boy build has none to spare). */
static page_state *tp BB_LATE_BSS;
BB_MENU_CODE static page_state *state(void) { return tp ? tp : (tp = calloc(1, sizeof(page_state))); }
/* Every public entry point checks state() first and falls back to the plain present / no turn when the block cannot be had; the
 * functions below it use T knowing it exists. */
#define T (*tp)
#define W (T.w)
BB_MENU_CODE static bool work_take(void) { return W || (W = calloc(1, sizeof(page_work))); }

/* A look whose animations take no time (PSX3D) never turns: the frame is the plain present, as without the curl. */
BB_MENU_CODE static int style_now(void) { return page_turn_style_for(cfg.style_set, theme_anim_scale()); }

/* pagecurl=round|flat, pageback=always|never|look */
BB_MENU_CODE static bool curl_switch(const char *arg)
{
 if (!strncmp(arg, k_curl, 9)) { cfg.flat = !strcmp(arg + 9, k_flat); return true; }
 if (!strncmp(arg, k_back, 9)) { cfg.back_mode = !strcmp(arg + 9, k_always) ? 1 : !strcmp(arg + 9, k_never) ? 2 : 0; return true; }
 return false;
}
/* pagetop=fade|cut */
BB_MENU_CODE static bool option_switch(const char *arg)
{
 if (!strncmp(arg, k_top, 8)) { cfg.top_fade = !strcmp(arg + 8, k_fade); return true; }
 return curl_switch(arg);
}
BB_MENU_CODE bool ui_page_turn_switch(const char *arg)
{
 if (!strncmp(arg, k_turn, 9)) {
  int s = page_turn_style_parse(arg + 9);
  cfg.style_set = s < 0 ? LOOK_TABLE : s + 1;   /* look (or any other word): each look's own */
  return true;
 }
 if (!strncmp(arg, k_slow, 9)) { cfg.slow = atoi(arg + 9); return true; }
 return option_switch(arg);
}

/* ---------------------------------------------------------------- the two pictures */
/* A linear RGBA8 picture of w x h texels of which only `bytes` are ever read (the screen's rows). */
BB_MENU_CODE static bool picture_init(C3D_Tex *t, int w, int h, size_t bytes)
{
 memset(t, 0, sizeof(*t));
 if (!(t->data = linearAlloc(bytes))) return false;
 memset(t->data, 0, bytes);
 GSPGPU_FlushDataCache(t->data, bytes);
 t->fmt = GPU_RGBA8; t->size = bytes; t->width = w; t->height = h;
 t->param = GPU_TEXTURE_MAG_FILTER(GPU_LINEAR) | GPU_TEXTURE_MIN_FILTER(GPU_LINEAR) |
            GPU_TEXTURE_WRAP_S(GPU_CLAMP_TO_EDGE) | GPU_TEXTURE_WRAP_T(GPU_CLAMP_TO_EDGE);
 return true;
}
BB_MENU_CODE static void pictures_free(void)
{
 if (!W) return;
 for (int i = 0; i < 2; i++) if (W->pic[i].data) linearFree(W->pic[i].data);
 if (W->top_old.data) linearFree(W->top_old.data);
 memset(W->pic, 0, sizeof(W->pic));
 memset(&W->top_old, 0, sizeof(W->top_old));
 T.held = W->top_fading = W->top_snap = false;
}
BB_MENU_CODE static bool pictures_take(void)
{
 if (T.held) return true;
 if (!work_take()) return false;
 size_t free_now = linearSpaceFree();
 if (free_now < UI_PAGE_CURL_LINEAR) {
  log_printf(k_skip, (unsigned)(free_now / 1024));
  return false;
 }
 for (int i = 0; i < 2; i++)
  if (!picture_init(&W->pic[i], TEX_W, TEX_H, PIC_BYTES)) { pictures_free(); return false; }
 T.held = true;
 return true;
}
/* The bottom target's pixels as they are now (tiled RGBA8, 240 x 320) into a 256-wide picture. Queued in order
 * with the frame's draws: the split before it sends what was drawn so far. */
BB_MENU_CODE static void copy_screen(C3D_Tex *to)
{
 C2D_Flush();
 C3D_SyncTextureCopy(video_menu_bottom_pixels(), GX_BUFFER_DIM((COLS * 8 * 4) >> 4, 0),
   (u32 *)to->data, GX_BUFFER_DIM((COLS * 8 * 4) >> 4, ((TEX_W - COLS) * 8 * 4) >> 4), COLS * ROWS * 4,
   GX_TRANSFER_RAW_COPY(1));
}
BB_MENU_CODE static void page_bottom(void *ud) { T.bottom(ud); }

/* ---------------------------------------------------------------- the top screen's cross-fade (pagetop=fade) */
BB_MENU_CODE static int pow2(int n) { int p = 8; while (p < n) p <<= 1; return p; }
/* The top target a page drew on this frame (left eye first; the size follows 1x or supersampled). */
BB_MENU_CODE static void watch_top(void)
{
 if (T.top_seen) return;
 C3D_FrameBuf *fb = &C3Di_GetContext()->fb;
 T.top_buf = (u32 *)fb->colorBuf; T.top_w = fb->width; T.top_h = fb->height; T.top_seen = true;
}
BB_MENU_CODE static void page_top(void *ud) { watch_top(); if (T.top) T.top(ud); }
/* At the start of the turn's first frame, before the top screen is cleared: keep its last picture. */
BB_MENU_CODE static void top_snap(void)
{
 video_pre_draw = T.saved_pre;
 if (T.saved_pre) T.saved_pre();
 if (!W || !W->top_snap || !W->top_old.data || !gspHasGpuRight()) return;
 W->top_snap = false;
 C2D_Flush();
 C3D_SyncTextureCopy(T.top_buf, GX_BUFFER_DIM((T.top_w * 8 * 4) >> 4, 0), (u32 *)W->top_old.data,
   GX_BUFFER_DIM((T.top_w * 8 * 4) >> 4, ((W->top_old.width - T.top_w) * 8 * 4) >> 4), T.top_w * T.top_h * 4,
   GX_TRANSFER_RAW_COPY(1));
 W->top_fading = true; W->top_t = 0;
}
BB_MENU_CODE static void top_arm(void)
{
 if (!cfg.top_fade || !T.top_buf || !work_take() || W->top_fading) return;
 if (!W->top_old.data) {
  int w = pow2(T.top_w), h = pow2(T.top_h);
  size_t bytes = (size_t)w * (T.top_h + 8) * 4;
  if (linearSpaceFree() < bytes + 2 * PIC_BYTES + UI_PAGE_TURN_LINEAR_KEEP || !picture_init(&W->top_old, w, h, bytes)) {
   memset(&W->top_old, 0, sizeof(W->top_old));
   return;
  }
 }
 W->top_snap = true;
 if (video_pre_draw != top_snap) { T.saved_pre = video_pre_draw; video_pre_draw = top_snap; }
}
/* The old top picture over the new one, fading out. */
static const float top_corners[4][2] BB_MENU_TEXT_CONST = { { 0, 0 }, { UI_TOP_SCREEN_WIDTH, 0 },
 { UI_TOP_SCREEN_WIDTH, UI_SCREEN_HEIGHT }, { 0, UI_SCREEN_HEIGHT } };
/* The top picture's place for a screen point (rotated target, 1x or supersampled). */
BB_MENU_CODE static void top_uv(float uv[4][2])
{
 const float sx = (float)T.top_w / UI_SCREEN_HEIGHT / W->top_old.width, sy = (float)T.top_h / UI_TOP_SCREEN_WIDTH / W->top_old.height;
 for (int i = 0; i < 4; i++) {
  uv[i][0] = (float)T.top_w / W->top_old.width - top_corners[i][1] * sx;
  uv[i][1] = 1 - top_corners[i][0] * sy;
 }
}
BB_MENU_CODE static void top_fade_draw(void)
{
 if (!W || !W->top_fading) return;
 float a = 1 - W->top_t / UI_PAGE_TURN_TOP_FADE_S;
 if (a <= 0) { W->top_fading = false; return; }
 float uv[4][2];
 top_uv(uv);
 u32 c = C2D_Color32(255, 255, 255, (u8)(255 * a));
 const u32 cs[4] = { c, c, c, c };
 page_fan(&W->top_old, C2DiF_Mode_ImageMult, 4, top_corners, (const float (*)[2])uv, cs);
 C2D_Flush();
}

/* ---------------------------------------------------------------- the back of the page */
/* RomFS gfx/page_back_l01.t3x... (nearly blank) and page_back_c01.t3x... (collages); ids 1..lights, then collages. */
BB_MENU_CODE static void back_path(char *path, int id)
{
 bool light = id <= cfg.lights;
 snprintf(path, 40, k_back_file, light ? 'l' : 'c', light ? id : id - cfg.lights);
}
BB_MENU_CODE static int backs_count(char kind, int most)
{
 char path[40];
 struct stat st;
 int n = 0;
 while (n < most && (snprintf(path, sizeof(path), k_back_file, kind, n + 1), !stat(path, &st))) n++;
 return n;
}
/* Whether turns show backs with ink: the Room's paper, or every look for clips; never with pageback=never. */
BB_MENU_CODE static bool backs_on(void) { return cfg.back_mode == 1 || (!cfg.back_mode && theme_is_room()); }
/* The next back: clips go round every ink back in order; otherwise page_back_pick. */
BB_MENU_CODE static int back_next(void)
{
 const int art = cfg.lights + cfg.collages;
 if (cfg.back_mode == 1) return art ? 1 + cfg.back_seq++ % art : 0;
 if (!cfg.back_seed) cfg.back_seed = (uint32_t)svcGetSystemTick() | 1;
 return page_back_pick(&cfg.back_seed, cfg.lights, cfg.collages, cfg.back_last);
}
/* The back art's read has a record of its own each time (the file name, the later thread's job). A read taken back while it still waits in the later queue
 * (behind the pause's Continue write) is popped later by that thread, which then touches its record: the record lives until the thread has passed it (a second
 * job queued right behind the read lets go) and until the menu has: no two reads ever share one, and nothing of it stays in the heap during a game. */
typedef struct back_rd { int refs; bb_later_file f; char path[40]; } back_rd;
BB_MENU_CODE static void rd_unref(void *arg)
{
 back_rd *r = arg;
 if (__atomic_sub_fetch(&r->refs, 1, __ATOMIC_ACQ_REL) == 0) free(r);
}
BB_MENU_CODE static void back_read(void)
{
 W->bk.id = 0;
 /* A paused game has little heap and linear memory: the art (a file buffer, the texture import, 64 KiB linear) is read only with room
  * to spare, else this turn has a plain back. */
 if (!page_back_memory_ok((uint32_t)bb_mem_heap_largest(), (uint32_t)linearSpaceFree())) return;
 back_rd *r = calloc(1, sizeof(*r));
 if (!r) return;
 W->bk.id = back_next();
 if (!W->bk.id) { free(r); return; }
 back_path(r->path, W->bk.id);
 r->refs = 2;
 r->f = (bb_later_file){ r->path, NULL, 0, 0, NULL };
 W->bk.rd = r;
 W->bk.reading = true;
 bb_later_read(BB_JOB_PAGE_BACK, &r->f);
 bb_later(BB_JOB_PAGE_BACK, rd_unref, r);   /* the queue is in order: this runs after the read job has been passed */
}
BB_MENU_CODE static void back_arrived(int st)
{
 back_rd *r = W->bk.rd;
 W->bk.reading = false;
 if (st == BB_LATER_DONE) W->bk.t3x = Tex3DS_TextureImport(r->f.buf, r->f.size, &W->bk.tex, NULL, false);
 free(r->f.buf);
 r->f.buf = NULL;
 rd_unref(r);
 W->bk.rd = NULL;
 const Tex3DS_SubTexture *sub = W->bk.t3x ? Tex3DS_GetSubTexture(W->bk.t3x, 0) : NULL;
 if (sub) { W->bk.art = (C2D_Image){ &W->bk.tex, sub }; W->bk.ready = true; }
}
/* Each page frame while a menu that curls is open: choose the next back and read it in the background. */
BB_MENU_CODE static void backs_poll(void)
{
 if (!backs_on() || !work_take()) return;
 if (!cfg.counted) {
  cfg.lights = (s8)backs_count('l', UI_PAGE_BACK_LIGHTS);
  cfg.collages = (s8)backs_count('c', UI_PAGE_BACK_COLLAGES);
  cfg.counted = true;
 }
 if (!W->bk.chosen) { W->bk.chosen = true; back_read(); return; }
 if (!W->bk.reading) return;
 int st = bb_later_state(&W->bk.rd->f);
 if (st == BB_LATER_DONE || st == BB_LATER_FAILED) back_arrived(st);
}
/* The back read ahead is given up (it was shown, or the menu closes); the next frame chooses another. */
BB_MENU_CODE static void back_drop(void)
{
 if (!W) return;
 if (W->bk.reading) { back_rd *r = W->bk.rd; bb_later_cancel(&r->f); free(r->f.buf); r->f.buf = NULL; rd_unref(r); }
 if (W->bk.t3x) { Tex3DS_TextureFree(W->bk.t3x); C3D_TexDelete(&W->bk.tex); }
 memset(&W->bk, 0, sizeof(W->bk));
}
/* This turn's back: the one read ahead when it has arrived (or is plain) and was not just shown, else plain paper. */
BB_MENU_CODE static void back_choose(void)
{
 bool ok = W && backs_on() && W->bk.chosen && !W->bk.shown && (!W->bk.id || W->bk.ready);
 T.back = ok ? W->bk.id : 0;
 cfg.back_last = T.back;
 if (ok) W->bk.shown = true;
}

/* ---------------------------------------------------------------- drawing */
/* Use the shaded paper colour on the back. The snapshot can have ink anywhere. */
BB_MENU_CODE static u32 back_of(u32 surface)
{
 return C2D_Color32((u8)((u8)surface * UI_PAGE_CURL_BACK_R),
  (u8)((u8)(surface >> 8) * UI_PAGE_CURL_BACK_G), (u8)((u8)(surface >> 16) * UI_PAGE_CURL_BACK_B), 255);
}
BB_MENU_CODE static void sheet_of(page_curl_look *l, const bb_theme_pack *pack)
{
 u32 surface = pack ? pack->colors.surface : theme()->bar;
 *l = (page_curl_look){ .w = ROWS, .h = COLS, .back_solid = surface | 0xff000000u };
 if (!pack || (pack->bottom.paper_style != BB_THEME_PAPER_RULED && pack->bottom.paper_style != BB_THEME_PAPER_GRID))
  return;

 int row_h = pack->bottom.row_height;
 if (row_h < BB_THEME_ROW_H_MIN) row_h = BB_THEME_ROW_H_MIN;
 if (row_h > BB_THEME_ROW_H_MAX) row_h = BB_THEME_ROW_H_MAX;
 int off_y = pack->bottom.rule_offset_y;
 if (off_y < BB_THEME_RULE_Y_MIN) off_y = BB_THEME_RULE_Y_MIN;
 if (off_y > BB_THEME_RULE_Y_MAX) off_y = BB_THEME_RULE_Y_MAX;
 l->back_solid = back_of(surface);
 l->rule = theme_alpha(pack->colors.rule_line, UI_PAGE_CURL_BACK_RULES);
 l->rule_y0 = off_y;
 l->rule_step = row_h;
}
BB_MENU_CODE static void look_now(page_curl_look *l)
{
 const theme_t *th = theme();
 const theme_room_t *room = theme_room(th);
 const bb_theme_pack *pack = theme_pack_active();
 sheet_of(l, pack);
 l->radius = cfg.flat ? 0 : UI_PAGE_CURL_RADIUS;
 l->shadow = th->shadow;
 l->ink = theme_alpha(pack ? pack->colors.ink : (room ? room->ink : th->shadow), UI_PAGE_BACK_INK_ALPHA);
 l->art = W && T.back > 0 && W->bk.ready && W->bk.id == T.back ? &W->bk.art : NULL;
}

/* ---------------------------------------------------------------- the frame */
BB_MENU_CODE static void top_pass(void *ud)
{
 u64 start = sw_framelog ? svcGetSystemTick() : 0;
 if (T.snap) { T.snap = false; copy_screen(&W->pic[T.frozen]); }   /* once, before the bottom is cleared */
 if (start) T.extra_ticks += svcGetSystemTick() - start;
 page_top(ud);
 start = sw_framelog ? svcGetSystemTick() : 0;
 top_fade_draw();
 if (start) T.extra_ticks += svcGetSystemTick() - start;
}
BB_MENU_CODE static void bottom_pass(void *ud)
{
 page_bottom(ud);
 u64 start = sw_framelog ? svcGetSystemTick() : 0;
 C3D_Tex *frozen = &W->pic[T.frozen], *live = &W->pic[T.frozen ^ 1];
 copy_screen(live);   /* the page just drawn, clean: what stays if the turn goes the other way */
 bool back = T.m.dir < 0;
 page_curl_look look;
 look_now(&look);
 page_clip(true);
 if (back) page_picture_still(frozen);   /* the outgoing sheet is underneath on Back */
 page_curl_draw(back ? live : frozen, page_turn_open(&T.m), &look);
 page_clip(false);
 if (start) T.extra_ticks += svcGetSystemTick() - start;
}
BB_MENU_CODE static void stop(void)
{
 memset(&T.m, 0, sizeof(T.m));
 T.turning = T.snap = T.chain = false;
 if (W) W->top_snap = false;
 if (video_pre_draw == top_snap) video_pre_draw = T.saved_pre;
 sfx_turn_arm(false);
}

BB_MENU_CODE bool ui_page_navigate(page_route route)
{
 page_route_rule rule = page_route_lookup(route);
 if (!rule.direction || style_now() == PAGE_TURN_OFF) {
  if (route == PAGE_GAME || route == PAGE_GAME_RESUME || route == PAGE_DRAWINGS_ENTER || route == PAGE_DRAWINGS_DONE)
   ui_page_turn_release();
  if (tp) { stop(); T.track.page = NULL; }
  return false;
 }
 if (!video_menu_bottom_pixels() || !state()) return false;
 /* Keep the last clean page if another press arrives during the curl. Several
  * calls before presentation lead to one visible destination, with one sound. */
 if (!T.m.armed) {
  top_arm();
  back_choose();
 }
 bool clean = page_turn_start(&T.m, rule.direction);
 T.m.quick = route == PAGE_DESTRUCTIVE_OPEN || route == PAGE_DRAWINGS_ERASE_OPEN;
 T.chain |= clean;
 T.sound = rule.sound;
 T.route = route;
 T.last_tick = svcGetSystemTick();
 sfx_turn_arm(rule.sound);
 return true;
}

/* Whether this frame draws the turn (and its first frame takes the pictures). */
BB_MENU_CODE static bool turn_frame(float dt, bool drawable)
{
 bool starting = T.m.armed;
 dt = page_turn_scaled_dt(cfg.slow > 1 ? dt / cfg.slow : dt, theme_anim_scale());
 bool on = page_turn_frame(&T.m, dt) && drawable && gspHasGpuRight();
 if (on && starting) {
  T.style = style_now();
  if (T.style == PAGE_TURN_OFF || !video_menu_bottom_pixels() || !pictures_take()) on = false;
  else if (T.chain) { T.frozen ^= 1; T.chain = false; }   /* the turn before left its page clean in the live picture: that is this turn's first page (the screen holds it half curled) */
  else T.snap = true;
 }
 if (starting) {
  if (on && sw_framelog) log_printf(k_event, T.m.dir);
  if (on && T.sound) sfx_page_turn();
  else sfx_turn_arm(false);
 }
 return on;
}
/* The plain present waits for the previous GPU frame before the pictures are freed. */
BB_MENU_CODE static void plain_frame(bool show_game, void (*draw_top)(void *), void (*draw_bottom)(void *), void *ud)
{
 if (T.m.dir || T.m.armed || (W && W->top_snap)) stop();
 if (W) W->top_fading = false;
 T.bottom = draw_bottom; T.top = draw_top;
 video_present_vsync(show_game, draw_top ? page_top : NULL, draw_bottom ? page_bottom : NULL, ud);
 if (W && (T.held || W->top_old.data) && gspHasGpuRight()) {
  pictures_free();
  if (W->bk.shown) back_drop();
 }
}
BB_MENU_CODE static void log_frame(u64 now)
{
 log_printf(k_frame, (unsigned)(now / (SYSCLOCK_ARM11 / 1000)), T.m.dir, page_turn_open(&T.m), T.style,
  (unsigned)(T.extra_ticks / (SYSCLOCK_ARM11 / 1000000)));
}
/* Seconds since the last page frame, and the frame's own bookkeeping (the next back, the top fade). */
BB_MENU_CODE static float frame_clock(u64 now)
{
 float dt = T.last_tick ? (float)(now - T.last_tick) / SYSCLOCK_ARM11 : UI_PAGE_TURN_ARM_S * 2;
 T.last_tick = now;
 T.top_seen = false;
 if (style_now() != PAGE_TURN_OFF && !bb_session_active()) backs_poll();
 if (W && W->top_fading) W->top_t += dt > UI_PAGE_TURN_STEP_S ? UI_PAGE_TURN_STEP_S : dt;
 return dt;
}
BB_MENU_CODE void ui_page_present(bool show_game, void (*draw_top)(void *), void (*draw_bottom)(void *), void *ud)
{
 /* No GPU work without the GPU right. Every menu frame, question and pause card comes through here: a question that
  * HOME > Close ended returns false and its caller presents once more (the PlayStation pause card's "Restart game?"). */
 if (!gspHasGpuRight()) return;
 if ((!tp && style_now() == PAGE_TURN_OFF) || !state()) { video_present_vsync(show_game, draw_top, draw_bottom, ud); return; }
 u64 now = svcGetSystemTick();
 float dt = frame_clock(now);
 /* a different page than the last frame's with no turn armed or playing (and the look turns pages at all): a page
  * change that skipped its turn */
 if (page_track_frame(&T.track, (const void *)draw_bottom, T.m.dir || T.m.armed || style_now() == PAGE_TURN_OFF) && sw_framelog)
  log_printf(k_missed, (const void *)draw_bottom);
 u64 start = sw_framelog ? svcGetSystemTick() : 0;
 T.turning = turn_frame(dt, draw_bottom != NULL);
 T.extra_ticks = start ? svcGetSystemTick() - start : 0;
 if (!T.turning) { plain_frame(show_game, draw_top, draw_bottom, ud); return; }
 T.top = draw_top; T.bottom = draw_bottom;
 video_present_vsync(show_game, top_pass, bottom_pass, ud);
 if (sw_framelog) log_frame(now);
}

BB_MENU_CODE bool ui_page_turn_pending(page_route route) { return tp && T.m.armed && T.route == route; }
/* The runners report here once their launch questions have finished. A Back
 * hands control directly to the menu, which still needs its outgoing turn. */
BB_MENU_CODE void ui_page_game_started(void)
{
 if (ui_page_turn_pending(PAGE_CONTINUE_BACK)) return;
 ui_page_navigate(PAGE_GAME);
 sfx_flush();   /* a confirmed handoff plays the queued answer once, with no closing turn */
}
BB_MENU_CODE bool ui_page_turn_busy(void) { return tp && page_turn_busy(&T.m); }
BB_MENU_CODE bool ui_page_entry_blocked(page_route route, bool camera_arriving)
{
 return camera_arriving || (tp && T.route == route && page_turn_busy(&T.m));
}
BB_MENU_CODE bool ui_page_turns(void) { return page_turn_style_for(cfg.style_set, theme_anim_scale()) != PAGE_TURN_OFF; }

BB_MENU_CODE void ui_page_turn_release(void)
{
 if (!tp) return;
 stop();
 T.track.page = NULL;
 if (W) {
  if (!aptMainLoop() || !gspHasGpuRight()) return;   /* no GPU work now: given back by the next page frame */
  video_gpu_idle();
  pictures_free();
  back_drop();
  free(W);
  W = NULL;
 }
 free(tp);   /* the menu closes: nothing of the turn stays in the heap (a game starts, or the next menu asks again) */
 tp = NULL;
}
