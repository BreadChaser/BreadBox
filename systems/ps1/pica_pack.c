/* PS1 PICA vertex finish and clipping helpers placed in aligned frontend slots. */
#include <math.h>
#include <string.h>
#include "../../core/plugins/gpu_pica/pica_pack_verts.h"

#ifdef __3DS__
#define PICA_PACK_HOT_SEC __attribute__((section(".bb_hot.text.ps1_pica_pack")))
#define PICA_CLIP_SEC __attribute__((noinline, section(".pica_clip.text")))
#else
#define PICA_PACK_HOT_SEC
#define PICA_CLIP_SEC
#endif

typedef struct {
	int16_t x, y, u, v;
	uint32_t rgba;
} pack_pvtx;

PICA_PACK_HOT_SEC void ps1_pica_vert_bounds(const int16_t *vx_in, int nv, int *out4)
{
	int lx = vx_in[0], hx = lx, ly = vx_in[1], hy = ly;
	for (int i = 1; i < nv; i++) {
		vx_in += 6;
		int vx = vx_in[0], vy = vx_in[1];
		if (vx < lx) lx = vx;
		if (vx > hx) hx = vx;
		if (vy < ly) ly = vy;
		if (vy > hy) hy = vy;
	}
	out4[0] = lx; out4[1] = hx; out4[2] = ly; out4[3] = hy;
}

PICA_PACK_HOT_SEC void ps1_pica_pack_emit(const int16_t *vx_in, uint32_t *ow, int nv,
	int sx, int sy, uint32_t col_and, uint32_t col_or, uint32_t plain_uv,
	int untex, int need_clamp)
{
	if (!need_clamp) {
		if (untex) {
			for (int i = 0; i < nv; i++, ow += 3, vx_in += 6) {
				int gx = vx_in[0] * 16 + sx;
				int gy = vx_in[1] * 16 + sy;
				uint32_t rgba = (uint32_t)(uint16_t)vx_in[4] | ((uint32_t)(uint16_t)vx_in[5] << 16);
				ow[0] = (uint32_t)(uint16_t)gx | ((uint32_t)(uint16_t)gy << 16);
				ow[1] = plain_uv;
				ow[2] = (rgba & col_and) | col_or;
			}
		} else {
			for (int i = 0; i < nv; i++, ow += 3, vx_in += 6) {
				int gx = vx_in[0] * 16 + sx;
				int gy = vx_in[1] * 16 + sy;
				uint32_t uv = (uint32_t)(uint16_t)vx_in[2] | ((uint32_t)(uint16_t)vx_in[3] << 16);
				uint32_t rgba = (uint32_t)(uint16_t)vx_in[4] | ((uint32_t)(uint16_t)vx_in[5] << 16);
				ow[0] = (uint32_t)(uint16_t)gx | ((uint32_t)(uint16_t)gy << 16);
				ow[1] = uv;
				ow[2] = (rgba & col_and) | col_or;
			}
		}
	} else {
		for (int i = 0; i < nv; i++, ow += 3, vx_in += 6) {
			int gx = vx_in[0] * 16 + sx;
			int gy = vx_in[1] * 16 + sy;
			if (gx > 16383) gx = 16383;
			if (gy > 8191) gy = 8191;
			uint32_t uv = untex ? plain_uv
				: ((uint32_t)(uint16_t)vx_in[2] | ((uint32_t)(uint16_t)vx_in[3] << 16));
			uint32_t rgba = (uint32_t)(uint16_t)vx_in[4] | ((uint32_t)(uint16_t)vx_in[5] << 16);
			ow[0] = (uint32_t)(uint16_t)gx | ((uint32_t)(uint16_t)gy << 16);
			ow[1] = uv;
			ow[2] = (rgba & col_and) | col_or;
		}
	}
}

PICA_CLIP_SEC int ps1_pica_clip_area(const void *t_in, int x0, int y0, int x1, int y1,
	unsigned planes, int use_vfp, void *out_v)
{
	const pack_pvtx *t = (const pack_pvtx *)t_in;
	pack_pvtx *out = (pack_pvtx *)out_v;
	pack_pvtx storage[2][9];
	const pack_pvtx *a = t;
	pack_pvtx *b = storage[0];
	int n = 3, m;
	for (int side = 0; side < 4; side++) {
		if (!(planes & (1u << side))) continue;
		m = 0;
		const int axis = side >> 1;
		const int bound = side == 0 ? x0 : side == 1 ? x1 : side == 2 ? y0 : y1;
		int pc = (axis ? a[0].y : a[0].x) - bound;
		if (side & 1) pc = -pc;
		for (int i = 0; i < n; i++) {
			const pack_pvtx *p = &a[i], *q = i + 1 < n ? p + 1 : a;
			int qc = (axis ? q->y : q->x) - bound;
			if (side & 1) qc = -qc;
			if (pc >= 0)
				b[m++] = *p;
			if ((pc >= 0) != (qc >= 0)) {
				float f = (float)pc / (pc - qc);
				pack_pvtx *o = &b[m++];
				if (!axis) {
					o->x = (int16_t)bound;
					o->y = p->y == q->y ? p->y : (int16_t)(p->y + pica_clip_round((q->y - p->y) * f, use_vfp));
				} else {
					o->x = p->x == q->x ? p->x : (int16_t)(p->x + pica_clip_round((q->x - p->x) * f, use_vfp));
					o->y = (int16_t)bound;
				}
				o->u = p->u == q->u ? p->u : (int16_t)(p->u + pica_clip_round((q->u - p->u) * f, use_vfp));
				o->v = p->v == q->v ? p->v : (int16_t)(p->v + pica_clip_round((q->v - p->v) * f, use_vfp));
				if (p->rgba == q->rgba) {
					o->rgba = p->rgba;
				} else {
					uint32_t c = 0;
					for (int k = 0; k < 32; k += 8) {
						int cp = (p->rgba >> k) & 0xff, cq = (q->rgba >> k) & 0xff;
						c |= (uint32_t)(cp == cq ? cp : cp + pica_clip_round((cq - cp) * f, use_vfp)) << k;
					}
					o->rgba = c;
				}
			}
			pc = qc;
		}
		if (m < 3)
			return 0;
		a = b; b = b == storage[0] ? storage[1] : storage[0];
		n = m;
	}
	for (int i = 1; i + 1 < n; i++) {
		out[(i - 1) * 3] = a[0];
		out[(i - 1) * 3 + 1] = a[i];
		out[(i - 1) * 3 + 2] = a[i + 1];
	}
	return n - 2;
}

#ifndef __3DS__
static inline int32_t pica_pack_sext11(uint32_t v)
{
	return (int32_t)(v << 21) >> 21;
}

void ps1_pica_pack_verts(const uint32_t *w, uint32_t *ow, uint32_t flags,
	uint32_t ox16_oy16, uint32_t du_dv, uint32_t colbits)
{
	const int32_t ox16 = (int16_t)(ox16_oy16 & 0xffffu);
	const int32_t oy16 = (int16_t)(ox16_oy16 >> 16);
	const int32_t du = (int16_t)(du_dv & 0xffffu);
	const int32_t dv = (int16_t)(du_dv >> 16);
	const int quad = (int)(flags & PICA_PACK_QUAD);
	const int textured = (int)((flags & PICA_PACK_TEXTURED) != 0);
	const int gouraud_pkt = (int)((flags & PICA_PACK_GOURAUD_PKT) != 0);
	const int need_clamp = (int)((flags & PICA_PACK_NEED_CLAMP) != 0);
	const int gouraud_col = (int)((flags & PICA_PACK_GOURAUD_COL) != 0);
	const int stride = 1 + textured + gouraud_pkt;
	const int n = quad ? 4 : 3;

	for (int k = 0; k < n; ++k, w += stride) {
		uint32_t xy = w[1];
		int32_t gx = ox16 + pica_pack_sext11(xy) * 16;
		int32_t gy = oy16 + pica_pack_sext11(xy >> 16) * 16;
		if (need_clamp) {
			if (gx > 16383)
				gx = 16383;
			if (gy > 8191)
				gy = 8191;
		}
		uint32_t p_xy = (uint32_t)(uint16_t)gx | ((uint32_t)(uint16_t)gy << 16);
		uint32_t p_uv;
		if (textured) {
			uint32_t uv = w[2];
			int32_t u = (int32_t)(uv & 0xffu) + du;
			int32_t v = (int32_t)((uv >> 8) & 0xffu) + dv;
			p_uv = (uint32_t)(uint16_t)u | ((uint32_t)(uint16_t)v << 16);
		} else {
			p_uv = du_dv;
		}
		uint32_t p_col = gouraud_col ? ((w[0] & 0x00ffffffu) | colbits) : colbits;
		int dst = k == 3 ? 4 : k;
		ow[dst * 3 + 0] = p_xy;
		ow[dst * 3 + 1] = p_uv;
		ow[dst * 3 + 2] = p_col;
		if (quad && (k == 1 || k == 2)) {
			int dup = k == 1 ? 3 : 5;
			ow[dup * 3 + 0] = p_xy;
			ow[dup * 3 + 1] = p_uv;
			ow[dup * 3 + 2] = p_col;
		}
	}
}
#endif
