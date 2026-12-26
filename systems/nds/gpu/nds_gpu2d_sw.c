/* Nintendo DS M4 GPU 2D software-PICA command-list executor (host pixel-exact verifier &
 * hybrid complex-blend band rasterizer). GPL-2.0-or-later. */
#include <string.h>
#include "nds_gpu2d.h"

enum { G2D_BG0 = 0, G2D_BG1 = 1, G2D_BG2 = 2, G2D_BG3 = 3, G2D_OBJ = 4, G2D_BD = 5 };

static uint16_t g2d_bgr555_to_rgb565(uint16_t c, uint16_t mb)
{
	unsigned r = c & 31u, g = (c >> 5) & 31u, b = (c >> 10) & 31u;
	unsigned mode = (mb >> 14) & 3u, f = mb & 31u;
	if (f > 16u) f = 16u;
	if (mode == 1u && f > 0u) {
		r += ((31u - r) * f) >> 4;
		g += ((31u - g) * f) >> 4;
		b += ((31u - b) * f) >> 4;
	} else if (mode == 2u && f > 0u) {
		r -= (r * f) >> 4;
		g -= (g * f) >> 4;
		b -= (b * f) >> 4;
	}
	unsigned g6 = (g << 1) | (g >> 4);
	return (uint16_t)((r << 11) | (g6 << 5) | b);
}

static uint16_t g2d_apply_blend(uint16_t c1, uint16_t c2, unsigned mode, uint16_t alpha, uint16_t bldy)
{
	unsigned r1 = c1 & 31u, g1 = (c1 >> 5) & 31u, b1 = (c1 >> 10) & 31u;
	if (mode == 1u) {
		unsigned eva = alpha & 31u, evb = (alpha >> 8) & 31u;
		if (eva > 16u) eva = 16u;
		if (evb > 16u) evb = 16u;
		unsigned r2 = c2 & 31u, g2 = (c2 >> 5) & 31u, b2 = (c2 >> 10) & 31u;
		unsigned r = (r1 * eva + r2 * evb) >> 4;
		unsigned g = (g1 * eva + g2 * evb) >> 4;
		unsigned b = (b1 * eva + b2 * evb) >> 4;
		return (uint16_t)((r > 31u ? 31u : r) | ((g > 31u ? 31u : g) << 5) | ((b > 31u ? 31u : b) << 10));
	}
	unsigned evy = bldy & 31u;
	if (evy > 16u) evy = 16u;
	if (mode == 2u) {
		r1 += ((31u - r1) * evy) >> 4;
		g1 += ((31u - g1) * evy) >> 4;
		b1 += ((31u - b1) * evy) >> 4;
	} else if (mode == 3u) {
		r1 -= (r1 * evy) >> 4;
		g1 -= (g1 * evy) >> 4;
		b1 -= (b1 * evy) >> 4;
	}
	return (uint16_t)(r1 | (g1 << 5) | (b1 << 10));
}

static bool g2d_in_win(unsigned v, uint16_t reg)
{
	unsigned lo = (reg >> 8) & 0xFFu, hi = reg & 0xFFu;
	return lo <= hi ? (v >= lo && v < hi) : (v >= lo || v < hi);
}

static uint8_t g2d_win_mask(const nds_g2d_line *s, unsigned x, unsigned y, bool obj_win)
{
	uint32_t dc = s->dispcnt;
	if (!(dc & 0xE000u)) return 0x3Fu;
	if ((dc & (1u << 13)) && g2d_in_win(x, s->winh[0]) && g2d_in_win(y, s->winv[0])) return (uint8_t)(s->winin & 0x3Fu);
	if ((dc & (1u << 14)) && g2d_in_win(x, s->winh[1]) && g2d_in_win(y, s->winv[1])) return (uint8_t)((s->winin >> 8) & 0x3Fu);
	if ((dc & (1u << 15)) && obj_win) return (uint8_t)((s->winout >> 8) & 0x3Fu);
	return (uint8_t)(s->winout & 0x3Fu);
}

static void sample_obj_line(const nds_g2d_obj_cache *oc, uint16_t mosaic, unsigned y,
                            uint16_t col[BB_NDS_SCREEN_W], uint8_t prio[BB_NDS_SCREEN_W], uint8_t flg[BB_NDS_SCREEN_W])
{
	memset(flg, 0, BB_NDS_SCREEN_W);
	for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) prio[x] = 4u;

	for (unsigned i = 0; i < oc->count; i++) {
		const nds_g2d_sprite *sp = &oc->sprites[i];
		unsigned omv = sp->mosaic ? (((mosaic >> 12) & 0xFu) + 1u) : 1u;
		unsigned ey = (omv > 1u) ? (y - (y % omv)) : y;
		int ly = (int)ey - sp->sy;
		if (ly < 0 || (unsigned)ly >= sp->bh) continue;
		const uint16_t *src = oc->pool + sp->pix_off;

		for (unsigned lx = 0; lx < sp->bw; lx++) {
			int dx = sp->sx + (int)lx;
			if (dx < 0 || dx >= BB_NDS_SCREEN_W) continue;
			int tx, ty;
			if (sp->affine) {
				int rx = (int)lx - (int)(sp->bw / 2u), ry = ly - (int)(sp->bh / 2u);
				tx = ((sp->pa * rx + sp->pb * ry) >> 8) + (int)(sp->w / 2u);
				ty = ((sp->pc * rx + sp->pd * ry) >> 8) + (int)(sp->h / 2u);
				if (tx < 0 || ty < 0 || (unsigned)tx >= sp->w || (unsigned)ty >= sp->h) continue;
			} else {
				tx = sp->hflip ? (int)(sp->w - 1u - lx) : (int)lx;
				ty = sp->vflip ? (int)(sp->h - 1u - (unsigned)ly) : ly;
			}
			uint16_t px = src[(unsigned)ty * sp->w + (unsigned)tx];
			if (!(px & 0x8000u)) continue;
			if (sp->mode == 2u) { flg[dx] |= 4u; continue; }
			if (sp->prio < prio[dx]) {
				prio[dx] = sp->prio;
				col[dx] = px & 0x7FFFu;
				flg[dx] = (uint8_t)((flg[dx] & 4u) | 1u | (sp->mode == 1u ? 2u : 0u) | (sp->mosaic ? 8u : 0u));
			}
		}
	}
	unsigned omh = ((mosaic >> 8) & 0xFu) + 1u;
	if (omh > 1u) {
		unsigned latch_x = 0u;
		for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) {
			if ((x % omh) == 0u) {
				latch_x = x;
			} else if (flg[x] & 8u) {
				uint8_t ow = flg[x] & 4u;
				if (flg[latch_x] & 8u) {
					col[x] = col[latch_x];
					prio[x] = prio[latch_x];
					flg[x] = (uint8_t)(ow | (flg[latch_x] & ~4u));
				} else {
					prio[x] = 4u;
					flg[x] = ow;
				}
			}
		}
	}
}

static void sample_bg_line(const nds_g2d_bg_tex *t, const nds_g2d_line *s, unsigned bg, unsigned y, unsigned dy,
                           uint16_t col[BB_NDS_SCREEN_W], uint8_t op[BB_NDS_SCREEN_W])
{
	if (!t->valid || !t->pixels) return;
	unsigned w = t->w, h = t->h;
	bool mos = (s->bgcnt[bg] & (1u << 6)) != 0;
	unsigned mh = mos ? ((s->mosaic & 0xFu) + 1u) : 1u;
	if (!t->is_affine) {
		unsigned mv = (mos && t->bg_mode != 0xFEu) ? (((s->mosaic >> 4) & 0xFu) + 1u) : 1u;
		unsigned my = (mv > 1u) ? (y - (y % mv)) : y;
		unsigned sy = (t->bg_mode == 0xFEu) ? y : ((my + s->bgvofs[bg]) & (h - 1u));
		const uint16_t *row = t->pixels + sy * w;
		unsigned hofs = s->bghofs[bg];
		for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) {
			if (mh > 1u && t->bg_mode != 0xFEu && (x % mh) != 0u) {
				col[x] = col[x - 1u];
				op[x] = op[x - 1u];
				continue;
			}
			uint16_t px = row[(x + hofs) & (w - 1u)];
			if (px & 0x8000u) { col[x] = px & 0x7FFFu; op[x] = 1u; }
		}
		return;
	}
	unsigned ai = bg - 2u;
	int32_t cx = mos ? s->ref_x_mos[ai] : (s->ref_x[ai] + (int32_t)dy * s->bgpb[ai]);
	int32_t cy = mos ? s->ref_y_mos[ai] : (s->ref_y[ai] + (int32_t)dy * s->bgpd[ai]);
	int32_t ddx = s->bgpa[ai], ddy = s->bgpc[ai];
	for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++, cx += ddx, cy += ddy) {
		if (mh > 1u && (x % mh) != 0u) {
			col[x] = col[x - 1u];
			op[x] = op[x - 1u];
			continue;
		}
		int32_t px = cx >> 8, py = cy >> 8;
		if (t->wrap) { px &= (int32_t)(w - 1u); py &= (int32_t)(h - 1u); }
		else if (px < 0 || py < 0 || (unsigned)px >= w || (unsigned)py >= h) continue;
		uint16_t v = t->pixels[(unsigned)py * w + (unsigned)px];
		if (v & 0x8000u) { col[x] = v & 0x7FFFu; op[x] = 1u; }
	}
}

static inline uint16_t bgr555_to_rgb565_fast(uint16_t c)
{
	unsigned r = c & 31u, g = (c >> 5) & 31u, b = (c >> 10) & 31u;
	return (uint16_t)((r << 11) | (g << 6) | ((g >> 4) << 5) | b);
}

static void paint_bg_line_fast(const nds_g2d_bg_tex *t, const nds_g2d_line *s, unsigned bg,
                               unsigned y, unsigned dy, bool no_mb, uint16_t mb, uint16_t *dst)
{
	if (!t->valid || !t->pixels) return;
	unsigned w = t->w, h = t->h;
	bool mos = (s->bgcnt[bg] & (1u << 6)) != 0 && t->bg_mode != 0xFEu;
	if (mos) {
		uint16_t col[BB_NDS_SCREEN_W];
		uint8_t op[BB_NDS_SCREEN_W];
		memset(op, 0, sizeof(op));
		sample_bg_line(t, s, bg, y, dy, col, op);
		for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) {
			if (op[x]) dst[x] = no_mb ? bgr555_to_rgb565_fast(col[x]) : g2d_bgr555_to_rgb565(col[x], mb);
		}
		return;
	}
	if (!t->is_affine) {
		unsigned sy = (t->bg_mode == 0xFEu) ? y : ((y + s->bgvofs[bg]) & (h - 1u));
		const uint16_t *row = t->pixels + sy * w;
		unsigned hofs = s->bghofs[bg], wmask = w - 1u;
		if (no_mb) {
			for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) {
				uint16_t px = row[(x + hofs) & wmask];
				if (px & 0x8000u) dst[x] = bgr555_to_rgb565_fast(px);
			}
		} else {
			for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) {
				uint16_t px = row[(x + hofs) & wmask];
				if (px & 0x8000u) dst[x] = g2d_bgr555_to_rgb565(px & 0x7FFFu, mb);
			}
		}
		return;
	}
	unsigned ai = bg - 2u;
	int32_t cx = s->ref_x[ai] + (int32_t)dy * s->bgpb[ai];
	int32_t cy = s->ref_y[ai] + (int32_t)dy * s->bgpd[ai];
	int32_t ddx = s->bgpa[ai], ddy = s->bgpc[ai];
	for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++, cx += ddx, cy += ddy) {
		int32_t px = cx >> 8, py = cy >> 8;
		if (t->wrap) { px &= (int32_t)(w - 1u); py &= (int32_t)(h - 1u); }
		else if (px < 0 || py < 0 || (unsigned)px >= w || (unsigned)py >= h) continue;
		uint16_t v = t->pixels[(unsigned)py * w + (unsigned)px];
		if (v & 0x8000u) dst[x] = no_mb ? bgr555_to_rgb565_fast(v) : g2d_bgr555_to_rgb565(v & 0x7FFFu, mb);
	}
}

static void render_band_fast_sw(const nds_g2d *g, unsigned eng, const nds_g2d_band *b, uint16_t *dst_fb)
{
	const nds_g2d_line *s = &b->st;
	uint16_t mb = s->master_bright;
	bool no_mb = (((mb >> 14) & 3u) == 0u) || ((mb & 31u) == 0u);
	uint16_t bd565 = no_mb ? bgr555_to_rgb565_fast(s->backdrop) : g2d_bgr555_to_rgb565(s->backdrop, mb);
	bool bg_en[4];
	bool any_bg = false;
	for (unsigned bg = 0; bg < 4u; bg++) {
		bool is3d = (eng == 0 && bg == 0 && (s->dispcnt & (1u << 3)));
		bg_en[bg] = ((s->dispcnt & (1u << (8u + bg))) != 0u)
		          && (((s->dispcnt & 7u) != 6u) || is3d);
		if (bg_en[bg]) any_bg = true;
	}
	bool obj_en = ((s->dispcnt & (1u << 12)) != 0u) && (g->obj[eng].count > 0u);

	for (unsigned y = b->y0; y < b->y1; y++) {
		uint16_t *dst = dst_fb + y * BB_NDS_SCREEN_W;
		for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) dst[x] = bd565;
		if (!any_bg && !obj_en) continue;

		uint16_t obj_col[BB_NDS_SCREEN_W];
		uint8_t  obj_prio[BB_NDS_SCREEN_W], obj_flg[BB_NDS_SCREEN_W];
		if (obj_en) sample_obj_line(&g->obj[eng], s->mosaic, y, obj_col, obj_prio, obj_flg);

		unsigned dy = y - b->y0;
		for (int p = 3; p >= 0; p--) {
			for (int bg = 3; bg >= 0; bg--) {
				if (bg_en[bg] && (int)(s->bgcnt[bg] & 3u) == p)
					paint_bg_line_fast(&g->bg_tex[eng][bg], s, (unsigned)bg, y, dy, no_mb, mb, dst);
			}
			if (obj_en) {
				for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) {
					if ((obj_flg[x] & 1u) && (int)obj_prio[x] == p)
						dst[x] = no_mb ? bgr555_to_rgb565_fast(obj_col[x])
						               : g2d_bgr555_to_rgb565(obj_col[x], mb);
				}
			}
		}
	}
}

void nds_g2d_render_band_sw(const bb_nds *nds, const nds_g2d *g, unsigned eng,
                            const nds_g2d_band *b, uint16_t *dst_fb)
{
	if (b->cpu_fallback) {
		for (unsigned y = b->y0; y < b->y1; y++)
			memcpy(dst_fb + y * BB_NDS_SCREEN_W, nds->ppu[eng].fb + y * BB_NDS_SCREEN_W,
			       BB_NDS_SCREEN_W * sizeof(uint16_t));
		return;
	}
	const nds_g2d_line *s = &b->st;
	bool pow_on = (s->powcnt1 & 1u) && (s->powcnt1 & (eng == 0 ? (1u << 1) : (1u << 9)));
	if (!pow_on) {
		for (unsigned y = b->y0; y < b->y1; y++)
			memset(dst_fb + y * BB_NDS_SCREEN_W, 0, BB_NDS_SCREEN_W * sizeof(uint16_t));
		return;
	}
	unsigned dm = (s->dispcnt >> 16) & 3u;
	if ((s->dispcnt & (1u << 7)) || dm == 0u) {
		uint16_t w = g2d_bgr555_to_rgb565(0x7FFFu, s->master_bright);
		for (unsigned y = b->y0; y < b->y1; y++) {
			uint16_t *dst = dst_fb + y * BB_NDS_SCREEN_W;
			for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) dst[x] = w;
		}
		return;
	}
	if (dm == 2u && eng == 0) {
		if (!g->lcdc_tex.valid || !g->lcdc_tex.pixels) {
			for (unsigned y = b->y0; y < b->y1; y++)
				memcpy(dst_fb + y * BB_NDS_SCREEN_W, nds->ppu[eng].fb + y * BB_NDS_SCREEN_W,
				       BB_NDS_SCREEN_W * sizeof(uint16_t));
			return;
		}
		for (unsigned y = b->y0; y < b->y1; y++) {
			uint16_t *dst = dst_fb + y * BB_NDS_SCREEN_W;
			const uint16_t *src = g->lcdc_tex.pixels + y * BB_NDS_SCREEN_W;
			for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++)
				dst[x] = g2d_bgr555_to_rgb565(src[x] & 0x7FFFu, s->master_bright);
		}
		return;
	}
	if (dm == 3u) {
		for (unsigned y = b->y0; y < b->y1; y++)
			memset(dst_fb + y * BB_NDS_SCREEN_W, 0, BB_NDS_SCREEN_W * sizeof(uint16_t));
		return;
	}

	unsigned bld_mode = (s->bldcnt >> 6) & 3u;
	bool bg0_3d = (eng == 0u && (s->dispcnt & (1u << 3)) != 0u);
	if (!(s->dispcnt & 0xE000u) && bld_mode == 0u
	    && (!(s->dispcnt & (1u << 12)) || !g->obj[eng].has_semi)
	    && !(bg0_3d && g->has_semi_3d)) {
		render_band_fast_sw(g, eng, b, dst_fb);
		return;
	}
	for (unsigned y = b->y0; y < b->y1; y++) {
		unsigned dy = y - b->y0;
		uint16_t bg_col[4][BB_NDS_SCREEN_W];
		uint8_t  bg_op[4][BB_NDS_SCREEN_W];
		memset(bg_op, 0, sizeof(bg_op));
		for (unsigned bg = 0; bg < 4u; bg++) {
			if (!(s->dispcnt & (1u << (8u + bg)))) continue;
			bool is3d = (bg == 0u && bg0_3d);
			if ((s->dispcnt & 7u) == 6u && !is3d) continue;
			if (is3d) nds_gpu3d_sample_line(nds, y, s->bghofs[0], bg_col[0], bg_op[0]);
			else sample_bg_line(&g->bg_tex[eng][bg], s, bg, y, dy, bg_col[bg], bg_op[bg]);
		}

		uint16_t obj_col[BB_NDS_SCREEN_W];
		uint8_t  obj_prio[BB_NDS_SCREEN_W], obj_flg[BB_NDS_SCREEN_W];
		if (s->dispcnt & (1u << 12)) sample_obj_line(&g->obj[eng], s->mosaic, y, obj_col, obj_prio, obj_flg);
		else memset(obj_flg, 0, sizeof(obj_flg));

		uint16_t *dst = dst_fb + y * BB_NDS_SCREEN_W;
		for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) {
			uint8_t wm = g2d_win_mask(s, x, y, (obj_flg[x] & 4u) != 0);
			uint16_t c1 = s->backdrop, c2 = s->backdrop;
			uint8_t  l1 = G2D_BD, l2 = G2D_BD;
			bool     semi1 = false;
			uint8_t  a3d1 = 0u;

			for (unsigned p = 0; p < 4u; p++) {
				if ((wm & (1u << G2D_OBJ)) && (obj_flg[x] & 1u) && obj_prio[x] == p) {
					if (l1 == G2D_BD) { c1 = obj_col[x]; l1 = G2D_OBJ; semi1 = (obj_flg[x] & 2u) != 0; }
					else { c2 = obj_col[x]; l2 = G2D_OBJ; break; }
				}
				for (unsigned bg = 0; bg < 4u; bg++) {
					if (!(wm & (1u << bg)) || !bg_op[bg][x] || (s->bgcnt[bg] & 3u) != p) continue;
					if (l1 == G2D_BD) {
						c1 = bg_col[bg][x]; l1 = (uint8_t)bg;
						if (bg == 0u && bg0_3d && bg_op[0][x] < 31u) a3d1 = bg_op[0][x];
					} else { c2 = bg_col[bg][x]; l2 = (uint8_t)bg; break; }
				}
				if (l2 != G2D_BD) break;
			}

			uint16_t out = c1;
			bool t2 = (s->bldcnt & (1u << (8u + l2))) != 0;
			if (a3d1 > 0u && t2) {
				unsigned r = ((c1 & 31u) * (a3d1 + 1u) + (c2 & 31u) * (31u - a3d1)) >> 5;
				unsigned gr = (((c1 >> 5) & 31u) * (a3d1 + 1u) + ((c2 >> 5) & 31u) * (31u - a3d1)) >> 5;
				unsigned b = (((c1 >> 10) & 31u) * (a3d1 + 1u) + ((c2 >> 10) & 31u) * (31u - a3d1)) >> 5;
				out = (uint16_t)(r | (gr << 5) | (b << 10));
			} else if (semi1 && t2) {
				out = g2d_apply_blend(c1, c2, 1u, s->bldalpha, s->bldy);
			} else if ((wm & 0x20u) && bld_mode != 0u && (s->bldcnt & (1u << l1))) {
				bool is_3d_alpha = (l1 == 0u && bg0_3d && bld_mode == 1u);
				if (!is_3d_alpha && (bld_mode != 1u || t2))
					out = g2d_apply_blend(c1, c2, bld_mode, s->bldalpha, s->bldy);
			}
			dst[x] = g2d_bgr555_to_rgb565(out, s->master_bright);
		}
	}
}

void nds_g2d_render_sw(const bb_nds *nds, nds_g2d *g)
{
	if (!nds || !g) return;
	for (unsigned eng = 0; eng < 2u; eng++) {
		for (unsigned bi = 0; bi < g->band_count[eng]; bi++)
			nds_g2d_render_band_sw(nds, g, eng, &g->bands[eng][bi], g->out_fb[eng]);
	}
}

const uint16_t *nds_g2d_top_fb(const bb_nds *nds, const nds_g2d *g)
{
	return (nds->powcnt1 & (1u << 15)) ? g->out_fb[0] : g->out_fb[1];
}

const uint16_t *nds_g2d_bottom_fb(const bb_nds *nds, const nds_g2d *g)
{
	return (nds->powcnt1 & (1u << 15)) ? g->out_fb[1] : g->out_fb[0];
}
