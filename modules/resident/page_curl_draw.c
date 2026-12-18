/* Cylinder page-curl mesh and pass emitter (menu/pause bottom-screen turns only).
 * Compiled standalone into modules/resident/resident.bbm on 3DS (zero 3ds/citro2d links).
 * GPL-2.0-or-later. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "resident_module.h"
#include "ui_style.h"

#ifdef BB_RESIDENT_MODULE_BUILD
extern float mod_cosf(float x);
extern float mod_sinf(float x);
extern void mod_page_curl_setup(page_curl *g, float w, float h, float radius, float angle);
extern bool mod_page_curl_map(const page_curl *g, float line, float x, float y, float out[2], float *bend);
extern int mod_page_curl_clip(const float in[][2], int n, float nx, float ny, float c, float out[PAGE_CURL_MAX][2]);
extern int mod_page_curl_band(const page_curl *g, float w, float h, float a, float b, float poly[PAGE_CURL_MAX][2]);
extern float mod_page_curl_shade(float bend);
extern float mod_page_curl_shadow(float open);
#define PC_COSF mod_cosf
#define PC_SINF mod_sinf
#define PC_SETUP mod_page_curl_setup
#define PC_MAP mod_page_curl_map
#define PC_CLIP mod_page_curl_clip
#define PC_BAND mod_page_curl_band
#define PC_SHADE mod_page_curl_shade
#define PC_SHADOW mod_page_curl_shadow
#define PC_FN
#else
#include <math.h>
#include "cold_code.h"
#define PC_COSF cosf
#define PC_SINF sinf
#define PC_SETUP page_curl_setup
#define PC_MAP page_curl_map
#define PC_CLIP page_curl_clip
#define PC_BAND page_curl_band
#define PC_SHADE page_curl_shade
#define PC_SHADOW page_curl_shadow
#define PC_FN BB_MENU_CODE
#endif

#define PC_COLS 240
#define PC_TEX_W 256
#define PC_TEX_H 512
#define PC_PI 3.14159265f

typedef struct {
 page_curl g;
 float line, open, cx, cy, c, s;
 const bb_page_curl_desc *look;
 const bb_page_curl_sink *sink;
} pc_frame;

static PC_FN void pc_picture_uv(const float p[][2], int n, float uv[][2])
{
 for (int i = 0; i < n; i++) {
  uv[i][0] = (PC_COLS - p[i][1]) / PC_TEX_W;
  uv[i][1] = 1.0f - p[i][0] / PC_TEX_H;
 }
}

static PC_FN uint32_t pc_shade(uint32_t c, float k)
{
 k = k < 0.0f ? 0.0f : k > 1.2f ? 1.2f : k;
 uint32_t out = c & 0xff000000u;
 for (int s = 0; s < 24; s += 8) {
  float v = ((c >> s) & 0xffu) * k;
  out |= (uint32_t)(v > 255.0f ? 255.0f : v) << s;
 }
 return out;
}

static PC_FN uint32_t pc_with_alpha(uint32_t c, float a)
{
 return (c & 0x00ffffffu) | (uint32_t)(a < 0.0f ? 0.0f : a > 255.0f ? 255.0f : a) << 24;
}

static PC_FN float pc_clamp01(float t) { return t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t; }
static PC_FN float pc_angle(float open)
{
 return UI_PAGE_CURL_ANGLE_START + (UI_PAGE_CURL_ANGLE_END - UI_PAGE_CURL_ANGLE_START) * pc_clamp01(open);
}
static PC_FN float pc_line(const page_curl *g, float open) { return pc_clamp01(open) * (g->len + PC_PI * g->r + 1.0f); }
static PC_FN float pc_along(const page_curl *g, float x, float y) { return (x - g->cx) * g->dx + (y - g->cy) * g->dy; }

static PC_FN void pc_frame_init(pc_frame *f, const bb_page_curl_desc *look, const bb_page_curl_sink *sink, float open)
{
 PC_SETUP(&f->g, look->w, look->h, look->radius, pc_angle(open));
 f->line = pc_line(&f->g, open);
 f->open = open;
 f->cx = look->x0 + look->w / 2.0f;
 f->cy = look->y0 + look->h / 2.0f;
 f->c = PC_COSF(look->tilt);
 f->s = PC_SINF(look->tilt);
 f->look = look;
 f->sink = sink;
}

static PC_FN void pc_on_screen(const pc_frame *f, const float *p, float out[2])
{
 float dx = p[0] - f->look->w / 2.0f, dy = p[1] - f->look->h / 2.0f;
 out[0] = f->cx + dx * f->c - dy * f->s;
 out[1] = f->cy + dx * f->s + dy * f->c;
}

static PC_FN void pc_place(const pc_frame *f, const float local[][2], int n, float pos[][2], float was[][2], float lit[])
{
 for (int i = 0; i < n; i++) {
  float moved[2], bend;
  PC_MAP(&f->g, f->line, local[i][0], local[i][1], moved, &bend);
  pc_on_screen(f, moved, pos[i]);
  pc_on_screen(f, local[i], was[i]);
  lit[i] = PC_SHADE(bend);
 }
}

static PC_FN int pc_band(const pc_frame *f, float a, float b, float local[PAGE_CURL_MAX][2],
                         float pos[PAGE_CURL_MAX][2], float was[PAGE_CURL_MAX][2], float lit[PAGE_CURL_MAX])
{
 int n = PC_BAND(&f->g, f->look->w, f->look->h, a, b, local);
 pc_place(f, (const float (*)[2])local, n, pos, was, lit);
 return n;
}

static PC_FN void pc_shade_band(const pc_frame *f, float a, float b, float ka, float kb)
{
 float local[PAGE_CURL_MAX][2], was[PAGE_CURL_MAX][2];
 uint32_t c[PAGE_CURL_MAX];
 int n = PC_BAND(&f->g, f->look->w, f->look->h, a, b, local);
 for (int i = 0; i < n; i++) {
  pc_on_screen(f, local[i], was[i]);
  float t = b > a ? (pc_along(&f->g, local[i][0], local[i][1]) - a) / (b - a) : 0.0f;
  c[i] = pc_with_alpha(f->look->shadow, ka + (kb - ka) * (t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t));
 }
 f->sink->fan(NULL, f->look->mode_solid, n, (const float (*)[2])was, NULL, c);
}

static PC_FN void pc_hover_shade(const pc_frame *f)
{
 float k = PC_SHADOW(f->open), fold = f->line - f->g.r, from = fold - UI_PAGE_CURL_SHADOW_W;
 float light = k * UI_PAGE_CURL_REVEAL_ALPHA, strong = k * UI_PAGE_CURL_SHADOW_ALPHA;
 pc_shade_band(f, -1.0f, from, light, light);
 pc_shade_band(f, from, fold, light, strong);
 pc_shade_band(f, fold, f->line, strong, strong);
}

static PC_FN void pc_picture_band(const pc_frame *f, void *pic, float a, float b)
{
 float local[PAGE_CURL_MAX][2], pos[PAGE_CURL_MAX][2], was[PAGE_CURL_MAX][2], uv[PAGE_CURL_MAX][2], lit[PAGE_CURL_MAX];
 uint32_t c[PAGE_CURL_MAX];
 int n = pc_band(f, a, b, local, pos, was, lit);
 for (int i = 0; i < n; i++) c[i] = pc_shade(~0u, lit[i]);
 pc_picture_uv((const float (*)[2])was, n, uv);
 f->sink->fan(pic, f->look->mode_image, n, (const float (*)[2])pos, (const float (*)[2])uv, c);
}

static PC_FN void pc_front(const pc_frame *f, void *pic)
{
 f->sink->opaque(true);
 pc_picture_band(f, pic, f->line, f->g.len + 2.0f);
 for (int k = 0; f->g.r > 0.0f && k < UI_PAGE_CURL_ROLL_BANDS; k++) {
  float b0 = PC_PI / 2.0f * k / UI_PAGE_CURL_ROLL_BANDS;
  float b1 = PC_PI / 2.0f * (k + 1) / UI_PAGE_CURL_ROLL_BANDS;
  pc_picture_band(f, pic, f->line - f->g.r * b1, f->line - f->g.r * b0);
 }
 f->sink->opaque(false);
}

static PC_FN void pc_flap_span(const pc_frame *f, int k, float *a, float *b)
{
 const float roll = PC_PI * f->g.r, step = roll / 2.0f / UI_PAGE_CURL_ROLL_BANDS;
 if (k == UI_PAGE_CURL_ROLL_BANDS) { *a = -1.0f; *b = f->line - roll; return; }
 *a = f->line - roll / 2.0f - step * (k + 1);
 *b = f->line - roll / 2.0f - step * k;
}

static PC_FN int pc_first_span(const pc_frame *f) { return f->g.r > 0.0f ? 0 : UI_PAGE_CURL_ROLL_BANDS; }

static PC_FN void pc_flap_shadow(const pc_frame *f, float off, float alpha)
{
 for (int k = pc_first_span(f); k <= UI_PAGE_CURL_ROLL_BANDS; k++) {
  float a, b, local[PAGE_CURL_MAX][2], pos[PAGE_CURL_MAX][2], near[PAGE_CURL_MAX][2];
  uint32_t c[PAGE_CURL_MAX];
  pc_flap_span(f, k, &a, &b);
  int n = PC_BAND(&f->g, f->look->w, f->look->h, a, b, local);
  for (int i = 0; i < n; i++) {
   float moved[2], bend;
   PC_MAP(&f->g, f->line, local[i][0], local[i][1], moved, &bend);
   pc_on_screen(f, moved, pos[i]);
   near[i][0] = pos[i][0] + off / 2.0f;
   near[i][1] = pos[i][1] + off / 2.0f * 1.3f;
   pos[i][0] += off;
   pos[i][1] += off * 1.3f;
   c[i] = pc_with_alpha(f->look->shadow, alpha);
  }
  f->sink->fan(NULL, f->look->mode_solid, n, (const float (*)[2])pos, NULL, c);
  f->sink->fan(NULL, f->look->mode_solid, n, (const float (*)[2])near, NULL, c);
 }
}

static PC_FN void pc_back_stripe(const pc_frame *f, const float poly[][2], int n,
                                 bool vertical, float start, uint32_t colour)
{
 float a[PAGE_CURL_MAX][2], b[PAGE_CURL_MAX][2], pos[PAGE_CURL_MAX][2];
 uint32_t c[PAGE_CURL_MAX];
 float x = vertical ? 1.0f : 0.0f, y = vertical ? 0.0f : 1.0f;
 int m = PC_CLIP(poly, n, x, y, -start, a);
 m = PC_CLIP((const float (*)[2])a, m, -x, -y, start + UI_PAPER_RULE_PX, b);
 if (m < 3) return;
 for (int i = 0; i < m; i++) {
  float moved[2], bend;
  PC_MAP(&f->g, f->line, b[i][0], b[i][1], moved, &bend);
  pc_on_screen(f, moved, pos[i]);
  c[i] = colour;
 }
 f->sink->fan(NULL, f->look->mode_solid, m, (const float (*)[2])pos, NULL, c);
}

typedef struct {
 int n;
 float local[PAGE_CURL_MAX][2], pos[PAGE_CURL_MAX][2], lit[PAGE_CURL_MAX];
} pc_back_band;

static PC_FN void pc_back_rules(const bb_page_curl_desc *l, const pc_frame *f, const pc_back_band *b)
{
 if (b->n < 3) return;
 float low = l->h, high = 0.0f;
 for (int i = 0; i < b->n; i++) {
  float y = b->local[i][1];
  if (y < low) low = y;
  if (y > high) high = y;
 }
 for (float y = l->rule_y0; y <= high; y += l->rule_step)
  if (y + UI_PAPER_RULE_PX >= low) pc_back_stripe(f, (const float (*)[2])b->local, b->n, false, y, l->rule);
 if (l->margin)
  pc_back_stripe(f, (const float (*)[2])b->local, b->n, true, l->w - l->margin_x, l->margin);
}

static PC_FN void pc_back_ink(const bb_page_curl_desc *l, const pc_frame *f, const pc_back_band *b)
{
 if (b->n < 3) return;
 float uv[PAGE_CURL_MAX][2];
 uint32_t c[PAGE_CURL_MAX];
 for (int i = 0; i < b->n; i++) {
  uv[i][0] = l->art_left + (1.0f - b->local[i][0] / l->w) * (l->art_right - l->art_left);
  uv[i][1] = l->art_top + b->local[i][1] / l->h * (l->art_bottom - l->art_top);
  c[i] = l->ink;
 }
 f->sink->fan(l->art_tex, l->mode_text, b->n, (const float (*)[2])b->pos, (const float (*)[2])uv, c);
}

static PC_FN void pc_paper_spot(const pc_frame *f, float uv[2])
{
 const bb_page_curl_desc *l = f->look;
 float y = l->h - UI_PAGE_CURL_SPOT;
 if (l->rule_step > 0.0f) {
  int k = (int)((y - l->rule_y0) / l->rule_step);
  y = l->rule_y0 + (k - 0.5f) * l->rule_step;
 }
 const float p[2] = { l->w - UI_PAGE_CURL_SPOT, y };
 float on[1][2];
 pc_on_screen(f, p, on[0]);
 pc_picture_uv((const float (*)[2])on, 1, (float (*)[2])uv);
}

static PC_FN void pc_back(const pc_frame *f, void *pic)
{
 pc_back_band bands[UI_PAGE_CURL_ROLL_BANDS + 1];
 const uint32_t solid = f->look->back_solid;
 const int first = pc_first_span(f);
 float spot[2] = { 0.0f, 0.0f };
 if (!solid) { pc_paper_spot(f, spot); f->sink->opaque(true); }
 for (int k = first; k <= UI_PAGE_CURL_ROLL_BANDS; k++) {
  pc_back_band *b = &bands[k];
  float a, z, was[PAGE_CURL_MAX][2], uv[PAGE_CURL_MAX][2];
  uint32_t c[PAGE_CURL_MAX];
  pc_flap_span(f, k, &a, &z);
  b->n = pc_band(f, a, z, b->local, b->pos, was, b->lit);
  for (int i = 0; i < b->n; i++) {
   c[i] = pc_shade(solid ? solid : f->look->back, b->lit[i]);
   if (!solid) { uv[i][0] = spot[0]; uv[i][1] = spot[1]; }
  }
  f->sink->fan(solid ? NULL : pic, solid ? f->look->mode_solid : f->look->mode_image, b->n,
               (const float (*)[2])b->pos, solid ? NULL : (const float (*)[2])uv, c);
 }
 if (!solid) f->sink->opaque(false);
 const bb_page_curl_desc *l = f->look;
 if (l->rule) for (int k = first; k <= UI_PAGE_CURL_ROLL_BANDS; k++) pc_back_rules(l, f, &bands[k]);
 if (l->art_tex) for (int k = first; k <= UI_PAGE_CURL_ROLL_BANDS; k++) pc_back_ink(l, f, &bands[k]);
}

#ifdef BB_RESIDENT_MODULE_BUILD
void mod_page_curl_draw(void *pic, float open, const bb_page_curl_desc *look, const bb_page_curl_sink *sink)
#else
static PC_FN void pc_curl_draw_impl(void *pic, float open, const bb_page_curl_desc *look, const bb_page_curl_sink *sink)
#endif
{
 if (!look || !sink || !sink->fan || !sink->opaque) return;
 pc_frame f;
 pc_frame_init(&f, look, sink, open);
 pc_hover_shade(&f);
 pc_front(&f, pic);
 float k = PC_SHADOW(open);
 pc_flap_shadow(&f, UI_PAGE_CURL_DROP, k * UI_PAGE_CURL_DROP_ALPHA);
 pc_back(&f, pic);
}
