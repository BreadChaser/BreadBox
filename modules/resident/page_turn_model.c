/* The page curl's timing and shape math (modules/resident/page_turn_model.c).
 * Compiled into boot-loaded resident.bbm on 3DS and included directly by app/ui/page_turn_model.c on host.
 * Zero GPU, zero clock, zero statics; menu page-turn callers only (page_turn.c, page_curl_draw.c).
 * GPL-2.0-or-later. */
#include "page_turn.h"
#include "ui_style.h"
#ifdef BB_RESIDENT_MODULE_BUILD
#ifdef __arm__
#include "mod_libc.h"
#endif
extern float mod_cosf(float x);
extern float mod_sinf(float x);
extern float mod_expf(float x);
#define PT_COSF mod_cosf
#define PT_SINF mod_sinf
#define PT_EXPF mod_expf
#define PT_CODE
#define PT_PUB(fn) mod_##fn
#else
#include <math.h>
#include "cold_code.h"
#define PT_COSF cosf
#define PT_SINF sinf
#define PT_EXPF expf
#define PT_CODE BB_MENU_CODE
#define PT_PUB(fn) fn
#endif

#define HALF_PI 1.57079633f
#define PI 3.14159265f

#define PT_INLINE static inline __attribute__((always_inline))
PT_INLINE float pt_clamp01(float t) { return t < 0 ? 0 : t > 1 ? 1 : t; }
PT_CODE static float ease_curl(float t) { t = pt_clamp01(t); return t + UI_PAGE_CURL_EASE * PT_SINF(2 * PI * t) / (2 * PI); }

PT_CODE float PT_PUB(page_turn_open)(const page_turn_state *s)
{
 if (s->armed) return s->armed_dir > 0 ? 0 : 1;
 if (!s->dir) return 1;
 float open = ease_curl(s->t);
 return s->dir > 0 ? open : 1 - open;
}

PT_CODE static bool pt_begin(page_turn_state *s, float dt)
{
 s->armed = false;
 if (dt > UI_PAGE_TURN_ARM_S) return false;
 s->dir = s->armed_dir; s->t = 0; s->shown = false;
 return true;
}

PT_CODE static bool pt_step(page_turn_state *s, float dt)
{
 if (dt > UI_PAGE_TURN_STALL_S) { s->dir = 0; return false; }
 float duration = s->quick ? UI_PAGE_TURN_QUESTION_S : (s->dir < 0 ? UI_PAGE_TURN_BACK_S : UI_PAGE_TURN_S);
 s->t += (dt > UI_PAGE_TURN_STEP_S ? UI_PAGE_TURN_STEP_S : dt) / duration;
 return true;
}

PT_CODE bool PT_PUB(page_turn_frame)(page_turn_state *s, float dt)
{
 if (s->armed) {
  if (!pt_begin(s, dt)) return false;
  dt = 1.0f / UI_ANIMATION_FPS;   /* its first frame already moves */
 }
 if (!s->dir || !pt_step(s, dt)) return false;
 if (s->t >= 1) { s->dir = 0; s->t = 0; return false; }   /* done: this frame is the page alone */
 s->shown = true;
 return true;
}

PT_CODE void PT_PUB(page_curl_setup)(page_curl *g, float w, float h, float radius, float angle)
{
 const float a = angle * PI / 180;
 g->cx = w; g->cy = h;                     /* the bottom-right corner */
 g->dx = -PT_COSF(a); g->dy = -PT_SINF(a); /* pulled toward the top-left */
 g->ex = -g->dy; g->ey = g->dx;
 g->len = w * PT_COSF(a) + h * PT_SINF(a); /* the top-left corner */
 g->r = radius;
}

PT_CODE static float rolled(const page_curl *g, float line, float u, float *bend)
{
 if (g->r > 0 && u < PI * g->r) { *bend = u / g->r; return line - g->r * PT_SINF(*bend); }   /* round the roll */
 *bend = PI;
 return line + u - PI * g->r;                                                                 /* flat on top, back up */
}

PT_CODE bool PT_PUB(page_curl_map)(const page_curl *g, float line, float x, float y, float out[2], float *bend)
{
 float u = line - ((x - g->cx) * g->dx + (y - g->cy) * g->dy);
 if (u <= 0) { out[0] = x; out[1] = y; *bend = 0; return false; }
 float v = (x - g->cx) * g->ex + (y - g->cy) * g->ey, at = rolled(g, line, u, bend);
 out[0] = g->cx + at * g->dx + v * g->ex;
 out[1] = g->cy + at * g->dy + v * g->ey;
 return true;
}

PT_CODE static int clip_edge(const float *p, const float *q, float dp, float dq, float out[][2], int m)
{
 if (dp >= 0) { out[m][0] = p[0]; out[m][1] = p[1]; m++; }
 if ((dp >= 0) != (dq >= 0) && m < PAGE_CURL_MAX) {
  float k = dp / (dp - dq);
  out[m][0] = p[0] + (q[0] - p[0]) * k; out[m][1] = p[1] + (q[1] - p[1]) * k; m++;
 }
 return m;
}

PT_CODE int PT_PUB(page_curl_clip)(const float in[][2], int n, float nx, float ny, float c, float out[PAGE_CURL_MAX][2])
{
 int m = 0;
 for (int i = 0; i < n && m < PAGE_CURL_MAX; i++) {
  const float *p = in[i], *q = in[(i + 1) % n];
  m = clip_edge(p, q, nx * p[0] + ny * p[1] + c, nx * q[0] + ny * q[1] + c, out, m);
 }
 return m;
}

PT_CODE int PT_PUB(page_curl_band)(const page_curl *g, float w, float h, float a, float b, float poly[PAGE_CURL_MAX][2])
{
 const float rect[4][2] = { { 0, 0 }, { w, 0 }, { w, h }, { 0, h } };
 float mid[PAGE_CURL_MAX][2];
 float base = g->dx * g->cx + g->dy * g->cy;
 int n = PT_PUB(page_curl_clip)(rect, 4, g->dx, g->dy, -(base + a), mid);
 return PT_PUB(page_curl_clip)((const float (*)[2])mid, n, -g->dx, -g->dy, base + b, poly);
}

PT_CODE float PT_PUB(page_curl_shade)(float bend)
{
 if (bend <= HALF_PI) return 1 - (1 - UI_PAGE_CURL_FRONT_DARK) * PT_SINF(bend);
 float roll = UI_PAGE_CURL_ROLL_DARK + (1 - UI_PAGE_CURL_ROLL_DARK) * -PT_COSF(bend);
 float d = (bend - UI_PAGE_CURL_HIGHLIGHT_AT * PI) / (.07f * PI);
 return roll + UI_PAGE_CURL_HIGHLIGHT * PT_EXPF(-d * d);
}

PT_CODE float PT_PUB(page_curl_shadow)(float open) { return PT_SINF(PI * pt_clamp01(open)); }

PT_CODE static int other_back(int last, int all, uint32_t r)
{
 int pick = (int)(r % (uint32_t)all);
 return pick == last ? (pick + 1) % all : pick;
}

PT_CODE int PT_PUB(page_back_pick)(uint32_t *seed, int lights, int collages, int last)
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
