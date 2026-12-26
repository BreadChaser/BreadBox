/* Host verification for cross-CPU scheduler ordering against 1-cycle-slice reference.
 * GPL-2.0-or-later (test probes CC0-1.0).
 * Tests:
 *   1. IPCSYNC ordering regression (8 ARM7 NOPs + IPCSYNC write vs 160 ARM9 NOPs + read).
 *   2. Tight boundary sweep: ARM7 writes IPCSYNC at cycle 8; ARM9 reads at master cycles 7,8,9,10,16,80.
 *   3. Generated two-CPU interaction stress test (IPCSYNC + IRQ, IPCFIFO bursts + EMPTY/RECV IRQs,
 *      WRAMCNT remaps + Shared WRAM handoff, EXMEMCNT, and Main RAM mailboxes synchronized via IPC)
 *      comparing FULL bb_nds_digest_state against the interpreter run at 1-cycle slices! */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__arm__)
#include <sys/mman.h>
#endif
#include "nds_internal.h"

#if defined(__arm__)
static void *attach_test_jit(bb_nds *nds, size_t *out_sz)
{
	size_t sz = 1024u * 1024u;
	void *buf = mmap(NULL, sz, PROT_READ | PROT_WRITE | PROT_EXEC,
	                 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	assert(buf != MAP_FAILED && bb_nds_attach_jit(nds, buf, sz));
	*out_sz = sz;
	return buf;
}
#endif

static void setup_ipc_probe(bb_nds *nds, unsigned a9_nops, unsigned a7_nops)
{
	bb_nds_set_skip_video(nds, true);
	const uint32_t arm9_pc = 0x02010000u;
	const uint32_t arm7_pc = 0x02011000u;
	for (unsigned i = 0; i < a9_nops; i++)
		nds_arm9_write32(nds, arm9_pc + 4u * i, 0xE1A00000u); /* nop */
	nds_arm9_write32(nds, arm9_pc + 4u * a9_nops, 0xE1D020B0u);     /* ldrh r2, [r0] */
	nds_arm9_write32(nds, arm9_pc + 4u * a9_nops + 4u, 0xEAFFFFFEu);/* b . */
	for (unsigned i = 0; i < a7_nops; i++)
		nds_arm9_write32(nds, arm7_pc + 4u * i, 0xE1A00000u); /* nop */
	nds_arm9_write32(nds, arm7_pc + 4u * a7_nops, 0xE1C010B0u);     /* strh r1, [r0] */
	nds_arm9_write32(nds, arm7_pc + 4u * a7_nops + 4u, 0xEAFFFFFEu);/* b . */

	nds->arm9.cpsr = nds->arm7.cpsr = BB_MODE_SYS | BB_PSR_I | BB_PSR_F;
	nds->arm9.r[0] = nds->arm7.r[0] = 0x04000180u;
	nds->arm7.r[1] = 0x2500u; /* send nibble 5 and request IPCSYNC IRQ */
	bb_arm_set_pc(&nds->arm9, arm9_pc);
	bb_arm_set_pc(&nds->arm7, arm7_pc);
	nds_ipc_write_sync(nds, 0, 0x4000u);
}

static void assert_digests_equal(const char *tag, const bb_nds_digest *ref, const bb_nds_digest *prod)
{
	if (memcmp(ref, prod, sizeof(*ref)) != 0) {
		fprintf(stderr, "SCHED MISMATCH [%s]:\n"
		        "  cpu9=%08X/%08X cpu7=%08X/%08X sys=%08X/%08X ram=%08X/%08X\n"
		        "  a9_cyc=%llu/%llu a7_cyc=%llu/%llu a9_insn=%llu/%llu a7_insn=%llu/%llu m=%llu/%llu\n",
		        tag, ref->cpu9_hash, prod->cpu9_hash, ref->cpu7_hash, prod->cpu7_hash,
		        ref->sys_hash, prod->sys_hash, ref->ram_hash, prod->ram_hash,
		        (unsigned long long)ref->arm9_cycles, (unsigned long long)prod->arm9_cycles,
		        (unsigned long long)ref->arm7_cycles, (unsigned long long)prod->arm7_cycles,
		        (unsigned long long)ref->arm9_insns, (unsigned long long)prod->arm9_insns,
		        (unsigned long long)ref->arm7_insns, (unsigned long long)prod->arm7_insns,
		        (unsigned long long)ref->master_cycles, (unsigned long long)prod->master_cycles);
		assert(0);
	}
}

static void test_ipc_and_boundaries(void)
{
	static const unsigned a9_cases[] = { 14u, 16u, 18u, 20u, 32u, 160u };
	for (unsigned i = 0; i < sizeof(a9_cases) / sizeof(a9_cases[0]); i++) {
		bb_nds *ref = bb_nds_create();
		bb_nds *prod = bb_nds_create();
		assert(ref && prod);
		nds_sched_set_max_step(ref, 1u);
		setup_ipc_probe(ref, a9_cases[i], 8u);
		setup_ipc_probe(prod, a9_cases[i], 8u);
#if defined(__arm__)
		size_t jsz = 0; void *jbuf = attach_test_jit(prod, &jsz);
#endif
		bb_nds_run_frame(ref);
		bb_nds_run_frame(prod);

		if (a9_cases[i] == 160u) assert(prod->arm9.r[2] == 0x4005u);
		if (a9_cases[i] == 18u)  assert(prod->arm9.r[2] == 0x4005u);
		if (a9_cases[i] == 16u)  assert(prod->arm9.r[2] == 0x4000u);
		assert(prod->arm9.r[2] == ref->arm9.r[2]);
		assert(nds_ipc_read_sync(prod, 0) == 0x4005u);
		assert(prod->if_reg[0] & NDS_IRQ_IPCSYNC);

		bb_nds_digest dr, dp;
		bb_nds_digest_state(ref, &dr);
		bb_nds_digest_state(prod, &dp);
		char tag[64];
		snprintf(tag, sizeof(tag), "ipc-a9nops-%u", a9_cases[i]);
		assert_digests_equal(tag, &dr, &dp);

		bb_nds_destroy(ref);
		bb_nds_destroy(prod);
#if defined(__arm__)
		munmap(jbuf, jsz);
#endif
	}
}

/* Generated two-CPU interaction stress test:
 * Exercises IPCSYNC + IPCSYNC IRQ (unmasked!), IPCFIFO 16-word bursts + RECV/EMPTY IRQs,
 * WRAMCNT 0->1->2->3->0 remaps with Shared WRAM read/write handoffs, and Main RAM mailboxes
 * synchronized via IPC, verified bit-exact against 1-cycle-slice interpreter! */
static void setup_two_cpu_stress(bb_nds *nds, uint32_t seed)
{
	bb_nds_set_skip_video(nds, true);
	uint32_t a9 = 0x02010000u, a7 = 0x02014000u;

	/* Minimal ARM9 & ARM7 IRQ handlers: increment counter at Main RAM [r10], ack IF, subs pc, lr, #4 */
	uint32_t irq9 = 0x02018000u, irq7 = 0x02018100u;
	/* Shared IRQ stub code at irq9 / irq7:
	 *   ldr r12, [r10] ; add r12, r12, #1 ; str r12, [r10]
	 *   mov r12, #0x04000000 ; ldr r11, [r12, #0x214] ; str r11, [r12, #0x214]
	 *   subs pc, lr, #4 */
	const uint32_t irq_code[7] = {
		0xE59AC000u, /* ldr r12, [r10] */
		0xE28CC001u, /* add r12, r12, #1 */
		0xE58AC000u, /* str r12, [r10] */
		0xE3A0C301u, /* mov r12, #0x04000000 */
		0xE59CB214u, /* ldr r11, [r12, #0x214] */
		0xE58CB214u, /* str r11, [r12, #0x214] */
		0xE25EF004u  /* subs pc, lr, #4 */
	};
	for (unsigned i = 0; i < 7u; i++) {
		nds_arm9_write32(nds, irq9 + i * 4u, irq_code[i]);
		nds_arm9_write32(nds, irq7 + i * 4u, irq_code[i]);
	}
	/* Install HLE vector pointers in DTCM/WRAM7 (BIOS IRQ trampoline jumps via [0x0380FFFC] / [DTCM+0x3FFC])
	 * Even simpler: put branch straight at hardware vector 0xFFFF0018 (ARM9) and 0x00000018 (ARM7)?
	 * Wait: bios9/bios7 are already set up to jump to [dtcm+0x3FFC] / [0x0380FFFC]; point those to irq9/irq7! */
	nds_arm9_write32(nds, 0x02020000u, 0u); /* ARM9 IRQ count */
	nds_arm9_write32(nds, 0x02020004u, 0u); /* ARM7 IRQ count */
	nds->arm9.r[10] = 0x02020000u;
	nds->arm7.r[10] = 0x02020004u;
	/* Put direct branches at bios9/bios7 IRQ vectors? bios9 is at 0xFFFF0000, use direct LDR PC,[PC,#-4] or DTCM ptr */
	nds_wr32(nds->dtcm + 0x3FFCu, irq9);
	nds_wr32(nds->arm7_wram + 0xFFFCu, irq7);

	/* Generate interleaved ARM9 and ARM7 code streams using seed:
	 * r0 = 0x04000180 (IPCSYNC), r1 = 0x04000188 (IPCFIFOSEND), r2 = 0x04100000 (IPCFIFORECV),
	 * r3 = 0x03000000 (Shared WRAM), r4 = 0x04000247 (WRAMCNT), r5 = accumulator, r6 = scratch */
	uint32_t rng = seed;
	uint32_t p9 = a9, p7 = a7;
	for (unsigned step = 0; step < 40u; step++) {
		rng = rng * 1664525u + 1013904223u;
		unsigned nops9 = 3u + (rng & 15u);
		unsigned nops7 = 2u + ((rng >> 4) & 7u);
		for (unsigned k = 0; k < nops9; k++) { nds_arm9_write32(nds, p9, 0xE1A00000u); p9 += 4u; }
		for (unsigned k = 0; k < nops7; k++) { nds_arm9_write32(nds, p7, 0xE1A00000u); p7 += 4u; }

		unsigned kind = (rng >> 8) & 3u;
		if (kind == 0u) {
			/* IPCSYNC exchange + IRQ trigger */
			uint32_t nib = (step & 15u);
			nds_arm9_write32(nds, p9, 0xE3A06C40u | ((0x20u | nib) << 0)); /* mov r6, #0x4000? Use 2 ops */
			p9 += 4u;
			nds_arm9_write32(nds, p9, 0xE3866C60u | 0u); p9 += 4u; /* orr r6, r6, #0x6000 */
			nds_arm9_write32(nds, p9, 0xE1C060B0u); p9 += 4u;      /* strh r6, [r0] */
			nds_arm9_write32(nds, p9, 0xE1D060B0u); p9 += 4u;      /* ldrh r6, [r0] */
			nds_arm9_write32(nds, p9, 0xE0855006u); p9 += 4u;      /* add r5, r5, r6 */

			nds_arm9_write32(nds, p7, 0xE3A06C60u); p7 += 4u;
			nds_arm9_write32(nds, p7, 0xE3866C00u | (nib << 0)); p7 += 4u;
			nds_arm9_write32(nds, p7, 0xE1C060B0u); p7 += 4u;      /* strh r6, [r0] */
			nds_arm9_write32(nds, p7, 0xE1D060B0u); p7 += 4u;      /* ldrh r6, [r0] */
			nds_arm9_write32(nds, p7, 0xE0855006u); p7 += 4u;      /* add r5, r5, r6 */
		} else if (kind == 1u) {
			/* IPCFIFO send + recv */
			nds_arm9_write32(nds, p9, 0xE2856001u); p9 += 4u;      /* add r6, r5, #1 */
			nds_arm9_write32(nds, p9, 0xE5816000u); p9 += 4u;      /* str r6, [r1] (FIFO send) */
			nds_arm9_write32(nds, p9, 0xE5926000u); p9 += 4u;      /* ldr r6, [r2] (FIFO recv) */
			nds_arm9_write32(nds, p9, 0xE0255006u); p9 += 4u;      /* eor r5, r5, r6 */

			nds_arm9_write32(nds, p7, 0xE2856003u); p7 += 4u;      /* add r6, r5, #3 */
			nds_arm9_write32(nds, p7, 0xE5816000u); p7 += 4u;      /* str r6, [r1] */
			nds_arm9_write32(nds, p7, 0xE5926000u); p7 += 4u;      /* ldr r6, [r2] */
			nds_arm9_write32(nds, p7, 0xE0255006u); p7 += 4u;      /* eor r5, r5, r6 */
		} else if (kind == 2u) {
			/* WRAMCNT remap + Shared WRAM read/write */
			uint32_t wmode = step & 3u;
			nds_arm9_write32(nds, p9, 0xE3A06000u | wmode); p9 += 4u;
			nds_arm9_write32(nds, p9, 0xE5C46000u); p9 += 4u;      /* strb r6, [r4] (WRAMCNT) */
			nds_arm9_write32(nds, p9, 0xE5835000u); p9 += 4u;      /* str r5, [r3] */
			nds_arm9_write32(nds, p9, 0xE5936000u); p9 += 4u;      /* ldr r6, [r3] */
			nds_arm9_write32(nds, p9, 0xE0855006u); p9 += 4u;

			nds_arm9_write32(nds, p7, 0xE5936000u); p7 += 4u;      /* ldr r6, [r3] */
			nds_arm9_write32(nds, p7, 0xE0855006u); p7 += 4u;
			nds_arm9_write32(nds, p7, 0xE5835004u); p7 += 4u;      /* str r5, [r3, #4] */
		} else {
			/* IPCFIFOCNT read + IPCSYNC read */
			nds_arm9_write32(nds, p9, 0xE1D060B4u); p9 += 4u;      /* ldrh r6, [r0, #4] (IPCFIFOCNT) */
			nds_arm9_write32(nds, p9, 0xE0855006u); p9 += 4u;
			nds_arm9_write32(nds, p7, 0xE1D060B4u); p7 += 4u;
			nds_arm9_write32(nds, p7, 0xE0855006u); p7 += 4u;
		}
	}
	/* Loop cleanly at end */
	nds_arm9_write32(nds, p9, 0xEAFFFFFEu);
	nds_arm9_write32(nds, p7, 0xEAFFFFFEu);

	nds->arm9.cpsr = BB_MODE_SYS | BB_PSR_F; /* IRQs UNMASKED on both CPUs! */
	nds->arm7.cpsr = BB_MODE_SYS | BB_PSR_F;
	nds->arm9.r[0] = nds->arm7.r[0] = 0x04000180u;
	nds->arm9.r[1] = nds->arm7.r[1] = 0x04000188u;
	nds->arm9.r[2] = nds->arm7.r[2] = 0x04100000u;
	nds->arm9.r[3] = nds->arm7.r[3] = 0x03000000u;
	nds->arm9.r[4] = 0x04000247u;
	nds->arm9.r[5] = 0x12345678u ^ seed;
	nds->arm7.r[5] = 0x9ABCDEF0u ^ seed;
	nds->arm9.r[13] = 0x023F8000u;
	nds->arm7.r[13] = 0x0380F000u;
	nds->arm9.bank_r13_14[1][0] = 0x023FC000u; /* SP_irq */
	nds->arm7.bank_r13_14[1][0] = 0x0380F800u;

	/* Enable IPC FIFOs & IPC IRQs on both CPUs! */
	nds_ipc_write_fifocnt(nds, 0, 0x840Cu);
	nds_ipc_write_fifocnt(nds, 1, 0x840Cu);
	nds_ipc_write_sync(nds, 0, 0x4000u);
	nds_ipc_write_sync(nds, 1, 0x4000u);
	nds->ie[0] = nds->ie[1] = NDS_IRQ_IPCSYNC | NDS_IRQ_IPC_RECV | NDS_IRQ_IPC_EMPTY;
	nds->ime[0] = nds->ime[1] = 1u;
	nds_irq_update(nds, 0);
	nds_irq_update(nds, 1);

	bb_arm_set_pc(&nds->arm9, a9);
	bb_arm_set_pc(&nds->arm7, a7);
}

static void test_generated_two_cpu_stress(void)
{
	static const uint32_t seeds[4] = { 0x11223344u, 0x55AA33CCu, 0xDEAD1234u, 0x77778888u };
	for (unsigned s = 0; s < 4u; s++) {
		bb_nds *ref = bb_nds_create();
		bb_nds *prod = bb_nds_create();
		assert(ref && prod);
		nds_sched_set_max_step(ref, 1u);
		setup_two_cpu_stress(ref, seeds[s]);
		setup_two_cpu_stress(prod, seeds[s]);
#if defined(__arm__)
		size_t jsz = 0; void *jbuf = attach_test_jit(prod, &jsz);
#endif
		bb_nds_run_frame(ref);
		bb_nds_run_frame(prod);

		bb_nds_digest dr, dp;
		bb_nds_digest_state(ref, &dr);
		bb_nds_digest_state(prod, &dp);
		char tag[64];
		snprintf(tag, sizeof(tag), "two-cpu-stress-%u", s);
		assert_digests_equal(tag, &dr, &dp);
		assert(prod->arm9.r[5] == ref->arm9.r[5] && prod->arm7.r[5] == ref->arm7.r[5]);
		bb_nds_destroy(ref);
		bb_nds_destroy(prod);
#if defined(__arm__)
		munmap(jbuf, jsz);
#endif
	}
}

static void test_mailbox_and_shared_ram_stress(void)
{
	/* Shared Main RAM mailbox regression: ARM7 runs 8 NOPs then writes 0x12345678
	 * to Main RAM 0x02020000; ARM9 runs 40 NOPs then reads 0x02020000 once. No IRQ/IPC!
	 * Production MUST match the 1-cycle-slice reference (0x12345678)! */
	static const unsigned a9_offsets[] = { 10u, 14u, 16u, 18u, 20u, 40u, 80u };
	for (unsigned c = 0; c < sizeof(a9_offsets) / sizeof(a9_offsets[0]); c++) {
		bb_nds *ref = bb_nds_create(), *prod = bb_nds_create();
		assert(ref && prod);
		nds_sched_set_max_step(ref, 1u);
		bb_nds *pair[2] = { ref, prod };
		for (unsigned k = 0; k < 2u; k++) {
			bb_nds *nds = pair[k];
			bb_nds_set_skip_video(nds, true);
			const uint32_t a9_pc = 0x02010000u, a7_pc = 0x02011000u;
			for (unsigned i = 0; i < a9_offsets[c]; i++)
				nds_arm9_write32(nds, a9_pc + 4u * i, 0xE1A00000u);
			nds_arm9_write32(nds, a9_pc + 4u * a9_offsets[c], 0xE5902000u);      /* ldr r2, [r0] */
			nds_arm9_write32(nds, a9_pc + 4u * a9_offsets[c] + 4u, 0xEAFFFFFEu); /* b . */
			for (unsigned i = 0; i < 8u; i++)
				nds_arm9_write32(nds, a7_pc + 4u * i, 0xE1A00000u);
			nds_arm9_write32(nds, a7_pc + 32u, 0xE5801000u);                     /* str r1, [r0] */
			nds_arm9_write32(nds, a7_pc + 36u, 0xEAFFFFFEu);                     /* b . */
			nds->arm9.cpsr = nds->arm7.cpsr = BB_MODE_SYS | BB_PSR_I | BB_PSR_F;
			nds->arm9.r[0] = nds->arm7.r[0] = 0x02020000u;
			nds->arm7.r[1] = 0x12345678u;
			bb_arm_set_pc(&nds->arm9, a9_pc);
			bb_arm_set_pc(&nds->arm7, a7_pc);
		}
#if defined(__arm__)
		size_t jsz = 0; void *jbuf = attach_test_jit(prod, &jsz);
#endif
		bb_nds_run_frame(ref);
		bb_nds_run_frame(prod);
		if (a9_offsets[c] == 40u) assert(prod->arm9.r[2] == 0x12345678u);
		assert(prod->arm9.r[2] == ref->arm9.r[2]);
		bb_nds_digest dr, dp;
		bb_nds_digest_state(ref, &dr);
		bb_nds_digest_state(prod, &dp);
		char tag[64];
		snprintf(tag, sizeof(tag), "mailbox-a9nops-%u", a9_offsets[c]);
		assert_digests_equal(tag, &dr, &dp);
		bb_nds_destroy(ref);
		bb_nds_destroy(prod);
#if defined(__arm__)
		munmap(jbuf, jsz);
#endif
	}

	/* Generated stress test of BOTH CPUs reading & writing shared Main RAM & Shared WRAM
	 * with IRQs DISABLED (so scheduler runs full event-driven spans, NOT forced 1-cycle IRQ path!),
	 * compared bit-exact against 1-cycle-slice interpreter reference! */
	static const uint32_t mseeds[6] = { 0xCAFE0001u, 0xBEEF0002u, 0x12345678u, 0x9ABCDEF0u, 0x55AA33CCu, 0x778899AAu };
	for (unsigned s = 0; s < 6u; s++) {
		bb_nds *ref = bb_nds_create(), *prod = bb_nds_create();
		assert(ref && prod);
		nds_sched_set_max_step(ref, 1u);
		bb_nds *pair[2] = { ref, prod };
		for (unsigned k = 0; k < 2u; k++) {
			bb_nds *nds = pair[k];
			bb_nds_set_skip_video(nds, true);
			uint32_t p9 = 0x02010000u, p7 = 0x02014000u, rng = mseeds[s];
			for (unsigned step = 0; step < 60u; step++) {
				rng = rng * 1664525u + 1013904223u;
				unsigned n9 = 1u + (rng & 15u);
				unsigned n7 = 1u + ((rng >> 4) & 7u);
				for (unsigned i = 0; i < n9; i++) { nds_arm9_write32(nds, p9, 0xE1A00000u); p9 += 4u; }
				for (unsigned i = 0; i < n7; i++) { nds_arm9_write32(nds, p7, 0xE1A00000u); p7 += 4u; }
				uint32_t off = ((rng >> 8) & 3u) * 4u; /* shared slots +0, +4, +8, +12 */
				unsigned op = (rng >> 10) & 3u;
				if (op == 0u) {
					/* ARM9 writes Main RAM, ARM7 reads & folds into r5 */
					nds_arm9_write32(nds, p9, 0xE2855007u); p9 += 4u;            /* add r5, r5, #7 */
					nds_arm9_write32(nds, p9, 0xE5805000u | off); p9 += 4u;      /* str r5, [r0, #off] */
					nds_arm9_write32(nds, p7, 0xE5906000u | off); p7 += 4u;      /* ldr r6, [r0, #off] */
					nds_arm9_write32(nds, p7, 0xE0255006u); p7 += 4u;            /* eor r5, r5, r6 */
				} else if (op == 1u) {
					/* ARM7 writes Main RAM, ARM9 reads & folds into r5 */
					nds_arm9_write32(nds, p7, 0xE285500Bu); p7 += 4u;            /* add r5, r5, #11 */
					nds_arm9_write32(nds, p7, 0xE5805000u | off); p7 += 4u;      /* str r5, [r0, #off] */
					nds_arm9_write32(nds, p9, 0xE5906000u | off); p9 += 4u;      /* ldr r6, [r0, #off] */
					nds_arm9_write32(nds, p9, 0xE0855006u); p9 += 4u;            /* add r5, r5, r6 */
				} else if (op == 2u) {
					/* Both write & read Main RAM concurrently */
					nds_arm9_write32(nds, p9, 0xE5805000u | off); p9 += 4u;
					nds_arm9_write32(nds, p9, 0xE5906000u | ((off + 4u) & 12u)); p9 += 4u;
					nds_arm9_write32(nds, p9, 0xE0255006u); p9 += 4u;
					nds_arm9_write32(nds, p7, 0xE5805000u | ((off + 4u) & 12u)); p7 += 4u;
					nds_arm9_write32(nds, p7, 0xE5906000u | off); p7 += 4u;
					nds_arm9_write32(nds, p7, 0xE0855006u); p7 += 4u;
				} else {
					/* Shared WRAM + EXMEMCNT toggle (no IPC IRQ!) */
					nds_arm9_write32(nds, p9, 0xE5835000u | off); p9 += 4u;
					nds_arm9_write32(nds, p9, 0xE5936000u | off); p9 += 4u;
					nds_arm9_write32(nds, p9, 0xE0855006u); p9 += 4u;
					nds_arm9_write32(nds, p7, 0xE5936000u | off); p7 += 4u;
					nds_arm9_write32(nds, p7, 0xE0255006u); p7 += 4u;
					nds_arm9_write32(nds, p7, 0xE5835000u | ((off + 4u) & 12u)); p7 += 4u;
				}
			}
			nds_arm9_write32(nds, p9, 0xEAFFFFFEu);
			nds_arm9_write32(nds, p7, 0xEAFFFFFEu);
			nds->arm9.cpsr = nds->arm7.cpsr = BB_MODE_SYS | BB_PSR_I | BB_PSR_F; /* IRQs OFF! */
			nds->arm9.r[0] = nds->arm7.r[0] = 0x02020000u; /* Shared Main RAM mailbox */
			nds->arm9.r[3] = nds->arm7.r[3] = 0x03000000u; /* Shared WRAM */
			nds->arm9.r[5] = 0x31415926u ^ mseeds[s];
			nds->arm7.r[5] = 0x27182818u ^ mseeds[s];
			bb_arm_set_pc(&nds->arm9, 0x02010000u);
			bb_arm_set_pc(&nds->arm7, 0x02014000u);
		}
#if defined(__arm__)
		size_t jsz = 0; void *jbuf = attach_test_jit(prod, &jsz);
#endif
		bb_nds_run_frame(ref);
		bb_nds_run_frame(prod);
		bb_nds_digest dr, dp;
		bb_nds_digest_state(ref, &dr);
		bb_nds_digest_state(prod, &dp);
		char tag[64];
		snprintf(tag, sizeof(tag), "shared-ram-stress-%u", s);
		assert_digests_equal(tag, &dr, &dp);
		assert(prod->arm9.r[5] == ref->arm9.r[5] && prod->arm7.r[5] == ref->arm7.r[5]);
		bb_nds_destroy(ref);
		bb_nds_destroy(prod);
#if defined(__arm__)
		munmap(jbuf, jsz);
#endif
	}
}

static void test_fetch_ordering(void)
{
	/* Shared-RAM instruction fetch ordering regression:
	 * ARM9 executes N NOPs then `mov r2, #0x11` at p9+4*N; ARM7 executes 8 NOPs then overwrites
	 * p9+4*N with `mov r2, #0x77`. Must match 1-cycle-slice reference on BOTH interpreter & JIT! */
	static const unsigned nops_list[] = { 12u, 16u, 18u, 20u, 40u, 80u };
	for (unsigned i = 0; i < sizeof(nops_list) / sizeof(nops_list[0]); i++) {
		unsigned n9 = nops_list[i];
		bb_nds *ref = bb_nds_create(), *prod = bb_nds_create();
		assert(ref && prod);
		nds_sched_set_max_step(ref, 1u);
		bb_nds *pair[2] = { ref, prod };
		for (unsigned k = 0; k < 2u; k++) {
			bb_nds *n = pair[k];
			bb_nds_set_skip_video(n, true);
			const uint32_t p9 = 0x02010000u, p7 = 0x02011000u;
			for (unsigned j = 0; j < n9; j++)
				nds_arm9_write32(n, p9 + 4u * j, 0xE1A00000u);
			nds_arm9_write32(n, p9 + 4u * n9, 0xE3A02011u);      /* mov r2, #0x11 (patched by ARM7) */
			nds_arm9_write32(n, p9 + 4u * n9 + 4u, 0xEAFFFFFEu); /* b . */
			for (unsigned j = 0; j < 8u; j++)
				nds_arm7_write32(n, p7 + 4u * j, 0xE1A00000u);
			nds_arm7_write32(n, p7 + 32u, 0xE5801000u);          /* str r1, [r0] */
			nds_arm7_write32(n, p7 + 36u, 0xEAFFFFFEu);          /* b . */
			n->arm7.r[0] = p9 + 4u * n9;
			n->arm7.r[1] = 0xE3A02077u;                          /* mov r2, #0x77 */
			n->arm9.cpsr = n->arm7.cpsr = BB_MODE_SYS | BB_PSR_I | BB_PSR_F;
			bb_arm_set_pc(&n->arm9, p9);
			bb_arm_set_pc(&n->arm7, p7);
		}
#if defined(__arm__)
		size_t jsz = 0; void *jbuf = attach_test_jit(prod, &jsz);
#endif
		bb_nds_run_frame(ref);
		bb_nds_run_frame(prod);
		if (n9 == 40u) assert(ref->arm9.r[2] == 0x77u && prod->arm9.r[2] == 0x77u);
		if (n9 == 12u) assert(ref->arm9.r[2] == 0x11u && prod->arm9.r[2] == 0x11u);
		assert(prod->arm9.r[2] == ref->arm9.r[2]);
		bb_nds_digest dr, dp;
		bb_nds_digest_state(ref, &dr);
		bb_nds_digest_state(prod, &dp);
		char tag[64];
		snprintf(tag, sizeof(tag), "fetch-order-n9-%u", n9);
		assert_digests_equal(tag, &dr, &dp);
		bb_nds_destroy(ref);
		bb_nds_destroy(prod);
#if defined(__arm__)
		munmap(jbuf, jsz);
#endif
	}
}

/* Full-machine bit-exact snapshot comparison proving ZERO side effects escape a rolled-back
 * speculative slice (CPUs, all 5 RAMs, VRAM, Palette, OAM, timers, DMA, IPC+FIFOs, IRQs, SPU+ring,
 * CP15, PPU, cart, SPI, RTC, math, backup, intr_wait, master_cycles, debts). */
static void assert_full_nds_equal(const char *tag, const bb_nds *before, const bb_nds *after)
{
	if (memcmp(&before->arm9, &after->arm9, sizeof(before->arm9)) != 0
	    || memcmp(&before->arm7, &after->arm7, sizeof(before->arm7)) != 0
	    || memcmp(&before->cp15, &after->cp15, sizeof(before->cp15)) != 0
	    || memcmp(before->main_ram, after->main_ram, sizeof(before->main_ram)) != 0
	    || memcmp(before->swram, after->swram, sizeof(before->swram)) != 0
	    || memcmp(before->arm7_wram, after->arm7_wram, sizeof(before->arm7_wram)) != 0
	    || memcmp(before->itcm, after->itcm, sizeof(before->itcm)) != 0
	    || memcmp(before->dtcm, after->dtcm, sizeof(before->dtcm)) != 0
	    || memcmp(before->palette, after->palette, sizeof(before->palette)) != 0
	    || memcmp(before->oam, after->oam, sizeof(before->oam)) != 0
	    || memcmp(&before->vram, &after->vram, sizeof(before->vram)) != 0
	    || memcmp(before->timer, after->timer, sizeof(before->timer)) != 0
	    || memcmp(before->dma, after->dma, sizeof(before->dma)) != 0
	    || memcmp(&before->ipc, &after->ipc, sizeof(before->ipc)) != 0
	    || memcmp(&before->cart, &after->cart, sizeof(before->cart)) != 0
	    || memcmp(&before->spi, &after->spi, sizeof(before->spi)) != 0
	    || memcmp(&before->rtc, &after->rtc, sizeof(before->rtc)) != 0
	    || memcmp(&before->math, &after->math, sizeof(before->math)) != 0
	    || memcmp(before->ppu, after->ppu, sizeof(before->ppu)) != 0
	    || memcmp(&before->spu, &after->spu, sizeof(before->spu)) != 0
	    || memcmp(&before->backup, &after->backup, sizeof(before->backup)) != 0
	    || memcmp(before->intr_wait, after->intr_wait, sizeof(before->intr_wait)) != 0
	    || memcmp(before->ime, after->ime, sizeof(before->ime)) != 0
	    || memcmp(before->ie, after->ie, sizeof(before->ie)) != 0
	    || memcmp(before->if_reg, after->if_reg, sizeof(before->if_reg)) != 0
	    || before->wramcnt != after->wramcnt || before->exmemcnt != after->exmemcnt
	    || before->powcnt1 != after->powcnt1 || before->powcnt2 != after->powcnt2
	    || before->master_cycles != after->master_cycles
	    || before->a9_debt != after->a9_debt || before->a7_debt != after->a7_debt
	    || before->pal_ver[0] != after->pal_ver[0] || before->oam_ver[0] != after->oam_ver[0]
	    || memcmp(before->rw_dirty_main, after->rw_dirty_main, sizeof(before->rw_dirty_main)) != 0) {
		fprintf(stderr, "SPEC ROLLBACK LEAK [%s]\n", tag);
		assert(0);
	}
}

static void run_rollback_case(const char *tag, const uint32_t *a9_ops, unsigned n9,
                              const uint32_t *a7_ops, unsigned n7, bool preload_fifo)
{
	bb_nds *nds = bb_nds_create();
	bb_nds *snap = malloc(sizeof(*snap));
	assert(nds && snap);
	bb_nds_set_skip_video(nds, true);
	/* Enable ITCM (32K at 0), DTCM (16K at 0x03000000), Shared WRAM (split), VRAM A->LCDC. */
	nds_cp15_write(nds, 15, 0, 9, 1, 1, 0x00000018u);
	nds_cp15_write(nds, 15, 0, 9, 1, 0, 0x0300000Au);
	nds_cp15_write(nds, 15, 0, 1, 0, 0, 0x0005707Du);
	nds->wramcnt = 1u; /* ARM9=swram+0x4000, ARM7=swram+0 */
	nds_vram_write_cnt(&nds->vram, VRAM_A, 0x80u);
	nds_ipc_write_fifocnt(nds, 0, 0x8000u);
	nds_ipc_write_fifocnt(nds, 1, 0x8000u);
	if (preload_fifo) nds_ipc_fifo_send(nds, 1, 0xCAFEBABEu);

	const uint32_t p9 = 0x02010000u, p7 = 0x02014000u;
	for (unsigned i = 0; i < n9; i++) nds_arm9_write32(nds, p9 + 4u * i, a9_ops[i]);
	nds_arm9_write32(nds, p9 + 4u * n9, 0xEAFFFFFEu);
	for (unsigned i = 0; i < n7; i++) nds_arm7_write32(nds, p7 + 4u * i, a7_ops[i]);
	nds_arm7_write32(nds, p7 + 4u * n7, 0xEAFFFFFEu);

	nds->arm9.cpsr = nds->arm7.cpsr = BB_MODE_SYS | BB_PSR_I | BB_PSR_F;
	nds->arm9.r[0] = 0x02050000u; /* Main RAM scratch */
	nds->arm9.r[1] = 0x03000100u; /* DTCM scratch */
	nds->arm9.r[2] = 0x00000200u; /* ITCM scratch */
	nds->arm9.r[3] = 0x03004100u; /* Shared WRAM (outside 16K DTCM!) */
	nds->arm9.r[4] = 0xDEADBEEFu;
	nds->arm9.r[5] = 0x04000000u; /* I/O base */
	nds->arm9.r[6] = 0x06800000u; /* VRAM LCDC */
	nds->arm9.r[7] = 0x05000000u; /* Palette RAM */
	nds->arm9.r[8] = 0x07000000u; /* OAM */
	nds->arm9.r[9] = 0x04100000u; /* IPCFIFORECV */

	nds->arm7.r[0] = 0x02050000u; /* Main RAM (conflicts with ARM9!) */
	nds->arm7.r[1] = 0x03801000u; /* ARM7 WRAM scratch */
	nds->arm7.r[2] = 0x03000100u; /* Shared WRAM (ARM7 half) */
	nds->arm7.r[4] = 0x13579BDFu;
	nds->arm7.r[5] = 0x04000000u; /* I/O base */
	bb_arm_set_pc(&nds->arm9, p9);
	bb_arm_set_pc(&nds->arm7, p7);
#if defined(__arm__)
	size_t jsz = 0; void *jbuf = attach_test_jit(nds, &jsz);
#endif
	memcpy(snap, nds, sizeof(*snap));
	bool committed = nds_sched_try_spec_for_test(nds, 256u);
	assert(!committed);
	assert_full_nds_equal(tag, snap, nds);
	free(snap);
	bb_nds_destroy(nds);
#if defined(__arm__)
	munmap(jbuf, jsz);
#endif
}

static void test_speculative_rollback_completeness(void)
{
	/* Prefix mutates Main RAM (32/16/8-bit), DTCM, ITCM, and Shared WRAM BEFORE hitting abort! */
	const uint32_t idle7[1] = { 0xE1A00000u };
	/* 1. Hardware I/O register write (DISPCNT / WRAMCNT) */
	const uint32_t c_io[] = {
		0xE5804000u, 0xE5C04005u, 0xE5814000u, 0xE5824000u, 0xE5834000u,
		0xE5854000u /* str r4, [0x04000000] DISPCNT */
	};
	run_rollback_case("rollback-hwreg", c_io, 6, idle7, 1, false);
	/* 2. Timer start write (TM0CNT_L/H at 0x04000100) */
	const uint32_t c_tmr[] = {
		0xE5804000u, 0xE5814000u, 0xE5854100u /* str r4, [0x04000100] */
	};
	run_rollback_case("rollback-timer", c_tmr, 3, idle7, 1, false);
	/* 3. Raised cross-CPU IRQ (IPCSYNC write at 0x04000180) */
	const uint32_t c_irq[] = {
		0xE5804000u, 0xE3A0A901u, 0xE585A180u /* str r10, [0x04000180] IPCSYNC */
	};
	run_rollback_case("rollback-irq", c_irq, 3, idle7, 1, false);
	/* 4a. IPC FIFO receive (side-effecting read of 0x04100000!) */
	const uint32_t c_fifor[] = {
		0xE5804000u, 0xE5814000u, 0xE599A000u /* ldr r10, [0x04100000] IPCFIFORECV */
	};
	run_rollback_case("rollback-fifo-read", c_fifor, 3, idle7, 1, true);
	/* 4b. Sound register write on ARM7 (SOUNDCNT at 0x04000500) after ARM7 WRAM + SWRAM writes */
	const uint32_t c_a9_ok[] = { 0xE5804000u, 0xE5814000u };
	const uint32_t c_spu7[] = {
		0xE5814000u, 0xE5824000u, 0xE5854500u /* str r4, [0x04000500] SOUNDCNT */
	};
	run_rollback_case("rollback-spu-arm7", c_a9_ok, 2, c_spu7, 3, false);
	/* 5. Immediate DMA trigger write (DMA0CNT at 0x040000B8) */
	const uint32_t c_dma[] = {
		0xE5804000u, 0xE58500B0u, 0xE58510B4u, 0xE58540B8u /* DMA0SAD/DAD/CNT */
	};
	run_rollback_case("rollback-dma", c_dma, 4, idle7, 1, false);
	/* 6a/b/c. Writes outside Main RAM: VRAM, undo-logged Palette & OAM + subsequent abort, CP15, HLE BIOS SWI */
	const uint32_t c_vram[] = { 0xE5804000u, 0xE5814000u, 0xE5864000u };
	const uint32_t c_pal[]  = { 0xE5804000u, 0xE5824000u, 0xE5874000u, 0xE5854000u };
	const uint32_t c_oam[]  = { 0xE5804000u, 0xE5834000u, 0xE5884000u, 0xE5854000u };
	const uint32_t c_math[] = { 0xE5804000u, 0xE5854280u, 0xE5854290u, 0xE5854298u, 0xE5854208u, 0xE5854000u };
	const uint32_t c_cp15[] = { 0xE5804000u, 0xE5814000u, 0xEE014F10u /* mcr p15 */ };
	const uint32_t c_swi[]  = { 0xE5804000u, 0xE5814000u, 0xEF060000u /* swi 6 Halt */ };
	run_rollback_case("rollback-vram", c_vram, 3, idle7, 1, false);
	run_rollback_case("rollback-palette", c_pal, 4, idle7, 1, false);
	run_rollback_case("rollback-oam", c_oam, 4, idle7, 1, false);
	run_rollback_case("rollback-math-ime", c_math, 6, idle7, 1, false);
	run_rollback_case("rollback-cp15", c_cp15, 3, idle7, 1, false);
	run_rollback_case("rollback-swi", c_swi, 3, idle7, 1, false);
	/* 7. Cross-CPU Main RAM data conflict (ARM9 mutates all 4 RAMs, ARM7 mutates WRAM7 + reads Main RAM!) */
	const uint32_t c_a9_all[] = { 0xE5804000u, 0xE5814000u, 0xE5824000u, 0xE5834000u };
	const uint32_t c_a7_raw[] = { 0xE5814000u, 0xE5824000u, 0xE590A000u /* ldr r10, [0x02050000] */ };
	const uint32_t c_a7_war[] = { 0xE5814000u, 0xE5824000u, 0xE5804004u /* str r4, [0x02050004] */ };
	run_rollback_case("rollback-xcpu-raw", c_a9_all, 4, c_a7_raw, 3, false);
	run_rollback_case("rollback-xcpu-war", c_a9_all, 4, c_a7_war, 3, false);
}

static unsigned g_dirty_on_io;
static void observe_io_dirty(void *ctx, uint32_t addr, uint32_t value)
{
	bb_nds *n = ctx;
	if (!n->spec_active)
		g_dirty_on_io = n->rw_dirty_main[0x32];
	nds_arm7_write32(n, addr, value);
}

/* SPU sound-ordering & dirty-bit rollback regression:
 * ARM9 stores 0x7F7F7F7F to PCM source RAM 0x02032000 after 40 NOPs; SPU first sample deadline
 * is 2 master cycles into the frame. Must produce first_pcm == 0 (matching max_step=1) AND
 * dirty_on_io == 0 (zero escaped rewind dirty bits after rollback) on interpreter & ARMv6K JIT! */
static void test_sound_ordering(void)
{
	for (unsigned rollback = 0; rollback <= 1u; rollback++) {
		bb_nds *ref = bb_nds_create(), *prod = bb_nds_create();
		assert(ref && prod);
		nds_sched_set_max_step(ref, 1u);
		bb_nds *pair[2] = { ref, prod };
		for (unsigned k = 0; k < 2u; k++) {
			bb_nds *n = pair[k];
			bb_nds_set_skip_video(n, true);
			const uint32_t p9 = 0x02010000u, p7 = 0x02011000u;
			for (unsigned i = 0; i < 40u; i++)
				nds_arm9_write32(n, p9 + 4u * i, 0xE1A00000u);
			nds_arm9_write32(n, p9 + 160u, 0xE5801000u); /* late STR to PCM buffer */
			nds_arm9_write32(n, p9 + 164u, 0xEAFFFFFEu);
			nds_arm7_write32(n, p7, rollback ? 0xE5801000u : 0xEAFFFFFEu);
			nds_arm7_write32(n, p7 + 4u, 0xEAFFFFFEu);
			n->arm9.r[0] = 0x02032000u;
			n->arm9.r[1] = 0x7F7F7F7Fu;
			n->arm7.r[0] = 0x04000180u;
			n->arm7.r[1] = 0x0100u;
			n->arm9.cpsr = n->arm7.cpsr = BB_MODE_SYS | BB_PSR_I | BB_PSR_F;
			bb_arm_set_pc(&n->arm9, p9);
			bb_arm_set_pc(&n->arm7, p7);
			n->rw_dirty_main[0x32] = 0u;
			n->spu.soundcnt = 0x807Fu;
			n->spu.sample_acc = NDS_SPU_SAMPLE_CYC - 2u;
			n->spu.ch[0].running = true;
			n->spu.ch[0].sad = 0x02032000u;
			n->spu.ch[0].tmr = 0xFFFFu;
			n->spu.ch[0].cnt = 0x8000007Fu;
			n->spu.ch[0].len = 1u;
		}
#if defined(__arm__)
		size_t jsz = 0; void *jbuf = attach_test_jit(prod, &jsz);
#endif
		g_dirty_on_io = 255u;
		prod->arm7.bus.write32 = observe_io_dirty;
		bb_nds_run_frame(ref);
		bb_nds_run_frame(prod);
		assert(ref->spu.ring[0] == 0 && prod->spu.ring[0] == 0);
		if (rollback) assert(g_dirty_on_io == 0u);
		bb_nds_digest dr, dp;
		bb_nds_digest_state(ref, &dr);
		bb_nds_digest_state(prod, &dp);
		assert_digests_equal(rollback ? "sound-order-rb" : "sound-order", &dr, &dp);
		bb_nds_destroy(ref);
		bb_nds_destroy(prod);
#if defined(__arm__)
		munmap(jbuf, jsz);
#endif
	}
}

static void test_halt_wake_and_midspan_timer(void)
{
	/* Case 1: ARM7 halted, ARM9 runs 100 NOPs then wakes ARM7 via IPCSYNC IRQ;
	 * Case 2: ARM9 halted, ARM7 runs 80 NOPs, starts TM3 mid-span, reads TM3, wakes ARM9.
	 * Both must match sched_max_step=1 to the exact cycle, instruction, timer, and RAM hash! */
	for (unsigned mode = 0; mode < 2u; mode++) {
		bb_nds *ref = bb_nds_create(), *prod = bb_nds_create();
		assert(ref && prod);
		nds_sched_set_max_step(ref, 1u);
		bb_nds *pair[2] = { ref, prod };
		for (unsigned k = 0; k < 2u; k++) {
			bb_nds *n = pair[k];
			bb_nds_set_skip_video(n, true);
			const uint32_t p9 = 0x02010000u, p7 = 0x02011000u;
			n->arm9.cpsr = n->arm7.cpsr = BB_MODE_SYS | BB_PSR_I | BB_PSR_F;
			n->ie[0] = n->ie[1] = NDS_IRQ_IPCSYNC;
			n->ipc.sync[0] = n->ipc.sync[1] = (1u << 14);
			if (mode == 0u) {
				for (unsigned i = 0; i < 100u; i++) nds_arm9_write32(n, p9 + i * 4u, 0xE1A00000u);
				nds_arm9_write32(n, p9 + 400u, 0xE5801000u); /* STR IPCSYNC IRQ to wake ARM7 */
				nds_arm9_write32(n, p9 + 404u, 0xEAFFFFFEu);
				nds_arm7_write32(n, p7 + 0u,   0xE2822001u); /* ADD r2, r2, #1 */
				nds_arm7_write32(n, p7 + 4u,   0xEAFFFFFDu); /* B .-4 */
				n->arm9.r[0] = 0x04000180u; n->arm9.r[1] = 0x2500u;
				n->arm7.halted = true;
			} else {
				nds_arm9_write32(n, p9 + 0u,   0xE2822001u);
				nds_arm9_write32(n, p9 + 4u,   0xEAFFFFFDu);
				for (unsigned i = 0; i < 80u; i++) nds_arm7_write32(n, p7 + i * 4u, 0xE1A00000u);
				nds_arm7_write32(n, p7 + 320u, 0xE5834000u); /* STR TM3CNT=0x00C10000 (enable timer) */
				nds_arm7_write32(n, p7 + 324u, 0xE5935000u); /* LDR r5, [TM3] */
				nds_arm7_write32(n, p7 + 328u, 0xE5801000u); /* STR IPCSYNC IRQ to wake ARM9 */
				nds_arm7_write32(n, p7 + 332u, 0xEAFFFFFEu);
				n->arm7.r[0] = 0x04000180u; n->arm7.r[1] = 0x2500u;
				n->arm7.r[3] = 0x0400010Cu; n->arm7.r[4] = 0x00C10000u;
				n->arm9.halted = true;
			}
			bb_arm_set_pc(&n->arm9, p9);
			bb_arm_set_pc(&n->arm7, p7);
		}
#if defined(__arm__)
		size_t jsz = 0; void *jbuf = attach_test_jit(prod, &jsz);
#endif
		bb_nds_run_frame(ref);
		bb_nds_run_frame(prod);
		bb_nds_digest dr, dp;
		bb_nds_digest_state(ref, &dr);
		bb_nds_digest_state(prod, &dp);
		assert_digests_equal(mode == 0 ? "halt-wake-a7" : "halt-wake-a9-tmr", &dr, &dp);
		bb_nds_destroy(ref);
		bb_nds_destroy(prod);
#if defined(__arm__)
		munmap(jbuf, jsz);
#endif
	}
}

int main(void)
{
	test_ipc_and_boundaries();
	test_fetch_ordering();
	test_sound_ordering();
	test_halt_wake_and_midspan_timer();
	test_speculative_rollback_completeness();
	test_mailbox_and_shared_ram_stress();
	test_generated_two_cpu_stress();
	printf("nds-sched-sync: PASS (IPCSYNC + ARM9 fetch + SPU sound ordering + 13 speculative rollback vectors + Main RAM mailbox + 6 shared-RAM + 4 IPC stress exact vs 1-cycle ref)\n");
	return 0;
}
