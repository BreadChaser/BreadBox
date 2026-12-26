/* Guest code shapes the recompiler has shorter sequences for: compares and
 * arithmetic that feed the next branch, short forward skips, divides, trapping
 * adds into their own operand, runs of accesses through one moving pointer
 * (LWC2/SWC2 included) and LWL/LWR/SWL/SWR at every position. Every program
 * runs in the interpreter and in the recompiler, whose compiled block is then
 * used again with other pointers (RAM, its end, a mirror, the scratchpad, the
 * page that holds the code) and other alignments than it was compiled for,
 * and once more stopping at every cycle check, as interrupts do. Registers
 * and memory must match. The recompiler's guest cycles of all runs go into one
 * digest that no code generation change may move (PATTERNS_PRINT=1 prints it). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libpcsxcore/r3000a.h"
#include "libpcsxcore/new_dynarec/new_dynarec.h"
#include "libpcsxcore/new_dynarec/linkage_offsets.h"

#define CYCLES 0x4c57f9262354ca94ull
#define START 0x80050000u
#define STOP 0x80001000u /* the recompiler leaves its code here (HLE return address) */
void new_dyna_start(void *context);
#ifndef PROGRAMS
#define PROGRAMS 700
#endif
enum { P0 = 28, P1 = 27, PU = 26, LOOP = 25 }; /* aligned pointers, any alignment, counter */

static uint32_t rng = 0x2dc6a917;
static uint32_t rnd(uint32_t n) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (rng >> 7) % n; }

static uint32_t code[512];
static unsigned len;
static void op(uint32_t w) { code[len++] = w; }
static unsigned reg(void) { return 1 + rnd(20); }
static unsigned other(unsigned a) { unsigned r; do r = reg(); while (r == a); return r; }
static uint32_t rtype(unsigned fn, unsigned d, unsigned s, unsigned t) { return s << 21 | t << 16 | d << 11 | fn; }
static uint32_t itype(unsigned o, unsigned t, unsigned s, int imm) { return o << 26 | s << 21 | t << 16 | (imm & 0xffff); }

/* one instruction without memory, traps or branches; not touching r */
static uint32_t simple(unsigned r)
{
	static const uint8_t fn[] = { 0x21, 0x23, 0x24, 0x25, 0x26, 0x27 };
	unsigned d = other(r), s = other(r), t = other(r);
	switch (rnd(6)) {
	case 0: return itype(9, d, s, rnd(65536));
	case 1: return itype(12 + rnd(3), d, s, rnd(65536));
	case 2: return t << 16 | d << 11 | rnd(32) << 6 | (uint32_t[]){ 0, 2, 3 }[rnd(3)];
	case 3: return rtype(0x21, d, s, 0);
	case 4: return 0;
	default: return rtype(fn[rnd(6)], d, s, t);
	}
}

static void branch_on_result(void)
{
	for (unsigned n = rnd(6); n; n--) op(simple(0));
	unsigned r = reg(), s = reg(), t = reg(), kind = rnd(9), skip = 1 + rnd(5), k, at;
	switch (kind) {
	case 0: op(rtype(0x2a, r, s, t)); break;
	case 1: op(rtype(0x2b, r, s, t)); break;
	case 2: op(itype(10, r, s, rnd(65536))); break;
	case 3: op(itype(11, r, s, rnd(65536))); break;
	case 4: op(itype(12, r, s, 1 << rnd(16))); break;
	case 5: op(rtype(0x23, r, s, rnd(3) ? t : s)); break;
	case 6: op(itype(9, r, s, rnd(3) - 1)); break;
	case 7: op(t << 16 | r << 11 | (1 + rnd(31)) << 6 | (uint32_t[]){ 0, 2, 3 }[rnd(3)]); break;
	default: op(rtype(0x24 + rnd(3), r, s, t)); break;
	}
	if (rnd(2))
		op(simple(r));
	at = len;
	switch (rnd(kind < 4 ? 2 : 4)) {
	case 0: op(itype(4, 0, r, 0)); break;
	case 1: op(itype(5, 0, r, 0)); break;
	case 2: op(itype(1, 0, r, 0)); break;
	default: op(itype(1, 1, r, 0)); break;
	}
	op(simple(rnd(3) ? r : 0));
	for (k = 0; k < skip; k++)
		op(simple(0));
	code[at] |= len - at - 1;
	if (rnd(3)) /* the result is dead on both ways */
		op(itype(9, r, 0, rnd(1000)));
}

static void divide(void)
{
	unsigned a = reg(), b = reg();
	if (rnd(3)) op(b << 16 | b << 11 | rnd(32) << 6 | 2); /* all quotient sizes */
	if (rnd(3)) op(a << 16 | a << 11 | rnd(32) << 6 | 2 + rnd(2));
	op(rtype(0x1a + rnd(2), 0, a, b));
	if (rnd(2)) op(simple(0));
	if (rnd(4)) op(rtype(0x12, reg(), 0, 0));
	if (rnd(4)) op(rtype(0x10, reg(), 0, 0));
	op(0); op(0);
}

static void trapping_add(void)
{
	unsigned a = reg(), b = other(a);
	op(a << 16 | a << 11 | 4 << 6 | 3); /* small enough not to trap */
	op(b << 16 | b << 11 | 4 << 6 | 3);
	switch (rnd(5)) {
	case 0: op(itype(8, a, a, rnd(65536))); break;
	case 1: op(rtype(0x20, a, a, b)); break;
	case 2: op(rtype(0x20, a, b, a)); break;
	case 3: op(rtype(0x22, a, a, b)); break;
	default: op(rtype(0x22, a, b, a)); break;
	}
}

static void access(unsigned base, int imm)
{
	unsigned r = reg();
	switch (rnd(10)) {
	case 0: case 1: op(itype(0x23, r, base, imm)); op(simple(r)); break;
	case 2: op(itype(0x21 + rnd(2) * 4, r, base, imm + rnd(2) * 2)); op(simple(r)); break;
	case 3: op(itype(0x20 + rnd(2) * 4, r, base, imm + rnd(4))); op(simple(r)); break;
	case 4: case 5: op(itype(0x2b, r, base, imm)); break;
	case 6: op(itype(0x29, r, base, imm + rnd(2) * 2)); break;
	case 7: op(itype(0x28, r, base, imm + rnd(4))); break;
	case 8: op(itype(0x32, rnd(7), base, imm)); break;
	default: op(itype(0x3a, (uint32_t[]){ 0, 2, 4, 6, 12, 13, 14, 24, 25, 9 }[rnd(10)], base, imm)); break;
	}
}

/* The pointers stay inside the windows below, whatever a program does: all
 * their steps together, times the loop, are at most this. */
static int steps_left;
static int step(void)
{
	int imm = (int)rnd(9) * 4 - 16;
	if (abs(imm) > steps_left) imm = 0;
	steps_left -= abs(imm);
	return imm;
}

/* NCLIP, AVSZ3, AVSZ4, SQR, GPF: what follows within its cycles has to wait. */
static uint32_t gte_op(void) { return (uint32_t[]){ 0x4b400006, 0x4b58002d, 0x4b68002e, 0x4aa00428, 0x4b98003d }[rnd(5)]; }

static void pointer_run(void)
{
	unsigned n = 2 + rnd(7), base = rnd(2) ? P0 : P1;
	while (n--) {
		if (!rnd(3)) op(gte_op());
		access(base, (int)rnd(24) * 4 - 32);
		if (!rnd(4)) op(itype(9, base, base, step()));
		if (!rnd(8)) op(rtype(0x21, base == P0 ? P1 : P0, base, 0));
		if (!rnd(6)) op(itype(9, base == P0 ? P1 : P0, base, step()));
	}
}

/* LWL/LWR/SWL/SWR through the pointer of plain accesses, with nothing between
 * the halves: into one register, into two, and through a pointer they load. */
static void unaligned_run(void)
{
	unsigned base = rnd(2) ? P0 : P1, n = 1 + rnd(3), r, s;
	access(base, (int)rnd(12) * 4);
	while (n--) {
		int imm = (int)rnd(48) - 16;
		r = reg(); s = other(r);
		switch (rnd(5)) {
		case 0: op(itype(0x26, r, base, imm)); op(itype(0x22, r, base, imm + 3)); op(simple(r)); break;
		case 1: op(itype(0x22, r, base, imm + 3)); op(itype(0x26, s, base, imm)); op(simple(s)); break;
		case 2: op(itype(0x2a, r, base, imm + 3)); op(itype(0x2e, r, base, imm)); break;
		case 3:
			imm &= ~3;
			op(itype(9, r, base, 64)); op(itype(0x2b, r, base, imm)); /* another pointer in memory */
			op(rtype(0x21, r, base, 0));
			op(itype(0x26, r, base, imm)); op(itype(0x22, r, base, imm + 3));
			if (rnd(2)) op(0); /* else the old pointer is still in use */
			op(itype(rnd(2) ? 0x26 : 0x23, s, r, (int)rnd(8) * 4)); op(simple(s));
			break;
		default: access(base, (int)rnd(24) * 4 - 32); break;
		}
	}
}

static void unaligned(void)
{
	static const uint8_t ops[] = { 0x22, 0x26, 0x2a, 0x2e };
	unsigned n = 1 + rnd(4);
	while (n--) {
		unsigned o = ops[rnd(4)], r = reg();
		op(itype(o, r, PU, (int)rnd(48) - 16));
		if (o < 0x28) op(simple(r));
	}
}

static void build(void)
{
	unsigned pieces = 3 + rnd(6), loop = rnd(3), top;
	len = 0;
	top = len;
	steps_left = loop ? 32 : 128;
	while (pieces--)
		switch (rnd(9)) {
		case 8: unaligned_run(); break;
		case 0: case 1: case 2: branch_on_result(); break;
		case 3: divide(); break;
		case 4: trapping_add(); break;
		case 5: case 6: pointer_run(); break;
		default: unaligned(); break;
		}
	if (loop) {
		op(itype(9, LOOP, LOOP, -1));
		op(itype(5, 0, LOOP, top - len - 1));
		op(simple(LOOP));
	}
	op(31u << 21 | 8);
	op(0);
}

struct window { uint32_t ofs, size; int spad; };
static const struct window win[] = {
	{ 0x5fe00, 0x800, 0 }, { 0x50c00, 0x800, 0 }, { 0x1ff800, 0x800, 0 }, { 0, 0x400, 0 }, { 0, 0x400, 1 },
};
#define WINDOWS (sizeof(win) / sizeof(win[0]))
struct result { psxGPRRegs gpr; psxCP2Regs cp2; uint8_t mem[WINDOWS][0x800]; };

static uint8_t *at(const psxRegisters *r, unsigned w) { return (uint8_t *)(win[w].spad ? r->ptrs.psxH : r->ptrs.psxM) + win[w].ofs; }

/* ONE_GO runs the generated code with no event due, so that the paths behind
 * the cycle checks are used; ExecuteBlock leaves at the first check. */
enum mode { INTERPRETER, ONE_GO, STOPS };

static void run(const psxRegisters *start, enum mode mode, struct result *out, uint64_t *digest)
{
	uint32_t fill = 0x01234567;
	unsigned w, i, rounds = 0;
	for (w = 0; w < WINDOWS; w++)
		for (i = 0; i < win[w].size; i += 4)
			*(uint32_t *)(at(start, w) + i) = fill = fill * 1664525 + 1013904223;
	psxRegs = *start;
	psxCpu = mode == INTERPRETER ? &psxInt : &psxRec;
	do {
		if (mode == ONE_GO)
			new_dyna_start((char *)&psxRegs - LO_psxRegs);
		else
			psxCpu->ExecuteBlock(&psxRegs, EXEC_CALLER_BOOT);
		*digest = (*digest ^ (psxRegs.cycle - start->cycle)) * 1099511628211ull;
		if (++rounds > 20000) { fprintf(stderr, "program does not end, pc %08x\n", psxRegs.pc); abort(); }
	} while (psxRegs.pc != STOP);
	out->gpr = psxRegs.GPR;
	out->cp2 = psxRegs.CP2;
	out->cp2.CP2C.r[31] = 0; /* FLAG is only kept up where it is read */
	memset(out->mem, 0, sizeof(out->mem));
	for (w = 0; w < WINDOWS; w++)
		memcpy(out->mem[w], at(start, w), win[w].size);
}

static void compare(const char *what, unsigned program, unsigned use, const struct result *a, const struct result *b)
{
	unsigned i, w;
	if (!memcmp(a, b, sizeof(*a)))
		return;
	fprintf(stderr, "%s: program %u, use %u\n", what, program, use);
	for (i = 0; i < len; i++) fprintf(stderr, "  %08x %08x\n", START + i * 4, code[i]);
	for (i = 0; i < 34; i++)
		if (a->gpr.r[i] != b->gpr.r[i]) fprintf(stderr, "r%u interpreter %08x recompiler %08x\n", i, a->gpr.r[i], b->gpr.r[i]);
	for (i = 0; i < 32; i++)
		if (a->cp2.CP2D.r[i] != b->cp2.CP2D.r[i]) fprintf(stderr, "cop2 %u interpreter %08x recompiler %08x\n", i, a->cp2.CP2D.r[i], b->cp2.CP2D.r[i]);
	for (w = 0; w < WINDOWS; w++)
		for (i = 0; i < win[w].size; i++)
			if (a->mem[w][i] != b->mem[w][i]) { fprintf(stderr, "window %u + %x: %02x %02x\n", w, i, a->mem[w][i], b->mem[w][i]); break; }
	abort();
}

static void set_registers(psxRegisters *r, unsigned use)
{
	/* RAM, scratchpad, across the end of RAM, mirrors, the page of the code */
	static const uint32_t bases[] = { 0x80060100, 0x1f800180, 0x801fff80, 0xa0060100, 0x80050f00, 0x00060100, 0x1f800180, 0x80060200 };
	for (unsigned i = 1; i < 25; i++) r->GPR.r[i] = rnd(4) ? (rnd(65536) << 16 | rnd(65536)) : rnd(9) - 4;
	r->GPR.r[P0] = bases[(use + rnd(2)) % 8];
	r->GPR.r[P1] = bases[(use + rnd(3)) % 8] + 0x40;
	r->GPR.r[PU] = bases[(use + rnd(2)) % 8] + (use < 2 ? 0 : rnd(4));
	r->GPR.r[LOOP] = 1 + rnd(4);
	r->GPR.r[29] = 0x801ffff0;
	r->GPR.r[30] = 0x12345678;
	r->GPR.r[31] = STOP;
	r->GPR.r[32] = rnd(65536);
	r->GPR.r[33] = rnd(65536);
}

/* A trap leaves the old value in a destination that is also an operand. */
static void overflows(psxRegisters r)
{
	static const uint32_t progs[][2] = {
		{ 0x21080001, 0x7fffffff }, { 0x2108ffff, 0x80000000 }, /* addi t0,t0,+-1 */
		{ 0x010c4020, 0x7fffffff }, { 0x01884020, 0x7fffffff }, /* add t0,t0,t4 / t0,t4,t0 */
		{ 0x010c4022, 0x80000000 }, { 0x01a84022, 0x00000001 }, /* sub t0,t0,t4 / t0,t5,t0 */
	};
	uint32_t *mem = (uint32_t *)(r.ptrs.psxM + (START & 0x1fffff)), *handler = (uint32_t *)(r.ptrs.psxM + 0x80);
	for (unsigned c = 0; c < sizeof(progs) / sizeof(progs[0]); c++) {
		uint32_t gpr[2][34];
		for (int interp = 0; interp < 2; interp++) {
			for (unsigned i = 1; i < 32; i++) r.GPR.r[i] = i * 0x01010101;
			r.GPR.r[8] = progs[c][1]; r.GPR.r[12] = 1; r.GPR.r[13] = 0x80000000; r.GPR.r[31] = STOP;
			mem[0] = itype(13, 10, 0, 0x55); mem[1] = progs[c][0]; mem[2] = 31u << 21 | 8; mem[3] = 0;
			handler[0] = 31u << 21 | 8; handler[1] = 0;
			r.CP0.n.SR = 0x40000000; r.pc = START;
			psxRegs = r;
			psxCpu = interp ? &psxInt : &psxRec;
			new_dynarec_clear_full();
			psxCpu->Notify(R3000ACPU_NOTIFY_AFTER_LOAD, NULL);
			psxCpu->ExecuteBlock(&psxRegs, EXEC_CALLER_BOOT);
			psxCpu->Notify(R3000ACPU_NOTIFY_BEFORE_SAVE, NULL);
			memcpy(gpr[interp], psxRegs.GPR.r, sizeof(gpr[0]));
			if (((psxRegs.CP0.n.Cause >> 2) & 31) != 12) { fprintf(stderr, "case %u did not trap\n", c); abort(); }
		}
		if (memcmp(gpr[0], gpr[1], sizeof(gpr[0]))) { fprintf(stderr, "overflow case %u: t0 %08x, interpreter %08x\n", c, gpr[0][8], gpr[1][8]); abort(); }
	}
	puts("6 trapping adds into their own operand: registers at the exception like the interpreter");
}

/* Every pair of these through DIV and DIVU: zero divisors, 0x80000000 / -1 and
 * quotients of 0, 1, 31 and 32 bits. */
static void divide_edges(psxRegisters r)
{
	static const uint32_t v[] = { 0, 1, 2, 3, 7, 0xffff, 0x10000, 0x10001, 0x55555555, 0x7ffffffe, 0x7fffffff, 0x80000000, 0x80000001, 0xaaaaaaaa, 0xffff0000, 0xfffffffd, 0xfffffffe, 0xffffffff };
	enum { V = sizeof(v) / sizeof(v[0]) };
	static const uint32_t prog[] = { 0x0085001a, 0, 0x00001012, 0x00001810, 0, 0, 0x0085001b, 0, 0x00004012, 0x00004810, 31u << 21 | 8, 0 };
	memcpy(r.ptrs.psxM + (START & 0x1fffff), prog, sizeof(prog));
	new_dynarec_clear_full();
	for (unsigned n = 0; n < V * V; n++) {
		psxGPRRegs gpr[2];
		for (int interp = 0; interp < 2; interp++) {
			R3000Acpu *cpu = interp ? &psxInt : &psxRec;
			for (unsigned i = 1; i < 34; i++) r.GPR.r[i] = i * 0x01010101;
			r.GPR.r[4] = v[n / V]; r.GPR.r[5] = v[n % V]; r.GPR.r[31] = STOP; r.pc = START;
			psxRegs = r;
			psxCpu = cpu;
			cpu->Notify(R3000ACPU_NOTIFY_AFTER_LOAD, NULL);
			cpu->ExecuteBlock(&psxRegs, EXEC_CALLER_BOOT);
			cpu->Notify(R3000ACPU_NOTIFY_BEFORE_SAVE, NULL);
			gpr[interp] = psxRegs.GPR;
		}
		if (memcmp(&gpr[0], &gpr[1], sizeof(gpr[0]))) {
			fprintf(stderr, "case %08x / %08x: signed %08x rest %08x, unsigned %08x rest %08x; interpreter %08x %08x %08x %08x\n", v[n / V], v[n % V],
				gpr[0].r[2], gpr[0].r[3], gpr[0].r[8], gpr[0].r[9], gpr[1].r[2], gpr[1].r[3], gpr[1].r[8], gpr[1].r[9]);
			abort();
		}
	}
	printf("%u divisions at the edges, signed and unsigned, like the interpreter\n", 2 * V * V);
}

/* A pointer comes out of memory in halves or whole and is used at once, one
 * and two instructions later: still the old one, or the new one? Both point
 * to words of their own, and nothing after the use hides what it read. */
static void loaded_pointers(psxRegisters r)
{
	enum { R = 8, S = 9 };
	static const uint32_t bases[] = { 0x80060100, 0x1f800100, 0xa0060100 };
	static const uint8_t loads[][2] = { { 0x26, 0x22 }, { 0x22, 0x26 }, { 0x26, 0 }, { 0x22, 0 }, { 0x23, 0 } }, uses[][2] = { { 0x23, 0 }, { 0x26, 0 }, { 0x22, 0 }, { 0x26, 0x22 } };
	unsigned n = 0;
	for (unsigned l = 0; l < 5; l++) for (unsigned u = 0; u < 4; u++) for (unsigned distance = 0; distance < 3; distance++) for (unsigned grouped = 0; grouped < 2; grouped++) {
		len = 0;
		if (grouped) { op(itype(0x23, 10, P0, 12)); op(itype(0x23, 11, P0, 20)); } /* plain accesses through the same pointer */
		for (unsigned k = 0; k < 2 && loads[l][k]; k++) op(itype(loads[l][k], R, P0, loads[l][k] == 0x22 ? 7 : 4));
		for (unsigned k = 0; k < distance; k++) op(0);
		for (unsigned k = 0; k < 2 && uses[u][k]; k++) op(itype(uses[u][k], S, R, uses[u][k] == 0x22 ? 11 : 8));
		op(31u << 21 | 8); op(0);
		memcpy(r.ptrs.psxM + (START & 0x1fffff), code, len * 4);
		new_dynarec_clear_full();
		for (unsigned b = 0; b < 3; b++, n++) { /* the first one compiles, the others use the block again */
			uint8_t *mem = (uint8_t *)(b == 1 ? r.ptrs.psxH : r.ptrs.psxM) + (bases[b] & (b == 1 ? 0x3ff : 0x1fffff));
			psxGPRRegs gpr[2];
			for (unsigned i = 0; i < 0x80; i += 4) *(uint32_t *)(mem + i) = 0x5a000000 + b * 0x10000 + i;
			*(uint32_t *)(mem + 4) = bases[b] + 0x40;
			for (int interp = 0; interp < 2; interp++) {
				R3000Acpu *cpu = interp ? &psxInt : &psxRec;
				for (unsigned i = 1; i < 34; i++) r.GPR.r[i] = i * 0x01010101;
				r.GPR.r[P0] = r.GPR.r[R] = bases[b]; r.GPR.r[31] = STOP; r.pc = START;
				psxRegs = r;
				psxCpu = cpu;
				cpu->Notify(R3000ACPU_NOTIFY_AFTER_LOAD, NULL);
				cpu->ExecuteBlock(&psxRegs, EXEC_CALLER_BOOT);
				cpu->Notify(R3000ACPU_NOTIFY_BEFORE_SAVE, NULL);
				gpr[interp] = psxRegs.GPR;
			}
			if (memcmp(&gpr[0], &gpr[1], sizeof(gpr[0]))) {
				fprintf(stderr, "case load %u use %u distance %u grouped %u at %08x: pointer %08x word %08x, interpreter %08x %08x\n", l, u, distance, grouped, bases[b], gpr[0].r[R], gpr[0].r[S], gpr[1].r[R], gpr[1].r[S]);
				abort();
			}
		}
	}
	printf("%u uses of a pointer just loaded: the old or the new one like the interpreter\n", n);
}

void dynarec_microtest(void)
{
	static struct result want, got;
	uint64_t cycles = 14695981039346656037ull, unused = 0;
	unsigned runs = 0;
	ndrc_g.hacks = ndrc_g.hacks_pergame = 0;
	psxRegisters start = psxRegs;
	start.cycle = start.subCycle = start.stop = start.branching = start.branchSeen = start.interrupt = 0;
	start.dloadReg[0] = start.dloadReg[1] = 0;
	start.gteBusyCycle = start.muldivBusyCycle = 0;
	start.CP0.n.SR = start.CP0.n.Cause = 0;
	start.next_interupt = 0x10000000;
	for (unsigned i = 0; i < 20; i++) start.event_cycles[i] = 0x10000000;
	overflows(start);
	start.CP0.n.SR = 0x40000000; /* COP2 usable, no interrupts */
	divide_edges(start);
	loaded_pointers(start);
	for (unsigned program = 0; program < PROGRAMS; program++) {
		build();
		memcpy(start.ptrs.psxM + (START & 0x1fffff), code, len * 4);
		start.pc = START;
		new_dynarec_clear_full();
		for (unsigned use = 0; use < 8; use++) {
			set_registers(&start, use);
			psxInt.Notify(R3000ACPU_NOTIFY_AFTER_LOAD, NULL);
			run(&start, INTERPRETER, &want, &unused);
			psxInt.Notify(R3000ACPU_NOTIFY_BEFORE_SAVE, NULL);
			psxRec.Notify(R3000ACPU_NOTIFY_AFTER_LOAD, NULL);
			run(&start, ONE_GO, &got, &cycles);
			compare("one go", program, use, &want, &got);
			run(&start, STOPS, &got, &cycles);
			compare("stopping at every cycle check", program, use, &want, &got);
			psxRec.Notify(R3000ACPU_NOTIFY_BEFORE_SAVE, NULL);
			runs += 2;
		}
	}
	if (getenv("PATTERNS_PRINT"))
		printf("cycle digest %016llx\n", (unsigned long long)cycles);
	else if (cycles != CYCLES) {
		fprintf(stderr, "guest timing changed: cycle digest %016llx\n", (unsigned long long)cycles);
		abort();
	}
	printf("PASS: %u programs, %u recompiler runs (reused blocks, eight sets of pointers, stops at every cycle check): registers and memory like the interpreter, guest cycles unchanged\n", PROGRAMS, runs);
}
