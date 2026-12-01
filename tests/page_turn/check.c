/* Portable page-turn timing, rapid input, stalls and curl geometry. */
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "page_turn.h"
#include "ui_style.h"

#define FRAME (1.0f / 60)
#define W UI_BOTTOM_SCREEN_WIDTH_F
#define H ((float)UI_SCREEN_HEIGHT)

/* Plays a turn at 60 fps from where it is; returns the frames drawn and checks every step is small and one way. */
static int play(page_turn_state *s, int dir)
{
 float last = page_turn_open(s);
 int frames = 0;
 while (page_turn_frame(s, FRAME)) {
  float open = page_turn_open(s);
  assert(dir > 0 ? open > last : open < last);
  assert(fabsf(open - last) < .25f);   /* no frame jumps a quarter of the way */
  last = open;
  frames++;
  assert(frames < 60);
 }
 assert(!page_turn_busy(s));
 return frames;
}

static void forward_and_back(void)
{
 page_turn_state s = { 0 };
 assert(!page_turn_start(&s, 1));
 assert(page_turn_busy(&s) && page_turn_open(&s) == 0);
 int n = play(&s, 1);
 assert(n >= (int)(UI_PAGE_TURN_S * 60) - 2 && n <= (int)(UI_PAGE_TURN_S * 60) + 1);
 assert(!page_turn_start(&s, -1));
 assert(page_turn_open(&s) == 1);
 n = play(&s, -1);
 assert(n >= (int)(UI_PAGE_TURN_BACK_S * 60) - 2 && n <= (int)(UI_PAGE_TURN_BACK_S * 60) + 1);
 printf("forward %d frames, back %d frames\n", (int)(UI_PAGE_TURN_S * 60), (int)(UI_PAGE_TURN_BACK_S * 60));
}

static void quick_presses(void)
{
 page_turn_state s = {0};
 /* Same-frame redirects coalesce to the direction of the visible destination. */
 assert(!page_turn_start(&s, PAGE_TURN_IN));
 assert(!page_turn_start(&s, PAGE_TURN_OUT));
 assert(page_turn_busy(&s) && page_turn_open(&s) == 1);
 play(&s, PAGE_TURN_OUT);
 for (int first = -1; first <= 1; first += 2)
  for (int next = -1; next <= 1; next += 2) {
   assert(!page_turn_start(&s, first));
   for (int i = 0; i < 4; i++) assert(page_turn_frame(&s, FRAME));
   /* Either direction takes the outgoing page from the last clean picture. */
   assert(page_turn_start(&s, next));
   assert(page_turn_open(&s) == (next > 0 ? 0 : 1));
   play(&s, next);
  }
}
static void stalls(void)
{
 page_turn_state s = { 0 };
 /* a page whose first frame comes late (still loading) still turns from its start */
 page_turn_start(&s, 1);
 assert(page_turn_frame(&s, .4f) && page_turn_open(&s) < .3f);
 /* a hitch moves the turn at most one long step */
 float before = page_turn_open(&s);
 assert(page_turn_frame(&s, .2f));
 assert(page_turn_open(&s) - before < .4f);
 /* Home, sleep or a dialog in between: the turn is over */
 assert(!page_turn_frame(&s, UI_PAGE_TURN_STALL_S + .1f) && !page_turn_busy(&s));
 /* a page that took over a second to come up: no turn at all */
 page_turn_start(&s, 1);
 assert(!page_turn_frame(&s, UI_PAGE_TURN_ARM_S + .5f) && !page_turn_busy(&s));
}

/* The curl: flat at rest, every point gone at the end, the corner leads, no point jumps between frames, a sharp fold
 * is an exact mirror across the line, and the bands tile the page. */
static float area(float poly[][2], int n)
{
 float a = 0;
 for (int i = 0; i < n; i++) a += poly[i][0] * poly[(i + 1) % n][1] - poly[(i + 1) % n][0] * poly[i][1];
 return fabsf(a) / 2;
}
static void curl(void)
{
 page_curl g;
 float p[2], bend;
 for (int round = 0; round < 2; round++) {
  const float r = round ? UI_PAGE_CURL_RADIUS : 0;
  page_curl_setup(&g, W, H, r, page_curl_angle(1));
  for (float x = 0; x <= W; x += 40)
   for (float y = 0; y <= H; y += 40) {
    assert(!page_curl_map(&g, page_curl_line(&g, 0), x, y, p, &bend) && p[0] == x && p[1] == y);   /* at rest */
    bool folded = page_curl_map(&g, page_curl_line(&g, 1), x, y, p, &bend);
    assert(folded && bend > 3.1f);                                       /* folded right over, back up */
    assert(p[0] <= .5f || p[1] <= .5f || page_curl_along(&g, p[0], p[1]) >= g.len - .5f);   /* off the page */
   }
  /* the corner is the first point to move */
  page_curl_setup(&g, W, H, r, page_curl_angle(.02f));
  float s = page_curl_line(&g, .02f);
  assert(page_curl_map(&g, s, W, H, p, &bend) && !page_curl_map(&g, s, 0, 0, p, &bend));
  /* no jump: the corner and a mid point move a little each 1% */
  const float pts[2][2] = { { W, H }, { W / 2, H } };
  for (int k = 0; k < 2; k++) {
   float last[2] = { pts[k][0], pts[k][1] };
   for (int i = 1; i <= 100; i++) {
    page_curl_setup(&g, W, H, r, page_curl_angle(i / 100.0f));   /* the fold turns as it goes */
    page_curl_map(&g, page_curl_line(&g, i / 100.0f), pts[k][0], pts[k][1], p, &bend);
    bool seen = p[0] > -1 && p[0] < W + 1 && p[1] > -1 && p[1] < H + 1;
    assert(!seen || hypotf(p[0] - last[0], p[1] - last[1]) < 14);
    last[0] = p[0]; last[1] = p[1];
   }
  }
  /* the bands of the page tile it exactly */
  float total = 0, poly[PAGE_CURL_MAX][2];
  for (int i = 0; i < 8; i++) total += area(poly, page_curl_band(&g, W, H, g.len * i / 8, g.len * (i + 1) / 8, poly));
  assert(fabsf(total - W * H) < 1);
 }
 /* a sharp fold is a mirror across the line */
 page_curl_setup(&g, W, H, 0, page_curl_angle(.4f));
 float s = page_curl_line(&g, .4f);
 page_curl_map(&g, s, W - 10, H - 10, p, &bend);
 float before = page_curl_along(&g, W - 10, H - 10), after = page_curl_along(&g, p[0], p[1]);
 assert(fabsf((s - before) - (after - s)) < .01f);
 /* the flap is exactly the corner it came from, mirrored: never bigger */
 {
  float src[PAGE_CURL_MAX][2], flap[PAGE_CURL_MAX][2];
  int n = page_curl_band(&g, W, H, -1, s, src);
  for (int i = 0; i < n; i++) page_curl_map(&g, s, src[i][0], src[i][1], flap[i], &bend);
  assert(n >= 3 && fabsf(area(src, n) - area(flap, n)) < .5f);
 }
 /* shading: the front darkens as it lifts, the back is lit where it lies flat */
 assert(page_curl_shade(0) == 1 && page_curl_shade(1.5f) < .7f && fabsf(page_curl_shade(3.14159f) - 1) < .02f);
 assert(page_curl_shadow(0) == 0 && page_curl_shadow(1) < 1e-5f && page_curl_shadow(.5f) > .99f);
 assert(page_turn_style_parse("curl") == PAGE_TURN_CURL && page_turn_style_parse("off") == PAGE_TURN_OFF);
 assert(page_turn_style_parse("turn") < 0);
}

/* The back of the page: blank / light / collage by weight, never the same back twice running, blank included. */
static void backs(void)
{
 uint32_t seed = 7;
 int last = 0, kinds[3] = { 0 }, lights = 3, collages = 9;
 for (int i = 0; i < 30000; i++) {
  int b = page_back_pick(&seed, lights, collages, last);
  assert(b >= 0 && b <= lights + collages);
  assert(b != last);                                  /* never the same back twice running */
  kinds[b == 0 ? 0 : b <= lights ? 1 : 2]++;
  last = b;
 }
 /* blank never follows blank, so its share is below its weight; light and collage keep their ratio */
 const int w = UI_PAGE_BACK_WEIGHT_BLANK + UI_PAGE_BACK_WEIGHT_LIGHT + UI_PAGE_BACK_WEIGHT_COLLAGE;
 assert(kinds[0] > 30000 * UI_PAGE_BACK_WEIGHT_BLANK / w / 2 && kinds[0] < 30000 * UI_PAGE_BACK_WEIGHT_BLANK / w);
 float ratio = (float)kinds[2] / kinds[1], want = (float)UI_PAGE_BACK_WEIGHT_COLLAGE / UI_PAGE_BACK_WEIGHT_LIGHT;
 assert(ratio > want * .8f && ratio < want * 1.25f);
 /* no art at all: always plain (the only back there is); one collage only: it alternates with plain */
 assert(page_back_pick(&seed, 0, 0, 0) == 0);
 for (int i = 0, l = 0; i < 100; i++) { int b = page_back_pick(&seed, 0, 1, l); assert(b != l && b <= 1); l = b; }
 printf("backs: %d blank, %d light, %d collage of 30000 turns\n", kinds[0], kinds[1], kinds[2]);
}

/* The button bar: the leaving page's icons until the turn's middle, then the new page's; never a frame with both blended
 * (2026-11-25: a 45-55% cross-fade lasted ~4 frames in the slow middle and blinked on every press). Turning around
 * keeps it continuous. */
static int blended_frames(int dir)
{
 page_turn_state s;
 memset(&s, 0, sizeof(s));
 page_turn_start(&s, dir);
 int blended = 0, swaps = 0;
 float prev = -1;
 while (page_turn_frame(&s, 1.0f / 60)) {
  const float a = page_turn_bar_old(&s);
  blended += a > 0 && a < 1;
  swaps += prev >= 0 && a != prev;
  prev = a;
 }
 assert(swaps == 1);
 return blended;
}
static void bar(void)
{
 assert(blended_frames(1) == 0 && blended_frames(-1) == 0);
 puts("bar: swaps once at the middle, no blended frame");
}

/* A page that changes with no turn armed or playing is reported; a turn (armed or playing) or the same page is not. */
static void tracker(void)
{
 page_track t = { 0 };
 int a = 0, b = 0;
 assert(!page_track_frame(&t, &a, false));   /* the first page frame */
 assert(!page_track_frame(&t, &a, false));   /* the same page */
 assert(page_track_frame(&t, &b, false));    /* another page, nothing armed: skipped its turn */
 assert(!page_track_frame(&t, &a, true));    /* another page under a turn */
 assert(!page_track_frame(&t, &a, false));
 printf("tracker: only an unturned page change is reported\n");
}

/* The back art is read only with memory to spare: a paused game with a small free heap or little linear memory gets a plain back. */
static void memory(void)
{
 const uint32_t heap = UI_PAGE_TURN_HEAP_KEEP, lin = UI_PAGE_BACK_FLOOR;
 assert(page_back_memory_ok(heap, lin));
 assert(page_back_memory_ok(heap * 8, lin * 4));
 assert(!page_back_memory_ok(heap - 1, lin));
 assert(!page_back_memory_ok(heap, lin - 1));
 assert(!page_back_memory_ok(0, 0));
 printf("memory: no back art below the heap or linear floor\n");
}

int main(void)
{
 memory();
 tracker();
 forward_and_back();
 quick_presses();
 stalls();
 curl();
 backs();
 bar();
 puts("page-turn: ok");
 return 0;
}
