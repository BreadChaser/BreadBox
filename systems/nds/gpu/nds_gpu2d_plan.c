/* Nintendo DS M4 GPU 2D planner: scanline capture, mid-frame hazard flush, static band grouping,
 * and dirty-cached BG layer & OAM sprite surface decoding. GPL-2.0-or-later. */
#include <stdlib.h>
#include <string.h>
#include "nds_gpu2d.h"

static const uint8_t g2d_obj_w[3][4] = { {8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32} };
static const uint8_t g2d_obj_h[3][4] = { {8, 16, 32, 64}, {8, 8, 16, 32},   {16, 32, 32, 64} };

static inline uint16_t bg_pal_std(const bb_nds *nds, unsigned eng, unsigned idx)
{
	return nds_rd16(nds->palette + eng * 0x400u + (idx & 0xFFu) * 2u);
}

static bool ensure_px_buf(uint16_t **buf, size_t *cap, size_t need)
{
	if (need <= *cap) return true;
	uint16_t *p = realloc(*buf, need * sizeof(uint16_t));
	if (!p) return false;
	*buf = p;
	*cap = need;
	return true;
}

/* ---- Scanline snapshot capture & mid-frame memory write hazard flush ------- */
static void capture_line_state(const bb_nds *nds, unsigned eng, nds_g2d_line *ln)
{
	const nds_ppu_engine *p = &nds->ppu[eng];
	ln->powcnt1 = nds->powcnt1;
	ln->dispcnt = p->dispcnt;
	memcpy(ln->bgcnt, p->bgcnt, sizeof(ln->bgcnt));
	memcpy(ln->bghofs, p->bghofs, sizeof(ln->bghofs));
	memcpy(ln->bgvofs, p->bgvofs, sizeof(ln->bgvofs));
	memcpy(ln->bgpa, p->bgpa, sizeof(ln->bgpa));
	memcpy(ln->bgpb, p->bgpb, sizeof(ln->bgpb));
	memcpy(ln->bgpc, p->bgpc, sizeof(ln->bgpc));
	memcpy(ln->bgpd, p->bgpd, sizeof(ln->bgpd));
	memcpy(ln->ref_x, p->ref_x, sizeof(ln->ref_x));
	memcpy(ln->ref_y, p->ref_y, sizeof(ln->ref_y));
	memcpy(ln->ref_x_mos, p->ref_x_mos, sizeof(ln->ref_x_mos));
	memcpy(ln->ref_y_mos, p->ref_y_mos, sizeof(ln->ref_y_mos));
	memcpy(ln->winh, p->winh, sizeof(ln->winh));
	memcpy(ln->winv, p->winv, sizeof(ln->winv));
	ln->winin = p->winin;
	ln->winout = p->winout;
	ln->mosaic = p->mosaic;
	ln->bldcnt = p->bldcnt;
	ln->bldalpha = p->bldalpha;
	ln->bldy = p->bldy;
	ln->master_bright = p->master_bright;
	ln->backdrop = bg_pal_std(nds, eng, 0);
	ln->cpu_done = false;
}

static void g2d_on_hblank(bb_nds *nds, unsigned y)
{
	nds_g2d *g = (nds_g2d *)nds->gpu2d_ctx;
	if (!g || y >= BB_NDS_SCREEN_H) return;
	if (y == 0) g->frame_prepared = false;
	for (unsigned eng = 0; eng < 2u; eng++) {
		if (y == 0) {
			g->captured_y[eng] = 0;
			g->line_has_prev[eng] = false;
		}
		nds_ppu_engine *p = &nds->ppu[eng];
		bool pow_on = (nds->powcnt1 & 1u) && (nds->powcnt1 & (eng == 0 ? (1u << 1) : (1u << 9)));
		unsigned disp_mode = (p->dispcnt >> 16) & 3u;
		bool active_2d = pow_on && !(p->dispcnt & (1u << 7)) && disp_mode == 1u;
		unsigned mv = ((p->mosaic >> 4) & 0xFu) + 1u;
		if (active_2d && (y % mv) == 0u) {
			for (unsigned i = 0; i < 2u; i++) {
				p->ref_x_mos[i] = p->ref_x[i];
				p->ref_y_mos[i] = p->ref_y[i];
			}
		}
		bool mos_aff = (p->mosaic & 0xF0u) != 0u
		            && (((p->bgcnt[2] | p->bgcnt[3]) & (1u << 6)) != 0u);
		bool linear_ok = active_2d ? !mos_aff
		                           : (p->bgpb[0] == 0 && p->bgpd[0] == 0 && p->bgpb[1] == 0 && p->bgpd[1] == 0);
		if (g->line_has_prev[eng] && !(eng == 0u && nds->capture_active)
		    && nds->ppu_ver[eng] == g->last_ppu_ver[eng]
		    && nds->pal_ver[eng] == g->last_pal_ver[eng] && linear_ok) {
			g->line_same[eng][y] = true;
			g->lines[eng][y].cpu_done = false;
			g->captured_y[eng] = y + 1u;
		} else {
			capture_line_state(nds, eng, &g->lines[eng][y]);
			g->line_same[eng][y] = false;
			g->captured_y[eng] = y + 1u;
			/* If Display Capture is active on Engine A, render line y immediately into VRAM! */
			if (eng == 0u && nds->capture_active) {
				nds_ppu_render_engine_line(nds, 0, y, false);
				nds_ppu_capture_line(nds, y);
				memcpy(g->out_fb[0] + y * BB_NDS_SCREEN_W, nds->ppu[0].fb + y * BB_NDS_SCREEN_W,
				       BB_NDS_SCREEN_W * sizeof(uint16_t));
				g->lines[0][y].cpu_done = true;
				g->line_has_prev[eng] = false;
			} else {
				g->line_has_prev[eng] = true;
				g->last_ppu_ver[eng] = nds->ppu_ver[eng];
				g->last_pal_ver[eng] = nds->pal_ver[eng];
			}
		}

		/* Advance internal affine ref coords on active Mode 1 lines (matches nds_ppu.c). */
		if (active_2d) {
			for (unsigned i = 0; i < 2u; i++) {
				p->ref_x[i] += p->bgpb[i];
				p->ref_y[i] += p->bgpd[i];
			}
		}
	}
	/* Prepare bands & dirty-cached BG/OBJ surfaces at end of visible display (y == 191),
	 * BEFORE VBlank (y == 192) allows guest code to overwrite OAM/Palette/VRAM for the next frame! */
	if (y == BB_NDS_SCREEN_H - 1u)
		nds_g2d_prepare_frame(nds, g);
}

static void materialize_lines(nds_g2d *g, unsigned eng, unsigned y1)
{
	unsigned anchor = 0;
	for (unsigned y = 0; y < y1; y++) {
		if (!g->line_same[eng][y]) {
			anchor = y;
			continue;
		}
		const nds_g2d_line *src = &g->lines[eng][anchor];
		nds_g2d_line *dst = &g->lines[eng][y];
		bool was_done = dst->cpu_done;
		*dst = *src;
		dst->cpu_done = was_done;
		bool pow_on = (src->powcnt1 & 1u) && (src->powcnt1 & (eng == 0 ? (1u << 1) : (1u << 9)));
		bool act = pow_on && !(src->dispcnt & (1u << 7)) && (((src->dispcnt >> 16) & 3u) == 1u);
		if (act) {
			int32_t dy = (int32_t)(y - anchor);
			for (unsigned i = 0; i < 2u; i++) {
				dst->ref_x[i] = src->ref_x[i] + dy * src->bgpb[i];
				dst->ref_y[i] = src->ref_y[i] + dy * src->bgpd[i];
				dst->ref_x_mos[i] = dst->ref_x[i];
				dst->ref_y_mos[i] = dst->ref_y[i];
			}
		}
		g->line_same[eng][y] = false;
	}
}

static void render_lines_cpu(bb_nds *nds, nds_g2d *g, unsigned eng, unsigned y0, unsigned y1)
{
	materialize_lines(g, eng, y1);
	nds_ppu_engine *p = &nds->ppu[eng];
	nds_g2d_line saved;
	capture_line_state(nds, eng, &saved);
	uint16_t saved_pow = nds->powcnt1;

	for (unsigned y = y0; y < y1; y++) {
		nds_g2d_line *ln = &g->lines[eng][y];
		if (ln->cpu_done) continue;
		nds->powcnt1 = ln->powcnt1;
		p->dispcnt = ln->dispcnt;
		memcpy(p->bgcnt, ln->bgcnt, sizeof(p->bgcnt));
		memcpy(p->bghofs, ln->bghofs, sizeof(p->bghofs));
		memcpy(p->bgvofs, ln->bgvofs, sizeof(p->bgvofs));
		memcpy(p->bgpa, ln->bgpa, sizeof(p->bgpa));
		memcpy(p->bgpb, ln->bgpb, sizeof(p->bgpb));
		memcpy(p->bgpc, ln->bgpc, sizeof(p->bgpc));
		memcpy(p->bgpd, ln->bgpd, sizeof(p->bgpd));
		memcpy(p->ref_x, ln->ref_x, sizeof(p->ref_x));
		memcpy(p->ref_y, ln->ref_y, sizeof(p->ref_y));
		memcpy(p->ref_x_mos, ln->ref_x_mos, sizeof(p->ref_x_mos));
		memcpy(p->ref_y_mos, ln->ref_y_mos, sizeof(p->ref_y_mos));
		memcpy(p->winh, ln->winh, sizeof(p->winh));
		memcpy(p->winv, ln->winv, sizeof(p->winv));
		p->winin = ln->winin;
		p->winout = ln->winout;
		p->mosaic = ln->mosaic;
		p->bldcnt = ln->bldcnt;
		p->bldalpha = ln->bldalpha;
		p->bldy = ln->bldy;
		p->master_bright = ln->master_bright;
		nds_ppu_render_engine_line(nds, eng, y, false);
		ln->cpu_done = true;
	}

	nds->powcnt1 = saved_pow;
	p->dispcnt = saved.dispcnt;
	memcpy(p->bgcnt, saved.bgcnt, sizeof(p->bgcnt));
	memcpy(p->bghofs, saved.bghofs, sizeof(p->bghofs));
	memcpy(p->bgvofs, saved.bgvofs, sizeof(p->bgvofs));
	memcpy(p->bgpa, saved.bgpa, sizeof(p->bgpa));
	memcpy(p->bgpb, saved.bgpb, sizeof(p->bgpb));
	memcpy(p->bgpc, saved.bgpc, sizeof(p->bgpc));
	memcpy(p->bgpd, saved.bgpd, sizeof(p->bgpd));
	memcpy(p->ref_x, saved.ref_x, sizeof(p->ref_x));
	memcpy(p->ref_y, saved.ref_y, sizeof(p->ref_y));
	memcpy(p->ref_x_mos, saved.ref_x_mos, sizeof(p->ref_x_mos));
	memcpy(p->ref_y_mos, saved.ref_y_mos, sizeof(p->ref_y_mos));
	memcpy(p->winh, saved.winh, sizeof(p->winh));
	memcpy(p->winv, saved.winv, sizeof(p->winv));
	p->winin = saved.winin;
	p->winout = saved.winout;
	p->mosaic = saved.mosaic;
	p->bldcnt = saved.bldcnt;
	p->bldalpha = saved.bldalpha;
	p->bldy = saved.bldy;
	p->master_bright = saved.master_bright;
}

static void g2d_on_midframe_write(bb_nds *nds, unsigned eng_mask)
{
	nds_g2d *g = (nds_g2d *)nds->gpu2d_ctx;
	if (!g) return;
	for (unsigned eng = 0; eng < 2u; eng++) {
		if (!(eng_mask & (1u << eng))) continue;
		unsigned n = g->captured_y[eng];
		if (n == 0) continue;
		bool any = false;
		for (unsigned y = 0; y < n; y++) {
			if (!g->lines[eng][y].cpu_done) { any = true; break; }
		}
		if (any) {
			render_lines_cpu(nds, g, eng, 0u, n);
			g->line_has_prev[eng] = false;
		}
	}
}

/* ---- Static-span band grouping --------------------------------------------- */
static bool line_continues_band(const nds_g2d_band *b, const nds_g2d_line *ln, unsigned dy)
{
	if (b->cpu_fallback != ln->cpu_done) return false;
	if (b->cpu_fallback) return true;
	const nds_g2d_line *s = &b->st;
	if (s->powcnt1 != ln->powcnt1 || s->dispcnt != ln->dispcnt || s->backdrop != ln->backdrop) return false;
	if (s->winin != ln->winin || s->winout != ln->winout || s->mosaic != ln->mosaic) return false;
	if (s->bldcnt != ln->bldcnt || s->bldalpha != ln->bldalpha || s->bldy != ln->bldy) return false;
	if (s->master_bright != ln->master_bright) return false;
	if (memcmp(s->bgcnt, ln->bgcnt, sizeof(s->bgcnt)) != 0) return false;
	if (memcmp(s->bghofs, ln->bghofs, sizeof(s->bghofs)) != 0) return false;
	if (memcmp(s->bgvofs, ln->bgvofs, sizeof(s->bgvofs)) != 0) return false;
	if (memcmp(s->winh, ln->winh, sizeof(s->winh)) != 0) return false;
	if (memcmp(s->winv, ln->winv, sizeof(s->winv)) != 0) return false;
	if (memcmp(s->bgpa, ln->bgpa, sizeof(s->bgpa)) != 0 || memcmp(s->bgpb, ln->bgpb, sizeof(s->bgpb)) != 0
	    || memcmp(s->bgpc, ln->bgpc, sizeof(s->bgpc)) != 0 || memcmp(s->bgpd, ln->bgpd, sizeof(s->bgpd)) != 0)
		return false;
	for (unsigned i = 0; i < 2u; i++) {
		if (ln->ref_x[i] != s->ref_x[i] + (int32_t)dy * s->bgpb[i]) return false;
		if (ln->ref_y[i] != s->ref_y[i] + (int32_t)dy * s->bgpd[i]) return false;
		if ((s->bgcnt[2u + i] & (1u << 6)) && (ln->ref_x_mos[i] != s->ref_x_mos[i] || ln->ref_y_mos[i] != s->ref_y_mos[i]))
			return false;
	}
	return true;
}

static bool band_is_pica_native(const nds_g2d *g, unsigned eng, const nds_g2d_band *b, const nds_g2d_obj_cache *oc)
{
	if (b->cpu_fallback) return false;
	const nds_g2d_line *s = &b->st;
	if (eng == 0u && (s->dispcnt & (1u << 3)) && g->has_semi_3d) return false;
	unsigned disp_mode = (s->dispcnt >> 16) & 3u;
	if ((s->dispcnt & (1u << 7)) || disp_mode != 1u) return false;
	if (((s->master_bright >> 14) & 3u) != 0u && (s->master_bright & 31u) != 0u) return false;
	if (((s->bldcnt >> 6) & 3u) != 0u) return false;
	if (s->dispcnt & 0xE000u) return false; /* windows handled by SW/stencil pass for exact wrapped spans */
	unsigned bg_mode = s->dispcnt & 7u;
	if (bg_mode != 0u) return false;        /* text BGs only on fast PICA quad path; affine/ext use SW UV */
	if (s->mosaic & 0xFFu) {
		for (unsigned bg = 0; bg < 4u; bg++) {
			if ((s->dispcnt & (1u << (8u + bg))) && (s->bgcnt[bg] & (1u << 6)))
				return false;
		}
	}
	if (s->dispcnt & (1u << 12)) {
		bool omos = (s->mosaic & 0xFF00u) != 0;
		for (unsigned i = 0; i < oc->count; i++) {
			const nds_g2d_sprite *sp = &oc->sprites[i];
			if ((int)sp->sy + (int)sp->bh <= (int)b->y0 || (int)sp->sy >= (int)b->y1)
				continue;
			if (sp->affine || sp->mode == 1u || sp->mode == 2u || (omos && sp->mosaic))
				return false;
		}
	}
	return true;
}

static void build_bands(nds_g2d *g, unsigned eng)
{
	unsigned bc = 0;
	for (unsigned y = 0; y < BB_NDS_SCREEN_H; y++) {
		if (g->line_same[eng][y] && bc > 0) {
			g->bands[eng][bc - 1u].y1 = (uint16_t)(y + 1u);
			continue;
		}
		const nds_g2d_line *ln = &g->lines[eng][y];
		if (bc > 0 && line_continues_band(&g->bands[eng][bc - 1u], ln, y - g->bands[eng][bc - 1u].y0)) {
			g->bands[eng][bc - 1u].y1 = (uint16_t)(y + 1u);
		} else {
			nds_g2d_band *b = &g->bands[eng][bc++];
			b->st = *ln;
			b->y0 = (uint16_t)y;
			b->y1 = (uint16_t)(y + 1u);
			b->cpu_fallback = ln->cpu_done;
			b->pica_native = false;
		}
	}
	g->band_count[eng] = bc;
}

/* ---- Dirty-cached BG layer surface decoders -------------------------------- */
static bool decode_bg_text(const bb_nds *nds, unsigned eng, unsigned bg, const nds_g2d_line *s, nds_g2d_bg_tex *t)
{
	uint16_t cnt = s->bgcnt[bg];
	unsigned space = eng;
	uint32_t char_base = ((uint32_t)((cnt >> 2) & 0xFu) * 0x4000u)
	                   + (eng == 0 ? ((s->dispcnt >> 24) & 7u) * 0x10000u : 0u);
	uint32_t scr_base  = ((uint32_t)((cnt >> 8) & 0x1Fu) * 0x800u)
	                   + (eng == 0 ? ((s->dispcnt >> 27) & 7u) * 0x10000u : 0u);
	unsigned sz = (cnt >> 14) & 3u;
	unsigned w = (sz & 1u) ? 512u : 256u;
	unsigned h = (sz & 2u) ? 512u : 256u;
	bool is8 = (cnt & (1u << 7)) != 0;
	bool extpal = is8 && ((s->dispcnt & (1u << 30)) != 0);
	unsigned slot = (bg < 2u && (cnt & (1u << 13))) ? (bg + 2u) : bg;

	if (!ensure_px_buf(&t->pixels, &t->cap_px, (size_t)w * h)) return false;
	t->w = (uint16_t)w;
	t->h = (uint16_t)h;
	t->is_affine = false;
	t->is_ext = false;
	t->wrap = true;

	for (unsigned ty_m = 0; ty_m < (h >> 3); ty_m++) {
		unsigned row_blk = ((ty_m >> 5) & 1u) * (w == 512u ? 2u : 1u);
		for (unsigned tx_m = 0; tx_m < (w >> 3); tx_m++) {
			unsigned blk = row_blk + ((tx_m >> 5) & 1u);
			uint32_t map_off = scr_base + blk * 0x800u + ((ty_m & 31u) * 32u + (tx_m & 31u)) * 2u;
			uint16_t entry = nds_vram_ppu_read16(&nds->vram, space, map_off);
			unsigned tile = entry & 0x3FFu;
			bool hf = (entry & (1u << 10)) != 0, vf = (entry & (1u << 11)) != 0;
			unsigned pb = (entry >> 12) & 0xFu;

			for (unsigned py = 0; py < 8u; py++) {
				unsigned sty = vf ? (7u - py) : py;
				uint16_t *dst = t->pixels + (ty_m * 8u + py) * w + tx_m * 8u;
				for (unsigned px = 0; px < 8u; px++) {
					unsigned stx = hf ? (7u - px) : px;
					if (is8) {
						uint8_t idx = nds_vram_ppu_read8(&nds->vram, space, char_base + tile * 64u + sty * 8u + stx);
						if (idx) {
							uint16_t c = extpal ? nds_vram_extpal_bg(&nds->vram, eng, slot, pb * 256u + idx)
							                    : bg_pal_std(nds, eng, idx);
							dst[px] = (uint16_t)(0x8000u | (c & 0x7FFFu));
						} else dst[px] = 0;
					} else {
						uint8_t b = nds_vram_ppu_read8(&nds->vram, space, char_base + tile * 32u + sty * 4u + (stx >> 1));
						unsigned idx = (stx & 1u) ? (b >> 4) : (b & 0xFu);
						dst[px] = idx ? (uint16_t)(0x8000u | (bg_pal_std(nds, eng, pb * 16u + idx) & 0x7FFFu)) : 0;
					}
				}
			}
		}
	}
	return true;
}

static bool decode_bg_affine(const bb_nds *nds, unsigned eng, unsigned bg, bool extended,
                             const nds_g2d_line *s, nds_g2d_bg_tex *t)
{
	uint16_t cnt = s->bgcnt[bg];
	unsigned space = eng;
	unsigned sz = (cnt >> 14) & 3u;
	bool is_bmp = extended && ((cnt & (1u << 7)) != 0);
	bool is_direct = is_bmp && ((cnt & (1u << 2)) != 0);
	unsigned w, h;
	if (is_bmp) {
		static const uint16_t bw[4] = {128, 256, 512, 512}, bh[4] = {128, 256, 256, 512};
		w = bw[sz]; h = bh[sz];
	} else {
		w = h = 128u << sz;
	}
	uint32_t char_base = ((uint32_t)((cnt >> 2) & 0xFu) * 0x4000u)
	                   + (eng == 0 ? ((s->dispcnt >> 24) & 7u) * 0x10000u : 0u);
	uint32_t scr_base = is_bmp ? ((uint32_t)((cnt >> 8) & 0x1Fu) * 0x4000u)
	                           : (((uint32_t)((cnt >> 8) & 0x1Fu) * 0x800u)
	                              + (eng == 0 ? ((s->dispcnt >> 27) & 7u) * 0x10000u : 0u));
	bool extpal = extended && !is_bmp && ((s->dispcnt & (1u << 30)) != 0);

	if (!ensure_px_buf(&t->pixels, &t->cap_px, (size_t)w * h)) return false;
	t->w = (uint16_t)w;
	t->h = (uint16_t)h;
	t->is_affine = true;
	t->is_ext = extended;
	t->wrap = (cnt & (1u << 13)) != 0;

	if (is_direct) {
		for (unsigned i = 0; i < w * h; i++) {
			uint16_t c = nds_vram_ppu_read16(&nds->vram, space, scr_base + i * 2u);
			t->pixels[i] = (c & 0x8000u) ? c : 0;
		}
	} else if (is_bmp) {
		for (unsigned i = 0; i < w * h; i++) {
			uint8_t idx = nds_vram_ppu_read8(&nds->vram, space, scr_base + i);
			t->pixels[i] = idx ? (uint16_t)(0x8000u | (bg_pal_std(nds, eng, idx) & 0x7FFFu)) : 0;
		}
	} else if (extended) {
		for (unsigned ty_m = 0; ty_m < (h >> 3); ty_m++) {
			for (unsigned tx_m = 0; tx_m < (w >> 3); tx_m++) {
				uint16_t entry = nds_vram_ppu_read16(&nds->vram, space, scr_base + (ty_m * (w >> 3) + tx_m) * 2u);
				unsigned tile = entry & 0x3FFu, pb = (entry >> 12) & 0xFu;
				bool hf = (entry & (1u << 10)) != 0, vf = (entry & (1u << 11)) != 0;
				for (unsigned py = 0; py < 8u; py++) {
					unsigned sty = vf ? (7u - py) : py;
					uint16_t *dst = t->pixels + (ty_m * 8u + py) * w + tx_m * 8u;
					for (unsigned px = 0; px < 8u; px++) {
						unsigned stx = hf ? (7u - px) : px;
						uint8_t idx = nds_vram_ppu_read8(&nds->vram, space, char_base + tile * 64u + sty * 8u + stx);
						if (idx) {
							uint16_t c = extpal ? nds_vram_extpal_bg(&nds->vram, eng, bg, pb * 256u + idx)
							                    : bg_pal_std(nds, eng, idx);
							dst[px] = (uint16_t)(0x8000u | (c & 0x7FFFu));
						} else dst[px] = 0;
					}
				}
			}
		}
	} else {
		for (unsigned ty_m = 0; ty_m < (h >> 3); ty_m++) {
			for (unsigned tx_m = 0; tx_m < (w >> 3); tx_m++) {
				uint8_t tile = nds_vram_ppu_read8(&nds->vram, space, scr_base + ty_m * (w >> 3) + tx_m);
				for (unsigned py = 0; py < 8u; py++) {
					uint16_t *dst = t->pixels + (ty_m * 8u + py) * w + tx_m * 8u;
					for (unsigned px = 0; px < 8u; px++) {
						uint8_t idx = nds_vram_ppu_read8(&nds->vram, space, char_base + (uint32_t)tile * 64u + py * 8u + px);
						dst[px] = idx ? (uint16_t)(0x8000u | (bg_pal_std(nds, eng, idx) & 0x7FFFu)) : 0;
					}
				}
			}
		}
	}
	return true;
}

static bool refresh_bg3d_tex(const bb_nds *nds, nds_g2d *g, nds_g2d_bg_tex *t)
{
	uint32_t fv = nds->gpu3d ? nds->gpu3d->frame_ver : 0u;
	uint32_t pv = nds->ppu_ver[0];
	if (nds->gpu3d_hw_ready) {
		g->has_semi_3d = false;
		t->w = 512u; t->h = 256u;
		t->is_affine = false; t->is_ext = false; t->wrap = true;
		t->valid = true; t->bg_mode = 0xFEu;
		t->vram_ver = fv; t->pal_ver = pv;
		g->stats.bg_hits++;
		return true;
	}
	if (t->valid && t->bg_mode == 0xFEu && t->vram_ver == fv && t->pal_ver == pv) {
		g->stats.bg_hits++;
		return true;
	}
	if (!ensure_px_buf(&t->pixels, &t->cap_px, 512u * 256u)) {
		t->valid = false;
		return false;
	}
	memset(t->pixels, 0, 512u * 256u * sizeof(uint16_t));
	bool has_semi = false;
	if (nds->gpu3d) {
		for (unsigned y = 0; y < BB_NDS_SCREEN_H; y++) {
			uint16_t *dst = t->pixels + y * 512u;
			const uint16_t *crow = nds->gpu3d->color + y * BB_NDS_SCREEN_W;
			const uint8_t  *arow = nds->gpu3d->alpha + y * BB_NDS_SCREEN_W;
			for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) {
				if (arow[x] > 0u) {
					dst[x] = (uint16_t)(0x8000u | (crow[x] & 0x7FFFu));
					if (arow[x] < 31u) has_semi = true;
				}
			}
		}
	}
	g->has_semi_3d = has_semi;
	t->w = 512u;
	t->h = 256u;
	t->is_affine = false;
	t->is_ext = false;
	t->wrap = true;
	t->valid = true;
	t->bg_mode = 0xFEu;
	t->vram_ver = fv;
	t->pal_ver = pv;
	t->tex_gen++;
	g->stats.bg_rebuilds++;
	return true;
}

static bool refresh_bg_tex(const bb_nds *nds, nds_g2d *g, unsigned eng, unsigned bg, const nds_g2d_line *s)
{
	unsigned bg_mode = s->dispcnt & 7u;
	if (eng == 0 && bg == 0 && (s->dispcnt & (1u << 3)))
		return refresh_bg3d_tex(nds, g, &g->bg_tex[0][0]);
	if (bg_mode == 6u) return true;

	uint32_t dc_key = (s->dispcnt & 0x7F000007u);
	uint16_t cnt_key = (uint16_t)(s->bgcnt[bg] & ~0x0043u);
	uint32_t vv = nds_vram_space_ver(&nds->vram, eng);
	uint32_t pv = nds->pal_ver[eng];
	uint32_t ev = (s->dispcnt & (1u << 30)) ? nds_vram_extpal_ver(&nds->vram, eng, false) : 0u;
	nds_g2d_bg_tex *t = &g->bg_tex[eng][bg];

	if (t->valid && t->bg_mode == bg_mode && t->bgcnt == cnt_key && t->dispcnt_key == dc_key
	    && t->vram_ver == vv && t->pal_ver == pv && t->extpal_ver == ev) {
		g->stats.bg_hits++;
		return true;
	}

	bool is_aff = (bg == 3u && (bg_mode == 1u || bg_mode == 2u)) || (bg == 2u && (bg_mode == 2u || bg_mode == 4u));
	bool is_ext = (bg == 3u && (bg_mode >= 3u && bg_mode <= 5u)) || (bg == 2u && bg_mode == 5u);
	bool ok;
	if (is_ext) ok = decode_bg_affine(nds, eng, bg, true, s, t);
	else if (is_aff) ok = decode_bg_affine(nds, eng, bg, false, s, t);
	else ok = decode_bg_text(nds, eng, bg, s, t);
	if (!ok) {
		t->valid = false;
		return false;
	}

	t->valid = true;
	t->bg_mode = (uint8_t)bg_mode;
	t->bgcnt = cnt_key;
	t->dispcnt_key = dc_key;
	t->vram_ver = vv;
	t->pal_ver = pv;
	t->extpal_ver = ev;
	t->tex_gen++;
	g->stats.bg_rebuilds++;
	return true;
}

static bool refresh_lcdc_tex(const bb_nds *nds, nds_g2d *g, const nds_g2d_line *s)
{
	uint32_t bank_sel = (s->dispcnt >> 18) & 3u;
	uint32_t vv = nds_vram_space_ver(&nds->vram, 4);
	nds_g2d_bg_tex *t = &g->lcdc_tex;
	if (t->valid && t->dispcnt_key == bank_sel && t->vram_ver == vv) {
		g->stats.bg_hits++;
		return true;
	}
	if (!ensure_px_buf(&t->pixels, &t->cap_px, BB_NDS_SCREEN_W * BB_NDS_SCREEN_H)) {
		t->valid = false;
		return false;
	}
	uint32_t base = bank_sel * 0x20000u;
	for (unsigned i = 0; i < BB_NDS_SCREEN_W * BB_NDS_SCREEN_H; i++)
		t->pixels[i] = (uint16_t)(0x8000u | (nds_vram_ppu_read16(&nds->vram, 4, base + i * 2u) & 0x7FFFu));
	t->w = BB_NDS_SCREEN_W;
	t->h = BB_NDS_SCREEN_H;
	t->valid = true;
	t->dispcnt_key = bank_sel;
	t->vram_ver = vv;
	t->tex_gen++;
	g->stats.bg_rebuilds++;
	return true;
}

/* ---- Dirty-cached OAM sprite atlas decoder --------------------------------- */
static bool refresh_obj_cache(const bb_nds *nds, nds_g2d *g, unsigned eng, const nds_g2d_line *s)
{
	uint32_t dc_key = s->dispcnt & 0x80700070u;
	uint32_t ov = nds->oam_ver[eng];
	uint32_t vv = nds_vram_space_ver(&nds->vram, 2u + eng);
	uint32_t pv = nds->pal_ver[eng];
	uint32_t ev = (s->dispcnt & (1u << 31)) ? nds_vram_extpal_ver(&nds->vram, eng, true) : 0u;
	nds_g2d_obj_cache *oc = &g->obj[eng];

	if (oc->valid && oc->dispcnt_key == dc_key && oc->oam_ver == ov
	    && oc->vram_ver == vv && oc->pal_ver == pv && oc->extpal_ver == ev) {
		g->stats.obj_hits++;
		return true;
	}

	const uint8_t *oam = nds->oam + eng * 0x400u;
	const uint8_t *pal = nds->palette + eng * 0x400u + 0x200u;
	unsigned obj_space = 2u + eng;
	bool map1d = (s->dispcnt & (1u << 4)) != 0;
	unsigned bound = 32u << ((s->dispcnt >> 20) & (eng == 0 ? 3u : 1u));
	if (eng == 1 && ((s->dispcnt >> 20) & 3u) == 2u) bound = 128u;
	bool extpal = (s->dispcnt & (1u << 31)) != 0;

	oc->count = 0;
	oc->has_semi = false;
	oc->pool_used = 0;

	for (unsigned i = 0; i < 128u; i++) {
		uint16_t a0 = nds_rd16(oam + i * 8u + 0u);
		uint16_t a1 = nds_rd16(oam + i * 8u + 2u);
		uint16_t a2 = nds_rd16(oam + i * 8u + 4u);
		bool affine = (a0 & (1u << 8)) != 0, dbl = (a0 & (1u << 9)) != 0;
		if (!affine && dbl) continue;
		unsigned shape = (a0 >> 14) & 3u, size = (a1 >> 14) & 3u;
		if (shape >= 3u) continue;
		unsigned mode = (a0 >> 10) & 3u;
		unsigned pal_bank = (a2 >> 12) & 0xFu;
		if (mode == 3u && pal_bank == 0u) continue;

		unsigned w = g2d_obj_w[shape][size], h = g2d_obj_h[shape][size];
		if (!ensure_px_buf(&oc->pool, &oc->pool_cap, oc->pool_used + (size_t)w * h)) {
			oc->valid = false;
			oc->count = 0;
			oc->pool_used = 0;
			return false;
		}

		nds_g2d_sprite *sp = &oc->sprites[oc->count++];
		int sy = a0 & 0xFFu; if (sy >= 192) sy -= 256;
		int sx = a1 & 0x1FFu; if (sx >= 256) sx -= 512;
		sp->sx = (int16_t)sx; sp->sy = (int16_t)sy;
		sp->w = (uint8_t)w; sp->h = (uint8_t)h;
		sp->bw = (uint8_t)((affine && dbl) ? w * 2u : w);
		sp->bh = (uint8_t)((affine && dbl) ? h * 2u : h);
		sp->prio = (uint8_t)((a2 >> 10) & 3u);
		sp->mode = (uint8_t)mode;
		if (mode == 1u) oc->has_semi = true;
		sp->affine = affine;
		sp->hflip = !affine && ((a1 & (1u << 12)) != 0);
		sp->vflip = !affine && ((a1 & (1u << 13)) != 0);
		sp->mosaic = (a0 & (1u << 12)) != 0;
		if (affine) {
			unsigned mat = (a1 >> 9) & 31u;
			sp->pa = (int16_t)nds_rd16(oam + mat * 32u + 6u);
			sp->pb = (int16_t)nds_rd16(oam + mat * 32u + 14u);
			sp->pc = (int16_t)nds_rd16(oam + mat * 32u + 22u);
			sp->pd = (int16_t)nds_rd16(oam + mat * 32u + 30u);
		} else {
			sp->pa = 256; sp->pb = 0; sp->pc = 0; sp->pd = 256;
		}
		sp->pix_off = (uint32_t)oc->pool_used;
		uint16_t *dst = oc->pool + oc->pool_used;
		oc->pool_used += (size_t)w * h;

		bool is8 = (a0 & (1u << 13)) != 0;
		unsigned tile_name = a2 & 0x3FFu;
		for (unsigned ty = 0; ty < h; ty++) {
			for (unsigned tx = 0; tx < w; tx++) {
				uint16_t out = 0;
				if (mode == 3u) {
					bool b1d = (s->dispcnt & (1u << 6)) != 0;
					uint32_t addr;
					if (b1d) {
						unsigned bstep = (eng == 0 && (s->dispcnt & (1u << 22))) ? 256u : 128u;
						addr = tile_name * bstep + (ty * w + tx) * 2u;
					} else {
						unsigned stride = (s->dispcnt & (1u << 5)) ? 256u : 128u;
						unsigned bx = (tile_name & ((stride >> 3) - 1u)) * 8u;
						unsigned by = (tile_name / (stride >> 3)) * 8u;
						addr = ((by + ty) * stride + (bx + tx)) * 2u;
					}
					uint16_t c = nds_vram_ppu_read16(&nds->vram, obj_space, addr);
					if (c & 0x8000u) out = c;
				} else if (is8) {
					uint32_t base = map1d ? (tile_name * bound + ((ty >> 3) * (w >> 3) + (tx >> 3)) * 64u)
					                      : ((tile_name & ~1u) * 32u + (ty >> 3) * 1024u + (tx >> 3) * 64u);
					uint8_t idx = nds_vram_ppu_read8(&nds->vram, obj_space, base + (ty & 7u) * 8u + (tx & 7u));
					if (idx) {
						uint16_t c = extpal ? nds_vram_extpal_obj(&nds->vram, eng, pal_bank * 256u + idx)
						                    : nds_rd16(pal + idx * 2u);
						out = (uint16_t)(0x8000u | (c & 0x7FFFu));
					}
				} else {
					uint32_t base = map1d ? (tile_name * bound + ((ty >> 3) * (w >> 3) + (tx >> 3)) * 32u)
					                      : (tile_name * 32u + (ty >> 3) * 1024u + (tx >> 3) * 32u);
					uint8_t b = nds_vram_ppu_read8(&nds->vram, obj_space, base + (ty & 7u) * 4u + ((tx & 7u) >> 1));
					unsigned idx = (tx & 1u) ? (b >> 4) : (b & 0xFu);
					if (idx) out = (uint16_t)(0x8000u | (nds_rd16(pal + (pal_bank * 16u + idx) * 2u) & 0x7FFFu));
				}
				dst[ty * w + tx] = out;
			}
		}
	}

	oc->valid = true;
	oc->dispcnt_key = dc_key;
	oc->oam_ver = ov;
	oc->vram_ver = vv;
	oc->pal_ver = pv;
	oc->extpal_ver = ev;
	oc->tex_gen++;
	g->stats.obj_rebuilds++;
	return true;
}

/* ---- Public lifecycle & frame preparation ---------------------------------- */
nds_g2d *nds_g2d_create(bb_nds *nds)
{
	if (!nds) return NULL;
	nds_g2d *g = calloc(1, sizeof(*g));
	if (!g) return NULL;
	nds->gpu2d_ctx = g;
	nds->gpu2d_on_hblank = g2d_on_hblank;
	nds->gpu2d_on_midframe_write = g2d_on_midframe_write;
	nds->gpu2d_defer = true;
	return g;
}

void nds_g2d_reset(nds_g2d *g)
{
	if (!g) return;
	for (unsigned e = 0; e < 2u; e++) {
		g->captured_y[e] = 0;
		g->band_count[e] = 0;
		g->obj[e].valid = false;
		for (unsigned b = 0; b < 4u; b++) g->bg_tex[e][b].valid = false;
	}
	g->lcdc_tex.valid = false;
	memset(&g->stats, 0, sizeof(g->stats));
}

void nds_g2d_destroy(bb_nds *nds, nds_g2d *g)
{
	if (nds && nds->gpu2d_ctx == g) {
		nds->gpu2d_defer = false;
		nds->gpu2d_ctx = NULL;
		nds->gpu2d_on_hblank = NULL;
		nds->gpu2d_on_midframe_write = NULL;
	}
	if (!g) return;
	for (unsigned e = 0; e < 2u; e++) {
		for (unsigned b = 0; b < 4u; b++) free(g->bg_tex[e][b].pixels);
		free(g->obj[e].pool);
	}
	free(g->lcdc_tex.pixels);
	free(g);
}

void nds_g2d_prepare_frame(bb_nds *nds, nds_g2d *g)
{
	if (!nds || !g || g->frame_prepared) return;
	g->frame_prepared = true;
	g->stats.frames++;
	for (unsigned eng = 0; eng < 2u; eng++) {
		build_bands(g, eng);
		bool bg_done[4] = {false, false, false, false};
		uint16_t bg_cnt_key[4] = {0};
		uint32_t bg_dc_key[4] = {0};
		bool obj_done = false, lcdc_done = false;
		uint32_t obj_dc_key = 0, lcdc_key = 0;

		for (unsigned bi = 0; bi < g->band_count[eng]; bi++) {
			nds_g2d_band *b = &g->bands[eng][bi];
			if (b->cpu_fallback) {
				g->stats.cpu_fallback_lines += (uint64_t)(b->y1 - b->y0);
				continue;
			}
			const nds_g2d_line *s = &b->st;
			bool pow_on = (s->powcnt1 & 1u) && (s->powcnt1 & (eng == 0 ? (1u << 1) : (1u << 9)));
			unsigned dm = (s->dispcnt >> 16) & 3u;
			if (!pow_on || (s->dispcnt & (1u << 7)) || dm == 0u || dm == 3u) {
				g->stats.gpu_bands++;
				continue;
			}
			if (dm == 2u && eng == 0) {
				uint32_t lk = (s->dispcnt >> 18) & 3u;
				if ((lcdc_done && lcdc_key != lk) || (!lcdc_done && !refresh_lcdc_tex(nds, g, s))) {
					render_lines_cpu(nds, g, eng, b->y0, b->y1);
					b->cpu_fallback = true;
					g->stats.cpu_fallback_lines += (uint64_t)(b->y1 - b->y0);
					continue;
				}
				if (!lcdc_done) { lcdc_done = true; lcdc_key = lk; }
				g->stats.gpu_bands++;
				continue;
			}
			/* If mid-frame registers changed BG tile/map/mode or OBJ mapping from an earlier band,
			 * or any surface allocation failed, fall back cleanly to the CPU oracle for this band! */
			bool conflict = false;
			unsigned bg_mode = s->dispcnt & 7u;
			for (unsigned bg = 0; bg < 4u; bg++) {
				if (!(s->dispcnt & (1u << (8u + bg)))) continue;
				bool is3d = (eng == 0 && bg == 0 && (s->dispcnt & (1u << 3)));
				if (bg_mode == 6u && !is3d) continue;
				uint16_t ck = is3d ? 0xFFFFu : (uint16_t)(s->bgcnt[bg] & ~0x0043u);
				uint32_t dk = is3d ? 0xFFFFFFFFu : (s->dispcnt & 0x7F000007u);
				if (bg_done[bg] && (bg_cnt_key[bg] != ck || bg_dc_key[bg] != dk))
					conflict = true;
			}
			if ((s->dispcnt & (1u << 12)) && obj_done && obj_dc_key != (s->dispcnt & 0x80700070u))
				conflict = true;
			if (!conflict) {
				for (unsigned bg = 0; bg < 4u; bg++) {
					if (!(s->dispcnt & (1u << (8u + bg)))) continue;
					bool is3d = (eng == 0 && bg == 0 && (s->dispcnt & (1u << 3)));
					if (bg_mode == 6u && !is3d) continue;
					if (!bg_done[bg]) {
						if (!refresh_bg_tex(nds, g, eng, bg, s)) { conflict = true; break; }
						bg_done[bg] = true;
						bg_cnt_key[bg] = is3d ? 0xFFFFu : (uint16_t)(s->bgcnt[bg] & ~0x0043u);
						bg_dc_key[bg] = is3d ? 0xFFFFFFFFu : (s->dispcnt & 0x7F000007u);
					}
				}
			}
			if (!conflict && (s->dispcnt & (1u << 12)) && !obj_done) {
				if (!refresh_obj_cache(nds, g, eng, s)) conflict = true;
				else { obj_done = true; obj_dc_key = s->dispcnt & 0x80700070u; }
			}
			if (conflict) {
				render_lines_cpu(nds, g, eng, b->y0, b->y1);
				b->cpu_fallback = true;
				b->pica_native = false;
				g->stats.cpu_fallback_lines += (uint64_t)(b->y1 - b->y0);
				continue;
			}
			g->stats.gpu_bands++;
			b->pica_native = band_is_pica_native(g, eng, b, &g->obj[eng]);
			if (b->pica_native) g->stats.pica_native_bands++;
		}
	}
}

void nds_g2d_get_stats(const nds_g2d *g, nds_g2d_stats *out)
{
	if (g && out) *out = g->stats;
}
