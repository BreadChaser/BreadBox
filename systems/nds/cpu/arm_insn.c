/* ARM interpreter: the 32-bit instruction set (ARMv4T and ARMv5TE). GPL-2.0-or-later.
 * Semantics from the ARM Architecture Reference Manual; the ARM7/ARM9 differences (unaligned halfwords, load/store
 * multiple with the base in the list, empty lists) from GBATEK. */
#include "arm_internal.h"

#define RN(op) (((op) >> 16) & 15)
#define RD(op) (((op) >> 12) & 15)
#define RS(op) (((op) >> 8) & 15)
#define RM(op) ((op) & 15)

static unsigned popcount16(uint32_t v)
{
	unsigned n = 0;
	for (v &= 0xFFFF; v; v &= v - 1) n++;
	return n;
}

/* ---- load and store multiple ------------------------------------------------ */
static void set_user_reg(bb_arm *c, unsigned i, uint32_t v)
{
	unsigned bank = arm_bank(c->cpsr & BB_PSR_MODE);
	if (i < 8 || i == 15) c->r[i] = v;
	else if (i <= 12) { if (bank == 1) c->usr_r8_12[i - 8] = v; else c->r[i] = v; }
	else if (bank == 0 || bank == 0xFF) c->r[i] = v;
	else c->bank_r13_14[0][i - 13] = v;
}

void arm_block_transfer(bb_arm *c, uint32_t pc, bool thumb, unsigned rn, uint32_t rlist, ldm_mode m)
{
	(void)pc;
	uint32_t base = c->r[rn];
	bool empty = (rlist & 0xFFFF) == 0;
	unsigned count = empty ? 16 : popcount16(rlist);
	uint32_t low, wb;
	if (m.up) { low = base + (m.pre ? 4 : 0); wb = base + count * 4; }
	else { low = base - count * 4 + (m.pre ? 0 : 4); wb = base - count * 4; }
	uint32_t addr = low;
	bool rn_in = (rlist >> rn) & 1;
	bool loaded_pc = false;
	uint32_t pc_value = 0;
	if (empty && !IS_V5(c)) rlist = 0x8000;   /* ARMv4T moves only the PC for an empty list; either way the base moves by 0x40 */
	if (empty && IS_V5(c)) rlist = 0;
	unsigned lowest = 0;
	while (lowest < 16 && !((rlist >> lowest) & 1)) lowest++;
	for (unsigned i = 0; i < 16; i++) {
		if (!((rlist >> i) & 1)) continue;
		if (m.load) {
			c->cycles++;
			uint32_t v = c->bus.read32(c->bus.ctx, addr & ~3u);   /* no rotation in a block transfer */
			if (i == 15) { loaded_pc = true; pc_value = v; }
			else if (m.user_bank && !(rlist & 0x8000)) set_user_reg(c, i, v);
			else c->r[i] = v;
		} else {
			uint32_t v;
			if (i == 15) v = c->r[15] + (thumb ? 2 : 4);   /* the address of the instruction + 12 (+ 6 in Thumb) */
			else if (m.user_bank) v = bb_arm_user_reg(c, i);
			else if (i == rn && m.wb) v = (IS_V5(c) || i == lowest) ? base : wb;
			else v = c->r[i];
			store32(c, addr, v);
		}
		addr += 4;
	}
	if (m.wb) {
		bool apply = true;
		if (m.load && rn_in) {
			unsigned highest = 15;
			while (highest && !((rlist >> highest) & 1)) highest--;
			apply = IS_V5(c) && (rlist == (1u << rn) || highest != rn);
		}
		if (apply) c->r[rn] = wb;
	}
	if (loaded_pc) {
		if (m.user_bank) {
			arm_restore_cpsr_from_spsr(c);
			arm_jump(c, pc_value, (c->cpsr & BB_PSR_T) != 0);
		} else if (IS_V5(c)) arm_interwork(c, pc_value);
		else arm_jump(c, pc_value, thumb);
	}
}

/* ---- data processing ------------------------------------------------------- */
static void data_processing(bb_arm *c, uint32_t op)
{
	bool imm = (op >> 25) & 1, s = (op >> 20) & 1;
	unsigned opc = (op >> 21) & 15, rn = RN(op), rd = RD(op);
	bool carry = flag_c(c);
	bool reg_shift = !imm && (op & 0x10);
	uint32_t op2, a = c->r[rn];
	if (imm) {
		unsigned rot = RS(op) * 2;
		op2 = ror32(op & 0xFF, rot);
		if (rot) carry = op2 >> 31;
	} else {
		uint32_t rm = c->r[RM(op)];
		unsigned kind = (op >> 5) & 3;
		if (reg_shift) {
			if (RM(op) == 15) rm += 4;
			op2 = shift_by(rm, kind, c->r[RS(op)] & 0xFF, &carry);
			if (rn == 15) a += 4;
		} else op2 = shift_imm(rm, kind, (op >> 7) & 31, &carry);
	}
	uint32_t res = 0;
	bool cc = false, vv = false, logical = false, write = true;
	switch (opc) {
	case 0: res = a & op2; logical = true; break;
	case 1: res = a ^ op2; logical = true; break;
	case 2: res = sub_cv(a, op2, 1, &cc, &vv); break;
	case 3: res = sub_cv(op2, a, 1, &cc, &vv); break;
	case 4: res = add_cv(a, op2, 0, &cc, &vv); break;
	case 5: res = add_cv(a, op2, flag_c(c), &cc, &vv); break;
	case 6: res = sub_cv(a, op2, flag_c(c), &cc, &vv); break;
	case 7: res = sub_cv(op2, a, flag_c(c), &cc, &vv); break;
	case 8: res = a & op2; logical = true; write = false; break;
	case 9: res = a ^ op2; logical = true; write = false; break;
	case 10: res = sub_cv(a, op2, 1, &cc, &vv); write = false; break;
	case 11: res = add_cv(a, op2, 0, &cc, &vv); write = false; break;
	case 12: res = a | op2; logical = true; break;
	case 13: res = op2; logical = true; break;
	case 14: res = a & ~op2; logical = true; break;
	default: res = ~op2; logical = true; break;
	}
	if (rd == 15 && s) {
		/* With S the destination PC means "return from exception": the CPSR is restored from the SPSR. The
		 * comparison forms do the same on ARMv4T (the "P" forms) and set flags normally on ARMv5. */
		if (write || !IS_V5(c)) {
			arm_restore_cpsr_from_spsr(c);
			if (write) arm_jump(c, res, (c->cpsr & BB_PSR_T) != 0);
			return;
		}
	}
	if (s) {
		set_nz(c, res);
		if (logical) set_c(c, carry); else set_cv(c, cc, vv);
	}
	if (write) {
		if (rd == 15) arm_jump(c, res, false);   /* no interworking for data processing on either processor */
		else c->r[rd] = res;
	}
}

/* ---- multiplies --------------------------------------------------------------- */
static void multiply(bb_arm *c, uint32_t op)
{
	bool s = (op >> 20) & 1;
	unsigned rd = RN(op), rn = RD(op), rs = RS(op), rm = RM(op);
	if (!(op & 0x00800000)) {   /* MUL, MLA */
		uint32_t res = c->r[rm] * c->r[rs];
		if (op & 0x00200000) res += c->r[rn];
		c->r[rd] = res;
		if (s) set_nz(c, res);
		c->cycles += 2;
		return;
	}
	uint64_t res;   /* long forms: rd is the high word, rn the low word */
	switch ((op >> 21) & 3) {
	case 0: res = (uint64_t)c->r[rm] * c->r[rs]; break;
	case 1: res = (uint64_t)c->r[rm] * c->r[rs] + (((uint64_t)c->r[rd] << 32) | c->r[rn]); break;
	case 2: res = (uint64_t)((int64_t)(int32_t)c->r[rm] * (int32_t)c->r[rs]); break;
	default: res = (uint64_t)((int64_t)(int32_t)c->r[rm] * (int32_t)c->r[rs]) + (((uint64_t)c->r[rd] << 32) | c->r[rn]); break;
	}
	c->r[rn] = (uint32_t)res;
	c->r[rd] = (uint32_t)(res >> 32);
	if (s) c->cpsr = (c->cpsr & ~(BB_PSR_N | BB_PSR_Z)) | ((res >> 63) ? BB_PSR_N : 0) | (res == 0 ? BB_PSR_Z : 0);
	c->cycles += 3;
}

/* ARMv5E: SMLAxy, SMLAWy, SMULWy, SMLALxy, SMULxy */
static void dsp_multiply(bb_arm *c, uint32_t op)
{
	unsigned rd = RN(op), ra = RD(op), rs = RS(op), rm = RM(op);
	bool x = (op >> 5) & 1, y = (op >> 6) & 1;
	int32_t hy = (int16_t)(y ? c->r[rs] >> 16 : c->r[rs]);
	int32_t hx = (int16_t)(x ? c->r[rm] >> 16 : c->r[rm]);
	int64_t sum;
	switch ((op >> 21) & 3) {
	case 0:
		sum = (int64_t)hx * hy + (int32_t)c->r[ra];
		if (sum != (int32_t)sum) c->cpsr |= BB_PSR_Q;
		c->r[rd] = (uint32_t)sum;
		break;
	case 1: {
		int64_t product = ((int64_t)(int32_t)c->r[rm] * hy) >> 16;
		if (x) { c->r[rd] = (uint32_t)product; break; }   /* SMULWy */
		sum = product + (int32_t)c->r[ra];
		if (sum != (int32_t)sum) c->cpsr |= BB_PSR_Q;
		c->r[rd] = (uint32_t)sum;
		break;
	}
	case 2: {
		uint64_t acc = ((uint64_t)c->r[rd] << 32) | c->r[ra];
		acc += (uint64_t)((int64_t)hx * hy);
		c->r[ra] = (uint32_t)acc;
		c->r[rd] = (uint32_t)(acc >> 32);
		break;
	}
	default:
		c->r[rd] = (uint32_t)((int64_t)hx * hy);
		break;
	}
	c->cycles += 1;
}

/* ---- single and halfword transfers ------------------------------------------ */
static void single_transfer(bb_arm *c, uint32_t op)
{
	bool reg = (op >> 25) & 1, pre = (op >> 24) & 1, up = (op >> 23) & 1, byte = (op >> 22) & 1;
	bool wb = (op >> 21) & 1, load = (op >> 20) & 1;
	unsigned rn = RN(op), rd = RD(op);
	uint32_t off;
	if (reg) {
		bool carry = flag_c(c);
		off = shift_imm(c->r[RM(op)], (op >> 5) & 3, (op >> 7) & 31, &carry);
	} else off = op & 0xFFF;
	uint32_t base = c->r[rn];
	uint32_t moved = up ? base + off : base - off;
	uint32_t addr = pre ? moved : base;
	bool writeback = !pre || wb;
	if (load) {
		uint32_t v = byte ? load8(c, addr) : load32(c, addr);
		if (writeback) c->r[rn] = moved;
		if (rd == 15) {
			if (!byte && IS_V5(c)) arm_interwork(c, v);   /* ARMv5T: a loaded PC selects ARM or Thumb */
			else arm_jump(c, v, false);
		} else c->r[rd] = v;
	} else {
		uint32_t v = c->r[rd] + (rd == 15 ? 4 : 0);   /* a stored PC is the instruction address + 12 */
		if (byte) store8(c, addr, v); else store32(c, addr, v);
		if (writeback) c->r[rn] = moved;
	}
}

static void halfword_transfer(bb_arm *c, uint32_t pc, uint32_t op)
{
	bool pre = (op >> 24) & 1, up = (op >> 23) & 1, immediate = (op >> 22) & 1, wb = (op >> 21) & 1, load = (op >> 20) & 1;
	unsigned sh = (op >> 5) & 3, rn = RN(op), rd = RD(op);
	if (!immediate && RS(op)) { arm_undefined(c, pc, false); return; }
	uint32_t off = immediate ? ((op >> 4) & 0xF0) | (op & 0xF) : c->r[RM(op)];
	uint32_t base = c->r[rn];
	uint32_t moved = up ? base + off : base - off;
	uint32_t addr = pre ? moved : base;
	bool writeback = !pre || wb;
	if (!load && sh >= 2) {   /* LDRD, STRD (ARMv5TE) */
		if (!IS_V5(c) || (rd & 1) || rd == 14) { arm_undefined(c, pc, false); return; }
		addr &= ~3u;
		if (sh == 2) {
			uint32_t lo = load32(c, addr), hi = load32(c, addr + 4);
			if (writeback) c->r[rn] = moved;
			c->r[rd] = lo;
			c->r[rd + 1] = hi;
		} else {
			store32(c, addr, c->r[rd]);
			store32(c, addr + 4, c->r[rd + 1]);
			if (writeback) c->r[rn] = moved;
		}
		return;
	}
	if (load) {
		uint32_t v = sh == 1 ? load16(c, addr) : sh == 2 ? (uint32_t)(int32_t)(int8_t)load8(c, addr) : load16s(c, addr);
		if (writeback) c->r[rn] = moved;
		if (rd == 15) arm_jump(c, v, false); else c->r[rd] = v;
	} else {
		store16(c, addr, c->r[rd] + (rd == 15 ? 4 : 0));
		if (writeback) c->r[rn] = moved;
	}
}

static void swap(bb_arm *c, uint32_t op)
{
	uint32_t addr = c->r[RN(op)];
	uint32_t src = c->r[RM(op)];
	if (op & 0x00400000) {
		uint32_t old = load8(c, addr);
		store8(c, addr, src);
		c->r[RD(op)] = old;
	} else {
		uint32_t old = load32(c, addr);
		store32(c, addr, src);
		c->r[RD(op)] = old;
	}
}

/* ---- the miscellaneous space (MRS, MSR, BX, BLX, CLZ, saturating, BKPT) ------- */
static void misc(bb_arm *c, uint32_t pc, uint32_t op)
{
	bool r = (op >> 22) & 1;
	switch ((op >> 4) & 0xF) {
	case 0x0:
		if (!(op & 0x00200000)) {   /* MRS */
			if ((op & 0x000F0F0F) != 0x000F0000) break;
			c->r[RD(op)] = arm_mrs(c, r);
			return;
		}
		if ((op & 0x0000F000) != 0xF000 || (op & 0xF00) != 0) break;   /* MSR register */
		arm_msr(c, r, (op >> 16) & 15, c->r[RM(op)]);
		return;
	case 0x1:
		if ((op & 0x0FFFFFF0) == 0x012FFF10) { arm_interwork(c, c->r[RM(op)]); return; }   /* BX */
		if (IS_V5(c) && (op & 0x0FFF0FF0) == 0x016F0F10) { c->r[RD(op)] = clz32(c->r[RM(op)]); return; }   /* CLZ */
		break;
	case 0x3:
		if (IS_V5(c) && (op & 0x0FFFFFF0) == 0x012FFF30) {   /* BLX register */
			uint32_t target = c->r[RM(op)];
			c->r[14] = pc + 4;
			arm_interwork(c, target);
			return;
		}
		break;
	case 0x5:
		if (IS_V5(c) && (op & 0x0F900FF0) == 0x01000050) {   /* QADD, QSUB, QDADD, QDSUB */
			bool q = false;
			uint32_t a = c->r[RM(op)], b = c->r[RN(op)];
			unsigned kind = (op >> 21) & 3;
			if (kind & 2) b = sat_add(b, b, &q);
			c->r[RD(op)] = (kind & 1) ? sat_sub(a, b, &q) : sat_add(a, b, &q);
			if (q) c->cpsr |= BB_PSR_Q;
			return;
		}
		break;
	case 0x7:
		if (IS_V5(c) && (op & 0x0FF000F0) == 0x01200070) { arm_prefetch_abort(c, pc, false); return; }   /* BKPT */
		break;
	case 0x8: case 0xA: case 0xC: case 0xE:
		if (IS_V5(c)) { dsp_multiply(c, op); return; }
		break;
	default: break;
	}
	arm_undefined(c, pc, false);
}

/* ---- coprocessor register transfers ------------------------------------------ */
static void coprocessor_transfer(bb_arm *c, uint32_t pc, uint32_t op)
{
	unsigned cp = RS(op), op1 = (op >> 21) & 7, crn = RN(op), crm = RM(op), op2 = (op >> 5) & 7, rd = RD(op);
	if (op & 0x00100000) {   /* MRC */
		uint32_t value;
		if (!c->bus.cp_read || !c->bus.cp_read(c->bus.ctx, cp, op1, crn, crm, op2, &value)) { arm_undefined(c, pc, false); return; }
		if (rd == 15) c->cpsr = (c->cpsr & 0x0FFFFFFFu) | (value & 0xF0000000u);
		else c->r[rd] = value;
	} else {
		uint32_t value = c->r[rd] + (rd == 15 ? 4 : 0);
		if (!c->bus.cp_write || !c->bus.cp_write(c->bus.ctx, cp, op1, crn, crm, op2, value)) arm_undefined(c, pc, false);
	}
}

/* ---- the unconditional space (ARMv5) ------------------------------------------ */
static void unconditional(bb_arm *c, uint32_t pc, uint32_t op)
{
	if ((op & 0x0E000000) == 0x0A000000) {   /* BLX immediate */
		int32_t off = ((int32_t)(op << 8) >> 6) | (int32_t)((op >> 23) & 2);
		c->r[14] = pc + 4;
		c->cpsr |= BB_PSR_T;
		arm_jump(c, pc + 8 + (uint32_t)off, true);
		return;
	}
	if ((op & 0x0D70F000) == 0x0550F000) return;   /* PLD: a hint, nothing to do */
	arm_undefined(c, pc, false);
}

/* ---- decode ---------------------------------------------------------------------- */
unsigned arm_exec(bb_arm *c, uint32_t pc, uint32_t op)
{
	if ((op >> 28) == 0xF) { unconditional(c, pc, op); return 0; }
	switch ((op >> 25) & 7) {
	case 0:
		if ((op & 0x90) == 0x90) {   /* multiplies, swap and the halfword transfers */
			if (((op >> 5) & 3) == 0) {
				if ((op & 0x0F000000) == 0 && ((op & 0x00800000) || !(op & 0x00400000))) { multiply(c, op); return 0; }   /* MUL, MLA, long forms */
				if ((op & 0x0FB00FF0) == 0x01000090) { swap(c, op); return 0; }
				arm_undefined(c, pc, false);
				return 0;
			}
			halfword_transfer(c, pc, op);
			return 0;
		}
		/* fall through */
	case 1:
		if ((op & 0x01900000) == 0x01000000) {   /* an opcode 10xx without S: not a data operation */
			if ((op >> 25) & 1) {
				if ((op & 0x0FB00000) == 0x03200000) { arm_msr(c, (op >> 22) & 1, (op >> 16) & 15, ror32(op & 0xFF, RS(op) * 2)); return 0; }
				arm_undefined(c, pc, false);
			} else misc(c, pc, op);
			return 0;
		}
		data_processing(c, op);
		return 0;
	case 2:
		single_transfer(c, op);
		return 0;
	case 3:
		if (op & 0x10) { arm_undefined(c, pc, false); return 0; }
		single_transfer(c, op);
		return 0;
	case 4: {
		ldm_mode m = {.pre = (op >> 24) & 1, .up = (op >> 23) & 1, .wb = (op >> 21) & 1, .load = (op >> 20) & 1};
		m.user_bank = (op >> 22) & 1;   /* the S bit: user registers, or the CPSR restore of a load that includes the PC */
		arm_block_transfer(c, pc, false, RN(op), op & 0xFFFF, m);
		return 0;
	}
	case 5: {
		int32_t off = (int32_t)(op << 8) >> 6;
		if (op & 0x01000000) c->r[14] = pc + 4;
		arm_jump(c, pc + 8 + (uint32_t)off, false);
		return 0;
	}
	case 6:
		arm_undefined(c, pc, false);
		return 0;
	default:
		if (op & 0x01000000) { arm_swi(c, pc, false, op & 0x00FFFFFF); return 0; }
		if (op & 0x10) coprocessor_transfer(c, pc, op);
		else arm_undefined(c, pc, false);
		return 0;
	}
}
