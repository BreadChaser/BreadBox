/* Compact ARMv6K 65816 & SA-1 threaded interpreter bridge. GPL-2.0-or-later. */
#ifndef __MDFN_SNES_FAUST_CPU65816_ARM_BRIDGE_H
#define __MDFN_SNES_FAUST_CPU65816_ARM_BRIDGE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint8_t (*bb_cpu65816_read_fn)(void* cpum, uint32_t addr);
typedef void (*bb_cpu65816_write_fn)(void* cpum, uint32_t addr, uint8_t val);
typedef void (*bb_cpu65816_void_fn)(void* cpum);

/*
 * FastPage[page] entry format (1 uint32_t per 256-byte SNES page, 65536 entries):
 *   bits [31:8] : 256-byte-aligned host pointer to page base
 *   bits [7:4]  : write cycle cost (0 = slow path, 2/4/6/8 = direct write cycles)
 *   bits [3:0]  : read cycle cost  (0 = slow path, 1 = cpum->MemSelectCycles, 2/4/6/8 = direct read cycles)
 */
#define BB_CPU65816_FP_CYC_SLOW  0U
#define BB_CPU65816_FP_CYC_VAR   1U

static inline uint32_t bb_cpu65816_fp_make(const void* page_base, uint32_t rcyc, uint32_t wcyc)
{
 uintptr_t addr = (uintptr_t)page_base;
 if(!addr || (addr & 0xFFU))
  return 0U;
 return (uint32_t)addr | ((wcyc & 0x0FU) << 4) | (rcyc & 0x0FU);
}

typedef struct CPU65816ArmState
{
 /* Hot cache line 0 (+0..+31) */
 uint32_t pc_end_disp;       /* +0:  host pc_page_end if fast & !irq_watch, else 0 */
 uint32_t pc_cyc;            /* +4:  cycle cost per byte in current fast PC page */
 uint32_t pc_delta;          /* +8:  (uint32_t)(PC & 0xFF00) - (uint32_t)host_page_base (0 if slow) */
 uint32_t fast_page_tbl;     /* +12: const uint32_t* FastPage[65536] (0 if disabled) */
 uint32_t io_cycles;         /* +16: 6 (main 65816) or 2 (SA-1) */
 uint32_t next_event_cache;  /* +20: cached *next_event_ts_ptr; timestamp = next_event_cache - r10 */
 uint32_t dispatch_tbl;      /* +24: active 256-entry opcode table pointer */
 uint8_t  mdr;               /* +28: cached data bus latch */
 uint8_t  mem_select_cycles; /* +29: cached *memsel_ptr (6 or 8) */
 uint8_t  reserved0[2];      /* +30..+31 */

 /* Cache line 1 (+32..+63): pointers into CPU_Misc / SA1CPU::CPU_Misc */
 void*                cpum;              /* +32 */
 void*                timestamp_ptr;     /* +36: uint32* (unsigned int / uint32_t) */
 void*                next_event_ts_ptr; /* +40: uint32* */
 void*                running_mask_ptr;  /* +44: uint32* */
 void*                pin_delay_ptr;     /* +48: uint32* */
 uint8_t*             halted_ptr;        /* +52 */
 uint8_t*             mdr_ptr;           /* +56 */
 uint8_t*             combined_ni_ptr;   /* +60 */

 /* Cache line 2 (+64..+95): bus/event callbacks & misc pointers */
 uint8_t*             memsel_ptr;        /* +64 */
 uint8_t*             vector_pull_ptr;   /* +68: NULL (main) or &SA1CPU::CPUM.VectorPull */
 bb_cpu65816_read_fn  slow_read;         /* +72 */
 bb_cpu65816_write_fn slow_write;        /* +76 */
 bb_cpu65816_void_fn  run_dma;           /* +80 */
 bb_cpu65816_void_fn  event_handler;     /* +84 */
 uint32_t             reserved1[2];      /* +88..+95 */

 /* Saved 65816 architectural registers (+96..+111) */
 uint16_t reg_pc;            /* +96 */
 uint8_t  reg_pbr;           /* +98 */
 uint8_t  reg_dbr;           /* +99 */
 uint16_t reg_c;             /* +100 */
 uint16_t reg_x;             /* +102 */
 uint16_t reg_y;             /* +104 */
 uint16_t reg_s;             /* +106 */
 uint16_t reg_d;             /* +108 */
 uint8_t  reg_p;             /* +110 */
 uint8_t  reg_e;             /* +111 */
} CPU65816ArmState;

#if defined(__cplusplus) && defined(__arm__) && !defined(__thumb__)
static_assert(offsetof(CPU65816ArmState, pc_end_disp)       == 0,   "offset mismatch");
static_assert(offsetof(CPU65816ArmState, pc_cyc)            == 4,   "offset mismatch");
static_assert(offsetof(CPU65816ArmState, pc_delta)          == 8,   "offset mismatch");
static_assert(offsetof(CPU65816ArmState, fast_page_tbl)     == 12,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, io_cycles)         == 16,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, next_event_cache)  == 20,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, dispatch_tbl)      == 24,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, mdr)               == 28,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, mem_select_cycles) == 29,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, cpum)              == 32,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, timestamp_ptr)     == 36,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, next_event_ts_ptr) == 40,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, running_mask_ptr)  == 44,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, pin_delay_ptr)     == 48,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, halted_ptr)        == 52,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, mdr_ptr)           == 56,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, combined_ni_ptr)   == 60,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, memsel_ptr)        == 64,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, vector_pull_ptr)   == 68,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, slow_read)         == 72,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, slow_write)        == 76,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, run_dma)           == 80,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, event_handler)     == 84,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, reg_pc)            == 96,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, reg_pbr)           == 98,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, reg_dbr)           == 99,  "offset mismatch");
static_assert(offsetof(CPU65816ArmState, reg_c)             == 100, "offset mismatch");
static_assert(offsetof(CPU65816ArmState, reg_x)             == 102, "offset mismatch");
static_assert(offsetof(CPU65816ArmState, reg_y)             == 104, "offset mismatch");
static_assert(offsetof(CPU65816ArmState, reg_s)             == 106, "offset mismatch");
static_assert(offsetof(CPU65816ArmState, reg_d)             == 108, "offset mismatch");
static_assert(offsetof(CPU65816ArmState, reg_p)             == 110, "offset mismatch");
static_assert(offsetof(CPU65816ArmState, reg_e)             == 111, "offset mismatch");
#endif

void bb_cpu65816_arm_run(CPU65816ArmState* st);

/* Section bounds exported by cpu65816_arm.S for size verification. */
extern const uint8_t bb_cpu65816_arm_hot_start[];
extern const uint8_t bb_cpu65816_arm_hot_end[];

#ifdef __cplusplus
}
#endif

#endif
