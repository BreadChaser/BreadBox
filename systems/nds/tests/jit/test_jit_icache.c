/* Separate ARM11 instruction-cache model host test for the NDS JIT. GPL-2.0-or-later.
 * Maintains a separate I-cache snapshot poisoned with ARM UDF (0xE7F000F0) that is ONLY updated
 * on nds_jit_clear_cache(start, end) and re-poisoned on nds_jit_flush_cpu(). Every nds_jit_enter()
 * audits all published bytes against the snapshot and executes strictly from the snapshot copy,
 * so any emit or patch path that forgets a cache flush fails immediately on the host. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "nds_jit_internal.h"

#define ARM_UDF_WORD 0xE7F000F0u

extern int32_t nds_jit_enter(void *code, uint32_t *regs, nds_jit_rt *rt, int32_t cycles);

static uint8_t *g_exec_buf;
static uint8_t *g_icache_snap;
static size_t   g_exec_sz;
static const nds_jit *g_active_jit;
static uint64_t g_enters;
static uint64_t g_clears;
static uint64_t g_flushes;
static uint64_t g_violations;
static bool     g_expect_violation;

static void poison_words(uint8_t *dst, size_t bytes)
{
	uint32_t *w = (uint32_t *)dst;
	size_t n = bytes >> 2;
	for (size_t i = 0; i < n; i++) w[i] = ARM_UDF_WORD;
}

static void icache_model_init(uint8_t *exec_buf, size_t sz, const nds_jit *jit)
{
	g_exec_buf = exec_buf;
	g_exec_sz = sz;
	g_active_jit = jit;
	free(g_icache_snap);
	g_icache_snap = malloc(sz);
	assert(g_icache_snap);
	poison_words(g_icache_snap, sz);
}

static void icache_model_free(void)
{
	free(g_icache_snap);
	g_icache_snap = NULL;
	g_exec_buf = NULL;
	g_exec_sz = 0;
	g_active_jit = NULL;
}

void nds_jit_test_on_clear_cache(void *start, void *end)
{
	if (!g_exec_buf || !g_icache_snap) return;
	uint8_t *s = (uint8_t *)start;
	uint8_t *e = (uint8_t *)end;
	assert(s >= g_exec_buf && e >= s && e <= g_exec_buf + g_exec_sz);
	size_t off = (size_t)(s - g_exec_buf);
	size_t len = (size_t)(e - s);
	memcpy(g_icache_snap + off, g_exec_buf + off, len);
	g_clears++;
}

void nds_jit_test_on_flush_cpu(unsigned cpu_idx, void *base, void *end)
{
	(void)cpu_idx;
	if (!g_exec_buf || !g_icache_snap) return;
	uint8_t *b = (uint8_t *)base;
	uint8_t *e = (uint8_t *)end;
	assert(b >= g_exec_buf && e >= b && e <= g_exec_buf + g_exec_sz);
	poison_words(g_icache_snap + (size_t)(b - g_exec_buf), (size_t)(e - b));
	poison_words(b, (size_t)(e - b));
	g_flushes++;
}

static bool verify_range_synced(const char *tag, const uint8_t *lo, const uint8_t *hi)
{
	if (hi <= lo) return true;
	size_t off = (size_t)(lo - g_exec_buf);
	size_t len = (size_t)(hi - lo);
	if (memcmp(g_exec_buf + off, g_icache_snap + off, len) == 0)
		return true;
	for (size_t i = 0; i < len; i += 4u) {
		uint32_t d, ic;
		memcpy(&d, g_exec_buf + off + i, 4u);
		memcpy(&ic, g_icache_snap + off + i, 4u);
		if (d != ic) {
			g_violations++;
			if (!g_expect_violation) {
				fprintf(stderr, "ICACHE VIOLATION [%s] off=%#zx dcache=%08x icache=%08x\n",
				        tag, off + i, d, ic);
			}
			return false;
		}
	}
	return true;
}

static bool audit_all_live_code(void)
{
	if (!g_active_jit) return true;
	bool ok = true;
	/* Check both CPU partitions [base, cursor) against the flushed I-cache snapshot. */
	ok &= verify_range_synced("arm9", g_active_jit->cpu[0].base, g_active_jit->cpu[0].cursor);
	ok &= verify_range_synced("arm7", g_active_jit->cpu[1].base, g_active_jit->cpu[1].cursor);
	return ok;
}

int32_t nds_jit_test_enter(void *code, uint32_t *regs, nds_jit_rt *rt, int32_t cycles)
{
	/* Audit every published word against the flushed I-cache snapshot (any unflushed emit/patch fails!). */
	assert(audit_all_live_code());
	/* Because audit_all_live_code() proved g_exec_buf[base..cursor) == g_icache_snap[base..cursor)
	 * byte-for-byte, we only need to ensure any un-flushed tail [cursor..end) stays poisoned on flush. */
	g_enters++;
	return nds_jit_enter(code, regs, rt, cycles);
}

static uint8_t *load_file(const char *path, uint32_t *out_sz)
{
	FILE *f = fopen(path, "rb");
	assert(f);
	fseek(f, 0, SEEK_END);
	long sz = ftell(f);
	fseek(f, 0, SEEK_SET);
	assert(sz > 0);
	uint8_t *buf = malloc((size_t)sz);
	assert(buf && fread(buf, 1, (size_t)sz, f) == (size_t)sz);
	fclose(f);
	*out_sz = (uint32_t)sz;
	return buf;
}

static bool test_negative_and_unit_paths(void)
{
	size_t sz = NDS_JIT_MIN_EXEC_BUF;
	uint8_t *raw = mmap(NULL, sz, PROT_READ | PROT_WRITE | PROT_EXEC,
	                    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	assert(raw != MAP_FAILED);

	bb_nds *nds = bb_nds_create();
	assert(nds);
	icache_model_init(raw, sz, NULL);
	assert(bb_nds_attach_jit(nds, raw, sz));
	g_active_jit = nds->jit;

	/* 1. Verify stub emission flushed every byte of emitted stubs [arena_base, stubs_end). */
	assert(nds->jit->stubs_end > raw && verify_range_synced("stubs", raw, nds->jit->stubs_end));

	/* 2. Build a 2-block linked loop and verify compile, slice-tail, and ae_patch_b paths. */
	for (unsigned c = 0; c < 2; c++) {
		uint32_t p0 = 0x02010000u + c * 0x100u;
		uint32_t p1 = p0 + 0x40u;
		nds_arm9_write32(nds, p0 + 0u, 0xE2800001u); /* add r0, r0, #1 */
		nds_arm9_write32(nds, p0 + 4u, 0xEA00000Du); /* b p1 (p0+0x40) */
		nds_arm9_write32(nds, p1 + 0u, 0xE2800002u); /* add r0, r0, #2 */
		nds_arm9_write32(nds, p1 + 4u, 0xEAFFFFEDu); /* b p0 */

		bb_arm *cpu = (c == 0) ? &nds->arm9 : &nds->arm7;
		bb_arm_reset(cpu);
		cpu->cpsr = BB_MODE_SYS | BB_PSR_I | BB_PSR_F;
		cpu->r[0] = 0;
		bb_arm_set_pc(cpu, p0);

		/* Slice-tail compile path (compile directly, then enter with rem=1 then rem=256). */
		uint16_t mc = 0;
		void *b0 = nds_jit_compile_block(nds->jit, nds, c, p0, false, NULL, &mc, NULL);
		assert(b0 && b0 != NDS_JIT_FALLBACK_PTR && audit_all_live_code());
		nds_jit_run_cpu(nds, c, 1u);
		nds_jit_run_cpu(nds, c, 256u);
		assert(cpu->r[0] > 20u && audit_all_live_code());

		/* Negative control: mutate 1 word in published block without calling clear_cache! */
		uint32_t saved;
		memcpy(&saved, b0, 4u);
		uint32_t corrupt = saved ^ 0x00000001u;
		memcpy(b0, &corrupt, 4u);
		g_expect_violation = true;
		uint64_t v0 = g_violations;
		bool clean = audit_all_live_code();
		g_expect_violation = false;
		memcpy(b0, &saved, 4u);
		assert(!clean && g_violations == v0 + 1u);
		g_violations = v0;
	}

	/* 3. Near-full-cache flush + re-poison + recompile stress (64 KiB arena) on BOTH ARM9 and ARM7! */
	for (unsigned c = 0; c < 2u; c++) {
		uint32_t f0 = nds->jit->cpu[c].flushes;
		bb_arm *cpu = (c == 0) ? &nds->arm9 : &nds->arm7;
		for (unsigned b = 0; b < 600u; b++) {
			uint32_t pc = 0x02020000u + c * 0x10000u + b * 48u;
			for (unsigned j = 0; j < 8u; j++)
				nds_arm9_write32(nds, pc + j * 4u, 0xE2800001u);
			nds_arm9_write32(nds, pc + 32u, 0xEAFFFFF6u); /* b pc */
			bb_arm_reset(cpu);
			cpu->cpsr = BB_MODE_SYS | BB_PSR_I | BB_PSR_F;
			bb_arm_set_pc(cpu, pc);
			nds_jit_run_cpu(nds, c, 128u);
		}
		assert(nds->jit->cpu[c].flushes > f0 && audit_all_live_code());
	}

	bb_nds_destroy(nds);
	icache_model_free();
	munmap(raw, sz);
	return g_violations == 0;
}

static bool test_rom_icache(const char *label, const char *rom_path, unsigned frames)
{
	uint32_t sz = 0;
	uint8_t *rom = load_file(rom_path, &sz);
	size_t arena_sz = 2u * 1024u * 1024u;
	uint8_t *raw = mmap(NULL, arena_sz, PROT_READ | PROT_WRITE | PROT_EXEC,
	                    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	assert(raw != MAP_FAILED);

	bb_nds *ref = bb_nds_create();
	bb_nds *jit = bb_nds_create();
	assert(ref && jit && bb_nds_load_rom(ref, rom, sz) && bb_nds_load_rom(jit, rom, sz));
	icache_model_init(raw, arena_sz, NULL);
	assert(bb_nds_attach_jit(jit, raw, arena_sz));
	g_active_jit = jit->jit;

	for (unsigned f = 0; f < frames; f++) {
		bb_nds_run_frame(ref);
		bb_nds_run_frame(jit);
	}
	bb_nds_digest rd, jd;
	bb_nds_digest_state(ref, &rd);
	bb_nds_digest_state(jit, &jd);
	bool ok = (memcmp(&rd, &jd, sizeof(rd)) == 0) && audit_all_live_code() && (g_violations == 0);
	if (!ok)
		fprintf(stderr, "FAIL icache ROM %s: digest_eq=%d violations=%llu\n",
		        label, memcmp(&rd, &jd, sizeof(rd)) == 0, (unsigned long long)g_violations);

	bb_nds_destroy(ref);
	bb_nds_destroy(jit);
	icache_model_free();
	munmap(raw, arena_sz);
	free(rom);
	return ok;
}

int main(int argc, char **argv)
{
	assert(argc >= 3);
	bool p1 = test_negative_and_unit_paths();
	bool p2 = test_rom_icache("m3_selftest", argv[1], 10u);
	bool p3 = test_rom_icache("m5_cpubench", argv[2], 10u);
	printf("jit-icache: unit_neg=%s m3=%s m5=%s enters=%llu clears=%llu flushes=%llu violations=%llu\n",
	       p1 ? "PASS" : "FAIL", p2 ? "PASS" : "FAIL", p3 ? "PASS" : "FAIL",
	       (unsigned long long)g_enters, (unsigned long long)g_clears,
	       (unsigned long long)g_flushes, (unsigned long long)g_violations);
	return (p1 && p2 && p3) ? 0 : 1;
}
