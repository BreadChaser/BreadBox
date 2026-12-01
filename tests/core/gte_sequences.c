/* Emitted GTE guest sequences whose results depend on recompiler routing,
 * register liveness, GTE stall accounting and where an exception or interrupt
 * lands. Each scenario runs through the production dynarec until it returns;
 * its guest-visible outcome must equal the one recorded from trunk:
 * pc, cycle, GTE busy cycle, all GPRs, all CP2 registers and EPC/Cause/SR where
 * it stopped, and what an exception handler then reads (FLAG, IR1, IR3).
 * gte_sequences.golden.h holds one digest per (GTE op, shape) over its four
 * register sets; regenerate it with GTE_SEQ_PRINT=1 on a trunk build, and
 * compare two builds sequence by sequence with GTE_SEQ_VERBOSE=1.
 *
 * Ops: all 256 MVMVA selector combinations (sf, mx, v, cv, lm), DPCS, INTPL,
 * NCDS and DPCT with both sf and lm, AVSZ3 and AVSZ4. Register sets: zero, small, random, and
 * random with a cv=0/1 translation that overflows (the ARM parts' C fallback).
 * Shapes are listed in shape_program(); in the last one FLAG is dead after the op,
 * so the recompiler runs its flagless version and every IR, MAC and colour it writes stays visible;
 * its IR0 and far colours sit where IR and colour saturate for some inputs and not others. Interrupts are real: a pending VBlank
 * delivered by the recompiler's own interrupt check (cc_interrupt) at the
 * first or second check point, or by an MTC0 that enables it.
 * Independently of the golden file, an MVMVA with the rotation or light matrix
 * (the ARM route) must take exactly the cycles of the same MVMVA with the
 * colour matrix (the C handler path): GTE timing does not depend on mx. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libpcsxcore/r3000a.h"
#include "libpcsxcore/psxmem.h"
#include "libpcsxcore/new_dynarec/new_dynarec.h"

#define START 0x80050000
#define STOP 0x80070000
#define HANDLER 0x80000080
#define RETURN 0x03e00008
#define RTPT 0x4a080030
#define ADDI_T1_T0_1 0x21090001    /* t0 = 0x7fffffff: overflow exception */
#define CFC2_T2_FLAG 0x484af800
#define MFC2_T3_IR1 0x480b4800
#define MFC2_T4_IR3 0x480c5800
#define MFC2_T2_ORGB 0x480ae800
#define MFC2_T4_IRGB 0x480ce000
#define BEQ_SKIP1 0x10000001       /* beq zero, zero, +1: target is two words on */
#define MTC0_T5_SR 0x408d6000      /* t5 = 0x40000401: enables the pending interrupt */
#define CTC2_ZERO_FLAG 0x48c0f800  /* FLAG = 0: the op before it runs its flagless version */
#define SHAPES 14
#define MAX_OPS 276

static uint64_t fnv(uint64_t h, const void *p, size_t n)
{
	const uint8_t *b = p;
	while (n--) h = (h ^ *b++) * 1099511628211ull;
	return h;
}

struct outcome {
	uint32_t pc, cycle, busy, epc, cause, sr, handler_pc, pad;
	uint64_t gpr, cp2, handler;
};

/* Runs until the code returns to STOP; one ExecuteBlock ends at each interrupt
 * check. irq_at = n raises a pending VBlank before the n-th ExecuteBlock. */
static void run_to(int *steps, unsigned irq_at, int stop_at_handler)
{
	for (; *steps < 8 && psxRegs.pc != STOP && !(stop_at_handler && psxRegs.pc == HANDLER); ++*steps) {
		if (irq_at == (unsigned)*steps + 1)
			psxHu32ref(0x1070) = 1;
		psxCpu->ExecuteBlock(&psxRegs, EXEC_CALLER_BOOT);
		psxCpu->Notify(R3000ACPU_NOTIFY_BEFORE_SAVE, NULL);
	}
}

static struct outcome run(psxRegisters initial, const uint32_t *prog, size_t words, unsigned irq_at)
{
	static const uint32_t handler_code[] = { CFC2_T2_FLAG, MFC2_T3_IR1, 0, MFC2_T4_IR3, 0, RETURN, 0 };
	uint32_t *code = (void *)(initial.ptrs.psxM + (START & 0x1fffff));
	uint32_t *handler = (void *)(initial.ptrs.psxM + (HANDLER & 0x1fffff));
	struct outcome o = { 0 };
	int steps = 0;
	memcpy(code, prog, words * 4);
	memcpy(handler, handler_code, sizeof(handler_code));
	initial.pc = START;
	psxRegs = initial;
	psxHu32ref(0x1070) = 0;
	psxHu32ref(0x1074) = 1;
	psxCpu = &psxRec;
	new_dynarec_clear_full();
	psxCpu->Notify(R3000ACPU_NOTIFY_AFTER_LOAD, NULL);
	run_to(&steps, irq_at, 1);
	o.pc = psxRegs.pc; o.cycle = psxRegs.cycle; o.busy = psxRegs.gteBusyCycle;
	o.epc = psxRegs.CP0.n.EPC; o.cause = psxRegs.CP0.n.Cause; o.sr = psxRegs.CP0.n.SR;
	o.gpr = fnv(14695981039346656037ull, &psxRegs.GPR, sizeof(psxRegs.GPR));
	o.cp2 = fnv(14695981039346656037ull, &psxRegs.CP2, sizeof(psxRegs.CP2));
	if (psxRegs.pc == HANDLER) {   /* exception or interrupt: the handler reads FLAG and IR */
		steps = 0;
		run_to(&steps, 0, 0);
		o.handler_pc = psxRegs.pc;
		o.handler = fnv(14695981039346656037ull, &psxRegs.GPR, sizeof(psxRegs.GPR));
	}
	psxHu32ref(0x1070) = psxHu32ref(0x1074) = 0;
	return o;
}

/* The guest code for one shape; returns the word count and the interrupt point. */
static size_t shape_program(unsigned shape, uint32_t op, uint32_t *prog, unsigned *irq_at, uint32_t *sr)
{
	size_t w = 0;
	*irq_at = 0;
	*sr = 0x40000000;
	switch (shape) {
	case 0: prog[w++] = RTPT; prog[w++] = op; break;                             /* stall after RTPT */
	case 1: prog[w++] = op; prog[w++] = 0; break;                                /* busy GTE at entry */
	case 2: prog[w++] = op; prog[w++] = ADDI_T1_T0_1; prog[w++] = op; break;     /* exception between ops */
	case 3: prog[w++] = op; prog[w++] = MFC2_T2_ORGB; prog[w++] = 0; prog[w++] = op; break;  /* ORGB read */
	case 4: prog[w++] = op; prog[w++] = CFC2_T2_FLAG; prog[w++] = 0; prog[w++] = op; break;  /* FLAG read */
	case 5: prog[w++] = op; prog[w++] = MFC2_T3_IR1; prog[w++] = 0;               /* direct and packed IR */
		prog[w++] = MFC2_T4_IRGB; prog[w++] = 0; prog[w++] = op; break;
	case 6: prog[w++] = op; prog[w++] = BEQ_SKIP1; prog[w++] = ADDI_T1_T0_1;      /* exception in a delay slot */
		prog[w++] = op; break;
	case 7: prog[w++] = RTPT; prog[w++] = BEQ_SKIP1; prog[w++] = 0; prog[w++] = op; break;  /* across a branch */
	case 8: prog[w++] = BEQ_SKIP1; prog[w++] = op; prog[w++] = op; break;          /* op in a delay slot */
	case 9: case 10:                                                               /* interrupt at a check */
		prog[w++] = op; prog[w++] = BEQ_SKIP1; prog[w++] = 0; prog[w++] = op;
		*irq_at = shape - 8; *sr = 0x40000401; break;
	case 11: prog[w++] = op; prog[w++] = MTC0_T5_SR; prog[w++] = op;              /* interrupt at an MTC0 */
		*irq_at = 1; *sr = 0x40000400; break;
	case 12: prog[w++] = BEQ_SKIP1; prog[w++] = op; prog[w++] = op;               /* interrupt after a delay-slot op */
		*irq_at = 1; *sr = 0x40000401; break;
	case 13: prog[w++] = op; prog[w++] = CTC2_ZERO_FLAG; break;                  /* flagless op, results kept */
	}
	prog[w++] = RETURN; prog[w++] = 0;
	return w;
}

#include "gte_sequences.golden.h"

static uint32_t rng = 0x5eed1234;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; return rng ^= rng << 5; }

void dynarec_microtest(void)
{
	ndrc_g.hacks = ndrc_g.hacks_pergame = 0;
	psxRegisters base = psxRegs;
	memset(&base.CP2, 0, sizeof(base.CP2));
	base.GPR.r[31] = STOP;
	base.GPR.r[8] = 0x7fffffff;
	base.GPR.r[13] = 0x40000401;
	base.cycle = base.subCycle = base.stop = base.branching = base.branchSeen = base.interrupt = 0;
	base.dloadReg[0] = base.dloadReg[1] = 0;
	base.CP0.n.EPC = base.CP0.n.Cause = 0;
	base.gteBusyCycle = base.muldivBusyCycle = 0;
	base.next_interupt = 0x10000000;
	for (unsigned r = 0; r < 20; r++) base.event_cycles[r] = 0x10000000;

	uint32_t ops[MAX_OPS]; unsigned nops = 0;
	for (unsigned sf = 0; sf < 2; sf++)
		for (unsigned mx = 0; mx < 4; mx++)
			for (unsigned v = 0; v < 4; v++)
				for (unsigned cv = 0; cv < 4; cv++)
					for (unsigned lm = 0; lm < 2; lm++)
						ops[nops++] = 0x4a000012 | sf << 19 | mx << 17 | v << 15 | cv << 13 | lm << 10;
	for (unsigned sf = 0; sf < 2; sf++)
		for (unsigned lm = 0; lm < 2; lm++) {
			ops[nops++] = 0x4a000010 | sf << 19 | lm << 10;   /* DPCS */
			ops[nops++] = 0x4a000011 | sf << 19 | lm << 10;   /* INTPL */
			ops[nops++] = 0x4a000013 | sf << 19 | lm << 10;   /* NCDS */
			ops[nops++] = 0x4a00002a | sf << 19 | lm << 10;   /* DPCT */
		}
	ops[nops++] = 0x4b58002d;   /* AVSZ3 */
	ops[nops++] = 0x4b68002e;   /* AVSZ4 */

	static struct { uint32_t pc, cycle, busy, epc; } timing[MAX_OPS][SHAPES][4];
	unsigned n = 0, rows = 0, failures = 0;
	int print = getenv("GTE_SEQ_PRINT") != NULL, verbose = getenv("GTE_SEQ_VERBOSE") != NULL;
	for (unsigned k = 0; k < nops; k++)
		for (unsigned shape = 0; shape < SHAPES; shape++) {
			uint64_t digest = 14695981039346656037ull;
			for (unsigned regset = 0; regset < 4; regset++) {
				psxRegisters init = base;
				rng = 0x5eed1234 ^ (k * 977 + shape * 31 + regset);
				for (unsigned r = 0; r < 32; r++) {
					init.CP2D.r[r] = regset == 0 ? 0 : rnd() >> (regset == 1 ? 18 : 0);
					init.CP2C.r[r] = regset == 0 ? 0 : rnd() >> (regset == 1 ? 18 : 0);
				}
				init.CP2D.r[0] = 0x1000; init.CP2C.r[16] = 0x100;   /* Vx=4096, LR1=256 */
				init.CP2D.r[8] = 0x2000; init.CP2C.r[21] = 0x7fff;  /* IR0, RFC */
				init.CP2D.r[9] = 0x12340001; init.CP2C.r[31] = 0x81000000;
				if (regset == 3) {   /* TRX and RBK where MAC can overflow */
					init.CP2C.r[5] = 0x7fffffff;
					init.CP2C.r[13] = 0x80000000;
				}
				if (shape == SHAPES - 1 && regset) {   /* IR0 and far colours where IR and colour saturate in part */
					init.CP2D.r[8] = regset == 1 ? 0x1000 : regset == 2 ? 0x0800 : 0x1800;
					for (unsigned c = 21; c < 24; c++)
						init.CP2C.r[c] = (int32_t)(rnd() % 0x6000) - 0x3000;
				}
				init.gteBusyCycle = shape == 1 ? 10 : 0;
				uint32_t prog[12], sr; unsigned irq_at;
				size_t w = shape_program(shape, ops[k], prog, &irq_at, &sr);
				init.CP0.n.SR = sr;
				struct outcome o = run(init, prog, w, irq_at);
				digest = fnv(digest, &o, sizeof(o));
				timing[k][shape][regset].pc = o.pc; timing[k][shape][regset].cycle = o.cycle;
				timing[k][shape][regset].busy = o.busy; timing[k][shape][regset].epc = o.epc;
				if (verbose)
					printf("op %08x shape %2u regs %u: pc %08x cycle %u busy %u epc %08x cause %08x sr %08x "
					       "gpr %016llx cp2 %016llx handler %08x %016llx\n", ops[k], shape, regset, o.pc, o.cycle,
					       o.busy, o.epc, o.cause, o.sr, (unsigned long long)o.gpr, (unsigned long long)o.cp2,
					       o.handler_pc, (unsigned long long)o.handler);
				n++;
			}
			if (print)
				printf("0x%016llxull,%s", (unsigned long long)digest, rows % 4 == 3 ? "\n" : " ");
			else if (rows >= sizeof(golden) / sizeof(*golden) || golden[rows] != digest) {
				if (failures++ < 16)
					fprintf(stderr, "FAIL op %08x shape %u differs from trunk (GTE_SEQ_VERBOSE=1 on both builds)\n",
					        ops[k], shape);
			}
			rows++;
		}
	if (print) return;
	unsigned timing_checked = 0, timing_failures = 0;
	for (unsigned k = 0; k < 256; k++) {   /* MVMVA index: sf, mx, v, cv, lm */
		unsigned mx = (ops[k] >> 17) & 3, cv = (ops[k] >> 13) & 3;
		if (mx > 1 || cv == 2)
			continue;
		unsigned colour = k + (2 - mx) * 32;
		for (unsigned shape = 0; shape < SHAPES; shape++)
			for (unsigned regset = 0; regset < 4; regset++, timing_checked++)
				if (memcmp(&timing[k][shape][regset], &timing[colour][shape][regset], sizeof(timing[0][0][0]))
				    && timing_failures++ < 8)
					fprintf(stderr, "FAIL op %08x shape %u regs %u: cycle %u busy %u, colour matrix %u %u\n", ops[k],
					        shape, regset, timing[k][shape][regset].cycle, timing[k][shape][regset].busy,
					        timing[colour][shape][regset].cycle, timing[colour][shape][regset].busy);
	}
	printf("%s: %u rotation/light MVMVA sequences timed like the colour matrix, %u differ\n",
	       timing_failures ? "FAIL" : "PASS", timing_checked, timing_failures);
	printf("%s: %u emitted GTE sequences (%u op/shape groups) against trunk's outcomes, %u groups differ\n",
	       failures ? "FAIL" : "PASS", n, rows, failures);
	fflush(stdout);
	if (failures || timing_failures) abort();
}
