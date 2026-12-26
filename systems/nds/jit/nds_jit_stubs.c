/* Shared out-of-line ARMv6K memory fast-path stubs and C slow-path wrappers for the NDS JIT.
 * GPL-2.0-or-later. Written cleanly from GBATEK memory maps and the ARM ARM. */
#include <stddef.h>
#include "arm_emit.h"
#include "arm_internal.h"

_Static_assert(offsetof(bb_nds, rw_dirty_main) - offsetof(bb_nds, smc_main) == NDS_SMC_MAIN_PAGES,
               "rw_dirty_main must sit immediately after smc_main at offset +1024");
_Static_assert(offsetof(bb_nds, spec_r9) - offsetof(bb_nds, smc_main) == NDS_SMC_MAIN_PAGES * 2u,
               "spec_r9 must sit at smc_main + 2048");
_Static_assert(offsetof(bb_nds, spec_w9) - offsetof(bb_nds, smc_main) == NDS_SMC_MAIN_PAGES * 3u,
               "spec_w9 must sit at smc_main + 3072");

/* ---- C slow-path wrappers (called from assembly stubs on I/O, VRAM, mirrors, unaligned, SMC) ---- */
static uint32_t jit_slow_read32(nds_jit_rt *rt, uint32_t addr)
{
	uint32_t v = (rt->cpu_idx == 0) ? nds_arm9_read32(rt->nds, addr & ~3u)
	                                : nds_arm7_read32(rt->nds, addr & ~3u);
	return ror32(v, (addr & 3u) * 8u);
}

static uint32_t jit_slow_read16(nds_jit_rt *rt, uint32_t addr)
{
	uint32_t v = (rt->cpu_idx == 0) ? nds_arm9_read16(rt->nds, addr & ~1u)
	                                : nds_arm7_read16(rt->nds, addr & ~1u);
	return (rt->cpu_idx == 1 && (addr & 1u)) ? ror32(v, 8u) : v;
}

static uint32_t jit_slow_read16s(nds_jit_rt *rt, uint32_t addr)
{
	if (rt->cpu_idx == 1 && (addr & 1u))
		return (uint32_t)(int32_t)(int8_t)nds_arm7_read8(rt->nds, addr);
	uint16_t v = (rt->cpu_idx == 0) ? nds_arm9_read16(rt->nds, addr & ~1u)
	                                : nds_arm7_read16(rt->nds, addr & ~1u);
	return (uint32_t)(int32_t)(int16_t)v;
}

static uint32_t jit_slow_read8(nds_jit_rt *rt, uint32_t addr)
{
	return (rt->cpu_idx == 0) ? nds_arm9_read8(rt->nds, addr)
	                          : nds_arm7_read8(rt->nds, addr);
}

static uint32_t jit_slow_read8s(nds_jit_rt *rt, uint32_t addr)
{
	uint8_t v = (rt->cpu_idx == 0) ? nds_arm9_read8(rt->nds, addr)
	                               : nds_arm7_read8(rt->nds, addr);
	return (uint32_t)(int32_t)(int8_t)v;
}

static inline uint32_t check_need_exit(const nds_jit_rt *rt)
{
	const bb_arm *c = rt->cpu;
	if (rt->smc_self_hit || rt->spec_conflict || rt->nds->spec_abort || c->halted || c->yield_req) return 1u;
	if (c->irq_line && !(c->cpsr & BB_PSR_I)) return 1u;
	if (c->fiq_line && !(c->cpsr & BB_PSR_F)) return 1u;
	return 0u;
}

static uint32_t jit_slow_write32(nds_jit_rt *rt, uint32_t addr, uint32_t val)
{
	rt->nds->spec_undo_ptr = rt->spec_undo_ptr;
	if (rt->cpu_idx == 0) nds_arm9_write32(rt->nds, addr & ~3u, val);
	else nds_arm7_write32(rt->nds, addr & ~3u, val);
	rt->spec_undo_ptr = rt->nds->spec_undo_ptr;
	return check_need_exit(rt);
}

static uint32_t jit_slow_write16(nds_jit_rt *rt, uint32_t addr, uint32_t val)
{
	rt->nds->spec_undo_ptr = rt->spec_undo_ptr;
	if (rt->cpu_idx == 0) nds_arm9_write16(rt->nds, addr & ~1u, (uint16_t)val);
	else nds_arm7_write16(rt->nds, addr & ~1u, (uint16_t)val);
	rt->spec_undo_ptr = rt->nds->spec_undo_ptr;
	return check_need_exit(rt);
}

static uint32_t jit_slow_write8(nds_jit_rt *rt, uint32_t addr, uint32_t val)
{
	rt->nds->spec_undo_ptr = rt->spec_undo_ptr;
	if (rt->cpu_idx == 0) nds_arm9_write8(rt->nds, addr, (uint8_t)val);
	else nds_arm7_write8(rt->nds, addr, (uint8_t)val);
	rt->spec_undo_ptr = rt->nds->spec_undo_ptr;
	return check_need_exit(rt);
}

static uint32_t jit_smc_notify(nds_jit_rt *rt, uint32_t region, uint32_t offset)
{
	nds_jit_smc_hit(rt->nds, region, offset);
	return rt->smc_self_hit;
}

static uint32_t jit_exc_return(nds_jit_rt *rt, uint32_t res, uint32_t host_cpsr)
{
	bb_arm *c = rt->cpu;
	c->cpsr = (c->cpsr & ~0xF8000000u) | (host_cpsr & 0xF8000000u);
	arm_restore_cpsr_from_spsr(c);
	return (c->cpsr & BB_PSR_T) ? (res & ~1u) : (res & ~3u);
}

static uint32_t jit_msr_cpsr(nds_jit_rt *rt, uint32_t field_mask, uint32_t value, uint32_t host_cpsr)
{
	bb_arm *c = rt->cpu;
	uint32_t fmask = (rt->cpu_idx == 0) ? 0xF8000000u : 0xF0000000u;
	c->cpsr = (c->cpsr & ~fmask) | (host_cpsr & fmask);
	arm_msr(c, false, field_mask, value);
	return check_need_exit(rt);
}

static void jit_cp15_wfi(nds_jit_rt *rt)
{
	bb_nds *nds = rt->nds;
	if (nds->spec_active) {
		nds->spec_abort = true;
		nds->arm9.yield_req = true;
		return;
	}
	if ((nds->ie[0] & nds->if_reg[0]) == 0u)
		nds->arm9.halted = true;
}

/* ---- Refresh flat fast-path pointers/limits when CP15 or WRAMCNT changes ---- */
void nds_jit_refresh_fast_paths(nds_jit *jit, bb_nds *nds)
{
	if (!jit) return;

	/* ARM9: Main RAM fast-path safe iff neither ITCM nor DTCM overlaps 0x02000000..0x023FFFFF. */
	nds_jit_rt *r9 = &jit->cpu[0].rt;
	const nds_cp15 *cp = &nds->cp15;
	r9->dtcm_reg = cp->dtcm_reg;
	r9->itcm_reg = cp->itcm_reg;
	bool itcm_over_main = cp->itcm_en && !cp->itcm_load && cp->itcm_size > 0x02000000u;
	bool itcm_wr_over_main = cp->itcm_en && cp->itcm_size > 0x02000000u;
	bool dtcm_over_main = cp->dtcm_en
		&& cp->dtcm_base < 0x02400000u
		&& (uint64_t)cp->dtcm_base + cp->dtcm_size > 0x02000000u;
	r9->main_ram = nds->main_ram;
	r9->main_ram_limit_base = (itcm_over_main || itcm_wr_over_main || dtcm_over_main) ? 0u : NDS_MAIN_RAM_SIZE;
	r9->main_ram_limit = nds->arm7.halted ? r9->main_ram_limit_base : 0u;
	r9->main_ram_fast_limit = (r9->spec_epoch == 0u) ? r9->main_ram_limit : 0u;
	r9->main_ram_fast_limit_h = r9->main_ram_fast_limit >> 1;
	r9->main_ram_fast_limit_w = r9->main_ram_fast_limit >> 2;
	r9->smc_main = nds->smc_main;

	/* ARM9 DTCM fast-path safe iff DTCM enabled and does not overlap ITCM. */
	bool dtcm_under_itcm = cp->itcm_en && cp->dtcm_base < cp->itcm_size;
	uint32_t dtcm_lim = cp->dtcm_size < NDS_DTCM_SIZE ? cp->dtcm_size : NDS_DTCM_SIZE;
	r9->tcm_or_wram = nds->dtcm;
	r9->tcm_or_wram_base = cp->dtcm_base;
	r9->tcm_read_limit  = (cp->dtcm_en && !cp->dtcm_load && !dtcm_under_itcm) ? dtcm_lim : 0u;
	r9->tcm_read_limit_h = r9->tcm_read_limit >> 1;
	r9->tcm_read_limit_w = r9->tcm_read_limit >> 2;
	r9->tcm_write_limit = (cp->dtcm_en && !dtcm_under_itcm) ? dtcm_lim : 0u;
	r9->tcm_write_fast_limit = (r9->spec_epoch == 0u) ? r9->tcm_write_limit : 0u;
	r9->itcm = nds->itcm;
	r9->itcm_read_limit = (cp->itcm_en && !cp->itcm_load) ? cp->itcm_size : 0u;
	r9->smc_wram = NULL;

	/* ARM7: Main RAM and 64 KiB private WRAM (0x03800000..0x0380FFFF) are always direct! */
	nds_jit_rt *r7 = &jit->cpu[1].rt;
	r7->main_ram = nds->main_ram;
	r7->main_ram_limit_base = NDS_MAIN_RAM_SIZE;
	r7->main_ram_limit = NDS_MAIN_RAM_SIZE;
	r7->main_ram_fast_limit = (r7->spec_epoch == 0u) ? NDS_MAIN_RAM_SIZE : 0u;
	r7->main_ram_fast_limit_h = r7->main_ram_fast_limit >> 1;
	r7->main_ram_fast_limit_w = r7->main_ram_fast_limit >> 2;
	r7->smc_main = nds->smc_main;
	r7->tcm_or_wram = nds->arm7_wram;
	r7->tcm_or_wram_base = 0x03800000u;
	r7->tcm_read_limit = NDS_ARM7_WRAM_SIZE;
	r7->tcm_read_limit_h = NDS_ARM7_WRAM_SIZE >> 1;
	r7->tcm_read_limit_w = NDS_ARM7_WRAM_SIZE >> 2;
	r7->tcm_write_limit = NDS_ARM7_WRAM_SIZE;
	r7->tcm_write_fast_limit = (r7->spec_epoch == 0u) ? NDS_ARM7_WRAM_SIZE : 0u;
	/* Reuse ARM7 itcm/itcm_read_limit for 0x03000000..0x037FFFFF SWRAM / arm7_wram-mirror reads. */
	switch (nds->wramcnt & 3u) {
	case 0: r7->itcm = nds->arm7_wram;       r7->itcm_read_limit = 0xFFFFu; break;
	case 1: r7->itcm = nds->swram;           r7->itcm_read_limit = 0x3FFFu; break;
	case 2: r7->itcm = nds->swram + 0x4000u; r7->itcm_read_limit = 0x3FFFu; break;
	default: r7->itcm = nds->swram;          r7->itcm_read_limit = 0x7FFFu; break;
	}
	r7->smc_wram = nds->smc_arm7_wram;
}

/* ---- Emit ARMv6K shared exit trampoline & per-CPU memory fast-path stubs ---- */
static void *emit_exit_tramp(nds_emit *e)
{
	void *entry = ae_here(e);
	/* Inputs: r0=next_pc, r1=last_link, r9=cycles_rem, r4..r8=guest r0..r4, CPSR=guest NZCVQ. */
	ae_mrs(e, AE_AL, 2);                                                      /* mrs r2, cpsr */
	ae_stmia(e, AE_AL, JIT_REG_CPU, false, 0x01F0u);                          /* stmia r11, {r4-r8} */
	ae_str_imm(e, AE_AL, 0, JIT_REG_CPU, JIT_OFF_PC);                         /* str r0, [r11, #60] */
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_CPU, JIT_OFF_CPSR);                       /* ldr r3, [r11, #64] */
	ae_bic_imm(e, AE_AL, 3, 3, 0xF8000000u);                                  /* bic r3, r3, #0xF8000000 */
	ae_and_imm(e, AE_AL, 2, 2, 0xF8000000u);                                  /* and r2, r2, #0xF8000000 */
	ae_dp_reg(e, AE_AL, AE_ORR, false, 3, 3, 2, AE_LSL, 0);                   /* orr r3, r3, r2 */
	ae_str_imm(e, AE_AL, 3, JIT_REG_CPU, JIT_OFF_CPSR);                       /* str r3, [r11, #64] */
	ae_str_imm(e, AE_AL, 1, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, last_link));
	ae_mov(e, AE_AL, 0, JIT_REG_CYC);                                         /* mov r0, r9 */
	ae_add_imm(e, AE_AL, false, 13, 13, 12u);                                 /* add sp, sp, #12 */
	ae_pop(e, AE_AL, 0x8FF0u);                                                /* pop {r4-r11, pc} */
	return entry;
}

/* kind: 0=u32, 1=u16, 2=s16, 3=u8, 4=s8 */
static void *emit_read_stub(nds_emit *e, unsigned cpu_idx, unsigned kind, int32_t slow_fn_off, void **out_tcm)
{
	void *entry = ae_here(e);
	/* Fast path 1a: Branchless 6-insn non-speculative Main RAM load (bounds + alignment fused!) */
	ae_sub_imm(e, AE_AL, false, 2, 0, 0x02000000u);
	if (kind == 0) {
		ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, main_ram_fast_limit_w));
		ae_dp_reg(e, AE_AL, AE_CMP, true, 0, 3, 2, AE_ROR, 2);
	} else if (kind == 1 || kind == 2) {
		ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, main_ram_fast_limit_h));
		ae_dp_reg(e, AE_AL, AE_CMP, true, 0, 3, 2, AE_ROR, 1);
	} else {
		ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, main_ram_fast_limit));
		ae_cmp_reg(e, AE_AL, 3, 2);
	}
	ae_ldr_imm(e, AE_HI, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, main_ram));
	if (kind == 0) ae_ldr_reg(e, AE_HI, false, 0, 3, 2, AE_LSL, 0);
	else if (kind == 1) ae_ldrh_reg(e, AE_HI, 0, 3, 2);
	else if (kind == 2) ae_ldrsh_reg(e, AE_HI, 0, 3, 2);
	else if (kind == 3) ae_ldr_reg(e, AE_HI, true, 0, 3, 2, AE_LSL, 0);
	else ae_ldrsb_reg(e, AE_HI, 0, 3, 2);
	ae_bx(e, AE_HI, 14);
	uint32_t *b_slow1 = NULL;

	/* Fast path 1b: Speculative Main RAM (ARM7 runs FIRST -> marks spec_r9; ARM9 runs SECOND -> checks spec_w9) */
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, main_ram_limit));
	ae_cmp_reg(e, AE_AL, 2, 3);
	uint32_t *b_tcm = ae_b_placeholder(e, AE_CS);
	uint32_t *b_slow1b = NULL;
	if (kind == 0) {
		ae_tst_imm(e, AE_AL, 2, 3u);
		b_slow1b = ae_b_placeholder(e, AE_NE);
	} else if (kind == 1 || kind == 2) {
		ae_tst_imm(e, AE_AL, 2, 1u);
		b_slow1b = ae_b_placeholder(e, AE_NE);
	}
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, main_ram));
	if (kind == 0) ae_ldr_reg(e, AE_AL, false, 0, 3, 2, AE_LSL, 0);
	else if (kind == 1) ae_ldrh_reg(e, AE_AL, 0, 3, 2);
	else if (kind == 2) ae_ldrsh_reg(e, AE_AL, 0, 3, 2);
	else if (kind == 3) ae_ldr_reg(e, AE_AL, true, 0, 3, 2, AE_LSL, 0);
	else ae_ldrsb_reg(e, AE_AL, 0, 3, 2);
	if (cpu_idx == 1) {
		ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, smc_main));
		ae_dp_reg(e, AE_AL, AE_ADD, false, 3, 3, 2, AE_LSR, 12);
		ae_ldr_imm(e, AE_AL, 2, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, spec_epoch));
		ae_strb_imm(e, AE_AL, 2, 3, (int32_t)(NDS_SMC_MAIN_PAGES * 2u));
	} else {
		ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, smc_main));
		ae_dp_reg(e, AE_AL, AE_ADD, false, 3, 3, 2, AE_LSR, 12);
		ae_ldrb_imm(e, AE_AL, 3, 3, (int32_t)(NDS_SMC_MAIN_PAGES * 3u));
		ae_ldr_imm(e, AE_AL, 2, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, spec_epoch));
		ae_cmp_reg(e, AE_AL, 3, 2);
		ae_dp_imm(e, AE_EQ, AE_MOV, false, 2, 0, 1u);
		ae_str_imm(e, AE_EQ, 2, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, spec_conflict));
	}
	ae_bx(e, AE_AL, 14);

	/* Fast path 2: Branchless 6-insn ARM9 DTCM / ARM7 WRAM load (bounds + alignment fused!) */
	void *tcm_entry = ae_here(e);
	if (out_tcm) *out_tcm = tcm_entry;
	ae_patch_emit(e, b_tcm, tcm_entry);
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, tcm_or_wram_base));
	ae_dp_reg(e, AE_AL, AE_SUB, false, 2, 0, 3, AE_LSL, 0);
	if (kind == 0) {
		ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, tcm_read_limit_w));
		ae_dp_reg(e, AE_AL, AE_CMP, true, 0, 3, 2, AE_ROR, 2);
	} else if (kind == 1 || kind == 2) {
		ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, tcm_read_limit_h));
		ae_dp_reg(e, AE_AL, AE_CMP, true, 0, 3, 2, AE_ROR, 1);
	} else {
		ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, tcm_read_limit));
		ae_cmp_reg(e, AE_AL, 3, 2);
	}
	ae_ldr_imm(e, AE_HI, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, tcm_or_wram));
	if (kind == 0) ae_ldr_reg(e, AE_HI, false, 0, 3, 2, AE_LSL, 0);
	else if (kind == 1) ae_ldrh_reg(e, AE_HI, 0, 3, 2);
	else if (kind == 2) ae_ldrsh_reg(e, AE_HI, 0, 3, 2);
	else if (kind == 3) ae_ldr_reg(e, AE_HI, true, 0, 3, 2, AE_LSL, 0);
	else ae_ldrsb_reg(e, AE_HI, 0, 3, 2);
	ae_bx(e, AE_HI, 14);
	uint32_t *b_slow2 = NULL, *b_slow3 = NULL;

	/* Fast path 3: ARM9 ITCM (0x00000000..itcm_size, 32K mirror) / ARM7 SWRAM & WRAM mirror (0x03000000..0x037FFFFF) */
	uint32_t *b_slow4 = NULL, *b_slow5 = NULL;
	(void)b_slow2;
	if (cpu_idx == 0) {
		ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, itcm_read_limit));
		ae_cmp_reg(e, AE_AL, 0, 3);
		b_slow4 = ae_b_placeholder(e, AE_CS);
		if (kind == 0) {
			ae_tst_imm(e, AE_AL, 0, 3u);
			b_slow5 = ae_b_placeholder(e, AE_NE);
		} else if (kind == 1 || kind == 2) {
			ae_tst_imm(e, AE_AL, 0, 1u);
			b_slow5 = ae_b_placeholder(e, AE_NE);
		}
		ae_dp_reg(e, AE_AL, AE_MOV, false, 2, 0, 0, AE_LSL, 17);
		ae_dp_reg(e, AE_AL, AE_MOV, false, 2, 0, 2, AE_LSR, 17);
	} else {
		ae_sub_imm(e, AE_AL, false, 2, 0, 0x03000000u);
		ae_cmp_imm(e, AE_AL, 2, 0x00800000u);
		b_slow4 = ae_b_placeholder(e, AE_CS);
		if (kind == 0) {
			ae_tst_imm(e, AE_AL, 2, 3u);
			b_slow5 = ae_b_placeholder(e, AE_NE);
		} else if (kind == 1 || kind == 2) {
			ae_tst_imm(e, AE_AL, 2, 1u);
			b_slow5 = ae_b_placeholder(e, AE_NE);
		}
		ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, itcm_read_limit));
		ae_dp_reg(e, AE_AL, AE_AND, false, 2, 2, 3, AE_LSL, 0);
	}
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, itcm));
	if (kind == 0) ae_ldr_reg(e, AE_AL, false, 0, 3, 2, AE_LSL, 0);
	else if (kind == 1) ae_ldrh_reg(e, AE_AL, 0, 3, 2);
	else if (kind == 2) ae_ldrsh_reg(e, AE_AL, 0, 3, 2);
	else if (kind == 3) ae_ldr_reg(e, AE_AL, true, 0, 3, 2, AE_LSL, 0);
	else ae_ldrsb_reg(e, AE_AL, 0, 3, 2);
	ae_bx(e, AE_AL, 14);

	/* Slow path: C helper (preserves r1, r12, and host NZCVQ!) */
	void *slow = ae_here(e);
	if (b_slow1) ae_patch_emit(e, b_slow1, slow);
	if (b_slow1b) ae_patch_emit(e, b_slow1b, slow);
	if (b_slow3) ae_patch_emit(e, b_slow3, slow);
	if (b_slow4) ae_patch_emit(e, b_slow4, slow);
	if (b_slow5) ae_patch_emit(e, b_slow5, slow);
	ae_mrs(e, AE_AL, 3);
	ae_push(e, AE_AL, (1u << 1) | (1u << 3) | (1u << 12) | (1u << 14));
	ae_str_imm(e, AE_AL, JIT_REG_CYC, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, cur_rem));
	ae_mov(e, AE_AL, 1, 0);
	ae_mov(e, AE_AL, 0, JIT_REG_RT);
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, slow_fn_off);
	ae_blx_reg(e, AE_AL, 3);
	ae_pop(e, AE_AL, (1u << 1) | (1u << 3) | (1u << 12) | (1u << 14));
	ae_msr_f_reg(e, AE_AL, 3);
	ae_bx(e, AE_AL, 14);
	return entry;
}

/* Helper: emit ARMv6K undo-log push for Main RAM (buf_off=main_ram, tag_off=0) or TCM/WRAM. */
static void emit_spec_undo_push(nds_emit *e, int32_t buf_ptr_off, bool with_tcm_tag)
{
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, spec_undo_ptr));
	ae_ldr_imm(e, AE_AL, 0, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, spec_undo_end));
	ae_cmp_reg(e, AE_AL, 3, 0);
	ae_dp_imm(e, AE_CS, AE_MOV, false, 0, 0, 1u);
	ae_str_imm(e, AE_CS, 0, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, spec_conflict));
	ae_bx(e, AE_CS, 14);
	ae_bic_imm(e, AE_AL, 0, 2, 3u);
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, buf_ptr_off);
	ae_ldr_reg(e, AE_AL, false, 0, 3, 0, AE_LSL, 0);
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, spec_undo_ptr));
	ae_str_imm(e, AE_AL, 0, 3, 0);
	ae_bic_imm(e, AE_AL, 0, 2, 3u);
	if (with_tcm_tag) {
		ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, spec_tcm_tag));
		ae_dp_reg(e, AE_AL, AE_ORR, false, 0, 0, 3, AE_LSL, 0);
		ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, spec_undo_ptr));
	}
	ae_str_imm(e, AE_AL, 0, 3, 4);
	ae_add_imm(e, AE_AL, false, 3, 3, 8u);
	ae_str_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, spec_undo_ptr));
}

/* Emit 6-insn little-endian 4-byte-word bitmap test on offset r2 (clobbers r0, r3; sets NE iff bit==1). */
static void emit_word_bitmap_test(nds_emit *e, int32_t bits_off)
{
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, bits_off);
	ae_ldr_reg(e, AE_AL, true, 3, 3, 2, AE_LSR, 5);
	ae_dp_reg(e, AE_AL, AE_MOV, false, 0, 0, 2, AE_LSR, 2);
	ae_and_imm(e, AE_AL, 0, 0, 7u);
	ae_dp_reg_rs(e, AE_AL, AE_MOV, false, 3, 0, 3, AE_LSR, 0);
	ae_tst_imm(e, AE_AL, 3, 1u);
}

static void emit_store_at(nds_emit *e, unsigned size)
{
	if (size == 4) ae_str_reg(e, AE_AL, false, 1, 3, 2, AE_LSL, 0);
	else if (size == 2) ae_strh_reg(e, AE_AL, 1, 3, 2);
	else ae_str_reg(e, AE_AL, true, 1, 3, 2, AE_LSL, 0);
}

static void emit_smc_notify_ret(nds_emit *e, uint32_t reg_id)
{
	ae_mrs(e, AE_AL, 3);
	ae_push(e, AE_AL, (1u << 2) | (1u << 3) | (1u << 12) | (1u << 14));
	ae_mov(e, AE_AL, 0, JIT_REG_RT);
	ae_mov_imm(e, AE_AL, 1, reg_id);
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, smc_notify));
	ae_blx_reg(e, AE_AL, 3);
	ae_pop(e, AE_AL, (1u << 2) | (1u << 3) | (1u << 12) | (1u << 14));
	ae_msr_f_reg(e, AE_AL, 3);
	ae_bx(e, AE_AL, 14);
}

/* size: 4=u32, 2=u16, 1=u8 */
static void *emit_write_stub(nds_emit *e, unsigned cpu_idx, unsigned size, int32_t slow_fn_off, void **out_tcm)
{
	void *entry = ae_here(e);
	/* Fast path 1a: Non-speculative Main RAM + 4 KiB SMC/SPU tag check (no spec_epoch branch!) */
	ae_sub_imm(e, AE_AL, false, 2, 0, 0x02000000u);
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, main_ram_fast_limit));
	ae_cmp_reg(e, AE_AL, 2, 3);
	uint32_t *b_spec_or_tcm = ae_b_placeholder(e, AE_CS);
	if (size == 4) ae_bic_imm(e, AE_AL, 2, 2, 3u);
	else if (size == 2) ae_bic_imm(e, AE_AL, 2, 2, 1u);

	/* Non-speculative Main RAM write: fast single-check when smc_main[page] == 0 (99.9% of writes!). */
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, smc_main));
	ae_dp_reg(e, AE_AL, AE_ADD, false, 3, 3, 2, AE_LSR, 12);
	ae_ldrb_imm(e, AE_AL, 0, 3, 0);
	ae_cmp_imm(e, AE_AL, 0, 0);
	uint32_t *b_tagged = ae_b_placeholder(e, AE_NE);
	ae_dp_imm(e, AE_AL, AE_MOV, false, 0, 0, 1u);
	ae_strb_imm(e, AE_AL, 0, 3, (int32_t)NDS_SMC_MAIN_PAGES); /* rw_dirty_main[page] = 1 */
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, main_ram));
	emit_store_at(e, size);
	ae_dp_imm(e, AE_AL, AE_MOV, false, 0, 0, 0);
	ae_bx(e, AE_AL, 14);

	/* Tagged Main RAM page (SPU sample or JIT code): flush SPU before writing, or notify SMC after. */
	ae_patch_emit(e, b_tagged, ae_here(e));
	ae_tst_imm(e, AE_AL, 0, NDS_SMC_BIT_SPU);
	uint32_t *b_spu_slow = ae_b_placeholder(e, AE_NE);
	ae_dp_imm(e, AE_AL, AE_MOV, false, 0, 0, 1u);
	ae_strb_imm(e, AE_AL, 0, 3, (int32_t)NDS_SMC_MAIN_PAGES);
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, main_ram));
	emit_store_at(e, size);
	emit_smc_notify_ret(e, NDS_SMC_REG_MAIN);

	/* Fast path 1b: Speculative Main RAM write (ARM7 runs FIRST -> marks spec_r9/w9; ARM9 runs SECOND -> checks spec_r9) */
	ae_patch_emit(e, b_spec_or_tcm, ae_here(e));
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, main_ram_limit));
	ae_cmp_reg(e, AE_AL, 2, 3);
	uint32_t *b_tcm = ae_b_placeholder(e, AE_CS);
	if (size == 4) ae_bic_imm(e, AE_AL, 2, 2, 3u);
	else if (size == 2) ae_bic_imm(e, AE_AL, 2, 2, 1u);
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, smc_main));
	ae_dp_reg(e, AE_AL, AE_ADD, false, 3, 3, 2, AE_LSR, 12);
	ae_ldrb_imm(e, AE_AL, 0, 3, 0);
	ae_cmp_imm(e, AE_AL, 0, 0);
	uint32_t *b_spec_clean = ae_b_placeholder(e, AE_EQ);
	ae_tst_imm(e, AE_AL, 0, NDS_SMC_BIT_SPU);
	uint32_t *b_spec_cf1 = ae_b_placeholder(e, AE_NE);
	emit_word_bitmap_test(e, (int32_t)offsetof(nds_jit_rt, smc_bits_main0));
	uint32_t *b_spec_cf2 = ae_b_placeholder(e, AE_NE);
	emit_word_bitmap_test(e, (int32_t)offsetof(nds_jit_rt, smc_bits_main1));
	uint32_t *b_spec_cf3 = ae_b_placeholder(e, AE_NE);
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, smc_main));
	ae_dp_reg(e, AE_AL, AE_ADD, false, 3, 3, 2, AE_LSR, 12);
	ae_patch_emit(e, b_spec_clean, ae_here(e));
	uint32_t *b_spec_cf4 = NULL;
	if (cpu_idx == 1) {
		ae_ldr_imm(e, AE_AL, 0, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, spec_epoch));
		ae_strb_imm(e, AE_AL, 0, 3, (int32_t)(NDS_SMC_MAIN_PAGES * 2u)); /* spec_r9 */
		ae_strb_imm(e, AE_AL, 0, 3, (int32_t)(NDS_SMC_MAIN_PAGES * 3u)); /* spec_w9 */
	} else {
		/* ARM9 write conflicts if ARM7 read OR wrote this page (spec_r9 covers R7 U W7!). */
		ae_ldrb_imm(e, AE_AL, 0, 3, (int32_t)(NDS_SMC_MAIN_PAGES * 2u));
		ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, spec_epoch));
		ae_cmp_reg(e, AE_AL, 0, 3);
		b_spec_cf4 = ae_b_placeholder(e, AE_EQ);
	}
	emit_spec_undo_push(e, (int32_t)offsetof(nds_jit_rt, main_ram), false);
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, main_ram));
	emit_store_at(e, size);
	ae_dp_imm(e, AE_AL, AE_MOV, false, 0, 0, 0);
	ae_bx(e, AE_AL, 14);

	void *spec_cf = ae_here(e);
	ae_patch_emit(e, b_spec_cf1, spec_cf);
	ae_patch_emit(e, b_spec_cf2, spec_cf);
	ae_patch_emit(e, b_spec_cf3, spec_cf);
	if (b_spec_cf4) ae_patch_emit(e, b_spec_cf4, spec_cf);
	ae_dp_imm(e, AE_AL, AE_MOV, false, 0, 0, 1u);
	ae_str_imm(e, AE_AL, 0, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, spec_conflict));
	ae_bx(e, AE_AL, 14);

	/* Fast path 2: ARM9 DTCM (no SMC) / ARM7 WRAM (with exact 4-byte-word SMC bitmap check!) */
	void *tcm_entry = ae_here(e);
	if (out_tcm) *out_tcm = tcm_entry;
	ae_patch_emit(e, b_tcm, tcm_entry);
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, tcm_or_wram_base));
	ae_dp_reg(e, AE_AL, AE_SUB, false, 2, 0, 3, AE_LSL, 0);
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, tcm_write_limit));
	ae_cmp_reg(e, AE_AL, 2, 3);
	uint32_t *b_slow = ae_b_placeholder(e, AE_CS);
	if (size == 4) ae_bic_imm(e, AE_AL, 2, 2, 3u);
	else if (size == 2) ae_bic_imm(e, AE_AL, 2, 2, 1u);

	/* Speculative undo log for DTCM / ARM7 WRAM BEFORE mutating! */
	ae_ldr_imm(e, AE_AL, 0, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, spec_epoch));
	ae_cmp_imm(e, AE_AL, 0, 0);
	uint32_t *b_nospec_t = ae_b_placeholder(e, AE_EQ);
	if (cpu_idx == 1) {
		emit_word_bitmap_test(e, (int32_t)offsetof(nds_jit_rt, smc_bits_wram));
		ae_b(e, AE_NE, spec_cf);
	}
	emit_spec_undo_push(e, (int32_t)offsetof(nds_jit_rt, tcm_or_wram), true);
	ae_patch_emit(e, b_nospec_t, ae_here(e));

	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, tcm_or_wram));
	emit_store_at(e, size);
	if (cpu_idx == 0) {
		ae_dp_imm(e, AE_AL, AE_MOV, false, 0, 0, 0);
		ae_bx(e, AE_AL, 14);
	} else {
		emit_word_bitmap_test(e, (int32_t)offsetof(nds_jit_rt, smc_bits_wram));
		ae_dp_imm(e, AE_EQ, AE_MOV, false, 0, 0, 0);
		ae_bx(e, AE_EQ, 14);
		emit_smc_notify_ret(e, NDS_SMC_REG_ARM7_WRAM);
	}

	/* Slow path: C helper (b_spu_slow reconstructs guest addr r0 = r2 + 0x02000000 first) */
	ae_patch_emit(e, b_spu_slow, ae_here(e));
	ae_add_imm(e, AE_AL, false, 0, 2, 0x02000000u);
	ae_patch_emit(e, b_slow, ae_here(e));
	ae_mrs(e, AE_AL, 3);
	ae_push(e, AE_AL, (1u << 2) | (1u << 3) | (1u << 12) | (1u << 14));
	ae_str_imm(e, AE_AL, JIT_REG_CYC, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, cur_rem));
	ae_mov(e, AE_AL, 2, 1);
	ae_mov(e, AE_AL, 1, 0);
	ae_mov(e, AE_AL, 0, JIT_REG_RT);
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, slow_fn_off);
	ae_blx_reg(e, AE_AL, 3);
	ae_pop(e, AE_AL, (1u << 2) | (1u << 3) | (1u << 12) | (1u << 14));
	ae_msr_f_reg(e, AE_AL, 3);
	ae_bx(e, AE_AL, 14);
	return entry;
}

static void *emit_msr_cpsr_stub(nds_emit *e)
{
	void *entry = ae_here(e);
	/* Fast path: field_mask == 1 (_c only), current mode != USR, same mode, no I/F 1->0 unmask. */
	ae_cmp_imm(e, AE_AL, 1, 1u);
	uint32_t *b_slow1 = ae_b_placeholder(e, AE_NE);
	ae_ldr_imm(e, AE_AL, 2, JIT_REG_CPU, JIT_OFF_CPSR);
	ae_and_imm(e, AE_AL, 3, 2, 0x1Fu);
	ae_cmp_imm(e, AE_AL, 3, BB_MODE_USR);
	uint32_t *b_slow2 = ae_b_placeholder(e, AE_EQ);
	ae_and_imm(e, AE_AL, 1, 0, 0x1Fu);
	ae_cmp_reg(e, AE_AL, 1, 3);
	uint32_t *b_slow3 = ae_b_placeholder(e, AE_NE);
	ae_dp_reg(e, AE_AL, AE_BIC, false, 3, 2, 0, AE_LSL, 0);
	ae_tst_imm(e, AE_AL, 3, 0xC0u);
	uint32_t *b_slow4 = ae_b_placeholder(e, AE_NE);
	ae_bic_imm(e, AE_AL, 2, 2, 0xDFu);
	ae_and_imm(e, AE_AL, 0, 0, 0xDFu);
	ae_dp_reg(e, AE_AL, AE_ORR, false, 2, 2, 0, AE_LSL, 0);
	ae_str_imm(e, AE_AL, 2, JIT_REG_CPU, JIT_OFF_CPSR);
	ae_dp_imm(e, AE_AL, AE_MOV, false, 0, 0, 0u);
	ae_bx(e, AE_AL, 14);

	/* Slow path: call C jit_msr_cpsr(rt, field_mask, value, host_cpsr) and reload r12 from cpu->cpsr. */
	void *slow_m1 = ae_here(e);
	ae_patch_emit(e, b_slow3, slow_m1);
	ae_patch_emit(e, b_slow4, slow_m1);
	ae_dp_imm(e, AE_AL, AE_MOV, false, 1, 0, 1u);
	void *slow = ae_here(e);
	ae_patch_emit(e, b_slow1, slow);
	ae_patch_emit(e, b_slow2, slow);
	ae_push(e, AE_AL, (1u << 3) | (1u << 14));
	ae_str_imm(e, AE_AL, JIT_REG_CYC, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, cur_rem));
	ae_mov(e, AE_AL, 3, 12);
	ae_mov(e, AE_AL, 2, 0);
	ae_mov(e, AE_AL, 0, JIT_REG_RT);
	ae_ldr_imm(e, AE_AL, 12, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, msr_cpsr));
	ae_blx_reg(e, AE_AL, 12);
	ae_ldr_imm(e, AE_AL, 12, JIT_REG_CPU, JIT_OFF_CPSR);
	ae_pop(e, AE_AL, (1u << 3) | (1u << 15));
	return entry;
}

static void *emit_indirect_jump_stub(nds_emit *e, unsigned cpu_idx, void *exit_tramp)
{
	/* Native ARMv6K 4-way LUT dispatch for BX / POP {PC} / MOV PC / LDR PC without leaving nds_jit_enter.
	 * Checks exact slot->max_cycles and handles speculative Main RAM page tracking natively!
	 * Inputs: r0 = aligned target PC, r9 = rem cycles, r10 = rt, r11 = &cpu->r[0], CPSR = guest NZCVQ. */
	void *entry = ae_here(e);
	ae_mrs(e, AE_AL, 12);

	/* tag = (r0 & ~1) | ((cpu->cpsr >> 5) & 1) */
	ae_ldr_imm(e, AE_AL, 1, JIT_REG_CPU, JIT_OFF_CPSR);
	ae_and_imm(e, AE_AL, 1, 1, BB_PSR_T);
	ae_dp_reg(e, AE_AL, AE_ORR, false, 1, 0, 1, AE_LSR, 5);

	/* set = ((tag >> 1) * 2654435761u) >> (32 - NDS_JIT_SET_BITS); &lut[set * 4] (16 B/slot -> lsl #6) */
	ae_dp_reg(e, AE_AL, AE_MOV, false, 2, 0, 1, AE_LSR, 1);
	ae_mov_imm(e, AE_AL, 3, 2654435761u);
	ae_mul(e, AE_AL, false, 2, 3, 2);
	ae_dp_reg(e, AE_AL, AE_MOV, false, 2, 0, 2, AE_LSR, 32u - NDS_JIT_SET_BITS);
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, lut));
	ae_dp_reg(e, AE_AL, AE_ADD, false, 3, 3, 2, AE_LSL, 6);

	uint32_t *b_hits[NDS_JIT_WAYS - 1u];
	for (unsigned w = 0; w < NDS_JIT_WAYS; w++) {
		int32_t off = (int32_t)(w * 16u);
		ae_ldr_imm(e, AE_AL, 2, 3, off);
		ae_cmp_reg(e, AE_AL, 2, 1);
		ae_ldr_imm(e, AE_EQ, 2, 3, off + 4);
		ae_ldr_imm(e, AE_EQ, 1, 3, off + 8); /* slot->max_cycles (pad == 0) */
		if (w < NDS_JIT_WAYS - 1u)
			b_hits[w] = ae_b_placeholder(e, AE_EQ);
	}
	uint32_t *b_miss1 = ae_b_placeholder(e, AE_NE);

	void *chk = ae_here(e);
	for (unsigned w = 0; w < NDS_JIT_WAYS - 1u; w++)
		ae_patch_emit(e, b_hits[w], chk);
	ae_cmp_imm(e, AE_AL, 2, 1u);
	uint32_t *b_miss2 = ae_b_placeholder(e, AE_LS);
	ae_cmp_reg(e, AE_AL, JIT_REG_CYC, 1);
	uint32_t *b_miss3 = ae_b_placeholder(e, AE_LT);

	/* Handle speculative Main RAM code-page mark (ARM7 first) / conflict check (ARM9 second). */
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, spec_epoch));
	ae_cmp_imm(e, AE_AL, 3, 0);
	uint32_t *b_go1 = ae_b_placeholder(e, AE_EQ);
	ae_sub_imm(e, AE_AL, false, 1, 0, 0x02000000u);
	ae_cmp_imm(e, AE_AL, 1, NDS_MAIN_RAM_SIZE);
	uint32_t *b_go2 = ae_b_placeholder(e, AE_CS);
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, smc_main));
	ae_dp_reg(e, AE_AL, AE_ADD, false, 3, 3, 1, AE_LSR, 12);
	uint32_t *b_miss4 = NULL;
	if (cpu_idx == 1) {
		ae_ldr_imm(e, AE_AL, 1, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, spec_epoch));
		ae_strb_imm(e, AE_AL, 1, 3, (int32_t)(NDS_SMC_MAIN_PAGES * 2u));
	} else {
		ae_ldrb_imm(e, AE_AL, 1, 3, (int32_t)(NDS_SMC_MAIN_PAGES * 3u));
		ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, spec_epoch));
		ae_cmp_reg(e, AE_AL, 1, 3);
		b_miss4 = ae_b_placeholder(e, AE_EQ);
	}

	void *go = ae_here(e);
	ae_patch_emit(e, b_go1, go);
	ae_patch_emit(e, b_go2, go);
	ae_msr_f_reg(e, AE_AL, 12);
	ae_bx(e, AE_AL, 2);

	void *miss = ae_here(e);
	ae_patch_emit(e, b_miss1, miss);
	ae_patch_emit(e, b_miss2, miss);
	ae_patch_emit(e, b_miss3, miss);
	if (b_miss4) ae_patch_emit(e, b_miss4, miss);
	ae_msr_f_reg(e, AE_AL, 12);
	ae_mov_imm(e, AE_AL, 1, 0);
	ae_b(e, AE_AL, exit_tramp);
	return entry;
}

/* Shared LDM stub: r0=aligned_addr, r1=rlist(16-bit), r2=count(1..16). Returns r0=loaded_pc (if bit 15 set). */
static void *emit_block_ldm_stub(nds_emit *e, void *read32_stub)
{
	void *entry = ae_here(e);
	ae_stmia(e, AE_AL, JIT_REG_CPU, false, 0x01F0u); /* flush cached r0..r4 to [r11]; frees r4..r8! */

	/* Fast path 1: DTCM / ARM7 WRAM (entire count*4 span inside tcm_read_limit) */
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, tcm_or_wram_base));
	ae_dp_reg(e, AE_AL, AE_SUB, false, 3, 0, 3, AE_LSL, 0);
	ae_ldr_imm(e, AE_AL, 4, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, tcm_read_limit));
	ae_cmp_reg(e, AE_AL, 3, 4);
	uint32_t *b_try_main1 = ae_b_placeholder(e, AE_CS);
	ae_dp_reg(e, AE_AL, AE_ADD, false, 12, 3, 2, AE_LSL, 2);
	ae_cmp_reg(e, AE_AL, 12, 4);
	uint32_t *b_try_main2 = ae_b_placeholder(e, AE_HI);
	ae_ldr_imm(e, AE_AL, 4, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, tcm_or_wram));
	ae_dp_reg(e, AE_AL, AE_ADD, false, 3, 4, 3, AE_LSL, 0);
	uint32_t *b_fast = ae_b_placeholder(e, AE_AL);

	/* Fast path 2: Non-speculative, non-sync Main RAM */
	void *try_main = ae_here(e);
	ae_patch_emit(e, b_try_main1, try_main);
	ae_patch_emit(e, b_try_main2, try_main);
	ae_sub_imm(e, AE_AL, false, 3, 0, 0x02000000u);
	ae_ldr_imm(e, AE_AL, 4, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, main_ram_fast_limit));
	ae_cmp_reg(e, AE_AL, 3, 4);
	uint32_t *b_slow1 = ae_b_placeholder(e, AE_CS);
	ae_dp_reg(e, AE_AL, AE_ADD, false, 12, 3, 2, AE_LSL, 2);
	ae_cmp_reg(e, AE_AL, 12, 4);
	uint32_t *b_slow2 = ae_b_placeholder(e, AE_HI);
	ae_ldr_imm(e, AE_AL, 4, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, main_ram));
	ae_dp_reg(e, AE_AL, AE_ADD, false, 3, 4, 3, AE_LSL, 0);

	/* Fast loop: r3=host_ptr, r1=rlist, r2=count */
	ae_patch_emit(e, b_fast, ae_here(e));
	ae_dp_reg(e, AE_AL, AE_SUB, false, JIT_REG_CYC, JIT_REG_CYC, 2, AE_LSL, 0);
	ae_add_imm(e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, 1u);
	ae_bic_imm(e, AE_AL, 5, 1, 0x8000u);
	ae_mov(e, AE_AL, 4, JIT_REG_CPU);
	ae_cmp_imm(e, AE_AL, 5, 0);
	uint32_t *b_fast_pc = ae_b_placeholder(e, AE_EQ);
	void *fast_top = ae_here(e);
	ae_dp_reg(e, AE_AL, AE_MOV, true, 5, 0, 5, AE_LSR, 1);
	ae_ldr_imm(e, AE_CS, 0, 3, 0);
	ae_add_imm(e, AE_CS, false, 3, 3, 4u);
	ae_str_imm(e, AE_CS, 0, 4, 0);
	ae_add_imm(e, AE_AL, false, 4, 4, 4u);
	ae_b(e, AE_NE, fast_top);
	ae_patch_emit(e, b_fast_pc, ae_here(e));
	ae_tst_imm(e, AE_AL, 1, 0x8000u);
	ae_ldr_imm(e, AE_NE, 0, 3, 0);
	ae_ldmia(e, AE_AL, JIT_REG_CPU, false, 0x01F0u);
	ae_bx(e, AE_AL, 14);

	/* Slow path: per-word read32 (handles spec, peer-sync, VRAM, I/O, unaligned mirrors) */
	void *slow = ae_here(e);
	ae_patch_emit(e, b_slow1, slow);
	ae_patch_emit(e, b_slow2, slow);
	ae_push(e, AE_AL, (1u << 12) | (1u << 14));
	ae_mov(e, AE_AL, 4, 0);
	ae_mov(e, AE_AL, 5, 1);
	ae_mov(e, AE_AL, 6, JIT_REG_CPU);
	ae_mov_imm(e, AE_AL, 7, 0);
	ae_mov_imm(e, AE_AL, 8, 0);
	void *slow_top = ae_here(e);
	ae_dp_reg(e, AE_AL, AE_MOV, true, 5, 0, 5, AE_LSR, 1);
	uint32_t *b_skip = ae_b_placeholder(e, AE_CC);
	ae_cmp_imm(e, AE_AL, 7, 0);
	ae_sub_imm(e, AE_NE, false, JIT_REG_CYC, JIT_REG_CYC, 1u);
	ae_add_imm(e, AE_AL, false, 7, 7, 1u);
	ae_mov(e, AE_AL, 0, 4);
	ae_bl(e, AE_AL, read32_stub);
	ae_add_imm(e, AE_AL, false, 4, 4, 4u);
	ae_dp_reg(e, AE_AL, AE_SUB, false, 2, 6, JIT_REG_CPU, AE_LSL, 0);
	ae_cmp_imm(e, AE_AL, 2, JIT_OFF_PC);
	ae_mov(e, AE_EQ, 8, 0);
	ae_str_imm(e, AE_NE, 0, 6, 0);
	ae_patch_emit(e, b_skip, ae_here(e));
	ae_add_imm(e, AE_AL, false, 6, 6, 4u);
	ae_cmp_imm(e, AE_AL, 5, 0);
	ae_b(e, AE_NE, slow_top);
	ae_mov(e, AE_AL, 0, 8);
	ae_ldmia(e, AE_AL, JIT_REG_CPU, false, 0x01F0u);
	ae_pop(e, AE_AL, (1u << 12) | (1u << 15));
	return entry;
}

/* Shared STM stub: r0=aligned_addr, r1=rlist, r2=count, r3=pc_val. Returns r0=need_exit (0/1). */
static void *emit_block_stm_stub(nds_emit *e, unsigned cpu_idx, void *write32_stub)
{
	void *entry = ae_here(e);
	ae_stmia(e, AE_AL, JIT_REG_CPU, false, 0x01F0u); /* flush cached r0..r4 to [r11]; frees r4..r8! */

	/* Fast path 1: non-speculative DTCM (ARM9) or 32-byte-clean ARM7 WRAM */
	ae_ldr_imm(e, AE_AL, 4, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, tcm_or_wram_base));
	ae_dp_reg(e, AE_AL, AE_SUB, false, 4, 0, 4, AE_LSL, 0); /* r4 = off */
	ae_ldr_imm(e, AE_AL, 5, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, tcm_write_fast_limit));
	ae_cmp_reg(e, AE_AL, 4, 5);
	uint32_t *b_try_main1 = ae_b_placeholder(e, AE_CS);
	ae_dp_reg(e, AE_AL, AE_ADD, false, 12, 4, 2, AE_LSL, 2); /* r12 = off + count*4 */
	ae_cmp_reg(e, AE_AL, 12, 5);
	uint32_t *b_try_main2 = ae_b_placeholder(e, AE_HI);
	uint32_t *b_slow3 = NULL;
	if (cpu_idx == 1) {
		/* Check exact 32-byte bitmap slices spanned by [off, off+count*4-1] (<= 64 B -> at most 3 bytes). */
		ae_sub_imm(e, AE_AL, false, 5, 12, 1u);
		ae_ldr_imm(e, AE_AL, 6, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, smc_bits_wram));
		ae_ldr_reg(e, AE_AL, true, 7, 6, 4, AE_LSR, 5);
		ae_ldr_reg(e, AE_AL, true, 8, 6, 5, AE_LSR, 5);
		ae_dp_reg(e, AE_AL, AE_ORR, false, 7, 7, 8, AE_LSL, 0);
		ae_add_imm(e, AE_AL, false, 5, 4, 32u);
		ae_cmp_reg(e, AE_AL, 5, 12);
		ae_ldr_reg(e, AE_CC, true, 8, 6, 5, AE_LSR, 5);
		ae_dp_reg(e, AE_CC, AE_ORR, false, 7, 7, 8, AE_LSL, 0);
		ae_cmp_imm(e, AE_AL, 7, 0);
		b_slow3 = ae_b_placeholder(e, AE_NE);
	}
	ae_ldr_imm(e, AE_AL, 6, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, tcm_or_wram));
	ae_dp_reg(e, AE_AL, AE_ADD, false, 12, 6, 4, AE_LSL, 0); /* r12 = host_ptr */
	uint32_t *b_fast = ae_b_placeholder(e, AE_AL);

	/* Fast path 2: non-speculative, page-clean Main RAM STM (single SMC/SPU check + dirty mark!) */
	void *try_main = ae_here(e);
	ae_patch_emit(e, b_try_main1, try_main);
	ae_patch_emit(e, b_try_main2, try_main);
	ae_sub_imm(e, AE_AL, false, 4, 0, 0x02000000u);
	ae_ldr_imm(e, AE_AL, 5, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, main_ram_fast_limit));
	ae_cmp_reg(e, AE_AL, 4, 5);
	uint32_t *b_slow1 = ae_b_placeholder(e, AE_CS);
	ae_dp_reg(e, AE_AL, AE_ADD, false, 12, 4, 2, AE_LSL, 2);
	ae_cmp_reg(e, AE_AL, 12, 5);
	uint32_t *b_slow2 = ae_b_placeholder(e, AE_HI);
	ae_sub_imm(e, AE_AL, false, 5, 12, 1u);
	ae_ldr_imm(e, AE_AL, 6, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, smc_main));
	ae_ldr_reg(e, AE_AL, true, 7, 6, 4, AE_LSR, 12);
	ae_ldr_reg(e, AE_AL, true, 8, 6, 5, AE_LSR, 12);
	ae_dp_reg(e, AE_AL, AE_ORR, true, 7, 7, 8, AE_LSL, 0);
	uint32_t *b_slow4 = ae_b_placeholder(e, AE_NE);
	ae_dp_reg(e, AE_AL, AE_ADD, false, 7, 6, 4, AE_LSR, 12);
	ae_dp_reg(e, AE_AL, AE_ADD, false, 8, 6, 5, AE_LSR, 12);
	ae_mov_imm(e, AE_AL, 5, 1u);
	ae_strb_imm(e, AE_AL, 5, 7, (int32_t)NDS_SMC_MAIN_PAGES);
	ae_strb_imm(e, AE_AL, 5, 8, (int32_t)NDS_SMC_MAIN_PAGES);
	ae_ldr_imm(e, AE_AL, 6, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, main_ram));
	ae_dp_reg(e, AE_AL, AE_ADD, false, 12, 6, 4, AE_LSL, 0); /* r12 = host_ptr */

	ae_patch_emit(e, b_fast, ae_here(e));
	ae_dp_reg(e, AE_AL, AE_SUB, false, JIT_REG_CYC, JIT_REG_CYC, 2, AE_LSL, 0);
	ae_add_imm(e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, 1u);
	ae_bic_imm(e, AE_AL, 5, 1, 0x8000u);
	ae_mov(e, AE_AL, 4, JIT_REG_CPU);
	ae_cmp_imm(e, AE_AL, 5, 0);
	uint32_t *b_fast_pc = ae_b_placeholder(e, AE_EQ);
	void *fast_top = ae_here(e);
	ae_dp_reg(e, AE_AL, AE_MOV, true, 5, 0, 5, AE_LSR, 1);
	ae_ldr_imm(e, AE_CS, 0, 4, 0);
	ae_str_imm(e, AE_CS, 0, 12, 0);
	ae_add_imm(e, AE_CS, false, 12, 12, 4u);
	ae_add_imm(e, AE_AL, false, 4, 4, 4u);
	ae_b(e, AE_NE, fast_top);
	ae_patch_emit(e, b_fast_pc, ae_here(e));
	ae_tst_imm(e, AE_AL, 1, 0x8000u);
	ae_str_imm(e, AE_NE, 3, 12, 0);
	ae_mov_imm(e, AE_AL, 0, 0);
	ae_ldmia(e, AE_AL, JIT_REG_CPU, false, 0x01F0u);
	ae_bx(e, AE_AL, 14);

	/* Slow path: per-word write32 */
	void *slow = ae_here(e);
	ae_patch_emit(e, b_slow1, slow);
	ae_patch_emit(e, b_slow2, slow);
	if (b_slow3) ae_patch_emit(e, b_slow3, slow);
	ae_patch_emit(e, b_slow4, slow);
	ae_push(e, AE_AL, (1u << 3) | (1u << 14));
	ae_mov(e, AE_AL, 4, 0);
	ae_mov(e, AE_AL, 5, 1);
	ae_mov(e, AE_AL, 6, JIT_REG_CPU);
	ae_mov_imm(e, AE_AL, 7, 0);
	ae_mov_imm(e, AE_AL, 8, 0);
	void *slow_top = ae_here(e);
	ae_dp_reg(e, AE_AL, AE_MOV, true, 5, 0, 5, AE_LSR, 1);
	uint32_t *b_skip = ae_b_placeholder(e, AE_CC);
	ae_cmp_imm(e, AE_AL, 7, 0);
	ae_sub_imm(e, AE_NE, false, JIT_REG_CYC, JIT_REG_CYC, 1u);
	ae_add_imm(e, AE_AL, false, 7, 7, 1u);
	ae_dp_reg(e, AE_AL, AE_SUB, false, 2, 6, JIT_REG_CPU, AE_LSL, 0);
	ae_cmp_imm(e, AE_AL, 2, JIT_OFF_PC);
	ae_ldr_imm(e, AE_EQ, 1, 13, 0);
	ae_ldr_imm(e, AE_NE, 1, 6, 0);
	ae_mov(e, AE_AL, 0, 4);
	ae_bl(e, AE_AL, write32_stub);
	ae_add_imm(e, AE_AL, false, 4, 4, 4u);
	ae_dp_reg(e, AE_AL, AE_ORR, false, 8, 8, 0, AE_LSL, 0);
	ae_patch_emit(e, b_skip, ae_here(e));
	ae_add_imm(e, AE_AL, false, 6, 6, 4u);
	ae_cmp_imm(e, AE_AL, 5, 0);
	ae_b(e, AE_NE, slow_top);
	ae_mov(e, AE_AL, 0, 8);
	ae_ldmia(e, AE_AL, JIT_REG_CPU, false, 0x01F0u);
	ae_pop(e, AE_AL, (1u << 3) | (1u << 15));
	return entry;
}

bool nds_jit_emit_stubs(nds_jit *jit, bb_nds *nds)
{
	nds_emit e = {
		.buf = (uint32_t *)jit->arena_base,
		.cur = (uint32_t *)jit->arena_base,
		.end = (uint32_t *)(jit->arena_base + NDS_JIT_STUB_RESERVE - NDS_JIT_GUARD_BYTES),
		.overflow = false
	};

	jit->exit_tramp = emit_exit_tramp(&e);
	for (unsigned c = 0; c < 2; c++) {
		nds_jit_rt *rt = &jit->cpu[c].rt;
		rt->nds = nds;
		rt->cpu = (c == 0) ? &nds->arm9 : &nds->arm7;
		rt->lut = jit->cpu[c].lut;
		rt->smc_bits_main0 = jit->smc_bits_main[0];
		rt->smc_bits_main1 = jit->smc_bits_main[1];
		rt->smc_bits_wram = jit->smc_bits_arm7_wram;
		rt->exit_tramp = jit->exit_tramp;
		rt->cpu_idx = c;
		rt->spec_tcm_tag = (c == 0) ? NDS_UNDO_REG_DTCM : NDS_UNDO_REG_ARM7_WRAM;
		rt->spec_undo_ptr = nds->spec_undo;
		rt->spec_undo_end = nds->spec_undo + NDS_SPEC_UNDO_MAX * 2u;
		rt->slow_read32  = jit_slow_read32;
		rt->slow_read16  = jit_slow_read16;
		rt->slow_read16s = jit_slow_read16s;
		rt->slow_read8   = jit_slow_read8;
		rt->slow_read8s  = jit_slow_read8s;
		rt->slow_write32 = jit_slow_write32;
		rt->slow_write16 = jit_slow_write16;
		rt->slow_write8  = jit_slow_write8;
		rt->smc_notify   = jit_smc_notify;
		rt->exc_return   = jit_exc_return;
		rt->msr_cpsr     = jit_msr_cpsr;
		rt->cp15_wfi     = jit_cp15_wfi;

		nds_jit_stubs *s = &jit->cpu[c].stubs;
		s->read32  = emit_read_stub(&e, c, 0, (int32_t)offsetof(nds_jit_rt, slow_read32), &s->tcm_read32);
		s->read16  = emit_read_stub(&e, c, 1, (int32_t)offsetof(nds_jit_rt, slow_read16), &s->tcm_read16);
		s->read16s = emit_read_stub(&e, c, 2, (int32_t)offsetof(nds_jit_rt, slow_read16s), &s->tcm_read16s);
		s->read8   = emit_read_stub(&e, c, 3, (int32_t)offsetof(nds_jit_rt, slow_read8), &s->tcm_read8);
		s->read8s  = emit_read_stub(&e, c, 4, (int32_t)offsetof(nds_jit_rt, slow_read8s), &s->tcm_read8s);
		s->write32 = emit_write_stub(&e, c, 4, (int32_t)offsetof(nds_jit_rt, slow_write32), &s->tcm_write32);
		s->write16 = emit_write_stub(&e, c, 2, (int32_t)offsetof(nds_jit_rt, slow_write16), &s->tcm_write16);
		s->write8  = emit_write_stub(&e, c, 1, (int32_t)offsetof(nds_jit_rt, slow_write8), &s->tcm_write8);
		s->msr_cpsr = emit_msr_cpsr_stub(&e);
		s->indirect_jump = emit_indirect_jump_stub(&e, c, jit->exit_tramp);
		s->block_ldm = emit_block_ldm_stub(&e, s->read32);
		s->block_stm = emit_block_stm_stub(&e, c, s->write32);
	}
	nds_jit_refresh_fast_paths(jit, nds);
	jit->stubs_end = (uint8_t *)e.cur;
	nds_jit_clear_cache(jit->arena_base, jit->stubs_end);
	return !e.overflow;
}

/* ---- Inline Main RAM / DTCM / ARM7 WRAM fast-path load & store emitters ---- */
void nds_jit_emit_load_inline(nds_emit *e, const nds_jit_cpu *jc, unsigned cpu_idx, unsigned kind,
                              void *stub, void *tcm_stub, bool flags_live, bool prefer_tcm)
{
	(void)cpu_idx;
	(void)tcm_stub;
	const nds_jit_rt *rt = &jc->rt;
	uint32_t base = 0, sz = 0, enc = 0;
	int32_t ptr_off = 0;
	bool is_main = false;
	bool want_tcm = prefer_tcm;
	if (want_tcm && rt->tcm_read_limit >= 0x4000u && ae_encode_imm(rt->tcm_or_wram_base, &enc)
	    && ae_encode_imm(rt->tcm_read_limit, &enc)) {
		base = rt->tcm_or_wram_base; sz = rt->tcm_read_limit;
		ptr_off = (int32_t)offsetof(nds_jit_rt, tcm_or_wram);
	} else if (rt->main_ram_limit_base == NDS_MAIN_RAM_SIZE) {
		base = 0x02000000u; sz = NDS_MAIN_RAM_SIZE;
		ptr_off = (int32_t)offsetof(nds_jit_rt, main_ram);
		is_main = true;
	}
	if (flags_live) ae_mrs(e, AE_AL, 12);
	if (sz != 0u && !is_main) {
		ae_sub_imm(e, AE_AL, false, 2, 0, base);
		if (kind == 0) {
			ae_dp_reg(e, AE_AL, AE_MOV, false, 3, 0, 2, AE_ROR, 2);
			ae_cmp_imm(e, AE_AL, 3, sz >> 2);
		} else if (kind == 1 || kind == 2) {
			ae_dp_reg(e, AE_AL, AE_MOV, false, 3, 0, 2, AE_ROR, 1);
			ae_cmp_imm(e, AE_AL, 3, sz >> 1);
		} else {
			ae_cmp_imm(e, AE_AL, 2, sz);
		}
		ae_ldr_imm(e, AE_CC, 3, JIT_REG_RT, ptr_off);
		if (kind == 0) ae_ldr_reg(e, AE_CC, false, 0, 3, 2, AE_LSL, 0);
		else if (kind == 1) ae_ldrh_reg(e, AE_CC, 0, 3, 2);
		else if (kind == 2) ae_ldrsh_reg(e, AE_CC, 0, 3, 2);
		else if (kind == 3) ae_ldr_reg(e, AE_CC, true, 0, 3, 2, AE_LSL, 0);
		else ae_ldrsb_reg(e, AE_CC, 0, 3, 2);
		ae_bl(e, AE_CS, stub);
	} else {
		ae_bl(e, AE_AL, stub);
	}
	if (flags_live) ae_msr_f_reg(e, AE_AL, 12);
}

uint32_t *nds_jit_emit_store_inline(nds_emit *e, const nds_jit_cpu *jc, unsigned cpu_idx, unsigned size,
                                    void *stub, void *tcm_stub, bool flags_live, bool prefer_tcm)
{
	(void)tcm_stub;
	const nds_jit_rt *rt = &jc->rt;
	uint32_t enc = 0;
	ae_mrs(e, AE_AL, 12);
	uint32_t *b_ee;
	/* Inline only zero-SMC ARM9 DTCM stack stores (10 words); route Main RAM / WRAM stores
	 * through the fast-first out-of-line stub (4 words/site, saving ~70 B per store!). */
	if (prefer_tcm && cpu_idx == 0u && rt->tcm_write_limit >= 0x4000u
	    && ae_encode_imm(rt->tcm_or_wram_base, &enc)) {
		ae_sub_imm(e, AE_AL, false, 2, 0, rt->tcm_or_wram_base);
		ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, tcm_write_fast_limit));
		ae_cmp_reg(e, AE_AL, 2, 3);
		uint32_t *b_m1 = ae_b_placeholder(e, AE_CS);
		if (size == 4) ae_bic_imm(e, AE_AL, 2, 2, 3u);
		else if (size == 2) ae_bic_imm(e, AE_AL, 2, 2, 1u);
		ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, tcm_or_wram));
		if (size == 4) ae_str_reg(e, AE_AL, false, 1, 3, 2, AE_LSL, 0);
		else if (size == 2) ae_strh_reg(e, AE_AL, 1, 3, 2);
		else ae_str_reg(e, AE_AL, true, 1, 3, 2, AE_LSL, 0);
		uint32_t *b_done = ae_b_placeholder(e, AE_AL);
		ae_patch_emit(e, b_m1, ae_here(e));
		ae_bl(e, AE_AL, stub);
		ae_cmp_imm(e, AE_AL, 0, 0);
		b_ee = ae_b_placeholder(e, AE_NE);
		ae_patch_emit(e, b_done, ae_here(e));
	} else {
		ae_bl(e, AE_AL, stub);
		ae_cmp_imm(e, AE_AL, 0, 0);
		b_ee = ae_b_placeholder(e, AE_NE);
	}
	if (flags_live) ae_msr_f_reg(e, AE_AL, 12);
	return b_ee;
}

void nds_jit_emit_mrs_cpsr(nds_emit *e, unsigned cond, bool is_v5, unsigned rd)
{
	unsigned hrd = (rd < JIT_CACHED_REGS) ? (JIT_REG_R0 + rd) : 0u;
	uint32_t fmask = is_v5 ? 0xF8000000u : 0xF0000000u;
	ae_mrs(e, cond, 1);
	ae_ldr_imm(e, cond, 2, JIT_REG_CPU, JIT_OFF_CPSR);
	ae_and_imm(e, cond, 1, 1, fmask);
	ae_bic_imm(e, cond, 2, 2, fmask);
	ae_dp_reg(e, cond, AE_ORR, false, hrd, 2, 1, AE_LSL, 0);
	if (rd >= JIT_CACHED_REGS && rd < 15u)
		ae_str_imm(e, cond, hrd, JIT_REG_CPU, (int32_t)JIT_OFF_R(rd));
}

uint32_t *nds_jit_emit_msr_cpsr(nds_emit *e, const nds_jit_cpu *jc, unsigned cond, uint32_t op, uint32_t pc)
{
	uint32_t *b_skip = (cond != AE_AL) ? ae_b_placeholder(e, cond ^ 1u) : NULL;
	ae_mrs(e, AE_AL, 12);
	if ((op >> 25) & 1u) {
		ae_mov_imm(e, AE_AL, 0, ror32(op & 0xFFu, ((op >> 8) & 15u) * 2u));
	} else {
		unsigned rm = op & 15u;
		if (rm == 15u) ae_mov_imm(e, AE_AL, 0, pc + 8u);
		else if (rm < JIT_CACHED_REGS) ae_mov(e, AE_AL, 0, JIT_REG_R0 + rm);
		else ae_ldr_imm(e, AE_AL, 0, JIT_REG_CPU, (int32_t)JIT_OFF_R(rm));
	}
	ae_mov_imm(e, AE_AL, 1, (op >> 16) & 15u);
	ae_bl(e, AE_AL, jc->stubs.msr_cpsr);
	ae_cmp_imm(e, AE_AL, 0, 0);
	uint32_t *b_ee = ae_b_placeholder(e, AE_NE);
	ae_msr_f_reg(e, AE_AL, 12);
	if (b_skip) ae_patch_emit(e, b_skip, ae_here(e));
	return b_ee;
}

uint32_t *nds_jit_emit_cp15_wfi(nds_emit *e, unsigned cond, uint32_t pc)
{
	uint32_t *b_skip = (cond != AE_AL) ? ae_b_placeholder(e, cond ^ 1u) : NULL;
	ae_mrs(e, AE_AL, 3);
	ae_str_imm(e, AE_AL, 3, 13, 0);
	ae_mov(e, AE_AL, 0, JIT_REG_RT);
	ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, cp15_wfi));
	ae_blx_reg(e, AE_AL, 3);
	ae_ldr_imm(e, AE_AL, 3, 13, 0);
	ae_msr_f_reg(e, AE_AL, 3);
	ae_mov_imm(e, AE_AL, 0, pc + 4u);
	return b_skip;
}

void nds_jit_emit_interwork_r0(nds_emit *e)
{
	ae_mrs(e, AE_AL, 12);
	ae_ldr_imm(e, AE_AL, 2, JIT_REG_CPU, JIT_OFF_CPSR);
	ae_tst_imm(e, AE_AL, 0, 1u);
	ae_orr_imm(e, AE_NE, 2, 2, BB_PSR_T);
	ae_bic_imm(e, AE_EQ, 2, 2, BB_PSR_T);
	ae_str_imm(e, AE_AL, 2, JIT_REG_CPU, JIT_OFF_CPSR);
	ae_bic_imm(e, AE_NE, 0, 0, 1u);
	ae_bic_imm(e, AE_EQ, 0, 0, 3u);
	ae_msr_f_reg(e, AE_AL, 12);
}

void nds_jit_emit_set_thumb_bit(nds_emit *e, bool thumb)
{
	ae_ldr_imm(e, AE_AL, 2, JIT_REG_CPU, JIT_OFF_CPSR);
	if (thumb) ae_orr_imm(e, AE_AL, 2, 2, BB_PSR_T);
	else ae_bic_imm(e, AE_AL, 2, 2, BB_PSR_T);
	ae_str_imm(e, AE_AL, 2, JIT_REG_CPU, JIT_OFF_CPSR);
}

bool nds_jit_try_fold_literal_u32(nds_jit *jit, bb_nds *nds, unsigned cpu_idx, uint32_t addr, uint32_t *out_val)
{
	if ((addr & 3u) != 0u || nds->spec_active || jit->lockstep) return false;
	if (cpu_idx == 0u) {
		const nds_cp15 *cp = &nds->cp15;
		if (cp->dtcm_en && !cp->dtcm_load && (addr - cp->dtcm_base) < cp->dtcm_size)
			return false;
	}
	if (nds_jit_pc_region(nds, cpu_idx, addr, 4u) == 0u) return false;
	bb_arm *cpu = (cpu_idx == 0u) ? &nds->arm9 : &nds->arm7;
	*out_val = cpu->bus.fetch32(cpu->bus.ctx, addr);
	nds_jit_tag_range(jit, nds, cpu_idx, addr, 4u);
	return true;
}
