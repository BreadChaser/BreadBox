/* Clean-room ARMv6K machine code emitter for the Nintendo DS block recompiler.
 * GPL-2.0-or-later. Encodings written directly from the ARM Architecture Reference Manual (DDI 0100I). */
#ifndef BB_NDS_ARM_EMIT_H
#define BB_NDS_ARM_EMIT_H
#include <stdbool.h>
#include <stdint.h>
#include "nds_jit_internal.h"

/* ARM condition codes */
enum {
	AE_EQ = 0x0, AE_NE = 0x1, AE_CS = 0x2, AE_CC = 0x3,
	AE_MI = 0x4, AE_PL = 0x5, AE_VS = 0x6, AE_VC = 0x7,
	AE_HI = 0x8, AE_LS = 0x9, AE_GE = 0xA, AE_LT = 0xB,
	AE_GT = 0xC, AE_LE = 0xD, AE_AL = 0xE
};

/* ARM data-processing opcodes */
enum {
	AE_AND = 0x0, AE_EOR = 0x1, AE_SUB = 0x2, AE_RSB = 0x3,
	AE_ADD = 0x4, AE_ADC = 0x5, AE_SBC = 0x6, AE_RSC = 0x7,
	AE_TST = 0x8, AE_TEQ = 0x9, AE_CMP = 0xA, AE_CMN = 0xB,
	AE_ORR = 0xC, AE_MOV = 0xD, AE_BIC = 0xE, AE_MVN = 0xF
};

/* ARM shift types */
enum { AE_LSL = 0, AE_LSR = 1, AE_ASR = 2, AE_ROR = 3 };

static inline void ae_put(nds_emit *e, uint32_t word)
{
	if (!e->overflow && e->cur < e->end)
		*e->cur++ = word;
	else
		e->overflow = true;
}

static inline uint32_t *ae_here(const nds_emit *e) { return e->cur; }

/* Encode a 32-bit value as an ARM rotated 8-bit immediate (imm8 ROR (rot4*2)). */
static inline bool ae_encode_imm(uint32_t val, uint32_t *imm12_out)
{
	for (unsigned rot = 0; rot < 16; rot++) {
		unsigned sh = rot * 2u;
		uint32_t v = sh ? ((val << sh) | (val >> (32u - sh))) : val;
		if (v <= 0xFFu) {
			*imm12_out = (rot << 8) | v;
			return true;
		}
	}
	return false;
}

/* Data processing: immediate, immediate-shifted reg, register-shifted reg */
static inline void ae_dp_imm(nds_emit *e, unsigned cond, unsigned opc, bool s,
                             unsigned rd, unsigned rn, uint32_t imm12)
{
	ae_put(e, (cond << 28) | (1u << 25) | (opc << 21) | ((uint32_t)s << 20)
	        | (rn << 16) | (rd << 12) | (imm12 & 0xFFFu));
}

static inline void ae_dp_reg(nds_emit *e, unsigned cond, unsigned opc, bool s,
                             unsigned rd, unsigned rn, unsigned rm,
                             unsigned stype, unsigned imm5)
{
	ae_put(e, (cond << 28) | (opc << 21) | ((uint32_t)s << 20)
	        | (rn << 16) | (rd << 12) | ((imm5 & 31u) << 7) | ((stype & 3u) << 5) | (rm & 15u));
}

static inline void ae_dp_reg_rs(nds_emit *e, unsigned cond, unsigned opc, bool s,
                                unsigned rd, unsigned rn, unsigned rm,
                                unsigned stype, unsigned rs)
{
	ae_put(e, (cond << 28) | (opc << 21) | ((uint32_t)s << 20)
	        | (rn << 16) | (rd << 12) | ((rs & 15u) << 8) | ((stype & 3u) << 5) | (1u << 4) | (rm & 15u));
}

/* Convenience ALU emitters */
static inline void ae_mov(nds_emit *e, unsigned cond, unsigned rd, unsigned rm)
{
	if (rd != rm) ae_dp_reg(e, cond, AE_MOV, false, rd, 0, rm, AE_LSL, 0);
}

static inline void ae_mov_imm(nds_emit *e, unsigned cond, unsigned rd, uint32_t val)
{
	uint32_t enc;
	if (ae_encode_imm(val, &enc)) {
		ae_dp_imm(e, cond, AE_MOV, false, rd, 0, enc);
		return;
	}
	if (ae_encode_imm(~val, &enc)) {
		ae_dp_imm(e, cond, AE_MVN, false, rd, 0, enc);
		return;
	}
	/* Emit up to 4 non-zero 8-bit chunks without touching flags or needing literal pools. */
	bool first = true;
	for (unsigned shift = 24u; ; shift -= 8u) {
		uint32_t byte = (val >> shift) & 0xFFu;
		if (byte) {
			uint32_t rot = ((32u - shift) & 31u) >> 1;
			uint32_t imm12 = (rot << 8) | byte;
			if (first) {
				ae_dp_imm(e, cond, AE_MOV, false, rd, 0, imm12);
				first = false;
			} else {
				ae_dp_imm(e, cond, AE_ORR, false, rd, rd, imm12);
			}
		}
		if (shift == 0) break;
	}
	if (first)
		ae_dp_imm(e, cond, AE_MOV, false, rd, 0, 0);
}

static inline void ae_add_imm(nds_emit *e, unsigned cond, bool s, unsigned rd, unsigned rn, uint32_t val)
{
	uint32_t enc;
	if (ae_encode_imm(val, &enc)) {
		ae_dp_imm(e, cond, AE_ADD, s, rd, rn, enc);
		return;
	}
	/* Multi-chunk add for small/medium offsets without flags (only used for S=0). */
	uint32_t cur_rn = rn;
	for (unsigned shift = 24u; ; shift -= 8u) {
		uint32_t byte = (val >> shift) & 0xFFu;
		if (byte) {
			uint32_t rot = ((32u - shift) & 31u) >> 1;
			ae_dp_imm(e, cond, AE_ADD, false, rd, cur_rn, (rot << 8) | byte);
			cur_rn = rd;
		}
		if (shift == 0) break;
	}
}

static inline void ae_sub_imm(nds_emit *e, unsigned cond, bool s, unsigned rd, unsigned rn, uint32_t val)
{
	uint32_t enc;
	if (ae_encode_imm(val, &enc)) {
		ae_dp_imm(e, cond, AE_SUB, s, rd, rn, enc);
		return;
	}
	/* Only expected with values encodable in 1 chunk when s==true (cycle counts <= 255). */
	uint32_t cur_rn = rn;
	for (unsigned shift = 24u; ; shift -= 8u) {
		uint32_t byte = (val >> shift) & 0xFFu;
		if (byte) {
			uint32_t rot = ((32u - shift) & 31u) >> 1;
			ae_dp_imm(e, cond, AE_SUB, false, rd, cur_rn, (rot << 8) | byte);
			cur_rn = rd;
		}
		if (shift == 0) break;
	}
}

static inline void ae_cmp_imm(nds_emit *e, unsigned cond, unsigned rn, uint32_t val)
{
	uint32_t enc = 0;
	if (ae_encode_imm(val, &enc))
		ae_dp_imm(e, cond, AE_CMP, true, 0, rn, enc);
	else
		e->overflow = true;
}

static inline void ae_cmp_reg(nds_emit *e, unsigned cond, unsigned rn, unsigned rm)
{
	ae_dp_reg(e, cond, AE_CMP, true, 0, rn, rm, AE_LSL, 0);
}

static inline void ae_tst_imm(nds_emit *e, unsigned cond, unsigned rn, uint32_t val)
{
	uint32_t enc = 0;
	if (ae_encode_imm(val, &enc))
		ae_dp_imm(e, cond, AE_TST, true, 0, rn, enc);
	else
		e->overflow = true;
}

static inline void ae_bic_imm(nds_emit *e, unsigned cond, unsigned rd, unsigned rn, uint32_t val)
{
	uint32_t enc = 0;
	if (ae_encode_imm(val, &enc))
		ae_dp_imm(e, cond, AE_BIC, false, rd, rn, enc);
	else
		e->overflow = true;
}

static inline void ae_orr_imm(nds_emit *e, unsigned cond, unsigned rd, unsigned rn, uint32_t val)
{
	uint32_t enc = 0;
	if (ae_encode_imm(val, &enc))
		ae_dp_imm(e, cond, AE_ORR, false, rd, rn, enc);
	else
		e->overflow = true;
}

static inline void ae_and_imm(nds_emit *e, unsigned cond, unsigned rd, unsigned rn, uint32_t val)
{
	uint32_t enc = 0;
	if (ae_encode_imm(val, &enc))
		ae_dp_imm(e, cond, AE_AND, false, rd, rn, enc);
	else
		e->overflow = true;
}

/* PSR access */
static inline void ae_mrs(nds_emit *e, unsigned cond, unsigned rd)
{
	ae_put(e, (cond << 28) | 0x010F0000u | (rd << 12));
}

static inline void ae_msr_f_reg(nds_emit *e, unsigned cond, unsigned rm)
{
	ae_put(e, (cond << 28) | 0x0128F000u | (rm & 15u));
}

/* Branches */
static inline bool ae_b_in_range(const uint32_t *from, const void *target)
{
	intptr_t diff = (intptr_t)((const uint8_t *)target - ((const uint8_t *)from + 8));
	return (diff & 3) == 0 && diff >= -0x2000000 && diff <= 0x1FFFFFC;
}

static inline uint32_t ae_encode_b(unsigned cond, bool link, const uint32_t *from, const void *target)
{
	intptr_t diff = (intptr_t)((const uint8_t *)target - ((const uint8_t *)from + 8));
	int32_t off = (int32_t)(diff >> 2);
	return (cond << 28) | (5u << 25) | ((uint32_t)link << 24) | ((uint32_t)off & 0x00FFFFFFu);
}

static inline void ae_b(nds_emit *e, unsigned cond, const void *target)
{
	if (e->overflow || e->cur >= e->end || !ae_b_in_range(e->cur, target)) {
		e->overflow = true;
		return;
	}
	uint32_t *p = e->cur;
	*p = ae_encode_b(cond, false, p, target);
	e->cur = p + 1;
}

static inline void ae_bl(nds_emit *e, unsigned cond, const void *target)
{
	if (e->overflow || e->cur >= e->end || !ae_b_in_range(e->cur, target)) {
		e->overflow = true;
		return;
	}
	uint32_t *p = e->cur;
	*p = ae_encode_b(cond, true, p, target);
	e->cur = p + 1;
}

static inline uint32_t *ae_b_placeholder(nds_emit *e, unsigned cond)
{
	if (e->overflow || e->cur >= e->end) {
		e->overflow = true;
		return NULL;
	}
	uint32_t *p = e->cur;
	*e->cur++ = (cond << 28) | (5u << 25);
	return p;
}

static inline void ae_patch_emit(nds_emit *e, uint32_t *site, const void *target)
{
	if (!site || e->overflow) return;
	if (site < e->buf || site >= e->end || !ae_b_in_range(site, target)) {
		e->overflow = true;
		return;
	}
	unsigned cond = *site >> 28;
	bool link = ((*site >> 24) & 1u) != 0;
	*site = ae_encode_b(cond, link, site, target);
}

static inline void ae_patch_b(uint32_t *site, const void *target)
{
	if (!site || !ae_b_in_range(site, target)) return;
	unsigned cond = *site >> 28;
	bool link = ((*site >> 24) & 1u) != 0;
	*site = ae_encode_b(cond, link, site, target);
}

static inline void ae_bx(nds_emit *e, unsigned cond, unsigned rm)
{
	ae_put(e, (cond << 28) | 0x012FFF10u | (rm & 15u));
}

static inline void ae_blx_reg(nds_emit *e, unsigned cond, unsigned rm)
{
	ae_put(e, (cond << 28) | 0x012FFF30u | (rm & 15u));
}

/* ADR Rd, label (pc-relative add/sub #imm) */
static inline void ae_adr(nds_emit *e, unsigned cond, unsigned rd, const void *target)
{
	intptr_t diff = (intptr_t)((const uint8_t *)target - ((const uint8_t *)e->cur + 8));
	uint32_t enc;
	if (diff >= 0 && ae_encode_imm((uint32_t)diff, &enc))
		ae_dp_imm(e, cond, AE_ADD, false, rd, 15, enc);
	else if (diff < 0 && ae_encode_imm((uint32_t)(-diff), &enc))
		ae_dp_imm(e, cond, AE_SUB, false, rd, 15, enc);
	else
		ae_mov_imm(e, cond, rd, (uint32_t)(uintptr_t)target);
}

/* Single word / byte load and store (immediate offset) */
static inline void ae_ldr_imm(nds_emit *e, unsigned cond, unsigned rd, unsigned rn, int32_t off)
{
	bool up = off >= 0;
	uint32_t uoff = (uint32_t)(up ? off : -off);
	ae_put(e, (cond << 28) | (1u << 26) | (1u << 24) | ((uint32_t)up << 23) | (1u << 20)
	        | (rn << 16) | (rd << 12) | (uoff & 0xFFFu));
}

static inline void ae_ldrb_imm(nds_emit *e, unsigned cond, unsigned rd, unsigned rn, int32_t off)
{
	bool up = off >= 0;
	uint32_t uoff = (uint32_t)(up ? off : -off);
	ae_put(e, (cond << 28) | (1u << 26) | (1u << 24) | ((uint32_t)up << 23) | (1u << 22) | (1u << 20)
	        | (rn << 16) | (rd << 12) | (uoff & 0xFFFu));
}

static inline void ae_str_imm(nds_emit *e, unsigned cond, unsigned rd, unsigned rn, int32_t off)
{
	bool up = off >= 0;
	uint32_t uoff = (uint32_t)(up ? off : -off);
	ae_put(e, (cond << 28) | (1u << 26) | (1u << 24) | ((uint32_t)up << 23)
	        | (rn << 16) | (rd << 12) | (uoff & 0xFFFu));
}

static inline void ae_strb_imm(nds_emit *e, unsigned cond, unsigned rd, unsigned rn, int32_t off)
{
	bool up = off >= 0;
	uint32_t uoff = (uint32_t)(up ? off : -off);
	ae_put(e, (cond << 28) | (1u << 26) | (1u << 24) | ((uint32_t)up << 23) | (1u << 22)
	        | (rn << 16) | (rd << 12) | (uoff & 0xFFFu));
}

/* Word / byte load and store (register offset, optional shift) */
static inline void ae_ldr_reg(nds_emit *e, unsigned cond, bool byte, unsigned rd, unsigned rn,
                              unsigned rm, unsigned stype, unsigned imm5)
{
	ae_put(e, (cond << 28) | (3u << 25) | (1u << 24) | (1u << 23) | ((uint32_t)byte << 22)
	        | (1u << 20) | (rn << 16) | (rd << 12) | ((imm5 & 31u) << 7) | ((stype & 3u) << 5) | (rm & 15u));
}

static inline void ae_str_reg(nds_emit *e, unsigned cond, bool byte, unsigned rd, unsigned rn,
                              unsigned rm, unsigned stype, unsigned imm5)
{
	ae_put(e, (cond << 28) | (3u << 25) | (1u << 24) | (1u << 23) | ((uint32_t)byte << 22)
	        | (rn << 16) | (rd << 12) | ((imm5 & 31u) << 7) | ((stype & 3u) << 5) | (rm & 15u));
}

/* Halfword / signed byte load and store (register offset, pre-indexed, up) */
static inline void ae_ldrh_reg(nds_emit *e, unsigned cond, unsigned rd, unsigned rn, unsigned rm)
{
	ae_put(e, (cond << 28) | 0x019000B0u | (rn << 16) | (rd << 12) | (rm & 15u));
}

static inline void ae_ldrsh_reg(nds_emit *e, unsigned cond, unsigned rd, unsigned rn, unsigned rm)
{
	ae_put(e, (cond << 28) | 0x019000F0u | (rn << 16) | (rd << 12) | (rm & 15u));
}

static inline void ae_ldrsb_reg(nds_emit *e, unsigned cond, unsigned rd, unsigned rn, unsigned rm)
{
	ae_put(e, (cond << 28) | 0x019000D0u | (rn << 16) | (rd << 12) | (rm & 15u));
}

static inline void ae_strh_reg(nds_emit *e, unsigned cond, unsigned rd, unsigned rn, unsigned rm)
{
	ae_put(e, (cond << 28) | 0x018000B0u | (rn << 16) | (rd << 12) | (rm & 15u));
}

/* Load / store multiple */
static inline void ae_ldmia(nds_emit *e, unsigned cond, unsigned rn, bool wb, uint32_t rlist)
{
	ae_put(e, (cond << 28) | 0x08900000u | ((uint32_t)wb << 21) | (rn << 16) | (rlist & 0xFFFFu));
}

static inline void ae_stmia(nds_emit *e, unsigned cond, unsigned rn, bool wb, uint32_t rlist)
{
	ae_put(e, (cond << 28) | 0x08800000u | ((uint32_t)wb << 21) | (rn << 16) | (rlist & 0xFFFFu));
}

static inline void ae_push(nds_emit *e, unsigned cond, uint32_t rlist)
{
	ae_put(e, (cond << 28) | 0x092D0000u | (rlist & 0xFFFFu));
}

static inline void ae_pop(nds_emit *e, unsigned cond, uint32_t rlist)
{
	ae_put(e, (cond << 28) | 0x08BD0000u | (rlist & 0xFFFFu));
}

/* Multiplies (ARMv4/v5/v6) */
static inline void ae_mul(nds_emit *e, unsigned cond, bool s, unsigned rd, unsigned rm, unsigned rs)
{
	ae_put(e, (cond << 28) | ((uint32_t)s << 20) | (rd << 16) | (rs << 8) | 0x90u | (rm & 15u));
}

static inline void ae_mla(nds_emit *e, unsigned cond, bool s, unsigned rd, unsigned rm, unsigned rs, unsigned rn)
{
	ae_put(e, (cond << 28) | (1u << 21) | ((uint32_t)s << 20) | (rd << 16) | (rn << 12) | (rs << 8) | 0x90u | (rm & 15u));
}

static inline void ae_mull(nds_emit *e, unsigned cond, unsigned op2, bool s,
                           unsigned rdhi, unsigned rdlo, unsigned rm, unsigned rs)
{
	ae_put(e, (cond << 28) | (1u << 23) | ((op2 & 3u) << 21) | ((uint32_t)s << 20)
	        | (rdhi << 16) | (rdlo << 12) | (rs << 8) | 0x90u | (rm & 15u));
}

/* ARMv5E / ARMv6: CLZ, QADD/QSUB/QDADD/QDSUB, DSP multiplies */
static inline void ae_clz(nds_emit *e, unsigned cond, unsigned rd, unsigned rm)
{
	ae_put(e, (cond << 28) | 0x016F0F10u | (rd << 12) | (rm & 15u));
}

static inline void ae_qop(nds_emit *e, unsigned cond, unsigned kind, unsigned rd, unsigned rm, unsigned rn)
{
	ae_put(e, (cond << 28) | 0x01000050u | ((kind & 3u) << 21) | (rn << 16) | (rd << 12) | (rm & 15u));
}

static inline void ae_dsp_mul(nds_emit *e, unsigned cond, unsigned op2, unsigned rd, unsigned ra,
                              unsigned rs, unsigned y, unsigned x, unsigned rm)
{
	ae_put(e, (cond << 28) | 0x01000080u | ((op2 & 3u) << 21) | (rd << 16) | (ra << 12)
	        | (rs << 8) | ((y & 1u) << 6) | ((x & 1u) << 5) | (rm & 15u));
}

#endif
