/* The page curl's drawing (page_curl_draw.h), built like the classic cylinder page curl: the sheet is cut into bands
 * parallel to the fold, each band's corners moved by the shared shape (page_curl_map in page_turn_model.c), and drawn
 * in passes: the next page under the flap shaded where it hovers; the part of the sheet still lying flat; the front
 * of the roll (the sheet's own picture, darkening into the bend); the flap's shadow on the sheet; then the flap: the
 * BACK of this sheet, its paper in its own shade with the ruled lines and the mirrored margin running on from the
 * front, now and then somebody's doodles in ink, a highlight where it rolls. Everything stays above the button bar. No text is
 * laid out again: the sheet is a picture, its back is drawn from the look's colours. */
#include <3ds.h>
#include <citro2d.h>
#include <math.h>
#include <string.h>
#include "scene_batch.h"
#include "page_curl_draw.h"
#include "cold_code.h"
#include "ui_style.h"

#define COLS 240   /* the bottom target: 240 wide (screen Y), 320 tall (screen X); pictures are 256 x 512 */
#define TEX_W 256
#define TEX_H 512
#define Z 1.0f
#define PI 3.14159265f

static const u32 white[PAGE_CURL_MAX] BB_MENU_TEXT_CONST = { ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u };

/* One frame of the curl: the shape, the fold line, and where the sheet lies on the screen. */
typedef struct {
 page_curl g;
 float line, open, cx, cy, c, s;
 const page_curl_look *look;
} curl_frame;

/* ---------------------------------------------------------------- polygons */
BB_MENU_CODE static void fan_vertex(C2Di_Vertex *v, const float *pos, const float *uv, bool textured, u32 colour)
{
 v->pos[0] = pos[0]; v->pos[1] = pos[1]; v->pos[2] = Z;
 v->texcoord[0] = uv ? uv[0] : 0; v->texcoord[1] = uv ? uv[1] : 0;
 v->ptcoord[0] = 0; v->ptcoord[1] = textured ? 1 : 0; v->color = colour;
}
/* Room for a fan of n points in citro2d's batch, its triangles' indices written; NULL when the batch is full. */
BB_MENU_CODE static C2Di_Context *fan_reserve(C3D_Tex *tex, u32 mode, int n)
{
 C2Di_Context *ctx = scene_reserve(n, 3 * (n - 2), mode, tex);
 if (!ctx) return NULL;
 unsigned base = ctx->vtxBufPos;
 u16 *ix = ctx->idxBuf + ctx->idxBufPos;
 for (int i = 1; i + 1 < n; i++) { *ix++ = base; *ix++ = base + i; *ix++ = base + i + 1; }
 ctx->idxBufPos += 3 * (n - 2);
 return ctx;
}
BB_MENU_CODE void page_fan(C3D_Tex *tex, u32 mode, int n, const float pos[][2], const float uv[][2], const u32 *colour)
{
 if (n < 3) return;
 C2Di_Context *ctx = fan_reserve(tex, mode, n);
 if (!ctx) return;
 unsigned base = ctx->vtxBufPos;
 for (int i = 0; i < n; i++) fan_vertex(&ctx->vtxBuf[base + i], pos[i], uv ? uv[i] : NULL, tex != NULL, colour[i]);
 ctx->vtxBufPos += n;
}

/* A touch-screen point's place in a picture: the target is rotated (its X is 240 minus screen Y, its rows screen X),
 * and its first row is the texture's top (checked on headless Azahar frames). */
BB_MENU_CODE static void picture_uv(const float p[][2], int n, float uv[][2])
{
 for (int i = 0; i < n; i++) { uv[i][0] = (COLS - p[i][1]) / TEX_W; uv[i][1] = 1 - p[i][0] / TEX_H; }
}

BB_MENU_CODE static u32 shade(u32 c, float k)
{
 k = k < 0 ? 0 : k > 1.2f ? 1.2f : k;
 u32 out = c & 0xff000000;
 for (int s = 0; s < 24; s += 8) {
  float v = ((c >> s) & 0xff) * k;
  out |= (u32)(v > 255 ? 255 : v) << s;
 }
 return out;
}
BB_MENU_CODE static u32 with_alpha(u32 c, float a) { return (c & 0x00ffffff) | (u32)(a < 0 ? 0 : a > 255 ? 255 : a) << 24; }

/* Pictures of the screen are copied, never blended: the screen's alpha channel is not the picture's coverage (a
 * translucent bar leaves it below 1), and blending it would let the page beneath show through. */
BB_MENU_CODE static void opaque(bool on)
{
 C2D_Flush();
 if (on) C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
 else C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
}

BB_MENU_CODE void page_clip(bool on)
{
 C2D_Flush();   /* the bottom target is rotated: its X axis is 240 minus screen Y (ui_card.c's card_clip) */
 C3D_SetScissor(on ? GPU_SCISSOR_NORMAL : GPU_SCISSOR_DISABLE, UI_SCREEN_HEIGHT - BAR_TOP, 0, UI_SCREEN_HEIGHT,
   UI_BOTTOM_SCREEN_WIDTH);
}

BB_MENU_CODE void page_picture_still(C3D_Tex *pic, float x0, float y0, float x1, float y1, bool shown)
{
 if (!shown) return;
 const float r[4][2] = { { x0, y0 }, { x1, y0 }, { x1, y1 }, { x0, y1 } };
 float uv[4][2];
 picture_uv(r, 4, uv);
 opaque(true);
 page_fan(pic, C2DiF_Mode_ImageMult, 4, r, uv, white);
 opaque(false);
}

/* ---------------------------------------------------------------- the sheet's frame */
BB_MENU_CODE static void frame_init(curl_frame *f, const page_curl_look *look, float open)
{
 page_curl_setup(&f->g, look->w, look->h, look->radius, page_curl_angle(open));
 f->line = page_curl_line(&f->g, open);
 f->open = open;
 f->cx = look->x0 + look->w / 2; f->cy = look->y0 + look->h / 2;
 f->c = cosf(look->tilt); f->s = sinf(look->tilt);
 f->look = look;
}
/* A point of the sheet's frame on the screen (the sheet turned by its tilt about its middle). */
BB_MENU_CODE static void on_screen(const curl_frame *f, const float *p, float out[2])
{
 float dx = p[0] - f->look->w / 2, dy = p[1] - f->look->h / 2;
 out[0] = f->cx + dx * f->c - dy * f->s;
 out[1] = f->cy + dx * f->s + dy * f->c;
}
/* Points of the sheet's frame: where the curl puts them on the screen, where they were, how lit they are. */
BB_MENU_CODE static void place(const curl_frame *f, const float local[][2], int n, float pos[][2], float was[][2],
                               float lit[])
{
 for (int i = 0; i < n; i++) {
  float moved[2], bend;
  page_curl_map(&f->g, f->line, local[i][0], local[i][1], moved, &bend);
  on_screen(f, moved, pos[i]);
  on_screen(f, local[i], was[i]);
  lit[i] = page_curl_shade(bend);
 }
}
/* The sheet between two distances from the corner along the pull, placed. */
BB_MENU_CODE static int band(const curl_frame *f, float a, float b, float local[PAGE_CURL_MAX][2],
                             float pos[PAGE_CURL_MAX][2], float was[PAGE_CURL_MAX][2], float lit[PAGE_CURL_MAX])
{
 int n = page_curl_band(&f->g, f->look->w, f->look->h, a, b, local);
 place(f, (const float (*)[2])local, n, pos, was, lit);
 return n;
}

/* ---------------------------------------------------------------- the next page and the front of the sheet */
/* The next page where the flap hovers: a little darker, most at the fold (linear along the pull from a to b). */
BB_MENU_CODE static void shade_band(const curl_frame *f, float a, float b, float ka, float kb)
{
 float local[PAGE_CURL_MAX][2], was[PAGE_CURL_MAX][2];
 u32 c[PAGE_CURL_MAX];
 int n = page_curl_band(&f->g, f->look->w, f->look->h, a, b, local);
 for (int i = 0; i < n; i++) {
  on_screen(f, local[i], was[i]);
  float t = b > a ? (page_curl_along(&f->g, local[i][0], local[i][1]) - a) / (b - a) : 0;
  c[i] = with_alpha(f->look->shadow, ka + (kb - ka) * (t < 0 ? 0 : t > 1 ? 1 : t));
 }
 page_fan(NULL, C2DiF_Mode_Solid, n, (const float (*)[2])was, NULL, c);
}
BB_MENU_CODE static void hover_shade(const curl_frame *f)
{
 float k = page_curl_shadow(f->open), fold = f->line - f->g.r, from = fold - UI_PAGE_CURL_SHADOW_W;
 float light = k * UI_PAGE_CURL_REVEAL_ALPHA, strong = k * UI_PAGE_CURL_SHADOW_ALPHA;
 shade_band(f, -1, from, light, light);
 shade_band(f, from, fold, light, strong);
 shade_band(f, fold, f->line, strong, strong);
}
/* Part of the sheet with its own picture (flat, or the front of the roll darkening into the bend). */
BB_MENU_CODE static void picture_band(const curl_frame *f, C3D_Tex *pic, float a, float b)
{
 float local[PAGE_CURL_MAX][2], pos[PAGE_CURL_MAX][2], was[PAGE_CURL_MAX][2], uv[PAGE_CURL_MAX][2], lit[PAGE_CURL_MAX];
 u32 c[PAGE_CURL_MAX];
 int n = band(f, a, b, local, pos, was, lit);
 for (int i = 0; i < n; i++) c[i] = shade(~0u, lit[i]);
 picture_uv((const float (*)[2])was, n, uv);
 page_fan(pic, C2DiF_Mode_ImageMult, n, (const float (*)[2])pos, (const float (*)[2])uv, c);
}
BB_MENU_CODE static void front(const curl_frame *f, C3D_Tex *pic)
{
 opaque(true);
 picture_band(f, pic, f->line, f->g.len + 2);
 for (int k = 0; f->g.r > 0 && k < UI_PAGE_CURL_ROLL_BANDS; k++) {
  float b0 = PI / 2 * k / UI_PAGE_CURL_ROLL_BANDS, b1 = PI / 2 * (k + 1) / UI_PAGE_CURL_ROLL_BANDS;
  picture_band(f, pic, f->line - f->g.r * b1, f->line - f->g.r * b0);
 }
 opaque(false);
}

/* ---------------------------------------------------------------- the flap: the back of this sheet */
/* The stretches of the flap, from the top of the roll to its free part: k = 0 .. UI_PAGE_CURL_ROLL_BANDS (the last is
 * the part lying flat on top). */
BB_MENU_CODE static void flap_span(const curl_frame *f, int k, float *a, float *b)
{
 const float roll = PI * f->g.r, step = roll / 2 / UI_PAGE_CURL_ROLL_BANDS;
 if (k == UI_PAGE_CURL_ROLL_BANDS) { *a = -1; *b = f->line - roll; return; }
 *a = f->line - roll / 2 - step * (k + 1);
 *b = f->line - roll / 2 - step * k;
}
BB_MENU_CODE static int first_span(const curl_frame *f) { return f->g.r > 0 ? 0 : UI_PAGE_CURL_ROLL_BANDS; }
/* Two soft layers use the same mapped outline, offset down and right. */
BB_MENU_CODE static void flap_shadow(const curl_frame *f, float off, float alpha)
{
 for (int k = first_span(f); k <= UI_PAGE_CURL_ROLL_BANDS; k++) {
  float a, b, local[PAGE_CURL_MAX][2], pos[PAGE_CURL_MAX][2], near[PAGE_CURL_MAX][2];
  u32 c[PAGE_CURL_MAX];
  flap_span(f, k, &a, &b);
  int n = page_curl_band(&f->g, f->look->w, f->look->h, a, b, local);
  for (int i = 0; i < n; i++) {
   float moved[2], bend;
   page_curl_map(&f->g, f->line, local[i][0], local[i][1], moved, &bend);
   on_screen(f, moved, pos[i]);
   near[i][0] = pos[i][0] + off / 2;
   near[i][1] = pos[i][1] + off / 2 * 1.3f;
   pos[i][0] += off;
   pos[i][1] += off * 1.3f;
   c[i] = with_alpha(f->look->shadow, alpha);
  }
  page_fan(NULL, C2DiF_Mode_Solid, n, (const float (*)[2])pos, NULL, c);
  page_fan(NULL, C2DiF_Mode_Solid, n, (const float (*)[2])near, NULL, c);
 }
}
/* The stripe spans the sheet in one axis, so only the other needs clipping. */
BB_MENU_CODE static void back_stripe(const curl_frame *f, const float poly[][2], int n,
                                     bool vertical, float start, u32 colour)
{
 float a[PAGE_CURL_MAX][2], b[PAGE_CURL_MAX][2], pos[PAGE_CURL_MAX][2];
 u32 c[PAGE_CURL_MAX];
 float x = vertical, y = !vertical;
 int m = page_curl_clip(poly, n, x, y, -start, a);
 m = page_curl_clip((const float (*)[2])a, m, -x, -y, start + UI_PAPER_RULE_PX, b);
 if (m < 3) return;
 for (int i = 0; i < m; i++) {
  float moved[2], bend;
  page_curl_map(&f->g, f->line, b[i][0], b[i][1], moved, &bend);
  on_screen(f, moved, pos[i]);
  c[i] = colour;
 }
 page_fan(NULL, C2DiF_Mode_Solid, m, (const float (*)[2])pos, NULL, c);
}

typedef struct {
 int n;
 float local[PAGE_CURL_MAX][2], pos[PAGE_CURL_MAX][2], lit[PAGE_CURL_MAX];
} back_band;

BB_MENU_CODE static void back_rules(const page_curl_look *l, const curl_frame *f, const back_band *b)
{
 if (b->n < 3) return;
 float low = l->h, high = 0;
 for (int i = 0; i < b->n; i++) {
  float y = b->local[i][1];
  if (y < low) low = y;
  if (y > high) high = y;
 }
 for (float y = l->rule_y0; y <= high; y += l->rule_step)
  if (y + UI_PAPER_RULE_PX >= low) back_stripe(f, b->local, b->n, false, y, l->rule);
 back_stripe(f, b->local, b->n, true, l->w - l->margin_x, l->margin);
}
BB_MENU_CODE static void back_ink(const page_curl_look *l, const back_band *b)
{
 if (b->n < 3) return;
 const Tex3DS_SubTexture *st = l->art->subtex;
 float uv[PAGE_CURL_MAX][2];
 u32 c[PAGE_CURL_MAX];
 for (int i = 0; i < b->n; i++) {
  uv[i][0] = st->left + (1 - b->local[i][0] / l->w) * (st->right - st->left);
  uv[i][1] = st->top + b->local[i][1] / l->h * (st->bottom - st->top);
  c[i] = l->ink;
 }
 page_fan(l->art->tex, C2DiF_Mode_Text, b->n, b->pos, (const float (*)[2])uv, c);
}

/* Where the back takes its paper from: a blank spot of the sheet's own picture near its corner, between two rules, so
 * the back is the same paper under the same light as the front. */
BB_MENU_CODE static void paper_spot(const curl_frame *f, float uv[2])
{
 const page_curl_look *l = f->look;
 float y = l->h - UI_PAGE_CURL_SPOT;
 if (l->rule_step > 0) {   /* halfway between the last two rules above the corner */
  int k = (int)((y - l->rule_y0) / l->rule_step);
  y = l->rule_y0 + (k - .5f) * l->rule_step;
 }
 const float p[2] = { l->w - UI_PAGE_CURL_SPOT, y };
 float on[1][2];
 on_screen(f, p, on[0]);
 picture_uv((const float (*)[2])on, 1, (float (*)[2])uv);
}
/* Back bands share edges and never overlap, so paper can go down in one
 * opaque pass before the blended rules and ink. */
BB_MENU_CODE static void back(const curl_frame *f, C3D_Tex *pic)
{
 back_band bands[UI_PAGE_CURL_ROLL_BANDS + 1];
 const u32 solid = f->look->back_solid;
 const int first = first_span(f);
 float spot[2] = {0};
 if (!solid) { paper_spot(f, spot); opaque(true); }
 for (int k = first; k <= UI_PAGE_CURL_ROLL_BANDS; k++) {
  back_band *b = &bands[k];
  float a, z, was[PAGE_CURL_MAX][2], uv[PAGE_CURL_MAX][2];
  u32 c[PAGE_CURL_MAX];
  flap_span(f, k, &a, &z);
  b->n = band(f, a, z, b->local, b->pos, was, b->lit);
  for (int i = 0; i < b->n; i++) {
   c[i] = shade(solid ? solid : f->look->back, b->lit[i]);
   if (!solid) { uv[i][0] = spot[0]; uv[i][1] = spot[1]; }
  }
  page_fan(solid ? NULL : pic, solid ? C2DiF_Mode_Solid : C2DiF_Mode_ImageMult, b->n,
   (const float (*)[2])b->pos, solid ? NULL : (const float (*)[2])uv, c);
 }
 if (!solid) opaque(false);
 const page_curl_look *l = f->look;
 if (l->rule) for (int k = first; k <= UI_PAGE_CURL_ROLL_BANDS; k++) back_rules(l, f, &bands[k]);
 if (l->art) for (int k = first; k <= UI_PAGE_CURL_ROLL_BANDS; k++) back_ink(l, &bands[k]);
}

BB_MENU_CODE void page_curl_draw(C3D_Tex *pic, float open, const page_curl_look *look)
{
 curl_frame f;
 frame_init(&f, look, open);
 hover_shade(&f);
 front(&f, pic);
 float k = page_curl_shadow(open);
 flap_shadow(&f, UI_PAGE_CURL_DROP, k * UI_PAGE_CURL_DROP_ALPHA);
 back(&f, pic);
}
