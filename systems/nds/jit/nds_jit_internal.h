/* Internal definitions for the Nintendo DS ARM-on-ARM block recompiler (M5).
 * GPL-2.0-or-later. Written cleanly from the ARM Architecture Reference Manual (DDI 0100I),
 * ARM946E-S / ARM7TDMI Technical Reference Manuals, and GBATEK. */
#ifndef BB_NDS_JIT_INTERNAL_H
#define BB_NDS_JIT_INTERNAL_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "nds_internal.h"

/* 4-way set-associative block hash table per CPU: 4096 sets x 4 ways = 16384 slots. */
#define NDS_JIT_SET_BITS     12u
#define NDS_JIT_SETS         (1u << NDS_JIT_SET_BITS)
#define NDS_JIT_SET_MASK     (NDS_JIT_SETS - 1u)
#define NDS_JIT_WAYS         4u
#define NDS_JIT_HASH_SIZE    (NDS_JIT_SETS * NDS_JIT_WAYS)
#define NDS_JIT_EMPTY_TAG    0xFFFFFFFFu
#define NDS_JIT_FALLBACK_PTR ((void *)(uintptr_t)1u)

#define NDS_JIT_MAX_INSNS    48u
#define NDS_JIT_LINK_GUARD   64u     /* strict upper bound on any compiled block's worst-case cycles */
#define NDS_JIT_STUB_RESERVE 12288u
#define NDS_JIT_MIN_EXEC_BUF (64u * 1024u)
#define NDS_JIT_BLOCK_GUARD  4096u   /* flush cache if fewer than this many bytes remain */
#define NDS_JIT_GUARD_WORDS  4u
#define NDS_JIT_GUARD_BYTES  (NDS_JIT_GUARD_WORDS * 4u)
#define NDS_JIT_GUARD_MAGIC  0xE7F000F0u /* ARM unconditional UDF #0 trap (never a conditional NOP) */

/* Host ARMv6K register assignment inside translated code:
 *   r0..r3  : scratch / C call args
 *   r4..r8  : cached guest r0..r4 (never banked in any ARM mode; callee-saved across C calls)
 *   r9      : signed remaining cycle budget for current slice
 *   r10     : nds_jit_rt *rt (flat fast-path pointers and slow helpers)
 *   r11     : &cpu->r[0] (r[i] at +i*4, cpsr at +64)
 *   r12     : scratch / saved guest CPSR (preserved across memory stubs!)
 *   r13(sp) : 8-byte aligned host stack (12-byte scratch frame: [sp,#0]=flags, [sp,#4]=addr, [sp,#8]=tmp)
 *   r14(lr) : link register for bl to memory stubs
 */
enum {
	JIT_REG_R0 = 4,
	JIT_REG_R1 = 5,
	JIT_REG_R2 = 6,
	JIT_REG_R3 = 7,
	JIT_REG_R4 = 8,
	JIT_REG_CYC = 9,
	JIT_REG_RT  = 10,
	JIT_REG_CPU = 11
};

#define JIT_CACHED_REGS 5u

/* Offsets from r11 (&cpu->r[0]) */
#define JIT_OFF_R(i) ((uint32_t)((i) * 4u))
#define JIT_OFF_PC   60u
#define JIT_OFF_CPSR 64u

typedef struct nds_jit_rt nds_jit_rt;

typedef struct nds_jit_slot nds_jit_slot;

/* Hot runtime context pointed to by r10 inside generated ARM code. */
struct nds_jit_rt {
	uint8_t *main_ram;
	uint32_t main_ram_limit;      /* 0x00400000 when Main RAM fast-path is safe & ARM7 halted/spec, else 0 */
	uint32_t main_ram_limit_base; /* CP15-safe Main RAM limit (0x00400000 or 0) */
	uint32_t main_ram_fast_limit; /* 0x00400000 only when !spec_active && !need_sync && CP15-safe, else 0 */
	uint32_t main_ram_fast_limit_h; /* main_ram_fast_limit >> 1 (for 1-cmp predicated ROR #1 halfword check) */
	uint32_t main_ram_fast_limit_w; /* main_ram_fast_limit >> 2 (for 1-cmp predicated ROR #2 word check) */
	uint8_t *smc_main;
	uint8_t *tcm_or_wram;         /* ARM9: dtcm, ARM7: arm7_wram */
	uint32_t tcm_or_wram_base;    /* ARM9: dtcm_base, ARM7: 0x03800000 */
	uint32_t tcm_read_limit;      /* ARM9: dtcm read limit (<=0x4000), ARM7: 0x10000 */
	uint32_t tcm_read_limit_h;    /* tcm_read_limit >> 1 */
	uint32_t tcm_read_limit_w;    /* tcm_read_limit >> 2 */
	uint32_t tcm_write_limit;     /* ARM9: dtcm write limit (<=0x4000), ARM7: 0x10000 */
	uint32_t tcm_write_fast_limit;/* tcm_write_limit when !spec_active, else 0 */
	uint8_t *itcm;                /* ARM9: nds->itcm (32 KiB), ARM7: SWRAM/mirror read base */
	uint32_t itcm_read_limit;     /* ARM9: cp15.itcm_size, ARM7: SWRAM/mirror mask */
	uint8_t *smc_wram;            /* ARM9: NULL (DTCM not exec), ARM7: smc_arm7_wram */
	uint32_t *smc_bits_main0;     /* 4-byte-word-exact ARM9 Main RAM code bitmap */
	uint32_t *smc_bits_main1;     /* 4-byte-word-exact ARM7 Main RAM code bitmap */
	uint32_t *smc_bits_wram;      /* ARM7: 4-byte-word-exact arm7_wram code bitmap */
	nds_jit_slot *lut;            /* per-CPU 4-way block hash table (16 B/slot on ARM) */
	bb_nds  *nds;
	bb_arm  *cpu;
	void    *exit_tramp;
	void    *last_link;
	uint32_t cpu_idx;
	uint32_t smc_self_hit;
	uint32_t last_insns;         /* populated only in lockstep mode */
	uint32_t insns_done;         /* accumulated guest instructions executed during nds_jit_enter */
	int32_t  entry_rem;          /* rem at nds_jit_enter() start (for mid-block peer sync) */
	int32_t  cur_rem;            /* JIT_REG_CYC saved on slow-path C calls */
	uint32_t dtcm_reg;           /* ARM9 CP15 c9,c1,0 snapshot (refreshed on CP15 write) */
	uint32_t itcm_reg;           /* ARM9 CP15 c9,c1,1 snapshot (refreshed on CP15 write) */
	uint32_t spec_epoch;         /* 0 = non-speculative; 1..255 = active speculative slice epoch */
	uint32_t spec_conflict;      /* set to 1 by JIT stub on shared-page conflict or undo overflow */
	uint32_t spec_tcm_tag;       /* ARM9: NDS_UNDO_REG_DTCM, ARM7: NDS_UNDO_REG_ARM7_WRAM */
	uint32_t *spec_undo_ptr;     /* cursor into nds->spec_undo[] (synced on enter/exit/slow-write) */
	uint32_t *spec_undo_end;     /* &nds->spec_undo[NDS_SPEC_UNDO_MAX * 2] */
	uint32_t (*slow_read32)(nds_jit_rt *rt, uint32_t addr);
	uint32_t (*slow_read16)(nds_jit_rt *rt, uint32_t addr);
	uint32_t (*slow_read16s)(nds_jit_rt *rt, uint32_t addr);
	uint32_t (*slow_read8)(nds_jit_rt *rt, uint32_t addr);
	uint32_t (*slow_read8s)(nds_jit_rt *rt, uint32_t addr);
	uint32_t (*slow_write32)(nds_jit_rt *rt, uint32_t addr, uint32_t val);
	uint32_t (*slow_write16)(nds_jit_rt *rt, uint32_t addr, uint32_t val);
	uint32_t (*slow_write8)(nds_jit_rt *rt, uint32_t addr, uint32_t val);
	uint32_t (*smc_notify)(nds_jit_rt *rt, uint32_t region, uint32_t offset);
	uint32_t (*exc_return)(nds_jit_rt *rt, uint32_t res, uint32_t host_cpsr);
	uint32_t (*msr_cpsr)(nds_jit_rt *rt, uint32_t field_mask, uint32_t value, uint32_t host_cpsr);
	void (*cp15_wfi)(nds_jit_rt *rt);
};

typedef struct {
	void *read32, *tcm_read32;
	void *read16, *tcm_read16;
	void *read16s, *tcm_read16s;
	void *read8, *tcm_read8;
	void *read8s, *tcm_read8s;
	void *write32, *tcm_write32;
	void *write16, *tcm_write16;
	void *write8, *tcm_write8;
	void *msr_cpsr;
	void *indirect_jump;
	void *block_ldm;
	void *block_stm;
} nds_jit_stubs;

struct nds_jit_slot {
	uint32_t tag;        /* (pc & ~1u) | thumb_bit; NDS_JIT_EMPTY_TAG = empty */
	void    *code;       /* host entry point, or NDS_JIT_FALLBACK_PTR */
	uint16_t max_cycles; /* strict upper bound on cycles this block can consume */
	uint16_t pad;
	uint32_t pad2;       /* pads slot to exact 16 bytes on 32-bit ARM (4 ways = 64 B) */
};

typedef struct {
	uint8_t *base;
	uint8_t *cursor;
	uint8_t *end;
	nds_jit_slot *lut;
	uint8_t lut_rr[NDS_JIT_SETS];
	nds_jit_rt rt;
	nds_jit_stubs stubs;
	uint32_t blocks_compiled;
	uint32_t flushes;
	uint32_t cache_syncs;
	uint64_t fallbacks;
	bool executing;
	bool cache_dirty;
} nds_jit_cpu;

struct nds_jit {
	uint8_t *arena_base;
	uint8_t *stubs_end;
	size_t   arena_size;
	void    *exit_tramp;
	uint32_t *guard[3];         /* [0]=after stubs, [1]=after ARM9, [2]=after ARM7 */
	bool     enabled;
	bool     lockstep;          /* disables block linking for single-block lockstep proof */
	nds_jit_cpu cpu[2];         /* [0]=ARM9, [1]=ARM7 */
	/* Secondary 4-byte-word-exact SMC bitmaps (checked only when 4 KiB page tag != 0).
	 * Prevents false-positive flushes when .data/.bss shares a 4 KiB page with .text! */
	uint32_t *smc_bits_main[2]; /* 128 KiB per CPU: 1 bit per 4-byte word of 4 MiB Main RAM */
	uint32_t  smc_bits_swram[2][NDS_SWRAM_SIZE / 128u];
	uint32_t  smc_bits_arm7_wram[NDS_ARM7_WRAM_SIZE / 128u];
	uint32_t  smc_bits_itcm[NDS_ITCM_SIZE / 128u];
};

typedef struct {
	uint32_t *buf;
	uint32_t *cur;
	uint32_t *end;
	bool      overflow;
} nds_emit;

static inline uint32_t nds_jit_set(uint32_t tag)
{
	return (((tag >> 1) * 2654435761u) >> (32u - NDS_JIT_SET_BITS)) & NDS_JIT_SET_MASK;
}

static inline uint32_t nds_jit_hash(uint32_t tag)
{
	return nds_jit_set(tag) * NDS_JIT_WAYS;
}

static inline uint32_t nds_jit_tag(uint32_t pc, bool thumb)
{
	return (pc & ~1u) | (thumb ? 1u : 0u);
}

/* nds_jit_stubs.c */
bool nds_jit_emit_stubs(nds_jit *jit, bb_nds *nds);
void nds_jit_refresh_fast_paths(nds_jit *jit, bb_nds *nds);
void nds_jit_emit_load_inline(nds_emit *e, const nds_jit_cpu *jc, unsigned cpu_idx, unsigned kind,
                              void *stub, void *tcm_stub, bool flags_live, bool prefer_tcm);
uint32_t *nds_jit_emit_store_inline(nds_emit *e, const nds_jit_cpu *jc, unsigned cpu_idx, unsigned size,
                                    void *stub, void *tcm_stub, bool flags_live, bool prefer_tcm);
void nds_jit_emit_mrs_cpsr(nds_emit *e, unsigned cond, bool is_v5, unsigned rd);
uint32_t *nds_jit_emit_msr_cpsr(nds_emit *e, const nds_jit_cpu *jc, unsigned cond, uint32_t op, uint32_t pc);
uint32_t *nds_jit_emit_cp15_wfi(nds_emit *e, unsigned cond, uint32_t pc);
void nds_jit_emit_interwork_r0(nds_emit *e);
void nds_jit_emit_set_thumb_bit(nds_emit *e, bool thumb);
bool nds_jit_try_fold_literal_u32(nds_jit *jit, bb_nds *nds, unsigned cpu_idx, uint32_t addr, uint32_t *out_val);

/* nds_jit_compile.c */
void *nds_jit_compile_block(nds_jit *jit, bb_nds *nds, unsigned cpu_idx, uint32_t pc, bool thumb,
                            uint32_t *out_insns, uint16_t *out_max_cyc, bool *out_clobbers_nzcv);

/* nds_jit.c */
void nds_jit_clear_cache(void *start, void *end);
void nds_jit_flush_cpu(nds_jit *jit, bb_nds *nds, unsigned cpu_idx);
void nds_jit_tag_range(nds_jit *jit, bb_nds *nds, unsigned cpu_idx, uint32_t pc, uint32_t bytes);
void *nds_jit_lookup_existing(const nds_jit_cpu *jc, uint32_t pc, bool thumb,
                              uint16_t *out_max_cyc, bool *out_clobbers_nzcv);
unsigned nds_jit_pc_region(const bb_nds *nds, unsigned cpu_idx, uint32_t pc, uint32_t step);
bool nds_jit_check_guards(const nds_jit *jit);

/* Single-block execution hook for qemu-user lockstep tests (only executes 1 block, no linking). */
void bb_nds_set_lockstep(bb_nds *nds, bool lockstep);
uint32_t bb_nds_jit_step_block(bb_nds *nds, unsigned cpu_idx, bool *ran_jit);

#endif
