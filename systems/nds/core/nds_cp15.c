/* ARM946E-S CP15 coprocessor: control register, ITCM/DTCM windows, MPU storage and WFI.
 * GPL-2.0-or-later. Written from ARM946E-S Technical Reference Manual and GBATEK CP15 section. */
#include <string.h>
#include "nds_internal.h"

/* Decode a TCM region register (CP15 c9, c1, 0/1): bits 1..5 encode virtual size = 512 << v (min 4 KiB). */
static uint32_t tcm_region_size(uint32_t reg)
{
	unsigned v = (reg >> 1) & 0x1Fu;
	if (v < 3u) v = 3u;
	if (v > 23u) v = 23u;
	return 512u << v;
}

static void update_ctrl(bb_nds *nds, uint32_t val)
{
	/* Read-only / fixed bits on ARM946E-S: bits 3..6 = 0xF (0x78), bits 20..31 = 0. */
	uint32_t mask = 0x000FF085u;
	uint32_t next = (val & mask) | 0x00000078u;
	bool changed = (nds->cp15.ctrl != next);
	nds->cp15.ctrl = next;
	nds->arm9.vector_base = (nds->cp15.ctrl & (1u << 13)) ? 0xFFFF0000u : 0x00000000u;
	nds->cp15.dtcm_en   = (nds->cp15.ctrl & (1u << 16)) != 0;
	nds->cp15.dtcm_load = (nds->cp15.ctrl & (1u << 17)) != 0;
	nds->cp15.itcm_en   = (nds->cp15.ctrl & (1u << 18)) != 0;
	nds->cp15.itcm_load = (nds->cp15.ctrl & (1u << 19)) != 0;
	if (changed)
		nds_jit_on_cp15_change(nds);
}

static void update_dtcm(bb_nds *nds, uint32_t val)
{
	bool changed = (nds->cp15.dtcm_reg != val);
	nds->cp15.dtcm_reg = val;
	nds->cp15.dtcm_base = val & 0xFFFFF000u;
	nds->cp15.dtcm_size = tcm_region_size(val);
	if (changed)
		nds_jit_on_cp15_change(nds);
}

static void update_itcm(bb_nds *nds, uint32_t val)
{
	bool changed = (nds->cp15.itcm_reg != val);
	nds->cp15.itcm_reg = val;
	nds->cp15.itcm_size = tcm_region_size(val);
	if (changed)
		nds_jit_on_cp15_change(nds);
}

void nds_cp15_reset(bb_nds *nds)
{
	memset(&nds->cp15, 0, sizeof(nds->cp15));
	update_ctrl(nds, 0x00002078u);   /* high vectors on, TCMs disabled until configured */
	update_dtcm(nds, 0x0000000Au);
	update_itcm(nds, 0x00000020u);
}

bool nds_cp15_read(void *ctx, unsigned cp, unsigned op1, unsigned crn, unsigned crm, unsigned op2, uint32_t *val)
{
	bb_nds *nds = ctx;
	if (cp != 15 || op1 != 0)
		return false;
	switch (crn) {
	case 0:
		if (crm != 0) return false;
		if (op2 == 0) { *val = 0x41059461u; return true; }       /* ARM946E-S main ID */
		if (op2 == 1) { *val = 0x0F0D2112u; return true; }       /* 8K ICache, 4K DCache */
		if (op2 == 2) { *val = 0x00140180u; return true; }       /* 32K ITCM, 16K DTCM */
		*val = 0x41059461u;
		return true;
	case 1:
		if (crm == 0 && op2 == 0) { *val = nds->cp15.ctrl; return true; }
		return false;
	case 2:
		if (crm == 0 && op2 == 0) { *val = nds->cp15.pu_dcachable; return true; }
		if (crm == 0 && op2 == 1) { *val = nds->cp15.pu_icachable; return true; }
		return false;
	case 3:
		if (crm == 0 && op2 == 0) { *val = nds->cp15.pu_buf; return true; }
		return false;
	case 5:
		if (crm == 0 && op2 == 2) { *val = nds->cp15.pu_dperm; return true; }
		if (crm == 0 && op2 == 3) { *val = nds->cp15.pu_iperm; return true; }
		*val = (op2 == 0) ? nds->cp15.pu_dperm : nds->cp15.pu_iperm;
		return true;
	case 6:
		if (crm < 8) { *val = nds->cp15.pu_region[crm]; return true; }
		return false;
	case 9:
		if (crm == 1 && op2 == 0) { *val = nds->cp15.dtcm_reg; return true; }
		if (crm == 1 && op2 == 1) { *val = nds->cp15.itcm_reg; return true; }
		*val = 0;
		return true;
	case 13:
		*val = nds->cp15.trace_id;
		return true;
	default:
		*val = 0;
		return true;
	}
}

bool nds_cp15_write(void *ctx, unsigned cp, unsigned op1, unsigned crn, unsigned crm, unsigned op2, uint32_t val)
{
	bb_nds *nds = ctx;
	if (nds->spec_active) {
		nds->spec_abort = true;
		nds->arm9.yield_req = true;
		return true;
	}
	if (cp != 15 || op1 != 0)
		return false;
	switch (crn) {
	case 1:
		if (crm == 0 && op2 == 0) { update_ctrl(nds, val); return true; }
		return false;
	case 2:
		if (crm == 0 && op2 == 0) { nds->cp15.pu_dcachable = val; return true; }
		if (crm == 0 && op2 == 1) { nds->cp15.pu_icachable = val; return true; }
		return false;
	case 3:
		if (crm == 0 && op2 == 0) { nds->cp15.pu_buf = val; return true; }
		return false;
	case 5:
		if (crm == 0 && (op2 == 0 || op2 == 2)) { nds->cp15.pu_dperm = val; return true; }
		if (crm == 0 && (op2 == 1 || op2 == 3)) { nds->cp15.pu_iperm = val; return true; }
		return false;
	case 6:
		if (crm < 8) { nds->cp15.pu_region[crm] = val; return true; }
		return false;
	case 7:
		if (crm == 0 && op2 == 4) {
			/* Wait for interrupt: halt ARM9 until (IE & IF) != 0 (GBATEK CP15 c7,c0,4). */
			if ((nds->ie[0] & nds->if_reg[0]) == 0)
				nds->arm9.halted = true;
		}
		/* All other c7 writes are cache clean/invalidate/drain hints: no-op on interpreter. */
		return true;
	case 9:
		if (crm == 1 && op2 == 0) { update_dtcm(nds, val); return true; }
		if (crm == 1 && op2 == 1) { update_itcm(nds, val); return true; }
		return true;
	case 13:
		nds->cp15.trace_id = val;
		return true;
	default:
		return true;
	}
}
