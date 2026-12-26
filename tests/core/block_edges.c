/* Recompiled blocks at their own edges, compared with the interpreter:
 * - a delay slot that other code jumps to: what the recompiler learned on the
 *   way to one copy of it (GTE registers already sign extended) must not hold
 *   for whoever enters it later, nor for the code emitted behind that copy;
 * - straight code as long as a block may get, made of accesses with the most
 *   slow paths: it has to fit the recompiler's tables or be cut;
 * - where it is cut: never so that code jumping to a slot goes on outside, and
 *   without moving a guest cycle if there is a branch to cut behind;
 * - constants that the generated code loads: at most 4,095 bytes away from the
 *   load, and a block where one gets farther away is compiled again.
 * Each case runs in its own child, so a crash is a failure and not the end. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "libpcsxcore/r3000a.h"
#include "libpcsxcore/new_dynarec/new_dynarec.h"
#include "libpcsxcore/new_dynarec/linkage_offsets.h"

#define CODE 0x80060000u
#define ENTRY 0x80068000u
#define DATA 0x80050000u
#define STOP 0x80001000u /* the recompiler leaves its code here (HLE return address) */
#define I(o, rs, rt, imm) ((uint32_t)(o) << 26 | (rs) << 21 | (rt) << 16 | ((imm) & 0xffff))
#define J(vaddr) (0x08000000u | ((vaddr) >> 2 & 0x3ffffff))
#define B(o, rs, rt, from, to) I(o, rs, rt, (int)(to) - (int)(from) - 1)
#define MTC2(rt, rd) (0x48800000u | (rt) << 16 | (rd) << 11)
#define MFC2(rt, rd) (0x48000000u | (rt) << 16 | (rd) << 11)
#define SWC2(rt, rs, imm) I(0x3a, rs, rt, imm)
#define ADDU(rd, rs, rt) ((rs) << 21 | (rt) << 16 | (rd) << 11 | 0x21)
#define JR_RA 0x03e00008u
enum { A0 = 4, A1, A2, A3, T0, T1, T2 };
void new_dyna_start(void *context);

static psxRegisters base;
static uint8_t *ram;
static uint32_t *at(uint32_t vaddr) { return (uint32_t *)(ram + (vaddr & 0x1ffffc)); }
static void put(uint32_t vaddr, const uint32_t *words, unsigned n) { memcpy(at(vaddr), words, n * 4); }

struct call { uint32_t pc, a0, a1, a2, a3, t0, t1; };
struct seen { psxGPRRegs gpr; uint8_t data[0x4000]; uint32_t cycles; /* of the last call */ };

/* the calls one after the other, in blocks compiled on the way */
static void run(R3000Acpu *cpu, const struct call *calls, unsigned n, struct seen *out)
{
	psxRegs = base;
	psxCpu = cpu;
	if (cpu == &psxRec) new_dynarec_clear_full();
	for (unsigned i = 0; i < 0x4000; i += 4) at(DATA + i)[0] = i * 0x01020305u;
	cpu->Notify(R3000ACPU_NOTIFY_AFTER_LOAD, NULL);
	for (unsigned c = 0; c < n; c++) {
		uint32_t *r = psxRegs.GPR.r;
		r[A0] = calls[c].a0; r[A1] = calls[c].a1; r[A2] = calls[c].a2; r[A3] = calls[c].a3; r[T0] = calls[c].t0; r[T1] = calls[c].t1;
		r[31] = STOP; psxRegs.pc = calls[c].pc; psxRegs.cycle = 0;
		for (unsigned k = 0; psxRegs.pc != STOP; k++) {
			if (k > 100000) { printf("  runaway at %08x\n", psxRegs.pc); exit(2); }
			if (cpu == &psxRec) new_dyna_start((char *)&psxRegs - LO_psxRegs);
			else cpu->ExecuteBlock(&psxRegs, EXEC_CALLER_BOOT);
		}
	}
	cpu->Notify(R3000ACPU_NOTIFY_BEFORE_SAVE, NULL);
	out->gpr = psxRegs.GPR;
	out->cycles = psxRegs.cycle;
	memcpy(out->data, at(DATA), sizeof(out->data));
}

static int same(const char *what, const struct call *calls, unsigned n)
{
	static struct seen want, got;
	run(&psxInt, calls, n, &want);
	run(&psxRec, calls, n, &got);
	for (unsigned i = 0; i < 34; i++)
		if (want.gpr.r[i] != got.gpr.r[i]) { printf("  %s: r%u %08x, interpreter %08x\n", what, i, got.gpr.r[i], want.gpr.r[i]); return 1; }
	for (unsigned i = 0; i < sizeof(want.data); i += 4)
		if (memcmp(want.data + i, got.data + i, 4)) {
			printf("  %s: data +%x %08x, interpreter %08x\n", what, i, *(uint32_t *)(got.data + i), *(uint32_t *)(want.data + i));
			return 1;
		}
	return 0;
}

/* bne a0,zero,far / slot: swc2 r,0(a2) / swc2 r,4(a2) / ... / back to slot.
 * The copy made for the way back is the one that other blocks find. */
static int slot_entered_from_outside(void)
{
	static const unsigned regs[] = { 1, 3, 5, 7, 8, 9, 10, 11, 16, 17, 18, 19 };
	int fail = 0;
	for (unsigned k = 0; k < sizeof(regs) / sizeof(regs[0]); k++)
		for (int jump = 0; jump < 2; jump++) {
			unsigned r = regs[k];
			const uint32_t cond[] = { B(5, A0, 0, 0, 0x400), SWC2(r, A2, 0), SWC2(r, A2, 4), I(9, A2, A2, 8), I(9, A1, A1, -1), B(7, A1, 0, 5, 1), 0, JR_RA, 0 };
			const uint32_t uncond[] = { B(5, A0, 0, 0, 0x400), SWC2(r, A2, 0), SWC2(r, A2, 4), I(9, A2, A2, 8), I(9, A1, A1, -1), B(4, A1, 0, 5, 9), 0, J(CODE + 4), 0, JR_RA, 0 };
			const uint32_t far[] = { JR_RA, 0 }, entry[] = { MTC2(T0, r), 0, 0, J(CODE + 4), 0 };
			const struct call calls[] = { { CODE, 1, 1, DATA, 0, 0x1234, 0 }, { ENTRY, 0, 3, DATA + 0x100, 0, 0x8001, 0 }, { ENTRY, 0, 2, DATA + 0x200, 0, 0x12347fff, 0 } };
			char what[48];
			put(CODE, jump ? uncond : cond, jump ? 11 : 9); put(CODE + 0x1000, far, 2); put(ENTRY, entry, 5);
			snprintf(what, sizeof(what), "GTE register %u, %s back", r, jump ? "jump" : "branch");
			fail |= same(what, calls, 3);
		}
	return fail;
}

/* The slot of a branch that also jumps into another slot: the code for "not
 * taken" follows the copy of that other slot, but does not come from it. */
static int code_behind_a_slot_copy(void)
{
	const uint32_t code[] = { B(5, A0, 0, 0, 0x400), SWC2(9, A2, 0), MTC2(T0, 9), 0, 0, B(5, T1, 0, 5, 1), MFC2(T1, 9), 0, I(0x2b, A2, T1, 16), JR_RA, 0 };
	const uint32_t far[] = { JR_RA, 0 };
	const struct call calls[] = { { CODE, 0, 0, DATA, 0, 0x8001, 0 } };
	put(CODE, code, 11); put(CODE + 0x1000, far, 2);
	return same("mfc2 in the slot", calls, 1);
}

/* The recompiler writes its constants out 8 KB too late, as if it had taken the
 * code in between for much shorter than it is: from some length on a block has to
 * be compiled again, once, with its constants in reach, and then does the same.
 * (No small block is known that needs this by itself: about ten searches found
 * none. It took a game's own code, with three unusual settings.) */
static int constants_too_late(const char *what, const struct call *calls, unsigned n)
{
	extern int ndrc_test_late_pool;
	extern unsigned ndrc_test_lost;
	int fail = 0;
	unsigned shortest = 0, most = 0;
	ndrc_test_late_pool = 8192;
	for (unsigned stores = 1; stores < 1900; stores += stores < 200 ? 1 : 97) {
		uint32_t *w = at(CODE);
		*w++ = I(0xf, 0, 1, DATA >> 16);
		for (unsigned i = 0; i < stores; i++) *w++ = I(0x2b, 1, i & 1 ? T0 : T1, i * 64 & 0x3fc0);
		*w++ = JR_RA; *w++ = 0;
		ndrc_test_lost = 0;
		fail |= same(what, calls, n);
		if (ndrc_test_lost && !shortest) shortest = stores;
		if (ndrc_test_lost > most) most = ndrc_test_lost;
	}
	printf("  %s: compiled again from %u stores on, at most %u time\n", what, shortest, most);
	return fail | !shortest | (most != 1);
}

/* in a child of its own: 1 if it fails or crashes */
static int apart(const char *what, int (*fn)(const char *what, const struct call *calls, unsigned n), const struct call *calls, unsigned n)
{
	int status = 0;
	fflush(stdout);
	pid_t pid = fork();
	if (pid == 0) { int r = fn(what, calls, n); fflush(stdout); _exit(r); }
	waitpid(pid, &status, 0);
	if (WIFSIGNALED(status)) printf("  %s: crashed\n", what);
	return status != 0;
}

static int long_block(void)
{
	static const struct { const char *name; uint32_t w[2]; unsigned per; } kinds[] = {
		{ "lwr", { I(0x26, A0, T0, 0), I(0x26, A0, T1, 0) }, 1 }, { "lwl", { I(0x22, A0, T0, 3), I(0x22, A0, T1, 3) }, 1 },
		{ "swr", { I(0x2e, A0, T0, 0), I(0x2e, A0, T1, 8) }, 1 }, { "swl", { I(0x2a, A0, T0, 3), I(0x2a, A0, T1, 11) }, 1 },
		{ "lw", { I(0x23, A0, T0, 0), ADDU(A0, A0, A3) }, 2 }, { "sw", { I(0x2b, A0, T0, 0), ADDU(A0, A0, A3) }, 2 },
		{ "sw, two pointers", { I(0x2b, A0, T0, 0), I(0x2b, A2, T1, 0) }, 1 }, { "sh, two pointers", { I(0x29, A0, T0, 0), I(0x29, A2, T1, 0) }, 1 },
	};
	static const unsigned lengths[] = { 340, 700, 1025, 1500, 2040 };
	int fail = 0;
	for (unsigned k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++)
		for (unsigned l = 0; l < sizeof(lengths) / sizeof(lengths[0]); l++) {
			unsigned n = lengths[l];
			/* compiled for one memory, used again with others and another position */
			const struct call calls[] = { { CODE, DATA, 0, DATA + 0x800, 4, 0x11223344, 0x55667788 }, { CODE, 0x1f800100, 0, DATA + 0x900, 0, 0xa1b2c3d4, 1 },
				{ CODE, DATA + (kinds[k].per == 1 && k < 4 ? 0x41 : 0x40), 0, 0x1f800200, 0, 0x99aabbcc, 2 }, { CODE, 0xa0000000u + (DATA & 0x1fffff) + 0x80, 0, DATA + 0x980, 0, 3, 4 } };
			char what[64];
			for (unsigned i = 0; i < n; i++) at(CODE + i * 4)[0] = kinds[k].w[i & 1];
			at(CODE + n * 4)[0] = JR_RA; at(CODE + n * 4 + 4)[0] = 0;
			snprintf(what, sizeof(what), "%s x %u", kinds[k].name, n);
			fail |= apart(what, same, calls, 4);
		}
	return fail;
}

static int constants_in_reach(void)
{
	extern int ndrc_test_literal(unsigned distance);
	static const struct { unsigned distance; int want; } edge[] = { { 0, 1 }, { 4088, 1 }, { 4092, 1 }, { 4096, 0 }, { 4100, 0 } };
	const struct call call = { CODE, 0, 0, 0, 0, 0x01020304, 0x05060708 };
	int fail = apart("constants written too late", constants_too_late, &call, 1);
	for (unsigned i = 0; i < sizeof(edge) / sizeof(edge[0]); i++) {
		int got = ndrc_test_literal(edge[i].distance);
		if (got != edge[i].want) { printf("  constant %u bytes away: %d instead of %d (1 loaded, 0 refused, -1 wrong)\n", edge[i].distance, got, edge[i].want); fail = 1; }
	}
	return fail;
}

/* So many loads that they have to be cut after 1,024 at the latest, with two
 * branches there: the first one jumps to the slot of the second. */
static int cut_near_a_slot(void)
{
	static const struct { const char *name; uint32_t slot; } kinds[] = { { "nop", 0 }, { "sw", I(0x2b, A0, T1, 0x40) }, { "lwr", I(0x26, A0, T0, 4) }, { "avsz3", 0x4b58002d } };
	const uint32_t far[] = { JR_RA, 0 };
	int fail = 0;
	put(CODE + 0x4000, far, 2);
	for (unsigned k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++)
		for (unsigned gap = 0; gap < 2; gap++)
			for (unsigned first = 1017; first < 1023; first++) {
				unsigned second = first + 2 + gap;
				const struct call calls[] = { { CODE, DATA, 0, 0, 0, 1, 2 }, { CODE, DATA + 0x100, 1, 0, 0, 3, 4 }, { CODE, DATA + 0x200, 0, 1, 0, 5, 6 }, { CODE, 0x1f800100, 1, 1, 0, 7, 8 } };
				char what[64];
				for (unsigned i = 0; i < 2044; i++) at(CODE + i * 4)[0] = I(0x26, A0, i & 1 ? T1 : T0, i & 0x7c);
				at(CODE + 2044 * 4)[0] = JR_RA; at(CODE + 2045 * 4)[0] = 0;
				at(CODE + first * 4)[0] = B(5, A1, 0, first, second + 1); at(CODE + first * 4 + 4)[0] = kinds[k].slot;
				at(CODE + second * 4)[0] = B(5, A2, 0, second, 0x1000); at(CODE + second * 4 + 4)[0] = kinds[k].slot;
				at(CODE + second * 4 + 8)[0] = I(9, A3, A3, 1); at(CODE + 1040 * 4)[0] = I(9, A3, A3, 16);
				snprintf(what, sizeof(what), "%s in the slots of %u and %u", kinds[k].name, first, second);
				fail |= apart(what, same, calls, 4);
			}
	return fail;
}

/* Loads, then equal pieces that each end in a branch: with twelve of them the
 * block has to be cut, and may take no other time than follows from the time
 * with four and with eight, which fit. The branch in the middle of a piece is
 * no place to cut: its slot is counted together with the word behind it. */
static int cut_keeps_time(void)
{
	static const uint32_t store[] = { I(0x2b, A0, T0, 0), I(0x2b, A2, T1, 0) };
	static const struct { const char *name; uint32_t slot, next; } middle[] = { { "no", 0, 0 }, { "sw", I(0x2b, A0, T0, 0), I(0x2b, A0, T0, 0) }, { "avsz3", 0x4b58002d, SWC2(7, A0, 0) } };
	static const unsigned pieces[] = { 4, 8, 12 };
	static struct seen seen[3];
	const uint32_t far[] = { JR_RA, 0 };
	int fail = 0;
	put(CODE + 0x4000, far, 2);
	for (unsigned c = 0; c < 6 * 4; c++) {
		unsigned taken = c & 1, m = c / 2 % 3, size = 95 + c / 6;
		const struct call calls[] = { { CODE, DATA, taken, DATA + 0x100, 0, 1, 2 } };
		for (unsigned p = 0; p < 3; p++) {
			unsigned n = 0;
			for (; n < 2044 - 12 * size; n++) at(CODE + n * 4)[0] = I(0x26, A0, T2, 0);
			for (unsigned k = 0; k < pieces[p]; k++, n += size) {
				uint32_t *w = at(CODE + n * 4);
				for (unsigned i = 0; i < size; i++) w[i] = store[i & 1];
				w[size - 2] = B(5, A1, 0, n + size - 2, taken ? n + size : 0x1000); w[size - 1] = I(0x26, A0, T2, 0);
				if (m) { w[20] = B(5, A1, 0, n + 20, taken ? n + 22 : 0x1000); w[21] = middle[m].slot; w[22] = middle[m].next; }
			}
			at(CODE + n * 4)[0] = JR_RA; at(CODE + n * 4 + 4)[0] = 0;
			run(&psxRec, calls, 1, &seen[p]);
		}
		uint32_t want = 2 * seen[1].cycles - seen[0].cycles;
		if (seen[2].cycles != want) { printf("  12 x %u, %s slot in the middle, %staken: %u cycles instead of %u\n", size, middle[m].name, taken ? "" : "not ", seen[2].cycles, want); fail = 1; }
	}
	return fail;
}

static const struct { const char *name; int (*fn)(void); } cases[] = {
	{ "delay slot entered by another block", slot_entered_from_outside },
	{ "code behind the copy of a delay slot", code_behind_a_slot_copy },
	{ "blocks with the most slow paths", long_block },
	{ "constants in reach of the code that loads them", constants_in_reach },
	{ "blocks cut near a slot others jump to", cut_near_a_slot },
	{ "the guest's time in blocks that are cut", cut_keeps_time },
};

void dynarec_microtest(void)
{
	ndrc_g.hacks = ndrc_g.hacks_pergame = 0;
	base = psxRegs;
	base.GPR.r[0] = 0;
	base.cycle = base.subCycle = base.stop = base.branching = base.branchSeen = base.interrupt = 0;
	base.dloadReg[0] = base.dloadReg[1] = 0;
	base.gteBusyCycle = base.muldivBusyCycle = 0;
	base.CP0.n.SR = 0x40000000; /* COP2 usable, no interrupts */
	base.next_interupt = 0x10000000;
	for (unsigned i = 0; i < 20; i++) base.event_cycles[i] = 0x10000000;
	ram = base.ptrs.psxM;
	unsigned failed = 0, n = sizeof(cases) / sizeof(cases[0]);
	for (unsigned c = 0; c < n; c++) {
		fflush(stdout);
		pid_t pid = fork();
		if (pid == 0) { int r = cases[c].fn(); fflush(stdout); _exit(r); }
		int status = 0;
		waitpid(pid, &status, 0);
		int ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
		printf("%s %s%s\n", ok ? "PASS" : "FAIL", cases[c].name, WIFSIGNALED(status) ? " (crashed)" : "");
		failed += !ok;
	}
	printf("block_edges: %u/%u cases pass\n", n - failed, n);
	fflush(stdout);
	if (failed) exit(1);
}
