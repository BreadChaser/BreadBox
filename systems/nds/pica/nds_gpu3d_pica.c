/* Clean-room Nintendo DS 3D PICA200 Hardware Backend (3DS only, behind BB_EXPERIMENTAL_NDS=1).
 * GPL-2.0-or-later. Step 1: flat, Gouraud, and textured (Modulate/Decal, all 7 NDS formats)
 * opaque & alpha-blended polygons rendered directly to a 256x256 VRAM C3D_RenderTarget. */
#if defined(__3DS__)
#include <3ds.h>
#include <citro2d.h>
#include <citro3d.h>
#include <stdlib.h>
#include <string.h>
#include "platform_video.h"
#include "nds_gpu3d_pica.h"
#include "nds_gpu3d_shbin.h"
#include "cold_code.h"

/* The PICA200 drawing goes to the layout's gaps (BB_MENU_OBJECT), its zeroed state after everything pinned. */
BB_MENU_OBJECT;

typedef struct {
	float   x, y, z, w;
	float   u, v;
	uint8_t r, g, b, a;
} pica_3d_vtx;

typedef struct {
	C3D_Tex  tex;
	uint16_t w, h;
	uint32_t gen;
	bool     ready;
} pica_3d_tex;

static DVLB_s *vsh_dvlb BB_SESSION_BSS;
static shaderProgram_s vsh_prog BB_SESSION_BSS;
static C3D_AttrInfo vsh_attr BB_SESSION_BSS;
static C3D_Tex rt_color_tex BB_SESSION_BSS;
static C3D_RenderTarget *rt_target BB_SESSION_BSS;
static pica_3d_vtx *vbo_buf BB_SESSION_BSS;
static pica_3d_tex tex_cache[NDS_G3D_GPU_MAX_TEX] BB_SESSION_BSS;
static bool g3d_pica_ready BB_SESSION_BSS;

static inline uint8_t exp5_to_8(unsigned v) { return (uint8_t)((v << 3) | (v >> 2)); }

static inline unsigned morton8(unsigned x, unsigned y)
{
	static const uint8_t lut[8] = { 0, 1, 4, 5, 16, 17, 20, 21 };
	return (unsigned)lut[x & 7u] | ((unsigned)lut[y & 7u] << 1);
}

static void upload_rgba8_morton(uint32_t *dst, unsigned w, unsigned h,
                                const uint16_t *col555, const uint8_t *alpha5)
{
	unsigned tiles_x = w >> 3;
	for (unsigned y = 0; y < h; y++) {
		/* PICA200 V=0 is bottom of texture; flip Y on upload so v_norm = 1 - t/h matches. */
		unsigned py = (h - 1u) - y;
		unsigned ty = py >> 3;
		for (unsigned x = 0; x < w; x++) {
			unsigned tx = x >> 3;
			unsigned pi = y * w + x;
			uint16_t c = col555[pi];
			uint32_t r = exp5_to_8(c & 31u);
			uint32_t g = exp5_to_8((c >> 5) & 31u);
			uint32_t b = exp5_to_8((c >> 10) & 31u);
			uint32_t a = exp5_to_8(alpha5[pi]);
			unsigned idx = ((ty * tiles_x + tx) << 6) | morton8(x, py);
			/* GPU_RGBA8 in memory is ABGR little-endian (R in bits 24..31, A in bits 0..7). */
			dst[idx] = (r << 24) | (g << 16) | (b << 8) | a;
		}
	}
}

static bool sync_tex_slot(unsigned slot, const nds_g3d_tex_entry *src)
{
	if (!src->valid || !src->col555 || !src->alpha5 || src->w < 8u || src->h < 8u) return false;
	pica_3d_tex *dt = &tex_cache[slot];
	if (dt->ready && (dt->w != src->w || dt->h != src->h)) {
		C3D_TexDelete(&dt->tex);
		dt->ready = false;
	}
	if (!dt->ready) {
		if (!C3D_TexInit(&dt->tex, src->w, src->h, GPU_RGBA8)) return false;
		C3D_TexSetFilter(&dt->tex, GPU_NEAREST, GPU_NEAREST);
		dt->w = src->w;
		dt->h = src->h;
		dt->gen = 0;
		dt->ready = true;
	}
	if (dt->gen != src->gen) {
		upload_rgba8_morton((uint32_t *)dt->tex.data, src->w, src->h, src->col555, src->alpha5);
		GSPGPU_FlushDataCache(dt->tex.data, dt->tex.size);
		dt->gen = src->gen;
	}
	return true;
}

static GPU_TEXTURE_WRAP_PARAM pica_wrap(bool rep, bool flip)
{
	if (!rep) return GPU_CLAMP_TO_EDGE;
	return flip ? GPU_MIRRORED_REPEAT : GPU_REPEAT;
}

bool nds_g3d_pica_init(void)
{
	if (g3d_pica_ready) return true;
	vsh_dvlb = DVLB_ParseFile((u32 *)nds_gpu3d_shbin, nds_gpu3d_shbin_size);
	if (!vsh_dvlb) goto fail;
	shaderProgramInit(&vsh_prog);
	shaderProgramSetVsh(&vsh_prog, &vsh_dvlb->DVLE[0]);
	AttrInfo_Init(&vsh_attr);
	AttrInfo_AddLoader(&vsh_attr, 0, GPU_FLOAT, 4);
	AttrInfo_AddLoader(&vsh_attr, 1, GPU_FLOAT, 2);
	AttrInfo_AddLoader(&vsh_attr, 2, GPU_UNSIGNED_BYTE, 4);

	if (!C3D_TexInitVRAM(&rt_color_tex, 256, 256, GPU_RGBA8)) goto fail;
	C3D_TexSetFilter(&rt_color_tex, GPU_NEAREST, GPU_NEAREST);
	C3D_TexSetWrap(&rt_color_tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	rt_target = C3D_RenderTargetCreateFromTex(&rt_color_tex, GPU_TEXFACE_2D, 0, GPU_RB_DEPTH24_STENCIL8);
	if (!rt_target) goto fail;

	vbo_buf = linearAlloc(NDS_G3D_GPU_MAX_VERTS * sizeof(pica_3d_vtx));
	if (!vbo_buf) goto fail;
	g3d_pica_ready = true;
	return true;
fail:
	nds_g3d_pica_exit();
	return false;
}

void nds_g3d_pica_exit(void)
{
	if (gspHasGpuRight()) video_gpu_idle();
	if (vbo_buf) { linearFree(vbo_buf); vbo_buf = NULL; }
	for (unsigned i = 0; i < NDS_G3D_GPU_MAX_TEX; i++) {
		if (tex_cache[i].ready) { C3D_TexDelete(&tex_cache[i].tex); tex_cache[i].ready = false; }
	}
	if (rt_target) { C3D_RenderTargetDelete(rt_target); rt_target = NULL; }
	if (rt_color_tex.data) { C3D_TexDelete(&rt_color_tex); memset(&rt_color_tex, 0, sizeof(rt_color_tex)); }
	if (vsh_dvlb) { shaderProgramFree(&vsh_prog); DVLB_Free(vsh_dvlb); vsh_dvlb = NULL; }
	g3d_pica_ready = false;
}

C3D_Tex *nds_g3d_pica_color_tex(void)
{
	return g3d_pica_ready ? &rt_color_tex : NULL;
}

bool nds_g3d_pica_render(const nds_g3d_gpu *p)
{
	if (!p || !p->eligible) return false;
	if (!g3d_pica_ready && !nds_g3d_pica_init()) return false;
	if (!gspHasGpuRight()) return false;

	/* Sync any referenced dirty-cached NDS textures before starting the PICA200 pass. */
	for (unsigned bi = 0; bi < p->batch_count; bi++) {
		int16_t ts = p->batches[bi].tex_slot;
		if (ts >= 0 && !sync_tex_slot((unsigned)ts, &p->tex[ts])) return false;
	}

	/* Build perspective-correct clip-space vertex buffer in Linear RAM for PICA200 DMA. */
	for (unsigned bi = 0; bi < p->batch_count; bi++) {
		const nds_g3d_hw_batch *b = &p->batches[bi];
		float inv_tw = (b->tex_slot >= 0) ? (1.0f / (float)p->tex[b->tex_slot].w) : 0.0f;
		float inv_th = (b->tex_slot >= 0) ? (1.0f / (float)p->tex[b->tex_slot].h) : 0.0f;
		for (uint32_t k = 0; k < b->vtx_count; k++) {
			uint32_t idx = b->vtx_start + k;
			const nds_g3d_hw_vtx *sv = &p->verts[idx];
			float w = (sv->inv_w > 1e-12f) ? (1.0f / sv->inv_w) : 1.0f;
			float ndc_x = (sv->sx / 128.0f) - 1.0f;
			float ndc_y = 1.0f - (sv->sy / 128.0f); /* 256x256 texture RT: unrotated, top 192 rows */
			float ndc_z = -((float)sv->z / 16777215.0f); /* PICA200 DepthMap(-1, 0): NDC Z in [-1, 0] */
			vbo_buf[idx].x = ndc_x * w;
			vbo_buf[idx].y = ndc_y * w;
			vbo_buf[idx].z = ndc_z * w;
			vbo_buf[idx].w = w;
			vbo_buf[idx].u = sv->u * inv_tw;
			vbo_buf[idx].v = 1.0f - (sv->v * inv_th);
			vbo_buf[idx].r = exp5_to_8(sv->r);
			vbo_buf[idx].g = exp5_to_8(sv->g);
			vbo_buf[idx].b = exp5_to_8(sv->b);
			vbo_buf[idx].a = exp5_to_8(sv->a);
		}
	}
	if (p->vtx_count > 0u)
		GSPGPU_FlushDataCache(vbo_buf, p->vtx_count * sizeof(pica_3d_vtx));

	uint32_t clr_c = ((uint32_t)exp5_to_8(p->clear_color & 31u) << 24)
	               | ((uint32_t)exp5_to_8((p->clear_color >> 5) & 31u) << 16)
	               | ((uint32_t)exp5_to_8((p->clear_color >> 10) & 31u) << 8)
	               | (uint32_t)exp5_to_8((p->clear_color >> 16) & 31u);
	uint32_t d15 = p->clear_depth & 0x7FFFu;
	uint32_t clr_z = (d15 << 9) | ((d15 == 0x7FFFu) ? 0x1FFu : 0u);
	C3D_RenderTargetClear(rt_target, C3D_CLEAR_ALL, clr_c, clr_z);
	C3D_FrameDrawOn(rt_target);
	C3D_SetViewport(0, 0, 256, 256);
	C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
	C3D_DepthMap(true, -1.0f, 0.0f);
	C3D_BindProgram(&vsh_prog);
	C3D_SetAttrInfo(&vsh_attr);
	C3D_BufInfo *bi_info = C3D_GetBufInfo();
	BufInfo_Init(bi_info);
	BufInfo_Add(bi_info, vbo_buf, sizeof(pica_3d_vtx), 3, 0x210);
	C3D_CullFace(GPU_CULL_NONE);

	bool atest = (p->disp3dcnt & (1u << 2)) != 0;
	bool ablend = (p->disp3dcnt & (1u << 3)) != 0;
	C3D_AlphaTest(true, GPU_GREATER, atest ? exp5_to_8(p->alpha_test_ref) : 0);

	for (unsigned i = 1; i < 6; i++) C3D_TexEnvInit(C3D_GetTexEnv(i));

	for (unsigned bi = 0; bi < p->batch_count; bi++) {
		const nds_g3d_hw_batch *b = &p->batches[bi];
		bool transl = (b->flags & 1u) != 0;
		bool eq_z = (b->flags & 2u) != 0;
		bool wr_z = !transl || ((b->flags & 4u) != 0);
		C3D_DepthTest(true, eq_z ? GPU_EQUAL : GPU_LESS,
		              wr_z ? GPU_WRITE_ALL : GPU_WRITE_COLOR);
		if (transl && ablend)
			C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA,
			               GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
		else
			C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);

		C3D_TexEnv *env = C3D_GetTexEnv(0);
		C3D_TexEnvInit(env);
		if (b->tex_slot >= 0) {
			C3D_Tex *tx = &tex_cache[b->tex_slot].tex;
			C3D_TexSetWrap(tx, pica_wrap((b->wrap_flags & 1u) != 0, (b->wrap_flags & 4u) != 0),
			               pica_wrap((b->wrap_flags & 2u) != 0, (b->wrap_flags & 8u) != 0));
			C3D_TexBind(0, tx);
			if (b->tex_mode == 1u) {
				C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_TEXTURE0);
				C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA);
				C3D_TexEnvFunc(env, C3D_RGB, GPU_INTERPOLATE);
				C3D_TexEnvSrc(env, C3D_Alpha, GPU_PRIMARY_COLOR, 0, 0);
				C3D_TexEnvFunc(env, C3D_Alpha, GPU_REPLACE);
			} else {
				C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
				C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
			}
		} else {
			C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
			C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
		}
		C3D_DrawArrays(GPU_TRIANGLES, (int)b->vtx_start, (int)b->vtx_count);
	}
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA,
	               GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
	C3D_AlphaTest(false, GPU_ALWAYS, 0);
	C2D_Prepare();
	return true;
}
#endif
