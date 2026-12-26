/* Clean-room Nintendo DS 3D Software Rasterizer (perspective Gouraud, all 7 NDS texture formats,
 * toon/highlight shading, shadow volumes, edge marking, anti-aliasing, fog, clear bitmap,
 * alpha test, and opaque + translucent two-pass depth/blend).
 * GPL-2.0-or-later. Written strictly from GBATEK "DS 3D Video" documentation. */
#include <string.h>
#include "nds_internal.h"
#include "nds_gpu3d.h"

#define PX_FOG_EN      1u
#define PX_SHADOW_MASK 2u

static inline float g3_abs(float x) { return x < 0.0f ? -x : x; }
static inline float g3_min(float a, float b) { return a < b ? a : b; }
static inline float g3_max(float a, float b) { return a > b ? a : b; }
static inline int g3_floor(float x) { int i = (int)x; return (float)i > x ? i - 1 : i; }
static inline int g3_ceil(float x)  { int i = (int)x; return (float)i < x ? i + 1 : i; }

static inline unsigned wrap_coord(int c, unsigned size, bool repeat, bool flip)
{
	if (!repeat) {
		if (c < 0) return 0u;
		if ((unsigned)c >= size) return size - 1u;
		return (unsigned)c;
	}
	unsigned mask = size - 1u;
	if (flip && (((unsigned)c & size) != 0u))
		return mask - ((unsigned)c & mask);
	return (unsigned)c & mask;
}

static uint16_t blend_rgb555_w(uint16_t c0, uint16_t c1, unsigned w0, unsigned w1, unsigned sh)
{
	unsigned r = ((c0 & 31u) * w0 + (c1 & 31u) * w1) >> sh;
	unsigned g = (((c0 >> 5) & 31u) * w0 + ((c1 >> 5) & 31u) * w1) >> sh;
	unsigned b = (((c0 >> 10) & 31u) * w0 + ((c1 >> 10) & 31u) * w1) >> sh;
	return (uint16_t)(r | (g << 5) | (b << 10));
}

static void sample_tex_4x4(const nds_vram *v, uint32_t tex_base, uint32_t pltt_base,
                           unsigned w, unsigned tx, unsigned ty, uint16_t *out_col, uint8_t *out_a)
{
	unsigned bx = tx >> 2, by = ty >> 2;
	uint32_t blk_addr = tex_base + (by * (w >> 2) + bx) * 4u;
	uint32_t texel_word = (uint32_t)nds_vram_tex_read16(v, blk_addr)
	                    | ((uint32_t)nds_vram_tex_read16(v, blk_addr + 2u) << 16);
	unsigned code = (texel_word >> (((ty & 3u) * 4u + (tx & 3u)) * 2u)) & 3u;
	uint32_t slot1_off = 0x20000u + ((blk_addr & 0x1FFFFu) >> 1) + ((blk_addr >= 0x40000u) ? 0x10000u : 0u);
	uint16_t pinfo = nds_vram_tex_read16(v, slot1_off);
	uint32_t paddr = pltt_base + ((uint32_t)(pinfo & 0x3FFFu) << 2);
	unsigned mode = (pinfo >> 14) & 3u;

	if (code == 0u) { *out_col = nds_vram_texpal_read16(v, paddr) & 0x7FFFu; *out_a = 31u; return; }
	if (code == 1u) { *out_col = nds_vram_texpal_read16(v, paddr + 2u) & 0x7FFFu; *out_a = 31u; return; }
	if (code == 2u) {
		if (mode == 0u || mode == 2u) {
			*out_col = nds_vram_texpal_read16(v, paddr + 4u) & 0x7FFFu; *out_a = 31u; return;
		}
		uint16_t c0 = nds_vram_texpal_read16(v, paddr) & 0x7FFFu;
		uint16_t c1 = nds_vram_texpal_read16(v, paddr + 2u) & 0x7FFFu;
		*out_col = (mode == 1u) ? blend_rgb555_w(c0, c1, 1u, 1u, 1u) : blend_rgb555_w(c0, c1, 5u, 3u, 3u);
		*out_a = 31u;
		return;
	}
	if (mode == 0u || mode == 1u) { *out_col = 0; *out_a = 0; return; }
	if (mode == 2u) { *out_col = nds_vram_texpal_read16(v, paddr + 6u) & 0x7FFFu; *out_a = 31u; return; }
	uint16_t c0 = nds_vram_texpal_read16(v, paddr) & 0x7FFFu;
	uint16_t c1 = nds_vram_texpal_read16(v, paddr + 2u) & 0x7FFFu;
	*out_col = blend_rgb555_w(c0, c1, 3u, 5u, 3u);
	*out_a = 31u;
}

static void decode_texel_vram(const nds_vram *v, uint32_t texparam, uint32_t pltt_reg,
                              unsigned tx, unsigned ty, uint16_t *out_col, uint8_t *out_a)
{
	unsigned fmt = (texparam >> 26) & 7u;
	unsigned w = 8u << ((texparam >> 20) & 7u);
	uint32_t tex_base = (texparam & 0xFFFFu) << 3;
	uint32_t pltt_base = (pltt_reg & 0x1FFFu) << ((fmt == 2u) ? 3u : 4u);
	bool c0_trans = (texparam & (1u << 29)) != 0;
	unsigned px = ty * w + tx;

	switch (fmt) {
	case 1u: { /* A3I5: 3-bit alpha (bits 5..7 -> 0..31), 5-bit palette index */
		uint8_t b = nds_vram_tex_read8(v, tex_base + px);
		unsigned a3 = b >> 5;
		*out_col = nds_vram_texpal_read16(v, pltt_base + (uint32_t)(b & 31u) * 2u) & 0x7FFFu;
		*out_a = (uint8_t)((a3 * 4u) + (a3 >> 1));
		return;
	}
	case 2u: { /* 4-color (2bpp) */
		uint8_t b = nds_vram_tex_read8(v, tex_base + (px >> 2));
		unsigned idx = (b >> ((px & 3u) * 2u)) & 3u;
		if (idx == 0u && c0_trans) { *out_col = 0; *out_a = 0; return; }
		*out_col = nds_vram_texpal_read16(v, pltt_base + idx * 2u) & 0x7FFFu;
		*out_a = 31u;
		return;
	}
	case 3u: { /* 16-color (4bpp) */
		uint8_t b = nds_vram_tex_read8(v, tex_base + (px >> 1));
		unsigned idx = (px & 1u) ? (b >> 4) : (b & 15u);
		if (idx == 0u && c0_trans) { *out_col = 0; *out_a = 0; return; }
		*out_col = nds_vram_texpal_read16(v, pltt_base + idx * 2u) & 0x7FFFu;
		*out_a = 31u;
		return;
	}
	case 4u: { /* 256-color (8bpp) */
		uint8_t idx = nds_vram_tex_read8(v, tex_base + px);
		if (idx == 0u && c0_trans) { *out_col = 0; *out_a = 0; return; }
		*out_col = nds_vram_texpal_read16(v, pltt_base + (uint32_t)idx * 2u) & 0x7FFFu;
		*out_a = 31u;
		return;
	}
	case 5u: /* 4x4 texel compressed */
		sample_tex_4x4(v, tex_base, pltt_base, w, tx, ty, out_col, out_a);
		return;
	case 6u: { /* A5I3: 5-bit alpha (bits 3..7), 3-bit palette index */
		uint8_t b = nds_vram_tex_read8(v, tex_base + px);
		*out_col = nds_vram_texpal_read16(v, pltt_base + (uint32_t)(b & 7u) * 2u) & 0x7FFFu;
		*out_a = (uint8_t)(b >> 3);
		return;
	}
	case 7u: { /* Direct 16-bit BGR555 + A1 */
		uint16_t c = nds_vram_tex_read16(v, tex_base + px * 2u);
		*out_col = c & 0x7FFFu;
		*out_a = (c & 0x8000u) ? 31u : 0u;
		return;
	}
	default:
		*out_col = 0x7FFFu; *out_a = 31u;
		return;
	}
}

void nds_gpu3d_decode_texel(const bb_nds *nds, uint32_t texparam, uint32_t pltt_reg,
                            unsigned tx, unsigned ty, uint16_t *out_col, uint8_t *out_a)
{
	decode_texel_vram(&nds->vram, texparam, pltt_reg, tx, ty, out_col, out_a);
}

static void sample_texture(const nds_vram *v, uint32_t texparam, uint32_t pltt_reg,
                           float s, float t, uint16_t *out_col, uint8_t *out_a)
{
	unsigned w = 8u << ((texparam >> 20) & 7u);
	unsigned h = 8u << ((texparam >> 23) & 7u);
	unsigned tx = wrap_coord(g3_floor(s), w, (texparam & (1u << 16)) != 0, (texparam & (1u << 18)) != 0);
	unsigned ty = wrap_coord(g3_floor(t), h, (texparam & (1u << 17)) != 0, (texparam & (1u << 19)) != 0);
	decode_texel_vram(v, texparam, pltt_reg, tx, ty, out_col, out_a);
}

static inline float edge_fn(float ax, float ay, float bx, float by, float px, float py)
{
	return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
}

void nds_gpu3d_combine_tex(unsigned mode, unsigned vr, unsigned vg, unsigned vb, unsigned poly_a,
                           uint16_t tex_col, unsigned tex_a, uint16_t *out_col, uint8_t *out_a)
{
	unsigned tr = tex_col & 31u, tg = (tex_col >> 5) & 31u, tb = (tex_col >> 10) & 31u;
	unsigned r = vr, gr = vg, b = vb, a = poly_a;
	if (mode == 1u) { /* Decal */
		if (tex_a == 0u) { r = vr; gr = vg; b = vb; }
		else if (tex_a == 31u) { r = tr; gr = tg; b = tb; }
		else {
			r  = (tr * tex_a + vr * (31u - tex_a)) >> 5;
			gr = (tg * tex_a + vg * (31u - tex_a)) >> 5;
			b  = (tb * tex_a + vb * (31u - tex_a)) >> 5;
		}
		a = poly_a;
	} else { /* Modulate (mode 0) */
		r  = ((tr + 1u) * (vr + 1u) - 1u) >> 5;
		gr = ((tg + 1u) * (vg + 1u) - 1u) >> 5;
		b  = ((tb + 1u) * (vb + 1u) - 1u) >> 5;
		a  = ((tex_a + 1u) * (poly_a + 1u) - 1u) >> 5;
	}
	*out_col = (uint16_t)(r | (gr << 5) | (b << 10));
	*out_a = (uint8_t)a;
}

uint16_t nds_gpu3d_blend_rgb555(uint16_t src, uint16_t dst, unsigned a)
{
	unsigned r  = ((src & 31u) * (a + 1u) + (dst & 31u) * (31u - a)) >> 5;
	unsigned gr = (((src >> 5) & 31u) * (a + 1u) + ((dst >> 5) & 31u) * (31u - a)) >> 5;
	unsigned b  = (((src >> 10) & 31u) * (a + 1u) + ((dst >> 10) & 31u) * (31u - a)) >> 5;
	return (uint16_t)(r | (gr << 5) | (b << 10));
}

static void shade_pixel(const nds_gpu3d *g, const nds_vram *vram, const nds_g3d_poly *po,
                        unsigned vr, unsigned vg, unsigned vb, float s, float t,
                        uint16_t *out_col, uint8_t *out_a)
{
	unsigned poly_a = (po->attr >> 16) & 31u;
	unsigned pmode = (po->attr >> 4) & 3u;
	bool tex_en = (g->disp3dcnt & 1u) != 0 && (((po->texparam >> 26) & 7u) != 0u);
	uint16_t tc = 0x7FFFu;
	uint8_t ta8 = 31u;
	if (tex_en)
		sample_texture(vram, po->texparam, po->pltt_base, s, t, &tc, &ta8);
	if (pmode == 2u) { /* Toon / Highlight */
		unsigned tr = tc & 31u, tg = (tc >> 5) & 31u, tb = (tc >> 10) & 31u, ta = ta8;
		uint16_t toon = g->toon_table[vr & 31u];
		unsigned tnr = toon & 31u, tng = (toon >> 5) & 31u, tnb = (toon >> 10) & 31u;
		unsigned r, gr, b, a;
		if (g->disp3dcnt & (1u << 1)) {
			r = tex_en ? ((tr + 1u) * (vr + 1u) - 1u) >> 5 : vr;
			gr = tex_en ? ((tg + 1u) * (vg + 1u) - 1u) >> 5 : vg;
			b = tex_en ? ((tb + 1u) * (vb + 1u) - 1u) >> 5 : vb;
			r = (r + tnr > 31u) ? 31u : (r + tnr);
			gr = (gr + tng > 31u) ? 31u : (gr + tng);
			b = (b + tnb > 31u) ? 31u : (b + tnb);
		} else {
			r = tex_en ? (((tr + 1u) * (tnr + 1u) - 1u) >> 5) : tnr;
			gr = tex_en ? (((tg + 1u) * (tng + 1u) - 1u) >> 5) : tng;
			b = tex_en ? (((tb + 1u) * (tnb + 1u) - 1u) >> 5) : tnb;
		}
		a = tex_en ? (((ta + 1u) * (poly_a + 1u) - 1u) >> 5) : poly_a;
		*out_col = (uint16_t)(r | (gr << 5) | (b << 10));
		*out_a = (uint8_t)a;
		return;
	}
	if (tex_en) {
		nds_gpu3d_combine_tex(pmode, vr, vg, vb, poly_a, tc, ta8, out_col, out_a);
		return;
	}
	*out_col = (uint16_t)(vr | (vg << 5) | (vb << 10));
	*out_a = (uint8_t)poly_a;
}

static inline uint8_t aa_edge_cov(float w0, float w1, float w2,
                                  float l0, float l1, float l2, uint8_t outer_mask)
{
	float d = 2.0f;
	if ((outer_mask & 1u) && l0 > 1e-4f) { float t = w0 / l0; if (t < d) d = t; }
	if ((outer_mask & 2u) && l1 > 1e-4f) { float t = w1 / l1; if (t < d) d = t; }
	if ((outer_mask & 4u) && l2 > 1e-4f) { float t = w2 / l2; if (t < d) d = t; }
	if (d >= 1.0f) return 31u;
	int c = (int)(d * 31.0f + 0.5f);
	if (c < 1) c = 1;
	if (c > 31) c = 31;
	return (uint8_t)c;
}

static void raster_tri(nds_gpu3d *g, const nds_vram *vram, const nds_g3d_poly *po,
                       const nds_g3d_vtx *v0, const nds_g3d_vtx *v1, const nds_g3d_vtx *v2,
                       uint8_t outer_mask)
{
	float area = edge_fn(v0->sx, v0->sy, v1->sx, v1->sy, v2->sx, v2->sy);
	if (g3_abs(area) < 1e-4f) return;
	if (area < 0.0f) {
		const nds_g3d_vtx *tmp = v1; v1 = v2; v2 = tmp; area = -area;
		outer_mask = (uint8_t)((outer_mask & 1u) | ((outer_mask & 2u) << 1) | ((outer_mask & 4u) >> 1));
	}
	float inv_area = 1.0f / area;

	int min_x = g3_floor(g3_min(v0->sx, g3_min(v1->sx, v2->sx)));
	int max_x = g3_ceil(g3_max(v0->sx, g3_max(v1->sx, v2->sx)));
	int min_y = g3_floor(g3_min(v0->sy, g3_min(v1->sy, v2->sy)));
	int max_y = g3_ceil(g3_max(v0->sy, g3_max(v1->sy, v2->sy)));
	if (min_x < 0) min_x = 0;
	if (max_x >= BB_NDS_SCREEN_W) max_x = BB_NDS_SCREEN_W - 1;
	if (min_y < 0) min_y = 0;
	if (max_y >= BB_NDS_SCREEN_H) max_y = BB_NDS_SCREEN_H - 1;

	unsigned pmode = (po->attr >> 4) & 3u;
	uint8_t pid = (uint8_t)((po->attr >> 24) & 63u);
	bool is_shadow_mask = (pmode == 3u && pid == 0u);
	bool is_shadow_poly = (pmode == 3u && pid != 0u);
	bool eq_depth = (po->attr & (1u << 14)) != 0;
	bool upd_transl_z = (po->attr & (1u << 11)) != 0;
	bool poly_fog = (po->attr & (1u << 15)) != 0;
	bool alpha_test = (g->disp3dcnt & (1u << 2)) != 0;
	bool alpha_blend = (g->disp3dcnt & (1u << 3)) != 0;
	bool aa_en = ((g->disp3dcnt & (1u << 4)) != 0) && !(po->flags & 1u);
	float l0 = aa_en ? g3_max(g3_abs(v2->sx - v1->sx), g3_abs(v2->sy - v1->sy)) : 0.0f;
	float l1 = aa_en ? g3_max(g3_abs(v0->sx - v2->sx), g3_abs(v0->sy - v2->sy)) : 0.0f;
	float l2 = aa_en ? g3_max(g3_abs(v1->sx - v0->sx), g3_abs(v1->sy - v0->sy)) : 0.0f;

	for (int y = min_y; y <= max_y; y++) {
		float py = (float)y + 0.5f;
		unsigned row = (unsigned)y * BB_NDS_SCREEN_W;
		for (int x = min_x; x <= max_x; x++) {
			float px = (float)x + 0.5f;
			float w0 = edge_fn(v1->sx, v1->sy, v2->sx, v2->sy, px, py);
			float w1 = edge_fn(v2->sx, v2->sy, v0->sx, v0->sy, px, py);
			float w2 = edge_fn(v0->sx, v0->sy, v1->sx, v1->sy, px, py);
			if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;

			float b0 = w0 * inv_area, b1 = w1 * inv_area, b2 = w2 * inv_area;
			int32_t z = (int32_t)(b0 * (float)v0->z + b1 * (float)v1->z + b2 * (float)v2->z);
			unsigned idx = row + (unsigned)x;
			bool z_pass = eq_depth ? (z == g->depth[idx]) : (z < g->depth[idx]);

			/* Closed-volume equivalent rewrite of GBATEK #ds3dshadowpolygons (ID 0 sets stencil
			 * on depth fail; ID != 0 clears stencil and draws where set, depth passes, and ID differs;
			 * note: open shapes with clipped rear face differ from GBATEK's inverted-stencil wording). */
			if (is_shadow_mask) {
				if (!z_pass) g->px_flags[idx] |= PX_SHADOW_MASK;
				continue;
			}
			if (is_shadow_poly) {
				if (!(g->px_flags[idx] & PX_SHADOW_MASK)) continue;
				g->px_flags[idx] &= (uint8_t)~PX_SHADOW_MASK;
				if (!z_pass || (g->poly_id[idx] & 0x3Fu) == pid) continue;
			} else if (!z_pass) {
				continue;
			}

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
			float ts = k0 * v0->s + k1 * v1->s + k2 * v2->s;
			float tt = k0 * v0->t + k1 * v1->t + k2 * v2->t;

			uint16_t col;
			uint8_t a;
			shade_pixel(g, vram, po, vr, vg, vb, ts, tt, &col, &a);
			if (a == 0u || (alpha_test && a <= g->alpha_test_ref)) continue;

			if (a < 31u) {
				if (!is_shadow_poly && (g->poly_id[idx] & 0x80u) && (g->poly_id[idx] & 0x3Fu) == pid) continue;
				if (alpha_blend && g->alpha[idx] > 0u) {
					g->color[idx] = nds_gpu3d_blend_rgb555(col, g->color[idx], a);
					if (a > g->alpha[idx]) g->alpha[idx] = a;
				} else {
					g->color[idx] = col;
					g->alpha[idx] = a;
				}
				g->poly_id[idx] = (uint8_t)(0x80u | pid);
				if (!poly_fog) g->px_flags[idx] &= (uint8_t)~PX_FOG_EN;
				if (upd_transl_z) g->depth[idx] = z;
			} else {
				if (aa_en) {
					g->aa_rear_col[idx] = g->color[idx];
					g->aa_rear_a[idx] = g->alpha[idx];
					g->aa_cov[idx] = aa_edge_cov(w0, w1, w2, l0, l1, l2, outer_mask);
				}
				g->color[idx] = col;
				g->alpha[idx] = 31u;
				g->depth[idx] = z;
				g->poly_id[idx] = pid;
				/* GBATEK #ds3dshadowpolygons: shadow polygons AND old fog flag with poly_fog. */
				if (is_shadow_poly) {
					if (!poly_fog) g->px_flags[idx] &= (uint8_t)~PX_FOG_EN;
				} else if (poly_fog) {
					g->px_flags[idx] |= PX_FOG_EN;
				} else {
					g->px_flags[idx] &= (uint8_t)~PX_FOG_EN;
				}
			}
		}
	}
}

static void draw_poly_fan(nds_gpu3d *g, const nds_vram *vram, const nds_g3d_poly *po)
{
	if (po->vtx_count < 3u) return;
	const nds_g3d_vtx *v0 = &g->verts[po->vtx_start];
	for (unsigned k = 1u; k + 1u < po->vtx_count; k++) {
		/* Bit0=edge(vk,vk+1) always outer; bit1=edge(vk+1,v0) outer on last tri; bit2=edge(v0,vk) outer on first. */
		uint8_t omask = (uint8_t)(1u | ((k + 2u == po->vtx_count) ? 2u : 0u) | ((k == 1u) ? 4u : 0u));
		raster_tri(g, vram, po, v0, &g->verts[po->vtx_start + k], &g->verts[po->vtx_start + k + 1u], omask);
	}
}

static inline int32_t clear_depth_to_z24(uint16_t d15)
{
	/* GBATEK #ds3drearplane: depth24 = d15 * 0x200 + ((d15 + 1) / 0x8000) * 0x1FF. */
	uint32_t v = d15 & 0x7FFFu;
	return (int32_t)((v << 9) | ((v == 0x7FFFu) ? 0x1FFu : 0u));
}

static void init_rear_plane(const bb_nds *nds, nds_gpu3d *g)
{
	uint8_t clr_id = (uint8_t)((g->clear_color >> 24) & 63u);
	if (g->disp3dcnt & (1u << 14)) {
		/* Clear Bitmap (GBATEK #ds3drearplane): Texture VRAM slot 2 (color+A1) & slot 3 (depth15+fog1). */
		unsigned ox = g->clrimage_offset & 0xFFu;
		unsigned oy = (g->clrimage_offset >> 8) & 0x7Fu;
		for (unsigned y = 0; y < BB_NDS_SCREEN_H; y++) {
			unsigned sy = (y + oy) & 0xFFu;
			unsigned row = y * BB_NDS_SCREEN_W;
			for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) {
				unsigned sx = (x + ox) & 0xFFu;
				uint32_t off = (sy * 256u + sx) * 2u;
				uint16_t cw = nds_vram_tex_read16(&nds->vram, 0x40000u + off);
				uint16_t dw = nds_vram_tex_read16(&nds->vram, 0x60000u + off);
				unsigned i = row + x;
				g->color[i] = cw & 0x7FFFu;
				g->alpha[i] = (cw & 0x8000u) ? 31u : 0u;
				g->depth[i] = clear_depth_to_z24(dw);
				g->poly_id[i] = clr_id;
				g->px_flags[i] = (dw & 0x8000u) ? PX_FOG_EN : 0u;
				g->aa_cov[i] = 31u;
			}
		}
		return;
	}
	uint16_t clr_c = (uint16_t)(g->clear_color & 0x7FFFu);
	uint8_t  clr_a = (uint8_t)((g->clear_color >> 16) & 31u);
	uint8_t  init_pid = (clr_a > 0u && clr_a < 31u) ? (uint8_t)(0x80u | clr_id) : clr_id;
	uint8_t  init_fog = (g->clear_color & (1u << 15)) ? PX_FOG_EN : 0u;
	int32_t  clr_z = clear_depth_to_z24(g->clear_depth);

	for (unsigned i = 0; i < BB_NDS_SCREEN_W * BB_NDS_SCREEN_H; i++) {
		g->color[i] = clr_c;
		g->alpha[i] = clr_a;
		g->depth[i] = clr_z;
		g->poly_id[i] = init_pid;
		g->px_flags[i] = init_fog;
		g->aa_cov[i] = 31u;
	}
}

static void apply_edge_marking(nds_gpu3d *g)
{
	if (!(g->disp3dcnt & (1u << 5))) return;
	bool aa = (g->disp3dcnt & (1u << 4)) != 0;
	uint8_t clr_id = (uint8_t)((g->clear_color >> 24) & 63u);
	int32_t clr_z = clear_depth_to_z24(g->clear_depth);
	for (unsigned y = 0; y < BB_NDS_SCREEN_H; y++) {
		unsigned row = y * BB_NDS_SCREEN_W;
		for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) {
			unsigned i = row + x;
			uint8_t id = g->poly_id[i] & 0x3Fu;
			int32_t z = g->depth[i];
			/* GBATEK #ds3dedgemarking: screen borders compare against the rear-plane ID & depth. */
			uint8_t id_l = (x > 0u) ? (g->poly_id[i - 1u] & 0x3Fu) : clr_id;
			int32_t z_l  = (x > 0u) ? g->depth[i - 1u] : clr_z;
			uint8_t id_r = (x + 1u < BB_NDS_SCREEN_W) ? (g->poly_id[i + 1u] & 0x3Fu) : clr_id;
			int32_t z_r  = (x + 1u < BB_NDS_SCREEN_W) ? g->depth[i + 1u] : clr_z;
			uint8_t id_u = (y > 0u) ? (g->poly_id[i - BB_NDS_SCREEN_W] & 0x3Fu) : clr_id;
			int32_t z_u  = (y > 0u) ? g->depth[i - BB_NDS_SCREEN_W] : clr_z;
			uint8_t id_d = (y + 1u < BB_NDS_SCREEN_H) ? (g->poly_id[i + BB_NDS_SCREEN_W] & 0x3Fu) : clr_id;
			int32_t z_d  = (y + 1u < BB_NDS_SCREEN_H) ? g->depth[i + BB_NDS_SCREEN_W] : clr_z;
			bool edge = (id_l != id && z < z_l) || (id_r != id && z < z_r)
			         || (id_u != id && z < z_u) || (id_d != id && z < z_d);
			if (edge) {
				uint16_t ec = g->edge_color[(id >> 3) & 7u] & 0x7FFFu;
				g->color[i] = aa ? blend_rgb555_w(ec, g->color[i], 1u, 1u, 1u) : ec;
				g->aa_cov[i] = 31u; /* GBATEK: AA is skipped on edge-marked pixels */
			}
		}
	}
}

static bool is_silhouette_pixel(const nds_gpu3d *g, unsigned x, unsigned y, unsigned i)
{
	int32_t z_thr = g->depth[i] + 0x4000;
	if (x > 0u && (g->alpha[i - 1u] == 0u || g->depth[i - 1u] > z_thr)) return true;
	if (x + 1u < BB_NDS_SCREEN_W && (g->alpha[i + 1u] == 0u || g->depth[i + 1u] > z_thr)) return true;
	if (y > 0u && (g->alpha[i - BB_NDS_SCREEN_W] == 0u || g->depth[i - BB_NDS_SCREEN_W] > z_thr)) return true;
	if (y + 1u < BB_NDS_SCREEN_H && (g->alpha[i + BB_NDS_SCREEN_W] == 0u || g->depth[i + BB_NDS_SCREEN_W] > z_thr)) return true;
	return false;
}

static void apply_antialiasing(nds_gpu3d *g)
{
	if (!(g->disp3dcnt & (1u << 4))) return;
	for (unsigned y = 0; y < BB_NDS_SCREEN_H; y++) {
		unsigned row = y * BB_NDS_SCREEN_W;
		for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) {
			unsigned i = row + x;
			uint8_t cov = g->aa_cov[i];
			if (cov >= 31u || !is_silhouette_pixel(g, x, y, i)) continue;
			if (g->aa_rear_a[i] > 0u) {
				uint16_t fg = g->color[i], bg = g->aa_rear_col[i];
				unsigned r = ((fg & 31u) * (cov + 1u) + (bg & 31u) * (31u - cov)) >> 5;
				unsigned gr = (((fg >> 5) & 31u) * (cov + 1u) + ((bg >> 5) & 31u) * (31u - cov)) >> 5;
				unsigned b = (((fg >> 10) & 31u) * (cov + 1u) + ((bg >> 10) & 31u) * (31u - cov)) >> 5;
				g->color[i] = (uint16_t)(r | (gr << 5) | (b << 10));
			} else {
				g->alpha[i] = cov;
			}
		}
	}
}

static void apply_fog(nds_gpu3d *g)
{
	if (!(g->disp3dcnt & (1u << 7))) return;
	bool alpha_only = (g->disp3dcnt & (1u << 6)) != 0;
	unsigned shift = (g->disp3dcnt >> 8) & 0xFu;
	uint32_t off = g->fog_offset & 0x7FFFu;
	unsigned fr = g->fog_color & 31u, fg = (g->fog_color >> 5) & 31u;
	unsigned fb = (g->fog_color >> 10) & 31u, fa = (g->fog_color >> 16) & 31u;

	for (unsigned i = 0; i < BB_NDS_SCREEN_W * BB_NDS_SCREEN_H; i++) {
		if (!(g->px_flags[i] & PX_FOG_EN)) continue;
		uint32_t z15 = (uint32_t)(g->depth[i] >> 9) & 0x7FFFu;
		uint32_t dens;
		if (z15 <= off) {
			dens = g->fog_table[0] & 0x7Fu;
		} else {
			/* GBATEK #ds3dfog: boundary[n] = FOG_OFFSET + (0x400 >> shift) * (n + 1).
			 * Pixels closer than boundary[0] (pos <= 0x400) use fog_table[0] directly. */
			uint64_t pos = (uint64_t)(z15 - off) << shift;
			if (pos <= 0x400u) {
				dens = g->fog_table[0] & 0x7Fu;
			} else {
				uint64_t shifted = pos - 0x400u;
				uint64_t idx = shifted >> 10;
				if (idx >= 31u) {
					dens = g->fog_table[31] & 0x7Fu;
				} else {
					uint32_t frac = (uint32_t)(shifted & 0x3FFu);
					uint32_t t0 = g->fog_table[idx] & 0x7Fu;
					uint32_t t1 = g->fog_table[idx + 1u] & 0x7Fu;
					dens = (t0 * (1024u - frac) + t1 * frac) >> 10;
				}
			}
		}
		uint32_t w = (dens == 127u) ? 128u : dens;
		uint32_t inv_w = 128u - w;
		g->alpha[i] = (uint8_t)((fa * w + (uint32_t)g->alpha[i] * inv_w) >> 7);
		if (!alpha_only) {
			uint16_t c = g->color[i];
			unsigned r  = (fr * w + (c & 31u) * inv_w) >> 7;
			unsigned gr = (fg * w + ((c >> 5) & 31u) * inv_w) >> 7;
			unsigned b  = (fb * w + ((c >> 10) & 31u) * inv_w) >> 7;
			g->color[i] = (uint16_t)(r | (gr << 5) | (b << 10));
		}
	}
}

void nds_gpu3d_rasterize(bb_nds *nds, nds_gpu3d *g)
{
	init_rear_plane(nds, g);

	/* Pass 0: opaque polygons in submission order; collect translucent polygons for Pass 1. */
	uint16_t transl_idx[NDS_G3D_MAX_POLYS];
	unsigned transl_cnt = 0;
	for (unsigned pi = 0; pi < g->poly_count; pi++) {
		const nds_g3d_poly *po = &g->polys[pi];
		if (po->flags & 1u) {
			transl_idx[transl_cnt++] = (uint16_t)pi;
		} else {
			draw_poly_fan(g, &nds->vram, po);
		}
	}
	apply_edge_marking(g);
	apply_antialiasing(g);

	/* Pass 1: translucent polygons (GBATEK SWAP_BUFFERS bit 0: 0=auto Y-sort, 1=manual order). */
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
	for (unsigned i = 0; i < transl_cnt; i++)
		draw_poly_fan(g, &nds->vram, &g->polys[transl_idx[i]]);
	apply_fog(g);
}
