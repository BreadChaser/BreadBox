/* ARM interpreter: the 16-bit Thumb instruction set (ARMv4T, plus BLX and BKPT on ARMv5T). GPL-2.0-or-later.
 * Semantics from the ARM Architecture Reference Manual (Thumb chapter); the ARM7/ARM9 differences from GBATEK. */
#include "arm_internal.h"

/* r[15] is the instruction address + 4 while a Thumb instruction runs. */

static void alu_flags_logical(bb_arm *c, uint32_t res, bool carry) { set_nz(c, res); set_c(c, carry); }

static void alu_op(bb_arm *c, unsigned op, unsigned rd, uint32_t b)
{
	uint32_t a = c->r[rd], res = 0;
	bool cc, vv, carry = flag_c(c);
	switch (op) {
	case 0: res = a & b; alu_flags_logical(c, res, carry); c->r[rd] = res; break;    /* AND */
	case 1: res = a ^ b; alu_flags_logical(c, res, carry); c->r[rd] = res; break;    /* EOR */
	case 2: case 3: case 4: case 7: {                                                 /* LSL LSR ASR ROR by register */
		unsigned kind = op == 2 ? 0 : op == 3 ? 1 : op == 4 ? 2 : 3;
		res = shift_by(a, kind, b & 0xFF, &carry);
		alu_flags_logical(c, res, carry);
		c->r[rd] = res;
		c->cycles++;
		break;
	}
	case 5: res = add_cv(a, b, flag_c(c), &cc, &vv); set_nz(c, res); set_cv(c, cc, vv); c->r[rd] = res; break;   /* ADC */
	case 6: res = sub_cv(a, b, flag_c(c), &cc, &vv); set_nz(c, res); set_cv(c, cc, vv); c->r[rd] = res; break;   /* SBC */
	case 8: alu_flags_logical(c, a & b, carry); break;                                /* TST */
	case 9: res = sub_cv(0, b, 1, &cc, &vv); set_nz(c, res); set_cv(c, cc, vv); c->r[rd] = res; break;           /* NEG */
	case 10: res = sub_cv(a, b, 1, &cc, &vv); set_nz(c, res); set_cv(c, cc, vv); break;                           /* CMP */
	case 11: res = add_cv(a, b, 0, &cc, &vv); set_nz(c, res); set_cv(c, cc, vv); break;                           /* CMN */
	case 12: res = a | b; alu_flags_logical(c, res, carry); c->r[rd] = res; break;   /* ORR */
	case 13: res = a * b; set_nz(c, res); c->r[rd] = res; c->cycles += 2; break;      /* MUL */
	case 14: res = a & ~b; alu_flags_logical(c, res, carry); c->r[rd] = res; break;  /* BIC */
	default: res = ~b; alu_flags_logical(c, res, carry); c->r[rd] = res; break;      /* MVN */
	}
}

static void hi_register(bb_arm *c, uint32_t pc, uint32_t op)
{
	unsigned rd = (op & 7) | ((op >> 4) & 8), rs = (op >> 3) & 15;
	uint32_t b = c->r[rs];   /* a high-register PC reads as the instruction address + 4 */
	bool cc, vv;
	switch ((op >> 8) & 3) {
	case 0:
		if (rd == 15) arm_jump(c, c->r[15] + b, true); else c->r[rd] += b;
		return;
	case 1: {
		uint32_t res = sub_cv(c->r[rd], b, 1, &cc, &vv);
		set_nz(c, res);
		set_cv(c, cc, vv);
		return;
	}
	case 2:
		if (rd == 15) arm_jump(c, b, true); else c->r[rd] = b;
		return;
	default:
		if (op & 0x80) {   /* BLX register (ARMv5T) */
			if (!IS_V5(c) || (op & 7)) { arm_undefined(c, pc, true); return; }
			c->r[14] = (pc + 2) | 1;
			arm_interwork(c, b);
			return;
		}
		if (op & 7) { arm_undefined(c, pc, true); return; }
		arm_interwork(c, b);   /* BX */
		return;
	}
}

unsigned thumb_exec(bb_arm *c, uint32_t pc, uint32_t op)
{
	unsigned rd = op & 7, rs = (op >> 3) & 7;
	bool carry;
	uint32_t res, a, b;
	bool cc, vv;
	switch (op >> 13) {
	case 0:
		if (((op >> 11) & 3) == 3) {   /* ADD, SUB: register or 3-bit immediate */
			b = (op & 0x0400) ? (op >> 6) & 7 : c->r[(op >> 6) & 7];
			if (op & 0x0200) res = sub_cv(c->r[rs], b, 1, &cc, &vv); else res = add_cv(c->r[rs], b, 0, &cc, &vv);
			set_nz(c, res);
			set_cv(c, cc, vv);
			c->r[rd] = res;
		} else {                        /* LSL, LSR, ASR by immediate */
			carry = flag_c(c);
			res = shift_imm(c->r[rs], (op >> 11) & 3, (op >> 6) & 31, &carry);
			set_nz(c, res);
			set_c(c, carry);
			c->r[rd] = res;
		}
		return 0;
	case 1: {   /* MOV, CMP, ADD, SUB with an 8-bit immediate */
		unsigned r = (op >> 8) & 7;
		b = op & 0xFF;
		switch ((op >> 11) & 3) {
		case 0: set_nz(c, b); c->r[r] = b; break;
		case 1: res = sub_cv(c->r[r], b, 1, &cc, &vv); set_nz(c, res); set_cv(c, cc, vv); break;
		case 2: res = add_cv(c->r[r], b, 0, &cc, &vv); set_nz(c, res); set_cv(c, cc, vv); c->r[r] = res; break;
		default: res = sub_cv(c->r[r], b, 1, &cc, &vv); set_nz(c, res); set_cv(c, cc, vv); c->r[r] = res; break;
		}
		return 0;
	}
	case 2:
		if ((op & 0x1000) == 0) {
			if ((op & 0x0C00) == 0) { alu_op(c, (op >> 6) & 15, rd, c->r[rs]); return 0; }
			if ((op & 0x0C00) == 0x0400) { hi_register(c, pc, op); return 0; }
			/* LDR Rd,[PC,#imm8*4]: the PC is word aligned */
			a = (c->r[15] & ~3u) + (op & 0xFF) * 4;
			c->r[(op >> 8) & 7] = load32(c, a);
			return 0;
		}
		a = c->r[rs] + c->r[(op >> 6) & 7];
		if (!(op & 0x0200)) {   /* STR, STRB, LDR, LDRB with a register offset */
			switch ((op >> 10) & 3) {
			case 0: store32(c, a, c->r[rd]); break;
			case 1: store8(c, a, c->r[rd]); break;
			case 2: c->r[rd] = load32(c, a); break;
			default: c->r[rd] = load8(c, a); break;
			}
		} else {                /* STRH, LDSB, LDRH, LDSH */
			switch ((op >> 10) & 3) {
			case 0: store16(c, a, c->r[rd]); break;
			case 1: c->r[rd] = (uint32_t)(int32_t)(int8_t)load8(c, a); break;
			case 2: c->r[rd] = load16(c, a); break;
			default: c->r[rd] = load16s(c, a); break;
			}
		}
		return 0;
	case 3: {   /* STR, LDR, STRB, LDRB with a 5-bit immediate */
		bool byte = (op >> 12) & 1;
		a = c->r[rs] + (byte ? (op >> 6) & 31 : ((op >> 6) & 31) * 4);
		if (op & 0x0800) c->r[rd] = byte ? load8(c, a) : load32(c, a);
		else if (byte) store8(c, a, c->r[rd]);
		else store32(c, a, c->r[rd]);
		return 0;
	}
	case 4:
		if (!(op & 0x1000)) {   /* STRH, LDRH with a 5-bit immediate */
			a = c->r[rs] + ((op >> 6) & 31) * 2;
			if (op & 0x0800) c->r[rd] = load16(c, a); else store16(c, a, c->r[rd]);
		} else {                /* STR, LDR relative to SP */
			a = c->r[13] + (op & 0xFF) * 4;
			if (op & 0x0800) c->r[(op >> 8) & 7] = load32(c, a); else store32(c, a, c->r[(op >> 8) & 7]);
		}
		return 0;
	case 5:
		if (!(op & 0x1000)) {   /* ADD Rd,PC/SP,#imm8*4 */
			c->r[(op >> 8) & 7] = ((op & 0x0800) ? c->r[13] : (c->r[15] & ~3u)) + (op & 0xFF) * 4;
			return 0;
		}
		if ((op & 0x0F00) == 0) {   /* ADD SP,#imm7*4 and SUB SP */
			c->r[13] = (op & 0x80) ? c->r[13] - (op & 0x7F) * 4 : c->r[13] + (op & 0x7F) * 4;
			return 0;
		}
		if ((op & 0x0600) == 0x0400) {   /* PUSH, POP */
			ldm_mode m = {.load = (op & 0x0800) != 0, .wb = true};
			uint32_t list = op & 0xFF;
			if (m.load) { m.up = true; if (op & 0x100) list |= 0x8000; }
			else { m.pre = true; if (op & 0x100) list |= 0x4000; }
			if (list == 0) return 0;   /* an empty list is unpredictable on the ARM946E-S; not modelled */
			arm_block_transfer(c, pc, true, 13, list, m);
			return 0;
		}
		if ((op & 0xFF00) == 0xBE00 && IS_V5(c)) { arm_prefetch_abort(c, pc, true); return 0; }   /* BKPT */
		arm_undefined(c, pc, true);
		return 0;
	case 6:
		if (!(op & 0x1000)) {   /* STMIA, LDMIA with write back */
			ldm_mode m = {.up = true, .wb = true, .load = (op & 0x0800) != 0};
			arm_block_transfer(c, pc, true, (op >> 8) & 7, op & 0xFF, m);
			return 0;
		}
		if ((op & 0x0F00) == 0x0F00) { arm_swi(c, pc, true, op & 0xFF); return 0; }
		if ((op & 0x0F00) == 0x0E00) { arm_undefined(c, pc, true); return 0; }
		{   /* conditional branch: the condition by the NZCV nibble */
			static const uint16_t pass[14] = {0xF0F0, 0x0F0F, 0xCCCC, 0x3333, 0xFF00, 0x00FF, 0xAAAA, 0x5555,
			                                  0x0C0C, 0xF3F3, 0xAA55, 0x55AA, 0x0A05, 0xF5FA};
			if ((pass[(op >> 8) & 15] >> (c->cpsr >> 28)) & 1)
				arm_jump(c, c->r[15] + (uint32_t)((int32_t)(int8_t)(op & 0xFF) * 2), true);
		}
		return 0;
	default:
		switch ((op >> 11) & 3) {
		case 0:   /* B */
			arm_jump(c, c->r[15] + (uint32_t)(((int32_t)(op << 21) >> 20)), true);
			return 0;
		case 1:   /* BLX suffix (ARMv5T): to ARM state */
			if (!IS_V5(c) || (op & 1)) { arm_undefined(c, pc, true); return 0; }
			b = c->r[14] + ((op & 0x7FF) << 1);
			c->r[14] = (pc + 2) | 1;
			c->cpsr &= ~BB_PSR_T;
			arm_jump(c, b & ~3u, false);
			return 0;
		case 2:   /* BL prefix */
			c->r[14] = c->r[15] + (uint32_t)(((int32_t)(op << 21) >> 21) * 4096);
			return 0;
		default:  /* BL suffix */
			b = c->r[14] + ((op & 0x7FF) << 1);
			c->r[14] = (pc + 2) | 1;
			arm_jump(c, b, true);
			return 0;
		}
	}
}
