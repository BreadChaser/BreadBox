/* ARM interpreter for the Nintendo DS processors: ARM946E-S (ARMv5TE) and ARM7TDMI (ARMv4T).
 * GPL-2.0-or-later. Written from the ARM Architecture Reference Manual and GBATEK (see systems/nds/PROVENANCE.md).
 * No SDK headers: the core is tested natively on the host. It is the reference for the block recompiler. */
#ifndef BB_NDS_ARM_CPU_H
#define BB_NDS_ARM_CPU_H
#include <stdbool.h>
#include <stdint.h>

typedef enum { BB_ARM_V4T, BB_ARM_V5TE } bb_arm_arch;   /* ARM7TDMI, ARM946E-S */

enum {   /* CPSR bits */
	BB_PSR_N = 1u << 31, BB_PSR_Z = 1u << 30, BB_PSR_C = 1u << 29, BB_PSR_V = 1u << 28, BB_PSR_Q = 1u << 27,
	BB_PSR_I = 1u << 7, BB_PSR_F = 1u << 6, BB_PSR_T = 1u << 5, BB_PSR_MODE = 0x1Fu
};
enum { BB_MODE_USR = 0x10, BB_MODE_FIQ = 0x11, BB_MODE_IRQ = 0x12, BB_MODE_SVC = 0x13,
       BB_MODE_ABT = 0x17, BB_MODE_UND = 0x1B, BB_MODE_SYS = 0x1F };
enum { BB_VEC_RESET = 0x00, BB_VEC_UND = 0x04, BB_VEC_SWI = 0x08, BB_VEC_PABT = 0x0C, BB_VEC_DABT = 0x10,
       BB_VEC_IRQ = 0x18, BB_VEC_FIQ = 0x1C };

typedef struct bb_arm bb_arm;

/* The memory and coprocessor side. Addresses reaching a read/write hook are aligned to the access size; the core does
 * the rotation of unaligned loads itself. Hooks must not call back into the core. */
typedef struct {
	void *ctx;
	uint32_t (*fetch32)(void *ctx, uint32_t addr);
	uint16_t (*fetch16)(void *ctx, uint32_t addr);
	uint32_t (*read32)(void *ctx, uint32_t addr);
	uint16_t (*read16)(void *ctx, uint32_t addr);
	uint8_t (*read8)(void *ctx, uint32_t addr);
	void (*write32)(void *ctx, uint32_t addr, uint32_t value);
	void (*write16)(void *ctx, uint32_t addr, uint16_t value);
	void (*write8)(void *ctx, uint32_t addr, uint8_t value);
	/* MRC / MCR. Return false for "no such coprocessor register": the core raises the undefined-instruction exception.
	 * NULL: no coprocessors (the ARM7). */
	bool (*cp_read)(void *ctx, unsigned cp, unsigned op1, unsigned crn, unsigned crm, unsigned op2, uint32_t *value);
	bool (*cp_write)(void *ctx, unsigned cp, unsigned op1, unsigned crn, unsigned crm, unsigned op2, uint32_t value);
	/* SWI. Return true when the call was handled (the BIOS replaced by code): execution goes on after the SWI.
	 * NULL or false: the SWI exception is taken. */
	bool (*swi)(void *ctx, bb_arm *cpu, uint32_t comment);
} bb_arm_bus;

struct bb_arm {
	bb_arm_arch arch;
	bb_arm_bus bus;
	uint32_t r[16];     /* the registers of the current mode. Between instructions r[15] is the address of the next
	                     * instruction to fetch; during one it is the architectural value (that address + 8, or + 4 in Thumb) */
	uint32_t cpsr;
	uint32_t spsr[6];   /* by bank: 1 FIQ, 2 IRQ, 3 SVC, 4 ABT, 5 UND */
	uint32_t usr_r8_12[5], fiq_r8_12[5];
	uint32_t bank_r13_14[6][2];   /* by bank; bank 0 is user and system */
	uint32_t vector_base;         /* 0 or 0xFFFF0000 */
	bool irq_line, fiq_line;      /* level inputs, tested between instructions */
	bool halted;                  /* set by the machine (BIOS halt, CP15 wait for interrupt); cleared by an interrupt line */
	bool branched;                /* internal: the instruction wrote the PC */
	bool yield_req;               /* scheduler resync request (timer/IPC/mapping I/O write) */
	uint64_t instructions;
	uint64_t cycles;              /* placeholder timing: one per instruction plus one per memory access and taken branch */
};

void bb_arm_init(bb_arm *cpu, bb_arm_arch arch, const bb_arm_bus *bus);
void bb_arm_reset(bb_arm *cpu);                              /* SVC mode, IRQ and FIQ masked, ARM state, PC at the vector base */
void bb_arm_set_pc(bb_arm *cpu, uint32_t address);           /* follows the T bit for alignment */
void bb_arm_set_cpsr(bb_arm *cpu, uint32_t value);           /* full write with register banking: for the machine and the tests */
/* One instruction, or the entry of a pending interrupt. A halted core does nothing and returns 0. Returns the cycles used. */
unsigned bb_arm_step(bb_arm *cpu);
/* Steps until at least `cycles` have passed or the core halts. Returns the cycles used. */
uint64_t bb_arm_run(bb_arm *cpu, uint64_t cycles);
/* Exception entry (also used by the machine for aborts). `return_address` goes to r14. */
void bb_arm_exception(bb_arm *cpu, unsigned mode, unsigned vector, uint32_t return_address);
uint32_t bb_arm_user_reg(const bb_arm *cpu, unsigned index);   /* register i as seen from user mode */
#endif
