/* The page curl's drawing (page_curl_draw.h): GPU fan/blend primitives stay here;
 * cylinder mesh & pass emission live in modules/resident/page_curl_draw.c on 3DS. */
#include <3ds.h>
#include <citro2d.h>
#include <string.h>
#include "scene_batch.h"
#include "page_curl_draw.h"
#include "resident_module.h"
#include "cold_code.h"
#include "ui_style.h"

#define TEX_W 256
#define TEX_H 512
#define Z 1.0f

static const u32 white[PAGE_CURL_MAX] BB_MENU_TEXT_CONST = { ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u };

BB_MENU_CODE static void fan_vertex(C2Di_Vertex *v, const float *pos, const float *uv, bool textured, u32 colour)
{
 v->pos[0] = pos[0]; v->pos[1] = pos[1]; v->pos[2] = Z;
 v->texcoord[0] = uv ? uv[0] : 0; v->texcoord[1] = uv ? uv[1] : 0;
 v->ptcoord[0] = 0; v->ptcoord[1] = textured ? 1 : 0; v->color = colour;
}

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

BB_MENU_CODE static void opaque(bool on)
{
 C2D_Flush();
 if (on) C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
 else C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
}

BB_MENU_CODE void page_clip(bool on)
{
 C2D_Flush();
 C3D_SetScissor(on ? GPU_SCISSOR_NORMAL : GPU_SCISSOR_DISABLE,
  0, 0, UI_SCREEN_HEIGHT, UI_BOTTOM_SCREEN_WIDTH);
}

BB_MENU_CODE void page_picture_still(C3D_Tex *pic)
{
 static const float pos[4][2] BB_MENU_TEXT_CONST = {
  { 0, 0 }, { UI_BOTTOM_SCREEN_WIDTH, 0 },
  { UI_BOTTOM_SCREEN_WIDTH, UI_SCREEN_HEIGHT }, { 0, UI_SCREEN_HEIGHT }
 };
 /* The screen fills the first 240 columns and 320 rows of the rotated texture. */
 static const float uv[4][2] BB_MENU_TEXT_CONST = {
  { (float)UI_SCREEN_HEIGHT / TEX_W, 1 },
  { (float)UI_SCREEN_HEIGHT / TEX_W, 1 - UI_BOTTOM_SCREEN_WIDTH_F / TEX_H },
  { 0, 1 - UI_BOTTOM_SCREEN_WIDTH_F / TEX_H }, { 0, 1 }
 };
 opaque(true);
 page_fan(pic, C2DiF_Mode_ImageMult, 4, pos, uv, white);
 opaque(false);
}

BB_MENU_CODE static void sink_fan(void *tex, uint32_t mode, int n, const float pos[][2], const float uv[][2], const uint32_t *colour)
{
 page_fan((C3D_Tex *)tex, (u32)mode, n, pos, uv, (const u32 *)colour);
}

#ifndef BB_USE_RESIDENT_MODULE
#include "../../modules/resident/page_curl_draw.c"
#endif

BB_MENU_CODE void page_curl_draw(C3D_Tex *pic, float open, const page_curl_look *look)
{
 if (!look) return;
 bb_page_curl_desc d = {
  .x0 = look->x0, .y0 = look->y0, .w = look->w, .h = look->h, .tilt = look->tilt,
  .radius = look->radius,
  .back = look->back, .back_solid = look->back_solid,
  .rule = look->rule, .margin = look->margin,
  .rule_y0 = look->rule_y0, .rule_step = look->rule_step,
  .margin_x = look->margin_x,
  .shadow = look->shadow, .ink = look->ink,
  .art_tex = look->art ? look->art->tex : NULL,
  .art_left = look->art && look->art->subtex ? look->art->subtex->left : 0.0f,
  .art_top = look->art && look->art->subtex ? look->art->subtex->top : 0.0f,
  .art_right = look->art && look->art->subtex ? look->art->subtex->right : 0.0f,
  .art_bottom = look->art && look->art->subtex ? look->art->subtex->bottom : 0.0f,
  .mode_solid = C2DiF_Mode_Solid,
  .mode_image = C2DiF_Mode_ImageMult,
  .mode_text = C2DiF_Mode_Text,
 };
 static const bb_page_curl_sink sink = { .fan = sink_fan, .opaque = opaque };
#ifdef BB_USE_RESIDENT_MODULE
 const bb_resident_exports *e = bb_resident_exports_get();
 if (e && e->page_turn) e->page_turn->curl_draw(pic, open, &d, &sink);
#else
 pc_curl_draw_impl(pic, open, &d, &sink);
#endif
}
