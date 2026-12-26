/* ARMv4T/ARMv5TE and Thumb block compiler for the Nintendo DS ARM-on-ARM recompiler.
 * GPL-2.0-or-later. Written cleanly from the ARM Architecture Reference Manual (DDI 0100I)
 * and GBATEK ARM7/ARM9 differences. */
#include <assert.h>
#include <string.h>
#include "arm_emit.h"
#include "arm_internal.h"

#define NDS_JIT_MAX_CYCLES 128u

/* Host register helpers: guest r0..r4 live in host r4..r8; guest r5..r14 live in [r11, #reg*4]. */
static inline bool reg_cached(unsigned g) { return g < JIT_CACHED_REGS; }
static inline unsigned reg_host(unsigned g) { return JIT_REG_R0 + g; }

static unsigned load_greg(nds_emit *e, unsigned cond, unsigned g, unsigned scratch, uint32_t pc_val)
{
	if (g == 15) { ae_mov_imm(e, cond, scratch, pc_val); return scratch; }
	if (reg_cached(g)) return reg_host(g);
	ae_ldr_imm(e, cond, scratch, JIT_REG_CPU, (int32_t)JIT_OFF_R(g));
	return scratch;
}

static void store_greg(nds_emit *e, unsigned cond, unsigned g, unsigned hreg)
{
	if (g >= 15) return;
	if (reg_cached(g)) ae_mov(e, cond, reg_host(g), hreg);
	else ae_str_imm(e, cond, hreg, JIT_REG_CPU, (int32_t)JIT_OFF_R(g));
}

static inline unsigned dest_hreg(unsigned g, unsigned scratch) { return reg_cached(g) ? reg_host(g) : scratch; }
static inline void commit_dest(nds_emit *e, unsigned cond, unsigned g, unsigned hreg)
{
	if (g < 15 && !reg_cached(g)) ae_str_imm(e, cond, hreg, JIT_REG_CPU, (int32_t)JIT_OFF_R(g));
}
static inline unsigned popcount16(uint32_t v)
{
	unsigned n = 0;
	for (v &= 0xFFFFu; v; v &= v - 1u) n++;
	return n;
}

/* Early exit fixup (triggered when a store causes SMC on self, CPU halt, or unmasked IRQ). */
typedef struct {
	uint32_t *branch_site;
	uint32_t  next_pc;
	uint32_t  cycles_so_far;
	uint32_t  insns_so_far;
	bool      flags_on_stack;   /* true: restore CPSR from [sp,#0]; false: from r12 */
} early_exit_t;

typedef struct {
	nds_jit     *jit;
	nds_jit_cpu *jc;
	bb_nds      *nds;
	unsigned     cpu_idx;
	bool         is_v5;
	bool         thumb;
	uint32_t     start_pc;
	void        *block_entry;
	nds_emit     e;
	uint32_t     static_cycles;
	uint32_t     flushed_cyc;
	uint32_t     cur_insn_num;
	uint16_t     worst_cycles;
	bool         op0_clobbers_nzcv;
	early_exit_t early[NDS_JIT_MAX_INSNS];
	unsigned     num_early;
	/* Thumb BL prefix tracking for compile-time direct linking */
	bool         bl_prefix_valid;
	uint32_t     bl_prefix_lr;
} comp_t;

static void record_early(comp_t *c, uint32_t *site, uint32_t next_pc, uint32_t cyc, bool on_stack)
{
	if (c->num_early < NDS_JIT_MAX_INSNS) {
		c->early[c->num_early++] = (early_exit_t){
			.branch_site = site, .next_pc = next_pc,
			.cycles_so_far = cyc >= c->flushed_cyc ? (cyc - c->flushed_cyc) : 0u,
			.insns_so_far = c->cur_insn_num, .flags_on_stack = on_stack
		};
	} else {
		c->e.overflow = true;
	}
}

static void emit_add_insns(comp_t *c, uint32_t n)
{
	nds_emit *e = &c->e;
	ae_ldr_imm(e, AE_AL, 2, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, insns_done));
	ae_add_imm(e, AE_AL, false, 2, 2, n);
	ae_str_imm(e, AE_AL, 2, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, insns_done));
}

/* Emit a direct-linkable block exit to constant (target_pc, target_thumb) with `cycles` cost. */
static void emit_direct_exit_ex(comp_t *c, uint32_t target_pc, bool target_thumb, uint32_t cycles, bool add_insns)
{
	nds_emit *e = &c->e;
	uint32_t rem_cyc = cycles >= c->flushed_cyc ? (cycles - c->flushed_cyc) : 0u;
	if (add_insns) emit_add_insns(c, c->cur_insn_num);
	if (c->jit->lockstep) {
		ae_mov_imm(e, AE_AL, 2, c->cur_insn_num);
		ae_str_imm(e, AE_AL, 2, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, last_insns));
		if (rem_cyc) ae_sub_imm(e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, rem_cyc);
		ae_mov_imm(e, AE_AL, 0, target_pc);
		ae_mov_imm(e, AE_AL, 1, 0);
		ae_b(e, AE_AL, c->jit->exit_tramp);
		return;
	}

	uint16_t target_guard = NDS_JIT_LINK_GUARD;
	bool target_clobbers = false;
	void *existing = NULL;
	if (target_pc == c->start_pc && target_thumb == c->thumb) {
		existing = c->block_entry;
		target_guard = c->worst_cycles;
		target_clobbers = c->op0_clobbers_nzcv;
	} else {
		existing = nds_jit_lookup_existing(c->jc, target_pc, target_thumb, &target_guard, &target_clobbers);
		if (!existing) target_guard = NDS_JIT_LINK_GUARD;
	}

	/* Compact exit: always preserve guest CPSR before CMP so b_slow returns exact flags to C/IRQs;
	 * when target overwrites all 4 NZCV within <=3 pure prefix cycles, skip MSR on the fast path! */
	ae_mrs(e, AE_AL, 12);
	if (rem_cyc) ae_sub_imm(e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, rem_cyc);
	ae_cmp_imm(e, AE_AL, JIT_REG_CYC, (uint32_t)target_guard);
	ae_mov_imm(e, AE_LT, 1, 0);
	uint32_t *b_slow = ae_b_placeholder(e, AE_LT);
	if (!target_clobbers) ae_msr_f_reg(e, AE_AL, 12);

	if (existing) {
		ae_b(e, AE_AL, existing);
	} else {
		uint32_t *link_site = ae_b_placeholder(e, AE_AL);
		if (link_site) {
			ae_patch_emit(e, link_site, ae_here(e));
			ae_adr(e, AE_AL, 1, link_site);
		}
	}

	ae_patch_emit(e, b_slow, ae_here(e));
	ae_msr_f_reg(e, AE_AL, 12);
	ae_mov_imm(e, AE_AL, 0, target_pc);
	ae_b(e, AE_AL, c->jit->exit_tramp);
}
static void emit_direct_exit(comp_t *c, uint32_t target_pc, bool target_thumb, uint32_t cycles)
{
	emit_direct_exit_ex(c, target_pc, target_thumb, cycles, true);
}

/* Emit an indirect exit: r0 holds aligned target PC; host CPSR holds guest NZCVQ. */
static void emit_indirect_exit_ex(comp_t *c, uint32_t cycles, bool dispatch)
{
	nds_emit *e = &c->e;
	uint32_t rem_cyc = cycles >= c->flushed_cyc ? (cycles - c->flushed_cyc) : 0u;
	emit_add_insns(c, c->cur_insn_num);
	if (c->jit->lockstep) {
		ae_mov_imm(e, AE_AL, 2, c->cur_insn_num);
		ae_str_imm(e, AE_AL, 2, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, last_insns));
	}
	if (rem_cyc) ae_sub_imm(e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, rem_cyc);
	if (dispatch && !c->jit->lockstep && c->jc->stubs.indirect_jump) { ae_b(e, AE_AL, c->jc->stubs.indirect_jump); return; }
	ae_mov_imm(e, AE_AL, 1, 0);
	ae_b(e, AE_AL, c->jit->exit_tramp);
}
static void emit_indirect_exit(comp_t *c, uint32_t cycles) { emit_indirect_exit_ex(c, cycles, true); }

/* Interwork & Thumb helpers moved to nds_jit_stubs.c */
#define emit_interwork_r0 nds_jit_emit_interwork_r0
#define emit_set_thumb_bit nds_jit_emit_set_thumb_bit

/* ---- Classification & liveness helpers ------------------------------------- */
typedef enum {
	INSN_OK = 0,       /* compiled, block continues */
	INSN_END_BLOCK,    /* compiled, terminates block (branch / PC write) */
	INSN_FALLBACK      /* not compiled: stop block before this instruction */
} insn_kind_t;

static bool arm_writes_all_nzcv_uncond(uint32_t op)
{
	if ((op >> 28) != AE_AL) return false;
	unsigned top = (op >> 25) & 7u;
	if (top == 0 && (op & 0x90u) == 0x90u) return false;
	if (top > 1) return false;
	if ((op & 0x01900000u) == 0x01000000u) return false;
	if (!((op >> 20) & 1u)) return false;
	unsigned opc = (op >> 21) & 15u;
	unsigned rd = (op >> 12) & 15u;
	if (rd == 15) return false;
	return opc == 2 || opc == 3 || opc == 4 || opc == 10 || opc == 11;
}

static bool arm_reads_or_exits_flags(uint32_t op)
{
	unsigned cond = op >> 28;
	if (cond != AE_AL && cond != 0xFu) return true;
	if (cond == 0xFu) return false;
	unsigned top = (op >> 25) & 7u;
	if (top == 0 && (op & 0x90u) == 0x90u) {
		unsigned sh = (op >> 5) & 3u;
		if (sh != 0 && !((op >> 20) & 1u) && sh != 2) return true; /* STRH / STRD can early-exit */
		return false;
	}
	if (top <= 1) {
		if ((op & 0x01900000u) == 0x01000000u)
			return (top == 1u) || (((op >> 4) & 15u) == 0u);  /* MRS / MSR */
		unsigned opc = (op >> 21) & 15u;
		if (opc == 5 || opc == 6 || opc == 7) return true;  /* ADC, SBC, RSC */
		if (top == 0 && !(op & 0x10u) && (((op >> 5) & 3u) == 3u) && (((op >> 7) & 31u) == 0u))
			return true;  /* RRX reads C */
		return false;
	}
	if (top == 2 || top == 3) {
		if (!((op >> 20) & 1u)) return true;                /* STR / STRB can early-exit */
		if (top == 3 && !(op & 0x10u) && (((op >> 5) & 3u) == 3u) && (((op >> 7) & 31u) == 0u))
			return true;  /* shifted-reg LDR with RRX reads C */
		return false;
	}
	if (top == 4 && !((op >> 20) & 1u)) return true;        /* STM can early-exit */
	return false;
}

static bool thumb_writes_all_nzcv(uint16_t op)
{
	unsigned top = op >> 13;
	if (top == 0 && ((op >> 11) & 3u) == 3u) return true;   /* ADD/SUB 3-reg/3-imm */
	if (top == 1 && ((op >> 11) & 3u) != 0u) return true;   /* CMP/ADD/SUB imm8 */
	if (top == 2 && (op & 0x1C00u) == 0x0000u) {
		unsigned alu = (op >> 6) & 15u;
		return alu == 9 || alu == 10 || alu == 11;          /* NEG, CMP, CMN */
	}
	if (top == 2 && (op & 0x1F00u) == 0x0500u) return true; /* hi-reg CMP */
	return false;
}

static bool thumb_reads_or_exits_flags(uint16_t op)
{
	unsigned top = op >> 13;
	if (top == 2) {
		if ((op & 0x1C00u) == 0x0000u) {
			unsigned alu = (op >> 6) & 15u;
			return alu == 5 || alu == 6;                    /* ADC, SBC */
		}
		if (op & 0x1000u) {
			unsigned sub = (op >> 10) & 3u;
			if (!(op & 0x0200u) && sub < 2) return true;    /* STR / STRB */
			if ((op & 0x0200u) && sub == 0) return true;    /* STRH */
		}
		return false;
	}
	if (top == 3 && !(op & 0x0800u)) return true;           /* STR / STRB imm */
	if (top == 4 && !(op & 0x0800u)) return true;           /* STRH / STR SP */
	if (top == 5 && (op & 0x1600u) == 0x1400u && !(op & 0x0800u)) return true; /* PUSH */
	if (top == 6) {
		if (!(op & 0x1000u) && !(op & 0x0800u)) return true;/* STMIA */
		if ((op & 0x1000u) && (op & 0x0F00u) < 0x0E00u) return true; /* Bcc */
	}
	return false;
}

/* ---- ARM instruction classification & emission ----------------------------- */
static insn_kind_t classify_arm(bool is_v5, uint32_t op, uint32_t *extra_cyc)
{
	*extra_cyc = 0;
	unsigned cond = op >> 28;
	if (cond == 0xFu) {
		if (!is_v5) return INSN_OK;                         /* ARMv4T NV: 1-cycle NOP */
		if ((op & 0x0E000000u) == 0x0A000000u) return INSN_END_BLOCK; /* BLX imm */
		if ((op & 0x0D70F000u) == 0x0550F000u) return INSN_OK;        /* PLD: NOP */
		return INSN_FALLBACK;
	}
	switch ((op >> 25) & 7u) {
	case 0:
		if ((op & 0x90u) == 0x90u) {
			unsigned sh = (op >> 5) & 3u;
			if (sh == 0) {
				if ((op & 0x0F000000u) == 0 && ((op & 0x00800000u) || !(op & 0x00400000u))) {
					unsigned rd = (op >> 16) & 15u, rn = (op >> 12) & 15u;
					unsigned rs = (op >> 8) & 15u, rm = op & 15u;
					if (rd == 15 || rs == 15 || rm == 15) return INSN_FALLBACK;
					if ((op & 0x00A00000u) && rn == 15) return INSN_FALLBACK;
					if ((op & 0x00800000u) && rd == rn) return INSN_FALLBACK;
					*extra_cyc = (op & 0x00800000u) ? 3u : 2u;
					return INSN_OK;
				}
				return INSN_FALLBACK;   /* SWP / UNDEF */
			}
			/* Halfword / signed / LDRD / STRD */
			bool imm = (op >> 22) & 1u, load = (op >> 20) & 1u;
			bool pre = (op >> 24) & 1u, wb = (op >> 21) & 1u;
			unsigned rn = (op >> 16) & 15u, rd = (op >> 12) & 15u, rm = op & 15u;
			if (!imm && (((op >> 8) & 15u) != 0 || rm == 15)) return INSN_FALLBACK;
			if ((!pre || wb) && rn == 15) return INSN_FALLBACK;
			if (!load && sh >= 2) {
				if (!is_v5 || (rd & 1u) || rd == 14) return INSN_FALLBACK;
				if ((!pre || wb) && (rn == rd || rn == rd + 1)) return INSN_FALLBACK;
				*extra_cyc = 2u;
				return INSN_OK;
			}
			*extra_cyc = 1u;
			return (load && rd == 15) ? INSN_END_BLOCK : INSN_OK;
		}
		__attribute__((fallthrough));
	case 1:
		if ((op & 0x01900000u) == 0x01000000u) {
			if ((op >> 25) & 1u) {
				if ((op & 0x0FF00000u) == 0x03200000u) return INSN_OK; /* MSR CPSR, #imm */
				return INSN_FALLBACK;
			}
			unsigned sub = (op >> 4) & 15u;
			if (sub == 0x0) {
				if (!(op & 0x00600000u) && (op & 0x000F0F0Fu) == 0x000F0000u && ((op >> 12) & 15u) != 15u)
					return INSN_OK;                         /* MRS Rd, CPSR */
				if ((op & 0x00600000u) == 0x00200000u && (op & 0x0000FF00u) == 0x0000F000u)
					return INSN_OK;                         /* MSR CPSR, Rm */
				return INSN_FALLBACK;
			}
			if (sub == 0x1) {
				if ((op & 0x0FFFFFF0u) == 0x012FFF10u) return INSN_END_BLOCK; /* BX */
				if (is_v5 && (op & 0x0FFF0FF0u) == 0x016F0F10u) {             /* CLZ */
					if (((op >> 12) & 15u) == 15 || (op & 15u) == 15) return INSN_FALLBACK;
					return INSN_OK;
				}
				return INSN_FALLBACK;
			}
			if (sub == 0x3 && is_v5 && (op & 0x0FFFFFF0u) == 0x012FFF30u)
				return INSN_END_BLOCK;                      /* BLX reg */
			if (sub == 0x5 && is_v5 && (op & 0x0F900FF0u) == 0x01000050u) {   /* QADD/QSUB/QDADD/QDSUB */
				if (((op >> 16) & 15u) == 15 || ((op >> 12) & 15u) == 15 || (op & 15u) == 15)
					return INSN_FALLBACK;
				return INSN_OK;
			}
			if (is_v5 && (sub == 0x8 || sub == 0xA || sub == 0xC || sub == 0xE)) { /* DSP mul */
				unsigned rd = (op >> 16) & 15u, ra = (op >> 12) & 15u;
				unsigned rs = (op >> 8) & 15u, rm = op & 15u;
				unsigned dkind = (op >> 21) & 3u;
				if (rd == 15 || rs == 15 || rm == 15) return INSN_FALLBACK;
				if (dkind != 3 && !(dkind == 1 && ((op >> 5) & 1u)) && ra == 15) return INSN_FALLBACK;
				if (dkind == 2 && rd == ra) return INSN_FALLBACK;
				*extra_cyc = 1u;
				return INSN_OK;
			}
			return INSN_FALLBACK;                           /* MRS, MSR, BKPT, UNDEF */
		}
		{
			bool imm = (op >> 25) & 1u, s = (op >> 20) & 1u;
			unsigned opc = (op >> 21) & 15u, rd = (op >> 12) & 15u;
			if (!imm && (op & 0x10u) && (((op >> 8) & 15u) == 15)) return INSN_FALLBACK;
			bool writes = (opc < 8 || opc >= 12);
			if (rd == 15 && s) return writes ? INSN_END_BLOCK : INSN_FALLBACK;
			return (writes && rd == 15) ? INSN_END_BLOCK : INSN_OK;
		}
	case 2:
	case 3:
		if (((op >> 25) & 7u) == 3 && (op & 0x10u)) return INSN_FALLBACK;
		{
			bool reg = (op >> 25) & 1u, pre = (op >> 24) & 1u, wb = (op >> 21) & 1u, load = (op >> 20) & 1u;
			unsigned rn = (op >> 16) & 15u, rd = (op >> 12) & 15u;
			if (reg && (op & 15u) == 15) return INSN_FALLBACK;
			if ((!pre || wb) && rn == 15) return INSN_FALLBACK;
			*extra_cyc = 1u;
			return (load && rd == 15) ? INSN_END_BLOCK : INSN_OK;
		}
	case 4: {
		bool user_bank = (op >> 22) & 1u, wb = (op >> 21) & 1u, load = (op >> 20) & 1u;
		unsigned rn = (op >> 16) & 15u;
		uint32_t rlist = op & 0xFFFFu;
		if (user_bank || rlist == 0 || rn == 15) return INSN_FALLBACK;
		if (wb && (rlist & (1u << rn))) return INSN_FALLBACK;
		*extra_cyc = popcount16(rlist);
		return (load && (rlist & 0x8000u)) ? INSN_END_BLOCK : INSN_OK;
	}
	case 5:
		return INSN_END_BLOCK;                              /* B / BL */
	default:
		if (is_v5 && (op & 0x0FF00F10u) == 0x0E100F10u) {   /* MRC p15, 0, Rd, c9, c1, 0/1 (DTCM/ITCM reg) */
			unsigned crn = (op >> 16) & 15u, rd = (op >> 12) & 15u;
			unsigned crm = op & 15u, op2 = (op >> 5) & 7u;
			if (rd != 15 && crn == 9 && crm == 1 && (op2 == 0 || op2 == 1))
				return INSN_OK;
		}
		if (is_v5 && (op & 0x0FFF0F10u) == 0x0E070F10u) {   /* MCR p15, 0, Rd, c7, CRm, op2 (cache/WFI) */
			unsigned crm = op & 15u, op2 = (op >> 5) & 7u;
			return (crm == 0u && op2 == 4u) ? INSN_END_BLOCK : INSN_OK;
		}
		return INSN_FALLBACK;                               /* SWI / other CP15 / UNDEF */
	}
}

/* ---- Thumb instruction classification -------------------------------------- */
static insn_kind_t classify_thumb(bool is_v5, uint16_t op, uint32_t *extra_cyc)
{
	*extra_cyc = 0;
	switch (op >> 13) {
	case 0:
	case 1:
		return INSN_OK;
	case 2:
		if ((op & 0x1000u) == 0) {
			if ((op & 0x0C00u) == 0) {
				unsigned alu = (op >> 6) & 15u;
				if (alu == 2 || alu == 3 || alu == 4 || alu == 7) *extra_cyc = 1u;
				else if (alu == 13) *extra_cyc = 2u;
				return INSN_OK;
			}
			if ((op & 0x0C00u) == 0x0400u) {
				unsigned sub = (op >> 8) & 3u;
				unsigned rd = (op & 7u) | ((op >> 4) & 8u);
				if (sub == 3) {
					if ((op & 7u) || ((op & 0x80u) && !is_v5)) return INSN_FALLBACK;
					return INSN_END_BLOCK;                  /* BX / BLX reg */
				}
				if ((sub == 0 || sub == 2) && rd == 15) return INSN_END_BLOCK;
				return INSN_OK;
			}
			*extra_cyc = 1u;
			return INSN_OK;                                 /* LDR [PC, #imm] */
		}
		*extra_cyc = 1u;
		return INSN_OK;
	case 3:
	case 4:
		*extra_cyc = 1u;
		return INSN_OK;
	case 5:
		if (!(op & 0x1000u) || (op & 0x0F00u) == 0) return INSN_OK;
		if ((op & 0x0600u) == 0x0400u) {
			bool load = (op & 0x0800u) != 0;
			uint32_t list = op & 0xFFu;
			if (load && (op & 0x100u)) list |= 0x8000u;
			if (!load && (op & 0x100u)) list |= 0x4000u;
			*extra_cyc = popcount16(list);
			return (load && (list & 0x8000u)) ? INSN_END_BLOCK : INSN_OK;
		}
		return INSN_FALLBACK;                               /* BKPT / UNDEF */
	case 6:
		if (!(op & 0x1000u)) {
			unsigned rn = (op >> 8) & 7u;
			uint32_t list = op & 0xFFu;
			if (list == 0 || (list & (1u << rn))) return INSN_FALLBACK;
			*extra_cyc = popcount16(list);
			return INSN_OK;
		}
		if ((op & 0x0F00u) >= 0x0E00u) return INSN_FALLBACK;/* SWI / UNDEF */
		return INSN_END_BLOCK;                              /* Bcc */
	default: {
		unsigned sub = (op >> 11) & 3u;
		if (sub == 0) return INSN_END_BLOCK;                /* B */
		if (sub == 1) return (!is_v5 || (op & 1u)) ? INSN_FALLBACK : INSN_END_BLOCK; /* BLX suffix */
		if (sub == 2) return INSN_OK;                       /* BL prefix */
		return INSN_END_BLOCK;                              /* BL suffix */
	}
	}
}

/* ---- Shared LDM / STM emitter (used by ARM LDM/STM and Thumb PUSH/POP/LDMIA/STMIA) ---- */
static void emit_block_xfer(comp_t *c, unsigned cond, uint32_t insn_pc, unsigned rn, uint32_t rlist,
                            bool pre, bool up, bool wb, bool load, bool flags_live, uint32_t cyc_base)
{
	nds_emit *e = &c->e;
	unsigned count = popcount16(rlist);
	uint32_t *b_skip = (cond != AE_AL) ? ae_b_placeholder(e, cond ^ 1u) : NULL;

	/* Extra memory cycles are subtracted incrementally between words so cur_rem matches
	 * arm_block_transfer's per-word c->cycles++ during nds_sched_sync_peer! */

	/* Save host CPSR to [sp, #0] if needed (always for stores in case of early exit). */
	bool save_flags = flags_live || !load;
	if (save_flags) {
		ae_mrs(e, AE_AL, 3);
		ae_str_imm(e, AE_AL, 3, 13, 0);
	}

	/* Compute start address (aligned & ~3) into r0, and writeback value into r2. */
	unsigned hrn = load_greg(e, AE_AL, rn, 1, 0);
	if (up) {
		if (pre) ae_add_imm(e, AE_AL, false, 0, hrn, 4u);
		else ae_mov(e, AE_AL, 0, hrn);
		if (wb) ae_add_imm(e, AE_AL, false, 2, hrn, count * 4u);
	} else {
		uint32_t low_off = pre ? count * 4u : (count - 1u) * 4u;
		if (low_off) ae_sub_imm(e, AE_AL, false, 0, hrn, low_off);
		else ae_mov(e, AE_AL, 0, hrn);
		if (wb) ae_sub_imm(e, AE_AL, false, 2, hrn, count * 4u);
	}
	ae_bic_imm(e, AE_AL, 0, 0, 3u);     /* LDM/STM never rotate unaligned addresses */
	if (wb)
		store_greg(e, AE_AL, rn, 2);    /* rn is guaranteed not in rlist when wb==true */

	ae_mov_imm(e, AE_AL, 1, rlist & 0xFFFFu);
	ae_mov_imm(e, AE_AL, 2, count);
	if (load) {
		ae_bl(e, AE_AL, c->jc->stubs.block_ldm);
		if (rlist & 0x8000u) ae_str_imm(e, AE_AL, 0, 13, 4);
	} else {
		if (rlist & 0x8000u) ae_mov_imm(e, AE_AL, 3, insn_pc + (c->thumb ? 6u : 12u));
		ae_bl(e, AE_AL, c->jc->stubs.block_stm);
		ae_cmp_imm(e, AE_AL, 0, 0);
		uint32_t *b_ee = ae_b_placeholder(e, AE_NE);
		record_early(c, b_ee, insn_pc + (c->thumb ? 2u : 4u), cyc_base + (cond != AE_AL ? 1u : 0u), true);
	}
	if (cond == AE_AL && count > 1u)
		c->flushed_cyc += count - 1u;

	if (save_flags) {
		ae_ldr_imm(e, AE_AL, 3, 13, 0);
		ae_msr_f_reg(e, AE_AL, 3);
	}

	if (load && (rlist & 0x8000u)) {
		ae_ldr_imm(e, AE_AL, 0, 13, 4);
		if (c->is_v5) emit_interwork_r0(e);
		else ae_bic_imm(e, AE_AL, 0, 0, c->thumb ? 1u : 3u);
		emit_indirect_exit(c, cyc_base + 2u + (cond != AE_AL ? 1u : 0u));
	} else if (cond != AE_AL) {
		ae_sub_imm(e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, 1u);
	}

	if (b_skip) {
		ae_patch_emit(e, b_skip, ae_here(e));
		if (load && (rlist & 0x8000u))
			emit_direct_exit(c, insn_pc + (c->thumb ? 2u : 4u), c->thumb, cyc_base);
	}
}

static bool try_fold_literal_u32(comp_t *c, uint32_t addr, uint32_t *out_val)
{
	return nds_jit_try_fold_literal_u32(c->jit, c->nds, c->cpu_idx, addr, out_val);
}

static void emit_load_inline(comp_t *c, unsigned kind, void *stub, void *tcm_stub, bool flags_live, bool prefer_tcm)
{
	nds_jit_emit_load_inline(&c->e, c->jc, c->cpu_idx, kind, stub, tcm_stub, flags_live, prefer_tcm);
}

static void emit_store_inline(comp_t *c, unsigned size, void *stub, void *tcm_stub,
                              uint32_t next_pc, uint32_t cyc_so_far, bool flags_live, bool prefer_tcm)
{
	uint32_t *b_ee = nds_jit_emit_store_inline(&c->e, c->jc, c->cpu_idx, size, stub, tcm_stub, flags_live, prefer_tcm);
	record_early(c, b_ee, next_pc, cyc_so_far, false);
}

/* ---- ARM instruction emitters ---------------------------------------------- */
static void emit_arm_mul(comp_t *c, unsigned cond, uint32_t op)
{
	nds_emit *e = &c->e;
	bool s = (op >> 20) & 1u;
	unsigned rd = (op >> 16) & 15u, rn = (op >> 12) & 15u;
	unsigned rs = (op >> 8) & 15u, rm = op & 15u;
	uint32_t *b_skip = (cond != AE_AL) ? ae_b_placeholder(e, cond ^ 1u) : NULL;
	if (!(op & 0x00800000u)) {
		if (cond != AE_AL) ae_sub_imm(e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, 2u);
		unsigned hrm = load_greg(e, AE_AL, rm, 1, 0);
		unsigned hrs = load_greg(e, AE_AL, rs, 2, 0);
		unsigned hrd = dest_hreg(rd, 0);
		if (op & 0x00200000u) {
			unsigned hrn = load_greg(e, AE_AL, rn, 3, 0);
			ae_mla(e, AE_AL, s, hrd, hrm, hrs, hrn);
		} else {
			ae_mul(e, AE_AL, s, hrd, hrm, hrs);
		}
		commit_dest(e, AE_AL, rd, hrd);
	} else {
		if (cond != AE_AL) ae_sub_imm(e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, 3u);
		unsigned op2 = (op >> 21) & 3u;
		bool accum = (op2 == 1 || op2 == 3);
		unsigned hrm = load_greg(e, AE_AL, rm, 2, 0);
		unsigned hrs = load_greg(e, AE_AL, rs, 3, 0);
		unsigned hrdhi = dest_hreg(rd, 0);
		unsigned hrdlo = dest_hreg(rn, 1);
		if (accum) {
			if (!reg_cached(rd)) ae_ldr_imm(e, AE_AL, hrdhi, JIT_REG_CPU, (int32_t)JIT_OFF_R(rd));
			if (!reg_cached(rn)) ae_ldr_imm(e, AE_AL, hrdlo, JIT_REG_CPU, (int32_t)JIT_OFF_R(rn));
		}
		ae_mull(e, AE_AL, op2, s, hrdhi, hrdlo, hrm, hrs);
		commit_dest(e, AE_AL, rd, hrdhi);
		commit_dest(e, AE_AL, rn, hrdlo);
	}
	if (b_skip) ae_patch_emit(e, b_skip, ae_here(e));
}

static void emit_arm_ldrd_strd(comp_t *c, unsigned cond, uint32_t pc, uint32_t op, unsigned sh,
                               bool flags_live, uint32_t cyc_so_far)
{
	nds_emit *e = &c->e;
	bool pre = (op >> 24) & 1u, up = (op >> 23) & 1u, imm = (op >> 22) & 1u, wb = (op >> 21) & 1u;
	unsigned rn = (op >> 16) & 15u, rd = (op >> 12) & 15u, rm = op & 15u;
	bool writeback = !pre || wb;
	uint32_t *b_skip = (cond != AE_AL) ? ae_b_placeholder(e, cond ^ 1u) : NULL;
	unsigned hrn = load_greg(e, AE_AL, rn, 0, pc + 8u);
	if (imm) {
		uint32_t off = ((op >> 4) & 0xF0u) | (op & 0xFu);
		if (up) ae_add_imm(e, AE_AL, false, 1, hrn, off);
		else ae_sub_imm(e, AE_AL, false, 1, hrn, off);
	} else {
		unsigned hrm = load_greg(e, AE_AL, rm, 2, 0);
		ae_dp_reg(e, AE_AL, up ? AE_ADD : AE_SUB, false, 1, hrn, hrm, AE_LSL, 0);
	}
	ae_mov(e, AE_AL, 0, pre ? 1u : hrn);
	ae_bic_imm(e, AE_AL, 0, 0, 3u);
	if (sh == 2) {
		if (flags_live) { ae_mrs(e, AE_AL, 3); ae_str_imm(e, AE_AL, 3, 13, 0); }
		ae_mov(e, AE_AL, 12, 0);
		ae_str_imm(e, AE_AL, 1, 13, 4);    /* save moved */
		ae_bl(e, AE_AL, c->jc->stubs.read32);
		ae_sub_imm(e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, 1u);
		if (cond == AE_AL) c->flushed_cyc += 1u;
		ae_str_imm(e, AE_AL, 0, 13, 8);    /* save lo */
		ae_add_imm(e, AE_AL, false, 0, 12, 4u);
		ae_bl(e, AE_AL, c->jc->stubs.read32);
		if (cond != AE_AL) ae_sub_imm(e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, 1u);
		if (writeback) {
			ae_ldr_imm(e, AE_AL, 1, 13, 4);
			store_greg(e, AE_AL, rn, 1);
		}
		ae_ldr_imm(e, AE_AL, 2, 13, 8);
		store_greg(e, AE_AL, rd, 2);
		store_greg(e, AE_AL, rd + 1, 0);
		if (flags_live) { ae_ldr_imm(e, AE_AL, 3, 13, 0); ae_msr_f_reg(e, AE_AL, 3); }
	} else {
		ae_mrs(e, AE_AL, 3); ae_str_imm(e, AE_AL, 3, 13, 0);
		ae_mov(e, AE_AL, 12, 0);
		if (writeback) store_greg(e, AE_AL, rn, 1);
		unsigned hv0 = load_greg(e, AE_AL, rd, 1, 0);
		ae_mov(e, AE_AL, 1, hv0);
		ae_bl(e, AE_AL, c->jc->stubs.write32);
		ae_sub_imm(e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, 1u);
		if (cond == AE_AL) c->flushed_cyc += 1u;
		ae_str_imm(e, AE_AL, 0, 13, 8);
		ae_add_imm(e, AE_AL, false, 0, 12, 4u);
		unsigned hv1 = load_greg(e, AE_AL, rd + 1, 1, 0);
		ae_mov(e, AE_AL, 1, hv1);
		ae_bl(e, AE_AL, c->jc->stubs.write32);
		ae_ldr_imm(e, AE_AL, 2, 13, 8);
		ae_dp_reg(e, AE_AL, AE_ORR, false, 0, 0, 2, AE_LSL, 0);
		ae_cmp_imm(e, AE_AL, 0, 0);
		uint32_t *b_ee = ae_b_placeholder(e, AE_NE);
		record_early(c, b_ee, pc + 4u, cyc_so_far + (cond != AE_AL ? 1u : 0u), true);
		if (cond != AE_AL) ae_sub_imm(e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, 1u);
		ae_ldr_imm(e, AE_AL, 3, 13, 0); ae_msr_f_reg(e, AE_AL, 3);
	}
	if (b_skip) ae_patch_emit(e, b_skip, ae_here(e));
}

static void emit_arm_halfword(comp_t *c, unsigned cond, uint32_t pc, uint32_t op, unsigned sh,
                              bool flags_live, uint32_t cyc_so_far)
{
	nds_emit *e = &c->e;
	bool pre = (op >> 24) & 1u, up = (op >> 23) & 1u, imm = (op >> 22) & 1u;
	bool wb = (op >> 21) & 1u, load = (op >> 20) & 1u;
	unsigned rn = (op >> 16) & 15u, rd = (op >> 12) & 15u, rm = op & 15u;
	bool writeback = !pre || wb;
	if (!load && sh >= 2) {
		emit_arm_ldrd_strd(c, cond, pc, op, sh, flags_live, cyc_so_far);
		return;
	}
	uint32_t *b_skip = (cond != AE_AL) ? ae_b_placeholder(e, cond ^ 1u) : NULL;
	unsigned hrn = load_greg(e, AE_AL, rn, 0, pc + 8u);
	if (imm) {
		uint32_t off = ((op >> 4) & 0xF0u) | (op & 0xFu);
		if (up) ae_add_imm(e, AE_AL, false, 1, hrn, off);
		else ae_sub_imm(e, AE_AL, false, 1, hrn, off);
	} else {
		unsigned hrm = load_greg(e, AE_AL, rm, 2, 0);
		ae_dp_reg(e, AE_AL, up ? AE_ADD : AE_SUB, false, 1, hrn, hrm, AE_LSL, 0);
	}
	if (load) {
		ae_mov(e, AE_AL, 0, pre ? 1u : hrn);
		unsigned kind = (sh == 1) ? 1u : (sh == 2 ? 4u : 2u);
		void *stub = (sh == 1) ? c->jc->stubs.read16 : (sh == 2 ? c->jc->stubs.read8s : c->jc->stubs.read16s);
		void *ts   = (sh == 1) ? c->jc->stubs.tcm_read16 : (sh == 2 ? c->jc->stubs.tcm_read8s : c->jc->stubs.tcm_read16s);
		emit_load_inline(c, kind, stub, ts, flags_live, rn == 13);
		if (writeback) store_greg(e, AE_AL, rn, 1);
		if (rd == 15) {
			ae_bic_imm(e, AE_AL, 0, 0, 3u);
			emit_indirect_exit(c, cyc_so_far + 2u + (cond != AE_AL ? 1u : 0u));
		} else {
			if (cond != AE_AL) ae_sub_imm(e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, 1u);
			store_greg(e, AE_AL, rd, 0);
		}
	} else {
		ae_mov(e, AE_AL, 2, 1);    /* r2 = moved */
		ae_mov(e, AE_AL, 0, pre ? 2u : hrn);
		unsigned hv = load_greg(e, AE_AL, rd, 1, pc + 12u);
		ae_mov(e, AE_AL, 1, hv);
		if (writeback) store_greg(e, AE_AL, rn, 2);
		emit_store_inline(c, 2, c->jc->stubs.write16, c->jc->stubs.tcm_write16, pc + 4u,
		                  cyc_so_far + (cond != AE_AL ? 1u : 0u), flags_live, rn == 13);
		if (cond != AE_AL) ae_sub_imm(e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, 1u);
	}
	if (b_skip) {
		ae_patch_emit(e, b_skip, ae_here(e));
		if (load && rd == 15)
			emit_direct_exit(c, pc + 4u, false, cyc_so_far);
	}
}

static void emit_arm_misc_dsp(comp_t *c, unsigned cond, uint32_t pc, uint32_t op, uint32_t cyc_so_far)
{
	nds_emit *e = &c->e;
	if (((op >> 25) & 1u) || (((op >> 4) & 15u) == 0x0)) {
		if (!((op >> 25) & 1u) && !(op & 0x00200000u))
			nds_jit_emit_mrs_cpsr(e, cond, c->is_v5, (op >> 12) & 15u);
		else
			record_early(c, nds_jit_emit_msr_cpsr(e, c->jc, cond, op, pc), pc + 4u, cyc_so_far, false);
		return;
	}
	unsigned sub = (op >> 4) & 15u;
	if (sub == 0x1 && (op & 0x0FFFFFF0u) == 0x012FFF10u) {
		/* BX Rm */
		uint32_t *b_skip = (cond != AE_AL) ? ae_b_placeholder(e, cond ^ 1u) : NULL;
		unsigned hrm = load_greg(e, AE_AL, op & 15u, 0, pc + 8u);
		ae_mov(e, AE_AL, 0, hrm);
		emit_interwork_r0(e);
		emit_indirect_exit(c, cyc_so_far + 2u);
		if (b_skip) {
			ae_patch_emit(e, b_skip, ae_here(e));
			emit_direct_exit(c, pc + 4u, false, cyc_so_far);
		}
		return;
	}
	if (sub == 0x1 && (op & 0x0FFF0FF0u) == 0x016F0F10u) {
		/* CLZ Rd, Rm */
		unsigned rd = (op >> 12) & 15u;
		unsigned hrm = load_greg(e, cond, op & 15u, 1, 0);
		unsigned hrd = dest_hreg(rd, 0);
		ae_clz(e, cond, hrd, hrm);
		commit_dest(e, cond, rd, hrd);
		return;
	}
	if (sub == 0x3 && (op & 0x0FFFFFF0u) == 0x012FFF30u) {
		/* BLX Rm */
		uint32_t *b_skip = (cond != AE_AL) ? ae_b_placeholder(e, cond ^ 1u) : NULL;
		unsigned hrm = load_greg(e, AE_AL, op & 15u, 0, pc + 8u);
		ae_mov(e, AE_AL, 0, hrm);
		ae_mov_imm(e, AE_AL, 1, pc + 4u);
		store_greg(e, AE_AL, 14, 1);
		emit_interwork_r0(e);
		emit_indirect_exit(c, cyc_so_far + 2u);
		if (b_skip) {
			ae_patch_emit(e, b_skip, ae_here(e));
			emit_direct_exit(c, pc + 4u, false, cyc_so_far);
		}
		return;
	}
	if (sub == 0x5) {
		/* QADD, QSUB, QDADD, QDSUB */
		unsigned kind = (op >> 21) & 3u;
		unsigned rn = (op >> 16) & 15u, rd = (op >> 12) & 15u, rm = op & 15u;
		unsigned hrm = load_greg(e, cond, rm, 1, 0);
		unsigned hrn = load_greg(e, cond, rn, 2, 0);
		unsigned hrd = dest_hreg(rd, 0);
		ae_qop(e, cond, kind, hrd, hrm, hrn);
		commit_dest(e, cond, rd, hrd);
		return;
	}
	/* DSP multiplies: SMLAxy, SMLAWy, SMULWy, SMLALxy, SMULxy */
	unsigned op2 = (op >> 21) & 3u;
	unsigned rd = (op >> 16) & 15u, ra = (op >> 12) & 15u;
	unsigned rs = (op >> 8) & 15u, rm = op & 15u;
	unsigned y = (op >> 6) & 1u, x = (op >> 5) & 1u;
	uint32_t *b_skip = (cond != AE_AL) ? ae_b_placeholder(e, cond ^ 1u) : NULL;
	if (cond != AE_AL) ae_sub_imm(e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, 1u);
	unsigned hrm = load_greg(e, AE_AL, rm, 2, 0);
	unsigned hrs = load_greg(e, AE_AL, rs, 3, 0);
	if (op2 == 2) {
		unsigned hrdhi = dest_hreg(rd, 0);
		unsigned hrdlo = dest_hreg(ra, 1);
		if (!reg_cached(rd)) ae_ldr_imm(e, AE_AL, hrdhi, JIT_REG_CPU, (int32_t)JIT_OFF_R(rd));
		if (!reg_cached(ra)) ae_ldr_imm(e, AE_AL, hrdlo, JIT_REG_CPU, (int32_t)JIT_OFF_R(ra));
		ae_dsp_mul(e, AE_AL, op2, hrdhi, hrdlo, hrs, y, x, hrm);
		commit_dest(e, AE_AL, rd, hrdhi);
		commit_dest(e, AE_AL, ra, hrdlo);
	} else if (op2 == 3 || (op2 == 1 && x == 1)) {
		unsigned hrd = dest_hreg(rd, 0);
		ae_dsp_mul(e, AE_AL, op2, hrd, 0, hrs, y, x, hrm);
		commit_dest(e, AE_AL, rd, hrd);
	} else {
		unsigned hra = load_greg(e, AE_AL, ra, 1, 0);
		unsigned hrd = dest_hreg(rd, 0);
		ae_dsp_mul(e, AE_AL, op2, hrd, hra, hrs, y, x, hrm);
		commit_dest(e, AE_AL, rd, hrd);
	}
	if (b_skip) ae_patch_emit(e, b_skip, ae_here(e));
}

static void emit_arm_dp(comp_t *c, unsigned cond, uint32_t pc, uint32_t op, uint32_t cyc_so_far)
{
	nds_emit *e = &c->e;
	bool imm = (op >> 25) & 1u, s = (op >> 20) & 1u;
	unsigned opc = (op >> 21) & 15u, rn = (op >> 16) & 15u, rd = (op >> 12) & 15u;
	bool writes = (opc < 8 || opc >= 12);
	bool uses_rn = (opc != AE_MOV && opc != AE_MVN);
	bool reg_shift = !imm && (op & 0x10u);
	uint32_t pc_val = pc + (reg_shift ? 12u : 8u);

	if (writes && rd == 15) {
		uint32_t *b_skip = (cond != AE_AL) ? ae_b_placeholder(e, cond ^ 1u) : NULL;
		unsigned hrn = uses_rn ? load_greg(e, AE_AL, rn, 1, pc_val) : 0;
		if (imm) {
			ae_dp_imm(e, AE_AL, opc, false, 0, hrn, op & 0xFFFu);
		} else if (reg_shift) {
			unsigned hrm = load_greg(e, AE_AL, op & 15u, 2, pc_val);
			unsigned hrs = load_greg(e, AE_AL, (op >> 8) & 15u, 3, 0);
			ae_dp_reg_rs(e, AE_AL, opc, false, 0, hrn, hrm, (op >> 5) & 3u, hrs);
		} else {
			unsigned hrm = load_greg(e, AE_AL, op & 15u, 2, pc_val);
			ae_dp_reg(e, AE_AL, opc, false, 0, hrn, hrm, (op >> 5) & 3u, (op >> 7) & 31u);
		}
		if (s) {
			/* Exception return (e.g. subs pc, lr, #4): restore CPSR from SPSR & swap banks. */
			ae_mrs(e, AE_AL, 2);
			ae_mov(e, AE_AL, 1, 0);
			ae_mov(e, AE_AL, 0, JIT_REG_RT);
			ae_ldr_imm(e, AE_AL, 3, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, exc_return));
			ae_blx_reg(e, AE_AL, 3);
			ae_ldr_imm(e, AE_AL, 2, JIT_REG_CPU, JIT_OFF_CPSR);
			ae_msr_f_reg(e, AE_AL, 2);
		} else {
			ae_bic_imm(e, AE_AL, 0, 0, 3u);
		}
		emit_indirect_exit_ex(c, cyc_so_far + 2u, !s);
		if (b_skip) {
			ae_patch_emit(e, b_skip, ae_here(e));
			emit_direct_exit(c, pc + 4u, false, cyc_so_far);
		}
		return;
	}

	/* If conditional + sets flags + writes an uncached reg, skip-branch so commit_dest
	 * does not test the newly updated flags instead of the original condition! */
	bool need_skip = (cond != AE_AL) && s && writes && !reg_cached(rd);
	uint32_t *b_skip = need_skip ? ae_b_placeholder(e, cond ^ 1u) : NULL;
	unsigned ec = need_skip ? AE_AL : cond;
	unsigned hrn = uses_rn ? load_greg(e, ec, rn, 1, pc_val) : 0;
	unsigned hrd = writes ? dest_hreg(rd, 0) : 0;
	if (imm) {
		ae_dp_imm(e, ec, opc, s, hrd, hrn, op & 0xFFFu);
	} else if (reg_shift) {
		unsigned hrm = load_greg(e, ec, op & 15u, 2, pc_val);
		unsigned hrs = load_greg(e, ec, (op >> 8) & 15u, 3, 0);
		ae_dp_reg_rs(e, ec, opc, s, hrd, hrn, hrm, (op >> 5) & 3u, hrs);
	} else {
		unsigned hrm = load_greg(e, ec, op & 15u, 2, pc_val);
		ae_dp_reg(e, ec, opc, s, hrd, hrn, hrm, (op >> 5) & 3u, (op >> 7) & 31u);
	}
	if (writes) commit_dest(e, ec, rd, hrd);
	if (b_skip) ae_patch_emit(e, b_skip, ae_here(e));
}

static void emit_arm_sdt(comp_t *c, unsigned cond, uint32_t pc, uint32_t op, bool flags_live, uint32_t cyc_so_far)
{
	nds_emit *e = &c->e;
	bool reg = (op >> 25) & 1u, pre = (op >> 24) & 1u, up = (op >> 23) & 1u;
	bool byte = (op >> 22) & 1u, wb = (op >> 21) & 1u, load = (op >> 20) & 1u;
	unsigned rn = (op >> 16) & 15u, rd = (op >> 12) & 15u;
	bool writeback = !pre || wb;
	uint32_t *b_skip = (cond != AE_AL) ? ae_b_placeholder(e, cond ^ 1u) : NULL;

	if (load && !byte && !reg && pre && !wb && rn == 15 && rd != 15) {
		uint32_t off = op & 0xFFFu;
		uint32_t lit_addr = up ? (pc + 8u + off) : (pc + 8u - off);
		uint32_t lit_val = 0;
		if (try_fold_literal_u32(c, lit_addr, &lit_val)) {
			unsigned hrd = dest_hreg(rd, 0);
			ae_mov_imm(e, AE_AL, hrd, lit_val);
			commit_dest(e, AE_AL, rd, hrd);
			if (cond != AE_AL) ae_sub_imm(e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, 1u);
			if (b_skip) ae_patch_emit(e, b_skip, ae_here(e));
			return;
		}
	}

	unsigned hrn = load_greg(e, AE_AL, rn, 0, pc + 8u);
	if (!reg) {
		uint32_t off = op & 0xFFFu;
		if (up) ae_add_imm(e, AE_AL, false, 1, hrn, off);
		else ae_sub_imm(e, AE_AL, false, 1, hrn, off);
	} else {
		unsigned hrm = load_greg(e, AE_AL, op & 15u, 2, 0);
		ae_dp_reg(e, AE_AL, up ? AE_ADD : AE_SUB, false, 1, hrn, hrm, (op >> 5) & 3u, (op >> 7) & 31u);
	}

	if (load) {
		ae_mov(e, AE_AL, 0, pre ? 1u : hrn);
		emit_load_inline(c, byte ? 3u : 0u, byte ? c->jc->stubs.read8 : c->jc->stubs.read32,
		                 byte ? c->jc->stubs.tcm_read8 : c->jc->stubs.tcm_read32, flags_live, rn == 13);
		if (writeback) store_greg(e, AE_AL, rn, 1);
		if (rd == 15) {
			if (!byte && c->is_v5) emit_interwork_r0(e);
			else ae_bic_imm(e, AE_AL, 0, 0, 3u);
			emit_indirect_exit(c, cyc_so_far + 2u + (cond != AE_AL ? 1u : 0u));
		} else {
			if (cond != AE_AL) ae_sub_imm(e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, 1u);
			store_greg(e, AE_AL, rd, 0);
		}
	} else {
		ae_mov(e, AE_AL, 2, 1);   /* r2 = moved */
		ae_mov(e, AE_AL, 0, pre ? 2u : hrn);
		unsigned hv = load_greg(e, AE_AL, rd, 1, pc + 12u);
		ae_mov(e, AE_AL, 1, hv);
		if (writeback) store_greg(e, AE_AL, rn, 2);
		emit_store_inline(c, byte ? 1u : 4u, byte ? c->jc->stubs.write8 : c->jc->stubs.write32,
		                  byte ? c->jc->stubs.tcm_write8 : c->jc->stubs.tcm_write32, pc + 4u,
		                  cyc_so_far + (cond != AE_AL ? 1u : 0u), flags_live, rn == 13);
		if (cond != AE_AL) ae_sub_imm(e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, 1u);
	}
	if (b_skip) {
		ae_patch_emit(e, b_skip, ae_here(e));
		if (load && rd == 15)
			emit_direct_exit(c, pc + 4u, false, cyc_so_far);
	}
}

static void emit_arm_branch(comp_t *c, unsigned cond, uint32_t pc, uint32_t op, uint32_t cyc_so_far)
{
	nds_emit *e = &c->e;
	int32_t off = (int32_t)(op << 8) >> 6;
	uint32_t target = (pc + 8u + (uint32_t)off) & ~3u;
	bool link = (op & 0x01000000u) != 0;
	if (cond == AE_AL) {
		if (link) {
			ae_mov_imm(e, AE_AL, 0, pc + 4u);
			store_greg(e, AE_AL, 14, 0);
		}
		emit_direct_exit(c, target, false, cyc_so_far + 2u);
	} else {
		emit_add_insns(c, c->cur_insn_num);
		uint32_t *b_taken = ae_b_placeholder(e, cond);
		emit_direct_exit_ex(c, pc + 4u, false, cyc_so_far, false);
		ae_patch_emit(e, b_taken, ae_here(e));
		if (link) {
			ae_mov_imm(e, AE_AL, 0, pc + 4u);
			store_greg(e, AE_AL, 14, 0);
		}
		emit_direct_exit_ex(c, target, false, cyc_so_far + 2u, false);
	}
}

/* ---- Emit a single ARM instruction ----------------------------------------- */
static void emit_arm_insn(comp_t *c, uint32_t pc, uint32_t op, bool flags_live, uint32_t cyc_so_far)
{
	nds_emit *e = &c->e;
	unsigned cond = op >> 28;
	if (cond == 0xFu) {
		if (!c->is_v5) return;  /* NV NOP */
		if ((op & 0x0E000000u) == 0x0A000000u) {
			int32_t off = ((int32_t)(op << 8) >> 6) | (int32_t)((op >> 23) & 2u);
			uint32_t target = (pc + 8u + (uint32_t)off) & ~1u;
			ae_mov_imm(e, AE_AL, 0, pc + 4u);
			store_greg(e, AE_AL, 14, 0);
			emit_set_thumb_bit(e, true);
			emit_direct_exit(c, target, true, cyc_so_far + 2u);
		}
		return; /* PLD is NOP */
	}

	switch ((op >> 25) & 7u) {
	case 0:
		if ((op & 0x90u) == 0x90u) {
			unsigned sh = (op >> 5) & 3u;
			if (sh == 0) emit_arm_mul(c, cond, op);
			else emit_arm_halfword(c, cond, pc, op, sh, flags_live, cyc_so_far);
			return;
		}
		__attribute__((fallthrough));
	case 1:
		if ((op & 0x01900000u) == 0x01000000u)
			emit_arm_misc_dsp(c, cond, pc, op, cyc_so_far);
		else
			emit_arm_dp(c, cond, pc, op, cyc_so_far);
		return;
	case 2:
	case 3:
		emit_arm_sdt(c, cond, pc, op, flags_live, cyc_so_far);
		return;
	case 4: {
		bool pre = (op >> 24) & 1u, up = (op >> 23) & 1u, wb = (op >> 21) & 1u, load = (op >> 20) & 1u;
		emit_block_xfer(c, cond, pc, (op >> 16) & 15u, op & 0xFFFFu, pre, up, wb, load, flags_live, cyc_so_far);
		return;
	}
	case 5:
		emit_arm_branch(c, cond, pc, op, cyc_so_far);
		return;
	default: {
		if ((op & 0x0FFF0F10u) == 0x0E070F10u) {
			/* ARM9 MCR p15, 0, Rd, c7, CRm, op2: cache hints are 1-cycle no-ops; c7,c0,4 is WFI halt. */
			if ((op & 15u) == 0u && ((op >> 5) & 7u) == 4u) {
				uint32_t *b_skip = nds_jit_emit_cp15_wfi(e, cond, pc);
				emit_indirect_exit_ex(c, cyc_so_far, false);
				if (b_skip) {
					ae_patch_emit(e, b_skip, ae_here(e));
					emit_direct_exit(c, pc + 4u, false, cyc_so_far);
				}
			}
			return;
		}
		/* ARM9 MRC p15, 0, Rd, c9, c1, 0/1 (DTCM / ITCM region register read) */
		unsigned rd = (op >> 12) & 15u, op2 = (op >> 5) & 7u;
		unsigned hrd = dest_hreg(rd, 0);
		int32_t off = (op2 == 0) ? (int32_t)offsetof(nds_jit_rt, dtcm_reg)
		                         : (int32_t)offsetof(nds_jit_rt, itcm_reg);
		ae_ldr_imm(e, cond, hrd, JIT_REG_RT, off);
		commit_dest(e, cond, rd, hrd);
		return;
	}
	}
}

/* ---- Thumb instruction emitters -------------------------------------------- */
static void emit_thumb_alu(comp_t *c, unsigned rd, unsigned rs, uint16_t op)
{
	nds_emit *e = &c->e;
	unsigned alu = (op >> 6) & 15u;
	unsigned hrd_in = load_greg(e, AE_AL, rd, 1, 0);
	unsigned hrs = load_greg(e, AE_AL, rs, 2, 0);
	unsigned hrd = dest_hreg(rd, 0);
	switch (alu) {
	case 0:  ae_dp_reg(e, AE_AL, AE_AND, true, hrd, hrd_in, hrs, AE_LSL, 0); commit_dest(e, AE_AL, rd, hrd); break;
	case 1:  ae_dp_reg(e, AE_AL, AE_EOR, true, hrd, hrd_in, hrs, AE_LSL, 0); commit_dest(e, AE_AL, rd, hrd); break;
	case 2:  ae_dp_reg_rs(e, AE_AL, AE_MOV, true, hrd, 0, hrd_in, AE_LSL, hrs); commit_dest(e, AE_AL, rd, hrd); break;
	case 3:  ae_dp_reg_rs(e, AE_AL, AE_MOV, true, hrd, 0, hrd_in, AE_LSR, hrs); commit_dest(e, AE_AL, rd, hrd); break;
	case 4:  ae_dp_reg_rs(e, AE_AL, AE_MOV, true, hrd, 0, hrd_in, AE_ASR, hrs); commit_dest(e, AE_AL, rd, hrd); break;
	case 5:  ae_dp_reg(e, AE_AL, AE_ADC, true, hrd, hrd_in, hrs, AE_LSL, 0); commit_dest(e, AE_AL, rd, hrd); break;
	case 6:  ae_dp_reg(e, AE_AL, AE_SBC, true, hrd, hrd_in, hrs, AE_LSL, 0); commit_dest(e, AE_AL, rd, hrd); break;
	case 7:  ae_dp_reg_rs(e, AE_AL, AE_MOV, true, hrd, 0, hrd_in, AE_ROR, hrs); commit_dest(e, AE_AL, rd, hrd); break;
	case 8:  ae_dp_reg(e, AE_AL, AE_TST, true, 0, hrd_in, hrs, AE_LSL, 0); break;
	case 9:  ae_dp_imm(e, AE_AL, AE_RSB, true, hrd, hrs, 0); commit_dest(e, AE_AL, rd, hrd); break;
	case 10: ae_dp_reg(e, AE_AL, AE_CMP, true, 0, hrd_in, hrs, AE_LSL, 0); break;
	case 11: ae_dp_reg(e, AE_AL, AE_CMN, true, 0, hrd_in, hrs, AE_LSL, 0); break;
	case 12: ae_dp_reg(e, AE_AL, AE_ORR, true, hrd, hrd_in, hrs, AE_LSL, 0); commit_dest(e, AE_AL, rd, hrd); break;
	case 13: ae_mul(e, AE_AL, true, hrd, hrd_in, hrs); commit_dest(e, AE_AL, rd, hrd); break;
	case 14: ae_dp_reg(e, AE_AL, AE_BIC, true, hrd, hrd_in, hrs, AE_LSL, 0); commit_dest(e, AE_AL, rd, hrd); break;
	default: ae_dp_reg(e, AE_AL, AE_MVN, true, hrd, 0, hrs, AE_LSL, 0); commit_dest(e, AE_AL, rd, hrd); break;
	}
}

static void emit_thumb_hireg(comp_t *c, uint32_t pc, uint16_t op, uint32_t cyc_so_far)
{
	nds_emit *e = &c->e;
	unsigned hrd_g = (op & 7u) | ((op >> 4) & 8u);
	unsigned hrs_g = (op >> 3) & 15u;
	unsigned sub = (op >> 8) & 3u;
	if (sub == 3) {
		unsigned hrs = load_greg(e, AE_AL, hrs_g, 0, pc + 4u);
		ae_mov(e, AE_AL, 0, hrs);
		if (op & 0x80u) {
			ae_mov_imm(e, AE_AL, 1, (pc + 2u) | 1u);
			store_greg(e, AE_AL, 14, 1);
		}
		emit_interwork_r0(e);
		emit_indirect_exit(c, cyc_so_far + 2u);
		return;
	}
	unsigned hrs = load_greg(e, AE_AL, hrs_g, 2, pc + 4u);
	if (sub == 0) {
		if (hrd_g == 15) {
			ae_mov_imm(e, AE_AL, 1, pc + 4u);
			ae_dp_reg(e, AE_AL, AE_ADD, false, 0, 1, hrs, AE_LSL, 0);
			ae_bic_imm(e, AE_AL, 0, 0, 1u);
			emit_indirect_exit(c, cyc_so_far + 2u);
		} else {
			unsigned hrd_in = load_greg(e, AE_AL, hrd_g, 1, 0);
			unsigned hrd = dest_hreg(hrd_g, 0);
			ae_dp_reg(e, AE_AL, AE_ADD, false, hrd, hrd_in, hrs, AE_LSL, 0);
			commit_dest(e, AE_AL, hrd_g, hrd);
		}
	} else if (sub == 1) {
		unsigned hrd_in = load_greg(e, AE_AL, hrd_g, 1, pc + 4u);
		ae_dp_reg(e, AE_AL, AE_CMP, true, 0, hrd_in, hrs, AE_LSL, 0);
	} else if (hrd_g == 15) {
		ae_bic_imm(e, AE_AL, 0, hrs, 1u);
		emit_indirect_exit(c, cyc_so_far + 2u);
	} else {
		store_greg(e, AE_AL, hrd_g, hrs);
	}
}

static void emit_thumb_reg_mem(comp_t *c, uint32_t pc, uint16_t op, unsigned rd, unsigned rs,
                               bool flags_live, uint32_t cyc_so_far)
{
	nds_emit *e = &c->e;
	unsigned hrb = load_greg(e, AE_AL, rs, 0, 0);
	unsigned hro = load_greg(e, AE_AL, (op >> 6) & 7u, 2, 0);
	ae_dp_reg(e, AE_AL, AE_ADD, false, 0, hrb, hro, AE_LSL, 0);
	unsigned sub = (op >> 10) & 3u;
	if (!(op & 0x0200u)) {
		if (sub < 2) {
			unsigned hv = load_greg(e, AE_AL, rd, 1, 0);
			ae_mov(e, AE_AL, 1, hv);
			emit_store_inline(c, sub == 0 ? 4u : 1u,
			                  sub == 0 ? c->jc->stubs.write32 : c->jc->stubs.write8,
			                  sub == 0 ? c->jc->stubs.tcm_write32 : c->jc->stubs.tcm_write8,
			                  pc + 2u, cyc_so_far, flags_live, false);
		} else {
			emit_load_inline(c, sub == 2 ? 0u : 3u,
			                 sub == 2 ? c->jc->stubs.read32 : c->jc->stubs.read8,
			                 sub == 2 ? c->jc->stubs.tcm_read32 : c->jc->stubs.tcm_read8, flags_live, false);
			store_greg(e, AE_AL, rd, 0);
		}
	} else if (sub == 0) {
		unsigned hv = load_greg(e, AE_AL, rd, 1, 0);
		ae_mov(e, AE_AL, 1, hv);
		emit_store_inline(c, 2u, c->jc->stubs.write16, c->jc->stubs.tcm_write16, pc + 2u, cyc_so_far, flags_live, false);
	} else {
		unsigned kind = (sub == 1) ? 4u : (sub == 2 ? 1u : 2u);
		void *stub = (sub == 1) ? c->jc->stubs.read8s : (sub == 2 ? c->jc->stubs.read16 : c->jc->stubs.read16s);
		void *ts   = (sub == 1) ? c->jc->stubs.tcm_read8s : (sub == 2 ? c->jc->stubs.tcm_read16 : c->jc->stubs.tcm_read16s);
		emit_load_inline(c, kind, stub, ts, flags_live, false);
		store_greg(e, AE_AL, rd, 0);
	}
}

static void emit_thumb_branch_bl(comp_t *c, uint32_t pc, uint16_t op, bool was_bl_prefix,
                                 uint32_t bl_lr, uint32_t cyc_so_far)
{
	nds_emit *e = &c->e;
	unsigned sub = (op >> 11) & 3u;
	if (sub == 0) {
		int32_t off = (int32_t)((int32_t)(op << 21) >> 20);
		uint32_t target = (pc + 4u + (uint32_t)off) & ~1u;
		emit_direct_exit(c, target, true, cyc_so_far + 2u);
	} else if (sub == 2) {
		int32_t off = (int32_t)((int32_t)(op << 21) >> 21) * 4096;
		uint32_t lr = pc + 4u + (uint32_t)off;
		ae_mov_imm(e, AE_AL, 0, lr);
		store_greg(e, AE_AL, 14, 0);
		c->bl_prefix_valid = true;
		c->bl_prefix_lr = lr;
	} else {
		bool is_blx = (sub == 1);
		uint32_t lo = (uint32_t)(op & 0x7FFu) << 1;
		uint32_t mask = is_blx ? 3u : 1u;
		if (was_bl_prefix) {
			uint32_t target = (bl_lr + lo) & ~mask;
			ae_mov_imm(e, AE_AL, 0, (pc + 2u) | 1u);
			store_greg(e, AE_AL, 14, 0);
			if (is_blx) emit_set_thumb_bit(e, false);
			emit_direct_exit(c, target, !is_blx, cyc_so_far + 2u);
		} else {
			ae_ldr_imm(e, AE_AL, 0, JIT_REG_CPU, (int32_t)JIT_OFF_R(14));
			ae_add_imm(e, AE_AL, false, 0, 0, lo);
			ae_bic_imm(e, AE_AL, 0, 0, mask);
			ae_mov_imm(e, AE_AL, 1, (pc + 2u) | 1u);
			store_greg(e, AE_AL, 14, 1);
			if (is_blx) emit_set_thumb_bit(e, false);
			emit_indirect_exit(c, cyc_so_far + 2u);
		}
	}
}

/* ---- Emit a single Thumb instruction --------------------------------------- */
static void emit_thumb_insn(comp_t *c, uint32_t pc, uint16_t op, bool flags_live, uint32_t cyc_so_far)
{
	nds_emit *e = &c->e;
	unsigned rd = op & 7u, rs = (op >> 3) & 7u;
	bool was_bl_prefix = c->bl_prefix_valid;
	uint32_t bl_lr = c->bl_prefix_lr;
	c->bl_prefix_valid = false;

	switch (op >> 13) {
	case 0:
		if (((op >> 11) & 3u) == 3u) {
			unsigned opc = (op & 0x0200u) ? AE_SUB : AE_ADD;
			unsigned hrs = load_greg(e, AE_AL, rs, 1, 0);
			unsigned hrd = dest_hreg(rd, 0);
			if (op & 0x0400u) {
				ae_dp_imm(e, AE_AL, opc, true, hrd, hrs, (op >> 6) & 7u);
			} else {
				unsigned hrn = load_greg(e, AE_AL, (op >> 6) & 7u, 2, 0);
				ae_dp_reg(e, AE_AL, opc, true, hrd, hrs, hrn, AE_LSL, 0);
			}
			commit_dest(e, AE_AL, rd, hrd);
		} else {
			unsigned hrs = load_greg(e, AE_AL, rs, 1, 0);
			unsigned hrd = dest_hreg(rd, 0);
			ae_dp_reg(e, AE_AL, AE_MOV, true, hrd, 0, hrs, (op >> 11) & 3u, (op >> 6) & 31u);
			commit_dest(e, AE_AL, rd, hrd);
		}
		return;
	case 1: {
		unsigned r = (op >> 8) & 7u, sub = (op >> 11) & 3u;
		uint32_t imm8 = op & 0xFFu;
		if (sub == 0) {
			unsigned hrd = dest_hreg(r, 0);
			ae_dp_imm(e, AE_AL, AE_MOV, true, hrd, 0, imm8);
			commit_dest(e, AE_AL, r, hrd);
		} else if (sub == 1) {
			unsigned hr = load_greg(e, AE_AL, r, 1, 0);
			ae_dp_imm(e, AE_AL, AE_CMP, true, 0, hr, imm8);
		} else {
			unsigned hr = load_greg(e, AE_AL, r, 1, 0);
			unsigned hrd = dest_hreg(r, 0);
			ae_dp_imm(e, AE_AL, sub == 2 ? AE_ADD : AE_SUB, true, hrd, hr, imm8);
			commit_dest(e, AE_AL, r, hrd);
		}
		return;
	}
	case 2:
		if ((op & 0x1000u) == 0) {
			if ((op & 0x0C00u) == 0) { emit_thumb_alu(c, rd, rs, op); return; }
			if ((op & 0x0C00u) == 0x0400u) { emit_thumb_hireg(c, pc, op, cyc_so_far); return; }
			uint32_t addr = ((pc + 4u) & ~3u) + (uint32_t)(op & 0xFFu) * 4u;
			uint32_t lit_val = 0;
			unsigned reg_t = (op >> 8) & 7u;
			if (try_fold_literal_u32(c, addr, &lit_val)) {
				unsigned hrd = dest_hreg(reg_t, 0);
				ae_mov_imm(e, AE_AL, hrd, lit_val);
				commit_dest(e, AE_AL, reg_t, hrd);
				return;
			}
			ae_mov_imm(e, AE_AL, 0, addr);
			emit_load_inline(c, 0u, c->jc->stubs.read32, c->jc->stubs.tcm_read32, flags_live, false);
			store_greg(e, AE_AL, reg_t, 0);
			return;
		}
		emit_thumb_reg_mem(c, pc, op, rd, rs, flags_live, cyc_so_far);
		return;
	case 3: {
		bool byte = (op >> 12) & 1u, load = (op >> 11) & 1u;
		uint32_t off = byte ? ((op >> 6) & 31u) : (((op >> 6) & 31u) * 4u);
		unsigned hrb = load_greg(e, AE_AL, rs, 0, 0);
		ae_add_imm(e, AE_AL, false, 0, hrb, off);
		if (load) {
			emit_load_inline(c, byte ? 3u : 0u, byte ? c->jc->stubs.read8 : c->jc->stubs.read32,
			                 byte ? c->jc->stubs.tcm_read8 : c->jc->stubs.tcm_read32, flags_live, false);
			store_greg(e, AE_AL, rd, 0);
		} else {
			unsigned hv = load_greg(e, AE_AL, rd, 1, 0);
			ae_mov(e, AE_AL, 1, hv);
			emit_store_inline(c, byte ? 1u : 4u, byte ? c->jc->stubs.write8 : c->jc->stubs.write32,
			                  byte ? c->jc->stubs.tcm_write8 : c->jc->stubs.tcm_write32, pc + 2u, cyc_so_far,
			                  flags_live, false);
		}
		return;
	}
	case 4: {
		bool load = (op >> 11) & 1u, is_sp = (op & 0x1000u) != 0;
		unsigned reg_t = is_sp ? ((op >> 8) & 7u) : rd;
		if (!is_sp) {
			unsigned hrb = load_greg(e, AE_AL, rs, 0, 0);
			ae_add_imm(e, AE_AL, false, 0, hrb, ((op >> 6) & 31u) * 2u);
		} else {
			ae_ldr_imm(e, AE_AL, 0, JIT_REG_CPU, (int32_t)JIT_OFF_R(13));
			ae_add_imm(e, AE_AL, false, 0, 0, (op & 0xFFu) * 4u);
		}
		if (load) {
			emit_load_inline(c, is_sp ? 0u : 1u, is_sp ? c->jc->stubs.read32 : c->jc->stubs.read16,
			                 is_sp ? c->jc->stubs.tcm_read32 : c->jc->stubs.tcm_read16, flags_live, is_sp);
			store_greg(e, AE_AL, reg_t, 0);
		} else {
			unsigned hv = load_greg(e, AE_AL, reg_t, 1, 0);
			ae_mov(e, AE_AL, 1, hv);
			emit_store_inline(c, is_sp ? 4u : 2u, is_sp ? c->jc->stubs.write32 : c->jc->stubs.write16,
			                  is_sp ? c->jc->stubs.tcm_write32 : c->jc->stubs.tcm_write16, pc + 2u, cyc_so_far,
			                  flags_live, is_sp);
		}
		return;
	}
	case 5:
		if (!(op & 0x1000u)) {
			unsigned r = (op >> 8) & 7u;
			uint32_t off = (op & 0xFFu) * 4u;
			unsigned hrd = dest_hreg(r, 0);
			if (op & 0x0800u) {
				ae_ldr_imm(e, AE_AL, 1, JIT_REG_CPU, (int32_t)JIT_OFF_R(13));
				ae_add_imm(e, AE_AL, false, hrd, 1, off);
			} else {
				ae_mov_imm(e, AE_AL, hrd, ((pc + 4u) & ~3u) + off);
			}
			commit_dest(e, AE_AL, r, hrd);
		} else if ((op & 0x0F00u) == 0) {
			uint32_t off = (op & 0x7Fu) * 4u;
			ae_ldr_imm(e, AE_AL, 0, JIT_REG_CPU, (int32_t)JIT_OFF_R(13));
			if (op & 0x80u) ae_sub_imm(e, AE_AL, false, 0, 0, off);
			else ae_add_imm(e, AE_AL, false, 0, 0, off);
			ae_str_imm(e, AE_AL, 0, JIT_REG_CPU, (int32_t)JIT_OFF_R(13));
		} else {
			bool load = (op & 0x0800u) != 0;
			uint32_t list = (op & 0xFFu) | ((op & 0x100u) ? (load ? 0x8000u : 0x4000u) : 0u);
			if (list != 0)
				emit_block_xfer(c, AE_AL, pc, 13, list, !load, load, true, load, flags_live, cyc_so_far);
		}
		return;
	case 6:
		if (!(op & 0x1000u)) {
			emit_block_xfer(c, AE_AL, pc, (op >> 8) & 7u, op & 0xFFu, false, true, true,
			                (op & 0x0800u) != 0, flags_live, cyc_so_far);
		} else {
			uint32_t target = (pc + 4u + (uint32_t)((int32_t)(int8_t)(op & 0xFFu) * 2)) & ~1u;
			emit_add_insns(c, c->cur_insn_num);
			uint32_t *b_taken = ae_b_placeholder(e, (op >> 8) & 15u);
			emit_direct_exit_ex(c, pc + 2u, true, cyc_so_far, false);
			ae_patch_emit(e, b_taken, ae_here(e));
			emit_direct_exit_ex(c, target, true, cyc_so_far + 2u, false);
		}
		return;
	default:
		emit_thumb_branch_bl(c, pc, op, was_bl_prefix, bl_lr, cyc_so_far);
		return;
	}
}

/* ---- Emit Pass 3 + Pass 4 for a single block ------------------------------- */
static void emit_block_pass(comp_t *comp, uint32_t pc, uint32_t step, const uint32_t *ops,
                            const uint32_t *extra_cyc, const bool *has_extra, const bool *flags_live,
                            unsigned count, bool terminated)
{
	nds_jit *jit = comp->jit;
	uint32_t cyc_so_far = 0;
	comp->flushed_cyc = 0;
	for (unsigned i = 0; i < count; i++) {
		uint32_t cur_pc = pc + i * step;
		comp->cur_insn_num = i + 1u;
		if (has_extra[i] && cyc_so_far > comp->flushed_cyc) {
			ae_sub_imm(&comp->e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, cyc_so_far - comp->flushed_cyc);
			comp->flushed_cyc = cyc_so_far;
		}
		cyc_so_far += 1u + extra_cyc[i];
		if (comp->thumb) emit_thumb_insn(comp, cur_pc, (uint16_t)ops[i], flags_live[i], cyc_so_far);
		else emit_arm_insn(comp, cur_pc, ops[i], flags_live[i], cyc_so_far);
	}
	if (!terminated) {
		comp->cur_insn_num = count;
		emit_direct_exit(comp, pc + count * step, comp->thumb, cyc_so_far);
	}
	for (unsigned k = 0; k < comp->num_early; k++) {
		early_exit_t *ee = &comp->early[k];
		ae_patch_emit(&comp->e, ee->branch_site, ae_here(&comp->e));
		if (ee->flags_on_stack) {
			ae_ldr_imm(&comp->e, AE_AL, 3, 13, 0);
			ae_msr_f_reg(&comp->e, AE_AL, 3);
		} else {
			ae_msr_f_reg(&comp->e, AE_AL, 12);
		}
		emit_add_insns(comp, ee->insns_so_far);
		if (jit->lockstep) {
			ae_mov_imm(&comp->e, AE_AL, 2, ee->insns_so_far);
			ae_str_imm(&comp->e, AE_AL, 2, JIT_REG_RT, (int32_t)offsetof(nds_jit_rt, last_insns));
		}
		if (ee->cycles_so_far)
			ae_sub_imm(&comp->e, AE_AL, false, JIT_REG_CYC, JIT_REG_CYC, ee->cycles_so_far);
		ae_mov_imm(&comp->e, AE_AL, 0, ee->next_pc);
		ae_mov_imm(&comp->e, AE_AL, 1, 0);
		ae_b(&comp->e, AE_AL, jit->exit_tramp);
	}
}

/* ---- Top-level block compiler ---------------------------------------------- */
static void reset_comp_buf(comp_t *comp, nds_jit_cpu *jc)
{
	comp->block_entry = jc->cursor;
	comp->e.buf = (uint32_t *)jc->cursor;
	comp->e.cur = (uint32_t *)jc->cursor;
	comp->e.end = (uint32_t *)jc->end;
	comp->e.overflow = false;
	comp->num_early = 0;
	comp->bl_prefix_valid = false;
}

void *nds_jit_compile_block(nds_jit *jit, bb_nds *nds, unsigned cpu_idx, uint32_t pc, bool thumb,
                            uint32_t *out_insns, uint16_t *out_max_cyc, bool *out_clobbers_nzcv)
{
	nds_jit_cpu *jc = &jit->cpu[cpu_idx];
	bb_arm *cpu = (cpu_idx == 0) ? &nds->arm9 : &nds->arm7;
	bool is_v5 = (cpu_idx == 0);
	uint32_t step = thumb ? 2u : 4u;
	uint32_t ops[NDS_JIT_MAX_INSNS], extra_cyc[NDS_JIT_MAX_INSNS];
	bool     has_extra[NDS_JIT_MAX_INSNS], flags_live[NDS_JIT_MAX_INSNS];
	unsigned count = 0;
	uint32_t worst_total = 0, first_worst = 0;
	bool     terminated = false, first_terminated = false;

	unsigned start_reg = nds_jit_pc_region(nds, cpu_idx, pc, step);
	if (start_reg == 0u) {
		if (out_insns) *out_insns = 0;
		if (out_max_cyc) *out_max_cyc = 0;
		if (out_clobbers_nzcv) *out_clobbers_nzcv = false;
		return NDS_JIT_FALLBACK_PTR;
	}

	/* Pass 1: Fetch and classify guest instructions inside one tracked/immutable region. */
	while (count < NDS_JIT_MAX_INSNS) {
		uint32_t cur_pc = pc + count * step;
		unsigned reg = nds_jit_pc_region(nds, cpu_idx, cur_pc, step);
		if (reg == 0u || reg != start_reg) break;
		uint32_t op = thumb ? (uint32_t)cpu->bus.fetch16(cpu->bus.ctx, cur_pc)
		                    : cpu->bus.fetch32(cpu->bus.ctx, cur_pc);
		uint32_t ec = 0;
		insn_kind_t kind = thumb ? classify_thumb(is_v5, (uint16_t)op, &ec)
		                         : classify_arm(is_v5, op, &ec);
		if (kind == INSN_FALLBACK) break;

		bool uncond = thumb || ((op >> 28) == AE_AL) || ((op >> 28) == 0xFu);
		uint32_t add_worst = 1u + ec + ((kind == INSN_END_BLOCK) ? 2u : 0u);
		if (count > 0 && worst_total + add_worst > NDS_JIT_LINK_GUARD) break;

		ops[count] = op;
		extra_cyc[count] = uncond ? ec : 0u;
		has_extra[count] = (ec > 0u);
		worst_total += add_worst;
		if (count == 0) { first_terminated = (kind == INSN_END_BLOCK); first_worst = add_worst; }
		count++;
		if (kind == INSN_END_BLOCK) { terminated = true; break; }
	}

	if (out_insns) *out_insns = count;
	if (out_max_cyc) *out_max_cyc = (uint16_t)worst_total;
	if (count == 0) {
		if (out_clobbers_nzcv) *out_clobbers_nzcv = false;
		return NDS_JIT_FALLBACK_PTR;
	}
	/* True iff the first <= 3 pure 1-cycle non-memory, non-exiting instructions never read flags
	 * and are followed immediately by an instruction that unconditionally overwrites all 4 NZCV flags. */
	bool op0_clobbers = false;
	for (unsigned k = 0; k < count && k < 4u; k++) {
		bool writes = thumb ? thumb_writes_all_nzcv((uint16_t)ops[k]) : arm_writes_all_nzcv_uncond(ops[k]);
		bool reads  = thumb ? thumb_reads_or_exits_flags((uint16_t)ops[k]) : arm_reads_or_exits_flags(ops[k]);
		if (writes && !reads) { op0_clobbers = true; break; }
		if (reads || has_extra[k] || (terminated && k + 1u == count)) break;
	}
	if (out_clobbers_nzcv) *out_clobbers_nzcv = op0_clobbers;

	/* Pass 2: Backward NZCV flag-liveness scan (stores & reads force live=true). */
	bool live = true;
	for (int i = (int)count - 1; i >= 0; i--) {
		flags_live[i] = live;
		if (thumb) {
			uint16_t op = (uint16_t)ops[i];
			if (thumb_reads_or_exits_flags(op)) live = true;
			else if (thumb_writes_all_nzcv(op)) live = false;
		} else {
			uint32_t op = ops[i];
			if (arm_reads_or_exits_flags(op)) live = true;
			else if (arm_writes_all_nzcv_uncond(op)) live = false;
		}
	}

	if ((size_t)(jc->end - jc->cursor) < NDS_JIT_BLOCK_GUARD)
		nds_jit_flush_cpu(jit, nds, cpu_idx);

	comp_t comp = {
		.jit = jit, .jc = jc, .nds = nds, .cpu_idx = cpu_idx, .is_v5 = is_v5,
		.thumb = thumb, .start_pc = pc, .worst_cycles = (uint16_t)worst_total,
		.op0_clobbers_nzcv = op0_clobbers,
	};
	reset_comp_buf(&comp, jc);
	emit_block_pass(&comp, pc, step, ops, extra_cyc, has_extra, flags_live, count, terminated);
	if (comp.e.overflow) {
		nds_jit_flush_cpu(jit, nds, cpu_idx);
		reset_comp_buf(&comp, jc);
		emit_block_pass(&comp, pc, step, ops, extra_cyc, has_extra, flags_live, count, terminated);
		if (comp.e.overflow && count > 1u) {
			count = 1u; flags_live[0] = true; terminated = first_terminated;
			comp.worst_cycles = (uint16_t)first_worst;
			if (out_insns) *out_insns = count;
			if (out_max_cyc) *out_max_cyc = (uint16_t)first_worst;
			reset_comp_buf(&comp, jc);
			emit_block_pass(&comp, pc, step, ops, extra_cyc, has_extra, flags_live, count, terminated);
		}
		if (comp.e.overflow) { assert(nds_jit_check_guards(jit)); return NDS_JIT_FALLBACK_PTR; }
	}

	nds_jit_tag_range(jit, nds, cpu_idx, pc, count * step);

	jc->cursor = (uint8_t *)comp.e.cur;
	jc->blocks_compiled++;
	/* Flush D-cache/I-cache immediately before publishing block_entry so even if the caller
	 * defers execution (e.g. slice tail rem < max_cyc), cached entries are always I-cache coherent! */
	nds_jit_clear_cache(comp.block_entry, jc->cursor);
	jc->cache_syncs++;
	jc->cache_dirty = false;
	assert(nds_jit_check_guards(jit));
	return comp.block_entry;
}
