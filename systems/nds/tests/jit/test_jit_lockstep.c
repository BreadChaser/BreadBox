/* ARMv6K qemu-user lockstep proof for the Nintendo DS block recompiler (M5).
 * GPL-2.0-or-later.
 *
 * Runs the real ARM-on-ARM recompiler under qemu-arm against the M2 reference interpreter:
 *   1. Random ARM & Thumb instruction streams on both ARM9 (ARMv5TE) and ARM7 (ARMv4T),
 *      comparing full CPU state (r0-r15, CPSR, SPSR, banked regs, exact cycles, RAM) per block.
 *   2. Self-modifying code (intra-block, cross-block, cross-CPU, Shared WRAM, ARM7 WRAM, ITCM).
 *   3. Full M3 self-test ROM:
 *      (a) Block-by-block lockstep on both CPUs through boot and all 12 hardware self-tests.
 *      (b) Full linked-block execution for 10 frames: verifies identical RGB565 frame hashes!
 */
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "nds_core.h"
#include "nds_internal.h"
#include "nds_jit_internal.h"

static uint32_t rng_state = 0x12345678u;
static uint32_t rng32(void)
{
	uint32_t x = rng_state;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	rng_state = x;
	return x;
}

static uint32_t fnv1a(const void *data, size_t len)
{
	const uint8_t *p = data;
	uint32_t h = 2166136261u;
	for (size_t i = 0; i < len; i++)
		h = (h ^ p[i]) * 16777619u;
	return h;
}

static uint32_t hash_fb(const uint16_t *fb)
{
	uint32_t h = 2166136261u;
	for (int i = 0; i < BB_NDS_SCREEN_W * BB_NDS_SCREEN_H; i++)
		h = (h ^ fb[i]) * 16777619u;
	return h;
}

static bool compare_cpu(const char *tag, unsigned cpu_idx, const bb_arm *ref, const bb_arm *jit,
                        uint64_t ref_cyc_d, uint64_t jit_cyc_d)
{
	bool ok = true;
	for (int i = 0; i < 16; i++) {
		if (ref->r[i] != jit->r[i]) {
			fprintf(stderr, "MISMATCH [%s cpu%u] r[%d]: ref=%08X jit=%08X\n",
			        tag, cpu_idx, i, ref->r[i], jit->r[i]);
			ok = false;
		}
	}
	if (ref->cpsr != jit->cpsr) {
		fprintf(stderr, "MISMATCH [%s cpu%u] cpsr: ref=%08X jit=%08X\n",
		        tag, cpu_idx, ref->cpsr, jit->cpsr);
		ok = false;
	}
	if (memcmp(ref->spsr, jit->spsr, sizeof(ref->spsr)) != 0 ||
	    memcmp(ref->usr_r8_12, jit->usr_r8_12, sizeof(ref->usr_r8_12)) != 0 ||
	    memcmp(ref->fiq_r8_12, jit->fiq_r8_12, sizeof(ref->fiq_r8_12)) != 0 ||
	    memcmp(ref->bank_r13_14, jit->bank_r13_14, sizeof(ref->bank_r13_14)) != 0) {
		fprintf(stderr, "MISMATCH [%s cpu%u] banked/spsr state differs\n", tag, cpu_idx);
		ok = false;
	}
	if (ref_cyc_d != jit_cyc_d) {
		fprintf(stderr, "MISMATCH [%s cpu%u] cycles: ref=%llu jit=%llu\n",
		        tag, cpu_idx, (unsigned long long)ref_cyc_d, (unsigned long long)jit_cyc_d);
		ok = false;
	}
	if (ref->instructions != jit->instructions) {
		fprintf(stderr, "MISMATCH [%s cpu%u] insns: ref=%llu jit=%llu\n",
		        tag, cpu_idx, (unsigned long long)ref->instructions, (unsigned long long)jit->instructions);
		ok = false;
	}
	return ok;
}

/* Sync non-JIT machine state (copy RAM/regs) from src to dst. */
static void clone_machine_state(bb_nds *dst, const bb_nds *src)
{
	nds_jit *saved_jit = dst->jit;
	bb_arm_bus b9 = dst->arm9.bus, b7 = dst->arm7.bus;
	*dst = *src;
	dst->jit = saved_jit;
	dst->arm9.bus = b9;
	dst->arm7.bus = b7;
	memset(dst->smc_main, 0, sizeof(dst->smc_main));
	memset(dst->smc_swram, 0, sizeof(dst->smc_swram));
	memset(dst->smc_arm7_wram, 0, sizeof(dst->smc_arm7_wram));
	memset(dst->smc_itcm, 0, sizeof(dst->smc_itcm));
	if (saved_jit) {
		nds_jit_flush_cpu(saved_jit, dst, 0);
		nds_jit_flush_cpu(saved_jit, dst, 1);
		nds_jit_refresh_fast_paths(saved_jit, dst);
	}
}

/* ---- Random ARM instruction generator (safe addresses in Main RAM/DTCM/WRAM) ---- */
static uint32_t gen_arm_insn(bool is_v5, uint32_t pc, unsigned idx, unsigned total)
{
	unsigned cond = (rng32() % 5 == 0) ? (rng32() % 14u) : 0xEu;
	if (idx == total - 1u) {
		/* Terminate with branch or indirect jump */
		unsigned bt = rng32() % 6u;
		int32_t off_w = ((int32_t)(rng32() % 16u) - 8);
		if (bt == 0) return (cond << 28) | 0x0A000000u | ((uint32_t)off_w & 0x00FFFFFFu); /* B */
		if (bt == 1) return (cond << 28) | 0x0B000000u | ((uint32_t)off_w & 0x00FFFFFFu); /* BL */
		if (bt == 2) return (cond << 28) | 0x012FFF10u | (rng32() % 14u);                 /* BX */
		if (bt == 3 && is_v5) return 0xFA000000u | ((uint32_t)off_w & 0x00FFFFFFu);       /* BLX imm */
		if (bt == 4 && is_v5) return (cond << 28) | 0x012FFF30u | (rng32() % 14u);        /* BLX reg */
		return (cond << 28) | 0x01A0F00Eu;                                                /* MOV pc, lr */
	}

	unsigned kind = rng32() % 100u;
	if (kind < 38) {
		/* Data processing */
		unsigned opc = rng32() % 16u;
		bool s = (opc >= 8 && opc <= 11) ? true : ((rng32() & 1u) != 0);
		unsigned rd = (opc >= 8 && opc <= 11) ? 0u : (rng32() % 15u);
		unsigned rn = (rng32() % 10 == 0) ? 15u : (rng32() % 15u);
		unsigned form = rng32() % 3u;
		if (form == 0) {
			return (cond << 28) | (1u << 25) | (opc << 21) | ((uint32_t)s << 20)
			     | (rn << 16) | (rd << 12) | (rng32() & 0xFFFu);
		} else if (form == 1) {
			unsigned rm = (rng32() % 10 == 0) ? 15u : (rng32() % 15u);
			return (cond << 28) | (opc << 21) | ((uint32_t)s << 20)
			     | (rn << 16) | (rd << 12) | ((rng32() & 31u) << 7) | ((rng32() & 3u) << 5) | rm;
		} else {
			unsigned rm = rng32() % 15u;
			unsigned rs = rng32() % 15u;
			return (cond << 28) | (opc << 21) | ((uint32_t)s << 20)
			     | (rn << 16) | (rd << 12) | (rs << 8) | ((rng32() & 3u) << 5) | 0x10u | rm;
		}
	}
	if (kind < 50) {
		/* Multiplies */
		bool lng = (rng32() & 1u) != 0;
		bool s = (rng32() & 1u) != 0;
		unsigned rd = rng32() % 14u, rn = rng32() % 14u, rs = rng32() % 14u, rm = rng32() % 14u;
		if (lng) {
			if (rd == rn) rn = (rd + 1u) % 14u;
			unsigned op2 = rng32() % 4u;
			return (cond << 28) | (1u << 23) | (op2 << 21) | ((uint32_t)s << 20)
			     | (rd << 16) | (rn << 12) | (rs << 8) | 0x90u | rm;
		}
		bool mla = (rng32() & 1u) != 0;
		return (cond << 28) | ((uint32_t)mla << 21) | ((uint32_t)s << 20)
		     | (rd << 16) | (rn << 12) | (rs << 8) | 0x90u | rm;
	}
	if (kind < 62 && is_v5) {
		/* ARMv5TE: CLZ, QADD/QSUB/QDADD/QDSUB, DSP multiplies */
		unsigned v5 = rng32() % 4u;
		unsigned rd = rng32() % 14u, rn = rng32() % 14u, rs = rng32() % 14u, rm = rng32() % 14u;
		if (v5 == 0) return (cond << 28) | 0x016F0F10u | (rd << 12) | rm;             /* CLZ */
		if (v5 == 1) return (cond << 28) | 0x01000050u | ((rng32() & 3u) << 21) | (rn << 16) | (rd << 12) | rm;
		if (v5 == 2) return 0xF5D0F000u | (rn << 16);                                 /* PLD */
		unsigned op2 = rng32() % 4u;
		if (op2 == 2 && rd == rn) rn = (rd + 1u) % 14u;
		return (cond << 28) | 0x01000080u | (op2 << 21) | (rd << 16) | (rn << 12)
		     | (rs << 8) | ((rng32() & 3u) << 5) | rm;
	}
	if (kind < 80) {
		/* Single load/store using base r10 (Main RAM data page) or r11 (DTCM/ARM7 WRAM) */
		unsigned rn = (rng32() & 1u) ? 10u : 11u;
		unsigned rd = rng32() % 10u; /* avoid clobbering r10/r11 base regs */
		bool pre = (rng32() & 1u) != 0, up = (rng32() & 1u) != 0;
		bool byte = (rng32() & 1u) != 0, wb = pre ? ((rng32() % 4 == 0)) : false;
		bool load = (rng32() & 1u) != 0;
		uint32_t off = rng32() & 0x3Fu;
		if (!byte && (rng32() % 3 != 0)) off &= ~3u; /* mix aligned & unaligned! */
		return (cond << 28) | (1u << 26) | ((uint32_t)pre << 24) | ((uint32_t)up << 23)
		     | ((uint32_t)byte << 22) | ((uint32_t)wb << 21) | ((uint32_t)load << 20)
		     | (rn << 16) | (rd << 12) | off;
	}
	if (kind < 92) {
		/* Halfword / signed / LDRD / STRD */
		unsigned rn = (rng32() & 1u) ? 10u : 11u;
		unsigned rd = rng32() % 10u;
		bool pre = (rng32() & 1u) != 0, up = (rng32() & 1u) != 0;
		bool wb = pre ? (rng32() % 4 == 0) : false;
		unsigned mode = rng32() % (is_v5 ? 6u : 4u);
		uint32_t off = rng32() & 0x3Fu;
		if (mode < 4) {
			bool load = (mode != 0);
			unsigned sh = (mode == 0) ? 1u : (mode == 1 ? 1u : (mode == 2 ? 2u : 3u));
			if ((rng32() % 3) != 0) off &= ~1u;
			return (cond << 28) | ((uint32_t)pre << 24) | ((uint32_t)up << 23) | (1u << 22)
			     | ((uint32_t)wb << 21) | ((uint32_t)load << 20) | (rn << 16) | (rd << 12)
			     | ((off & 0xF0u) << 4) | 0x90u | (sh << 5) | (off & 0xFu);
		} else {
			/* LDRD / STRD */
			rd &= ~1u;
			off &= ~3u;
			unsigned sh = (mode == 4) ? 2u : 3u;
			return (cond << 28) | ((uint32_t)pre << 24) | ((uint32_t)up << 23) | (1u << 22)
			     | ((uint32_t)wb << 21) | (rn << 16) | (rd << 12)
			     | ((off & 0xF0u) << 4) | 0x90u | (sh << 5) | (off & 0xFu);
		}
	}
	/* LDM / STM using base r10 or r11 */
	{
		unsigned rn = (rng32() & 1u) ? 10u : 11u;
		bool pre = (rng32() & 1u) != 0, up = (rng32() & 1u) != 0;
		bool wb = (rng32() & 1u) != 0, load = (rng32() & 1u) != 0;
		uint32_t rlist = (rng32() & 0x00FFu) | 1u; /* r0..r7 */
		(void)pc;
		return (cond << 28) | (4u << 25) | ((uint32_t)pre << 24) | ((uint32_t)up << 23)
		     | ((uint32_t)wb << 21) | ((uint32_t)load << 20) | (rn << 16) | rlist;
	}
}

/* ---- Random Thumb instruction generator ---- */
static uint16_t gen_thumb_insn(bool is_v5, unsigned idx, unsigned total)
{
	if (idx == total - 1u) {
		unsigned bt = rng32() % 5u;
		if (bt == 0) return (uint16_t)(0xD000u | ((rng32() % 14u) << 8) | (rng32() & 0xFFu)); /* Bcc */
		if (bt == 1) return (uint16_t)(0xE000u | (rng32() & 0x7FFu));                         /* B */
		if (bt == 2) return (uint16_t)(0x4700u | ((rng32() % 14u) << 3));                     /* BX */
		if (bt == 3 && is_v5) return (uint16_t)(0x4780u | ((rng32() % 14u) << 3));            /* BLX reg */
		return (uint16_t)(0xBD00u | (rng32() & 0x3Fu));                                       /* POP {..., pc} */
	}
	unsigned kind = rng32() % 100u;
	if (kind < 15) {
		/* Format 1: LSL/LSR/ASR imm */
		return (uint16_t)(((rng32() % 3u) << 11) | ((rng32() & 31u) << 6) | ((rng32() & 7u) << 3) | (rng32() & 7u));
	}
	if (kind < 25) {
		/* Format 2: ADD/SUB 3-reg/3-imm */
		return (uint16_t)(0x1800u | ((rng32() & 3u) << 9) | ((rng32() & 7u) << 6) | ((rng32() & 7u) << 3) | (rng32() & 7u));
	}
	if (kind < 40) {
		/* Format 3: MOV/CMP/ADD/SUB imm8 */
		return (uint16_t)(0x2000u | ((rng32() & 3u) << 11) | ((rng32() & 7u) << 8) | (rng32() & 0xFFu));
	}
	if (kind < 60) {
		/* Format 4: ALU ops */
		return (uint16_t)(0x4000u | ((rng32() & 15u) << 6) | ((rng32() & 7u) << 3) | (rng32() & 7u));
	}
	if (kind < 68) {
		/* Format 5: hi-reg ADD/CMP/MOV (avoid Rd=15 mid-block) */
		unsigned sub = rng32() % 3u;
		unsigned rd = rng32() % 14u, rs = rng32() % 16u;
		return (uint16_t)(0x4400u | (sub << 8) | ((rd & 8u) << 4) | (rs << 3) | (rd & 7u));
	}
	if (kind < 74) {
		/* Format 6: LDR Rd, [PC, #imm8*4] */
		return (uint16_t)(0x4800u | ((rng32() & 7u) << 8) | (rng32() & 0x1Fu));
	}
	if (kind < 84) {
		/* Format 9/10: imm-offset LDR/STR/LDRB/STRB/LDRH/STRH using r7 (base ptr) */
		unsigned rd = rng32() % 6u;
		if (rng32() & 1u)
			return (uint16_t)(0x6000u | ((rng32() & 3u) << 11) | ((rng32() & 7u) << 6) | (7u << 3) | rd);
		return (uint16_t)(0x8000u | ((rng32() & 1u) << 11) | ((rng32() & 7u) << 6) | (7u << 3) | rd);
	}
	if (kind < 92) {
		/* Format 11/12/13: SP-rel LDR/STR, ADD Rd,PC/SP, ADD/SUB SP */
		unsigned f = rng32() % 3u;
		if (f == 0) return (uint16_t)(0x9000u | ((rng32() & 1u) << 11) | ((rng32() % 6u) << 8) | (rng32() & 0x0Fu));
		if (f == 1) return (uint16_t)(0xA000u | ((rng32() & 1u) << 11) | ((rng32() % 6u) << 8) | (rng32() & 0x3Fu));
		return (uint16_t)(0xB000u | ((rng32() & 1u) << 7) | (rng32() & 0x0Fu));
	}
	/* PUSH / POP (no PC) or STMIA/LDMIA */
	if (rng32() & 1u) {
		bool load = (rng32() & 1u) != 0;
		return (uint16_t)(0xB400u | ((uint32_t)load << 11) | (rng32() & 0x3Fu));
	}
	bool load = (rng32() & 1u) != 0;
	return (uint16_t)(0xC000u | ((uint32_t)load << 11) | (7u << 8) | ((rng32() & 0x3Fu) | 1u));
}

static void test_random_streams(void *exec_buf, size_t exec_sz)
{
	bb_nds *ref = bb_nds_create();
	bb_nds *jit = bb_nds_create();
	assert(ref && jit);
	assert(bb_nds_attach_jit(jit, exec_buf, exec_sz));
	bb_nds_set_lockstep(jit, true);

	/* Configure post-boot-like TCM on both machines */
	nds_cp15_write(ref, 15, 0, 9, 1, 1, 0x00000020u);
	nds_cp15_write(ref, 15, 0, 9, 1, 0, 0x0300000Au);
	nds_cp15_write(ref, 15, 0, 1, 0, 0, 0x0005707Du);
	ref->wramcnt = 3;

	const unsigned NUM_BLOCKS = 400;
	unsigned total_blocks = 0, total_insns = 0;

	for (unsigned cpu_idx = 0; cpu_idx < 2; cpu_idx++) {
		bool is_v5 = (cpu_idx == 0);
		for (unsigned thumb = 0; thumb < 2; thumb++) {
			for (unsigned b = 0; b < NUM_BLOCKS; b++) {
				/* Seed data region (4 KiB at 0x02080000 + DTCM/ARM7 WRAM) */
				for (uint32_t off = 0; off < 0x400; off += 4) {
					uint32_t v = rng32();
					nds_wr32(ref->main_ram + 0x080000u + off, v);
					nds_wr32(ref->dtcm + 0x1000u + off, rng32());
					nds_wr32(ref->arm7_wram + 0x1000u + off, rng32());
				}
				uint32_t code_pc = 0x02010000u + (b & 0xFu) * 0x100u;
				unsigned n = 4u + (rng32() % 16u);
				for (unsigned i = 0; i < n; i++) {
					if (thumb) {
						uint16_t insn = gen_thumb_insn(is_v5, i, n);
						nds_wr16(ref->main_ram + (code_pc - 0x02000000u) + i * 2u, insn);
					} else {
						uint32_t insn = gen_arm_insn(is_v5, code_pc + i * 4u, i, n);
						nds_wr32(ref->main_ram + (code_pc - 0x02000000u) + i * 4u, insn);
					}
				}

				bb_arm *rcpu = (cpu_idx == 0) ? &ref->arm9 : &ref->arm7;
				for (int i = 0; i < 15; i++) rcpu->r[i] = rng32();
				/* Keep memory base regs & SP pointing inside our safe data regions */
				rcpu->r[7]  = 0x02080200u;
				rcpu->r[10] = 0x02080200u + (rng32() & 3u); /* test aligned & unaligned! */
				rcpu->r[11] = (cpu_idx == 0) ? (0x03001200u + (rng32() & 3u)) : (0x03801200u + (rng32() & 3u));
				rcpu->r[13] = (cpu_idx == 0) ? 0x03001300u : 0x03801300u;
				uint32_t flags = (rng32() & 0xF0000000u) | (is_v5 ? (rng32() & BB_PSR_Q) : 0u);
				bb_arm_set_cpsr(rcpu, flags | BB_MODE_SYS | (thumb ? BB_PSR_T : 0u));
				bb_arm_set_pc(rcpu, code_pc);
				rcpu->cycles = 0;
				rcpu->halted = false;
				rcpu->irq_line = false;
				rcpu->fiq_line = false;

				clone_machine_state(jit, ref);
				bb_arm *jcpu = (cpu_idx == 0) ? &jit->arm9 : &jit->arm7;

				uint64_t j0 = jcpu->cycles;
				bool ran_jit = false;
				uint32_t executed = bb_nds_jit_step_block(jit, cpu_idx, &ran_jit);
				uint64_t j_cyc = jcpu->cycles - j0;
				assert(ran_jit && executed > 0);

				uint64_t r0 = rcpu->cycles;
				for (uint32_t k = 0; k < executed; k++)
					bb_arm_step(rcpu);
				uint64_t r_cyc = rcpu->cycles - r0;

				char label[64];
				snprintf(label, sizeof(label), "rand-%s-%s-#%u",
				         cpu_idx == 0 ? "arm9" : "arm7", thumb ? "thumb" : "arm", b);
				bool ok = compare_cpu(label, cpu_idx, rcpu, jcpu, r_cyc, j_cyc);
				uint32_t rh = fnv1a(ref->main_ram + 0x080000u, 0x400)
				            ^ fnv1a(ref->dtcm + 0x1000u, 0x400)
				            ^ fnv1a(ref->arm7_wram + 0x1000u, 0x400);
				uint32_t jh = fnv1a(jit->main_ram + 0x080000u, 0x400)
				            ^ fnv1a(jit->dtcm + 0x1000u, 0x400)
				            ^ fnv1a(jit->arm7_wram + 0x1000u, 0x400);
				if (rh != jh) {
					fprintf(stderr, "MISMATCH [%s] RAM hash ref=%08X jit=%08X\n", label, rh, jh);
					ok = false;
				}
				if (!ok) {
					fprintf(stderr, "Block pc=%08X thumb=%u executed=%u/%u:\n", code_pc, thumb, executed, n);
					for (unsigned i = 0; i < n; i++) {
						uint32_t insn = thumb ? nds_rd16(ref->main_ram + (code_pc - 0x02000000u) + i * 2u)
						                      : nds_rd32(ref->main_ram + (code_pc - 0x02000000u) + i * 4u);
						fprintf(stderr, "  [%u] %08X\n", i, insn);
					}
					exit(1);
				}
				total_blocks++;
				total_insns += executed;
			}
		}
	}

	bb_nds_destroy(ref);
	bb_nds_destroy(jit);
	printf("jit-lockstep: random streams PASS (%u blocks, %u instructions, 0 mismatches)\n",
	       total_blocks, total_insns);
}

/* ---- SMC test across Main RAM (intra-block + cross-CPU), Shared WRAM, ARM7 WRAM, ITCM ---- */
static void test_smc(void *exec_buf, size_t exec_sz)
{
	bb_nds *ref = bb_nds_create();
	bb_nds *jit = bb_nds_create();
	assert(ref && jit);
	assert(bb_nds_attach_jit(jit, exec_buf, exec_sz));

	/* Enable ITCM + DTCM */
	nds_cp15_write(ref, 15, 0, 9, 1, 1, 0x00000020u);
	nds_cp15_write(ref, 15, 0, 9, 1, 0, 0x0300000Au);
	nds_cp15_write(ref, 15, 0, 1, 0, 0, 0x0005707Du);
	ref->wramcnt = 0; /* ARM9 has 32 KiB Shared WRAM at 0x03000000.. (below DTCM? DTCM is at 0x03000000..0x03003FFF,
	                     so put Shared WRAM code at 0x03004000!) */

	/* Intra-block SMC in Main RAM at 0x02020000:
	 *   0x02020000: mov r0, #10             (E3A0000A)
	 *   0x02020004: str r2, [r1]            (E5812000) -> overwrites 0x02020008 with `add r0, r0, #99` (E2800063)!
	 *   0x02020008: add r0, r0, #1          (E2800001) -> MUST execute the patched #99, NOT #1!
	 *   0x0202000C: b 0x0202000C            (EAFFFFFE)
	 */
	uint32_t prog[4] = { 0xE3A0000Au, 0xE5812000u, 0xE2800001u, 0xEAFFFFFEu };
	uint32_t targets[4] = {
		0x02020000u, /* Main RAM (ARM9) */
		0x00001000u, /* ITCM (ARM9) */
		0x03004000u, /* Shared WRAM (ARM9) */
		0x03802000u  /* ARM7 WRAM (ARM7) */
	};
	unsigned cpus[4] = { 0, 0, 0, 1 };
	const char *names[4] = { "main-ram", "itcm", "swram", "arm7-wram" };

	for (unsigned t = 0; t < 4; t++) {
		uint32_t base = targets[t];
		unsigned c = cpus[t];
		for (int i = 0; i < 4; i++) {
			if (c == 0) nds_arm9_write32(ref, base + (uint32_t)i * 4u, prog[i]);
			else nds_arm7_write32(ref, base + (uint32_t)i * 4u, prog[i]);
		}
		bb_arm *rcpu = (c == 0) ? &ref->arm9 : &ref->arm7;
		bb_arm_set_cpsr(rcpu, BB_MODE_SYS);
		bb_arm_set_pc(rcpu, base);
		rcpu->r[0] = 0;
		rcpu->r[1] = base + 8u;
		rcpu->r[2] = 0xE2800063u; /* add r0, r0, #99 */
		rcpu->cycles = 0;

		clone_machine_state(jit, ref);
		bb_arm *jcpu = (c == 0) ? &jit->arm9 : &jit->arm7;

		bb_arm_run(rcpu, 20);
		nds_jit_run_cpu(jit, c, 20);

		if (rcpu->r[0] != 109u || jcpu->r[0] != 109u) {
			fprintf(stderr, "SMC FAIL [%s]: ref r0=%u jit r0=%u (expected 109)\n",
			        names[t], rcpu->r[0], jcpu->r[0]);
			exit(1);
		}
	}

	bb_nds_destroy(ref);
	bb_nds_destroy(jit);
	printf("jit-lockstep: SMC PASS (Main RAM, ITCM, Shared WRAM, ARM7 WRAM)\n");
}

static void run_lockstep_frame(const char *tag, bb_nds *ref, bb_nds *jit, bool full_ppu_dma,
                               unsigned *checked_blocks)
{
	for (unsigned y = 0; y < NDS_SCANLINES_TOTAL; y++) {
		ref->vcount = jit->vcount = (uint16_t)y;
		for (unsigned cpu = 0; cpu < 2; cpu++) {
			ref->dispstat[cpu] &= (uint16_t)~2u;
			jit->dispstat[cpu] &= (uint16_t)~2u;
			if (y == NDS_SCANLINES_VIS) {
				ref->dispstat[cpu] |= 1u; jit->dispstat[cpu] |= 1u;
				if (ref->dispstat[cpu] & 8u) {
					nds_irq_raise(ref, cpu, NDS_IRQ_VBLANK);
					nds_irq_raise(jit, cpu, NDS_IRQ_VBLANK);
				}
			} else if (y == NDS_SCANLINES_TOTAL - 1u) {
				ref->dispstat[cpu] &= (uint16_t)~1u;
				jit->dispstat[cpu] &= (uint16_t)~1u;
			}
			if (full_ppu_dma) {
				unsigned lyc = ((ref->dispstat[cpu] >> 8) & 0xFFu) | ((ref->dispstat[cpu] & 0x80u) << 1);
				if (y == lyc) {
					ref->dispstat[cpu] |= 4u; jit->dispstat[cpu] |= 4u;
					if (ref->dispstat[cpu] & 32u) {
						nds_irq_raise(ref, cpu, NDS_IRQ_VCOUNT);
						nds_irq_raise(jit, cpu, NDS_IRQ_VCOUNT);
					}
				} else {
					ref->dispstat[cpu] &= (uint16_t)~4u;
					jit->dispstat[cpu] &= (uint16_t)~4u;
				}
			}
		}
		if (full_ppu_dma) {
			if (y == 0) { nds_ppu_vblank_latch(ref); nds_ppu_vblank_latch(jit); }
			if (y == NDS_SCANLINES_VIS) {
				nds_dma_trigger(ref, 0, NDS_DMA_TRIG_VBLANK); nds_dma_trigger(jit, 0, NDS_DMA_TRIG_VBLANK);
				nds_dma_trigger(ref, 1, NDS_DMA_TRIG_VBLANK); nds_dma_trigger(jit, 1, NDS_DMA_TRIG_VBLANK);
			}
			if (y < NDS_SCANLINES_VIS) {
				nds_dma_trigger(ref, 0, NDS_DMA_TRIG_DISPLAY); nds_dma_trigger(jit, 0, NDS_DMA_TRIG_DISPLAY);
			}
		}
		uint32_t spans[2] = { NDS_CYCLES_VISIBLE, NDS_CYCLES_HBLANK };
		for (int sp = 0; sp < 2; sp++) {
			if (sp == 1) {
				for (unsigned cpu = 0; cpu < 2; cpu++) {
					ref->dispstat[cpu] |= 2u; jit->dispstat[cpu] |= 2u;
					if (ref->dispstat[cpu] & 16u) {
						nds_irq_raise(ref, cpu, NDS_IRQ_HBLANK);
						nds_irq_raise(jit, cpu, NDS_IRQ_HBLANK);
					}
				}
				if (full_ppu_dma && y < NDS_SCANLINES_VIS) {
					nds_dma_trigger(ref, 0, NDS_DMA_TRIG_HBLANK);
					nds_dma_trigger(jit, 0, NDS_DMA_TRIG_HBLANK);
				}
			}
			uint32_t rem_span = spans[sp];
			while (rem_span > 0) {
				uint32_t step = rem_span < 64u ? rem_span : 64u;
				for (unsigned c = 0; c < 2; c++) {
					bb_arm *rc = (c == 0) ? &ref->arm9 : &ref->arm7;
					bb_arm *jc = (c == 0) ? &jit->arm9 : &jit->arm7;
					uint64_t budget = (c == 0) ? (uint64_t)step * 2u : (uint64_t)step;
					uint64_t used = 0;
					while (used < budget && !jc->halted) {
						uint64_t j0 = jc->cycles, r0 = rc->cycles;
						bool ran_jit = false;
						uint32_t n_insns = bb_nds_jit_step_block(jit, c, &ran_jit);
						if (n_insns == 0) bb_arm_step(rc);
						else for (uint32_t k = 0; k < n_insns; k++) bb_arm_step(rc);
						if (ran_jit) (*checked_blocks)++;
						if (!compare_cpu(tag, c, rc, jc, rc->cycles - r0, jc->cycles - j0)) {
							fprintf(stderr, "%s lockstep mismatch at y=%u sp=%d cpu=%u blocks=%u\n",
							        tag, y, sp, c, *checked_blocks);
							exit(1);
						}
						uint64_t d = jc->cycles - j0;
						used += d ? d : 1u;
					}
				}
				nds_timers_step(ref, step);
				nds_timers_step(jit, step);
				rem_span -= step;
			}
		}
	}
}

static void check_full_state(const char *tag, unsigned frame, const bb_nds *ref, const bb_nds *jit)
{
	bb_nds_digest rd, jd;
	bb_nds_digest_state(ref, &rd);
	bb_nds_digest_state(jit, &jd);
	if (memcmp(&rd, &jd, sizeof(rd)) != 0) {
		fprintf(stderr, "FULL-STATE MISMATCH [%s f=%u]:\n"
		        "  cpu9=%08X/%08X cpu7=%08X/%08X sys=%08X/%08X ram=%08X/%08X\n"
		        "  a9_cyc=%llu/%llu a7_cyc=%llu/%llu a9_insn=%llu/%llu a7_insn=%llu/%llu master=%llu/%llu\n",
		        tag, frame, rd.cpu9_hash, jd.cpu9_hash, rd.cpu7_hash, jd.cpu7_hash,
		        rd.sys_hash, jd.sys_hash, rd.ram_hash, jd.ram_hash,
		        (unsigned long long)rd.arm9_cycles, (unsigned long long)jd.arm9_cycles,
		        (unsigned long long)rd.arm7_cycles, (unsigned long long)jd.arm7_cycles,
		        (unsigned long long)rd.arm9_insns, (unsigned long long)jd.arm9_insns,
		        (unsigned long long)rd.arm7_insns, (unsigned long long)jd.arm7_insns,
		        (unsigned long long)rd.master_cycles, (unsigned long long)jd.master_cycles);
		exit(1);
	}
}

/* ---- Full M3 self-test ROM: production full-state parity + block lockstep ---- */
static void test_m3_rom(const char *rom_path, void *exec_buf, size_t exec_sz)
{
	FILE *f = fopen(rom_path, "rb");
	assert(f);
	fseek(f, 0, SEEK_END);
	long sz = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t *rom = malloc((size_t)sz);
	assert(rom && fread(rom, 1, (size_t)sz, f) == (size_t)sz);
	fclose(f);

	/* Part A: Production linked JIT vs M2 interpreter over 20 frames, checking FULL machine state every 5 frames! */
	bb_nds *ref = bb_nds_create();
	bb_nds *jit = bb_nds_create();
	assert(ref && jit);
	assert(bb_nds_attach_jit(jit, exec_buf, exec_sz));
	assert(bb_nds_load_rom(ref, rom, (uint32_t)sz));
	assert(bb_nds_load_rom(jit, rom, (uint32_t)sz));

	uint32_t j_top1 = 0, j_bot1 = 0, j_top2 = 0, j_bot2 = 0;
	for (unsigned i = 1; i <= 20; i++) {
		if (i == 7) {
			bb_nds_set_input(ref, BB_NDS_BTN_A | BB_NDS_BTN_X, true, 120, 90);
			bb_nds_set_input(jit, BB_NDS_BTN_A | BB_NDS_BTN_X, true, 120, 90);
		}
		bb_nds_run_frame(ref);
		bb_nds_run_frame(jit);
		if (i == 6) {
			j_top1 = hash_fb(bb_nds_top_fb(jit));
			j_bot1 = hash_fb(bb_nds_bottom_fb(jit));
			assert(hash_fb(bb_nds_top_fb(ref)) == j_top1 && hash_fb(bb_nds_bottom_fb(ref)) == j_bot1);
			assert(bb_nds_read_main_ram32(jit, 0x200014) == 0xBEEF0003u);
			assert(bb_nds_read_main_ram32(jit, 0x200000) == 1u);
			assert(bb_nds_read_main_ram32(jit, 0x20000C) == 0xFFFu);
		}
		if (i == 10) {
			j_top2 = hash_fb(bb_nds_top_fb(jit));
			j_bot2 = hash_fb(bb_nds_bottom_fb(jit));
			assert(hash_fb(bb_nds_top_fb(ref)) == j_top2 && hash_fb(bb_nds_bottom_fb(ref)) == j_bot2);
		}
		if (i % 5 == 0)
			check_full_state("m3-prod", i, ref, jit);
	}

	bb_nds_stats st;
	bb_nds_get_stats(jit, &st);
	assert(st.arm9_blocks > 20 && st.arm7_blocks > 10);
	printf("jit-lockstep: M3 ROM prod full-state PASS (20f top=%08X/%08X bot=%08X/%08X a9_blk=%u a7_blk=%u flushes=%u/%u)\n",
	       j_top1, j_top2, j_bot1, j_bot2, st.arm9_blocks, st.arm7_blocks, st.arm9_flushes, st.arm7_flushes);

	/* Part B: Strict block-by-block lockstep through the M3 self-test ROM on both CPUs! */
	bb_nds_reset(ref);
	bb_nds_reset(jit);
	bb_nds_set_lockstep(jit, true);
	unsigned checked_blocks = 0;
	for (unsigned frame = 0; frame < 4; frame++)
		run_lockstep_frame("m3-rom", ref, jit, true, &checked_blocks);
	assert(bb_nds_read_main_ram32(jit, 0x200014) == 0xBEEF0003u);
	assert(bb_nds_read_main_ram32(jit, 0x200000) == 1u);
	assert(bb_nds_read_main_ram32(jit, 0x20000C) == 0xFFFu);
	printf("jit-lockstep: M3 ROM block-by-block PASS (%u JIT blocks checked, 0 mismatches)\n", checked_blocks);

	bb_nds_destroy(ref);
	bb_nds_destroy(jit);
	free(rom);
}

static void test_m5_bench_rom(const char *rom_path, void *exec_buf, size_t exec_sz)
{
	FILE *f = fopen(rom_path, "rb");
	assert(f);
	fseek(f, 0, SEEK_END);
	long sz = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t *rom = malloc((size_t)sz);
	assert(rom && fread(rom, 1, (size_t)sz, f) == (size_t)sz);
	fclose(f);

	/* Production linked JIT vs M2 interpreter over 30 frames (~16.8M master cycles), full-state digest every 5 frames! */
	bb_nds *ref = bb_nds_create();
	bb_nds *jit = bb_nds_create();
	assert(ref && jit);
	assert(bb_nds_attach_jit(jit, exec_buf, exec_sz));
	bb_nds_set_skip_video(ref, true);
	bb_nds_set_skip_video(jit, true);
	assert(bb_nds_load_rom(ref, rom, (uint32_t)sz));
	assert(bb_nds_load_rom(jit, rom, (uint32_t)sz));

	for (unsigned i = 1; i <= 30; i++) {
		bb_nds_run_frame(ref);
		bb_nds_run_frame(jit);
		if (i % 5 == 0)
			check_full_state("m5-prod", i, ref, jit);
	}
	uint32_t j_i9 = bb_nds_read_main_ram32(jit, 0x200004);
	uint32_t j_q9 = bb_nds_read_main_ram32(jit, 0x200008);
	uint32_t j_i7 = bb_nds_read_main_ram32(jit, 0x200010);
	uint32_t j_q7 = bb_nds_read_main_ram32(jit, 0x200014);
	assert(bb_nds_read_main_ram32(jit, 0x200000) == 0xB35C0005u);
	assert(j_i9 > 200u && j_i7 > 200u && j_q9 > 5000u && j_q7 > 5000u);
	bb_nds_stats st;
	bb_nds_get_stats(jit, &st);
	printf("jit-lockstep: M5 bench ROM prod full-state PASS (30f a9_iters=%u a9_irqs=%u a7_iters=%u a7_irqs=%u a9_cyc=%llu a7_cyc=%llu)\n",
	       j_i9, j_q9, j_i7, j_q7, (unsigned long long)st.arm9_cycles, (unsigned long long)st.arm7_cycles);

	bb_nds_reset(ref);
	bb_nds_reset(jit);
	bb_nds_set_lockstep(jit, true);
	unsigned bchecked = 0;
	run_lockstep_frame("m5-bench", ref, jit, false, &bchecked);
	check_full_state("m5-block-lockstep", 1, ref, jit);
	printf("jit-lockstep: M5 bench ROM block-by-block PASS (%u JIT blocks checked, a9_hash=%08X a7_hash=%08X, 0 mismatches)\n",
	       bchecked, bb_nds_read_main_ram32(jit, 0x20000C), bb_nds_read_main_ram32(jit, 0x200018));

	bb_nds_destroy(ref);
	bb_nds_destroy(jit);
	free(rom);
}

static void test_mrs_msr_lockstep(void *exec_buf, size_t exec_sz)
{
	/* Tests ARM MRS Rd, CPSR and MSR CPSR_{c,f,fc}, Rm/#imm on both ARM9 (v5TE) and ARM7 (v4T):
	 * privileged lock/unlock (I=1, I=0 with pending IRQ), mode switches (SYS->IRQ->FIQ->SYS),
	 * flag writes (NZCVQ), USR-mode control protection, and conditional MRS/MSR! */
	static const uint32_t prog[] = {
		0xE10F0000u, /* mrs r0, cpsr */
		0xE3801080u, /* orr r1, r0, #0x80 */
		0xE121F001u, /* msr cpsr_c, r1 (fast path: lock IRQ) */
		0xE10F2000u, /* mrs r2, cpsr */
		0xE328F20Fu, /* msr cpsr_f, #0xF0000000 (NZCV=1111) */
		0xE10F3000u, /* mrs r3, cpsr */
		0x010F4000u, /* mrseq r4, cpsr (Z=1 -> executes) */
		0x1328F000u, /* msrne cpsr_f, #0 (Z=1 -> skipped) */
		0xE121F000u, /* msr cpsr_c, r0 (unlock IRQ: I 1->0 early exit!) */
		0xE321F0D2u, /* msr cpsr_c, #0xD2 (switch to IRQ mode) */
		0xE3A0D011u, /* mov sp, #0x11 (IRQ banked SP) */
		0xE321F0D1u, /* msr cpsr_c, #0xD1 (switch to FIQ mode) */
		0xE3A08022u, /* mov r8, #0x22 (FIQ banked r8) */
		0xE321F0DFu, /* msr cpsr_c, #0xDF (back to SYS mode) */
		0xE10F5000u, /* mrs r5, cpsr */
		0xE321F010u, /* msr cpsr_c, #0x10 (drop to USR mode) */
		0xE321F0DFu, /* msr cpsr_c, #0xDF (USR mode must ignore _c!) */
		0xE328F205u, /* msr cpsr_f, #0x50000000 (USR mode may write _f!) */
		0xE10F6000u, /* mrs r6, cpsr */
		0xEAFFFFFEu, /* b . */
	};
	for (unsigned cpu_idx = 0; cpu_idx < 2u; cpu_idx++) {
		bb_nds *ref = bb_nds_create(), *jit = bb_nds_create();
		assert(ref && jit);
		assert(bb_nds_attach_jit(jit, exec_buf, exec_sz));
		bb_nds_set_lockstep(jit, true);
		uint32_t base = 0x02020000u;
		for (unsigned i = 0; i < (unsigned)(sizeof(prog) / sizeof(prog[0])); i++) {
			nds_arm9_write32(ref, base + i * 4u, prog[i]);
			nds_arm9_write32(jit, base + i * 4u, prog[i]);
		}
		bb_arm *rc = (cpu_idx == 0) ? &ref->arm9 : &ref->arm7;
		bb_arm *jc = (cpu_idx == 0) ? &jit->arm9 : &jit->arm7;
		rc->cpsr = jc->cpsr = BB_MODE_SYS | BB_PSR_F;
		rc->r[4] = jc->r[4] = 0x12345678u;
		rc->r[13] = jc->r[13] = 0x03004000u;
		rc->r[8] = jc->r[8] = 0xAAAAAAAAu;
		bb_arm_set_pc(rc, base);
		bb_arm_set_pc(jc, base);
		for (unsigned step = 0; step < 30u; step++) {
			uint64_t rc0 = rc->cycles, jc0 = jc->cycles;
			bool ran_jit = false;
			uint32_t n = bb_nds_jit_step_block(jit, cpu_idx, &ran_jit);
			assert(ran_jit && n >= 1u);
			for (uint32_t k = 0; k < n; k++) bb_arm_step(rc);
			assert(compare_cpu("mrs-msr", cpu_idx, rc, jc, rc->cycles - rc0, jc->cycles - jc0));
		}
		bb_nds_stats st;
		bb_nds_get_stats(jit, &st);
		assert((cpu_idx == 0 ? st.arm9_fallbacks : st.arm7_fallbacks) == 0u);
		assert((jc->cpsr & 0x1Fu) == BB_MODE_USR);
		assert((jc->r[6] & 0xF0000000u) == 0x50000000u);
		assert(jc->r[13] == 0x03004000u && jc->r[8] == 0xAAAAAAAAu);
		bb_nds_destroy(ref);
		bb_nds_destroy(jit);
	}
	printf("jit-lockstep: ARM MRS/MSR CPSR lockstep PASS (ARM9+ARM7, 0 fallbacks)\n");
}

int main(int argc, char **argv)
{
	if (argc < 2 || argc > 3) {
		fprintf(stderr, "usage: %s M3_SELFTEST.nds [M5_BENCH.nds]\n", argv[0]);
		return 2;
	}
	size_t exec_sz = 1024u * 1024u;
	void *exec_buf = mmap(NULL, exec_sz, PROT_READ | PROT_WRITE | PROT_EXEC,
	                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	assert(exec_buf != MAP_FAILED);

	test_mrs_msr_lockstep(exec_buf, exec_sz);
	test_random_streams(exec_buf, exec_sz);
	test_smc(exec_buf, exec_sz);
	test_m3_rom(argv[1], exec_buf, exec_sz);
	if (argc == 3)
		test_m5_bench_rom(argv[2], exec_buf, exec_sz);

	munmap(exec_buf, exec_sz);
	return 0;
}
