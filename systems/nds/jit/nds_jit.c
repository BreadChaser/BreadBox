/* Nintendo DS ARM-on-ARM block recompiler: cache management, SMC invalidation, and dispatch loop.
 * GPL-2.0-or-later. Uses only Luma whole-cache SVCs (0x92/0x94) on 3DS (never 0x91/0x93, svcBackdoor,
 * or CP15 writes) and __builtin___clear_cache on Linux ARM (qemu-user lockstep). */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "arm_emit.h"

_Static_assert(offsetof(bb_arm, cpsr) - offsetof(bb_arm, r) == JIT_OFF_CPSR, "bb_arm cpsr offset");
#if defined(__arm__)
_Static_assert(sizeof(nds_jit_slot) == 16u && offsetof(nds_jit_slot, code) == 4u
               && offsetof(nds_jit_slot, max_cycles) == 8u && offsetof(nds_jit_slot, pad) == 10u,
               "nds_jit_slot ARM layout");
#endif

/* ---- Host ARM execution trampoline & instruction cache maintenance ---------- */
#if defined(__arm__)

#if defined(__3DS__)
/* Same documented Luma whole-cache SVCs used by BreadBox's GBA engine (gba-core/3ds/3ds_cache_utils.S). */
__asm__(
	".text\n.arm\n.balign 4\n"
	".global nds_jit_3ds_clear_cache\n"
	".type nds_jit_3ds_clear_cache, %function\n"
	"nds_jit_3ds_clear_cache:\n"
	"	push {r4, lr}\n"
	"	svc 0x92\n"
	"	svc 0x94\n"
	"	pop {r4, pc}\n"
);
extern void nds_jit_3ds_clear_cache(void);
void nds_jit_clear_cache(void *start, void *end)
{
	(void)start;
	(void)end;
	nds_jit_3ds_clear_cache();
}
#else
#ifdef NDS_JIT_ICACHE_TEST
extern void nds_jit_test_on_clear_cache(void *start, void *end);
extern void nds_jit_test_on_flush_cpu(unsigned cpu_idx, void *base, void *end);
extern int32_t nds_jit_test_enter(void *code, uint32_t *regs, nds_jit_rt *rt, int32_t cycles);
#endif
void nds_jit_clear_cache(void *start, void *end)
{
	__builtin___clear_cache((char *)start, (char *)end);
#ifdef NDS_JIT_ICACHE_TEST
	nds_jit_test_on_clear_cache(start, end);
#endif
}
#endif

__asm__(
	".text\n.arm\n.balign 4\n"
	".global nds_jit_enter\n"
	".type nds_jit_enter, %function\n"
	"nds_jit_enter:\n"
	"	push {r4-r11, lr}\n"
	"	sub sp, sp, #12\n"
	"	mov r11, r1\n"
	"	mov r10, r2\n"
	"	mov r9, r3\n"
	"	ldr r12, [r11, #64]\n"
	"	msr cpsr_f, r12\n"
	"	ldmia r11, {r4-r8}\n"
	"	bx r0\n"
);
extern int32_t nds_jit_enter(void *code, uint32_t *regs, nds_jit_rt *rt, int32_t cycles);

#else
void nds_jit_clear_cache(void *start, void *end) { (void)start; (void)end; }
static int32_t nds_jit_enter(void *code, uint32_t *regs, nds_jit_rt *rt, int32_t cycles)
{
	(void)code; (void)regs; (void)rt;
	return cycles;
}
#endif

/* ---- Block hash table & SMC page tagging ----------------------------------- */
static void clear_lut(nds_jit_cpu *jc)
{
	for (unsigned i = 0; i < NDS_JIT_HASH_SIZE; i++) {
		jc->lut[i].tag = NDS_JIT_EMPTY_TAG;
		jc->lut[i].code = NULL;
		jc->lut[i].max_cycles = 0;
		jc->lut[i].pad = 0;
		jc->lut[i].pad2 = 0;
	}
	memset(jc->lut_rr, 0, sizeof(jc->lut_rr));
}

static inline nds_jit_slot *lut_find(nds_jit_cpu *jc, uint32_t tag)
{
	nds_jit_slot *base = &jc->lut[nds_jit_hash(tag)];
	for (unsigned w = 0; w < NDS_JIT_WAYS; w++) {
		if (base[w].tag == tag && base[w].code)
			return &base[w];
	}
	return NULL;
}

static inline nds_jit_slot *lut_alloc_slot(nds_jit_cpu *jc, uint32_t tag)
{
	uint32_t set = nds_jit_set(tag);
	nds_jit_slot *base = &jc->lut[set * NDS_JIT_WAYS];
	for (unsigned w = 0; w < NDS_JIT_WAYS; w++) {
		if (base[w].tag == tag || base[w].tag == NDS_JIT_EMPTY_TAG)
			return &base[w];
	}
	unsigned way = jc->lut_rr[set] & (NDS_JIT_WAYS - 1u);
	jc->lut_rr[set] = (uint8_t)((way + 1u) & (NDS_JIT_WAYS - 1u));
	return &base[way];
}

void *nds_jit_lookup_existing(const nds_jit_cpu *jc, uint32_t pc, bool thumb,
                              uint16_t *out_max_cyc, bool *out_clobbers_nzcv)
{
	uint32_t tag = nds_jit_tag(pc, thumb);
	const nds_jit_slot *base = &jc->lut[nds_jit_hash(tag)];
	for (unsigned w = 0; w < NDS_JIT_WAYS; w++) {
		if (base[w].tag == tag && base[w].code && base[w].code != NDS_JIT_FALLBACK_PTR) {
			if (out_max_cyc) *out_max_cyc = base[w].max_cycles;
			if (out_clobbers_nzcv) *out_clobbers_nzcv = (base[w].pad2 & 1u) != 0u;
			return base[w].code;
		}
	}
	return NULL;
}

#define MAIN_SMC_WORDS (NDS_MAIN_RAM_SIZE / 128u)

static inline void set_word_bit(uint32_t *bits, uint32_t off)
{
	uint32_t w = off >> 2;
	bits[w >> 5] |= 1u << (w & 31u);
}

static inline bool test_word_bit(const uint32_t *bits, uint32_t off)
{
	uint32_t w = off >> 2;
	return (bits[w >> 5] & (1u << (w & 31u))) != 0;
}

static void clear_smc_bits_for_cpu(nds_jit *jit, bb_nds *nds, unsigned cpu_idx)
{
	uint8_t keep = (uint8_t)~(1u << cpu_idx);
	for (unsigned i = 0; i < NDS_SMC_MAIN_PAGES; i++) nds->smc_main[i] &= keep;
	for (unsigned i = 0; i < NDS_SMC_SWRAM_PAGES; i++) nds->smc_swram[i] &= keep;
	if (cpu_idx == 1) memset(nds->smc_arm7_wram, 0, sizeof(nds->smc_arm7_wram));
	if (cpu_idx == 0) memset(nds->smc_itcm, 0, sizeof(nds->smc_itcm));
	if (jit) {
		if (jit->smc_bits_main[cpu_idx])
			memset(jit->smc_bits_main[cpu_idx], 0, MAIN_SMC_WORDS * sizeof(uint32_t));
		memset(jit->smc_bits_swram[cpu_idx], 0, sizeof(jit->smc_bits_swram[cpu_idx]));
		if (cpu_idx == 1) memset(jit->smc_bits_arm7_wram, 0, sizeof(jit->smc_bits_arm7_wram));
		if (cpu_idx == 0) memset(jit->smc_bits_itcm, 0, sizeof(jit->smc_bits_itcm));
	}
}

static void tag_one_addr(nds_jit *jit, bb_nds *nds, unsigned cpu_idx, uint32_t pc)
{
	uint8_t bit = (uint8_t)(1u << cpu_idx);
	if (cpu_idx == 0 && nds->cp15.itcm_en && !nds->cp15.itcm_load && pc < nds->cp15.itcm_size) {
		uint32_t off = pc & (NDS_ITCM_SIZE - 1u);
		nds->smc_itcm[off >> 12] |= bit;
		set_word_bit(jit->smc_bits_itcm, off);
		return;
	}
	switch (pc >> 24) {
	case 0x02: {
		uint32_t off = pc & NDS_MAIN_RAM_MASK;
		nds->smc_main[off >> 12] |= bit;
		set_word_bit(jit->smc_bits_main[cpu_idx], off);
		break;
	}
	case 0x03:
		if (cpu_idx == 0) {
			uint32_t off;
			switch (nds->wramcnt & 3u) {
			case 0: off = pc & 0x7FFFu; break;
			case 1: off = 0x4000u + (pc & 0x3FFFu); break;
			case 2: off = pc & 0x3FFFu; break;
			default: return;
			}
			nds->smc_swram[off >> 12] |= bit;
			set_word_bit(jit->smc_bits_swram[0], off);
		} else if (pc >= 0x03800000u || (nds->wramcnt & 3u) == 0) {
			uint32_t off = pc & 0xFFFFu;
			nds->smc_arm7_wram[off >> 12] |= bit;
			set_word_bit(jit->smc_bits_arm7_wram, off);
		} else {
			uint32_t off;
			switch (nds->wramcnt & 3u) {
			case 1: off = pc & 0x3FFFu; break;
			case 2: off = 0x4000u + (pc & 0x3FFFu); break;
			default: off = pc & 0x7FFFu; break;
			}
			nds->smc_swram[off >> 12] |= bit;
			set_word_bit(jit->smc_bits_swram[1], off);
		}
		break;
	default:
		break;
	}
}

void nds_jit_tag_range(nds_jit *jit, bb_nds *nds, unsigned cpu_idx, uint32_t pc, uint32_t bytes)
{
	uint32_t start = pc & ~3u;
	uint32_t end = (pc + bytes + 3u) & ~3u;
	for (uint32_t a = start; a < end; a += 4u)
		tag_one_addr(jit, nds, cpu_idx, a);
}

/* Return non-zero tracked/immutable region ID if [pc, pc+step) is safe to translate, else 0.
 * Refuses VRAM, Palette, OAM, I/O, GBA slot, and unmapped regions so untracked code falls back. */
unsigned nds_jit_pc_region(const bb_nds *nds, unsigned cpu_idx, uint32_t pc, uint32_t step)
{
	if (!nds || step == 0 || pc + step < pc) return 0u;
	uint32_t last = pc + step - 1u;
	if (cpu_idx == 0) {
		if (nds->cp15.itcm_en && pc < nds->cp15.itcm_size) {
			if (!nds->cp15.itcm_load && (uint64_t)pc + step <= nds->cp15.itcm_size)
				return 1u; /* ITCM */
			return 0u;
		}
		uint32_t hi = pc >> 24;
		if (hi != (last >> 24)) return 0u;
		if (hi == 0x02u) return 2u; /* Main RAM */
		if (hi == 0x03u && (nds->wramcnt & 3u) != 3u) return 3u; /* Shared WRAM */
		if (pc >= 0xFFFF0000u && (pc - 0xFFFF0000u) + step <= NDS_BIOS9_SIZE)
			return 5u; /* immutable HLE BIOS9 */
		return 0u;
	}
	if (pc + step <= NDS_BIOS7_SIZE) return 5u; /* immutable HLE BIOS7 */
	uint32_t hi = pc >> 24;
	if (hi != (last >> 24)) return 0u;
	if (hi == 0x02u) return 2u; /* Main RAM */
	if (hi == 0x03u) {
		if (pc >= 0x03800000u || (nds->wramcnt & 3u) == 0u) return 4u; /* ARM7 private WRAM */
		if (last < 0x03800000u) return 3u; /* Shared WRAM */
		return 0u;
	}
	return 0u;
}

#if defined(__arm__)
static void init_guards(nds_jit *jit)
{
	for (unsigned g = 0; g < 3; g++) {
		if (!jit->guard[g]) continue;
		for (unsigned i = 0; i < NDS_JIT_GUARD_WORDS; i++)
			jit->guard[g][i] = NDS_JIT_GUARD_MAGIC;
	}
}
#endif

bool nds_jit_check_guards(const nds_jit *jit)
{
	if (!jit) return true;
	for (unsigned c = 0; c < 2; c++) {
		if (jit->cpu[c].cursor < jit->cpu[c].base || jit->cpu[c].cursor > jit->cpu[c].end)
			return false;
	}
	for (unsigned g = 0; g < 3; g++) {
		if (!jit->guard[g]) return false;
		for (unsigned i = 0; i < NDS_JIT_GUARD_WORDS; i++) {
			if (jit->guard[g][i] != NDS_JIT_GUARD_MAGIC)
				return false;
		}
	}
	return true;
}

void nds_jit_flush_cpu(nds_jit *jit, bb_nds *nds, unsigned cpu_idx)
{
	if (!jit) return;
	nds_jit_cpu *jc = &jit->cpu[cpu_idx];
	jc->cursor = jc->base;
	clear_lut(jc);
	clear_smc_bits_for_cpu(jit, nds, cpu_idx);
	jc->flushes++;
#ifdef NDS_JIT_ICACHE_TEST
	nds_jit_test_on_flush_cpu(cpu_idx, jc->base, jc->end);
#endif
	if (jc->executing)
		jc->rt.smc_self_hit = 1u;
	assert(nds_jit_check_guards(jit));
	nds_jit_clear_cache(jc->base, jc->end);
}

/* ---- Core lifecycle hooks (called by nds_mem.c, nds_cp15.c, nds_io.c, nds_sched.c) ---- */
bool nds_jit_word_is_code(const bb_nds *nds, unsigned region, uint32_t offset)
{
	const nds_jit *jit = nds ? nds->jit : NULL;
	if (!jit) return false;
	switch (region) {
	case NDS_SMC_REG_MAIN:
		return test_word_bit(jit->smc_bits_main[0], offset)
		    || test_word_bit(jit->smc_bits_main[1], offset);
	case NDS_SMC_REG_SWRAM:
		return test_word_bit(jit->smc_bits_swram[0], offset)
		    || test_word_bit(jit->smc_bits_swram[1], offset);
	case NDS_SMC_REG_ARM7_WRAM:
		return test_word_bit(jit->smc_bits_arm7_wram, offset);
	case NDS_SMC_REG_ITCM:
		return test_word_bit(jit->smc_bits_itcm, offset);
	default:
		return false;
	}
}

void nds_jit_smc_hit(bb_nds *nds, unsigned region, uint32_t offset)
{
	nds_jit *jit = nds->jit;
	if (!jit) return;
	if (nds->spec_active) {
		nds->spec_abort = true;
		return;
	}
	uint32_t page = offset >> 12;
	uint8_t mask = 0;
	switch (region) {
	case NDS_SMC_REG_MAIN:
		mask = nds->smc_main[page];
		if ((mask & 1u) && test_word_bit(jit->smc_bits_main[0], offset))
			nds_jit_flush_cpu(jit, nds, 0);
		if ((mask & 2u) && test_word_bit(jit->smc_bits_main[1], offset))
			nds_jit_flush_cpu(jit, nds, 1);
		break;
	case NDS_SMC_REG_SWRAM:
		mask = nds->smc_swram[page];
		if ((mask & 1u) && test_word_bit(jit->smc_bits_swram[0], offset))
			nds_jit_flush_cpu(jit, nds, 0);
		if ((mask & 2u) && test_word_bit(jit->smc_bits_swram[1], offset))
			nds_jit_flush_cpu(jit, nds, 1);
		break;
	case NDS_SMC_REG_ARM7_WRAM:
		if ((nds->smc_arm7_wram[page] & 2u) && test_word_bit(jit->smc_bits_arm7_wram, offset))
			nds_jit_flush_cpu(jit, nds, 1);
		break;
	case NDS_SMC_REG_ITCM:
		if ((nds->smc_itcm[page] & 1u) && test_word_bit(jit->smc_bits_itcm, offset))
			nds_jit_flush_cpu(jit, nds, 0);
		break;
	default:
		break;
	}
}

void nds_jit_on_wramcnt_change(bb_nds *nds)
{
	nds_jit *jit = nds->jit;
	if (!jit) return;
	nds_jit_refresh_fast_paths(jit, nds);
	/* Always flush both CPUs: e.g. ARM7 0x03000000 switches between arm7_wram (WRAMCNT=0) and swram. */
	nds_jit_flush_cpu(jit, nds, 0);
	nds_jit_flush_cpu(jit, nds, 1);
}

void nds_jit_on_vramcnt_change(bb_nds *nds)
{
	/* VRAM (0x06xxxxxx) is never translated (nds_jit_pc_region returns 0), so no cached blocks can be stale. */
	if (nds && nds->jit)
		assert(nds_jit_check_guards(nds->jit));
}

void nds_jit_on_cp15_change(bb_nds *nds)
{
	nds_jit *jit = nds->jit;
	if (!jit) return;
	nds_jit_refresh_fast_paths(jit, nds);
	/* Always flush ARM9: ITCM enable/size/load-mode changes can shadow Main RAM or reveal new code. */
	nds_jit_flush_cpu(jit, nds, 0);
}

void nds_jit_on_reset(bb_nds *nds)
{
	nds_jit *jit = nds->jit;
	if (!jit) return;
	nds_jit_flush_cpu(jit, nds, 0);
	nds_jit_flush_cpu(jit, nds, 1);
	nds_jit_refresh_fast_paths(jit, nds);
}

void nds_jit_set_main_sync(bb_nds *nds, bool need_sync)
{
	if (!nds || !nds->jit) return;
	nds_jit_rt *r9 = &nds->jit->cpu[0].rt;
	r9->main_ram_limit = need_sync ? 0u : r9->main_ram_limit_base;
	uint32_t fl = (need_sync || r9->spec_epoch != 0u) ? 0u : r9->main_ram_limit_base;
	r9->main_ram_fast_limit = fl;
	r9->main_ram_fast_limit_h = fl >> 1;
	r9->main_ram_fast_limit_w = fl >> 2;
}

void nds_jit_set_spec_mode(bb_nds *nds, uint8_t epoch)
{
	if (!nds || !nds->jit) return;
	nds_jit_rt *r9 = &nds->jit->cpu[0].rt;
	nds_jit_rt *r7 = &nds->jit->cpu[1].rt;
	r9->spec_epoch = epoch;
	r7->spec_epoch = epoch;
	r9->spec_conflict = 0u;
	r7->spec_conflict = 0u;
	if (epoch != 0u) {
		r9->main_ram_limit = r9->main_ram_limit_base;
		r9->main_ram_fast_limit = r9->main_ram_fast_limit_h = r9->main_ram_fast_limit_w = 0u;
		r7->main_ram_fast_limit = r7->main_ram_fast_limit_h = r7->main_ram_fast_limit_w = 0u;
		r9->tcm_write_fast_limit = 0u;
		r7->tcm_write_fast_limit = 0u;
	} else {
		r9->main_ram_fast_limit = r9->main_ram_limit;
		r9->main_ram_fast_limit_h = r9->main_ram_limit >> 1;
		r9->main_ram_fast_limit_w = r9->main_ram_limit >> 2;
		r7->main_ram_fast_limit = r7->main_ram_limit;
		r7->main_ram_fast_limit_h = r7->main_ram_limit >> 1;
		r7->main_ram_fast_limit_w = r7->main_ram_limit >> 2;
		r9->tcm_write_fast_limit = r9->tcm_write_limit;
		r7->tcm_write_fast_limit = r7->tcm_write_limit;
	}
}

void nds_jit_destroy(bb_nds *nds)
{
	nds_jit *jit = nds->jit;
	if (!jit) return;
	free(jit->cpu[0].lut);
	free(jit->cpu[1].lut);
	free(jit->smc_bits_main[0]);
	free(jit->smc_bits_main[1]);
	free(jit);
	nds->jit = NULL;
}

/* ---- Attach / configure public API ----------------------------------------- */
bool bb_nds_attach_jit(bb_nds *nds, void *exec_buf, size_t exec_bytes)
{
	if (!nds || !exec_buf || exec_bytes < NDS_JIT_MIN_EXEC_BUF) return false;
#if !defined(__arm__)
	(void)exec_buf; (void)exec_bytes;
	return false;
#else
	if (nds->jit) nds_jit_destroy(nds);
	nds_jit *jit = calloc(1, sizeof(*jit));
	if (!jit) return false;
	jit->cpu[0].lut = malloc(NDS_JIT_HASH_SIZE * sizeof(nds_jit_slot));
	jit->cpu[1].lut = malloc(NDS_JIT_HASH_SIZE * sizeof(nds_jit_slot));
	jit->smc_bits_main[0] = calloc(MAIN_SMC_WORDS, sizeof(uint32_t));
	jit->smc_bits_main[1] = calloc(MAIN_SMC_WORDS, sizeof(uint32_t));
	if (!jit->cpu[0].lut || !jit->cpu[1].lut || !jit->smc_bits_main[0] || !jit->smc_bits_main[1]) {
		free(jit->cpu[0].lut);
		free(jit->cpu[1].lut);
		free(jit->smc_bits_main[0]);
		free(jit->smc_bits_main[1]);
		free(jit);
		return false;
	}
	jit->arena_base = (uint8_t *)exec_buf;
	jit->arena_size = exec_bytes & ~3u;

	/* Partition layout with 16-byte guard words after stubs, ARM9, and ARM7 (all inside arena). */
	size_t code_bytes = jit->arena_size - NDS_JIT_STUB_RESERVE - 2u * NDS_JIT_GUARD_BYTES;
	size_t arm9_bytes = ((code_bytes * 2u) / 3u) & ~3u;
	size_t arm7_bytes = (code_bytes - arm9_bytes) & ~3u;
	uint8_t *code_start = jit->arena_base + NDS_JIT_STUB_RESERVE;
	jit->guard[0] = (uint32_t *)(code_start - NDS_JIT_GUARD_BYTES);
	jit->cpu[0].base = jit->cpu[0].cursor = code_start;
	jit->cpu[0].end  = code_start + arm9_bytes;
	jit->guard[1] = (uint32_t *)jit->cpu[0].end;
	jit->cpu[1].base = jit->cpu[1].cursor = jit->cpu[0].end + NDS_JIT_GUARD_BYTES;
	jit->cpu[1].end  = jit->cpu[1].base + arm7_bytes;
	jit->guard[2] = (uint32_t *)jit->cpu[1].end;
	init_guards(jit);
	clear_lut(&jit->cpu[0]);
	clear_lut(&jit->cpu[1]);

	if (!nds_jit_emit_stubs(jit, nds) || !nds_jit_check_guards(jit)) {
		free(jit->cpu[0].lut);
		free(jit->cpu[1].lut);
		free(jit->smc_bits_main[0]);
		free(jit->smc_bits_main[1]);
		free(jit);
		return false;
	}
	jit->enabled = true;
	nds->jit = jit;
	return true;
#endif
}

void bb_nds_set_jit_enabled(bb_nds *nds, bool enabled)
{
	if (!nds || !nds->jit) return;
	if (nds->jit->enabled != enabled) {
		nds->jit->enabled = enabled;
		if (enabled) {
			nds_jit_flush_cpu(nds->jit, nds, 0);
			nds_jit_flush_cpu(nds->jit, nds, 1);
			nds_jit_refresh_fast_paths(nds->jit, nds);
		}
	}
}

bool bb_nds_jit_enabled(const bb_nds *nds)
{
	return nds && nds->jit && nds->jit->enabled;
}

void bb_nds_set_lockstep(bb_nds *nds, bool lockstep)
{
	if (!nds || !nds->jit) return;
	nds->jit->lockstep = lockstep;
	nds_jit_flush_cpu(nds->jit, nds, 0);
	nds_jit_flush_cpu(nds->jit, nds, 1);
}

void bb_nds_get_stats(const bb_nds *nds, bb_nds_stats *out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	if (!nds) return;
	out->arm9_cycles = nds->arm9.cycles;
	out->arm7_cycles = nds->arm7.cycles;
	out->arm9_insns = nds->arm9.instructions;
	out->arm7_insns = nds->arm7.instructions;
	if (nds->jit) {
		out->arm9_blocks = nds->jit->cpu[0].blocks_compiled;
		out->arm7_blocks = nds->jit->cpu[1].blocks_compiled;
		out->arm9_flushes = nds->jit->cpu[0].flushes;
		out->arm7_flushes = nds->jit->cpu[1].flushes;
		out->arm9_fallbacks = nds->jit->cpu[0].fallbacks;
		out->arm7_fallbacks = nds->jit->cpu[1].fallbacks;
	}
}

void bb_nds_reset_stats(bb_nds *nds)
{
	if (!nds) return;
	nds->arm9.cycles = 0;
	nds->arm7.cycles = 0;
	nds->arm9.instructions = 0;
	nds->arm7.instructions = 0;
	if (nds->jit) {
		for (unsigned c = 0; c < 2; c++) {
			nds->jit->cpu[c].blocks_compiled = 0;
			nds->jit->cpu[c].flushes = 0;
			nds->jit->cpu[c].fallbacks = 0;
		}
	}
}

/* ---- Lookup or compile block ----------------------------------------------- */
static void *get_or_compile(nds_jit *jit, bb_nds *nds, unsigned cpu_idx, uint32_t pc, bool thumb,
                            uint32_t *out_insns, uint16_t *out_max_cyc, bool *out_clobbers, bool *compiled_new)
{
	nds_jit_cpu *jc = &jit->cpu[cpu_idx];
	uint32_t tag = nds_jit_tag(pc, thumb);
	nds_jit_slot *slot = lut_find(jc, tag);
	/* Safe to check lut first: untracked regions are never inserted, and WRAMCNT/CP15 changes clear lut. */
	if (slot) {
		if (out_max_cyc) *out_max_cyc = slot->max_cycles;
		if (out_clobbers) *out_clobbers = slot->pad2 != 0u;
		if (compiled_new) *compiled_new = false;
		return slot->code;
	}
	if (nds_jit_pc_region(nds, cpu_idx, pc, thumb ? 2u : 4u) == 0u) {
		if (out_insns) *out_insns = 0;
		if (out_max_cyc) *out_max_cyc = 0;
		if (out_clobbers) *out_clobbers = false;
		if (compiled_new) *compiled_new = false;
		return NDS_JIT_FALLBACK_PTR;
	}
	uint16_t max_cyc = 0;
	bool clobbers_nzcv = false;
	void *code = nds_jit_compile_block(jit, nds, cpu_idx, pc, thumb, out_insns, &max_cyc, &clobbers_nzcv);
	slot = lut_alloc_slot(jc, tag);
	slot->tag = tag;
	slot->code = code;
	slot->max_cycles = max_cyc;
	slot->pad = 0;
	slot->pad2 = clobbers_nzcv ? 1u : 0u;
	if (out_max_cyc) *out_max_cyc = max_cyc;
	if (out_clobbers) *out_clobbers = clobbers_nzcv;
	if (compiled_new) *compiled_new = (code != NDS_JIT_FALLBACK_PTR);
	return code;
}

/* ---- Main recompiler dispatch loop (replaces bb_arm_run in nds_sched.c) ---- */
uint64_t nds_jit_run_cpu(bb_nds *nds, unsigned cpu_idx, uint64_t cycles)
{
	bb_arm *cpu = (cpu_idx == 0) ? &nds->arm9 : &nds->arm7;
	nds_jit *jit = nds->jit;
	if (!jit || !jit->enabled || (cycles <= 2u && !jit->lockstep && !nds->spec_active))
		return bb_arm_run(cpu, cycles);

	nds_jit_cpu *jc = &jit->cpu[cpu_idx];
	uint64_t start_cycles = cpu->cycles;
	int32_t rem = (int32_t)cycles;
	void *pending_link = NULL;
	cpu->yield_req = false;

	while (rem > 0) {
		/* Pending FIQ / IRQ or halt check before entering block */
		if (cpu->fiq_line && !(cpu->cpsr & BB_PSR_F)) {
			pending_link = NULL;
			rem -= (int32_t)bb_arm_step(cpu);
			if (cpu->yield_req) break;
			continue;
		}
		if (cpu->irq_line && !(cpu->cpsr & BB_PSR_I)) {
			pending_link = NULL;
			rem -= (int32_t)bb_arm_step(cpu);
			if (cpu->yield_req) break;
			continue;
		}
		if (cpu->halted) {
			if (cpu->irq_line || cpu->fiq_line) cpu->halted = false;
			else break;
		}

		bool thumb = (cpu->cpsr & BB_PSR_T) != 0;
		uint32_t pc = cpu->r[15];
		if (nds->spec_active && (pc >> 24) == 0x02u) {
			uint32_t page = (pc & NDS_MAIN_RAM_MASK) >> 12;
			if (cpu_idx == 1u) {
				nds->spec_r9[page] = nds->spec_epoch;
			} else if (nds->spec_w9[page] == nds->spec_epoch) {
				nds->spec_abort = true;
				break;
			}
		}
		uint32_t tag = nds_jit_tag(pc, thumb);
		nds_jit_slot *slot = lut_find(jc, tag);
		/* Avoid compiling throwaway mid-block suffixes on slice tails (< NDS_JIT_LINK_GUARD). */
		if (!slot && rem < (int32_t)NDS_JIT_LINK_GUARD) {
			pending_link = NULL;
			unsigned used = bb_arm_step(cpu);
			if (!used && cpu->halted) break;
			rem -= (int32_t)used;
			if (cpu->yield_req || nds->spec_abort) break;
			continue;
		}
		/* During speculation, allow compiling a cold block ONLY when its code page(s) have
		 * not been speculatively written in this slice (guaranteeing no stale bytes on rollback). */
		if (nds->spec_active && !slot) {
			unsigned reg = nds_jit_pc_region(nds, cpu_idx, pc, thumb ? 2u : 4u);
			bool safe = (reg == 5u); /* immutable HLE BIOS */
			if (reg == 2u) {
				uint32_t p0 = (pc & NDS_MAIN_RAM_MASK) >> 12;
				uint32_t p1 = (p0 + 1u) & (NDS_SMC_MAIN_PAGES - 1u);
				safe = (nds->spec_w9[p0] != nds->spec_epoch && nds->spec_w9[p1] != nds->spec_epoch)
				    && (cpu_idx == 1u || nds->spec_undo_ptr == nds->spec_a7_undo_base);
			} else if (reg != 0u) {
				safe = (cpu_idx == 1u) ? (nds->spec_undo_ptr == nds->spec_undo)
				                       : (nds->spec_undo_ptr == nds->spec_a7_undo_base);
			}
			if (!safe) {
				nds->spec_abort = true;
				break;
			}
		}

		bool compiled_new = false, target_clobbers = false;
		uint16_t max_cyc = 0;
		uint32_t flushes_before = jc->flushes;
		void *code = get_or_compile(jit, nds, cpu_idx, pc, thumb, NULL, &max_cyc, &target_clobbers, &compiled_new);

		if (code == NDS_JIT_FALLBACK_PTR || rem < (int32_t)max_cyc) {
			pending_link = NULL;
			if (code == NDS_JIT_FALLBACK_PTR) jc->fallbacks++;
			unsigned used = bb_arm_step(cpu);
			if (!used && cpu->halted) break;
			rem -= (int32_t)used;
			if (cpu->yield_req || nds->spec_abort) break;
			continue;
		}

		/* Safe direct block linking: patch previous exit site (its cmp r9, #guard, and elide fast-path MSR if target clobbers NZCV). */
		if (pending_link && !jit->lockstep && !nds->spec_active && jc->flushes == flushes_before
		    && (uint8_t *)pending_link >= jc->base
		    && (uint8_t *)pending_link + 4u <= jc->end
		    && ae_b_in_range((const uint32_t *)pending_link, code)) {
			uint32_t *site = (uint32_t *)pending_link;
			uint32_t *flush_lo = site;
			jc->cache_dirty = true;
			if ((uint8_t *)(site - 4) >= jc->base && (site[-4] & 0xFFFFF000u) == 0xE3590000u
			    && max_cyc <= 255u) {
				site[-4] = 0xE3590000u | (uint32_t)max_cyc;
				flush_lo = site - 4;
			}
			if (target_clobbers && (uint8_t *)(site - 1) >= jc->base && site[-1] == 0xE128F00Cu
			    && ae_b_in_range(site - 1, code)) {
				ae_patch_b(site - 1, code);
				if (site - 1 < flush_lo) flush_lo = site - 1;
			} else {
				ae_patch_b(site, code);
			}
			nds_jit_clear_cache(flush_lo, (uint8_t *)(site + 1));
			jc->cache_syncs++;
			jc->cache_dirty = false;
		}
		pending_link = NULL;
		(void)compiled_new;
		assert(!jc->cache_dirty);

		jc->rt.last_link = NULL;
		jc->rt.smc_self_hit = 0u;
		jc->rt.spec_conflict = 0u;
		jc->rt.spec_undo_ptr = nds->spec_undo_ptr;
		jc->rt.insns_done = 0u;
		jc->rt.entry_rem = rem;
		jc->rt.cur_rem = rem;
		jc->executing = true;
#ifdef NDS_JIT_ICACHE_TEST
		int32_t after = nds_jit_test_enter(code, cpu->r, &jc->rt, rem);
#else
		int32_t after = nds_jit_enter(code, cpu->r, &jc->rt, rem);
#endif
		jc->executing = false;
		nds->spec_undo_ptr = jc->rt.spec_undo_ptr;

		int32_t spent = rem - after;
		if (spent > 0) cpu->cycles += (uint64_t)spent;
		cpu->instructions += jc->rt.insns_done;
		rem = after;
		if (jc->rt.spec_conflict) {
			nds->spec_abort = true;
			break;
		}
		if (cpu->yield_req || nds->spec_abort) break;
		/* If SMC flushed this CPU mid-block, never patch the freed link site! */
		pending_link = jc->rt.smc_self_hit ? NULL : jc->rt.last_link;
	}
	return cpu->cycles - start_cycles;
}

uint64_t nds_jit_active_elapsed(const bb_nds *nds, unsigned cpu_idx, bool *in_jit)
{
	if (in_jit) *in_jit = false;
	if (!nds || !nds->jit || cpu_idx >= 2u) return 0u;
	const nds_jit_cpu *jc = &nds->jit->cpu[cpu_idx];
	if (!jc->executing) return 0u;
	if (in_jit) *in_jit = true;
	int32_t spent = jc->rt.entry_rem - jc->rt.cur_rem;
	return spent > 0 ? (uint64_t)spent : 0u;
}

/* ---- Lockstep single-block execution (for qemu-user differential proof) ---- */
uint32_t bb_nds_jit_step_block(bb_nds *nds, unsigned cpu_idx, bool *ran_jit)
{
	bb_arm *cpu = (cpu_idx == 0) ? &nds->arm9 : &nds->arm7;
	nds_jit *jit = nds->jit;
	if (ran_jit) *ran_jit = false;
	if (!jit || !jit->enabled) {
		bb_arm_step(cpu);
		return 1u;
	}
	if ((cpu->fiq_line && !(cpu->cpsr & BB_PSR_F)) || (cpu->irq_line && !(cpu->cpsr & BB_PSR_I))) {
		bb_arm_step(cpu);
		return 0u; /* exception entry, 0 instructions */
	}
	if (cpu->halted) {
		if (cpu->irq_line || cpu->fiq_line) cpu->halted = false;
		else return 0u;
	}

	nds_jit_cpu *jc = &jit->cpu[cpu_idx];
	bool thumb = (cpu->cpsr & BB_PSR_T) != 0;
	uint32_t pc = cpu->r[15];
	bool compiled_new = false;
	uint16_t max_cyc = 0;
	void *code = get_or_compile(jit, nds, cpu_idx, pc, thumb, NULL, &max_cyc, NULL, &compiled_new);

	if (code == NDS_JIT_FALLBACK_PTR) {
		jc->fallbacks++;
		bb_arm_step(cpu);
		return 1u;
	}
	(void)compiled_new;
	assert(!jc->cache_dirty);

	jc->rt.last_link = NULL;
	jc->rt.smc_self_hit = 0u;
	jc->rt.last_insns = 0u;
	jc->rt.insns_done = 0u;
	jc->executing = true;
	int32_t budget = 10000;
	int32_t after = nds_jit_enter(code, cpu->r, &jc->rt, budget);
	jc->executing = false;
	cpu->cycles += (uint64_t)(budget - after);
	cpu->instructions += jc->rt.insns_done;
	if (ran_jit) *ran_jit = true;
	return jc->rt.last_insns;
}
