/* Safety, mapping-invalidation, emitter-boundary, and near-full-cache lockstep tests for NDS M5 JIT.
 * GPL-2.0-or-later. */
#define _GNU_SOURCE
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "nds_core.h"
#include "nds_internal.h"
#include "nds_jit_internal.h"

static uint32_t rng_s = 0x5A17C0DEu;
static uint32_t rng32(void)
{
	uint32_t x = rng_s;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	rng_s = x;
	return x;
}

static bool cmp_cpu(const char *tag, unsigned cpu_idx, const bb_arm *r, const bb_arm *j,
                    uint64_t rc, uint64_t jc)
{
	bool ok = true;
	for (int i = 0; i < 16; i++) {
		if (r->r[i] != j->r[i]) {
			fprintf(stderr, "FAIL [%s cpu%u] r[%d]: ref=%08X jit=%08X\n",
			        tag, cpu_idx, i, r->r[i], j->r[i]);
			ok = false;
		}
	}
	if (r->cpsr != j->cpsr || rc != jc) {
		fprintf(stderr, "FAIL [%s cpu%u] cpsr=%08X/%08X cyc=%llu/%llu\n",
		        tag, cpu_idx, r->cpsr, j->cpsr, (unsigned long long)rc, (unsigned long long)jc);
		ok = false;
	}
	return ok;
}

static void setup_cpu(bb_nds *nds, unsigned cpu_idx, uint32_t pc, uint32_t lr)
{
	bb_arm *c = (cpu_idx == 0) ? &nds->arm9 : &nds->arm7;
	bb_arm_set_cpsr(c, BB_MODE_SYS | BB_PSR_I | BB_PSR_F);
	for (int i = 0; i < 13; i++) c->r[i] = 0;
	c->r[13] = (cpu_idx == 0) ? 0x02010000u : 0x03808000u;
	c->r[14] = lr;
	bb_arm_set_pc(c, pc);
}

static uint32_t run_snippet(bb_nds *nds, unsigned cpu_idx, uint32_t pc, uint32_t stop_pc)
{
	setup_cpu(nds, cpu_idx, pc, stop_pc);
	bb_arm *c = (cpu_idx == 0) ? &nds->arm9 : &nds->arm7;
	for (int tries = 0; tries < 16 && c->r[15] != stop_pc; tries++)
		nds_jit_run_cpu(nds, cpu_idx, 16);
	return c->r[0];
}

/* ---- Probe 1: WRAMCNT remap (0->3 on ARM7, 3->0 on ARM9, 1<->2 on both) ---- */
static bool probe_wramcnt_remap(void *exec_buf, size_t exec_sz)
{
	bool ok = true;
	bb_nds *ref = bb_nds_create();
	bb_nds *jit = bb_nds_create();
	assert(ref && jit && bb_nds_attach_jit(jit, exec_buf, exec_sz));

	/* Put mov r0,#1; bx lr in ARM7 WRAM (0x03800000) and mov r0,#2; bx lr in SWRAM (0x03000000 when WRAMCNT=0 on ARM9). */
	bb_nds *arr[2] = { ref, jit };
	for (int k = 0; k < 2; k++) {
		nds_arm9_write8(arr[k], 0x04000247u, 0u);  /* WRAMCNT=0: ARM9 gets SWRAM, ARM7 0x03000000 mirrors ARM7 WRAM */
		nds_arm7_write32(arr[k], 0x03800000u, 0xE3A00001u); /* mov r0, #1 */
		nds_arm7_write32(arr[k], 0x03800004u, 0xE12FFF1Eu); /* bx lr */
		nds_arm9_write32(arr[k], 0x03000000u, 0xE3A00002u); /* mov r0, #2 */
		nds_arm9_write32(arr[k], 0x03000004u, 0xE12FFF1Eu); /* bx lr */
		nds_arm9_write32(arr[k], 0x03004000u, 0xE3A00003u); /* mov r0, #3 (second 16K of SWRAM) */
		nds_arm9_write32(arr[k], 0x03004004u, 0xE12FFF1Eu); /* bx lr */
		nds_arm9_write32(arr[k], 0x02000100u, 0xEAFFFFFEu); /* stop loop */
	}

	uint32_t r1 = run_snippet(ref, 1, 0x03000000u, 0x02000100u);
	uint32_t j1 = run_snippet(jit, 1, 0x03000000u, 0x02000100u);
	/* Switch WRAMCNT 0 -> 3: ARM7 0x03000000 now maps to SWRAM (mov r0,#2) instead of ARM7 WRAM! */
	nds_arm9_write8(ref, 0x04000247u, 3u);
	nds_arm9_write8(jit, 0x04000247u, 3u);
	uint32_t r2 = run_snippet(ref, 1, 0x03000000u, 0x02000100u);
	uint32_t j2 = run_snippet(jit, 1, 0x03000000u, 0x02000100u);
	if (r1 != 1u || j1 != 1u || r2 != 2u || j2 != r2) {
		fprintf(stderr, "FAIL ARM7 WRAMCNT 0->3: init=%u/%u after JIT=%u interpreter=%u\n", j1, r1, j2, r2);
		ok = false;
	}

	/* Switch WRAMCNT 3 -> 1 -> 2 on ARM7 (first 16K vs second 16K of SWRAM at 0x03000000) */
	nds_arm9_write8(ref, 0x04000247u, 1u);
	nds_arm9_write8(jit, 0x04000247u, 1u);
	uint32_t r3 = run_snippet(ref, 1, 0x03000000u, 0x02000100u);
	uint32_t j3 = run_snippet(jit, 1, 0x03000000u, 0x02000100u);
	nds_arm9_write8(ref, 0x04000247u, 2u);
	nds_arm9_write8(jit, 0x04000247u, 2u);
	uint32_t r4 = run_snippet(ref, 1, 0x03000000u, 0x02000100u);
	uint32_t j4 = run_snippet(jit, 1, 0x03000000u, 0x02000100u);
	if (r3 != 2u || j3 != r3 || r4 != 3u || j4 != r4) {
		fprintf(stderr, "FAIL ARM7 WRAMCNT 1->2: step1=%u/%u step2=%u/%u\n", j3, r3, j4, r4);
		ok = false;
	}

	/* ARM9 WRAMCNT 3 -> 1 -> 2 (unmapped -> second 16K -> first 16K) */
	nds_arm9_write8(ref, 0x04000247u, 3u);
	nds_arm9_write8(jit, 0x04000247u, 3u);
	/* Step once at unmapped 0x03000000 (reads 0 = andeq r0,r0,r0) so any stale entry would be cached */
	setup_cpu(ref, 0, 0x03000000u, 0x02000100u);
	setup_cpu(jit, 0, 0x03000000u, 0x02000100u);
	nds_jit_run_cpu(ref, 0, 1);
	nds_jit_run_cpu(jit, 0, 1);
	nds_arm9_write8(ref, 0x04000247u, 1u);
	nds_arm9_write8(jit, 0x04000247u, 1u);
	uint32_t r5 = run_snippet(ref, 0, 0x03000000u, 0x02000100u);
	uint32_t j5 = run_snippet(jit, 0, 0x03000000u, 0x02000100u);
	nds_arm9_write8(ref, 0x04000247u, 2u);
	nds_arm9_write8(jit, 0x04000247u, 2u);
	uint32_t r6 = run_snippet(ref, 0, 0x03000000u, 0x02000100u);
	uint32_t j6 = run_snippet(jit, 0, 0x03000000u, 0x02000100u);
	if (r5 != 3u || j5 != r5 || r6 != 2u || j6 != r6) {
		fprintf(stderr, "FAIL ARM9 WRAMCNT 3->1->2: step1=%u/%u step2=%u/%u\n", j5, r5, j6, r6);
		ok = false;
	}

	bb_nds_destroy(ref);
	bb_nds_destroy(jit);
	return ok;
}

/* ---- Probe 2: VRAM code writes, VRAMCNT remaps, and CP15 ITCM/DTCM moves ---- */
static bool probe_vram_and_cp15(void *exec_buf, size_t exec_sz)
{
	bool ok = true;
	bb_nds *ref = bb_nds_create();
	bb_nds *jit = bb_nds_create();
	assert(ref && jit && bb_nds_attach_jit(jit, exec_buf, exec_sz));
	bb_nds *arr[2] = { ref, jit };

	/* 2a. ARM9 VRAM code write (LCDC bank A at 0x06800000) */
	for (int k = 0; k < 2; k++) {
		nds_arm9_write8(arr[k], 0x04000240u, 0x80u);        /* VRAMCNT_A = LCDC */
		nds_arm9_write32(arr[k], 0x06800000u, 0xE3A00001u); /* mov r0, #1 */
		nds_arm9_write32(arr[k], 0x06800004u, 0xE12FFF1Eu); /* bx lr */
		nds_arm9_write32(arr[k], 0x02000100u, 0xEAFFFFFEu);
	}
	uint32_t r1 = run_snippet(ref, 0, 0x06800000u, 0x02000100u);
	uint32_t j1 = run_snippet(jit, 0, 0x06800000u, 0x02000100u);
	nds_arm9_write32(ref, 0x06800000u, 0xE3A00002u); /* overwrite with mov r0, #2 */
	nds_arm9_write32(jit, 0x06800000u, 0xE3A00002u);
	uint32_t r2 = run_snippet(ref, 0, 0x06800000u, 0x02000100u);
	uint32_t j2 = run_snippet(jit, 0, 0x06800000u, 0x02000100u);
	if (r1 != 1u || j1 != 1u || r2 != 2u || j2 != r2) {
		fprintf(stderr, "FAIL ARM9 VRAM code write: init=%u/%u after JIT=%u interpreter=%u\n", j1, r1, j2, r2);
		ok = false;
	}

	/* 2b. ARM9 VRAMCNT bank remap at 0x06000000 (ABG: Bank A -> Bank B) */
	for (int k = 0; k < 2; k++) {
		nds_arm9_write8(arr[k], 0x04000241u, 0x80u);        /* VRAMCNT_B = LCDC (0x06820000) */
		nds_arm9_write32(arr[k], 0x06820000u, 0xE3A00007u); /* mov r0, #7 */
		nds_arm9_write32(arr[k], 0x06820004u, 0xE12FFF1Eu); /* bx lr */
		nds_arm9_write8(arr[k], 0x04000240u, 0x81u);        /* Bank A -> ABG 0x06000000 */
		nds_arm9_write8(arr[k], 0x04000241u, 0x00u);        /* Bank B disabled */
	}
	uint32_t r3 = run_snippet(ref, 0, 0x06000000u, 0x02000100u);
	uint32_t j3 = run_snippet(jit, 0, 0x06000000u, 0x02000100u);
	for (int k = 0; k < 2; k++) {
		nds_arm9_write8(arr[k], 0x04000240u, 0x00u);        /* Bank A disabled */
		nds_arm9_write8(arr[k], 0x04000241u, 0x81u);        /* Bank B -> ABG 0x06000000 */
	}
	uint32_t r4 = run_snippet(ref, 0, 0x06000000u, 0x02000100u);
	uint32_t j4 = run_snippet(jit, 0, 0x06000000u, 0x02000100u);
	if (r3 != 2u || j3 != r3 || r4 != 7u || j4 != r4) {
		fprintf(stderr, "FAIL ARM9 VRAMCNT remap: before=%u/%u after=%u/%u\n", j3, r3, j4, r4);
		ok = false;
	}

	/* 2c. ARM7 VRAM code write (Bank C -> ARM7 0x06000000) */
	for (int k = 0; k < 2; k++) {
		nds_arm9_write8(arr[k], 0x04000242u, 0x82u);        /* VRAMCNT_C = ARM7 0x06000000 */
		nds_arm7_write32(arr[k], 0x06000000u, 0xE3A00005u); /* mov r0, #5 */
		nds_arm7_write32(arr[k], 0x06000004u, 0xE12FFF1Eu); /* bx lr */
	}
	uint32_t r5 = run_snippet(ref, 1, 0x06000000u, 0x02000100u);
	uint32_t j5 = run_snippet(jit, 1, 0x06000000u, 0x02000100u);
	nds_arm7_write32(ref, 0x06000000u, 0xE3A00009u);
	nds_arm7_write32(jit, 0x06000000u, 0xE3A00009u);
	uint32_t r6 = run_snippet(ref, 1, 0x06000000u, 0x02000100u);
	uint32_t j6 = run_snippet(jit, 1, 0x06000000u, 0x02000100u);
	if (r5 != 5u || j5 != r5 || r6 != 9u || j6 != r6) {
		fprintf(stderr, "FAIL ARM7 VRAM code write: before=%u/%u after=%u/%u\n", j5, r5, j6, r6);
		ok = false;
	}

	/* 2d. CP15 ITCM expansion over Main RAM (0x02000000) + DTCM move over Main RAM */
	for (int k = 0; k < 2; k++) {
		nds_cp15_write(arr[k], 15, 0, 9, 1, 1, 0x0000000Cu); /* ITCM 32 KiB */
		nds_cp15_write(arr[k], 15, 0, 1, 0, 0, 0x00052078u); /* ITCM+DTCM enabled */
		nds_arm9_write32(arr[k], 0x00000000u, 0xE3A0000Bu);  /* ITCM: mov r0, #11 */
		nds_arm9_write32(arr[k], 0x00000004u, 0xE12FFF1Eu);  /* bx lr */
		nds_arm9_write32(arr[k], 0x02000000u, 0xE3A00004u);  /* Main RAM: mov r0, #4 */
		nds_arm9_write32(arr[k], 0x02000004u, 0xE12FFF1Eu);  /* bx lr */
	}
	uint32_t r7 = run_snippet(ref, 0, 0x02000000u, 0x02000100u);
	uint32_t j7 = run_snippet(jit, 0, 0x02000000u, 0x02000100u);
	/* Expand ITCM virtual size to 64 MiB (v=17 -> 0x22) so 0x02000000 now mirrors ITCM[0]! */
	nds_cp15_write(ref, 15, 0, 9, 1, 1, 0x00000022u);
	nds_cp15_write(jit, 15, 0, 9, 1, 1, 0x00000022u);
	uint32_t r8 = run_snippet(ref, 0, 0x02000000u, 0x02000100u);
	uint32_t j8 = run_snippet(jit, 0, 0x02000000u, 0x02000100u);
	if (r7 != 4u || j7 != r7 || r8 != 11u || j8 != r8) {
		fprintf(stderr, "FAIL CP15 ITCM expand over Main RAM: before=%u/%u after JIT=%u interpreter=%u\n",
		        j7, r7, j8, r8);
		ok = false;
	}

	bb_nds_destroy(ref);
	bb_nds_destroy(jit);
	return ok;
}

/* ---- Probe 3: ARM9 and ARM7 emitter boundary canaries ---- */
static bool probe_emitter_boundary(void)
{
	bool ok = true;
	size_t arena_sz = NDS_JIT_MIN_EXEC_BUF; /* 64 KiB */
	size_t alloc_sz = arena_sz + 4096u;     /* trailing canary page after arena */
	uint8_t *raw = mmap(NULL, alloc_sz, PROT_READ | PROT_WRITE | PROT_EXEC,
	                    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	assert(raw != MAP_FAILED);

	bb_nds *nds = bb_nds_create();
	assert(nds && bb_nds_attach_jit(nds, raw, arena_sz));

	/* Build a large 48-instruction ARM block (stores + conditional branches + LDMIA) that exceeds 2048 bytes! */
	for (unsigned i = 0; i < 47; i++)
		nds_arm9_write32(nds, 0x02001000u + i * 4u, 0x18951FFFu); /* ldmneia r5, {r0-r12} */
	nds_arm9_write32(nds, 0x02001000u + 47u * 4u, 0x1A000001u);   /* bne +4 */

	uint32_t *tail_canary = (uint32_t *)(raw + arena_sz);
	for (unsigned i = 0; i < 64; i++) tail_canary[i] = 0xA5A5A5A5u;

	const uint32_t offsets[] = { 0u, 4u, 8u, 16u, 32u, 64u, 256u, 1024u, 2048u, 2052u, 2100u, 3072u };
	for (unsigned c = 0; c < 2; c++) {
		nds_jit_cpu *jc = &nds->jit->cpu[c];
		for (unsigned k = 0; k < sizeof(offsets) / sizeof(offsets[0]); k++) {
			nds_jit_flush_cpu(nds->jit, nds, 0);
			nds_jit_flush_cpu(nds->jit, nds, 1);
			/* Plant canary immediately at jc->end (partition boundary for ARM9, tail guard for ARM7) */
			uint32_t *boundary = (uint32_t *)jc->end;
			boundary[0] = NDS_JIT_GUARD_MAGIC;
			boundary[1] = NDS_JIT_GUARD_MAGIC;
			for (unsigned i = 0; i < 64; i++) tail_canary[i] = 0xA5A5A5A5u;

			uint32_t rem = offsets[k];
			if ((size_t)(jc->end - jc->base) > rem)
				jc->cursor = jc->end - rem;
			uint32_t insns = 0;
			(void)nds_jit_compile_block(nds->jit, nds, c, 0x02001000u, false, &insns, NULL, NULL);

			if (!nds_jit_check_guards(nds->jit) || boundary[0] != NDS_JIT_GUARD_MAGIC || boundary[1] != NDS_JIT_GUARD_MAGIC) {
				fprintf(stderr, "FAIL ARM%u emitter boundary canary (rem=%u): guards=%d actual=%08x/%08x\n",
				        c == 0 ? 9u : 7u, rem, (int)nds_jit_check_guards(nds->jit), boundary[0], boundary[1]);
				ok = false;
				break;
			}
			for (unsigned i = 0; i < 64; i++) {
				if (tail_canary[i] != 0xA5A5A5A5u) {
					fprintf(stderr, "FAIL ARM%u arena tail canary[%u] (rem=%u): expected=a5a5a5a5 actual=%08x\n",
					        c == 0 ? 9u : 7u, i, rem, tail_canary[i]);
					ok = false;
					break;
				}
			}
		}
	}

	/* Natural (non-forced) fill up to and across partition boundary on both CPUs */
	nds_jit_flush_cpu(nds->jit, nds, 0);
	nds_jit_flush_cpu(nds->jit, nds, 1);
	for (unsigned i = 0; i < 64; i++) tail_canary[i] = 0xA5A5A5A5u;
	for (unsigned c = 0; c < 2; c++) {
		for (unsigned b = 0; b < 600; b++) {
			uint32_t pc = 0x02010000u + b * 64u;
			for (unsigned j = 0; j < 14; j++)
				nds_arm9_write32(nds, pc + j * 4u, 0xE2800001u); /* add r0, r0, #1 */
			nds_arm9_write32(nds, pc + 56u, 0xE12FFF1Eu);        /* bx lr */
			(void)run_snippet(nds, c, pc, 0x02000100u);
			if (!nds_jit_check_guards(nds->jit)) {
				fprintf(stderr, "FAIL ARM%u natural fill guard broken at block %u\n", c == 0 ? 9u : 7u, b);
				ok = false;
				break;
			}
		}
		if (nds->jit->cpu[c].flushes < 2u) {
			fprintf(stderr, "FAIL ARM%u natural fill did not wrap cache (flushes=%u)\n",
			        c == 0 ? 9u : 7u, nds->jit->cpu[c].flushes);
			ok = false;
		}
	}
	for (unsigned i = 0; i < 64; i++) {
		if (tail_canary[i] != 0xA5A5A5A5u) {
			fprintf(stderr, "FAIL natural fill tail canary[%u]=%08x\n", i, tail_canary[i]);
			ok = false;
			break;
		}
	}

	bb_nds_destroy(nds);
	munmap(raw, alloc_sz);
	return ok;
}

/* ---- Extended lockstep: SMC, remap-then-execute, and near-full-cache ---- */
static bool lockstep_step(const char *tag, bb_nds *ref, bb_nds *jit, unsigned cpu_idx)
{
	bb_arm *rc = (cpu_idx == 0) ? &ref->arm9 : &ref->arm7;
	bb_arm *jc = (cpu_idx == 0) ? &jit->arm9 : &jit->arm7;
	uint64_t r0 = rc->cycles, j0 = jc->cycles;
	bool ran = false;
	uint32_t n = bb_nds_jit_step_block(jit, cpu_idx, &ran);
	if (n == 0) bb_arm_step(rc);
	else for (uint32_t k = 0; k < n; k++) bb_arm_step(rc);
	if (!nds_jit_check_guards(jit->jit)) {
		fprintf(stderr, "FAIL [%s cpu%u] guard corrupted\n", tag, cpu_idx);
		return false;
	}
	return cmp_cpu(tag, cpu_idx, rc, jc, rc->cycles - r0, jc->cycles - j0);
}

static bool lockstep_smc_and_remap(void)
{
	size_t arena_sz = NDS_JIT_MIN_EXEC_BUF; /* 64 KiB: also stresses near-full cache! */
	uint8_t *raw = mmap(NULL, arena_sz + 4096u, PROT_READ | PROT_WRITE | PROT_EXEC,
	                    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	assert(raw != MAP_FAILED);
	uint32_t *tail = (uint32_t *)(raw + arena_sz);
	for (unsigned i = 0; i < 64; i++) tail[i] = 0xA5A5A5A5u;

	bb_nds *ref = bb_nds_create();
	bb_nds *jit = bb_nds_create();
	assert(ref && jit && bb_nds_attach_jit(jit, raw, arena_sz));
	bb_nds_set_lockstep(jit, true);
	bb_nds *arr[2] = { ref, jit };

	/* 1. Randomized SMC lockstep (ARM & Thumb, Main RAM + ITCM + SWRAM + ARM7 WRAM) */
	for (int k = 0; k < 2; k++) {
		nds_cp15_write(arr[k], 15, 0, 9, 1, 1, 0x0000000Cu); /* ITCM 32K */
		nds_cp15_write(arr[k], 15, 0, 1, 0, 0, 0x00052078u);
		nds_arm9_write8(arr[k], 0x04000247u, 0u);
	}
	const uint32_t bases[4] = { 0x02002000u, 0x00000200u, 0x03000200u, 0x03800200u };
	for (unsigned t = 0; t < 40; t++) {
		unsigned reg_i = t & 3u;
		unsigned cpu = (reg_i == 3u) ? 1u : 0u;
		uint32_t pc = bases[reg_i];
		uint32_t v1 = rng32() & 0xFFu, v2 = (rng32() & 0xFFu) ^ 0x5Au;
		bool thumb = (t & 4u) != 0;
		for (int k = 0; k < 2; k++) {
			if (thumb) {
				uint16_t ins0 = (uint16_t)(0x2000u | v1); /* movs r0, #v1 */
				uint16_t ins1 = 0x600Au;                  /* str r2, [r1, #0] (SMC!) */
				uint16_t ins2 = (uint16_t)(0x2300u | (v1 & 0x7Fu)); /* movs r3, #... (overwritten) */
				uint16_t ins3 = 0x4770u;                  /* bx lr */
				if (cpu == 0) {
					nds_arm9_write16(arr[k], pc + 0, ins0);
					nds_arm9_write16(arr[k], pc + 2, ins1);
					nds_arm9_write16(arr[k], pc + 4, ins2);
					nds_arm9_write16(arr[k], pc + 6, ins3);
				} else {
					nds_arm7_write16(arr[k], pc + 0, ins0);
					nds_arm7_write16(arr[k], pc + 2, ins1);
					nds_arm7_write16(arr[k], pc + 4, ins2);
					nds_arm7_write16(arr[k], pc + 6, ins3);
				}
				bb_arm *c = (cpu == 0) ? &arr[k]->arm9 : &arr[k]->arm7;
				bb_arm_set_cpsr(c, BB_MODE_SYS | BB_PSR_I | BB_PSR_F | BB_PSR_T);
				c->r[1] = pc + 4u;
				c->r[2] = (uint32_t)(0x47700000u | 0x2300u | v2); /* movs r3, #v2; bx lr */
				c->r[14] = 0x02000101u;
				bb_arm_set_pc(c, pc);
			} else {
				uint32_t ins0 = 0xE3A00000u | v1;         /* mov r0, #v1 */
				uint32_t ins1 = 0xE5812000u;              /* str r2, [r1] (SMC!) */
				uint32_t ins2 = 0xE3A03000u | (v1 & 0x7Fu); /* mov r3, #... (overwritten) */
				uint32_t ins3 = 0xE12FFF1Eu;              /* bx lr */
				if (cpu == 0) {
					nds_arm9_write32(arr[k], pc + 0, ins0);
					nds_arm9_write32(arr[k], pc + 4, ins1);
					nds_arm9_write32(arr[k], pc + 8, ins2);
					nds_arm9_write32(arr[k], pc + 12, ins3);
				} else {
					nds_arm7_write32(arr[k], pc + 0, ins0);
					nds_arm7_write32(arr[k], pc + 4, ins1);
					nds_arm7_write32(arr[k], pc + 8, ins2);
					nds_arm7_write32(arr[k], pc + 12, ins3);
				}
				bb_arm *c = (cpu == 0) ? &arr[k]->arm9 : &arr[k]->arm7;
				bb_arm_set_cpsr(c, BB_MODE_SYS | BB_PSR_I | BB_PSR_F);
				c->r[1] = pc + 8u;
				c->r[2] = 0xE3A03000u | v2;
				c->r[14] = 0x02000100u;
				bb_arm_set_pc(c, pc);
			}
		}
		for (int s = 0; s < 5; s++) {
			if (!lockstep_step("smc-lockstep", ref, jit, cpu)) return false;
		}
	}

	/* 2. Remap-then-execute lockstep (WRAMCNT 0..3 + VRAMCNT + CP15 ITCM) */
	for (int k = 0; k < 2; k++) {
		nds_arm9_write8(arr[k], 0x04000247u, 0u);
		nds_arm7_write32(arr[k], 0x03800000u, 0xE3A00011u);
		nds_arm7_write32(arr[k], 0x03800004u, 0xE12FFF1Eu);
		nds_arm9_write32(arr[k], 0x03000000u, 0xE3A00022u);
		nds_arm9_write32(arr[k], 0x03000004u, 0xE12FFF1Eu);
		nds_arm9_write32(arr[k], 0x03004000u, 0xE3A00033u);
		nds_arm9_write32(arr[k], 0x03004004u, 0xE12FFF1Eu);
		nds_arm9_write8(arr[k], 0x04000240u, 0x80u);
		nds_arm9_write32(arr[k], 0x06800000u, 0xE3A00044u);
		nds_arm9_write32(arr[k], 0x06800004u, 0xE12FFF1Eu);
	}
	const uint8_t wseq[6] = { 0u, 3u, 1u, 2u, 0u, 3u };
	for (unsigned i = 0; i < 6; i++) {
		nds_arm9_write8(ref, 0x04000247u, wseq[i]);
		nds_arm9_write8(jit, 0x04000247u, wseq[i]);
		for (unsigned c = 0; c < 2; c++) {
			setup_cpu(ref, c, 0x03000000u, 0x02000100u);
			setup_cpu(jit, c, 0x03000000u, 0x02000100u);
			for (int s = 0; s < 3; s++)
				if (!lockstep_step("remap-wramcnt", ref, jit, c)) return false;
		}
		nds_arm9_write32(ref, 0x06800000u, 0xE3A00040u + i);
		nds_arm9_write32(jit, 0x06800000u, 0xE3A00040u + i);
		setup_cpu(ref, 0, 0x06800000u, 0x02000100u);
		setup_cpu(jit, 0, 0x06800000u, 0x02000100u);
		for (int s = 0; s < 3; s++)
			if (!lockstep_step("remap-vram", ref, jit, 0)) return false;
	}

	/* 3. Near-full-cache lockstep: 400 unique blocks on each CPU in a 64 KiB arena */
	for (unsigned c = 0; c < 2; c++) {
		uint32_t f0 = jit->jit->cpu[c].flushes;
		for (unsigned b = 0; b < 400; b++) {
			uint32_t pc = 0x02020000u + b * 48u;
			uint32_t imm = (rng32() & 0xFFu);
			for (int k = 0; k < 2; k++) {
				for (unsigned j = 0; j < 10; j++)
					nds_arm9_write32(arr[k], pc + j * 4u, 0xE2800000u | ((imm + j) & 0xFFu));
				nds_arm9_write32(arr[k], pc + 40u, 0xE12FFF1Eu);
			}
			setup_cpu(ref, c, pc, 0x02000100u);
			setup_cpu(jit, c, pc, 0x02000100u);
			if (!lockstep_step("near-full", ref, jit, c)) return false;
		}
		assert(jit->jit->cpu[c].flushes > f0);
	}
	for (unsigned i = 0; i < 64; i++) assert(tail[i] == 0xA5A5A5A5u);

	bb_nds_destroy(ref);
	bb_nds_destroy(jit);
	munmap(raw, arena_sz + 4096u);
	return true;
}

/* ---- Probe 5: Slice-tail compilation I-cache coherence (ARM11 split I/D cache) ---- */
static bool probe_slice_tail_cache_sync(void *exec_buf, size_t exec_sz)
{
	bb_nds *ref = bb_nds_create();
	bb_nds *jit = bb_nds_create();
	assert(ref && jit && bb_nds_attach_jit(jit, exec_buf, exec_sz));
	bb_nds *arr[2] = { ref, jit };
	bool ok = true;

	for (unsigned c = 0; c < 2; c++) {
		uint32_t pc = 0x02060000u + c * 64u;
		for (int k = 0; k < 2; k++) {
			for (unsigned j = 0; j < 6; j++)
				nds_arm9_write32(arr[k], pc + j * 4u, 0xE2800001u); /* add r0, r0, #1 */
			nds_arm9_write32(arr[k], pc + 24u, 0xEAFFFFF8u);        /* b pc (self-loop) */
		}
		nds_jit_flush_cpu(jit->jit, jit, c);
		setup_cpu(ref, c, pc, 0x02000100u);
		setup_cpu(jit, c, pc, 0x02000100u);
		uint32_t syncs0 = jit->jit->cpu[c].cache_syncs;
		uint16_t max_c = 0;
		void *blk = nds_jit_compile_block(jit->jit, jit, c, pc, false, NULL, &max_c, NULL);
		if (!blk || blk == NDS_JIT_FALLBACK_PTR || jit->jit->cpu[c].cache_syncs == syncs0 || jit->jit->cpu[c].cache_dirty) {
			fprintf(stderr, "FAIL ARM%u block compile cache sync missing!\n", c == 0 ? 9u : 7u);
			ok = false;
			break;
		}
		bb_arm_run(c == 0 ? &ref->arm9 : &ref->arm7, 1u);
		nds_jit_run_cpu(jit, c, 1u);
		bb_arm_run(c == 0 ? &ref->arm9 : &ref->arm7, 96u);
		nds_jit_run_cpu(jit, c, 96u);
		bb_arm *rc = c == 0 ? &ref->arm9 : &ref->arm7;
		bb_arm *jc = c == 0 ? &jit->arm9 : &jit->arm7;
		if (rc->r[0] != jc->r[0] || rc->r[15] != jc->r[15] || rc->cycles != jc->cycles) {
			fprintf(stderr, "FAIL ARM%u slice-tail replay mismatch!\n", c == 0 ? 9u : 7u);
			ok = false;
			break;
		}
	}

	bb_nds_destroy(ref);
	bb_nds_destroy(jit);
	return ok;
}

int main(void)
{
	size_t exec_sz = 256u * 1024u;
	void *exec_buf = mmap(NULL, exec_sz, PROT_READ | PROT_WRITE | PROT_EXEC,
	                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	assert(exec_buf != MAP_FAILED);

	bool p1 = probe_wramcnt_remap(exec_buf, exec_sz);
	bool p2 = probe_vram_and_cp15(exec_buf, exec_sz);
	bool p3 = probe_emitter_boundary();
	bool p4 = lockstep_smc_and_remap();
	bool p5 = probe_slice_tail_cache_sync(exec_buf, exec_sz);
	munmap(exec_buf, exec_sz);

	printf("jit-safety: wramcnt=%s vram_cp15=%s boundary=%s lockstep_ext=%s cache_sync=%s\n",
	       p1 ? "PASS" : "FAIL", p2 ? "PASS" : "FAIL",
	       p3 ? "PASS" : "FAIL", p4 ? "PASS" : "FAIL", p5 ? "PASS" : "FAIL");
	return (p1 && p2 && p3 && p4 && p5) ? 0 : 1;
}
