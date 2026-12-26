/* Nintendo DS VRAM banks A-I (656 KiB) and mapping tables. GPL-2.0-or-later.
 * Written from GBATEK "DS Memory Control - VRAM". Every bank mapping is 16 KiB aligned. */
#include <string.h>
#include "nds_internal.h"

static const uint32_t bank_offset[VRAM_BANK_COUNT] = {
	0x00000u, 0x20000u, 0x40000u, 0x60000u,   /* A, B, C, D: 128 KiB each */
	0x80000u,                                 /* E: 64 KiB */
	0x90000u, 0x94000u,                       /* F, G: 16 KiB each */
	0x98000u,                                 /* H: 32 KiB */
	0xA0000u                                  /* I: 16 KiB */
};
static const uint32_t bank_size[VRAM_BANK_COUNT] = {
	0x20000u, 0x20000u, 0x20000u, 0x20000u, 0x10000u, 0x4000u, 0x4000u, 0x8000u, 0x4000u
};
static const uint8_t lcdc_page_start[VRAM_BANK_COUNT] = { 0, 8, 16, 24, 32, 36, 37, 38, 40 };

static void mark_pages(uint16_t *table, unsigned cap, unsigned start, unsigned count, unsigned bank)
{
	uint16_t bit = (uint16_t)(1u << bank);
	for (unsigned i = 0; i < count && start + i < cap; i++)
		table[start + i] |= bit;
}

static void map_bank_fg(nds_vram *v, unsigned bank, unsigned mst, unsigned ofs)
{
	unsigned page = (ofs & 1u) + ((ofs & 2u) ? 4u : 0u);   /* 0, 16K, 64K, 80K */
	uint16_t bit = (uint16_t)(1u << bank);
	switch (mst) {
	case 0: mark_pages(v->lcdc, 42, lcdc_page_start[bank], 1, bank); break;
	case 1: mark_pages(v->abg, 32, page, 1, bank); break;
	case 2: mark_pages(v->aobj, 16, page, 1, bank); break;
	case 3: v->texpal[(ofs & 1u) + ((ofs & 2u) ? 4u : 0u)] |= bit; break;
	case 4:
		v->extpal_abg[(ofs & 1u) * 2u] |= bit;
		v->extpal_abg[(ofs & 1u) * 2u + 1u] |= bit;
		break;
	case 5: v->extpal_aobj |= bit; break;
	default: break;
	}
}

static void rebuild_maps(nds_vram *v)
{
	memset(v->abg, 0, sizeof(v->abg));
	memset(v->bbg, 0, sizeof(v->bbg));
	memset(v->aobj, 0, sizeof(v->aobj));
	memset(v->bobj, 0, sizeof(v->bobj));
	memset(v->lcdc, 0, sizeof(v->lcdc));
	memset(v->arm7, 0, sizeof(v->arm7));
	memset(v->extpal_abg, 0, sizeof(v->extpal_abg));
	memset(v->extpal_bbg, 0, sizeof(v->extpal_bbg));
	v->extpal_aobj = 0;
	v->extpal_bobj = 0;
	memset(v->tex, 0, sizeof(v->tex));
	memset(v->texpal, 0, sizeof(v->texpal));

	for (unsigned b = 0; b < VRAM_BANK_COUNT; b++) {
		uint8_t c = v->cnt[b];
		if (!(c & 0x80u)) continue;
		unsigned mst = c & 7u, ofs = (c >> 3) & 3u;
		uint16_t bit = (uint16_t)(1u << b);
		switch (b) {
		case VRAM_A:
		case VRAM_B:
			mst &= 3u;
			if (mst == 0) mark_pages(v->lcdc, 42, lcdc_page_start[b], 8, b);
			else if (mst == 1) mark_pages(v->abg, 32, ofs * 8u, 8, b);
			else if (mst == 2) mark_pages(v->aobj, 16, (ofs & 1u) * 8u, 8, b);
			else if (mst == 3) v->tex[ofs] |= bit;
			break;
		case VRAM_C:
		case VRAM_D:
			if (mst == 0) mark_pages(v->lcdc, 42, lcdc_page_start[b], 8, b);
			else if (mst == 1) mark_pages(v->abg, 32, ofs * 8u, 8, b);
			else if (mst == 2) mark_pages(v->arm7, 16, (ofs & 1u) * 8u, 8, b);
			else if (mst == 3) v->tex[ofs] |= bit;
			else if (mst == 4) {
				if (b == VRAM_C) mark_pages(v->bbg, 8, 0, 8, b);
				else mark_pages(v->bobj, 8, 0, 8, b);
			}
			break;
		case VRAM_E:
			if (mst == 0) mark_pages(v->lcdc, 42, 32, 4, b);
			else if (mst == 1) mark_pages(v->abg, 32, 0, 4, b);
			else if (mst == 2) mark_pages(v->aobj, 16, 0, 4, b);
			else if (mst == 3) {
				for (int s = 0; s < 4; s++) v->texpal[s] |= bit;
			} else if (mst == 4) {
				for (int s = 0; s < 4; s++) v->extpal_abg[s] |= bit;
			}
			break;
		case VRAM_F:
		case VRAM_G:
			map_bank_fg(v, b, mst, ofs);
			break;
		case VRAM_H:
			mst &= 3u;
			if (mst == 0) mark_pages(v->lcdc, 42, 38, 2, b);
			else if (mst == 1) mark_pages(v->bbg, 8, 0, 2, b);
			else if (mst == 2) {
				for (int s = 0; s < 4; s++) v->extpal_bbg[s] |= bit;
			}
			break;
		case VRAM_I:
			mst &= 3u;
			if (mst == 0) mark_pages(v->lcdc, 42, 40, 1, b);
			else if (mst == 1) mark_pages(v->bbg, 8, 2, 1, b);
			else if (mst == 2) mark_pages(v->bobj, 8, 0, 1, b);
			else if (mst == 3) v->extpal_bobj |= bit;
			break;
		}
	}
}

void nds_vram_reset(nds_vram *v)
{
	memset(v, 0, sizeof(*v));
	v->map_ver = 1u;
}

void nds_vram_write_cnt(nds_vram *v, unsigned bank, uint8_t val)
{
	if (bank >= VRAM_BANK_COUNT) return;
	v->cnt[bank] = val;
	v->map_ver++;
	rebuild_maps(v);
}

static uint16_t page_mask_cpu(const nds_vram *v, uint32_t addr, bool is_arm7)
{
	if (is_arm7)
		return v->arm7[(addr >> 14) & 15u];
	switch ((addr >> 21) & 7u) {
	case 0: return v->abg[(addr >> 14) & 31u];           /* 0x06000000: 512K mirrored */
	case 1: return v->bbg[(addr >> 14) & 7u];            /* 0x06200000: 128K mirrored */
	case 2: return v->aobj[(addr >> 14) & 15u];          /* 0x06400000: 256K mirrored */
	case 3: return v->bobj[(addr >> 14) & 7u];           /* 0x06600000: 128K mirrored */
	case 4: {                                            /* 0x06800000: LCDC */
		unsigned p = (addr & 0xFFFFFu) >> 14;
		return p < 42u ? v->lcdc[p] : 0;
	}
	default: return 0;
	}
}

static uint32_t read_mask(const nds_vram *v, uint16_t mask, uint32_t addr, unsigned size)
{
	if (!mask) return 0;
	uint32_t out = 0;
	for (unsigned b = 0; mask; b++, mask >>= 1) {
		if (!(mask & 1u)) continue;
		const uint8_t *p = v->data + bank_offset[b] + (addr & (bank_size[b] - 1u));
		if (size == 1) out |= *p;
		else if (size == 2) out |= nds_rd16(p);
		else out |= nds_rd32(p);
	}
	return out;
}

static void write_mask(nds_vram *v, uint16_t mask, uint32_t addr, uint32_t val, unsigned size)
{
	for (unsigned b = 0; mask; b++, mask >>= 1) {
		if (!(mask & 1u)) continue;
		uint8_t *p = v->data + bank_offset[b] + (addr & (bank_size[b] - 1u));
		if (size == 1) *p = (uint8_t)val;
		else if (size == 2) nds_wr16(p, (uint16_t)val);
		else nds_wr32(p, val);
		v->bank_ver[b]++;
	}
}

uint8_t  nds_vram_read8(const nds_vram *v, uint32_t a, bool a7)  { return (uint8_t)read_mask(v, page_mask_cpu(v, a, a7), a, 1); }
uint16_t nds_vram_read16(const nds_vram *v, uint32_t a, bool a7) { return (uint16_t)read_mask(v, page_mask_cpu(v, a, a7), a & ~1u, 2); }
uint32_t nds_vram_read32(const nds_vram *v, uint32_t a, bool a7) { return read_mask(v, page_mask_cpu(v, a, a7), a & ~3u, 4); }

/* GBATEK: 8-bit writes to ARM9 VRAM are ignored; 8-bit writes to ARM7 VRAM succeed. */
void nds_vram_write8(nds_vram *v, uint32_t a, uint8_t val, bool a7)
{
	if (!a7) return;
	write_mask(v, page_mask_cpu(v, a, true), a, val, 1);
}
void nds_vram_write16(nds_vram *v, uint32_t a, uint16_t val, bool a7) { write_mask(v, page_mask_cpu(v, a, a7), a & ~1u, val, 2); }
void nds_vram_write32(nds_vram *v, uint32_t a, uint32_t val, bool a7) { write_mask(v, page_mask_cpu(v, a, a7), a & ~3u, val, 4); }

static uint16_t page_mask_ppu(const nds_vram *v, unsigned space, uint32_t off)
{
	switch (space) {
	case 0: return v->abg[(off >> 14) & 31u];
	case 1: return v->bbg[(off >> 14) & 7u];
	case 2: return v->aobj[(off >> 14) & 15u];
	case 3: return v->bobj[(off >> 14) & 7u];
	case 4: {
		unsigned p = (off >> 14);
		return p < 42u ? v->lcdc[p] : 0;
	}
	default: return 0;
	}
}

const uint8_t *nds_vram_ppu_page_ptr(const nds_vram *v, unsigned space, uint32_t off)
{
	uint16_t mask = page_mask_ppu(v, space, off);
	if (!mask) return NULL;
	if (mask & (mask - 1u)) return NDS_VRAM_PAGE_MULTI;
	unsigned b = (unsigned)__builtin_ctz(mask);
	return v->data + bank_offset[b] + ((off & ~0x3FFFu) & (bank_size[b] - 1u));
}

uint8_t nds_vram_ppu_read8(const nds_vram *v, unsigned space, uint32_t off)
{
	return (uint8_t)read_mask(v, page_mask_ppu(v, space, off), off, 1);
}
uint16_t nds_vram_ppu_read16(const nds_vram *v, unsigned space, uint32_t off)
{
	return (uint16_t)read_mask(v, page_mask_ppu(v, space, off), off & ~1u, 2);
}

uint16_t nds_vram_extpal_bg(const nds_vram *v, unsigned eng, unsigned slot, unsigned index)
{
	uint16_t mask = eng == 0 ? v->extpal_abg[slot & 3u] : v->extpal_bbg[slot & 3u];
	if (!mask) return 0;
	uint32_t out = 0;
	uint32_t byte_in_slot = (index & 0xFFFu) * 2u;
	for (unsigned b = 0; mask; b++, mask >>= 1) {
		if (!(mask & 1u)) continue;
		uint32_t bank_off = (b == VRAM_E || b == VRAM_H) ? ((slot & 3u) * 0x2000u + byte_in_slot)
		                                                 : ((slot & 1u) * 0x2000u + byte_in_slot);
		out |= nds_rd16(v->data + bank_offset[b] + (bank_off & (bank_size[b] - 1u)));
	}
	return (uint16_t)out;
}

uint16_t nds_vram_extpal_obj(const nds_vram *v, unsigned eng, unsigned index)
{
	uint16_t mask = eng == 0 ? v->extpal_aobj : v->extpal_bobj;
	if (!mask) return 0;
	return (uint16_t)read_mask(v, mask, (index & 0xFFFu) * 2u, 2);
}

uint8_t nds_vram_tex_read8(const nds_vram *v, uint32_t offset)
{
	unsigned slot = (offset >> 17) & 3u;
	return (uint8_t)read_mask(v, v->tex[slot], offset & 0x1FFFFu, 1);
}

uint16_t nds_vram_tex_read16(const nds_vram *v, uint32_t offset)
{
	unsigned slot = (offset >> 17) & 3u;
	return (uint16_t)read_mask(v, v->tex[slot], offset & 0x1FFFEu, 2);
}

uint16_t nds_vram_texpal_read16(const nds_vram *v, uint32_t offset)
{
	unsigned slot = (offset >> 14);
	if (slot >= 6u) return 0;
	uint16_t mask = v->texpal[slot];
	if (!mask) return 0;
	uint32_t out = 0;
	uint32_t in_slot = offset & 0x3FFEu;
	for (unsigned b = 0; mask; b++, mask >>= 1) {
		if (!(mask & 1u)) continue;
		uint32_t boff = (b == VRAM_E) ? (slot * 0x4000u + in_slot) : in_slot;
		out |= nds_rd16(v->data + bank_offset[b] + (boff & (bank_size[b] - 1u)));
	}
	return (uint16_t)out;
}

static uint32_t hash_bank_mask(const nds_vram *v, uint16_t mask)
{
	uint32_t h = v->map_ver * 2654435761u ^ ((uint32_t)mask << 16);
	for (unsigned b = 0; b < VRAM_BANK_COUNT; b++) {
		if (mask & (1u << b))
			h = (h ^ (v->bank_ver[b] + b * 0x9E37u)) * 16777619u;
	}
	return h ? h : 1u;
}

uint32_t nds_vram_space_ver(const nds_vram *v, unsigned space)
{
	const uint16_t *tbl = NULL;
	unsigned n = 0;
	switch (space) {
	case 0: tbl = v->abg; n = 32; break;
	case 1: tbl = v->bbg; n = 8; break;
	case 2: tbl = v->aobj; n = 16; break;
	case 3: tbl = v->bobj; n = 8; break;
	case 4: tbl = v->lcdc; n = 42; break;
	default: return 0;
	}
	uint16_t mask = 0;
	for (unsigned i = 0; i < n; i++) mask |= tbl[i];
	return hash_bank_mask(v, mask);
}

uint32_t nds_vram_tex_ver(const nds_vram *v)
{
	uint16_t mask = 0;
	for (unsigned s = 0; s < 4u; s++) mask |= v->tex[s];
	return hash_bank_mask(v, mask);
}

uint32_t nds_vram_texpal_ver(const nds_vram *v)
{
	uint16_t mask = 0;
	for (unsigned s = 0; s < 6u; s++) mask |= v->texpal[s];
	return hash_bank_mask(v, mask);
}

uint32_t nds_vram_extpal_ver(const nds_vram *v, unsigned eng, bool is_obj)
{
	uint16_t mask = 0;
	if (is_obj) {
		mask = (eng == 0) ? v->extpal_aobj : v->extpal_bobj;
	} else {
		const uint16_t *ep = (eng == 0) ? v->extpal_abg : v->extpal_bbg;
		for (unsigned s = 0; s < 4; s++) mask |= ep[s];
	}
	return hash_bank_mask(v, mask);
}
