/* Clean-room Nintendo DS 3D Geometry Engine (matrix stacks, lighting, GXFIFO, clipping, culling).
 * GPL-2.0-or-later. Written strictly from GBATEK "DS 3D Video" documentation. */
#include <stdlib.h>
#include <string.h>
#include "nds_internal.h"
#include "nds_gpu3d.h"

/* ---- Fixed-point and matrix helpers ---------------------------------------- */
static inline int32_t sext10(uint32_t v) { return ((int32_t)(v << 22)) >> 22; }
static inline int32_t sext6(uint32_t v)  { return ((int32_t)(v << 26)) >> 26; }
static inline int32_t clamp31(int32_t v) { return v < 0 ? 0 : (v > 31 ? 31 : v); }

/* Defined two's-complement 64-bit arithmetic right shift via unsigned ops (zero UB). */
static inline int64_t ashr_u64_i64(uint64_t u, unsigned sh)
{
	uint64_t r = (u >> sh) | ((u & (1ULL << 63)) ? (~0ULL << (64u - sh)) : 0ULL);
	return (int64_t)r;
}

static void mtx_identity(nds_g3d_mtx *m)
{
	memset(m, 0, sizeof(*m));
	m->m[0] = m->m[5] = m->m[10] = m->m[15] = 4096;
}

static void mtx_mul(nds_g3d_mtx *dst, const nds_g3d_mtx *a, const nds_g3d_mtx *b)
{
	nds_g3d_mtx out;
	for (unsigned r = 0; r < 4u; r++) {
		for (unsigned c = 0; c < 4u; c++) {
			uint64_t sum = 0;
			for (unsigned k = 0; k < 4u; k++)
				sum += (uint64_t)((int64_t)a->m[r * 4u + k] * (int64_t)b->m[k * 4u + c]);
			out.m[r * 4u + c] = (int32_t)(uint32_t)(sum >> 12);
		}
	}
	*dst = out;
}

static void ensure_clip_mtx(nds_gpu3d *g)
{
	if (g->clip_dirty) {
		mtx_mul(&g->clip, &g->pos, &g->proj);
		g->clip_dirty = false;
	}
}

static void mtx_apply_load(nds_gpu3d *g, const nds_g3d_mtx *m)
{
	switch (g->mtx_mode) {
	case 0: g->proj = *m; g->clip_dirty = true; break;
	case 1: g->pos = *m; g->clip_dirty = true; break;
	case 2: g->pos = *m; g->vec = *m; g->clip_dirty = true; break;
	default: g->tex = *m; break;
	}
}

static void mtx_apply_mul(nds_gpu3d *g, const nds_g3d_mtx *p, bool scale_only)
{
	switch (g->mtx_mode) {
	case 0: mtx_mul(&g->proj, p, &g->proj); g->clip_dirty = true; break;
	case 1: mtx_mul(&g->pos, p, &g->pos); g->clip_dirty = true; break;
	case 2:
		mtx_mul(&g->pos, p, &g->pos);
		if (!scale_only) mtx_mul(&g->vec, p, &g->vec);
		g->clip_dirty = true;
		break;
	default: mtx_mul(&g->tex, p, &g->tex); break;
	}
}

/* ---- Lighting & normal/texcoord transform ---------------------------------- */
static void transform_vec10(const nds_g3d_mtx *m, int32_t x, int32_t y, int32_t z,
                            int32_t *ox, int32_t *oy, int32_t *oz)
{
	uint64_t sx = (uint64_t)((int64_t)x * m->m[0]) + (uint64_t)((int64_t)y * m->m[4]) + (uint64_t)((int64_t)z * m->m[8]);
	uint64_t sy = (uint64_t)((int64_t)x * m->m[1]) + (uint64_t)((int64_t)y * m->m[5]) + (uint64_t)((int64_t)z * m->m[9]);
	uint64_t sz = (uint64_t)((int64_t)x * m->m[2]) + (uint64_t)((int64_t)y * m->m[6]) + (uint64_t)((int64_t)z * m->m[10]);
	*ox = (int32_t)(uint32_t)(sx >> 12);
	*oy = (int32_t)(uint32_t)(sy >> 12);
	*oz = (int32_t)(uint32_t)(sz >> 12);
}

static void cmd_normal(nds_gpu3d *g, uint32_t p)
{
	int32_t nx = sext10(p), ny = sext10(p >> 10), nz = sext10(p >> 20);
	/* Texgen mode 2 (GBATEK: normal 1.0.9 * tex 20.12 -> shift by 21-4 = 17, 16-bit signed S/T). */
	if (((g->texparam >> 30) & 3u) == 2u) {
		uint64_t ss = (uint64_t)((int64_t)nx * g->tex.m[0])
		            + (uint64_t)((int64_t)ny * g->tex.m[4])
		            + (uint64_t)((int64_t)nz * g->tex.m[8]);
		uint64_t st = (uint64_t)((int64_t)nx * g->tex.m[1])
		            + (uint64_t)((int64_t)ny * g->tex.m[5])
		            + (uint64_t)((int64_t)nz * g->tex.m[9]);
		g->tex_s = (int16_t)((uint16_t)(ss >> 17) + (uint16_t)g->tex_s_raw);
		g->tex_t = (int16_t)((uint16_t)(st >> 17) + (uint16_t)g->tex_t_raw);
	}
	int32_t tx, ty, tz;
	transform_vec10(&g->vec, nx, ny, nz, &tx, &ty, &tz);

	int64_t cr = (int64_t)(g->emission & 31u);
	int64_t cg = (int64_t)((g->emission >> 5) & 31u);
	int64_t cb = (int64_t)((g->emission >> 10) & 31u);
	int64_t dr = g->diffuse & 31u, dg = (g->diffuse >> 5) & 31u, db = (g->diffuse >> 10) & 31u;
	int64_t ar = g->ambient & 31u, ag = (g->ambient >> 5) & 31u, ab = (g->ambient >> 10) & 31u;
	int64_t sr = g->specular & 31u, sg = (g->specular >> 5) & 31u, sb = (g->specular >> 10) & 31u;

	for (unsigned l = 0; l < 4u; l++) {
		if (!(g->poly_attr & (1u << l))) continue;
		int64_t lr = g->light_col[l] & 31u;
		int64_t lg = (g->light_col[l] >> 5) & 31u;
		int64_t lb = (g->light_col[l] >> 10) & 31u;

		uint64_t dd_raw = (uint64_t)((int64_t)tx * (int64_t)g->light_dir[l][0])
		                + (uint64_t)((int64_t)ty * (int64_t)g->light_dir[l][1])
		                + (uint64_t)((int64_t)tz * (int64_t)g->light_dir[l][2]);
		int64_t dot_d = -ashr_u64_i64(dd_raw, 9u);
		if (dot_d < 0) dot_d = 0;
		if (dot_d > 512) dot_d = 512;

		uint64_t ds_raw = (uint64_t)((int64_t)tx * (int64_t)g->light_half[l][0])
		                + (uint64_t)((int64_t)ty * (int64_t)g->light_half[l][1])
		                + (uint64_t)((int64_t)tz * (int64_t)g->light_half[l][2]);
		int64_t dot_s = -ashr_u64_i64(ds_raw, 9u);
		if (dot_s < 0) dot_s = 0;
		if (dot_s > 512) dot_s = 512;
		int64_t shin = (dot_s * dot_s) >> 9;
		if (g->use_shininess) {
			unsigned idx = (unsigned)(shin >> 2);
			if (idx > 127u) idx = 127u;
			shin = (int64_t)g->shininess[idx] << 1;
		}
		cr += (((sr * lr * shin) >> 14) + ((dr * lr * dot_d) >> 14) + ((ar * lr) >> 5));
		cg += (((sg * lg * shin) >> 14) + ((dg * lg * dot_d) >> 14) + ((ag * lg) >> 5));
		cb += (((sb * lb * shin) >> 14) + ((db * lb * dot_d) >> 14) + ((ab * lb) >> 5));
	}
	g->cur_r = (uint8_t)(cr < 0 ? 0 : (cr > 31 ? 31 : cr));
	g->cur_g = (uint8_t)(cg < 0 ? 0 : (cg > 31 ? 31 : cg));
	g->cur_b = (uint8_t)(cb < 0 ? 0 : (cb > 31 ? 31 : cb));
}

static void cmd_light_vec(nds_gpu3d *g, uint32_t p)
{
	unsigned idx = (p >> 30) & 3u;
	int32_t lx = sext10(p), ly = sext10(p >> 10), lz = sext10(p >> 20);
	int32_t tx, ty, tz;
	transform_vec10(&g->vec, lx, ly, lz, &tx, &ty, &tz);
	g->light_dir[idx][0] = (int16_t)tx;
	g->light_dir[idx][1] = (int16_t)ty;
	g->light_dir[idx][2] = (int16_t)tz;
	/* GBATEK half vector: (L + (0, 0, -1)) / 2 in 1.0.9 fixed-point */
	g->light_half[idx][0] = (int16_t)(tx >> 1);
	g->light_half[idx][1] = (int16_t)(ty >> 1);
	g->light_half[idx][2] = (int16_t)((tz - 512) >> 1);
}

/* ---- 6-plane Sutherland-Hodgman frustum clipping & polygon submission ------ */
static int64_t plane_dist(const nds_g3d_clip_vtx *v, unsigned plane)
{
	switch (plane) {
	case 0: return (int64_t)v->cw + (int64_t)v->cx; /* x >= -w */
	case 1: return (int64_t)v->cw - (int64_t)v->cx; /* x <= +w */
	case 2: return (int64_t)v->cw + (int64_t)v->cy; /* y >= -w */
	case 3: return (int64_t)v->cw - (int64_t)v->cy; /* y <= +w */
	case 4: return (int64_t)v->cw + (int64_t)v->cz; /* z >= -w */
	default: return (int64_t)v->cw - (int64_t)v->cz;/* z <= +w */
	}
}

static unsigned clip_against_plane(const nds_g3d_clip_vtx *in, unsigned n,
                                   nds_g3d_clip_vtx *out, unsigned plane)
{
	unsigned oc = 0;
	if (n == 0) return 0;
	const nds_g3d_clip_vtx *a = &in[n - 1u];
	int64_t da = plane_dist(a, plane);
	for (unsigned i = 0; i < n; i++) {
		const nds_g3d_clip_vtx *b = &in[i];
		int64_t db = plane_dist(b, plane);
		if ((da >= 0) != (db >= 0) && da != db) {
			double t = (double)da / (double)(da - db);
			nds_g3d_clip_vtx m;
			m.cx = (int32_t)((double)a->cx + t * (double)((int64_t)b->cx - a->cx));
			m.cy = (int32_t)((double)a->cy + t * (double)((int64_t)b->cy - a->cy));
			m.cz = (int32_t)((double)a->cz + t * (double)((int64_t)b->cz - a->cz));
			m.cw = (int32_t)((double)a->cw + t * (double)((int64_t)b->cw - a->cw));
			m.s  = (int32_t)((double)a->s  + t * (double)(b->s  - a->s));
			m.t  = (int32_t)((double)a->t  + t * (double)(b->t  - a->t));
			m.r  = (uint8_t)clamp31((int32_t)((double)a->r + t * (double)((int)b->r - a->r) + 0.5));
			m.g  = (uint8_t)clamp31((int32_t)((double)a->g + t * (double)((int)b->g - a->g) + 0.5));
			m.b  = (uint8_t)clamp31((int32_t)((double)a->b + t * (double)((int)b->b - a->b) + 0.5));
			m.pad = 0;
			if (oc < 12u) out[oc++] = m;
		}
		if (db >= 0 && oc < 12u) out[oc++] = *b;
		a = b;
		da = db;
	}
	return oc;
}

static void submit_polygon(nds_gpu3d *g, const nds_g3d_clip_vtx *src, unsigned n)
{
	/* Backface culling on unclipped first 3 vertices when all cw > 0 (or post-clip). */
	nds_g3d_clip_vtx buf_a[12], buf_b[12];
	for (unsigned i = 0; i < n; i++) buf_a[i] = src[i];
	unsigned cur_n = n;
	/* Fast accept check: if all vertices inside frustum with cw > 0, skip clipping! */
	bool need_clip = false;
	for (unsigned i = 0; i < cur_n; i++) {
		int32_t w = buf_a[i].cw;
		if (w <= 0 || buf_a[i].cx < -w || buf_a[i].cx > w
		    || buf_a[i].cy < -w || buf_a[i].cy > w
		    || buf_a[i].cz < -w || buf_a[i].cz > w) {
			need_clip = true;
			break;
		}
	}
	if (need_clip) {
		for (unsigned pl = 0; pl < 6u && cur_n >= 3u; pl++) {
			cur_n = clip_against_plane(buf_a, cur_n, buf_b, pl);
			for (unsigned i = 0; i < cur_n; i++) buf_a[i] = buf_b[i];
		}
	}
	if (cur_n < 3u) return;

	float vpw = (float)((int)g->vp_x2 - (int)g->vp_x1 + 1);
	float vph = (float)((int)g->vp_y2 - (int)g->vp_y1 + 1);
	nds_g3d_vtx proj[12];
	for (unsigned i = 0; i < cur_n; i++) {
		double w = (double)buf_a[i].cw;
		if (w < 1.0) w = 1.0;
		double inv_w = 1.0 / w;
		proj[i].sx = (float)g->vp_x1 + (float)(((double)buf_a[i].cx * inv_w + 1.0) * 0.5 * vpw);
		float ndc_y = (float)g->vp_y1 + (float)(((double)buf_a[i].cy * inv_w + 1.0) * 0.5 * vph);
		proj[i].sy = 192.0f - ndc_y;
		proj[i].inv_w = (float)inv_w;
		double zn = ((double)buf_a[i].cz * inv_w + 1.0) * 0.5;
		if (zn < 0.0) zn = 0.0;
		if (zn > 1.0) zn = 1.0;
		/* GBATEK DS 3D Depth Buffering: Z-buffer range is 0x000000..0xFFFE00 (0x7FFF << 9),
		 * strictly below CLEAR_DEPTH=0x7FFF (0xFFFFFF) so polygons at z=+w pass '<' test. */
		proj[i].z = g->w_buffering ? (int32_t)(buf_a[i].cw < 0 ? 0 : (buf_a[i].cw > 0xFFFFFF ? 0xFFFFFF : buf_a[i].cw))
		                           : (int32_t)(zn * (double)0xFFFE00u);
		proj[i].s = (float)buf_a[i].s * (1.0f / 16.0f);
		proj[i].t = (float)buf_a[i].t * (1.0f / 16.0f);
		proj[i].r = buf_a[i].r;
		proj[i].g = buf_a[i].g;
		proj[i].b = buf_a[i].b;
		proj[i].pad = 0;
	}

	/* Signed screen-space area (in screen coords +X right, +Y down: cross < 0 is front-facing). */
	double area = 0.0;
	for (unsigned i = 1; i + 1u < cur_n; i++) {
		double ax = proj[i].sx - proj[0].sx, ay = proj[i].sy - proj[0].sy;
		double bx = proj[i + 1u].sx - proj[0].sx, by = proj[i + 1u].sy - proj[0].sy;
		area += ax * by - ay * bx;
	}
	bool front = (area <= 0.0);
	bool show_back = (g->poly_attr & (1u << 6)) != 0;
	bool show_front = (g->poly_attr & (1u << 7)) != 0;
	if (area < 0.0 && !show_front) return;
	if (area > 0.0 && !show_back) return;
	if (area == 0.0 && !show_front && !show_back) return;

	if (g->poly_count >= NDS_G3D_MAX_POLYS || (uint32_t)g->vtx_count + cur_n > NDS_G3D_MAX_VERTS) {
		g->ram_overflow = true;
		return;
	}
	nds_g3d_poly *po = &g->polys[g->poly_count++];
	po->vtx_start = g->vtx_count;
	po->vtx_count = (uint8_t)cur_n;
	unsigned alpha = (g->poly_attr >> 16) & 31u;
	unsigned fmt = (g->texparam >> 26) & 7u;
	bool transl = (alpha > 0u && alpha < 31u) || fmt == 1u || fmt == 6u;
	po->flags = (uint8_t)((transl ? 1u : 0u) | (front ? 2u : 0u));
	int ymin = BB_NDS_SCREEN_H - 1, ymax = 0;
	for (unsigned i = 0; i < cur_n; i++) {
		int syi = (int)proj[i].sy;
		if (syi < 0) syi = 0;
		if (syi >= BB_NDS_SCREEN_H) syi = BB_NDS_SCREEN_H - 1;
		if (syi < ymin) ymin = syi;
		if (syi > ymax) ymax = syi;
	}
	po->y_min = (uint8_t)ymin;
	po->y_max = (uint8_t)ymax;
	po->pad0 = 0;
	po->attr = g->poly_attr;
	po->texparam = g->texparam;
	po->pltt_base = g->pltt_base;
	for (unsigned i = 0; i < cur_n; i++)
		g->verts[g->vtx_count++] = proj[i];
}

static void emit_vertex(nds_gpu3d *g)
{
	ensure_clip_mtx(g);
	int32_t x = g->vtx_x, y = g->vtx_y, z = g->vtx_z;
	/* Texgen mode 3 (GBATEK: vertex 1.3.12 * tex 20.12 -> shift by 24-4 = 20, 16-bit signed S/T). */
	if (((g->texparam >> 30) & 3u) == 3u) {
		uint64_t ss = (uint64_t)((int64_t)x * g->tex.m[0])
		            + (uint64_t)((int64_t)y * g->tex.m[4])
		            + (uint64_t)((int64_t)z * g->tex.m[8]);
		uint64_t st = (uint64_t)((int64_t)x * g->tex.m[1])
		            + (uint64_t)((int64_t)y * g->tex.m[5])
		            + (uint64_t)((int64_t)z * g->tex.m[9]);
		g->tex_s = (int16_t)((uint16_t)(ss >> 20) + (uint16_t)g->tex_s_raw);
		g->tex_t = (int16_t)((uint16_t)(st >> 20) + (uint16_t)g->tex_t_raw);
	}
	nds_g3d_clip_vtx v;
	uint64_t cx = (uint64_t)((int64_t)x * g->clip.m[0]) + (uint64_t)((int64_t)y * g->clip.m[4])
	            + (uint64_t)((int64_t)z * g->clip.m[8]) + ((uint64_t)(int64_t)g->clip.m[12] << 12);
	uint64_t cy = (uint64_t)((int64_t)x * g->clip.m[1]) + (uint64_t)((int64_t)y * g->clip.m[5])
	            + (uint64_t)((int64_t)z * g->clip.m[9]) + ((uint64_t)(int64_t)g->clip.m[13] << 12);
	uint64_t cz = (uint64_t)((int64_t)x * g->clip.m[2]) + (uint64_t)((int64_t)y * g->clip.m[6])
	            + (uint64_t)((int64_t)z * g->clip.m[10]) + ((uint64_t)(int64_t)g->clip.m[14] << 12);
	uint64_t cw = (uint64_t)((int64_t)x * g->clip.m[3]) + (uint64_t)((int64_t)y * g->clip.m[7])
	            + (uint64_t)((int64_t)z * g->clip.m[11]) + ((uint64_t)(int64_t)g->clip.m[15] << 12);
	v.cx = (int32_t)(uint32_t)(cx >> 12);
	v.cy = (int32_t)(uint32_t)(cy >> 12);
	v.cz = (int32_t)(uint32_t)(cz >> 12);
	v.cw = (int32_t)(uint32_t)(cw >> 12);
	v.s = g->tex_s;
	v.t = g->tex_t;
	v.r = g->cur_r;
	v.g = g->cur_g;
	v.b = g->cur_b;
	v.pad = 0;

	if (!g->in_prim) return;
	uint32_t n = g->prim_vtx_num++;
	switch (g->prim_type) {
	case 0: /* Separate triangles */
		g->strip[n % 3u] = v;
		if ((n % 3u) == 2u) submit_polygon(g, g->strip, 3u);
		break;
	case 1: /* Separate quads */
		g->strip[n & 3u] = v;
		if ((n & 3u) == 3u) submit_polygon(g, g->strip, 4u);
		break;
	case 2: /* Triangle strip */
		if (n < 3u) {
			g->strip[n] = v;
			if (n == 2u) submit_polygon(g, g->strip, 3u);
		} else {
			g->strip[0] = g->strip[1];
			g->strip[1] = g->strip[2];
			g->strip[2] = v;
			if (n & 1u) {
				nds_g3d_clip_vtx tri[3] = { g->strip[0], g->strip[2], g->strip[1] };
				submit_polygon(g, tri, 3u);
			} else {
				submit_polygon(g, g->strip, 3u);
			}
		}
		break;
	default: /* Quad strip */
		if (n < 4u) {
			g->strip[n] = v;
			if (n == 3u) {
				nds_g3d_clip_vtx q[4] = { g->strip[0], g->strip[1], g->strip[3], g->strip[2] };
				submit_polygon(g, q, 4u);
			}
		} else if ((n & 1u) == 0u) {
			g->strip[0] = g->strip[2];
			g->strip[1] = g->strip[3];
			g->strip[2] = v;
		} else {
			g->strip[3] = v;
			nds_g3d_clip_vtx q[4] = { g->strip[0], g->strip[1], g->strip[3], g->strip[2] };
			submit_polygon(g, q, 4u);
		}
		break;
	}
}

static void cmd_box_test(nds_gpu3d *g)
{
	ensure_clip_mtx(g);
	int32_t x0 = (int16_t)(g->params[0] & 0xFFFFu), y0 = (int16_t)(g->params[0] >> 16);
	int32_t z0 = (int16_t)(g->params[1] & 0xFFFFu), dx = (int16_t)(g->params[1] >> 16);
	int32_t dy = (int16_t)(g->params[2] & 0xFFFFu), dz = (int16_t)(g->params[2] >> 16);
	uint8_t all_out = 0x3Fu;
	for (unsigned c = 0; c < 8u; c++) {
		int32_t x = x0 + ((c & 1u) ? dx : 0);
		int32_t y = y0 + ((c & 2u) ? dy : 0);
		int32_t z = z0 + ((c & 4u) ? dz : 0);
		uint64_t ucx = (uint64_t)((int64_t)x * g->clip.m[0]) + (uint64_t)((int64_t)y * g->clip.m[4])
		             + (uint64_t)((int64_t)z * g->clip.m[8]) + ((uint64_t)(int64_t)g->clip.m[12] << 12);
		uint64_t ucy = (uint64_t)((int64_t)x * g->clip.m[1]) + (uint64_t)((int64_t)y * g->clip.m[5])
		             + (uint64_t)((int64_t)z * g->clip.m[9]) + ((uint64_t)(int64_t)g->clip.m[13] << 12);
		uint64_t ucz = (uint64_t)((int64_t)x * g->clip.m[2]) + (uint64_t)((int64_t)y * g->clip.m[6])
		             + (uint64_t)((int64_t)z * g->clip.m[10]) + ((uint64_t)(int64_t)g->clip.m[14] << 12);
		uint64_t ucw = (uint64_t)((int64_t)x * g->clip.m[3]) + (uint64_t)((int64_t)y * g->clip.m[7])
		             + (uint64_t)((int64_t)z * g->clip.m[11]) + ((uint64_t)(int64_t)g->clip.m[15] << 12);
		int32_t cx = (int32_t)(uint32_t)(ucx >> 12), cy = (int32_t)(uint32_t)(ucy >> 12);
		int32_t cz = (int32_t)(uint32_t)(ucz >> 12), cw = (int32_t)(uint32_t)(ucw >> 12);
		uint8_t out = 0;
		if ((int64_t)cx < -(int64_t)cw) out |= 1u;
		if ((int64_t)cx >  (int64_t)cw) out |= 2u;
		if ((int64_t)cy < -(int64_t)cw) out |= 4u;
		if ((int64_t)cy >  (int64_t)cw) out |= 8u;
		if ((int64_t)cz < -(int64_t)cw) out |= 16u;
		if ((int64_t)cz >  (int64_t)cw) out |= 32u;
		all_out &= out;
	}
	g->box_result = (all_out == 0u);
}

/* ---- Command parameter table & dispatcher ---------------------------------- */
static uint8_t cmd_param_count(uint8_t cmd)
{
	switch (cmd) {
	case 0x10: case 0x12: case 0x13: case 0x14:
	case 0x20: case 0x21: case 0x22: case 0x24: case 0x25: case 0x26: case 0x27: case 0x28:
	case 0x29: case 0x2A: case 0x2B:
	case 0x30: case 0x31: case 0x32: case 0x33:
	case 0x40: case 0x50: case 0x60: case 0x72:
		return 1u;
	case 0x23: case 0x71: return 2u;
	case 0x1B: case 0x1C: case 0x70: return 3u;
	case 0x1A: return 9u;
	case 0x17: case 0x19: return 12u;
	case 0x16: case 0x18: return 16u;
	case 0x34: return 32u;
	default: return 0u; /* 0x00 NOP, 0x11 PUSH, 0x15 IDENTITY, 0x41 END_VTXS */
	}
}

static void exec_mtx_cmd(nds_gpu3d *g, uint8_t cmd)
{
	nds_g3d_mtx m;
	switch (cmd) {
	case 0x10: g->mtx_mode = (uint8_t)(g->params[0] & 3u); break;
	case 0x11:
		if (g->mtx_mode == 0) {
			if (g->proj_sp >= 1u) g->stack_err = true;
			g->proj_stack = g->proj; g->proj_sp = 1u;
		} else if (g->mtx_mode == 3) {
			g->tex_stack = g->tex; g->tex_sp = 1u;
		} else {
			if (g->pos_sp < 31u) { g->pos_stack[g->pos_sp] = g->pos; g->vec_stack[g->pos_sp] = g->vec; }
			else g->stack_err = true;
			g->pos_sp = (uint8_t)((g->pos_sp + 1u) & 63u);
		}
		break;
	case 0x12:
		if (g->mtx_mode == 0) {
			if (g->proj_sp == 0u) g->stack_err = true;
			g->proj = g->proj_stack; g->proj_sp = 0u; g->clip_dirty = true;
		} else if (g->mtx_mode == 3) {
			g->tex = g->tex_stack; g->tex_sp = 0u;
		} else {
			int32_t idx = (int32_t)g->pos_sp - sext6(g->params[0]);
			if (idx < 0 || idx >= 31) g->stack_err = true;
			g->pos_sp = (uint8_t)(idx & 63);
			g->pos = g->pos_stack[g->pos_sp & 31u];
			g->vec = g->vec_stack[g->pos_sp & 31u];
			g->clip_dirty = true;
		}
		break;
	case 0x13:
		if (g->mtx_mode == 0) g->proj_stack = g->proj;
		else if (g->mtx_mode == 3) g->tex_stack = g->tex;
		else {
			unsigned s = g->params[0] & 31u;
			if (s >= 31u) g->stack_err = true;
			g->pos_stack[s] = g->pos; g->vec_stack[s] = g->vec;
		}
		break;
	case 0x14:
		if (g->mtx_mode == 0) { g->proj = g->proj_stack; g->clip_dirty = true; }
		else if (g->mtx_mode == 3) g->tex = g->tex_stack;
		else {
			unsigned s = g->params[0] & 31u;
			if (s >= 31u) g->stack_err = true;
			g->pos = g->pos_stack[s]; g->vec = g->vec_stack[s]; g->clip_dirty = true;
		}
		break;
	case 0x15: mtx_identity(&m); mtx_apply_load(g, &m); break;
	case 0x16: case 0x18:
		for (unsigned i = 0; i < 16u; i++) m.m[i] = (int32_t)g->params[i];
		if (cmd == 0x16) mtx_apply_load(g, &m); else mtx_apply_mul(g, &m, false);
		break;
	case 0x17: case 0x19:
		mtx_identity(&m);
		for (unsigned r = 0; r < 4u; r++)
			for (unsigned c = 0; c < 3u; c++) m.m[r * 4u + c] = (int32_t)g->params[r * 3u + c];
		if (cmd == 0x17) mtx_apply_load(g, &m); else mtx_apply_mul(g, &m, false);
		break;
	case 0x1A:
		mtx_identity(&m);
		for (unsigned r = 0; r < 3u; r++)
			for (unsigned c = 0; c < 3u; c++) m.m[r * 4u + c] = (int32_t)g->params[r * 3u + c];
		mtx_apply_mul(g, &m, false);
		break;
	case 0x1B:
		mtx_identity(&m);
		m.m[0] = (int32_t)g->params[0]; m.m[5] = (int32_t)g->params[1]; m.m[10] = (int32_t)g->params[2];
		mtx_apply_mul(g, &m, true);
		break;
	case 0x1C:
		mtx_identity(&m);
		m.m[12] = (int32_t)g->params[0]; m.m[13] = (int32_t)g->params[1]; m.m[14] = (int32_t)g->params[2];
		mtx_apply_mul(g, &m, false);
		break;
	default: break;
	}
}

static void exec_cmd(nds_gpu3d *g, uint8_t cmd)
{
	if (cmd >= 0x10u && cmd <= 0x1Cu) { exec_mtx_cmd(g, cmd); return; }
	uint32_t p0 = g->params[0];
	switch (cmd) {
	case 0x20:
		g->cur_r = (uint8_t)(p0 & 31u);
		g->cur_g = (uint8_t)((p0 >> 5) & 31u);
		g->cur_b = (uint8_t)((p0 >> 10) & 31u);
		break;
	case 0x21: cmd_normal(g, p0); break;
	case 0x22:
		g->tex_s_raw = (int16_t)(p0 & 0xFFFFu);
		g->tex_t_raw = (int16_t)(p0 >> 16);
		if (((g->texparam >> 30) & 3u) == 1u) {
			/* GBATEK texgen mode 1: (S, T, 1/16, 1/16) * TexMatrix -> rows 2,3 weight = 1 raw 1.11.4 unit! */
			uint64_t ss = (uint64_t)((int64_t)g->tex_s_raw * g->tex.m[0])
			            + (uint64_t)((int64_t)g->tex_t_raw * g->tex.m[4])
			            + (uint64_t)(int64_t)g->tex.m[8]
			            + (uint64_t)(int64_t)g->tex.m[12];
			uint64_t st = (uint64_t)((int64_t)g->tex_s_raw * g->tex.m[1])
			            + (uint64_t)((int64_t)g->tex_t_raw * g->tex.m[5])
			            + (uint64_t)(int64_t)g->tex.m[9]
			            + (uint64_t)(int64_t)g->tex.m[13];
			g->tex_s = (int16_t)(uint16_t)(ss >> 12);
			g->tex_t = (int16_t)(uint16_t)(st >> 12);
		} else {
			g->tex_s = g->tex_s_raw; g->tex_t = g->tex_t_raw;
		}
		break;
	case 0x23:
		g->vtx_x = (int16_t)(p0 & 0xFFFFu); g->vtx_y = (int16_t)(p0 >> 16);
		g->vtx_z = (int16_t)(g->params[1] & 0xFFFFu); emit_vertex(g); break;
	case 0x24:
		g->vtx_x = (int16_t)(sext10(p0) * 64); g->vtx_y = (int16_t)(sext10(p0 >> 10) * 64);
		g->vtx_z = (int16_t)(sext10(p0 >> 20) * 64); emit_vertex(g); break;
	case 0x25: g->vtx_x = (int16_t)(p0 & 0xFFFFu); g->vtx_y = (int16_t)(p0 >> 16); emit_vertex(g); break;
	case 0x26: g->vtx_x = (int16_t)(p0 & 0xFFFFu); g->vtx_z = (int16_t)(p0 >> 16); emit_vertex(g); break;
	case 0x27: g->vtx_y = (int16_t)(p0 & 0xFFFFu); g->vtx_z = (int16_t)(p0 >> 16); emit_vertex(g); break;
	case 0x28:
		g->vtx_x = (int16_t)((uint16_t)g->vtx_x + (uint16_t)(int16_t)sext10(p0));
		g->vtx_y = (int16_t)((uint16_t)g->vtx_y + (uint16_t)(int16_t)sext10(p0 >> 10));
		g->vtx_z = (int16_t)((uint16_t)g->vtx_z + (uint16_t)(int16_t)sext10(p0 >> 20));
		emit_vertex(g); break;
	case 0x29: g->poly_attr_pending = p0; break;
	case 0x2A: g->texparam = p0; break;
	case 0x2B: g->pltt_base = p0 & 0x1FFFu; break;
	case 0x30:
		g->diffuse = (uint16_t)(p0 & 0x7FFFu); g->ambient = (uint16_t)((p0 >> 16) & 0x7FFFu);
		if (p0 & (1u << 15)) {
			g->cur_r = (uint8_t)(g->diffuse & 31u);
			g->cur_g = (uint8_t)((g->diffuse >> 5) & 31u);
			g->cur_b = (uint8_t)((g->diffuse >> 10) & 31u);
		}
		break;
	case 0x31:
		g->specular = (uint16_t)(p0 & 0x7FFFu); g->use_shininess = (p0 & (1u << 15)) != 0;
		g->emission = (uint16_t)((p0 >> 16) & 0x7FFFu); break;
	case 0x32: cmd_light_vec(g, p0); break;
	case 0x33: g->light_col[(p0 >> 30) & 3u] = (uint16_t)(p0 & 0x7FFFu); break;
	case 0x34:
		for (unsigned i = 0; i < 32u; i++) {
			g->shininess[i * 4u + 0u] = (uint8_t)(g->params[i] & 0xFFu);
			g->shininess[i * 4u + 1u] = (uint8_t)((g->params[i] >> 8) & 0xFFu);
			g->shininess[i * 4u + 2u] = (uint8_t)((g->params[i] >> 16) & 0xFFu);
			g->shininess[i * 4u + 3u] = (uint8_t)((g->params[i] >> 24) & 0xFFu);
		}
		break;
	case 0x40:
		g->in_prim = true; g->prim_type = (uint8_t)(p0 & 3u);
		g->prim_vtx_num = 0; g->poly_attr = g->poly_attr_pending; break;
	case 0x41: g->in_prim = false; break;
	case 0x50:
		g->manual_sort = (p0 & 1u) != 0; g->w_buffering = (p0 & 2u) != 0;
		g->swap_pending = true; break;
	case 0x60:
		g->vp_x1 = (uint8_t)(p0 & 0xFFu); g->vp_y1 = (uint8_t)((p0 >> 8) & 0xFFu);
		g->vp_x2 = (uint8_t)((p0 >> 16) & 0xFFu); g->vp_y2 = (uint8_t)((p0 >> 24) & 0xFFu); break;
	case 0x70: cmd_box_test(g); break;
	case 0x71: {
		ensure_clip_mtx(g);
		int32_t x = (int16_t)(p0 & 0xFFFFu), y = (int16_t)(p0 >> 16), z = (int16_t)(g->params[1] & 0xFFFFu);
		for (unsigned c = 0; c < 4u; c++) {
			uint64_t sum = (uint64_t)((int64_t)x * g->clip.m[c])
			             + (uint64_t)((int64_t)y * g->clip.m[4 + c])
			             + (uint64_t)((int64_t)z * g->clip.m[8 + c])
			             + ((uint64_t)(int64_t)g->clip.m[12 + c] << 12);
			g->pos_result[c] = (int32_t)(uint32_t)(sum >> 12);
		}
		break;
	}
	case 0x72: {
		int32_t tx, ty, tz;
		transform_vec10(&g->vec, sext10(p0), sext10(p0 >> 10), sext10(p0 >> 20), &tx, &ty, &tz);
		g->vec_result[0] = (int16_t)tx; g->vec_result[1] = (int16_t)ty; g->vec_result[2] = (int16_t)tz;
		break;
	}
	default: break;
	}
}

static void enqueue_gxfifo(nds_gpu3d *g, uint8_t cmd_tag, uint32_t val)
{
	if (g->gxfifo_count >= 256u) return; /* hardware FIFO full: stall/drop without corrupting outgoing frame */
	unsigned idx = (g->gxfifo_head + g->gxfifo_count) & 255u;
	g->gxfifo_cmd[idx] = cmd_tag;
	g->gxfifo_data[idx] = val;
	g->gxfifo_count++;
}

static void drain_fifo_zero_param(nds_gpu3d *g)
{
	while (g->param_need == 0u && g->fifo_cmds != 0u && !g->swap_pending) {
		uint8_t cmd = (uint8_t)(g->fifo_cmds & 0xFFu);
		g->fifo_cmds >>= 8;
		if (cmd == 0u) continue;
		uint8_t need = cmd_param_count(cmd);
		if (need == 0u) {
			exec_cmd(g, cmd);
		} else {
			g->cur_cmd = cmd;
			g->param_need = need;
			g->param_have = 0;
		}
	}
}

static void push_gxfifo_word(nds_gpu3d *g, uint32_t val)
{
	if (g->param_need > 0u) {
		g->params[g->param_have++] = val;
		if (g->param_have >= g->param_need) {
			uint8_t cmd = g->cur_cmd;
			g->param_need = 0;
			g->param_have = 0;
			exec_cmd(g, cmd);
			drain_fifo_zero_param(g);
		}
		return;
	}
	g->fifo_cmds = val;
	drain_fifo_zero_param(g);
}

static void push_direct_cmd(nds_gpu3d *g, uint8_t cmd, uint32_t val)
{
	uint8_t need = cmd_param_count(cmd);
	if (need == 0u) {
		exec_cmd(g, cmd);
		return;
	}
	if (g->cur_cmd != cmd || g->param_need == 0u) {
		g->cur_cmd = cmd;
		g->param_need = need;
		g->param_have = 0;
		g->fifo_cmds = 0;
	}
	g->params[g->param_have++] = val;
	if (g->param_have >= g->param_need) {
		g->param_need = 0;
		g->param_have = 0;
		exec_cmd(g, cmd);
	}
}

static void gxstat_check_irq(bb_nds *nds, const nds_gpu3d *g)
{
	if ((g->gxstat_irq == 1u && g->gxfifo_count < 128u)
	    || (g->gxstat_irq == 2u && g->gxfifo_count == 0u))
		nds_irq_raise(nds, 0u, NDS_IRQ_GXFIFO);
}

void nds_gpu3d_check_irq(bb_nds *nds)
{
	if (nds && nds->gpu3d)
		gxstat_check_irq(nds, nds->gpu3d);
}

static void drain_queued_gxfifo(bb_nds *nds, nds_gpu3d *g)
{
	while (g->gxfifo_count > 0u && !g->swap_pending) {
		uint8_t tag = g->gxfifo_cmd[g->gxfifo_head];
		uint32_t val = g->gxfifo_data[g->gxfifo_head];
		g->gxfifo_head = (uint16_t)((g->gxfifo_head + 1u) & 255u);
		g->gxfifo_count--;
		if (tag == 0xFFu) push_gxfifo_word(g, val);
		else push_direct_cmd(g, tag, val);
	}
	gxstat_check_irq(nds, g);
}

/* ---- Public lifecycle, serialization & I/O hooks --------------------------- */
nds_gpu3d *nds_gpu3d_ensure(bb_nds *nds)
{
	if (!nds) return NULL;
	if (!nds->gpu3d) {
		nds->gpu3d = calloc(1, sizeof(*nds->gpu3d));
		if (nds->gpu3d) {
			mtx_identity(&nds->gpu3d->proj);
			mtx_identity(&nds->gpu3d->pos);
			mtx_identity(&nds->gpu3d->vec);
			mtx_identity(&nds->gpu3d->tex);
			mtx_identity(&nds->gpu3d->clip);
			nds->gpu3d->vp_x2 = 255u;
			nds->gpu3d->vp_y2 = 191u;
			nds->gpu3d->clear_depth = 0x7FFFu;
			nds->gpu3d->frame_ver = 1u;
		}
	}
	return nds->gpu3d;
}

bool nds_gpu3d_load_state(bb_nds *nds, const void *src, size_t len)
{
	if (!nds || !src || len < NDS_G3D_SERIAL_BYTES) return false;
	nds->gpu3d_hw_ready = false;
	nds_gpu3d *g = nds_gpu3d_ensure(nds);
	if (!g) return false;
	memcpy(g, src, NDS_G3D_SERIAL_BYTES);
	memset(&g->depth, 0, sizeof(*g) - NDS_G3D_SERIAL_BYTES);
	if (g->param_need > 32u) g->param_need = 32u;
	if (g->param_have > 32u) g->param_have = 32u;
	g->mtx_mode &= 3u;
	g->proj_sp &= 1u;
	g->pos_sp &= 63u;
	g->tex_sp &= 1u;
	g->gxstat_irq &= 3u;
	g->gxfifo_head &= 255u;
	if (g->gxfifo_count > 256u) g->gxfifo_count = 256u;
	g->prim_type &= 3u;
	if (g->poly_count > NDS_G3D_MAX_POLYS) g->poly_count = NDS_G3D_MAX_POLYS;
	if (g->vtx_count > NDS_G3D_MAX_VERTS) g->vtx_count = NDS_G3D_MAX_VERTS;
	for (unsigned i = 0; i < g->poly_count; i++) {
		if (g->polys[i].vtx_start >= g->vtx_count) {
			g->polys[i].vtx_start = 0u;
			g->polys[i].vtx_count = 0u;
		} else if ((uint32_t)g->polys[i].vtx_start + g->polys[i].vtx_count > g->vtx_count) {
			g->polys[i].vtx_count = (uint8_t)(g->vtx_count - g->polys[i].vtx_start);
		}
	}
	return true;
}

void nds_gpu3d_reset(bb_nds *nds)
{
	if (!nds) return;
	nds->gpu3d_hw_ready = false;
	if (!nds->gpu3d) return;
	memset(nds->gpu3d, 0, sizeof(*nds->gpu3d));
	mtx_identity(&nds->gpu3d->proj);
	mtx_identity(&nds->gpu3d->pos);
	mtx_identity(&nds->gpu3d->vec);
	mtx_identity(&nds->gpu3d->tex);
	mtx_identity(&nds->gpu3d->clip);
	nds->gpu3d->vp_x2 = 255u;
	nds->gpu3d->vp_y2 = 191u;
	nds->gpu3d->clear_depth = 0x7FFFu;
	nds->gpu3d->frame_ver = 1u;
}

void nds_gpu3d_destroy(bb_nds *nds)
{
	if (!nds) return;
	free(nds->gpu3d);
	nds->gpu3d = NULL;
}

uint32_t nds_gpu3d_read_io(bb_nds *nds, uint32_t off, unsigned size)
{
	nds_gpu3d *g = nds->gpu3d;
	uint32_t w = 0;
	uint32_t base = off & ~3u;
	if (base == 0x060u) {
		w = g ? (uint32_t)(g->disp3dcnt | (g->ram_overflow ? (1u << 13) : 0u)) : 0u;
	} else if (base == 0x320u) {
		w = 46u;
	} else if (base == 0x600u) {
		/* GXSTAT: bits 16..24 = FIFO count (0..256), bit 25 = <half, bit 26 = empty, bit 27 = busy. */
		unsigned fc = g ? g->gxfifo_count : 0u;
		w = ((fc & 0x1FFu) << 16)
		  | ((fc < 128u) ? (1u << 25) : 0u)
		  | ((fc == 0u) ? (1u << 26) : 0u);
		if (g) {
			if (g->swap_pending || fc > 0u) w |= (1u << 27);
			if (g->box_result) w |= (1u << 1);
			w |= ((uint32_t)(g->pos_sp & 31u) << 8);
			w |= ((uint32_t)(g->proj_sp & 1u) << 13);
			if (g->stack_err) w |= (1u << 15);
			w |= ((uint32_t)(g->gxstat_irq & 3u) << 30);
		}
	} else if (base == 0x604u) {
		w = g ? ((uint32_t)g->poly_count | ((uint32_t)g->vtx_count << 16)) : 0u;
	} else if (g && base >= 0x620u && base < 0x630u) {
		w = (uint32_t)g->pos_result[(base - 0x620u) >> 2];
	} else if (g && base == 0x630u) {
		w = (uint32_t)(uint16_t)g->vec_result[0] | ((uint32_t)(uint16_t)g->vec_result[1] << 16);
	} else if (g && base == 0x634u) {
		w = (uint32_t)(uint16_t)g->vec_result[2];
	} else if (g && base >= 0x640u && base < 0x680u) {
		ensure_clip_mtx(g);
		w = (uint32_t)g->clip.m[(base - 0x640u) >> 2];
	} else if (g && base >= 0x680u && base < 0x6A4u) {
		unsigned idx = (base - 0x680u) >> 2;
		w = (uint32_t)g->vec.m[(idx / 3u) * 4u + (idx % 3u)];
	}
	unsigned sh = (off & 3u) * 8u;
	uint32_t mask = (size == 1u) ? 0xFFu : (size == 2u ? 0xFFFFu : 0xFFFFFFFFu);
	return (w >> sh) & mask;
}

void nds_gpu3d_write_io(bb_nds *nds, uint32_t off, uint32_t val, unsigned size)
{
	nds_gpu3d *g = nds_gpu3d_ensure(nds);
	if (!g) return;
	if (off == 0x060u || off == 0x061u) {
		uint16_t v = (size >= 2u) ? (uint16_t)val
		           : ((off & 1u) ? (uint16_t)((g->disp3dcnt & 0x00FFu) | ((val & 0xFFu) << 8))
		                         : (uint16_t)((g->disp3dcnt & 0xFF00u) | (val & 0xFFu)));
		if (v & (1u << 13)) g->ram_overflow = false;
		g->disp3dcnt = (uint16_t)(v & 0x4FFFu);
		return;
	}
	if (off >= 0x400u && off < 0x440u) {
		if (g->swap_pending) enqueue_gxfifo(g, 0xFFu, val);
		else { push_gxfifo_word(g, val); gxstat_check_irq(nds, g); }
		return;
	}
	if (off >= 0x440u && off < 0x600u) {
		uint8_t cmd = (uint8_t)((off - 0x400u) >> 2);
		if (g->swap_pending) enqueue_gxfifo(g, cmd, val);
		else { push_direct_cmd(g, cmd, val); gxstat_check_irq(nds, g); }
		return;
	}
	if (off >= 0x600u && off < 0x604u) {
		bool ack = (off == 0x600u && size >= 2u && (val & (1u << 15)))
		        || (off == 0x601u && (val & 0x80u));
		if (ack) { g->stack_err = false; g->proj_sp = 0; g->pos_sp = 0; g->tex_sp = 0; }
		if (off == 0x600u && size == 4u) g->gxstat_irq = (uint8_t)((val >> 30) & 3u);
		else if (off == 0x602u && size >= 2u) g->gxstat_irq = (uint8_t)((val >> 14) & 3u);
		else if (off == 0x603u) g->gxstat_irq = (uint8_t)((val >> 6) & 3u);
		gxstat_check_irq(nds, g);
		return;
	}
	if (off >= 0x330u && off < 0x340u) {
		unsigned i = (off - 0x330u) >> 1;
		g->edge_color[i] = (uint16_t)(val & 0x7FFFu);
		if (size == 4u && i + 1u < 8u) g->edge_color[i + 1u] = (uint16_t)((val >> 16) & 0x7FFFu);
		return;
	}
	if (off == 0x340u) { g->alpha_test_ref = (uint8_t)(val & 31u); return; }
	if (off == 0x350u) { g->clear_color = val; return; }
	if (off == 0x354u) { g->clear_depth = (uint16_t)(val & 0x7FFFu); if (size == 4u) g->clrimage_offset = (uint16_t)(val >> 16); return; }
	if (off == 0x356u) { g->clrimage_offset = (uint16_t)val; return; }
	if (off == 0x358u) { g->fog_color = val; return; }
	if (off == 0x35Cu) { g->fog_offset = (uint16_t)(val & 0x7FFFu); return; }
	if (off >= 0x360u && off < 0x380u) {
		for (unsigned i = 0; i < size && off - 0x360u + i < 32u; i++)
			g->fog_table[off - 0x360u + i] = (uint8_t)((val >> (i * 8u)) & 0x7Fu);
		return;
	}
	if (off >= 0x380u && off < 0x3C0u) {
		unsigned i = (off - 0x380u) >> 1;
		g->toon_table[i] = (uint16_t)(val & 0x7FFFu);
		if (size == 4u && i + 1u < 32u) g->toon_table[i + 1u] = (uint16_t)((val >> 16) & 0x7FFFu);
	}
}

void nds_gpu3d_vblank_swap(bb_nds *nds)
{
	nds_gpu3d *g = nds->gpu3d;
	if (!g || !g->swap_pending) return;
	nds->gpu3d_hw_ready = false;
	if (!nds->skip_video && (nds->powcnt1 & (1u << 2)) && (nds->powcnt1 & (1u << 3))) {
		if (nds->gpu3d_on_swap && !nds->capture_active && nds->gpu3d_on_swap(nds, g))
			nds->gpu3d_hw_ready = true;
		else
			nds_gpu3d_rasterize(nds, g);
	}
	if (g->poly_count) memset(g->polys, 0, (size_t)g->poly_count * sizeof(g->polys[0]));
	if (g->vtx_count)  memset(g->verts, 0, (size_t)g->vtx_count * sizeof(g->verts[0]));
	g->poly_count = 0;
	g->vtx_count = 0;
	g->swap_pending = false;
	g->frame_ver++;
	/* Resume any packed tail or queued GXFIFO commands that arrived after SWAP_BUFFERS. */
	drain_fifo_zero_param(g);
	drain_queued_gxfifo(nds, g);
}

static void ensure_sw_fb(const bb_nds *nds)
{
	if (nds->gpu3d_hw_ready && nds->gpu3d && nds->gpu3d_materialize_sw) {
		bb_nds *m = (bb_nds *)nds;
		m->gpu3d_materialize_sw(m, m->gpu3d);
		m->gpu3d_hw_ready = false;
	}
}

void nds_gpu3d_sample_line(const bb_nds *nds, unsigned y, unsigned hofs,
                           uint16_t col[BB_NDS_SCREEN_W], uint8_t op[BB_NDS_SCREEN_W])
{
	const nds_gpu3d *g = nds->gpu3d;
	if (!g || y >= BB_NDS_SCREEN_H) return;
	ensure_sw_fb(nds);
	const uint16_t *crow = g->color + y * BB_NDS_SCREEN_W;
	const uint8_t  *arow = g->alpha + y * BB_NDS_SCREEN_W;
	for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) {
		unsigned sx = (x + hofs) & 0x1FFu;
		if (sx < BB_NDS_SCREEN_W && arow[sx] > 0u) {
			col[x] = crow[sx] & 0x7FFFu;
			op[x] = arow[sx]; /* 5-bit alpha 1..31 preserved for 3D-over-2D blending */
		}
	}
}

uint16_t nds_gpu3d_capture_pixel(const bb_nds *nds, unsigned x, unsigned y)
{
	const nds_gpu3d *g = nds->gpu3d;
	if (!g || x >= BB_NDS_SCREEN_W || y >= BB_NDS_SCREEN_H) return 0u;
	ensure_sw_fb(nds);
	unsigned idx = y * BB_NDS_SCREEN_W + x;
	return g->alpha[idx] ? (uint16_t)(0x8000u | (g->color[idx] & 0x7FFFu)) : 0u;
}
