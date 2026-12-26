/* Nintendo DS M4 PICA200 hardware 2D backend (3DS only, behind BB_EXPERIMENTAL_NDS=1).
 * GPL-2.0-or-later. Uses BreadBox's C2D/C3D conventions (gba_picture_mix.h, gpu_state.h):
 * dirty-cached RGBA5551 BG/OBJ textures in Morton order, PICA200 textured quads + scissor bands
 * for pica_native spans, and exact hybrid strip upload for complex blend/window/affine spans. */
#if defined(__3DS__)
#include <3ds.h>
#include <citro2d.h>
#include <stdlib.h>
#include <string.h>
#include "platform_video.h"
#include "retro_host.h"
#include "nds_gpu2d.h"
#include "nds_gpu3d_pica.h"
#include "nds_stub.h"
#include "cold_code.h"

/* This file goes to the layout's gaps (BB_MENU_OBJECT) and its zeroed state, where it is large, to the slot behind the
 * engine image (BB_SESSION_BSS): a Nintendo DS build keeps the shipping layout (docs/dev/loadable-core.md). */
BB_MENU_OBJECT;
BB_MENU_TEXT_STRINGS;


#define OBJ_ATLAS_DIM 256u

typedef struct {
	C3D_Tex  tex;
	uint16_t w, h;
	uint32_t gen;
	bool     ready;
} pica_layer_tex;

typedef struct {
	uint16_t x, y;
	bool     packed;
} pica_sprite_pos;

static C3D_Tex screen_tex[2] BB_SESSION_BSS;
static C3D_RenderTarget *screen_rt[2] BB_SESSION_BSS;
static C3D_Tex fb_tex[2] BB_SESSION_BSS;
static pica_layer_tex bg_c3d[2][4] BB_SESSION_BSS;
static C3D_Tex obj_atlas[2] BB_SESSION_BSS;
static uint32_t obj_gen[2] BB_SESSION_BSS;
static pica_sprite_pos obj_pos[2][NDS_G2D_MAX_SPRITES] BB_SESSION_BSS;
static bool obj_atlas_ok[2] BB_SESSION_BSS;
static C3D_Tex *present_tex[2] BB_SESSION_BSS;
static const nds_g3d_gpu *bound_g3d;
static bool hw_3d_frame BB_SESSION_BSS;
static uint16_t last_powcnt1 BB_SESSION_BSS;
static bool pica_ready BB_SESSION_BSS;

void nds_g2d_pica_set_3d(void *g3d_gpu)
{
	bound_g3d = (const nds_g3d_gpu *)g3d_gpu;
}

static inline uint16_t ds5551_to_pica5551(uint16_t px)
{
	if (!(px & 0x8000u)) return 0u;
	uint16_t r = px & 31u;
	uint16_t g = (px >> 5) & 31u;
	uint16_t b = (px >> 10) & 31u;
	return (uint16_t)((r << 11) | (g << 6) | (b << 1) | 1u);
}

static inline uint32_t ds555_to_abgr8(uint16_t c)
{
	uint32_t r5 = c & 31u;
	uint32_t g5 = (c >> 5) & 31u;
	uint32_t b5 = (c >> 10) & 31u;
	uint32_t r = (r5 << 3) | (r5 >> 2);
	uint32_t g = (g5 << 3) | (g5 >> 2);
	uint32_t b = (b5 << 3) | (b5 >> 2);
	return 0xFF000000u | (b << 16) | (g << 8) | r;
}

/* Morton 8x8 tile swizzle helper (PICA200 native tiled texture layout, top-down V=1..0 matching bb_retro_upload). */
static inline unsigned morton_in_tile(unsigned x, unsigned y)
{
	static const uint8_t lut[8] = { 0, 1, 4, 5, 16, 17, 20, 21 };
	return (unsigned)lut[x & 7u] | ((unsigned)lut[y & 7u] << 1);
}

static void upload_rgba5551_morton(uint16_t *dst, unsigned tex_w, unsigned tex_h,
                                   const uint16_t *src, unsigned src_w, unsigned src_h,
                                   unsigned dst_x, unsigned dst_y, bool hflip, bool vflip)
{
	(void)tex_h;
	unsigned tiles_x = tex_w >> 3;
	for (unsigned sy = 0; sy < src_h; sy++) {
		unsigned py = dst_y + sy;
		unsigned ty = py >> 3;
		unsigned src_y = vflip ? (src_h - 1u - sy) : sy;
		const uint16_t *srow = src + src_y * src_w;
		for (unsigned sx = 0; sx < src_w; sx++) {
			unsigned px = dst_x + sx;
			unsigned tx = px >> 3;
			unsigned src_x = hflip ? (src_w - 1u - sx) : sx;
			unsigned idx = ((ty * tiles_x + tx) << 6) | morton_in_tile(px, py);
			dst[idx] = ds5551_to_pica5551(srow[src_x]);
		}
	}
}

static bool sync_bg_tex(unsigned eng, unsigned bg, const nds_g2d_bg_tex *src)
{
	if (!src->valid || !src->pixels || src->w == 0 || src->h == 0) return false;
	pica_layer_tex *lt = &bg_c3d[eng][bg];
	if (lt->ready && (lt->w != src->w || lt->h != src->h)) {
		C3D_TexDelete(&lt->tex);
		lt->ready = false;
	}
	if (!lt->ready) {
		if (!C3D_TexInit(&lt->tex, src->w, src->h, GPU_RGBA5551)) return false;
		C3D_TexSetFilter(&lt->tex, GPU_NEAREST, GPU_NEAREST);
		C3D_TexSetWrap(&lt->tex, GPU_REPEAT, GPU_REPEAT);
		lt->w = src->w;
		lt->h = src->h;
		lt->gen = 0;
		lt->ready = true;
	}
	if (lt->gen != src->tex_gen) {
		upload_rgba5551_morton((uint16_t *)lt->tex.data, src->w, src->h,
		                       src->pixels, src->w, src->h, 0, 0, false, false);
		GSPGPU_FlushDataCache(lt->tex.data, lt->tex.size);
		lt->gen = src->tex_gen;
	}
	return true;
}

static bool sync_obj_atlas(unsigned eng, const nds_g2d_obj_cache *oc)
{
	if (!oc->valid) return false;
	if (!obj_atlas[eng].data) {
		if (!C3D_TexInit(&obj_atlas[eng], OBJ_ATLAS_DIM, OBJ_ATLAS_DIM, GPU_RGBA5551))
			return false;
		C3D_TexSetFilter(&obj_atlas[eng], GPU_NEAREST, GPU_NEAREST);
		C3D_TexSetWrap(&obj_atlas[eng], GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
		obj_gen[eng] = 0;
	}
	if (obj_gen[eng] == oc->tex_gen)
		return obj_atlas_ok[eng];

	memset(obj_atlas[eng].data, 0, obj_atlas[eng].size);
	unsigned cx = 0, cy = 0, row_h = 0;
	bool all_fit = true;
	for (unsigned i = 0; i < oc->count; i++) {
		const nds_g2d_sprite *sp = &oc->sprites[i];
		obj_pos[eng][i].packed = false;
		if (sp->affine || sp->mode == 1u || sp->mode == 2u) continue;
		if (cx + sp->w > OBJ_ATLAS_DIM) { cx = 0; cy += row_h; row_h = 0; }
		if (cy + sp->h > OBJ_ATLAS_DIM) { all_fit = false; break; }
		upload_rgba5551_morton((uint16_t *)obj_atlas[eng].data, OBJ_ATLAS_DIM, OBJ_ATLAS_DIM,
		                       oc->pool + sp->pix_off, sp->w, sp->h, cx, cy, sp->hflip, sp->vflip);
		obj_pos[eng][i] = (pica_sprite_pos){ (uint16_t)cx, (uint16_t)cy, true };
		cx += sp->w;
		if (sp->h > row_h) row_h = sp->h;
	}
	GSPGPU_FlushDataCache(obj_atlas[eng].data, obj_atlas[eng].size);
	obj_gen[eng] = oc->tex_gen;
	obj_atlas_ok[eng] = all_fit;
	return all_fit;
}

static void draw_bg_wrapped(const pica_layer_tex *lt, unsigned hofs, unsigned vofs)
{
	Tex3DS_SubTexture sub = { lt->w, lt->h, 0.0f, 1.0f, 1.0f, 0.0f };
	C2D_Image img = { (C3D_Tex *)&lt->tex, &sub };
	int x0 = -(int)(hofs & (lt->w - 1u));
	int y0 = -(int)(vofs & (lt->h - 1u));
	for (int y = y0; y < BB_NDS_SCREEN_H; y += (int)lt->h) {
		for (int x = x0; x < BB_NDS_SCREEN_W; x += (int)lt->w)
			C2D_DrawImageAt(img, (float)x, (float)y, 0.5f, NULL, 1.0f, 1.0f);
	}
}

static void draw_native_band(unsigned eng, const nds_g2d *g, const nds_g2d_band *b)
{
	const nds_g2d_line *s = &b->st;
	C2D_DrawRectSolid(0.0f, (float)b->y0, 0.5f, (float)BB_NDS_SCREEN_W, (float)(b->y1 - b->y0),
	                  ds555_to_abgr8(s->backdrop));
	C2D_Flush();
	C3D_AlphaTest(true, GPU_GREATER, 0);

	for (int prio = 3; prio >= 0; prio--) {
		for (int bg = 3; bg >= 0; bg--) {
			if (!(s->dispcnt & (1u << (8u + (unsigned)bg)))) continue;
			bool is3d = (eng == 0 && bg == 0 && (s->dispcnt & (1u << 3)));
			if ((s->bgcnt[bg] & 3u) != (unsigned)prio) continue;
			if (is3d && hw_3d_frame) {
				C3D_Tex *tx3 = nds_g3d_pica_color_tex();
				if (tx3) {
					Tex3DS_SubTexture sub = { BB_NDS_SCREEN_W, BB_NDS_SCREEN_H, 0.0f, 1.0f, 1.0f,
					                          1.0f - (float)BB_NDS_SCREEN_H / 256.0f };
					C2D_Image img = { tx3, &sub };
					int x0 = -(int)(s->bghofs[0] & 511u);
					if (x0 < BB_NDS_SCREEN_W && x0 + BB_NDS_SCREEN_W > 0)
						C2D_DrawImageAt(img, (float)x0, 0.0f, 0.5f, NULL, 1.0f, 1.0f);
					if (x0 + 512 < BB_NDS_SCREEN_W)
						C2D_DrawImageAt(img, (float)(x0 + 512), 0.0f, 0.5f, NULL, 1.0f, 1.0f);
				}
			} else if (bg_c3d[eng][bg].ready) {
				draw_bg_wrapped(&bg_c3d[eng][bg], s->bghofs[bg], is3d ? 0u : s->bgvofs[bg]);
			}
		}
		if (s->dispcnt & (1u << 12)) {
			const nds_g2d_obj_cache *oc = &g->obj[eng];
			for (int i = (int)oc->count - 1; i >= 0; i--) {
				const nds_g2d_sprite *sp = &oc->sprites[i];
				if (sp->prio != (unsigned)prio || !obj_pos[eng][i].packed) continue;
				if ((int)sp->sy + (int)sp->bh <= (int)b->y0 || (int)sp->sy >= (int)b->y1) continue;
				float u0 = (float)obj_pos[eng][i].x / (float)OBJ_ATLAS_DIM;
				float u1 = (float)(obj_pos[eng][i].x + sp->w) / (float)OBJ_ATLAS_DIM;
				float v0 = 1.0f - (float)obj_pos[eng][i].y / (float)OBJ_ATLAS_DIM;
				float v1 = 1.0f - (float)(obj_pos[eng][i].y + sp->h) / (float)OBJ_ATLAS_DIM;
				Tex3DS_SubTexture sub = { sp->w, sp->h, u0, v0, u1, v1 };
				C2D_Image img = { &obj_atlas[eng], &sub };
				C2D_DrawImageAt(img, (float)sp->sx, (float)sp->sy, 0.5f, NULL, 1.0f, 1.0f);
			}
		}
	}
	C2D_Flush();
	C3D_AlphaTest(false, GPU_ALWAYS, 0);
}

bool nds_g2d_pica_init(void)
{
	if (pica_ready) return true;
	for (unsigned i = 0; i < 2u; i++) {
		if (!C3D_TexInitVRAM(&screen_tex[i], 256, 256, GPU_RGB565)) goto fail;
		C3D_TexSetFilter(&screen_tex[i], GPU_NEAREST, GPU_NEAREST);
		C3D_TexSetWrap(&screen_tex[i], GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
		screen_rt[i] = C3D_RenderTargetCreateFromTex(&screen_tex[i], GPU_TEXFACE_2D, 0, -1);
		if (!screen_rt[i]) goto fail;

		if (!C3D_TexInit(&fb_tex[i], 256, 256, GPU_RGB565)) goto fail;
		memset(fb_tex[i].data, 0, fb_tex[i].size);
		C3D_TexSetFilter(&fb_tex[i], GPU_NEAREST, GPU_NEAREST);
		C3D_TexSetWrap(&fb_tex[i], GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
		present_tex[i] = &fb_tex[i];
	}
	pica_ready = true;
	return true;
fail:
	nds_g2d_pica_exit();
	return false;
}

void nds_g2d_pica_exit(void)
{
	if (gspHasGpuRight()) video_gpu_idle();
	for (unsigned i = 0; i < 2u; i++) {
		if (screen_rt[i]) { C3D_RenderTargetDelete(screen_rt[i]); screen_rt[i] = NULL; }
		if (screen_tex[i].data) { C3D_TexDelete(&screen_tex[i]); memset(&screen_tex[i], 0, sizeof(screen_tex[i])); }
		if (fb_tex[i].data) { C3D_TexDelete(&fb_tex[i]); memset(&fb_tex[i], 0, sizeof(fb_tex[i])); }
		if (obj_atlas[i].data) { C3D_TexDelete(&obj_atlas[i]); memset(&obj_atlas[i], 0, sizeof(obj_atlas[i])); }
		obj_gen[i] = 0;
		obj_atlas_ok[i] = false;
		for (unsigned b = 0; b < 4u; b++) {
			if (bg_c3d[i][b].ready) { C3D_TexDelete(&bg_c3d[i][b].tex); bg_c3d[i][b].ready = false; }
		}
		present_tex[i] = NULL;
	}
	bound_g3d = NULL;
	hw_3d_frame = false;
	pica_ready = false;
}

bool nds_g2d_pica_render(const bb_nds *nds, nds_g2d *g)
{
	if (!pica_ready && !nds_g2d_pica_init()) return false;
	if (!gspHasGpuRight()) return false;

	video_gpu_frame_begin();
	video_gpu_wait_previous();
	last_powcnt1 = nds->powcnt1;
	hw_3d_frame = (nds->gpu3d_hw_ready && bound_g3d && bound_g3d->eligible)
	              ? nds_g3d_pica_render(bound_g3d) : false;

	for (unsigned eng = 0; eng < 2u; eng++) {
		bool any_native = false, any_sw = false, sync_ok = true;
		for (unsigned bi = 0; bi < g->band_count[eng]; bi++) {
			if (g->bands[eng][bi].pica_native) any_native = true;
			else any_sw = true;
		}
		if (any_native) {
			for (unsigned bg = 0; bg < 4u; bg++) {
				if (eng == 0u && bg == 0u && g->bg_tex[0][0].valid && g->bg_tex[0][0].bg_mode == 0xFEu) {
					if (hw_3d_frame) continue;
					if (nds->gpu3d_hw_ready) { sync_ok = false; break; }
				}
				if (g->bg_tex[eng][bg].valid && !g->bg_tex[eng][bg].is_affine)
					sync_ok &= sync_bg_tex(eng, bg, &g->bg_tex[eng][bg]);
			}
			if (g->obj[eng].valid && g->obj[eng].count > 0)
				sync_ok &= sync_obj_atlas(eng, &g->obj[eng]);
			if (!sync_ok) any_native = false;
		}

		if (!any_native) {
			for (unsigned bi = 0; bi < g->band_count[eng]; bi++)
				nds_g2d_render_band_sw(nds, g, eng, &g->bands[eng][bi], g->out_fb[eng]);
			if (!bb_retro_upload(fb_tex[eng].data, BB_NDS_SCREEN_W, 256, g->out_fb[eng],
			                     BB_NDS_SCREEN_W, BB_NDS_SCREEN_H, BB_NDS_SCREEN_W * 2, RETRO_PIXEL_FORMAT_RGB565))
				return false;
			GSPGPU_FlushDataCache(fb_tex[eng].data, fb_tex[eng].size);
			present_tex[eng] = &fb_tex[eng];
			continue;
		}

		if (any_sw) {
			for (unsigned bi = 0; bi < g->band_count[eng]; bi++) {
				if (!g->bands[eng][bi].pica_native)
					nds_g2d_render_band_sw(nds, g, eng, &g->bands[eng][bi], g->out_fb[eng]);
			}
			if (!bb_retro_upload(fb_tex[eng].data, BB_NDS_SCREEN_W, 256, g->out_fb[eng],
			                     BB_NDS_SCREEN_W, BB_NDS_SCREEN_H, BB_NDS_SCREEN_W * 2, RETRO_PIXEL_FORMAT_RGB565))
				return false;
			GSPGPU_FlushDataCache(fb_tex[eng].data, fb_tex[eng].size);
		}

		C2D_Prepare();
		C2D_SceneBegin(screen_rt[eng]);
		C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
		Tex3DS_SubTexture fb_sub = { BB_NDS_SCREEN_W, BB_NDS_SCREEN_H, 0.0f, 1.0f, 1.0f,
		                             1.0f - (float)BB_NDS_SCREEN_H / 256.0f };
		C2D_Image fb_img = { &fb_tex[eng], &fb_sub };
		for (unsigned bi = 0; bi < g->band_count[eng]; bi++) {
			const nds_g2d_band *b = &g->bands[eng][bi];
			C3D_SetScissor(GPU_SCISSOR_NORMAL, 0, 256u - b->y1, 256u, 256u - b->y0);
			if (b->pica_native) draw_native_band(eng, g, b);
			else { C2D_DrawImageAt(fb_img, 0.0f, 0.0f, 0.5f, NULL, 1.0f, 1.0f); C2D_Flush(); }
		}
		C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
		present_tex[eng] = &screen_tex[eng];
	}

	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
	C2D_Prepare();
	return true;
}

void nds_g2d_pica_draw_top(void *unused)
{
	(void)unused;
	unsigned eng = (last_powcnt1 & (1u << 15)) ? 0u : 1u;
	if (!pica_ready || !present_tex[eng]) return;
	Tex3DS_SubTexture sub = { BB_NDS_SCREEN_W, BB_NDS_SCREEN_H, 0.0f, 1.0f, 1.0f,
	                          1.0f - (float)BB_NDS_SCREEN_H / 256.0f };
	const float scale = bb_nds_view_scale();
	const GPU_TEXTURE_FILTER_PARAM filter = bb_nds_view_smooth() ? GPU_LINEAR : GPU_NEAREST;
	C3D_TexSetFilter(present_tex[eng], filter, filter);
	C2D_Image img = { present_tex[eng], &sub };
	C2D_DrawImageAt(img, (400.0f - BB_NDS_SCREEN_W * scale) / 2, (240.0f - BB_NDS_SCREEN_H * scale) / 2, 0.5f, NULL, scale, scale);
}

void nds_g2d_pica_draw_bottom(void *unused)
{
	(void)unused;
	unsigned eng = (last_powcnt1 & (1u << 15)) ? 1u : 0u;
	if (!pica_ready || !present_tex[eng]) return;
	Tex3DS_SubTexture sub = { BB_NDS_SCREEN_W, BB_NDS_SCREEN_H, 0.0f, 1.0f, 1.0f,
	                          1.0f - (float)BB_NDS_SCREEN_H / 256.0f };
	const float scale = bb_nds_view_scale();
	const GPU_TEXTURE_FILTER_PARAM filter = bb_nds_view_smooth() ? GPU_LINEAR : GPU_NEAREST;
	C3D_TexSetFilter(present_tex[eng], filter, filter);
	C2D_Image img = { present_tex[eng], &sub };
	C2D_DrawImageAt(img, (320.0f - BB_NDS_SCREEN_W * scale) / 2, (240.0f - BB_NDS_SCREEN_H * scale) / 2, 0.5f, NULL, scale, scale);
}
#endif
