/* ARM interpreter: state, modes, exceptions and the instruction loop. GPL-2.0-or-later. */
#include <string.h>
#include "arm_internal.h"

unsigned arm_bank(unsigned mode)
{
	switch (mode) {
	case BB_MODE_USR: case BB_MODE_SYS: return 0;
	case BB_MODE_FIQ: return 1;
	case BB_MODE_IRQ: return 2;
	case BB_MODE_SVC: return 3;
	case BB_MODE_ABT: return 4;
	case BB_MODE_UND: return 5;
	default: return 0xFF;
	}
}

/* Swap the banked registers for a mode change. R8-R12 differ only in FIQ; R13 and R14 in every exception mode. */
void arm_set_mode(bb_arm *c, unsigned mode)
{
	unsigned old = arm_bank(c->cpsr & BB_PSR_MODE), next = arm_bank(mode);
	if (next == 0xFF || old == 0xFF) {   /* an invalid mode in the CPSR is kept as it is; nothing is banked for it */
		c->cpsr = (c->cpsr & ~BB_PSR_MODE) | (mode & BB_PSR_MODE);
		return;
	}
	if (old != next) {
		if (old == 1) {
			memcpy(c->fiq_r8_12, &c->r[8], sizeof(c->fiq_r8_12));
			memcpy(&c->r[8], c->usr_r8_12, sizeof(c->usr_r8_12));
		} else if (next == 1) {
			memcpy(c->usr_r8_12, &c->r[8], sizeof(c->usr_r8_12));
			memcpy(&c->r[8], c->fiq_r8_12, sizeof(c->fiq_r8_12));
		}
		c->bank_r13_14[old][0] = c->r[13];
		c->bank_r13_14[old][1] = c->r[14];
		c->r[13] = c->bank_r13_14[next][0];
		c->r[14] = c->bank_r13_14[next][1];
	}
	c->cpsr = (c->cpsr & ~BB_PSR_MODE) | mode;
}

uint32_t bb_arm_user_reg(const bb_arm *c, unsigned i)
{
	unsigned bank = arm_bank(c->cpsr & BB_PSR_MODE);
	if (i < 8 || i == 15) return c->r[i];
	if (i <= 12) return bank == 1 ? c->usr_r8_12[i - 8] : c->r[i];
	return bank == 0 ? c->r[i] : c->bank_r13_14[0][i - 13];
}

void bb_arm_set_cpsr(bb_arm *c, uint32_t value)
{
	arm_set_mode(c, value & BB_PSR_MODE);
	c->cpsr = (value & ~BB_PSR_MODE) | (c->cpsr & BB_PSR_MODE);
}

static uint32_t *spsr_slot(bb_arm *c)
{
	unsigned bank = arm_bank(c->cpsr & BB_PSR_MODE);
	return bank == 0 || bank == 0xFF ? NULL : &c->spsr[bank];
}

uint32_t arm_mrs(const bb_arm *c, bool spsr)
{
	if (!spsr) return c->cpsr;
	unsigned bank = arm_bank(c->cpsr & BB_PSR_MODE);
	return bank == 0 || bank == 0xFF ? c->cpsr : c->spsr[bank];   /* no SPSR in user and system mode: the CPSR is read */
}

/* MSR: field_mask bit 3 = flags byte, 2 = status, 1 = extension, 0 = control. User mode may write only the flags. */
void arm_msr(bb_arm *c, bool spsr, unsigned field_mask, uint32_t value)
{
	uint32_t mask = 0;
	if (field_mask & 8) mask |= 0xFF000000u;
	if (field_mask & 4) mask |= 0x00FF0000u;
	if (field_mask & 2) mask |= 0x0000FF00u;
	if (field_mask & 1) mask |= 0x000000FFu;
	if (spsr) {
		uint32_t *slot = spsr_slot(c);
		if (slot) {
			mask &= IS_V5(c) ? 0xF80000FFu : 0xF00000FFu;
			*slot = (*slot & ~mask) | (value & mask);
		}
		return;
	}
	bool privileged = (c->cpsr & BB_PSR_MODE) != BB_MODE_USR;
	mask &= privileged ? (IS_V5(c) ? 0xF80000DFu : 0xF00000DFu) : (IS_V5(c) ? 0xF8000000u : 0xF0000000u);
	uint32_t prev = c->cpsr;
	uint32_t next = (c->cpsr & ~mask) | (value & mask);
	if (mask & BB_PSR_MODE) arm_set_mode(c, next & BB_PSR_MODE);
	c->cpsr = (next & ~BB_PSR_MODE) | (c->cpsr & BB_PSR_MODE);
	if ((prev & BB_PSR_I) && !(c->cpsr & BB_PSR_I))
		c->yield_req = true;
}

void arm_restore_cpsr_from_spsr(bb_arm *c)
{
	uint32_t *slot = spsr_slot(c);
	bb_arm_set_cpsr(c, slot ? *slot : c->cpsr);
}

void bb_arm_exception(bb_arm *c, unsigned mode, unsigned vector, uint32_t return_address)
{
	uint32_t old = c->cpsr;
	arm_set_mode(c, mode);
	unsigned bank = arm_bank(mode);
	if (bank && bank != 0xFF) c->spsr[bank] = old;
	c->r[14] = return_address;
	c->cpsr &= ~BB_PSR_T;
	c->cpsr |= BB_PSR_I;
	if (mode == BB_MODE_FIQ || vector == BB_VEC_RESET) c->cpsr |= BB_PSR_F;
	arm_jump(c, c->vector_base + vector, false);
}

void arm_undefined(bb_arm *c, uint32_t at, bool thumb)
{
	bb_arm_exception(c, BB_MODE_UND, BB_VEC_UND, at + (thumb ? 2 : 4));
}
void arm_swi(bb_arm *c, uint32_t at, bool thumb, uint32_t comment)
{
	if (c->bus.swi && c->bus.swi(c->bus.ctx, c, comment)) return;
	bb_arm_exception(c, BB_MODE_SVC, BB_VEC_SWI, at + (thumb ? 2 : 4));
}
void arm_prefetch_abort(bb_arm *c, uint32_t at, bool thumb)
{
	(void)thumb;
	bb_arm_exception(c, BB_MODE_ABT, BB_VEC_PABT, at + 4);
}

void bb_arm_init(bb_arm *c, bb_arm_arch arch, const bb_arm_bus *bus)
{
	memset(c, 0, sizeof(*c));
	c->arch = arch;
	c->bus = *bus;
	bb_arm_reset(c);
}

void bb_arm_reset(bb_arm *c)
{
	memset(c->r, 0, sizeof(c->r));
	memset(c->spsr, 0, sizeof(c->spsr));
	memset(c->usr_r8_12, 0, sizeof(c->usr_r8_12));
	memset(c->fiq_r8_12, 0, sizeof(c->fiq_r8_12));
	memset(c->bank_r13_14, 0, sizeof(c->bank_r13_14));
	c->cpsr = BB_MODE_SVC | BB_PSR_I | BB_PSR_F;
	c->halted = false;
	c->branched = false;
	c->yield_req = false;
	c->r[15] = c->vector_base + BB_VEC_RESET;
}

void bb_arm_set_pc(bb_arm *c, uint32_t address)
{
	c->r[15] = (c->cpsr & BB_PSR_T) ? address & ~1u : address & ~3u;
}

/* Condition codes by the NZCV nibble: bit n of cond_pass[cond] says whether flags value n passes. */
static const uint16_t cond_pass[16] = {
	0xF0F0,   /* EQ: Z */          0x0F0F,   /* NE */
	0xCCCC,   /* CS: C */          0x3333,   /* CC */
	0xFF00,   /* MI: N */          0x00FF,   /* PL */
	0xAAAA,   /* VS: V */          0x5555,   /* VC */
	0x0C0C,   /* HI: C and !Z */   0xF3F3,   /* LS */
	0xAA55,   /* GE: N == V */     0x55AA,   /* LT */
	0x0A05,   /* GT: !Z and N==V */0xF5FA,   /* LE */
	0xFFFF,   /* AL */             0x0000    /* NV (ARMv4T); ARMv5 decodes the space itself */
};
/* flag nibble layout: bit 3 N, bit 2 Z, bit 1 C, bit 0 V */

unsigned bb_arm_step(bb_arm *c)
{
	uint64_t before = c->cycles;
	bool thumb = (c->cpsr & BB_PSR_T) != 0;
	if (c->fiq_line && !(c->cpsr & BB_PSR_F)) {
		c->halted = false;
		bb_arm_exception(c, BB_MODE_FIQ, BB_VEC_FIQ, c->r[15] + 4);
		c->cycles += 3;
		return (unsigned)(c->cycles - before);
	}
	if (c->irq_line && !(c->cpsr & BB_PSR_I)) {
		c->halted = false;
		bb_arm_exception(c, BB_MODE_IRQ, BB_VEC_IRQ, c->r[15] + 4);
		c->cycles += 3;
		return (unsigned)(c->cycles - before);
	}
	if (c->halted && (c->irq_line || c->fiq_line)) c->halted = false;   /* a masked interrupt still wakes the core */
	if (c->halted) return 0;
	uint32_t pc = c->r[15];
	c->branched = false;
	c->cycles++;
	if (thumb) {
		uint32_t op = c->bus.fetch16(c->bus.ctx, pc);
		c->r[15] = pc + 4;
		thumb_exec(c, pc, op);
		if (!c->branched) c->r[15] = pc + 2;
	} else {
		uint32_t op = c->bus.fetch32(c->bus.ctx, pc);
		c->r[15] = pc + 8;
		unsigned pass = cond_pass[op >> 28] >> (c->cpsr >> 28) & 1;
		/* Condition 0xF: "never" on ARMv4T; on ARMv5 it is the unconditional instruction space (BLX, PLD). */
		if (pass || ((op >> 28) == 0xF && IS_V5(c))) arm_exec(c, pc, op);
		if (!c->branched) c->r[15] = pc + 4;
	}
	if (c->branched) c->cycles += 2;
	c->instructions++;
	return (unsigned)(c->cycles - before);
}

uint64_t bb_arm_run(bb_arm *c, uint64_t cycles)
{
	uint64_t start = c->cycles;
	c->yield_req = false;
	while (c->cycles - start < cycles) {
		if (!bb_arm_step(c) && c->halted) break;
		if (c->yield_req) break;
	}
	return c->cycles - start;
}
