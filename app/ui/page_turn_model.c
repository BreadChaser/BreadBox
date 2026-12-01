/* The page curl's timing and shape: no GPU, no clock (host test tests/page_turn). page_turn.c draws it. */
#include "page_turn.h"
#include <math.h>
#include <string.h>
#include "cold_code.h"
#include "ui_style.h"

#define HALF_PI 1.57079633f
#define PI 3.14159265f

/* The corner starts quickly, then slows as the sheet lifts. */
#define INLINE static inline __attribute__((always_inline))
INLINE float clamp01(float t) { return t < 0 ? 0 : t > 1 ? 1 : t; }
BB_MENU_CODE static float ease_curl(float t) { t = clamp01(t); return t + UI_PAGE_CURL_EASE * sinf(2 * PI * t) / (2 * PI); }

BB_MENU_CODE float page_turn_duration(int dir) { return dir < 0 ? UI_PAGE_TURN_BACK_S : UI_PAGE_TURN_S; }

BB_MENU_CODE float page_turn_open(const page_turn_state *s)
{
 if (s->armed) return s->armed_dir > 0 ? 0 : 1;
 if (!s->dir) return 1;
 float open = ease_curl(s->t);
 return s->dir > 0 ? open : 1 - open;
}

BB_MENU_CODE bool page_turn_start(page_turn_state *s, int dir)
{
 bool clean = s->dir && s->shown;
 *s = (page_turn_state){ .armed = true, .armed_dir = dir };
 return clean;
}

/* The first frame after a page changed: the turn starts (false: the page took too long, it simply appears). */
BB_MENU_CODE static bool begin(page_turn_state *s, float dt)
{
 s->armed = false;
 if (dt > UI_PAGE_TURN_ARM_S) return false;
 s->dir = s->armed_dir; s->t = 0; s->shown = false;
 return true;
}

/* One frame's step (false: it stalled: away for Home, sleep or a dialog, so the turn has ended). */
BB_MENU_CODE static bool step(page_turn_state *s, float dt)
{
 if (dt > UI_PAGE_TURN_STALL_S) { s->dir = 0; return false; }
 float duration = s->quick ? UI_PAGE_TURN_QUESTION_S : page_turn_duration(s->dir);
 s->t += (dt > UI_PAGE_TURN_STEP_S ? UI_PAGE_TURN_STEP_S : dt) / duration;
 return true;
}
BB_MENU_CODE bool page_turn_frame(page_turn_state *s, float dt)
{
 if (s->armed) {
  if (!begin(s, dt)) return false;
  dt = 1.0f / UI_ANIMATION_FPS;   /* its first frame already moves */
 }
 if (!s->dir || !step(s, dt)) return false;
 if (s->t >= 1) { s->dir = 0; s->t = 0; return false; }   /* done: this frame is the page alone */
 s->shown = true;
 return true;
}

BB_MENU_CODE bool page_turn_busy(const page_turn_state *s) { return s->armed || s->dir; }

/* ---------------------------------------------------------------- the curl's shape */
/* The pull turns as the corner travels (a hand does not keep the fold at one angle): the corner follows a gentle curve. */
BB_MENU_CODE float page_curl_angle(float open)
{
 return UI_PAGE_CURL_ANGLE_START + (UI_PAGE_CURL_ANGLE_END - UI_PAGE_CURL_ANGLE_START) * clamp01(open);
}

BB_MENU_CODE void page_curl_setup(page_curl *g, float w, float h, float radius, float angle)
{
 const float a = angle * PI / 180;
 g->cx = w; g->cy = h;                     /* the bottom-right corner */
 g->dx = -cosf(a); g->dy = -sinf(a);       /* pulled toward the top-left */
 g->ex = -g->dy; g->ey = g->dx;
 g->len = w * cosf(a) + h * sinf(a);       /* the top-left corner */
 g->r = radius;
}

BB_MENU_CODE float page_curl_line(const page_curl *g, float open) { return clamp01(open) * (g->len + PI * g->r + 1); }   /* +1: past the far corner */

BB_MENU_CODE float page_curl_along(const page_curl *g, float x, float y) { return (x - g->cx) * g->dx + (y - g->cy) * g->dy; }

/* Where paper `u` past the fold line ends up along the pull, and its bend. */
BB_MENU_CODE static float rolled(const page_curl *g, float line, float u, float *bend)
{
 if (g->r > 0 && u < PI * g->r) { *bend = u / g->r; return line - g->r * sinf(*bend); }   /* round the roll */
 *bend = PI;
 return line + u - PI * g->r;                                                            /* flat on top, back up */
}
BB_MENU_CODE bool page_curl_map(const page_curl *g, float line, float x, float y, float out[2], float *bend)
{
 float u = line - page_curl_along(g, x, y);
 if (u <= 0) { out[0] = x; out[1] = y; *bend = 0; return false; }
 float v = (x - g->cx) * g->ex + (y - g->cy) * g->ey, at = rolled(g, line, u, bend);
 out[0] = g->cx + at * g->dx + v * g->ex;
 out[1] = g->cy + at * g->dy + v * g->ey;
 return true;
}

/* One edge p -> q of the polygon being cut: keeps p if inside, and the crossing point if the edge crosses. */
BB_MENU_CODE static int clip_edge(const float *p, const float *q, float dp, float dq, float out[][2], int m)
{
 if (dp >= 0) { out[m][0] = p[0]; out[m][1] = p[1]; m++; }
 if ((dp >= 0) != (dq >= 0) && m < PAGE_CURL_MAX) {
  float k = dp / (dp - dq);
  out[m][0] = p[0] + (q[0] - p[0]) * k; out[m][1] = p[1] + (q[1] - p[1]) * k; m++;
 }
 return m;
}
BB_MENU_CODE int page_curl_clip(const float in[][2], int n, float nx, float ny, float c, float out[PAGE_CURL_MAX][2])
{
 int m = 0;
 for (int i = 0; i < n && m < PAGE_CURL_MAX; i++) {
  const float *p = in[i], *q = in[(i + 1) % n];
  m = clip_edge(p, q, nx * p[0] + ny * p[1] + c, nx * q[0] + ny * q[1] + c, out, m);
 }
 return m;
}

BB_MENU_CODE int page_curl_band(const page_curl *g, float w, float h, float a, float b, float poly[PAGE_CURL_MAX][2])
{
 const float rect[4][2] = { { 0, 0 }, { w, 0 }, { w, h }, { 0, h } };
 float mid[PAGE_CURL_MAX][2];
 /* along >= a:  dx*x + dy*y - (dx*cx + dy*cy + a) >= 0; along <= b: the same, negated */
 float base = g->dx * g->cx + g->dy * g->cy;
 int n = page_curl_clip(rect, 4, g->dx, g->dy, -(base + a), mid);
 return page_curl_clip((const float (*)[2])mid, n, -g->dx, -g->dy, base + b, poly);
}

/* The front darkens as it tilts away; the back is a little darker where it rolls, with a thin highlight near the top
 * of the roll (UI_PAGE_CURL_HIGHLIGHT), and lies even where it is flat. */
BB_MENU_CODE float page_curl_shade(float bend)
{
 if (bend <= HALF_PI) return 1 - (1 - UI_PAGE_CURL_FRONT_DARK) * sinf(bend);
 float roll = UI_PAGE_CURL_ROLL_DARK + (1 - UI_PAGE_CURL_ROLL_DARK) * -cosf(bend);
 float d = (bend - UI_PAGE_CURL_HIGHLIGHT_AT * PI) / (.07f * PI);
 return roll + UI_PAGE_CURL_HIGHLIGHT * expf(-d * d);
}

BB_MENU_CODE float page_curl_shadow(float open) { return sinf(PI * clamp01(open)); }

/* ---------------------------------------------------------------- the back of the page */
/* Another back than `last`: the next one round the ring 0 .. lights + collages (0 = plain). */
BB_MENU_CODE static int other_back(int last, int all, uint32_t r)
{
 int pick = (int)(r % (uint32_t)all);
 return pick == last ? (pick + 1) % all : pick;
}
BB_MENU_CODE int page_back_pick(uint32_t *seed, int lights, int collages, int last)
{
 *seed = *seed * 1664525u + 1013904223u;
 const int all = 1 + lights + collages;
 if (all == 1) return 0;
 const int b = last == 0 ? 0 : UI_PAGE_BACK_WEIGHT_BLANK, l = lights ? UI_PAGE_BACK_WEIGHT_LIGHT : 0;
 const int c = collages ? UI_PAGE_BACK_WEIGHT_COLLAGE : 0;
 uint32_t r = (*seed >> 16) % (uint32_t)(b + l + c), k = *seed >> 8;
 int pick = r < (uint32_t)b ? 0 : r < (uint32_t)(b + l) ? 1 + (int)(k % (uint32_t)lights) : 1 + lights + (int)(k % (uint32_t)collages);
 return pick == last ? other_back(last, all, k >> 4) : pick;
}

BB_MENU_CODE float page_turn_bar_old(const page_turn_state *s)
{
 float p = s->dir < 0 ? 1 - page_turn_open(s) : page_turn_open(s);
 return p < UI_PAGE_BAR_SWAP ? 1 : 0;
}

BB_MENU_CODE bool page_turn_animates(float scale) { return scale > 0; }
BB_MENU_CODE int page_turn_style_for(int forced, float scale)
{
 if (!page_turn_animates(scale)) return PAGE_TURN_OFF;
 if (forced > 0 && forced <= PAGE_TURN_STYLES) return forced - 1;
 return PAGE_TURN_CURL;
}
BB_MENU_CODE float page_turn_scaled_dt(float dt, float scale) { return scale > 0 ? dt / scale : dt; }

BB_MENU_CODE int page_turn_style_parse(const char *word)
{
 static const char names[PAGE_TURN_STYLES][5] BB_MENU_TEXT_CONST = { "off", "curl" };
 for (int i = 0; i < PAGE_TURN_STYLES; i++)
  if (!strcmp(word, names[i])) return i;
 return -1;
}

bool page_back_memory_ok(uint32_t heap_largest, uint32_t linear_free)
{
 return heap_largest >= UI_PAGE_TURN_HEAP_KEEP && linear_free >= UI_PAGE_BACK_FLOOR;
}
