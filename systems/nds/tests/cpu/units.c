/* Hand-derived tests of the ARM interpreter for what the random comparison skips: branches and interworking,
 * exceptions and banking, the PSR rules, unaligned accesses, load/store multiple corner cases, the differences
 * between ARMv4T and ARMv5TE, coprocessor and halt hooks. The expected values come from the architecture manual and
 * GBATEK, not from another emulator. GPL-2.0-or-later. */
#include <stdio.h>
#include "arm_cpu.h"
#include "testbus.h"

static int checks, failures;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define CODE 0x8000u
#define RAM 0x02000000u
typedef struct { test_bus bus; bb_arm cpu; } rig;
static rig R;
static unsigned cp_writes, cp_reads, swi_hits;
static uint32_t cp_last_value, swi_last;

static bool cp_read(void *x, unsigned cp, unsigned op1, unsigned crn, unsigned crm, unsigned op2, uint32_t *v)
{
	(void)x; (void)op1;
	if (cp != 15) return false;
	cp_reads++;
	*v = 0xC0DE0000u | crn << 8 | crm << 4 | op2;
	return true;
}
static bool cp_write(void *x, unsigned cp, unsigned op1, unsigned crn, unsigned crm, unsigned op2, uint32_t v)
{
	(void)x; (void)op1;
	if (cp != 15) return false;
	cp_writes++;
	cp_last_value = v;
	return crn == 7 && crm == 0 && op2 == 4 ? (R.cpu.halted = true) : true;
}
static bool swi_hle(void *x, bb_arm *c, uint32_t comment)
{
	(void)x; (void)c;
	swi_hits++;
	swi_last = comment;
	return comment == 0x77;
}

static void setup(bb_arm_arch arch, bool coprocessor, bool hle)
{
	tb_free(&R.bus);
	memset(&R, 0, sizeof(R));
	tb_add(&R.bus, 0, 0x10000);
	tb_add(&R.bus, RAM, 0x10000);
	bb_arm_bus b = tb_bus(&R.bus);
	if (coprocessor) { b.cp_read = cp_read; b.cp_write = cp_write; }
	if (hle) b.swi = swi_hle;
	bb_arm_init(&R.cpu, arch, &b);
	bb_arm_set_cpsr(&R.cpu, BB_MODE_SYS);
	R.cpu.r[15] = CODE;
	cp_writes = cp_reads = swi_hits = 0;
}
static void put32(uint32_t a, uint32_t v) { tb_put(&R.bus, a, 4, v); }
static void put16(uint32_t a, uint32_t v) { tb_put(&R.bus, a, 2, v); }
static void arm(uint32_t insn) { put32(R.cpu.r[15], insn); bb_arm_step(&R.cpu); }          /* run one ARM instruction at the PC */
static void thumb(uint32_t insn) { put16(R.cpu.r[15], insn); bb_arm_step(&R.cpu); }
static bb_arm *C(void) { return &R.cpu; }
static void to_thumb(void) { C()->cpsr |= BB_PSR_T; }

static void test_branches(void)
{
	setup(BB_ARM_V5TE, false, false);
	arm(0xEA000002);                     /* b +16 */
	CHECK(C()->r[15] == CODE + 16);
	setup(BB_ARM_V5TE, false, false);
	arm(0xEB000002);                     /* bl +16 */
	CHECK(C()->r[15] == CODE + 16 && C()->r[14] == CODE + 4);
	setup(BB_ARM_V5TE, false, false);
	arm(0xEAFFFFFE);                     /* b . : a branch to itself */
	CHECK(C()->r[15] == CODE);
	setup(BB_ARM_V5TE, false, false);
	C()->r[0] = 0x9001;
	arm(0xE12FFF10);                     /* bx r0: Thumb */
	CHECK(C()->r[15] == 0x9000 && (C()->cpsr & BB_PSR_T));
	C()->r[0] = 0xA000;
	thumb(0x4700);                       /* bx r0 from Thumb: ARM */
	CHECK(C()->r[15] == 0xA000 && !(C()->cpsr & BB_PSR_T));
	setup(BB_ARM_V5TE, false, false);
	C()->r[0] = 0x9001;
	arm(0xE12FFF30);                     /* blx r0 */
	CHECK(C()->r[15] == 0x9000 && (C()->cpsr & BB_PSR_T) && C()->r[14] == CODE + 4);
	setup(BB_ARM_V5TE, false, false);
	arm(0xFA000002);                     /* blx +16 (H = 0): to Thumb */
	CHECK(C()->r[15] == CODE + 8 + 8 && (C()->cpsr & BB_PSR_T) && C()->r[14] == CODE + 4);
	setup(BB_ARM_V5TE, false, false);
	arm(0xFB000002);                     /* blx with H = 1 adds two */
	CHECK(C()->r[15] == CODE + 8 + 8 + 2 && (C()->cpsr & BB_PSR_T));
	/* a data operation writing the PC never changes state */
	setup(BB_ARM_V5TE, false, false);
	C()->r[0] = 0x9001;
	arm(0xE1A0F000);                     /* mov pc, r0 */
	CHECK(C()->r[15] == 0x9000 && !(C()->cpsr & BB_PSR_T));
	/* a load into the PC: ARMv5 interworks, ARMv4T does not */
	setup(BB_ARM_V5TE, false, false);
	C()->r[0] = RAM; put32(RAM, 0x9001);
	arm(0xE590F000);                     /* ldr pc, [r0] */
	CHECK(C()->r[15] == 0x9000 && (C()->cpsr & BB_PSR_T));
	setup(BB_ARM_V4T, false, false);
	C()->r[0] = RAM; put32(RAM, 0x9001);
	arm(0xE590F000);
	CHECK(C()->r[15] == 0x9000 && !(C()->cpsr & BB_PSR_T));
	setup(BB_ARM_V5TE, false, false);
	C()->r[0] = RAM; put32(RAM, 0x9001);
	arm(0xE8908000);                     /* ldmia r0, {pc} */
	CHECK(C()->r[15] == 0x9000 && (C()->cpsr & BB_PSR_T));
	setup(BB_ARM_V4T, false, false);
	C()->r[0] = RAM; put32(RAM, 0x9001);
	arm(0xE8908000);
	CHECK(C()->r[15] == 0x9000 && !(C()->cpsr & BB_PSR_T));
	/* an ARMv4T "never" condition skips the instruction; ARMv4T has no BLX */
	setup(BB_ARM_V4T, false, false);
	arm(0xFA000002);
	CHECK(C()->r[15] == CODE + 4 && (C()->cpsr & BB_PSR_MODE) == BB_MODE_SYS);
	setup(BB_ARM_V4T, false, false);
	C()->r[0] = 0x9000;
	arm(0xE12FFF30);
	CHECK((C()->cpsr & BB_PSR_MODE) == BB_MODE_UND && C()->r[15] == 4);
}

static void test_thumb_branches(void)
{
	setup(BB_ARM_V5TE, false, false);
	to_thumb();
	thumb(0xF000); thumb(0xF880);        /* bl +0x100: prefix then suffix */
	CHECK(C()->r[15] == CODE + 4 + 0x100 && C()->r[14] == ((CODE + 4) | 1) && (C()->cpsr & BB_PSR_T));
	setup(BB_ARM_V5TE, false, false);
	to_thumb();
	thumb(0xF000); thumb(0xE880);        /* blx +0x100: to ARM state, word aligned */
	CHECK(C()->r[15] == ((CODE + 4 + 0x100) & ~3u) && !(C()->cpsr & BB_PSR_T) && C()->r[14] == ((CODE + 4) | 1));
	setup(BB_ARM_V4T, false, false);
	to_thumb();
	thumb(0xF000); thumb(0xE880);        /* no blx on ARMv4T */
	CHECK((C()->cpsr & BB_PSR_MODE) == BB_MODE_UND);
	setup(BB_ARM_V5TE, false, false);
	to_thumb();
	C()->r[0] = 0xA000;
	thumb(0x4780);                       /* blx r0 */
	CHECK(C()->r[15] == 0xA000 && !(C()->cpsr & BB_PSR_T) && C()->r[14] == ((CODE + 2) | 1));
	setup(BB_ARM_V5TE, false, false);
	to_thumb();
	thumb(0xD0FE);                       /* beq . with Z clear: not taken */
	CHECK(C()->r[15] == CODE + 2);
	C()->cpsr |= BB_PSR_Z;
	C()->r[15] = CODE;
	thumb(0xD0FE);                       /* taken: back to itself */
	CHECK(C()->r[15] == CODE);
	setup(BB_ARM_V5TE, false, false);
	to_thumb();
	thumb(0xE7FE);                       /* b . */
	CHECK(C()->r[15] == CODE);
	/* pop {pc}: ARMv5 selects the state from bit 0, ARMv4T stays in Thumb */
	setup(BB_ARM_V5TE, false, false);
	to_thumb();
	C()->r[13] = RAM; put32(RAM, 0x4000);
	thumb(0xBD00);
	CHECK(C()->r[15] == 0x4000 && !(C()->cpsr & BB_PSR_T) && C()->r[13] == RAM + 4);
	setup(BB_ARM_V4T, false, false);
	to_thumb();
	C()->r[13] = RAM; put32(RAM, 0x4001);
	thumb(0xBD00);
	CHECK(C()->r[15] == 0x4000 && (C()->cpsr & BB_PSR_T));
	/* push {lr}, then pop {r1} */
	setup(BB_ARM_V5TE, false, false);
	to_thumb();
	C()->r[13] = RAM + 0x100; C()->r[14] = 0x1234;
	thumb(0xB500);
	CHECK(C()->r[13] == RAM + 0xFC && tb_get(&R.bus, RAM + 0xFC, 4) == 0x1234);
	thumb(0xBC02);
	CHECK(C()->r[1] == 0x1234 && C()->r[13] == RAM + 0x100);
	/* ADD pc, r0 in Thumb reads the PC as the instruction address + 4 */
	setup(BB_ARM_V5TE, false, false);
	to_thumb();
	C()->r[1] = 0x20;
	thumb(0x4487);                       /* add pc, r0?  (0x4487 = add pc, r0) */
	CHECK((C()->r[15] & ~1u) == ((CODE + 4 + C()->r[0]) & ~1u));
	/* ldr r0,[pc,#4] uses the word-aligned PC */
	setup(BB_ARM_V5TE, false, false);
	to_thumb();
	C()->r[15] = CODE + 2;
	put32(CODE + 4 + 4, 0xCAFEF00D);     /* (CODE+2 + 4) & ~3 = CODE + 4, plus 4 */
	thumb(0x4801);
	CHECK(C()->r[0] == 0xCAFEF00D);
}

static void test_exceptions(void)
{
	setup(BB_ARM_V5TE, false, false);
	uint32_t cpsr = C()->cpsr;
	arm(0xEF000012);                     /* swi 0x12 */
	CHECK((C()->cpsr & BB_PSR_MODE) == BB_MODE_SVC && (C()->cpsr & BB_PSR_I) && !(C()->cpsr & BB_PSR_T));
	CHECK(C()->r[14] == CODE + 4 && C()->r[15] == 8 && C()->spsr[3] == cpsr);
	setup(BB_ARM_V5TE, false, false);
	to_thumb();
	thumb(0xDF05);                       /* Thumb swi: LR is the next halfword and the state becomes ARM */
	CHECK((C()->cpsr & BB_PSR_MODE) == BB_MODE_SVC && !(C()->cpsr & BB_PSR_T) && C()->r[14] == CODE + 2 && C()->r[15] == 8);
	CHECK(C()->spsr[3] & BB_PSR_T);
	setup(BB_ARM_V5TE, false, false);
	arm(0xE7F000F0);                     /* an undefined encoding */
	CHECK((C()->cpsr & BB_PSR_MODE) == BB_MODE_UND && C()->r[14] == CODE + 4 && C()->r[15] == 4);
	setup(BB_ARM_V5TE, false, false);
	C()->vector_base = 0xFFFF0000;       /* the ARM9's high vectors */
	arm(0xEF000000);
	CHECK(C()->r[15] == 0xFFFF0008);
	/* an SWI handled by the machine (HLE BIOS) takes no exception */
	setup(BB_ARM_V5TE, false, true);
	arm(0xEF000077);
	CHECK(swi_hits == 1 && swi_last == 0x77 && (C()->cpsr & BB_PSR_MODE) == BB_MODE_SYS && C()->r[15] == CODE + 4);
	arm(0xEF000011);                     /* not handled: the exception */
	CHECK(swi_hits == 2 && (C()->cpsr & BB_PSR_MODE) == BB_MODE_SVC);
	/* BKPT is a prefetch abort on ARMv5 and undefined on ARMv4T */
	setup(BB_ARM_V5TE, false, false);
	arm(0xE1200070);
	CHECK((C()->cpsr & BB_PSR_MODE) == BB_MODE_ABT && C()->r[15] == 0x0C);
	setup(BB_ARM_V4T, false, false);
	arm(0xE1200070);
	CHECK((C()->cpsr & BB_PSR_MODE) == BB_MODE_UND);
}

static void test_interrupts(void)
{
	setup(BB_ARM_V5TE, false, false);
	put32(0x18, 0xE25EF004);             /* subs pc, lr, #4 at the IRQ vector */
	put32(CODE, 0xE1A00000);
	put32(CODE + 4, 0xE1A00000);
	C()->cpsr &= ~BB_PSR_I;
	C()->irq_line = true;
	uint32_t before = C()->cpsr;
	bb_arm_step(C());                    /* takes the interrupt before the instruction at CODE */
	CHECK((C()->cpsr & BB_PSR_MODE) == BB_MODE_IRQ && (C()->cpsr & BB_PSR_I) && C()->r[15] == 0x18 && C()->r[14] == CODE + 4);
	CHECK(C()->spsr[2] == before);
	C()->irq_line = false;
	bb_arm_step(C());                    /* subs pc, lr, #4: back, with the CPSR restored */
	CHECK(C()->r[15] == CODE && C()->cpsr == before);
	/* masked: nothing happens */
	setup(BB_ARM_V5TE, false, false);
	put32(CODE, 0xE1A00000);
	C()->cpsr |= BB_PSR_I;
	C()->irq_line = true;
	bb_arm_step(C());
	CHECK((C()->cpsr & BB_PSR_MODE) == BB_MODE_SYS && C()->r[15] == CODE + 4);
	/* FIQ: banked R8-R12, F masks it, vector 0x1C */
	setup(BB_ARM_V5TE, false, false);
	for (int i = 8; i < 13; i++) C()->r[i] = 0x100 + i;
	C()->cpsr &= ~(BB_PSR_I | BB_PSR_F);
	C()->fiq_line = true;
	bb_arm_step(C());
	CHECK((C()->cpsr & BB_PSR_MODE) == BB_MODE_FIQ && C()->r[15] == 0x1C && C()->r[8] == 0 && (C()->cpsr & BB_PSR_F));
	C()->r[8] = 0xF18;
	bb_arm_set_cpsr(C(), BB_MODE_SYS);
	CHECK(C()->r[8] == 0x108 && C()->r[12] == 0x10C);
	bb_arm_set_cpsr(C(), BB_MODE_FIQ);
	CHECK(C()->r[8] == 0xF18);
	/* a halted core wakes on an interrupt line even when it is masked, and does nothing before */
	setup(BB_ARM_V5TE, false, false);
	put32(CODE, 0xE1A00000);
	C()->halted = true;
	CHECK(bb_arm_step(C()) == 0 && C()->r[15] == CODE);
	C()->cpsr |= BB_PSR_I;
	C()->irq_line = true;
	bb_arm_step(C());
	CHECK(!C()->halted && C()->r[15] == CODE + 4);
}

static void test_banking_and_psr(void)
{
	setup(BB_ARM_V5TE, false, false);
	C()->r[13] = 0x1111; C()->r[14] = 0x2222;
	arm(0xE321F013);                     /* msr cpsr_c, #0x13: SVC */
	CHECK((C()->cpsr & BB_PSR_MODE) == BB_MODE_SVC && C()->r[13] == 0 && C()->r[14] == 0);
	C()->r[13] = 0x3333;
	arm(0xE321F01F);                     /* back to system mode */
	CHECK(C()->r[13] == 0x1111 && C()->r[14] == 0x2222);
	arm(0xE321F013);
	CHECK(C()->r[13] == 0x3333);
	/* user mode writes only the flags; the T bit cannot be written by MSR */
	setup(BB_ARM_V5TE, false, false);
	bb_arm_set_cpsr(C(), BB_MODE_USR);
	arm(0xE321F013);
	CHECK((C()->cpsr & BB_PSR_MODE) == BB_MODE_USR);
	arm(0xE328F20F);                     /* msr cpsr_f, #0xF0000000 */
	CHECK((C()->cpsr & 0xF8000000u) == 0xF0000000u);
	setup(BB_ARM_V5TE, false, false);
	arm(0xE321F033);                     /* msr cpsr_c, #0x33: tries to set T with SVC mode */
	CHECK(!(C()->cpsr & BB_PSR_T) && (C()->cpsr & BB_PSR_MODE) == BB_MODE_SVC);
	/* the Q flag exists on ARMv5E only */
	setup(BB_ARM_V5TE, false, false);
	C()->cpsr &= ~BB_PSR_Q;
	arm(0xE328F4F8);                     /* msr cpsr_f, #0xF8000000 */
	CHECK((C()->cpsr & 0xF8000000u) == 0xF8000000u);
	setup(BB_ARM_V4T, false, false);
	arm(0xE328F4F8);
	CHECK((C()->cpsr & 0xF8000000u) == 0xF0000000u);
	/* MRS CPSR and SPSR; SPSR in system mode reads the CPSR */
	setup(BB_ARM_V5TE, false, false);
	C()->cpsr |= BB_PSR_N;
	arm(0xE10F0000);
	CHECK(C()->r[0] == C()->cpsr);
	arm(0xE14F1000);                     /* mrs r1, spsr */
	CHECK(C()->r[1] == C()->cpsr);
	/* movs pc, lr in SVC mode restores the CPSR from the SPSR (mode and flags) */
	setup(BB_ARM_V5TE, false, false);
	C()->cpsr |= BB_PSR_Z;
	uint32_t saved = C()->cpsr;
	arm(0xEF000000);                     /* swi: SVC mode, spsr = saved */
	C()->r[15] = CODE + 0x100;
	arm(0xE1B0F00E);                     /* movs pc, lr */
	CHECK(C()->cpsr == saved && C()->r[15] == CODE + 4);
	/* ldmfd sp!, {r0, pc}^ restores the CPSR too */
	setup(BB_ARM_V5TE, false, false);
	saved = C()->cpsr;
	arm(0xEF000000);
	C()->r[13] = RAM; put32(RAM, 0x11); put32(RAM + 4, CODE + 0x40);
	C()->r[15] = CODE + 0x100;
	arm(0xE8FD8001);
	CHECK(C()->r[0] == 0x11 && C()->r[15] == CODE + 0x40 && C()->cpsr == saved);
	/* stm ^ stores the user registers */
	setup(BB_ARM_V5TE, false, false);
	C()->r[13] = 0xAAAA; C()->r[14] = 0xBBBB;
	bb_arm_set_cpsr(C(), BB_MODE_IRQ);
	C()->r[13] = 0xCCCC; C()->r[14] = 0xDDDD;
	C()->r[0] = RAM;
	arm(0xE8C06000);                     /* stmia r0, {r13, r14}^ */
	CHECK(tb_get(&R.bus, RAM, 4) == 0xAAAA && tb_get(&R.bus, RAM + 4, 4) == 0xBBBB);
}

static void test_memory_semantics(void)
{
	for (int v5 = 0; v5 < 2; v5++) {
		setup(v5 ? BB_ARM_V5TE : BB_ARM_V4T, false, false);
		C()->r[0] = RAM;
		put32(RAM, 0x44332211);
		put32(RAM + 4, 0x88776655);
		arm(0xE5901001);                 /* ldr r1, [r0, #1]: rotated right by 8 */
		CHECK(C()->r[1] == 0x11443322);
		arm(0xE5901002);
		CHECK(C()->r[1] == 0x22114433);
		arm(0xE1D010B1);                 /* ldrh r1, [r0, #1]: ARMv4T rotates, ARMv5 reads the aligned halfword */
		CHECK(C()->r[1] == (v5 ? 0x00002211u : 0x11000022u));
		put32(RAM, 0x44338011);
		arm(0xE1D010F1);                 /* ldrsh r1, [r0, #1]: ARMv4T behaves as ldrsb of the odd byte */
		CHECK(C()->r[1] == (v5 ? 0x00008011u | 0xFFFF0000u : 0x00000080u | 0xFFFFFF00u));
		arm(0xE1D010D1);                 /* ldrsb r1, [r0, #1] */
		CHECK(C()->r[1] == 0xFFFFFF80);
		C()->r[1] = 0xAABBCCDD;
		arm(0xE1C010B1);                 /* strh r1, [r0, #1]: stored at the aligned address */
		CHECK(tb_get(&R.bus, RAM, 2) == 0xCCDD);
		C()->r[1] = 0x01020304;
		arm(0xE5801003);                 /* str r1, [r0, #3]: aligned down */
		CHECK(tb_get(&R.bus, RAM, 4) == 0x01020304);
		put32(RAM, 0x44332211);
		C()->r[2] = 0xAABBCCDD;
		C()->r[0] = RAM + 1;
		arm(0xE1001092);                 /* swp r1, r2, [r0 = RAM + 1]: the read rotates, the write is aligned */
		CHECK(C()->r[1] == 0x11443322 && tb_get(&R.bus, RAM, 4) == 0xAABBCCDD);
		/* a stored PC is the instruction address + 12 */
		setup(v5 ? BB_ARM_V5TE : BB_ARM_V4T, false, false);
		C()->r[0] = RAM;
		arm(0xE580F000);                 /* str pc, [r0] */
		CHECK(tb_get(&R.bus, RAM, 4) == CODE + 12);
		arm(0xE8808000u);                /* stmia r0, {pc} */
		CHECK(tb_get(&R.bus, RAM, 4) == CODE + 4 + 12);
		/* a register-specified shift reads the PC as the instruction address + 12 */
		C()->r[1] = 0; C()->r[2] = 0;
		arm(0xE08F0211);                 /* add r0, pc, r1, lsl r2 */
		CHECK(C()->r[0] == CODE + 8 + 12);
		arm(0xE08F0001);                 /* add r0, pc, r1: + 8 */
		CHECK(C()->r[0] == CODE + 12 + 8);
	}
}

static void test_block_transfer_corners(void)
{
	for (int v5 = 0; v5 < 2; v5++) {
		bb_arm_arch a = v5 ? BB_ARM_V5TE : BB_ARM_V4T;
		/* stm with write back and the base in the list: old base if it is the first register; otherwise new on ARMv4T, old on ARMv5 */
		setup(a, false, false);
		C()->r[0] = RAM; C()->r[1] = 0x1111;
		arm(0xE8A00003);                 /* stmia r0!, {r0, r1} */
		CHECK(tb_get(&R.bus, RAM, 4) == RAM && C()->r[0] == RAM + 8);
		setup(a, false, false);
		C()->r[0] = 0x2222; C()->r[1] = RAM;
		arm(0xE8A10003);                 /* stmia r1!, {r0, r1} */
		CHECK(tb_get(&R.bus, RAM + 4, 4) == (v5 ? RAM : RAM + 8) && C()->r[1] == RAM + 8);
		/* ldm with write back and the base in the list */
		setup(a, false, false);
		C()->r[0] = RAM; put32(RAM, 0xAAA0); put32(RAM + 4, 0xAAA1);
		arm(0xE8B00003);                 /* ldmia r0!, {r0, r1}: base not last */
		CHECK(C()->r[1] == 0xAAA1 && C()->r[0] == (v5 ? RAM + 8 : 0xAAA0));
		setup(a, false, false);
		C()->r[1] = RAM; put32(RAM, 0xBBB0); put32(RAM + 4, 0xBBB1);
		arm(0xE8B10003);                 /* ldmia r1!, {r0, r1}: base last: the loaded value stays */
		CHECK(C()->r[1] == 0xBBB1 && C()->r[0] == 0xBBB0);
		/* an empty list: the base still moves by 0x40; ARMv4T transfers the PC */
		setup(a, false, false);
		C()->r[0] = RAM + 0x100; put32(RAM + 0x100, CODE + 0x40);
		arm(0xE8B00000);                 /* ldmia r0!, {} */
		CHECK(C()->r[0] == RAM + 0x140);
		CHECK(v5 ? C()->r[15] == CODE + 4 : C()->r[15] == CODE + 0x40);
		setup(a, false, false);
		C()->r[0] = RAM + 0x100;
		arm(0xE8A00000);                 /* stmia r0!, {} */
		CHECK(C()->r[0] == RAM + 0x140);
		CHECK(v5 ? tb_get(&R.bus, RAM + 0x100, 4) == 0 : tb_get(&R.bus, RAM + 0x100, 4) == CODE + 12);
		setup(a, false, false);
		C()->r[0] = RAM + 0x100;
		arm(0xE9200000);                 /* stmdb r0!, {} */
		CHECK(C()->r[0] == RAM + 0xC0);
		if (!v5) CHECK(tb_get(&R.bus, RAM + 0xC0, 4) == CODE + 12);
		/* Thumb stmia with an empty list stores the PC + 6 on ARMv4T and moves the base by 0x40 */
		setup(a, false, false);
		to_thumb();
		C()->r[0] = RAM + 0x100;
		thumb(0xC000);
		CHECK(C()->r[0] == RAM + 0x140);
		if (!v5) CHECK(tb_get(&R.bus, RAM + 0x100, 4) == CODE + 6);
	}
	/* addresses of a block transfer are word aligned and nothing is rotated */
	setup(BB_ARM_V5TE, false, false);
	put32(RAM, 0x01020304); put32(RAM + 4, 0x05060708);
	C()->r[0] = RAM + 1;
	arm(0xE8900006);                     /* ldmia r0, {r1, r2} */
	CHECK(C()->r[1] == 0x01020304 && C()->r[2] == 0x05060708);
	/* all four addressing modes */
	setup(BB_ARM_V5TE, false, false);
	C()->r[0] = RAM + 0x100; C()->r[1] = 0xA1; C()->r[2] = 0xA2;
	arm(0xE9800006);                     /* stmib r0, {r1, r2} */
	CHECK(tb_get(&R.bus, RAM + 0x104, 4) == 0xA1 && tb_get(&R.bus, RAM + 0x108, 4) == 0xA2);
	arm(0xE8000000 | 0x00800000 * 0 | 0x00000006); /* stmda r0, {r1, r2} */
	CHECK(tb_get(&R.bus, RAM + 0xFC, 4) == 0xA1 && tb_get(&R.bus, RAM + 0x100, 4) == 0xA2);
	arm(0xE9000006);                     /* stmdb r0, {r1, r2} */
	CHECK(tb_get(&R.bus, RAM + 0xF8, 4) == 0xA1 && tb_get(&R.bus, RAM + 0xFC, 4) == 0xA2);
}

static void test_arm_versions(void)
{
	static const uint32_t v5_only[] = {
		0xE16F0F11,   /* clz r0, r1 */
		0xE1020051,   /* qadd r0, r1, r2 */
		0xE1600281,   /* smulbb r0, r1, r2 */
		0xE1C020D0,   /* ldrd r2, [r0] */
		0xE1C020F0,   /* strd r2, [r0] */
	};
	for (unsigned i = 0; i < sizeof(v5_only) / sizeof(*v5_only); i++) {
		setup(BB_ARM_V4T, false, false);
		arm(v5_only[i]);
		CHECK((C()->cpsr & BB_PSR_MODE) == BB_MODE_UND && C()->r[14] == CODE + 4);
		setup(BB_ARM_V5TE, false, false);
		C()->r[0] = RAM;
		arm(v5_only[i]);
		CHECK((C()->cpsr & BB_PSR_MODE) == BB_MODE_SYS);
	}
	setup(BB_ARM_V5TE, false, false);
	arm(0xF5D0F000);                     /* pld [r0]: a hint */
	CHECK(C()->r[15] == CODE + 4 && (C()->cpsr & BB_PSR_MODE) == BB_MODE_SYS);
	/* known values */
	setup(BB_ARM_V5TE, false, false);
	C()->r[1] = 0;
	arm(0xE16F0F11);
	CHECK(C()->r[0] == 32);
	C()->r[1] = 0x00010000;
	arm(0xE16F0F11);
	CHECK(C()->r[0] == 15);
	C()->r[1] = 0x7FFFFFFF; C()->r[2] = 1;
	arm(0xE1020051);                     /* qadd saturates and sets Q */
	CHECK(C()->r[0] == 0x7FFFFFFF && (C()->cpsr & BB_PSR_Q));
	/* an odd register pair is undefined for ldrd */
	setup(BB_ARM_V5TE, false, false);
	arm(0xE1C030D0);                     /* ldrd r3, [r0] */
	CHECK((C()->cpsr & BB_PSR_MODE) == BB_MODE_UND);
}

static void test_coprocessor(void)
{
	setup(BB_ARM_V5TE, true, false);
	C()->r[0] = 0x55;
	arm(0xEE070F90);                     /* mcr p15, 0, r0, c7, c0, 4: wait for interrupt */
	CHECK(cp_writes == 1 && cp_last_value == 0x55 && C()->halted);
	C()->halted = false;
	arm(0xEE171F10 | 0x00000000);        /* mrc p15, 0, r1, c7, c0, 0 */
	CHECK(cp_reads == 1 && C()->r[1] == 0xC0DE0700u);
	arm(0xEE10FF10);                     /* mrc p15, 0, pc, c0, c0, 0: the top four bits go to the flags */
	CHECK((C()->cpsr & 0xF0000000u) == 0xC0000000u && C()->r[15] == CODE + 12);
	arm(0xEE000E10);                     /* mcr p14: no such coprocessor */
	CHECK((C()->cpsr & BB_PSR_MODE) == BB_MODE_UND);
	setup(BB_ARM_V4T, false, false);
	arm(0xEE070F90);                     /* the ARM7 has no coprocessors */
	CHECK((C()->cpsr & BB_PSR_MODE) == BB_MODE_UND);
	setup(BB_ARM_V5TE, true, false);
	arm(0xEC100000);                     /* ldc: not supported */
	CHECK((C()->cpsr & BB_PSR_MODE) == BB_MODE_UND);
}

static void test_conditions(void)
{
	/* every condition against every flag combination, with mov r0, #1 as the instruction */
	for (unsigned cond = 0; cond < 15; cond++) {
		for (unsigned nzcv = 0; nzcv < 16; nzcv++) {
			setup(BB_ARM_V5TE, false, false);
			bool n = nzcv & 8, z = nzcv & 4, cf = nzcv & 2, v = nzcv & 1, pass;
			switch (cond) {
			case 0: pass = z; break;
			case 1: pass = !z; break;
			case 2: pass = cf; break;
			case 3: pass = !cf; break;
			case 4: pass = n; break;
			case 5: pass = !n; break;
			case 6: pass = v; break;
			case 7: pass = !v; break;
			case 8: pass = cf && !z; break;
			case 9: pass = !cf || z; break;
			case 10: pass = n == v; break;
			case 11: pass = n != v; break;
			case 12: pass = !z && n == v; break;
			case 13: pass = z || n != v; break;
			default: pass = true; break;
			}
			C()->cpsr = (C()->cpsr & 0x0FFFFFFFu) | nzcv << 28;
			arm(cond << 28 | 0x03A00001);
			CHECK((C()->r[0] == 1) == pass && C()->r[15] == CODE + 4);
		}
	}
}

int main(void)
{
	test_branches();
	test_thumb_branches();
	test_exceptions();
	test_interrupts();
	test_banking_and_psr();
	test_memory_semantics();
	test_block_transfer_corners();
	test_arm_versions();
	test_coprocessor();
	test_conditions();
	tb_free(&R.bus);
	printf("cpu units: %d checks, %d failures\n", checks, failures);
	return failures ? 1 : 0;
}
