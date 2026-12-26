/* Nintendo DS memory map for ARM9 and ARM7. GPL-2.0-or-later.
 * Written from GBATEK "DS Memory Maps" (Main RAM, Shared WRAM, TCM, ARM7 WRAM, Palette, OAM, VRAM, I/O, BIOS). */
#include "nds_internal.h"

/* ---- Shared WRAM helpers (WRAMCNT 0..3) ------------------------------------ */
static uint8_t *swram_ptr_arm9(bb_nds *nds, uint32_t addr)
{
	switch (nds->wramcnt & 3u) {
	case 0: return nds->swram + (addr & 0x7FFFu);                  /* both 32K */
	case 1: return nds->swram + 0x4000u + (addr & 0x3FFFu);        /* second 16K */
	case 2: return nds->swram + (addr & 0x3FFFu);                  /* first 16K */
	default: return NULL;                                          /* none to ARM9 */
	}
}

static uint8_t *swram_ptr_arm7(bb_nds *nds, uint32_t addr)
{
	if (addr >= 0x03800000u)
		return nds->arm7_wram + (addr & 0xFFFFu);
	switch (nds->wramcnt & 3u) {
	case 0: return nds->arm7_wram + (addr & 0xFFFFu);              /* mirror ARM7 WRAM */
	case 1: return nds->swram + (addr & 0x3FFFu);                  /* first 16K */
	case 2: return nds->swram + 0x4000u + (addr & 0x3FFFu);        /* second 16K */
	default: return nds->swram + (addr & 0x7FFFu);                 /* both 32K */
	}
}

static uint32_t buf_rd(const uint8_t *p, unsigned size)
{
	if (size == 1) return *p;
	if (size == 2) return nds_rd16(p);
	return nds_rd32(p);
}

static void buf_wr(uint8_t *p, uint32_t val, unsigned size)
{
	if (size == 1) *p = (uint8_t)val;
	else if (size == 2) nds_wr16(p, (uint16_t)val);
	else nds_wr32(p, val);
}

static inline bool spec_log_undo(bb_nds *nds, uint32_t tag, const uint8_t *base, uint32_t off)
{
	if (nds->spec_undo_ptr >= nds->spec_undo_end) {
		nds->spec_abort = true;
		return false;
	}
	uint32_t aoff = off & ~3u;
	*nds->spec_undo_ptr++ = nds_rd32(base + aoff);
	*nds->spec_undo_ptr++ = tag | aoff;
	return true;
}

/* ---- ARM9 data and instruction memory access ------------------------------- */
static uint32_t arm9_read(bb_nds *nds, uint32_t addr, unsigned size, bool is_fetch)
{
	if (size == 2) addr &= ~1u;
	else if (size == 4) addr &= ~3u;

	/* ITCM: fixed base 0x00000000, virtual size cp15.itcm_size, physical 32 KiB mirrored. */
	if (nds->cp15.itcm_en && !nds->cp15.itcm_load && addr < nds->cp15.itcm_size)
		return buf_rd(nds->itcm + (addr & (NDS_ITCM_SIZE - 1u)), size);

	/* DTCM: data accesses only (never instruction fetches!). */
	if (!is_fetch && nds->cp15.dtcm_en && !nds->cp15.dtcm_load) {
		uint32_t off = addr - nds->cp15.dtcm_base;
		if (off < nds->cp15.dtcm_size)
			return buf_rd(nds->dtcm + (off & (NDS_DTCM_SIZE - 1u)), size);
	}

	switch (addr >> 24) {
	case 0x02:
		if (nds->spec_active) {
			if (nds->spec_w9[(addr & NDS_MAIN_RAM_MASK) >> 12] == nds->spec_epoch) {
				nds->spec_abort = true;
				nds->arm9.yield_req = true;
			}
		} else if (!is_fetch && nds->in_arm9_step && !nds->arm7.halted) {
			nds_sched_sync_peer(nds);
		}
		return buf_rd(nds->main_ram + (addr & NDS_MAIN_RAM_MASK), size);
	case 0x03: {
		if (!nds->spec_active && nds->in_arm9_step) nds_sched_sync_peer(nds);
		uint8_t *p = swram_ptr_arm9(nds, addr);
		return p ? buf_rd(p, size) : 0;
	}
	case 0x04:
		return nds_io_read(nds, 0, addr, size);
	case 0x05:
		return buf_rd(nds->palette + (addr & (NDS_PALETTE_SIZE - 1u)), size);
	case 0x06:
		if (size == 1) return nds_vram_read8(&nds->vram, addr, false);
		if (size == 2) return nds_vram_read16(&nds->vram, addr, false);
		return nds_vram_read32(&nds->vram, addr, false);
	case 0x07:
		return buf_rd(nds->oam + (addr & (NDS_OAM_SIZE - 1u)), size);
	case 0x08: case 0x09: case 0x0A:
		return size == 1 ? 0xFFu : (size == 2 ? 0xFFFFu : 0xFFFFFFFFu);   /* GBA slot open bus */
	case 0xFF:
		if (addr >= 0xFFFF0000u) {
			uint32_t off = addr - 0xFFFF0000u;
			if (off + size <= NDS_BIOS9_SIZE)
				return buf_rd(nds->bios9 + off, size);
		}
		return 0;
	default:
		return 0;
	}
}

static void arm9_write(bb_nds *nds, uint32_t addr, uint32_t val, unsigned size)
{
	if (size == 2) addr &= ~1u;
	else if (size == 4) addr &= ~3u;

	if (nds->cp15.itcm_en && addr < nds->cp15.itcm_size) {
		uint32_t off = addr & (NDS_ITCM_SIZE - 1u);
		if (nds->spec_active) {
			if (nds->smc_itcm[off >> 12] || !spec_log_undo(nds, NDS_UNDO_REG_ITCM, nds->itcm, off)) {
				nds->spec_abort = true;
				nds->arm9.yield_req = true;
				return;
			}
		}
		buf_wr(nds->itcm + off, val, size);
		if (nds->smc_itcm[off >> 12])
			nds_jit_smc_hit(nds, NDS_SMC_REG_ITCM, off);
		return;
	}
	if (nds->cp15.dtcm_en) {
		uint32_t off = addr - nds->cp15.dtcm_base;
		if (off < nds->cp15.dtcm_size) {
			uint32_t doff = off & (NDS_DTCM_SIZE - 1u);
			if (nds->spec_active && !spec_log_undo(nds, NDS_UNDO_REG_DTCM, nds->dtcm, doff)) {
				nds->arm9.yield_req = true;
				return;
			}
			buf_wr(nds->dtcm + doff, val, size);
			return;
		}
	}

	switch (addr >> 24) {
	case 0x02: {
		uint32_t off = addr & NDS_MAIN_RAM_MASK;
		uint32_t page = off >> 12;
		if (nds->spec_active) {
			if ((nds->smc_main[page] & NDS_SMC_BIT_SPU)
			    || ((nds->smc_main[page] & NDS_SMC_BIT_CODE) && nds_jit_word_is_code(nds, NDS_SMC_REG_MAIN, off))
			    || nds->spec_r9[page] == nds->spec_epoch || nds->spec_w9[page] == nds->spec_epoch
			    || !spec_log_undo(nds, NDS_UNDO_REG_MAIN, nds->main_ram, off)) {
				nds->spec_abort = true;
				nds->arm9.yield_req = true;
				return;
			}
		} else if (nds->in_arm9_step && !nds->arm7.halted) {
			nds_sched_sync_peer(nds);
		}
		if (!nds->spec_active && (nds->smc_main[page] & NDS_SMC_BIT_SPU)) {
			nds_sched_sync_devices(nds);
			nds_spu_flush(nds);
		}
		buf_wr(nds->main_ram + off, val, size);
		if (!nds->spec_active) nds->rw_dirty_main[page] = 1u;
		if (nds->smc_main[page] & NDS_SMC_BIT_CODE)
			nds_jit_smc_hit(nds, NDS_SMC_REG_MAIN, off);
		break;
	}
	case 0x03: {
		if (!nds->spec_active && nds->in_arm9_step && !nds->arm7.halted)
			nds_sched_sync_peer(nds);
		uint8_t *p = swram_ptr_arm9(nds, addr);
		if (p) {
			uint32_t off = (uint32_t)(p - nds->swram);
			if (nds->spec_active) {
				if (nds->smc_swram[off >> 12] || !spec_log_undo(nds, NDS_UNDO_REG_SWRAM, nds->swram, off)) {
					nds->spec_abort = true;
					nds->arm9.yield_req = true;
					return;
				}
			}
			buf_wr(p, val, size);
			if (nds->smc_swram[off >> 12])
				nds_jit_smc_hit(nds, NDS_SMC_REG_SWRAM, off);
		}
		break;
	}
	case 0x04:
		nds_io_write(nds, 0, addr, val, size);
		break;
	case 0x05:
		/* GBATEK: 8-bit writes to Palette RAM are ignored on NDS. */
		if (size >= 2) {
			uint32_t off = addr & (NDS_PALETTE_SIZE - 1u);
			unsigned eng = (off >> 10) & 1u;
			if (nds->spec_active) {
				if ((nds->gpu2d_defer && nds->vcount > 0 && nds->vcount < NDS_SCANLINES_VIS && nds->gpu2d_on_midframe_write)
				    || !spec_log_undo(nds, NDS_UNDO_REG_PAL, nds->palette, off)) {
					nds->spec_abort = true;
					nds->arm9.yield_req = true;
					return;
				}
			} else if (nds->gpu2d_defer && nds->vcount > 0 && nds->vcount < NDS_SCANLINES_VIS && nds->gpu2d_on_midframe_write) {
				nds->gpu2d_on_midframe_write(nds, 1u << eng);
			}
			buf_wr(nds->palette + off, val, size);
			nds->pal_ver[eng]++;
		}
		break;
	case 0x06:
		if (nds->spec_active) { nds->spec_abort = true; nds->arm9.yield_req = true; return; }
		if (size >= 2) {
			if (nds->gpu2d_defer && nds->vcount > 0 && nds->vcount < NDS_SCANLINES_VIS && nds->gpu2d_on_midframe_write)
				nds->gpu2d_on_midframe_write(nds, 3u);
			if (size == 2) nds_vram_write16(&nds->vram, addr, (uint16_t)val, false);
			else nds_vram_write32(&nds->vram, addr, val, false);
		}
		break;
	case 0x07:
		/* GBATEK: 8-bit writes to OAM are ignored on NDS. */
		if (size >= 2) {
			uint32_t off = addr & (NDS_OAM_SIZE - 1u);
			unsigned eng = (off >> 10) & 1u;
			if (nds->spec_active) {
				if ((nds->gpu2d_defer && nds->vcount > 0 && nds->vcount < NDS_SCANLINES_VIS && nds->gpu2d_on_midframe_write)
				    || !spec_log_undo(nds, NDS_UNDO_REG_OAM, nds->oam, off)) {
					nds->spec_abort = true;
					nds->arm9.yield_req = true;
					return;
				}
			} else if (nds->gpu2d_defer && nds->vcount > 0 && nds->vcount < NDS_SCANLINES_VIS && nds->gpu2d_on_midframe_write) {
				nds->gpu2d_on_midframe_write(nds, 1u << eng);
			}
			buf_wr(nds->oam + off, val, size);
			nds->oam_ver[eng]++;
		}
		break;
	default:
		break;
	}
}

/* ---- ARM7 memory access ---------------------------------------------------- */
static uint32_t arm7_read(bb_nds *nds, uint32_t addr, unsigned size)
{
	if (size == 2) addr &= ~1u;
	else if (size == 4) addr &= ~3u;

	switch (addr >> 24) {
	case 0x00:
		if (addr + size <= NDS_BIOS7_SIZE)
			return buf_rd(nds->bios7 + addr, size);
		return 0;
	case 0x02:
		if (nds->spec_active)
			nds->spec_r9[(addr & NDS_MAIN_RAM_MASK) >> 12] = nds->spec_epoch;
		return buf_rd(nds->main_ram + (addr & NDS_MAIN_RAM_MASK), size);
	case 0x03:
		return buf_rd(swram_ptr_arm7(nds, addr), size);
	case 0x04:
		return nds_io_read(nds, 1, addr, size);
	case 0x06:
		if (size == 1) return nds_vram_read8(&nds->vram, addr, true);
		if (size == 2) return nds_vram_read16(&nds->vram, addr, true);
		return nds_vram_read32(&nds->vram, addr, true);
	case 0x08: case 0x09: case 0x0A:
		return size == 1 ? 0xFFu : (size == 2 ? 0xFFFFu : 0xFFFFFFFFu);
	default:
		return 0;
	}
}

static void arm7_write(bb_nds *nds, uint32_t addr, uint32_t val, unsigned size)
{
	if (size == 2) addr &= ~1u;
	else if (size == 4) addr &= ~3u;

	switch (addr >> 24) {
	case 0x02: {
		uint32_t off = addr & NDS_MAIN_RAM_MASK;
		uint32_t page = off >> 12;
		if (nds->spec_active) {
			if ((nds->smc_main[page] & NDS_SMC_BIT_SPU)
			    || ((nds->smc_main[page] & NDS_SMC_BIT_CODE) && nds_jit_word_is_code(nds, NDS_SMC_REG_MAIN, off))
			    || !spec_log_undo(nds, NDS_UNDO_REG_MAIN, nds->main_ram, off)) {
				nds->spec_abort = true;
				nds->arm7.yield_req = true;
				return;
			}
			nds->spec_r9[page] = nds->spec_epoch;
			nds->spec_w9[page] = nds->spec_epoch;
		}
		if (!nds->spec_active && (nds->smc_main[page] & NDS_SMC_BIT_SPU)) {
			nds_sched_sync_devices(nds);
			nds_spu_flush(nds);
		}
		buf_wr(nds->main_ram + off, val, size);
		if (!nds->spec_active) nds->rw_dirty_main[page] = 1u;
		if (nds->smc_main[page] & NDS_SMC_BIT_CODE)
			nds_jit_smc_hit(nds, NDS_SMC_REG_MAIN, off);
		break;
	}
	case 0x03: {
		uint8_t *p = swram_ptr_arm7(nds, addr);
		if (p >= nds->arm7_wram && p < nds->arm7_wram + NDS_ARM7_WRAM_SIZE) {
			uint32_t off = (uint32_t)(p - nds->arm7_wram);
			if (nds->spec_active) {
				if ((nds->smc_arm7_wram[off >> 12] && nds_jit_word_is_code(nds, NDS_SMC_REG_ARM7_WRAM, off))
				    || !spec_log_undo(nds, NDS_UNDO_REG_ARM7_WRAM, nds->arm7_wram, off)) {
					nds->spec_abort = true;
					nds->arm7.yield_req = true;
					return;
				}
			}
			buf_wr(p, val, size);
			if (nds->smc_arm7_wram[off >> 12])
				nds_jit_smc_hit(nds, NDS_SMC_REG_ARM7_WRAM, off);
		} else {
			uint32_t off = (uint32_t)(p - nds->swram);
			if (nds->spec_active) {
				if (nds->smc_swram[off >> 12] || !spec_log_undo(nds, NDS_UNDO_REG_SWRAM, nds->swram, off)) {
					nds->spec_abort = true;
					nds->arm7.yield_req = true;
					return;
				}
			}
			buf_wr(p, val, size);
			if (nds->smc_swram[off >> 12])
				nds_jit_smc_hit(nds, NDS_SMC_REG_SWRAM, off);
		}
		break;
	}
	case 0x04:
		nds_io_write(nds, 1, addr, val, size);
		break;
	case 0x06:
		if (nds->spec_active) { nds->spec_abort = true; nds->arm7.yield_req = true; return; }
		if (size == 1) nds_vram_write8(&nds->vram, addr, (uint8_t)val, true);
		else if (size == 2) nds_vram_write16(&nds->vram, addr, (uint16_t)val, true);
		else nds_vram_write32(&nds->vram, addr, val, true);
		break;
	default:
		break;
	}
}

/* ---- Direct C entry points (used by DMA, BIOS, tests) ---------------------- */
uint8_t  nds_arm9_read8(bb_nds *nds, uint32_t a)  { return (uint8_t)arm9_read(nds, a, 1, false); }
uint16_t nds_arm9_read16(bb_nds *nds, uint32_t a) { return (uint16_t)arm9_read(nds, a, 2, false); }
uint32_t nds_arm9_read32(bb_nds *nds, uint32_t a) { return arm9_read(nds, a, 4, false); }
void nds_arm9_write8(bb_nds *nds, uint32_t a, uint8_t v)   { arm9_write(nds, a, v, 1); }
void nds_arm9_write16(bb_nds *nds, uint32_t a, uint16_t v) { arm9_write(nds, a, v, 2); }
void nds_arm9_write32(bb_nds *nds, uint32_t a, uint32_t v) { arm9_write(nds, a, v, 4); }

uint8_t  nds_arm7_read8(bb_nds *nds, uint32_t a)  { return (uint8_t)arm7_read(nds, a, 1); }
uint16_t nds_arm7_read16(bb_nds *nds, uint32_t a) { return (uint16_t)arm7_read(nds, a, 2); }
uint32_t nds_arm7_read32(bb_nds *nds, uint32_t a) { return arm7_read(nds, a, 4); }
void nds_arm7_write8(bb_nds *nds, uint32_t a, uint8_t v)   { arm7_write(nds, a, v, 1); }
void nds_arm7_write16(bb_nds *nds, uint32_t a, uint16_t v) { arm7_write(nds, a, v, 2); }
void nds_arm7_write32(bb_nds *nds, uint32_t a, uint32_t v) { arm7_write(nds, a, v, 4); }

/* ---- bb_arm_bus callbacks -------------------------------------------------- */
static uint32_t b9_fetch32(void *c, uint32_t a) { return arm9_read(c, a, 4, true); }
static uint16_t b9_fetch16(void *c, uint32_t a) { return (uint16_t)arm9_read(c, a, 2, true); }
static uint32_t b9_read32(void *c, uint32_t a)  { return arm9_read(c, a, 4, false); }
static uint16_t b9_read16(void *c, uint32_t a)  { return (uint16_t)arm9_read(c, a, 2, false); }
static uint8_t  b9_read8(void *c, uint32_t a)   { return (uint8_t)arm9_read(c, a, 1, false); }
static void b9_write32(void *c, uint32_t a, uint32_t v) { arm9_write(c, a, v, 4); }
static void b9_write16(void *c, uint32_t a, uint16_t v) { arm9_write(c, a, v, 2); }
static void b9_write8(void *c, uint32_t a, uint8_t v)   { arm9_write(c, a, v, 1); }

static uint32_t b7_fetch32(void *c, uint32_t a) { return arm7_read(c, a, 4); }
static uint16_t b7_fetch16(void *c, uint32_t a) { return (uint16_t)arm7_read(c, a, 2); }
static uint32_t b7_read32(void *c, uint32_t a)  { return arm7_read(c, a, 4); }
static uint16_t b7_read16(void *c, uint32_t a)  { return (uint16_t)arm7_read(c, a, 2); }
static uint8_t  b7_read8(void *c, uint32_t a)   { return (uint8_t)arm7_read(c, a, 1); }
static void b7_write32(void *c, uint32_t a, uint32_t v) { arm7_write(c, a, v, 4); }
static void b7_write16(void *c, uint32_t a, uint16_t v) { arm7_write(c, a, v, 2); }
static void b7_write8(void *c, uint32_t a, uint8_t v)   { arm7_write(c, a, v, 1); }

bb_arm_bus nds_bus_arm9(bb_nds *nds)
{
	return (bb_arm_bus){
		.ctx = nds,
		.fetch32 = b9_fetch32, .fetch16 = b9_fetch16,
		.read32 = b9_read32, .read16 = b9_read16, .read8 = b9_read8,
		.write32 = b9_write32, .write16 = b9_write16, .write8 = b9_write8,
		.cp_read = nds_cp15_read, .cp_write = nds_cp15_write,
		.swi = nds_bios_swi9
	};
}

bb_arm_bus nds_bus_arm7(bb_nds *nds)
{
	return (bb_arm_bus){
		.ctx = nds,
		.fetch32 = b7_fetch32, .fetch16 = b7_fetch16,
		.read32 = b7_read32, .read16 = b7_read16, .read8 = b7_read8,
		.write32 = b7_write32, .write16 = b7_write16, .write8 = b7_write8,
		.cp_read = NULL, .cp_write = NULL,
		.swi = nds_bios_swi7
	};
}
