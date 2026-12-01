/* A write before a branch whose delay slot raises an exception must stay
 * visible to the handler, even if the block overwrites that register after
 * the branch (the interpreter and DuckStation execute it; the recompiler's
 * liveness pass deleted it as dead). Each program faults in a delay slot (or,
 * as a control, outside one); all GPRs at the exception must equal the
 * interpreter's, except the faulting instruction's destination t1 (an
 * overflowing ADD/ADDI's destination write-back is a separate fix). The rule
 * also keeps such writes on the normal path: the recompiler may emit extra
 * register writes before a slot that never faults. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libpcsxcore/r3000a.h"
#include "libpcsxcore/new_dynarec/new_dynarec.h"

#define START 0x80050000
#define STOP 0x80070000
#define ORI(rt, imm) (0x34000000 | (rt) << 16 | (imm))
#define ADDI(rt, rs, imm) (0x20000000 | (rs) << 21 | (rt) << 16 | ((imm) & 0xffff))
#define ADD(rd, rs, rt) (0x00000020 | (rs) << 21 | (rt) << 16 | (rd) << 11)

static void run(psxRegisters base, const uint32_t *prog, size_t n, int interp, uint32_t gpr[32])
{
	uint32_t *code = (void *)(base.ptrs.psxM + (START & 0x1fffff));
	uint32_t *handler = (void *)(base.ptrs.psxM + 0x80);
	static const uint32_t handler_code[] = { 0x03e00008, 0 };   /* jr ra */
	memset(code, 0, 64);
	memcpy(code, prog, n * 4);
	memcpy(handler, handler_code, sizeof(handler_code));
	base.pc = START;
	psxRegs = base;
	psxCpu = interp ? &psxInt : &psxRec;
	if (!interp)
		new_dynarec_clear_full();
	psxCpu->Notify(R3000ACPU_NOTIFY_AFTER_LOAD, NULL);
	psxCpu->ExecuteBlock(&psxRegs, EXEC_CALLER_BOOT);
	psxCpu->Notify(R3000ACPU_NOTIFY_BEFORE_SAVE, NULL);
	memcpy(gpr, psxRegs.GPR.r, 32 * 4);
}

void dynarec_microtest(void)
{
	ndrc_g.hacks = ndrc_g.hacks_pergame = 0;
	psxRegisters base = psxRegs;
	for (int r = 0; r < 32; r++) base.GPR.r[r] = 0x01010101u * r;
	base.GPR.r[0] = 0;
	base.GPR.r[8] = 0x7fffffff; base.GPR.r[31] = STOP;
	base.GPR.r[12] = 1; base.GPR.r[13] = 0x80000000; base.GPR.r[29] = 0x80060000;   /* t4, t5, sp */
	base.cycle = base.subCycle = base.stop = base.branching = base.branchSeen = base.interrupt = 0;
	base.dloadReg[0] = base.dloadReg[1] = 0;
	base.CP0.n.SR = 0x40000000; base.CP0.n.EPC = base.CP0.n.Cause = 0;
	base.next_interupt = 0x10000000;
	for (unsigned r = 0; r < 20; r++) base.event_cycles[r] = 0x10000000;
	static const struct { const char *name; uint32_t prog[8]; size_t n; } cases[] = {
		{ "ORI t2; BEQ; ADDI ovf in slot; ORI t2", { ORI(10, 0x6666), 0x10000001, ADDI(9, 8, 1), ORI(10, 0x7777), 0x03e00008, 0 }, 6 },
		{ "ORI t2; BEQ; ADD ovf in slot; ORI t2", { ORI(10, 0x6666), 0x10000001, ADD(9, 8, 8), ORI(10, 0x7777), 0x03e00008, 0 }, 6 },
		{ "ORI t2,t3; J; ADDI ovf in slot; ORI t2,t3", { ORI(10, 0x6666), ORI(11, 0x1234), 0x08000000 | ((START + 16) >> 2 & 0x3ffffff), ADDI(9, 8, 1), ORI(10, 0x7777), ORI(11, 0x4321), 0x03e00008, 0 }, 8 },
		{ "control: ORI t2; ADDI ovf; ORI t2", { ORI(10, 0x6666), ADDI(9, 8, 1), ORI(10, 0x7777), 0x03e00008, 0 }, 5 },
#define SLOT(name, op) { "ORI t2; BEQ; " name " in slot; ORI t2", { ORI(10, 0x6666), 0x10000001, op, ORI(10, 0x7777), 0x03e00008, 0 }, 6 }
		/* the other faults a slot can raise (the review's fault classes). Without
		 * precise exceptions the recompiler checks alignment only for a misaligned
		 * offset, so the probes use one. */
		SLOT("SUB ovf", 0x01ac4822),          /* sub t1,t5,t4 */
		SLOT("LH sp+1 (misaligned)", 0x87a90001),
		SLOT("LHU sp+1 (misaligned)", 0x97a90001),
		SLOT("LW sp+1 (misaligned)", 0x8fa90001),
		SLOT("SH sp+1 (misaligned)", 0xa7a90001),
		SLOT("SW sp+1 (misaligned)", 0xafa90001),
		SLOT("LWC2 sp+1 (misaligned)", 0xcba00001),
		SLOT("SWC2 sp+1 (misaligned)", 0xeba00001),
		SLOT("SYSCALL", 0x0000000c),
		SLOT("BREAK", 0x0000000d),
		SLOT("reserved instruction", 0xfc000000),
	};
	unsigned failures = 0;
	for (unsigned c = 0; c < sizeof(cases) / sizeof(*cases); c++) {
		uint32_t rec[32], ref[32];
		run(base, cases[c].prog, cases[c].n, 0, rec);
		run(base, cases[c].prog, cases[c].n, 1, ref);
		for (int r = 1; r < 31; r++)
			if (r != 9 && rec[r] != ref[r]) {
				failures++;
				fprintf(stderr, "FAIL %s: r%d recompiler %08x, interpreter %08x\n", cases[c].name, r, rec[r], ref[r]);
			}
	}
	printf("%s: %u programs faulting in or outside a delay slot, registers written before the branch like the interpreter, %u differ\n",
	       failures ? "FAIL" : "PASS", (unsigned)(sizeof(cases) / sizeof(*cases)), failures);
	fflush(stdout);
	if (failures) abort();
}
