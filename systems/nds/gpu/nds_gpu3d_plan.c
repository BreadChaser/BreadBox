/* Clean-room Nintendo DS 3D GPU Batch Planner, Dirty Texture Cache, & Software-PICA Model.
 * GPL-2.0-or-later. Written from GBATEK "DS 3D Video" texture formats & polygon shading specs. */
#include <stdlib.h>
#include <string.h>
#include "nds_gpu3d_pica.h"

static inline float gp_abs(float x) { return x < 0.0f ? -x : x; }
static inline float gp_min(float a, float b) { return a < b ? a : b; }
static inline float gp_max(float a, float b) { return a > b ? a : b; }
static inline int gp_floor(float x) { int i = (int)x; return (float)i > x ? i - 1 : i; }
static inline int gp_ceil(float x)  { int i = (int)x; return (float)i < x ? i + 1 : i; }

static inline unsigned wrap_tc(int c, unsigned size, bool repeat, bool flip)
{
	if (!repeat) return (c < 0) ? 0u : ((unsigned)c >= size ? size - 1u : (unsigned)c);
	if (flip) {
		unsigned mask = (size << 1) - 1u;
		unsigned u = (unsigned)c & mask;
		return (u >= size) ? (mask - u) : u;
	}
	return (unsigned)c & (size - 1u);
}

static bool decode_texture_surface(const bb_nds *nds, uint32_t texparam, uint32_t pltt_reg,
                                   nds_g3d_tex_entry *e)
{
	unsigned w = 8u << ((texparam >> 20) & 7u);
	unsigned h = 8u << ((texparam >> 23) & 7u);
	size_t npx = (size_t)w * (size_t)h;

	if (!e->valid || e->w != w || e->h != h) {
		free(e->col555);
		free(e->alpha5);
		e->col555 = malloc(npx * sizeof(uint16_t));
		e->alpha5 = malloc(npx);
		if (!e->col555 || !e->alpha5) {
			free(e->col555); free(e->alpha5);
			e->col555 = NULL; e->alpha5 = NULL;
			e->valid = false;
			return false;
		}
		e->w = (uint16_t)w;
		e->h = (uint16_t)h;
	}

	/* Single shared GBATEK texel decoder from nds_gpu3d_rast.c (zero duplicate format code). */
	for (unsigned y = 0; y < h; y++) {
		for (unsigned x = 0; x < w; x++) {
			unsigned pi = y * w + x;
			nds_gpu3d_decode_texel(nds, texparam, pltt_reg, x, y, &e->col555[pi], &e->alpha5[pi]);
		}
	}
	return true;
}

static int16_t acquire_tex_slot(nds_g3d_gpu *p, const bb_nds *nds, uint32_t texparam,
                                uint32_t pltt_base, uint32_t tv, uint32_t pv)
{
	uint32_t key_tp = texparam & 0x3FF0FFFFu; /* addr, size, fmt, color0_trans (ignore wrap/texgen) */
	for (unsigned i = 0; i < NDS_G3D_GPU_MAX_TEX; i++) {
		nds_g3d_tex_entry *e = &p->tex[i];
		if (e->valid && e->key_texparam == key_tp && e->key_pltt == pltt_base
		    && e->vram_tex_ver == tv && e->vram_pal_ver == pv) {
			p->stats.tex_hits++;
			return (int16_t)i;
		}
	}
	unsigned slot = p->tex_lru;
	for (unsigned i = 0; i < NDS_G3D_GPU_MAX_TEX; i++) {
		if (!p->tex[i].valid) { slot = i; break; }
	}
	p->tex_lru = (slot + 1u) % NDS_G3D_GPU_MAX_TEX;
	nds_g3d_tex_entry *e = &p->tex[slot];
	if (!decode_texture_surface(nds, texparam, pltt_base, e)) return -2;
	e->valid = true;
	e->key_texparam = key_tp;
	e->key_pltt = pltt_base;
	e->vram_tex_ver = tv;
	e->vram_pal_ver = pv;
	e->gen++;
	p->stats.tex_rebuilds++;
	return (int16_t)slot;
}

nds_g3d_gpu *nds_g3d_gpu_create(void)
{
	return calloc(1, sizeof(nds_g3d_gpu));
}

void nds_g3d_gpu_reset(nds_g3d_gpu *p)
{
	if (!p) return;
	for (unsigned i = 0; i < NDS_G3D_GPU_MAX_TEX; i++) p->tex[i].valid = false;
	p->vtx_count = 0;
	p->batch_count = 0;
	p->eligible = false;
}

void nds_g3d_gpu_destroy(nds_g3d_gpu *p)
{
	if (!p) return;
	for (unsigned i = 0; i < NDS_G3D_GPU_MAX_TEX; i++) {
		free(p->tex[i].col555);
		free(p->tex[i].alpha5);
	}
	free(p);
}

static bool emit_poly_to_batches(nds_g3d_gpu *p, const bb_nds *nds, const nds_gpu3d *g,
                                 const nds_g3d_poly *po, uint32_t tv, uint32_t pv)
{
	if (po->vtx_count < 3u) return true;
	unsigned pmode = (po->attr >> 4) & 3u;
	if (pmode >= 2u) return false; /* Step 1 handles Modulate (0) & Decal (1); Toon/Shadow -> SW */

	bool tex_en = ((g->disp3dcnt & 1u) != 0u) && (((po->texparam >> 26) & 7u) != 0u);
	int16_t tslot = -1;
	if (tex_en) {
		tslot = acquire_tex_slot(p, nds, po->texparam, po->pltt_base, tv, pv);
		if (tslot < -1) return false;
	}
	uint8_t wrap = (uint8_t)((po->texparam >> 16) & 0xFu);
	uint8_t flags = (uint8_t)((po->flags & 1u)
	                          | ((po->attr & (1u << 14)) ? 2u : 0u)
	                          | ((po->attr & (1u << 11)) ? 4u : 0u));
	uint8_t pid = (uint8_t)((po->attr >> 24) & 63u);
	uint8_t poly_a = (uint8_t)((po->attr >> 16) & 31u);
	uint32_t n_tris = (uint32_t)(po->vtx_count - 2u);
	if (p->vtx_count + n_tris * 3u > NDS_G3D_GPU_MAX_VERTS) return false;

	/* Coalesce into previous batch if state matches identically. */
	nds_g3d_hw_batch *b = NULL;
	if (p->batch_count > 0u) {
		nds_g3d_hw_batch *prev = &p->batches[p->batch_count - 1u];
		if (prev->tex_slot == tslot && prev->tex_mode == (uint8_t)pmode
		    && prev->wrap_flags == wrap && prev->flags == flags && prev->poly_id == pid)
			b = prev;
	}
	if (!b) {
		if (p->batch_count >= NDS_G3D_GPU_MAX_BATCHES) return false;
		b = &p->batches[p->batch_count++];
		b->vtx_start = p->vtx_count;
		b->vtx_count = 0;
		b->tex_slot = tslot;
		b->tex_mode = (uint8_t)pmode;
		b->wrap_flags = wrap;
		b->flags = flags;
		b->poly_id = pid;
	}
	const nds_g3d_vtx *v0 = &g->verts[po->vtx_start];
	for (unsigned k = 1u; k + 1u < po->vtx_count; k++) {
		const nds_g3d_vtx *tri[3] = { v0, &g->verts[po->vtx_start + k], &g->verts[po->vtx_start + k + 1u] };
		for (unsigned j = 0; j < 3u; j++) {
			nds_g3d_hw_vtx *hv = &p->verts[p->vtx_count++];
			hv->sx = tri[j]->sx; hv->sy = tri[j]->sy; hv->inv_w = tri[j]->inv_w;
			hv->z = tri[j]->z; hv->u = tri[j]->s; hv->v = tri[j]->t;
			hv->r = tri[j]->r; hv->g = tri[j]->g; hv->b = tri[j]->b; hv->a = poly_a;
		}
		b->vtx_count += 3u;
		p->stats.tris++;
	}
	return true;
}

bool nds_g3d_gpu_prepare(nds_g3d_gpu *p, const bb_nds *nds, const nds_gpu3d *g)
{
	if (!p || !nds || !g) return false;
	p->stats.frames++;
	p->vtx_count = 0;
	p->batch_count = 0;
	p->disp3dcnt = g->disp3dcnt;
	p->alpha_test_ref = g->alpha_test_ref;
	p->clear_color = g->clear_color;
	p->clear_depth = g->clear_depth;
	p->manual_sort = g->manual_sort;
	p->eligible = false;

	/* Step 1 defers fog (bit 7), edge marking (bit 5), and clear bitmap (bit 14) to SW.
	 * (Bit 4 AA is accepted on the PICA200 fast path because libnds glInit() sets it by default.) */
	if (g->disp3dcnt & ((1u << 5) | (1u << 7) | (1u << 14))) {
		p->stats.sw_fallback_frames++;
		return false;
	}
	uint32_t tv = nds_vram_tex_ver(&nds->vram);
	uint32_t pv = nds_vram_texpal_ver(&nds->vram);

	uint16_t transl_idx[NDS_G3D_MAX_POLYS];
	unsigned transl_cnt = 0;
	for (unsigned pi = 0; pi < g->poly_count; pi++) {
		const nds_g3d_poly *po = &g->polys[pi];
		if (po->flags & 1u) {
			transl_idx[transl_cnt++] = (uint16_t)pi;
		} else if (!emit_poly_to_batches(p, nds, g, po, tv, pv)) {
			p->stats.sw_fallback_frames++;
			return false;
		}
	}
	if (!g->manual_sort && transl_cnt > 1u) {
		for (unsigned i = 1u; i < transl_cnt; i++) {
			uint16_t key = transl_idx[i];
			const nds_g3d_poly *pk = &g->polys[key];
			unsigned j = i;
			while (j > 0u) {
				const nds_g3d_poly *pj = &g->polys[transl_idx[j - 1u]];
				if (pj->y_min < pk->y_min || (pj->y_min == pk->y_min && pj->y_max <= pk->y_max))
					break;
				transl_idx[j] = transl_idx[j - 1u];
				j--;
			}
			transl_idx[j] = key;
		}
	}
	for (unsigned i = 0; i < transl_cnt; i++) {
		if (!emit_poly_to_batches(p, nds, g, &g->polys[transl_idx[i]], tv, pv)) {
			p->stats.sw_fallback_frames++;
			return false;
		}
	}
	p->eligible = true;
	p->stats.hw_frames++;
	p->stats.batches += p->batch_count;
	return true;
}

static inline float gp_edge(float ax, float ay, float bx, float by, float px, float py)
{
	return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
}

static void exec_batch_tri(const nds_g3d_gpu *p, const nds_g3d_hw_batch *b,
                           const nds_g3d_hw_vtx *v0, const nds_g3d_hw_vtx *v1, const nds_g3d_hw_vtx *v2,
                           uint16_t *color, uint8_t *alpha, int32_t *depth, uint8_t *poly_id)
{
	float area = gp_edge(v0->sx, v0->sy, v1->sx, v1->sy, v2->sx, v2->sy);
	if (gp_abs(area) < 1e-4f) return;
	if (area < 0.0f) { const nds_g3d_hw_vtx *t = v1; v1 = v2; v2 = t; area = -area; }
	float inv_area = 1.0f / area;
	int min_x = gp_floor(gp_min(v0->sx, gp_min(v1->sx, v2->sx)));
	int max_x = gp_ceil(gp_max(v0->sx, gp_max(v1->sx, v2->sx)));
	int min_y = gp_floor(gp_min(v0->sy, gp_min(v1->sy, v2->sy)));
	int max_y = gp_ceil(gp_max(v0->sy, gp_max(v1->sy, v2->sy)));
	if (min_x < 0) min_x = 0;
	if (max_x >= BB_NDS_SCREEN_W) max_x = BB_NDS_SCREEN_W - 1;
	if (min_y < 0) min_y = 0;
	if (max_y >= BB_NDS_SCREEN_H) max_y = BB_NDS_SCREEN_H - 1;

	const nds_g3d_tex_entry *te = (b->tex_slot >= 0) ? &p->tex[b->tex_slot] : NULL;
	bool rep_s = (b->wrap_flags & 1u) != 0, rep_t = (b->wrap_flags & 2u) != 0;
	bool flp_s = (b->wrap_flags & 4u) != 0, flp_t = (b->wrap_flags & 8u) != 0;
	bool eq_depth = (b->flags & 2u) != 0, upd_tz = (b->flags & 4u) != 0;
	bool atest = (p->disp3dcnt & (1u << 2)) != 0, ablend = (p->disp3dcnt & (1u << 3)) != 0;

	for (int y = min_y; y <= max_y; y++) {
		float py = (float)y + 0.5f;
		unsigned row = (unsigned)y * BB_NDS_SCREEN_W;
		for (int x = min_x; x <= max_x; x++) {
			float px = (float)x + 0.5f;
			float w0 = gp_edge(v1->sx, v1->sy, v2->sx, v2->sy, px, py);
			float w1 = gp_edge(v2->sx, v2->sy, v0->sx, v0->sy, px, py);
			float w2 = gp_edge(v0->sx, v0->sy, v1->sx, v1->sy, px, py);
			if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;

			float b0 = w0 * inv_area, b1 = w1 * inv_area, b2 = w2 * inv_area;
			int32_t z = (int32_t)(b0 * (float)v0->z + b1 * (float)v1->z + b2 * (float)v2->z);
			unsigned idx = row + (unsigned)x;
			if (eq_depth ? (z != depth[idx]) : (z >= depth[idx])) continue;

			float pw0 = b0 * v0->inv_w, pw1 = b1 * v1->inv_w, pw2 = b2 * v2->inv_w;
			float pw_sum = pw0 + pw1 + pw2;
			float inv_pw = (pw_sum > 1e-12f) ? (1.0f / pw_sum) : 0.0f;
			float k0 = pw0 * inv_pw, k1 = pw1 * inv_pw, k2 = pw2 * inv_pw;

			unsigned vr = (unsigned)(k0 * v0->r + k1 * v1->r + k2 * v2->r + 0.5f);
			unsigned vg = (unsigned)(k0 * v0->g + k1 * v1->g + k2 * v2->g + 0.5f);
			unsigned vb = (unsigned)(k0 * v0->b + k1 * v1->b + k2 * v2->b + 0.5f);
			if (vr > 31u) vr = 31u;
			if (vg > 31u) vg = 31u;
			if (vb > 31u) vb = 31u;

			uint16_t col = (uint16_t)(vr | (vg << 5) | (vb << 10));
			uint8_t a = v0->a;
			if (te && te->valid) {
				unsigned tx = wrap_tc(gp_floor(k0 * v0->u + k1 * v1->u + k2 * v2->u), te->w, rep_s, flp_s);
				unsigned ty = wrap_tc(gp_floor(k0 * v0->v + k1 * v1->v + k2 * v2->v), te->h, rep_t, flp_t);
				unsigned ti = ty * te->w + tx;
				nds_gpu3d_combine_tex(b->tex_mode, vr, vg, vb, v0->a, te->col555[ti], te->alpha5[ti], &col, &a);
			}
			if (a == 0u || (atest && a <= p->alpha_test_ref)) continue;
			if (a < 31u) {
				if ((poly_id[idx] & 0x80u) && (poly_id[idx] & 0x3Fu) == b->poly_id) continue;
				if (ablend && alpha[idx] > 0u) {
					color[idx] = nds_gpu3d_blend_rgb555(col, color[idx], a);
					if (a > alpha[idx]) alpha[idx] = a;
				} else {
					color[idx] = col;
					alpha[idx] = a;
				}
				poly_id[idx] = (uint8_t)(0x80u | b->poly_id);
				if (upd_tz) depth[idx] = z;
			} else {
				color[idx] = col;
				alpha[idx] = 31u;
				depth[idx] = z;
				poly_id[idx] = b->poly_id;
			}
		}
	}
}

void nds_g3d_gpu_exec_sw_model(const nds_g3d_gpu *p, uint16_t *out_color, uint8_t *out_alpha)
{
	if (!p || !out_color || !out_alpha) return;
	static int32_t depth[BB_NDS_SCREEN_W * BB_NDS_SCREEN_H];
	static uint8_t poly_id[BB_NDS_SCREEN_W * BB_NDS_SCREEN_H];

	uint16_t clr_c = (uint16_t)(p->clear_color & 0x7FFFu);
	uint8_t  clr_a = (uint8_t)((p->clear_color >> 16) & 31u);
	uint8_t  clr_id = (uint8_t)((p->clear_color >> 24) & 63u);
	uint8_t  init_pid = (clr_a > 0u && clr_a < 31u) ? (uint8_t)(0x80u | clr_id) : clr_id;
	uint32_t d15 = p->clear_depth & 0x7FFFu;
	int32_t  clr_z = (int32_t)((d15 << 9) | ((d15 == 0x7FFFu) ? 0x1FFu : 0u));

	for (unsigned i = 0; i < BB_NDS_SCREEN_W * BB_NDS_SCREEN_H; i++) {
		out_color[i] = clr_c;
		out_alpha[i] = clr_a;
		depth[i] = clr_z;
		poly_id[i] = init_pid;
	}
	for (unsigned bi = 0; bi < p->batch_count; bi++) {
		const nds_g3d_hw_batch *b = &p->batches[bi];
		for (uint32_t vi = 0; vi + 2u < b->vtx_count; vi += 3u)
			exec_batch_tri(p, b, &p->verts[b->vtx_start + vi],
			               &p->verts[b->vtx_start + vi + 1u],
			               &p->verts[b->vtx_start + vi + 2u],
			               out_color, out_alpha, depth, poly_id);
	}
}
