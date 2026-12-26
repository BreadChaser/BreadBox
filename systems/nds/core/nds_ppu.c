/* Nintendo DS CPU 2D renderer (M3b: reference picture for both engines A and B).
 * GPL-2.0-or-later. Written from GBATEK "DS Video" (DISPCNT, BG modes 0..6, OAM, windows, blending, MASTER_BRIGHT). */
#include <string.h>
#include "nds_internal.h"

/* Layer identifiers (matches BLDCNT target bit positions 0..5). */
enum { LYR_BG0 = 0, LYR_BG1 = 1, LYR_BG2 = 2, LYR_BG3 = 3, LYR_OBJ = 4, LYR_BD = 5 };

typedef struct {
	uint16_t color;     /* BGR555 */
	uint8_t  prio;      /* 0..3, 4=backdrop */
	uint8_t  layer;     /* LYR_* */
	bool     semi;      /* semi-transparent OBJ */
	uint8_t  alpha3d;   /* 1..30 for semi-transparent 3D BG0, else 0 */
} px_sample;

typedef struct {
	uint16_t color[BB_NDS_SCREEN_W];
	uint8_t  prio[BB_NDS_SCREEN_W];
	uint8_t  flags[BB_NDS_SCREEN_W];   /* bit 0: valid, bit 1: semi-transparent, bit 2: obj window */
} obj_line;

static const uint8_t obj_w_tbl[3][4] = { {8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32} };
static const uint8_t obj_h_tbl[3][4] = { {8, 16, 32, 64}, {8, 8, 16, 32},   {16, 32, 32, 64} };

void nds_ppu_reset(bb_nds *nds)
{
	memset(nds->ppu, 0, sizeof(nds->ppu));
	nds->ppu_ver[0]++;
	nds->ppu_ver[1]++;
}

/* ---- Register read/write --------------------------------------------------- */
static uint32_t ppu_read32(const bb_nds *nds, unsigned eng, uint32_t off)
{
	const nds_ppu_engine *p = &nds->ppu[eng];
	switch (off) {
	case 0x00u: return p->dispcnt;
	case 0x08u: return (uint32_t)p->bgcnt[0] | ((uint32_t)p->bgcnt[1] << 16);
	case 0x0Cu: return (uint32_t)p->bgcnt[2] | ((uint32_t)p->bgcnt[3] << 16);
	case 0x48u: return (uint32_t)p->winin | ((uint32_t)p->winout << 16);
	case 0x50u: return (uint32_t)p->bldcnt | ((uint32_t)p->bldalpha << 16);
	case 0x64u: return eng == 0u ? nds->dispcapcnt : 0u;
	case 0x6Cu: return p->master_bright;
	default: return 0;
	}
}

uint32_t nds_ppu_read_reg(const bb_nds *nds, unsigned eng, uint32_t off, unsigned size)
{
	uint32_t w = ppu_read32(nds, eng, off & ~3u);
	unsigned sh = (off & 3u) * 8u;
	uint32_t m = size == 1 ? 0xFFu : (size == 2 ? 0xFFFFu : 0xFFFFFFFFu);
	return (w >> sh) & m;
}

static uint16_t ppu_shadow16(const bb_nds *nds, unsigned eng, uint32_t off)
{
	const nds_ppu_engine *p = &nds->ppu[eng];
	if (off == 0x00u) return (uint16_t)p->dispcnt;
	if (off == 0x02u) return (uint16_t)(p->dispcnt >> 16);
	if (off >= 0x08u && off < 0x10u) return p->bgcnt[(off - 0x08u) >> 1];
	if (off >= 0x10u && off < 0x20u) {
		unsigned bg = (off - 0x10u) >> 2;
		return (off & 2u) ? p->bgvofs[bg] : p->bghofs[bg];
	}
	if (off >= 0x20u && off < 0x40u) {
		unsigned idx = (off >= 0x30u) ? 1u : 0u;
		uint32_t sub = off & 0x0Fu;
		if (sub == 0x00u) return (uint16_t)p->bgpa[idx];
		if (sub == 0x02u) return (uint16_t)p->bgpb[idx];
		if (sub == 0x04u) return (uint16_t)p->bgpc[idx];
		if (sub == 0x06u) return (uint16_t)p->bgpd[idx];
		if (sub == 0x08u) return (uint16_t)p->bgx[idx];
		if (sub == 0x0Au) return (uint16_t)((uint32_t)p->bgx[idx] >> 16);
		if (sub == 0x0Cu) return (uint16_t)p->bgy[idx];
		return (uint16_t)((uint32_t)p->bgy[idx] >> 16);
	}
	switch (off) {
	case 0x40u: return p->winh[0];
	case 0x42u: return p->winh[1];
	case 0x44u: return p->winv[0];
	case 0x46u: return p->winv[1];
	case 0x48u: return p->winin;
	case 0x4Au: return p->winout;
	case 0x4Cu: return p->mosaic;
	case 0x50u: return p->bldcnt;
	case 0x52u: return p->bldalpha;
	case 0x54u: return p->bldy;
	case 0x64u: return eng == 0u ? (uint16_t)nds->dispcapcnt : 0u;
	case 0x66u: return eng == 0u ? (uint16_t)(nds->dispcapcnt >> 16) : 0u;
	case 0x6Cu: return p->master_bright;
	default: return 0;
	}
}

static int32_t sext28(uint32_t v) { return ((int32_t)(v << 4)) >> 4; }

static void ppu_write16(bb_nds *nds, unsigned eng, uint32_t off, uint16_t val)
{
	nds_ppu_engine *p = &nds->ppu[eng];
	if (off == 0x00u) { p->dispcnt = (p->dispcnt & 0xFFFF0000u) | val; return; }
	if (off == 0x02u) { p->dispcnt = (p->dispcnt & 0x0000FFFFu) | ((uint32_t)val << 16); return; }
	if (off >= 0x08u && off < 0x10u) { p->bgcnt[(off - 0x08u) >> 1] = val; return; }
	if (off >= 0x10u && off < 0x20u) {
		unsigned bg = (off - 0x10u) >> 2;
		if (off & 2u) p->bgvofs[bg] = val & 0x1FFu;
		else p->bghofs[bg] = val & 0x1FFu;
		return;
	}
	if (off >= 0x20u && off < 0x40u) {
		unsigned idx = (off >= 0x30u) ? 1u : 0u;
		uint32_t sub = off & 0x0Fu;
		if (sub == 0x00u) p->bgpa[idx] = (int16_t)val;
		else if (sub == 0x02u) p->bgpb[idx] = (int16_t)val;
		else if (sub == 0x04u) p->bgpc[idx] = (int16_t)val;
		else if (sub == 0x06u) p->bgpd[idx] = (int16_t)val;
		else if (sub == 0x08u) { p->bgx[idx] = sext28(((uint32_t)p->bgx[idx] & 0xFFFF0000u) | val); p->ref_x[idx] = p->ref_x_mos[idx] = p->bgx[idx]; }
		else if (sub == 0x0Au) { p->bgx[idx] = sext28(((uint32_t)p->bgx[idx] & 0x0000FFFFu) | ((uint32_t)val << 16)); p->ref_x[idx] = p->ref_x_mos[idx] = p->bgx[idx]; }
		else if (sub == 0x0Cu) { p->bgy[idx] = sext28(((uint32_t)p->bgy[idx] & 0xFFFF0000u) | val); p->ref_y[idx] = p->ref_y_mos[idx] = p->bgy[idx]; }
		else if (sub == 0x0Eu) { p->bgy[idx] = sext28(((uint32_t)p->bgy[idx] & 0x0000FFFFu) | ((uint32_t)val << 16)); p->ref_y[idx] = p->ref_y_mos[idx] = p->bgy[idx]; }
		return;
	}
	switch (off) {
	case 0x40u: p->winh[0] = val; break;
	case 0x42u: p->winh[1] = val; break;
	case 0x44u: p->winv[0] = val; break;
	case 0x46u: p->winv[1] = val; break;
	case 0x48u: p->winin = val; break;
	case 0x4Au: p->winout = val; break;
	case 0x4Cu: p->mosaic = val; break;
	case 0x50u: p->bldcnt = val; break;
	case 0x52u: p->bldalpha = val; break;
	case 0x54u: p->bldy = val; break;
	case 0x64u: if (eng == 0u) nds->dispcapcnt = ((nds->dispcapcnt & 0xFFFF0000u) | val) & 0xEF3F1F1Fu; break;
	case 0x66u: if (eng == 0u) nds->dispcapcnt = ((nds->dispcapcnt & 0x0000FFFFu) | ((uint32_t)val << 16)) & 0xEF3F1F1Fu; break;
	case 0x6Cu: p->master_bright = val; break;
	default: break;
	}
}

void nds_ppu_write_reg(bb_nds *nds, unsigned eng, uint32_t off, uint32_t val, unsigned size)
{
	if (size == 4) {
		ppu_write16(nds, eng, off & ~3u, (uint16_t)val);
		ppu_write16(nds, eng, (off & ~3u) + 2u, (uint16_t)(val >> 16));
	} else if (size == 2) {
		ppu_write16(nds, eng, off & ~1u, (uint16_t)val);
	} else {
		uint32_t a = off & ~1u;
		uint16_t cur = ppu_shadow16(nds, eng, a);
		uint16_t next = (off & 1u) ? (uint16_t)((cur & 0x00FFu) | ((val & 0xFFu) << 8))
		                           : (uint16_t)((cur & 0xFF00u) | (val & 0xFFu));
		ppu_write16(nds, eng, a, next);
	}
	nds->ppu_ver[eng]++;
}

void nds_ppu_vblank_latch(bb_nds *nds)
{
	nds->capture_active = (nds->dispcapcnt & (1u << 31)) != 0;
	for (unsigned eng = 0; eng < 2; eng++) {
		for (unsigned i = 0; i < 2; i++) {
			nds->ppu[eng].ref_x[i] = nds->ppu[eng].bgx[i];
			nds->ppu[eng].ref_y[i] = nds->ppu[eng].bgy[i];
			nds->ppu[eng].ref_x_mos[i] = nds->ppu[eng].bgx[i];
			nds->ppu[eng].ref_y_mos[i] = nds->ppu[eng].bgy[i];
		}
	}
}

void nds_ppu_vblank_end_capture(bb_nds *nds)
{
	if (nds->capture_active) {
		nds->dispcapcnt &= ~(1u << 31);
		nds->capture_active = false;
	}
}

/* ---- Color conversion & master brightness ---------------------------------- */
static uint16_t bgr555_lut[32768];
static bool bgr555_lut_ready;

static void ppu_ensure_lut(void)
{
	if (bgr555_lut_ready) return;
	for (unsigned c = 0; c < 32768u; c++) {
		unsigned r = c & 31u, g = (c >> 5) & 31u, b = (c >> 10) & 31u;
		unsigned g6 = (g << 1) | (g >> 4);
		bgr555_lut[c] = (uint16_t)((r << 11) | (g6 << 5) | b);
	}
	bgr555_lut_ready = true;
}

typedef struct {
	bool active;
	uint16_t r[32], g[32], b[32];
} ppu_mb_tbl;

static void ppu_prep_mb(ppu_mb_tbl *t, uint16_t mb)
{
	unsigned mode = (mb >> 14) & 3u, f = mb & 31u;
	if (f > 16u) f = 16u;
	if ((mode != 1u && mode != 2u) || f == 0u) {
		t->active = false;
		return;
	}
	t->active = true;
	for (unsigned i = 0; i < 32u; i++) {
		unsigned v = (mode == 1u) ? (i + (((31u - i) * f) >> 4)) : (i - ((i * f) >> 4));
		unsigned g6 = (v << 1) | (v >> 4);
		t->r[i] = (uint16_t)(v << 11);
		t->g[i] = (uint16_t)(g6 << 5);
		t->b[i] = (uint16_t)v;
	}
}

static inline uint16_t ppu_conv_px(uint16_t c, const ppu_mb_tbl *t)
{
	c &= 0x7FFFu;
	if (!t->active) return bgr555_lut[c];
	return (uint16_t)(t->r[c & 31u] | t->g[(c >> 5) & 31u] | t->b[(c >> 10) & 31u]);
}

static uint16_t bgr555_to_rgb565(uint16_t c, uint16_t mb)
{
	ppu_mb_tbl t;
	ppu_ensure_lut();
	ppu_prep_mb(&t, mb);
	return ppu_conv_px(c, &t);
}

typedef struct {
	const nds_vram *vram;
	unsigned space;
	uint32_t last_pg;
	const uint8_t *last_ptr;
} ppu_vcache;

static inline const uint8_t *ppu_vc_page(ppu_vcache *vc, uint32_t off)
{
	uint32_t pg = off >> 14;
	if (pg != vc->last_pg) {
		vc->last_pg = pg;
		vc->last_ptr = nds_vram_ppu_page_ptr(vc->vram, vc->space, off);
	}
	return vc->last_ptr;
}

static inline uint8_t ppu_vc_read8(ppu_vcache *vc, uint32_t off)
{
	const uint8_t *p = ppu_vc_page(vc, off);
	if (!p) return 0u;
	if (p == NDS_VRAM_PAGE_MULTI) return nds_vram_ppu_read8(vc->vram, vc->space, off);
	return p[off & 0x3FFFu];
}

static inline uint16_t ppu_vc_read16(ppu_vcache *vc, uint32_t off)
{
	const uint8_t *p = ppu_vc_page(vc, off);
	if (!p) return 0u;
	if (p == NDS_VRAM_PAGE_MULTI) return nds_vram_ppu_read16(vc->vram, vc->space, off);
	return nds_rd16(p + (off & 0x3FFEu));
}

static uint16_t apply_blend(uint16_t c1, uint16_t c2, unsigned mode, uint16_t alpha, uint16_t bldy)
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

/* ---- Background renderers -------------------------------------------------- */
static uint16_t bg_pal_std(const bb_nds *nds, unsigned eng, unsigned idx)
{
	return nds_rd16(nds->palette + eng * 0x400u + (idx & 0xFFu) * 2u);
}

static void render_bg_text(const bb_nds *nds, unsigned eng, unsigned bg, unsigned y, uint16_t *out, uint8_t *opaque)
{
	const nds_ppu_engine *p = &nds->ppu[eng];
	uint16_t cnt = p->bgcnt[bg];
	unsigned space = eng;   /* 0=ABG, 1=BBG */
	uint32_t char_base = ((uint32_t)((cnt >> 2) & 0xFu) * 0x4000u)
	                   + (eng == 0 ? ((p->dispcnt >> 24) & 7u) * 0x10000u : 0u);
	uint32_t scr_base  = ((uint32_t)((cnt >> 8) & 0x1Fu) * 0x800u)
	                   + (eng == 0 ? ((p->dispcnt >> 27) & 7u) * 0x10000u : 0u);
	unsigned sz = (cnt >> 14) & 3u;
	unsigned w = (sz & 1u) ? 512u : 256u;
	unsigned h = (sz & 2u) ? 512u : 256u;
	bool is8 = (cnt & (1u << 7)) != 0;
	bool extpal = is8 && ((p->dispcnt & (1u << 30)) != 0);
	unsigned slot = (bg < 2u && (cnt & (1u << 13))) ? (bg + 2u) : bg;
	bool mos = (cnt & (1u << 6)) != 0;
	unsigned mh = mos ? ((p->mosaic & 0xFu) + 1u) : 1u;
	unsigned mv = mos ? (((p->mosaic >> 4) & 0xFu) + 1u) : 1u;
	unsigned my = (mv > 1u) ? (y - (y % mv)) : y;
	unsigned sy = (my + p->bgvofs[bg]) & (h - 1u);
	unsigned ty_base = sy & 7u;
	unsigned row_blk = ((sy >> 8) & 1u) * (w == 512u ? 2u : 1u);
	unsigned map_row = ((sy & 0xFFu) >> 3) * 32u;
	const uint8_t *pal_std = nds->palette + eng * 0x400u;
	ppu_vcache mvc = { &nds->vram, space, 0xFFFFFFFFu, NULL };
	ppu_vcache cvc = { &nds->vram, space, 0xFFFFFFFFu, NULL };

	if (mh == 1u) {
		unsigned hofs = p->bghofs[bg];
		for (unsigned x = 0; x < BB_NDS_SCREEN_W; ) {
			unsigned sx = (x + hofs) & (w - 1u);
			unsigned tx0 = sx & 7u;
			unsigned run = 8u - tx0;
			if (x + run > BB_NDS_SCREEN_W) run = BB_NDS_SCREEN_W - x;

			unsigned blk = row_blk + ((sx >> 8) & 1u);
			uint32_t map_off = scr_base + blk * 0x800u + (map_row + ((sx & 0xFFu) >> 3)) * 2u;
			uint16_t entry = ppu_vc_read16(&mvc, map_off);
			unsigned tile = entry & 0x3FFu;
			bool hflip = (entry & (1u << 10)) != 0;
			unsigned ty = ty_base ^ ((entry & (1u << 11)) ? 7u : 0u);
			unsigned pal_bank = (entry >> 12) & 0xFu;

			if (is8) {
				uint32_t row_off = char_base + tile * 64u + ty * 8u;
				const uint8_t *cp = ppu_vc_page(&cvc, row_off);
				if (cp) {
					uint8_t tmp[8];
					const uint8_t *rp;
					if (cp != NDS_VRAM_PAGE_MULTI) {
						rp = cp + (row_off & 0x3FFFu);
					} else {
						for (unsigned k = 0; k < 8u; k++)
							tmp[k] = nds_vram_ppu_read8(&nds->vram, space, row_off + k);
						rp = tmp;
					}
					if ((nds_rd32(rp) | nds_rd32(rp + 4)) != 0u) {
						for (unsigned k = 0; k < run; k++) {
							unsigned tx = hflip ? (7u - (tx0 + k)) : (tx0 + k);
							uint8_t idx = rp[tx];
							if (idx) {
								out[x + k] = extpal ? nds_vram_extpal_bg(&nds->vram, eng, slot, pal_bank * 256u + idx)
								                    : nds_rd16(pal_std + idx * 2u);
								opaque[x + k] = 1;
							}
						}
					}
				}
			} else {
				uint32_t row_off = char_base + tile * 32u + ty * 4u;
				const uint8_t *cp = ppu_vc_page(&cvc, row_off);
				if (cp) {
					uint32_t row32;
					if (cp != NDS_VRAM_PAGE_MULTI) {
						row32 = nds_rd32(cp + (row_off & 0x3FFFu));
					} else {
						row32 = (uint32_t)nds_vram_ppu_read16(&nds->vram, space, row_off)
						      | ((uint32_t)nds_vram_ppu_read16(&nds->vram, space, row_off + 2u) << 16);
					}
					if (row32 != 0u) {
						const uint8_t *pbank = pal_std + pal_bank * 32u;
						for (unsigned k = 0; k < run; k++) {
							unsigned tx = hflip ? (7u - (tx0 + k)) : (tx0 + k);
							unsigned idx = (row32 >> (tx * 4u)) & 0xFu;
							if (idx) {
								out[x + k] = nds_rd16(pbank + idx * 2u);
								opaque[x + k] = 1;
							}
						}
					}
				}
			}
			x += run;
		}
		return;
	}

	for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) {
		if ((x % mh) != 0u) {
			out[x] = out[x - 1u];
			opaque[x] = opaque[x - 1u];
			continue;
		}
		unsigned sx = (x + p->bghofs[bg]) & (w - 1u);
		unsigned blk = row_blk + ((sx >> 8) & 1u);
		uint32_t map_off = scr_base + blk * 0x800u + (map_row + ((sx & 0xFFu) >> 3)) * 2u;
		uint16_t entry = ppu_vc_read16(&mvc, map_off);
		unsigned tile = entry & 0x3FFu;
		unsigned tx = (sx & 7u) ^ ((entry & (1u << 10)) ? 7u : 0u);
		unsigned ty = ty_base ^ ((entry & (1u << 11)) ? 7u : 0u);
		unsigned pal_bank = (entry >> 12) & 0xFu;

		if (is8) {
			uint8_t idx = ppu_vc_read8(&cvc, char_base + tile * 64u + ty * 8u + tx);
			if (idx) {
				out[x] = extpal ? nds_vram_extpal_bg(&nds->vram, eng, slot, pal_bank * 256u + idx)
				                : nds_rd16(pal_std + idx * 2u);
				opaque[x] = 1;
			}
		} else {
			uint8_t b = ppu_vc_read8(&cvc, char_base + tile * 32u + ty * 4u + (tx >> 1));
			unsigned idx = (tx & 1u) ? (b >> 4) : (b & 0xFu);
			if (idx) {
				out[x] = nds_rd16(pal_std + (pal_bank * 16u + idx) * 2u);
				opaque[x] = 1;
			}
		}
	}
}

static void render_bg_affine(const bb_nds *nds, unsigned eng, unsigned bg, bool extended, uint16_t *out, uint8_t *opaque)
{
	const nds_ppu_engine *p = &nds->ppu[eng];
	unsigned ai = bg - 2u;
	uint16_t cnt = p->bgcnt[bg];
	unsigned space = eng;
	bool wrap = (cnt & (1u << 13)) != 0;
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
	                   + (eng == 0 ? ((p->dispcnt >> 24) & 7u) * 0x10000u : 0u);
	uint32_t scr_base = is_bmp ? ((uint32_t)((cnt >> 8) & 0x1Fu) * 0x4000u)
	                           : (((uint32_t)((cnt >> 8) & 0x1Fu) * 0x800u)
	                              + (eng == 0 ? ((p->dispcnt >> 27) & 7u) * 0x10000u : 0u));
	bool extpal = extended && !is_bmp && ((p->dispcnt & (1u << 30)) != 0);
	bool mos = (cnt & (1u << 6)) != 0;
	unsigned mh = mos ? ((p->mosaic & 0xFu) + 1u) : 1u;
	int32_t cx = mos ? p->ref_x_mos[ai] : p->ref_x[ai];
	int32_t cy = mos ? p->ref_y_mos[ai] : p->ref_y[ai];

	for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++, cx += p->bgpa[ai], cy += p->bgpc[ai]) {
		if (mh > 1u && (x % mh) != 0u) {
			out[x] = out[x - 1u];
			opaque[x] = opaque[x - 1u];
			continue;
		}
		int32_t px = cx >> 8, py = cy >> 8;
		if (wrap) { px &= (int32_t)(w - 1u); py &= (int32_t)(h - 1u); }
		else if (px < 0 || py < 0 || (unsigned)px >= w || (unsigned)py >= h) continue;

		if (is_direct) {
			uint16_t c = nds_vram_ppu_read16(&nds->vram, space, scr_base + ((uint32_t)py * w + (uint32_t)px) * 2u);
			if (c & 0x8000u) { out[x] = c & 0x7FFFu; opaque[x] = 1; }
		} else if (is_bmp) {
			uint8_t idx = nds_vram_ppu_read8(&nds->vram, space, scr_base + (uint32_t)py * w + (uint32_t)px);
			if (idx) { out[x] = bg_pal_std(nds, eng, idx); opaque[x] = 1; }
		} else if (extended) {
			uint16_t entry = nds_vram_ppu_read16(&nds->vram, space, scr_base + (((uint32_t)py >> 3) * (w >> 3) + ((uint32_t)px >> 3)) * 2u);
			unsigned tile = entry & 0x3FFu;
			unsigned tx = ((unsigned)px & 7u) ^ ((entry & (1u << 10)) ? 7u : 0u);
			unsigned ty = ((unsigned)py & 7u) ^ ((entry & (1u << 11)) ? 7u : 0u);
			uint8_t idx = nds_vram_ppu_read8(&nds->vram, space, char_base + tile * 64u + ty * 8u + tx);
			if (idx) {
				out[x] = extpal ? nds_vram_extpal_bg(&nds->vram, eng, bg, ((entry >> 12) & 0xFu) * 256u + idx)
				                : bg_pal_std(nds, eng, idx);
				opaque[x] = 1;
			}
		} else {
			uint8_t tile = nds_vram_ppu_read8(&nds->vram, space, scr_base + ((uint32_t)py >> 3) * (w >> 3) + ((uint32_t)px >> 3));
			uint8_t idx = nds_vram_ppu_read8(&nds->vram, space, char_base + (uint32_t)tile * 64u + ((unsigned)py & 7u) * 8u + ((unsigned)px & 7u));
			if (idx) { out[x] = bg_pal_std(nds, eng, idx); opaque[x] = 1; }
		}
	}
}

/* ---- Sprite (OAM) scanline renderer ---------------------------------------- */
static void render_obj_line(const bb_nds *nds, unsigned eng, unsigned y, obj_line *ol)
{
	memset(ol->flags, 0, sizeof(ol->flags));
	for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) ol->prio[x] = 4;

	const nds_ppu_engine *p = &nds->ppu[eng];
	if (!(p->dispcnt & (1u << 12))) return;

	const uint8_t *oam = nds->oam + eng * 0x400u;
	const uint8_t *pal = nds->palette + eng * 0x400u + 0x200u;
	unsigned obj_space = 2u + eng;   /* 2=AOBJ, 3=BOBJ */
	ppu_vcache ovc = { &nds->vram, obj_space, 0xFFFFFFFFu, NULL };
	bool map1d = (p->dispcnt & (1u << 4)) != 0;
	unsigned bound = 32u << ((p->dispcnt >> 20) & (eng == 0 ? 3u : 1u));
	if (eng == 1 && ((p->dispcnt >> 20) & 3u) == 2u) bound = 128u;
	bool extpal = (p->dispcnt & (1u << 31)) != 0;

	for (unsigned i = 0; i < 128u; i++) {
		uint16_t a0 = nds_rd16(oam + i * 8u + 0u);
		uint16_t a1 = nds_rd16(oam + i * 8u + 2u);
		uint16_t a2 = nds_rd16(oam + i * 8u + 4u);
		bool affine = (a0 & (1u << 8)) != 0;
		bool dbl = (a0 & (1u << 9)) != 0;
		if (!affine && dbl) continue;   /* regular sprite disabled */

		unsigned shape = (a0 >> 14) & 3u, size = (a1 >> 14) & 3u;
		if (shape >= 3u) continue;
		unsigned w = obj_w_tbl[shape][size], h = obj_h_tbl[shape][size];
		unsigned bw = (affine && dbl) ? w * 2u : w;
		unsigned bh = (affine && dbl) ? h * 2u : h;

		int sy = a0 & 0xFFu;
		if (sy >= 192) sy -= 256;
		bool obj_mos = (a0 & (1u << 12)) != 0;
		unsigned omv = obj_mos ? (((p->mosaic >> 12) & 0xFu) + 1u) : 1u;
		unsigned ey = (omv > 1u) ? (y - (y % omv)) : y;
		int ly = (int)ey - sy;
		if (ly < 0 || (unsigned)ly >= bh) continue;

		int sx = a1 & 0x1FFu;
		if (sx >= 256) sx -= 512;
		if (sx >= BB_NDS_SCREEN_W || sx + (int)bw <= 0) continue;
		unsigned mode = (a0 >> 10) & 3u;
		bool is8 = (a0 & (1u << 13)) != 0;
		unsigned prio = (a2 >> 10) & 3u;
		unsigned tile_name = a2 & 0x3FFu;
		unsigned pal_bank = (a2 >> 12) & 0xFu;
		if (mode == 3u && pal_bank == 0u) continue;   /* bitmap OBJ alpha 0 = invisible */

		int16_t pa = 256, pb = 0, pc = 0, pd = 256;
		if (affine) {
			unsigned mat = (a1 >> 9) & 31u;
			pa = (int16_t)nds_rd16(oam + mat * 32u + 6u);
			pb = (int16_t)nds_rd16(oam + mat * 32u + 14u);
			pc = (int16_t)nds_rd16(oam + mat * 32u + 22u);
			pd = (int16_t)nds_rd16(oam + mat * 32u + 30u);
		}
		bool hflip = !affine && ((a1 & (1u << 12)) != 0);
		bool vflip = !affine && ((a1 & (1u << 13)) != 0);
		unsigned lx_lo = sx < 0 ? (unsigned)(-sx) : 0u;
		unsigned lx_hi = (sx + (int)bw > BB_NDS_SCREEN_W) ? (unsigned)(BB_NDS_SCREEN_W - sx) : bw;

		for (unsigned lx = lx_lo; lx < lx_hi; lx++) {
			int dx = sx + (int)lx;
			int tx, ty;
			if (affine) {
				int rx = (int)lx - (int)(bw / 2u), ry = ly - (int)(bh / 2u);
				tx = ((pa * rx + pb * ry) >> 8) + (int)(w / 2u);
				ty = ((pc * rx + pd * ry) >> 8) + (int)(h / 2u);
				if (tx < 0 || ty < 0 || (unsigned)tx >= w || (unsigned)ty >= h) continue;
			} else {
				tx = hflip ? (int)(w - 1u - lx) : (int)lx;
				ty = vflip ? (int)(h - 1u - (unsigned)ly) : ly;
			}

			uint16_t color = 0;
			bool hit = false;
			if (mode == 3u) {
				bool b1d = (p->dispcnt & (1u << 6)) != 0;
				uint32_t addr;
				if (b1d) {
					unsigned bstep = (eng == 0 && (p->dispcnt & (1u << 22))) ? 256u : 128u;
					addr = tile_name * bstep + ((uint32_t)ty * w + (uint32_t)tx) * 2u;
				} else {
					unsigned stride = (p->dispcnt & (1u << 5)) ? 256u : 128u;
					unsigned bx = (tile_name & ((stride >> 3) - 1u)) * 8u;
					unsigned by = (tile_name / (stride >> 3)) * 8u;
					addr = ((by + (uint32_t)ty) * stride + (bx + (uint32_t)tx)) * 2u;
				}
				uint16_t c = ppu_vc_read16(&ovc, addr);
				if (c & 0x8000u) { color = c & 0x7FFFu; hit = true; }
			} else if (is8) {
				uint32_t base = map1d ? (tile_name * bound + (((uint32_t)ty >> 3) * (w >> 3) + ((uint32_t)tx >> 3)) * 64u)
				                      : ((tile_name & ~1u) * 32u + ((uint32_t)ty >> 3) * 1024u + ((uint32_t)tx >> 3) * 64u);
				uint8_t idx = ppu_vc_read8(&ovc, base + ((unsigned)ty & 7u) * 8u + ((unsigned)tx & 7u));
				if (idx) {
					color = extpal ? nds_vram_extpal_obj(&nds->vram, eng, pal_bank * 256u + idx)
					               : nds_rd16(pal + idx * 2u);
					hit = true;
				}
			} else {
				uint32_t base = map1d ? (tile_name * bound + (((uint32_t)ty >> 3) * (w >> 3) + ((uint32_t)tx >> 3)) * 32u)
				                      : (tile_name * 32u + ((uint32_t)ty >> 3) * 1024u + ((uint32_t)tx >> 3) * 32u);
				uint8_t b = ppu_vc_read8(&ovc, base + ((unsigned)ty & 7u) * 4u + (((unsigned)tx & 7u) >> 1));
				unsigned idx = (tx & 1) ? (b >> 4) : (b & 0xFu);
				if (idx) { color = nds_rd16(pal + (pal_bank * 16u + idx) * 2u); hit = true; }
			}
			if (!hit) continue;
			if (mode == 2u) { ol->flags[dx] |= 4u; continue; }
			if (prio < ol->prio[dx]) {
				ol->prio[dx] = (uint8_t)prio;
				ol->color[dx] = color;
				ol->flags[dx] = (uint8_t)((ol->flags[dx] & 4u) | 1u | (mode == 1u ? 2u : 0u) | (obj_mos ? 8u : 0u));
			}
		}
	}
	unsigned omh = ((p->mosaic >> 8) & 0xFu) + 1u;
	if (omh > 1u) {
		unsigned latch_x = 0u;
		for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) {
			if ((x % omh) == 0u) {
				latch_x = x;
			} else if (ol->flags[x] & 8u) {
				uint8_t ow = ol->flags[x] & 4u;
				if (ol->flags[latch_x] & 8u) {
					ol->color[x] = ol->color[latch_x];
					ol->prio[x] = ol->prio[latch_x];
					ol->flags[x] = (uint8_t)(ow | (ol->flags[latch_x] & ~4u));
				} else {
					ol->prio[x] = 4u;
					ol->flags[x] = ow;
				}
			}
		}
	}
}

/* ---- Window evaluation ----------------------------------------------------- */
static bool in_win_span(unsigned v, uint16_t reg)
{
	unsigned lo = (reg >> 8) & 0xFFu, hi = reg & 0xFFu;
	return lo <= hi ? (v >= lo && v < hi) : (v >= lo || v < hi);
}

/* ---- Single-engine scanline composition ------------------------------------ */
static void compose_line_general(nds_ppu_engine *p, unsigned y, const uint16_t bg_col[4][BB_NDS_SCREEN_W],
                                 const uint8_t bg_op[4][BB_NDS_SCREEN_W], const obj_line *ol,
                                 const uint8_t *ord_bg, const uint8_t *ord_prio, unsigned n_bg,
                                 uint16_t backdrop, unsigned bld_mode, bool bg0_3d,
                                 bool has_win, bool has_obj, const ppu_mb_tbl *mbt, uint16_t *dst)
{
	bool win0_y = has_win && (p->dispcnt & (1u << 13)) && in_win_span(y, p->winv[0]);
	bool win1_y = has_win && (p->dispcnt & (1u << 14)) && in_win_span(y, p->winv[1]);
	bool win_obj_en = has_win && (p->dispcnt & (1u << 15));
	for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) {
		uint8_t wm = 0x3Fu;
		if (has_win) {
			if (win0_y && in_win_span(x, p->winh[0])) wm = (uint8_t)(p->winin & 0x3Fu);
			else if (win1_y && in_win_span(x, p->winh[1])) wm = (uint8_t)((p->winin >> 8) & 0x3Fu);
			else if (win_obj_en && (ol->flags[x] & 4u)) wm = (uint8_t)((p->winout >> 8) & 0x3Fu);
			else wm = (uint8_t)(p->winout & 0x3Fu);
		}
		px_sample top1 = { backdrop, 4, LYR_BD, false, 0 };
		px_sample top2 = { backdrop, 4, LYR_BD, false, 0 };
		bool obj_rem = has_obj && (wm & (1u << LYR_OBJ)) && (ol->flags[x] & 1u);
		unsigned op = obj_rem ? ol->prio[x] : 5u;

		for (unsigned k = 0; k < n_bg; k++) {
			if (obj_rem && op <= ord_prio[k]) {
				px_sample s = { ol->color[x], (uint8_t)op, LYR_OBJ, (ol->flags[x] & 2u) != 0, 0 };
				obj_rem = false;
				if (top1.layer == LYR_BD) top1 = s;
				else { top2 = s; break; }
			}
			unsigned bg = ord_bg[k];
			if (!(wm & (1u << bg)) || !bg_op[bg][x]) continue;
			uint8_t a3d = (bg == 0u && bg0_3d && bg_op[0][x] < 31u) ? bg_op[0][x] : 0u;
			px_sample s = { bg_col[bg][x], ord_prio[k], (uint8_t)bg, false, a3d };
			if (top1.layer == LYR_BD) top1 = s;
			else { top2 = s; break; }
		}
		if (obj_rem && top2.layer == LYR_BD) {
			px_sample s = { ol->color[x], (uint8_t)op, LYR_OBJ, (ol->flags[x] & 2u) != 0, 0 };
			if (top1.layer == LYR_BD) top1 = s;
			else top2 = s;
		}

		uint16_t c = top1.color;
		bool t2 = (p->bldcnt & (1u << (8u + top2.layer))) != 0;
		if (top1.alpha3d > 0u && t2) {
			unsigned a = top1.alpha3d;
			unsigned r = ((top1.color & 31u) * (a + 1u) + (top2.color & 31u) * (31u - a)) >> 5;
			unsigned g = (((top1.color >> 5) & 31u) * (a + 1u) + ((top2.color >> 5) & 31u) * (31u - a)) >> 5;
			unsigned b = (((top1.color >> 10) & 31u) * (a + 1u) + ((top2.color >> 10) & 31u) * (31u - a)) >> 5;
			c = (uint16_t)(r | (g << 5) | (b << 10));
		} else if (top1.semi && t2) {
			c = apply_blend(top1.color, top2.color, 1u, p->bldalpha, p->bldy);
		} else if ((wm & 0x20u) && bld_mode != 0u && (p->bldcnt & (1u << top1.layer))) {
			bool is_3d_alpha = (top1.layer == 0u && bg0_3d && bld_mode == 1u);
			if (!is_3d_alpha && (bld_mode != 1u || t2))
				c = apply_blend(top1.color, top2.color, bld_mode, p->bldalpha, p->bldy);
		}
		p->raw_line[x] = (uint16_t)(0x8000u | (c & 0x7FFFu));
		dst[x] = ppu_conv_px(c, mbt);
	}
}

static void render_engine_line(bb_nds *nds, unsigned eng, unsigned y, bool advance_affine)
{
	nds_ppu_engine *p = &nds->ppu[eng];
	uint16_t *dst = p->fb + y * BB_NDS_SCREEN_W;
	bool pow_on = (nds->powcnt1 & 1u) && (nds->powcnt1 & (eng == 0 ? (1u << 1) : (1u << 9)));
	if (!pow_on) {
		memset(dst, 0, BB_NDS_SCREEN_W * sizeof(uint16_t));
		return;
	}
	unsigned disp_mode = (p->dispcnt >> 16) & 3u;
	if ((p->dispcnt & (1u << 7)) || disp_mode == 0u) {
		uint16_t w = bgr555_to_rgb565(0x7FFFu, p->master_bright);
		for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) dst[x] = w;
		return;
	}
	if (disp_mode == 2u && eng == 0) {
		ppu_mb_tbl mbt;
		ppu_ensure_lut();
		ppu_prep_mb(&mbt, p->master_bright);
		uint32_t base = ((p->dispcnt >> 18) & 3u) * 0x20000u + y * BB_NDS_SCREEN_W * 2u;
		ppu_vcache lvc = { &nds->vram, 4u, 0xFFFFFFFFu, NULL };
		for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++)
			dst[x] = ppu_conv_px(ppu_vc_read16(&lvc, base + x * 2u), &mbt);
		return;
	}
	if (disp_mode == 3u) {
		memset(dst, 0, BB_NDS_SCREEN_W * sizeof(uint16_t));
		return;
	}

	uint16_t bg_col[4][BB_NDS_SCREEN_W];
	uint8_t  bg_op[4][BB_NDS_SCREEN_W];
	unsigned bg_mode = p->dispcnt & 7u;
	unsigned mv = ((p->mosaic >> 4) & 0xFu) + 1u;
	if (advance_affine && (y % mv) == 0u) {
		for (unsigned i = 0; i < 2u; i++) {
			p->ref_x_mos[i] = p->ref_x[i];
			p->ref_y_mos[i] = p->ref_y[i];
		}
	}

	bool bg_on[4] = { false, false, false, false };
	for (unsigned bg = 0; bg < 4u; bg++) {
		if (!(p->dispcnt & (1u << (8u + bg)))) continue;
		if (eng == 0 && bg == 0 && (p->dispcnt & (1u << 3))) {
			memset(bg_op[0], 0, BB_NDS_SCREEN_W);
			nds_gpu3d_sample_line(nds, y, p->bghofs[0], bg_col[0], bg_op[0]);
			bg_on[0] = true;
			continue;
		}
		if (bg_mode == 6u) continue;
		memset(bg_op[bg], 0, BB_NDS_SCREEN_W);
		bool is_aff = (bg == 3u && (bg_mode == 1u || bg_mode == 2u)) || (bg == 2u && (bg_mode == 2u || bg_mode == 4u));
		bool is_ext = (bg == 3u && (bg_mode >= 3u && bg_mode <= 5u)) || (bg == 2u && bg_mode == 5u);
		if (is_ext) render_bg_affine(nds, eng, bg, true, bg_col[bg], bg_op[bg]);
		else if (is_aff) render_bg_affine(nds, eng, bg, false, bg_col[bg], bg_op[bg]);
		else render_bg_text(nds, eng, bg, y, bg_col[bg], bg_op[bg]);
		bg_on[bg] = true;
	}

	obj_line ol;
	render_obj_line(nds, eng, y, &ol);

	/* Pre-sort enabled BGs once per scanline by (priority, bg_index). */
	uint8_t ord_bg[4], ord_prio[4];
	unsigned n_bg = 0u;
	for (unsigned prio = 0; prio < 4u; prio++) {
		for (unsigned bg = 0; bg < 4u; bg++) {
			if (bg_on[bg] && (p->bgcnt[bg] & 3u) == prio) {
				ord_bg[n_bg] = (uint8_t)bg;
				ord_prio[n_bg] = (uint8_t)prio;
				n_bg++;
			}
		}
	}

	uint16_t backdrop = bg_pal_std(nds, eng, 0);
	unsigned bld_mode = (p->bldcnt >> 6) & 3u;
	bool bg0_3d = (eng == 0u && (p->dispcnt & (1u << 3)) != 0u);
	bool has_win = (p->dispcnt & 0xE000u) != 0u;
	bool has_obj = (p->dispcnt & (1u << 12)) != 0u;
	bool has_semi = false;
	if (has_obj) {
		for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++)
			if (ol.flags[x] & 2u) { has_semi = true; break; }
	}
	ppu_mb_tbl mbt;
	ppu_ensure_lut();
	ppu_prep_mb(&mbt, p->master_bright);

	if (!has_win && bld_mode == 0u && !has_semi && !bg0_3d) {
		for (unsigned x = 0; x < BB_NDS_SCREEN_W; x++) {
			uint16_t c = backdrop;
			unsigned bp = 4u;
			for (unsigned k = 0; k < n_bg; k++) {
				unsigned b = ord_bg[k];
				if (bg_op[b][x]) { c = bg_col[b][x]; bp = ord_prio[k]; break; }
			}
			if (has_obj && (ol.flags[x] & 1u) && ol.prio[x] <= bp)
				c = ol.color[x];
			p->raw_line[x] = (uint16_t)(0x8000u | (c & 0x7FFFu));
			dst[x] = ppu_conv_px(c, &mbt);
		}
	} else {
		compose_line_general(p, y, bg_col, bg_op, &ol, ord_bg, ord_prio, n_bg,
		                     backdrop, bld_mode, bg0_3d, has_win, has_obj, &mbt, dst);
	}

	/* Advance affine internal reference registers after each visible scanline. */
	if (advance_affine) {
		for (unsigned i = 0; i < 2u; i++) {
			p->ref_x[i] += p->bgpb[i];
			p->ref_y[i] += p->bgpd[i];
		}
	}
}

void nds_ppu_capture_line(bb_nds *nds, unsigned y)
{
	if (!nds->capture_active) return;
	uint32_t cap = nds->dispcapcnt;
	static const uint16_t cap_w_tbl[4] = { 128, 256, 256, 256 };
	static const uint16_t cap_h_tbl[4] = { 128,  64, 128, 192 };
	unsigned sz = (cap >> 20) & 3u;
	unsigned cw = cap_w_tbl[sz], ch = cap_h_tbl[sz];
	if (y >= ch) return;

	unsigned dst_bank = (cap >> 16) & 3u;
	/* GBATEK: Destination VRAM bank A..D MUST be mapped to LCDC mode (0x80). */
	if ((nds->vram.cnt[dst_bank] & 0x87u) != 0x80u) return;

	uint32_t dst_off = ((cap >> 18) & 3u) * 0x8000u;
	uint8_t *dst_base = nds->vram.data + dst_bank * 0x20000u;
	unsigned src_mode = (cap >> 29) & 3u;
	unsigned src_a_sel = (cap >> 24) & 1u;
	unsigned src_b_sel = (cap >> 25) & 1u;
	unsigned eva = cap & 0x1Fu; if (eva > 16u) eva = 16u;
	unsigned evb = (cap >> 8) & 0x1Fu; if (evb > 16u) evb = 16u;

	/* Source B VRAM bank (Engine A DISPCNT bits 19:18) + offset (DISPCAPCNT bits 27:26) */
	unsigned src_bank = (nds->ppu[0].dispcnt >> 18) & 3u;
	bool src_vram_ok = (src_b_sel == 0u) && ((nds->vram.cnt[src_bank] & 0x87u) == 0x80u);
	uint32_t src_off = (((nds->ppu[0].dispcnt >> 16) & 3u) == 2u) ? 0u : (((cap >> 26) & 3u) * 0x8000u);
	const uint8_t *src_base = nds->vram.data + src_bank * 0x20000u;
	/* Source A graphics tap precedes master brightness (GBATEK Video Display Block Diagram). */
	const uint16_t *eng_a_raw = nds->ppu[0].raw_line;

	for (unsigned x = 0; x < cw; x++) {
		uint16_t pa = (src_a_sel == 0u) ? eng_a_raw[x] : nds_gpu3d_capture_pixel(nds, x, y);
		uint16_t pb = 0u;
		if (src_vram_ok) {
			uint32_t soff = (src_off + (y * cw + x) * 2u) & 0x1FFFEu;
			pb = nds_rd16(src_base + soff);
		}
		uint16_t out;
		if (src_mode == 0u) {
			out = pa;
		} else if (src_mode == 1u) {
			out = pb;
		} else {
			/* GBATEK DISPCAPCNT blend: truncating /16, alpha=1 iff a contributing source has alpha=1 & EV>0. */
			bool aa = (pa & 0x8000u) != 0 && eva > 0u;
			bool ab = (pb & 0x8000u) != 0 && evb > 0u;
			unsigned ra = aa ? (pa & 31u) : 0u;
			unsigned ga = aa ? ((pa >> 5) & 31u) : 0u;
			unsigned ba = aa ? ((pa >> 10) & 31u) : 0u;
			unsigned rb = ab ? (pb & 31u) : 0u;
			unsigned gb = ab ? ((pb >> 5) & 31u) : 0u;
			unsigned bb = ab ? ((pb >> 10) & 31u) : 0u;
			unsigned r = (ra * eva + rb * evb) >> 4; if (r > 31u) r = 31u;
			unsigned g = (ga * eva + gb * evb) >> 4; if (g > 31u) g = 31u;
			unsigned b = (ba * eva + bb * evb) >> 4; if (b > 31u) b = 31u;
			out = (uint16_t)(((aa || ab) ? 0x8000u : 0u) | (b << 10) | (g << 5) | r);
		}
		uint32_t doff = (dst_off + (y * cw + x) * 2u) & 0x1FFFEu;
		nds_wr16(dst_base + doff, out);
	}
	nds->vram.bank_ver[dst_bank]++;
}

void nds_ppu_render_engine_line(bb_nds *nds, unsigned eng, unsigned y, bool advance_affine)
{
	if (eng >= 2u || y >= BB_NDS_SCREEN_H) return;
	render_engine_line(nds, eng, y, advance_affine);
}

void nds_ppu_render_scanline(bb_nds *nds, unsigned y)
{
	if (y >= BB_NDS_SCREEN_H) return;
	render_engine_line(nds, 0, y, true);
	if (nds->capture_active) nds_ppu_capture_line(nds, y);
	render_engine_line(nds, 1, y, true);
}
