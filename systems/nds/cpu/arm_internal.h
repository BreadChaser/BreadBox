/* Shared helpers of the ARM interpreter files. GPL-2.0-or-later. Not for use outside systems/nds/cpu/. */
#ifndef BB_NDS_ARM_INTERNAL_H
#define BB_NDS_ARM_INTERNAL_H
#include <stddef.h>
#include "arm_cpu.h"

#define IS_V5(c) ((c)->arch == BB_ARM_V5TE)

/* ---- program counter ---------------------------------------------------- */
/* An instruction that writes the PC: the new address is aligned for the state it will run in. */
static inline void arm_jump(bb_arm *c, uint32_t target, bool thumb)
{
	c->r[15] = thumb ? target & ~1u : target & ~3u;
	c->branched = true;
}
/* Interworking branch (BX, and loads into the PC on ARMv5): bit 0 selects the state. */
static inline void arm_interwork(bb_arm *c, uint32_t target)
{
	if (target & 1) c->cpsr |= BB_PSR_T; else c->cpsr &= ~BB_PSR_T;
	arm_jump(c, target, target & 1);
}

/* ---- flags ---------------------------------------------------------------- */
static inline void set_nz(bb_arm *c, uint32_t v)
{
	c->cpsr = (c->cpsr & ~(BB_PSR_N | BB_PSR_Z)) | (v & BB_PSR_N) | (v == 0 ? BB_PSR_Z : 0);
}
static inline void set_c(bb_arm *c, bool carry) { c->cpsr = (c->cpsr & ~BB_PSR_C) | (carry ? BB_PSR_C : 0); }
static inline void set_cv(bb_arm *c, bool carry, bool overflow)
{
	c->cpsr = (c->cpsr & ~(BB_PSR_C | BB_PSR_V)) | (carry ? BB_PSR_C : 0) | (overflow ? BB_PSR_V : 0);
}
static inline bool flag_c(const bb_arm *c) { return (c->cpsr & BB_PSR_C) != 0; }

/* a + b + carry_in, with carry out and signed overflow */
static inline uint32_t add_cv(uint32_t a, uint32_t b, uint32_t carry_in, bool *carry, bool *overflow)
{
	uint64_t wide = (uint64_t)a + b + carry_in;
	uint32_t r = (uint32_t)wide;
	*carry = (wide >> 32) != 0;
	*overflow = (~(a ^ b) & (a ^ r) & 0x80000000u) != 0;
	return r;
}
/* a - b - !carry_in (ARM subtraction: carry set means no borrow) */
static inline uint32_t sub_cv(uint32_t a, uint32_t b, uint32_t carry_in, bool *carry, bool *overflow)
{
	return add_cv(a, ~b, carry_in, carry, overflow);
}

/* ---- shifts ----------------------------------------------------------------- */
static inline uint32_t ror32(uint32_t v, unsigned n) { n &= 31; return n ? (v >> n) | (v << (32 - n)) : v; }

/* Shifts by an amount held in a register (or by the immediate forms after their special cases are resolved).
 * kind: 0 LSL, 1 LSR, 2 ASR, 3 ROR. `carry` is in and out. */
static inline uint32_t shift_by(uint32_t v, unsigned kind, uint32_t amount, bool *carry)
{
	if (amount == 0) return v;
	switch (kind) {
	case 0:
		if (amount < 32) { *carry = (v >> (32 - amount)) & 1; return v << amount; }
		*carry = amount == 32 ? (v & 1) : false;
		return 0;
	case 1:
		if (amount < 32) { *carry = (v >> (amount - 1)) & 1; return v >> amount; }
		*carry = amount == 32 ? (v >> 31) & 1 : false;
		return 0;
	case 2:
		if (amount < 32) { *carry = ((int32_t)v >> (amount - 1)) & 1; return (uint32_t)((int32_t)v >> amount); }
		*carry = (v >> 31) & 1;
		return (uint32_t)((int32_t)v >> 31);
	default:
		amount &= 31;
		if (amount == 0) { *carry = (v >> 31) & 1; return v; }
		*carry = (v >> (amount - 1)) & 1;
		return ror32(v, amount);
	}
}
/* The immediate shift encodings: 0 means 32 for LSR and ASR, and RRX for ROR. */
static inline uint32_t shift_imm(uint32_t v, unsigned kind, unsigned imm, bool *carry)
{
	if (imm == 0) {
		switch (kind) {
		case 0: return v;
		case 1: *carry = (v >> 31) & 1; return 0;
		case 2: *carry = (v >> 31) & 1; return (uint32_t)((int32_t)v >> 31);
		default: { bool in = *carry; *carry = v & 1; return (in ? 0x80000000u : 0) | (v >> 1); }
		}
	}
	return shift_by(v, kind, imm, carry);
}

/* ---- saturating arithmetic (ARMv5E) ---------------------------------------- */
static inline uint32_t sat_add(uint32_t a, uint32_t b, bool *q)
{
	int64_t s = (int64_t)(int32_t)a + (int32_t)b;
	if (s > INT32_MAX) { *q = true; return 0x7FFFFFFFu; }
	if (s < INT32_MIN) { *q = true; return 0x80000000u; }
	return (uint32_t)s;
}
static inline uint32_t sat_sub(uint32_t a, uint32_t b, bool *q)
{
	int64_t s = (int64_t)(int32_t)a - (int32_t)b;
	if (s > INT32_MAX) { *q = true; return 0x7FFFFFFFu; }
	if (s < INT32_MIN) { *q = true; return 0x80000000u; }
	return (uint32_t)s;
}
static inline unsigned clz32(uint32_t v)
{
	unsigned n = 0;
	if (v == 0) return 32;
	while (!(v & 0x80000000u)) { v <<= 1; n++; }
	return n;
}

/* ---- memory access with the unaligned behaviour of the processors ---------- */
static inline uint32_t load32(bb_arm *c, uint32_t a)
{
	c->cycles++;
	return ror32(c->bus.read32(c->bus.ctx, a & ~3u), (a & 3) * 8);
}
static inline uint32_t load8(bb_arm *c, uint32_t a) { c->cycles++; return c->bus.read8(c->bus.ctx, a); }
/* LDRH: ARMv4T rotates an unaligned halfword; ARMv5 reads the aligned one (GBATEK). */
static inline uint32_t load16(bb_arm *c, uint32_t a)
{
	c->cycles++;
	uint32_t v = c->bus.read16(c->bus.ctx, a & ~1u);
	return (!IS_V5(c) && (a & 1)) ? ror32(v, 8) : v;
}
/* LDRSH: ARMv4T behaves as LDRSB at an odd address; ARMv5 reads the aligned halfword. */
static inline uint32_t load16s(bb_arm *c, uint32_t a)
{
	c->cycles++;
	if (!IS_V5(c) && (a & 1)) return (uint32_t)(int32_t)(int8_t)c->bus.read8(c->bus.ctx, a);
	return (uint32_t)(int32_t)(int16_t)c->bus.read16(c->bus.ctx, a & ~1u);
}
static inline void store32(bb_arm *c, uint32_t a, uint32_t v) { c->cycles++; c->bus.write32(c->bus.ctx, a & ~3u, v); }
static inline void store16(bb_arm *c, uint32_t a, uint32_t v) { c->cycles++; c->bus.write16(c->bus.ctx, a & ~1u, (uint16_t)v); }
static inline void store8(bb_arm *c, uint32_t a, uint32_t v) { c->cycles++; c->bus.write8(c->bus.ctx, a, (uint8_t)v); }

/* ---- shared between the files --------------------------------------------- */
void arm_set_mode(bb_arm *c, unsigned mode);                 /* banks only; leaves the other CPSR bits alone */
unsigned arm_bank(unsigned mode);                            /* 0 user/system, 1 FIQ, ... 5 UND; 0xFF for an invalid mode */
void arm_undefined(bb_arm *c, uint32_t instruction_address, bool thumb);
void arm_swi(bb_arm *c, uint32_t instruction_address, bool thumb, uint32_t comment);
void arm_prefetch_abort(bb_arm *c, uint32_t instruction_address, bool thumb);
void arm_msr(bb_arm *c, bool spsr, unsigned field_mask, uint32_t value);
uint32_t arm_mrs(const bb_arm *c, bool spsr);
void arm_restore_cpsr_from_spsr(bb_arm *c);
unsigned arm_exec(bb_arm *c, uint32_t pc, uint32_t op);      /* arm_insn.c */
unsigned thumb_exec(bb_arm *c, uint32_t pc, uint32_t op);    /* thumb_insn.c */
/* Shared load/store-multiple core (arm_insn.c, used by the Thumb forms too). rlist covers r0-r15. */
typedef struct { bool pre, up, wb, load, user_bank; } ldm_mode;
void arm_block_transfer(bb_arm *c, uint32_t pc, bool thumb, unsigned rn, uint32_t rlist, ldm_mode m);
#endif
