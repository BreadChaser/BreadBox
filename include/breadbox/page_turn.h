// The page turn between a menu and its sub pages: one shared transition for the touch screen.
// A sub page opening peels the old page away from its bottom-right corner: the corner lifts, rolls over and the page
// folds off toward the top-left, its back showing on the flap. Going back folds the earlier page back in from the same
// corner. The pages keep running underneath: the curl only draws two pictures of the touch screen on the GPU.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { PAGE_TURN_OFF, PAGE_TURN_CURL, PAGE_TURN_STYLES };

// ---------------------------------------------------------------- timing (portable, host test page-turn)
typedef struct {
 int dir;         // +1 the old page folds away, -1 the earlier page folds back in, 0 at rest
 float t;         // 0..1 through the current stretch of the turn
 bool armed;      // a page changed: the next presented frame starts its turn
 int armed_dir;
 bool shown;      // the turn has presented a frame: the live picture holds a clean page
 bool quick;      // a destructive question starts its visible wait after a shorter curl
} page_turn_state;

float page_turn_duration(int dir);
// 0: the page lies flat; 1: it has folded away. Forward goes 0 -> 1, back 1 -> 0.
float page_turn_open(const page_turn_state *s);
// Arm the next presented frame. True: the outgoing page is already in the clean live picture.
bool page_turn_start(page_turn_state *s, int dir);
// One presented frame dt seconds after the last. True: this frame draws the turn.
bool page_turn_frame(page_turn_state *s, float dt);
bool page_turn_busy(const page_turn_state *s);
int page_turn_style_parse(const char *word);   // curl|off, -1 for anything else
// The look's animation time scale (theme_anim_scale): 0 = no turn at all (the page simply switches, as without the
// curl); otherwise the turn takes this share of its designed time (0.5: half as long).
bool page_turn_animates(float scale);
// The style a turn plays: `forced` is a pageturn= switch's style + 1 (0: none given, so the look decides), `scale` the
// look's animation scale. Every build curls where the look animates (PSX3D, scale 0, does not).
int page_turn_style_for(int forced, float scale);
float page_turn_scaled_dt(float dt, float scale);

// ---------------------------------------------------------------- the curl's shape (portable)
// The page (w x h, in its own frame) is pulled at its bottom-right corner toward the top-left at an angle that turns a
// little as it goes (page_curl_angle). The fold line is
// perpendicular to the pull, `line` pixels from the corner along it. Paper past the line rolls over a cylinder of
// radius r lying on the line and then lies flat on top, back up (r = 0: a sharp fold).
typedef struct {
 float cx, cy;    // the corner
 float dx, dy;    // the pull (unit)
 float ex, ey;    // along the fold line (unit)
 float len;       // the farthest page point from the corner along the pull
 float r;
} page_curl;
#define PAGE_CURL_MAX 10   // points in one band of the page (a rectangle cut by up to three straight lines)

float page_curl_angle(float open);   // degrees above straight left, at this open amount
void page_curl_setup(page_curl *g, float w, float h, float radius, float angle);
float page_curl_line(const page_curl *g, float open);   // 0 .. len + pi r (folded right off)
float page_curl_along(const page_curl *g, float x, float y);   // a page point's distance from the corner along the pull
// Where a page point shows at fold line `line`: false while it still lies flat. *bend is its angle round the roll:
// 0..pi/2 the front tilting up, pi/2..pi the back curving over, pi the back lying flat on top.
bool page_curl_map(const page_curl *g, float line, float x, float y, float out[2], float *bend);
// The page between `a` and `b` along the pull (a convex polygon, at most PAGE_CURL_MAX points); returns its count.
int page_curl_band(const page_curl *g, float w, float h, float a, float b, float poly[PAGE_CURL_MAX][2]);
// Keep the part of a convex polygon with nx * x + ny * y + c >= 0; returns the new count (<= PAGE_CURL_MAX).
int page_curl_clip(const float in[][2], int n, float nx, float ny, float c, float out[PAGE_CURL_MAX][2]);
float page_curl_shade(float bend);   // how lit the paper is at a bend (front and back), 0..1+
float page_curl_shadow(float open);  // the flap's shadow on the page beneath, 0..1, none at rest

// ---------------------------------------------------------------- the back of the page (portable)
// Whether the back art may be read now (a file buffer, the texture import and its 64 KiB linear texture): only with the heap and linear
// memory to spare (UI_PAGE_TURN_HEAP_KEEP of the LARGEST free block, UI_PAGE_BACK_FLOOR of linear memory). A paused game has little: no art then, a plain back.
bool page_back_memory_ok(uint32_t heap_largest, uint32_t linear_free);
// Which back this turn's page shows: 0 plain paper, 1..lights a nearly blank one, lights+1..lights+collages a collage.
// The kind by weight (UI_PAGE_BACK_WEIGHT_*), then one of it at random; never `last` again (blank included) while
// there is any other back. *seed carries over between turns.
int page_back_pick(uint32_t *seed, int lights, int collages, int last);
// Whether the leaving page's button bar still shows (1) or the new one's (0): it swaps at the turn's middle, never blended.
float page_turn_bar_old(const page_turn_state *s);

// ---------------------------------------------------------------- a page that changed with no turn (portable)
// Every page frame names its page (the bottom drawing function). A frame whose page differs from the last page frame's,
// with no turn armed or playing, is a page change that skipped the turn: the app logs it (framelog) and the host
// tests fail on it, so a new page cannot leave out its turn silently.
typedef struct { const void *page; } page_track;
static inline bool page_track_frame(page_track *t, const void *page, bool turning)
{
 bool missed = t->page && t->page != page && !turning;
 t->page = page;
 return missed;
}

// The route names are shared by the menus, renderer and host tests.
enum { PAGE_TURN_NEVER, PAGE_TURN_IN = 1, PAGE_TURN_OUT = -1 };
typedef enum {
#define PAGE_ROUTE(id, from, to, cause, dir, sound) PAGE_##id,
#include "page_routes.inc"
#undef PAGE_ROUTE
 PAGE_ROUTE_COUNT
} page_route;
typedef struct { int8_t direction; bool sound; } page_route_rule;

/* The shared destructive picker's explicit routes when it returns to a distinct page or mode. */
int ui_confirm_pick_n_page(const char *title, const char *message, const char *const *answers, int n, int lit,
                           page_route open, page_route back);

/* Used by the renderer and by controller harnesses without a GPU. */
static inline page_route_rule page_route_lookup(page_route route)
{
 static const page_route_rule rules[]
#ifdef __3DS__
  __attribute__((section(".bb_menu.text.page_routes")))
#endif
  = {
#define PAGE_ROUTE(id, from, to, cause, dir, sound) [PAGE_##id] = { PAGE_TURN_##dir, sound },
#include "page_routes.inc"
#undef PAGE_ROUTE
 };
 return (unsigned)route < PAGE_ROUTE_COUNT ? rules[route] : (page_route_rule){0};
}

// ---------------------------------------------------------------- the app (3DS)
#ifdef __3DS__
bool ui_page_navigate(page_route route);
bool ui_page_turn_pending(page_route route);
void ui_page_game_started(void);
// A page's frame: video_present_vsync, plus the turn while one plays.
void ui_page_present(bool show_game, void (*draw_top)(void *), void (*draw_bottom)(void *), void *ud);
bool ui_page_turn_busy(void);
bool ui_page_entry_blocked(page_route route, bool camera_arriving);
bool ui_page_turns(void);   // turns are on in this look (a caller may skip an entrance fade the turn replaces)
void ui_page_turn_release(void);   // the menu closes: the turn's pictures go
// switches.txt: pageturn=curl|off|look, pagetop=fade|cut, pagecurl=round|flat,
// pageback=always|never|look (clips), pageslow=N
bool ui_page_turn_switch(const char *arg);
#else   /* host builds of the menus: no drawing, the frame as before; the turns are only counted (per translation unit) */
#include <stdio.h>
#include <stdlib.h>
#define PAGE_TURN_HOST_FRAMES 12   /* the frames one turn takes here (the app's take 12 to 16) */
typedef struct {
 bool armed;          /* ui_page_turn called, the next page frame starts the turn */
 int armed_dir;
 page_route route;
 int left, cur;       /* frames of the turn still to come, and its direction index (0 forward, 1 back) */
 int opened, closed;  /* forward and back turns asked for */
 int started[2];      /* turns that began on a page frame, by direction */
 int frames[2];       /* page frames drawn while a turn of that direction played */
 int missed;          /* page changes with no turn */
 int sounds;          /* page-turn sounds played: one with each turn that started (page_turn.c plays SFX_TAB there) */
 page_track track;
} page_turn_host_t;
static page_turn_host_t page_turn_host __attribute__((unused));
static inline bool page_turn_host_arm(page_route route)
{
 page_route_rule rule = page_route_lookup(route);
 if (!rule.direction) {
  page_turn_host.armed = false;
  page_turn_host.left = 0;
  page_turn_host.track.page = NULL;
  return false;
 }
 int dir = rule.direction;
 page_turn_host.armed = true;
 page_turn_host.armed_dir = dir;
 page_turn_host.route = route;
 if (dir > 0) page_turn_host.opened++; else page_turn_host.closed++;
 return true;
}
static inline void page_turn_host_frame(const void *page)
{
 page_turn_host_t *h = &page_turn_host;
 bool turning = h->armed || h->left > 0;
 if (h->armed) { h->armed = false; h->left = PAGE_TURN_HOST_FRAMES; h->cur = h->armed_dir > 0 ? 0 : 1; h->started[h->cur]++; h->sounds++; }
 if (page_track_frame(&h->track, page, turning)) h->missed++;
 if (h->left > 0) { h->left--; h->frames[h->cur]++; }
}
static inline void page_turn_host_release(void) { page_turn_host.armed = false; page_turn_host.left = 0; page_turn_host.track.page = 0; }
/* End of a scenario: its counts go to the file named by BB_PAGE_TURN_LOG (tests/page_turn/transitions.py reads it),
 * and the next scenario starts clean. */
static inline void page_turn_host_report(const char *program, const char *scenario)
{
 const char *path = getenv("BB_PAGE_TURN_LOG");
 page_turn_host_t *h = &page_turn_host;
 FILE *f = path && scenario ? fopen(path, "a") : NULL;
 if (f) {
  fprintf(f, "%s ", program);
  for (const char *c = scenario; *c; c++) fputc(*c == ' ' ? '_' : *c, f);   /* one word per field */
  fprintf(f, " opened=%d closed=%d started_fwd=%d started_back=%d frames_fwd=%d frames_back=%d missed=%d sounds=%d\n", h->opened, h->closed,
          h->started[0], h->started[1], h->frames[0], h->frames[1], h->missed, h->sounds);
  fclose(f);
 }
 *h = (page_turn_host_t){ 0 };
}
#define ui_page_navigate(route) page_turn_host_arm(route)
#define ui_page_present(game, top, bottom, ud) (page_turn_host_frame((const void *)(bottom)), video_present_vsync(game, top, bottom, ud))
#define ui_page_turns() false
#define ui_page_turn_pending(r) (page_turn_host.armed && page_turn_host.route == (r))
#define ui_page_game_started() ((void)0)
#define ui_page_turn_busy() false   /* the menus behave as without a turn: the equivalence traces stay as they were */
#define ui_page_entry_blocked(route, camera_arriving) ((void)(route), (camera_arriving))
#define ui_page_turn_release() page_turn_host_release()
#define ui_page_turn_switch(arg) ((void)(arg), false)
#endif
