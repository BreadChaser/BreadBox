/* Compact ARMv6K SPC700 threaded interpreter bridge. GPL-2.0-or-later. */
#ifndef __MDFN_SNES_FAUST_APU_SPC700_ARM_BRIDGE_H
#define __MDFN_SNES_FAUST_APU_SPC700_ARM_BRIDGE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct SPC700ArmState;

typedef int32_t (*bb_spc700_dsp_flush_fn)(void* ctx, uint32_t cycles);
typedef uint8_t (*bb_spc700_mmio_read_fn)(void* ctx, uint16_t addr);
typedef int32_t (*bb_spc700_mmio_write_fn)(void* ctx, uint16_t addr, uint8_t val);
typedef void (*bb_spc700_ipl_hle_fn)(void* ctx, struct SPC700ArmState* st);

/*
 * 64-byte state block (2 ARM11 L1D cache lines).
 *
 * Cycle / DSP batching invariant:
 *   r10 holds signed cycle_counter (decremented by 1 on every SPC700 cycle).
 *   dsp_base_cyc holds r10 at the last DSP flush, so pending = dsp_base_cyc - r10.
 *   dsp_read_limit = dsp_base_cyc - max_read_pending:
 *     - When echo writes are disabled, max_read_pending = 0x3FFFFFFF (no flush on RAM reads).
 *     - When echo writes are enabled, max_read_pending = exact cycles before DSP cycle 29/30.
 *     - For strict cycle-by-cycle trace testing, max_read_pending = 0.
 *   Every WriteMem, MMIO read/write ($00F0-$00FF), IPL_HLE entry, and Run exit flushes DSP.
 */
typedef struct SPC700ArmState
{
 /* Hot cache line 0 (+0..+31) */
 int32_t                 dsp_base_cyc;     /* +0 */
 int32_t                 dsp_read_limit;   /* +4 */
 const void* const*      dispatch_tbl;     /* +8 */
 const uint8_t*          cycle_hacky_tbl;  /* +12 */
 uint8_t*                apuram;           /* +16 */
 const uint8_t*          ipl;              /* +20 */
 uint8_t*                control_ptr;      /* +24 */
 void*                   ctx;              /* +28 */

 /* Cache line 1 (+32..+63): callbacks & architectural registers */
 bb_spc700_dsp_flush_fn  dsp_flush;        /* +32 */
 bb_spc700_mmio_read_fn  mmio_read;        /* +36 */
 bb_spc700_mmio_write_fn mmio_write;       /* +40 */
 bb_spc700_ipl_hle_fn    ipl_hle_step;     /* +44 */

 uint16_t                reg_pc;           /* +48 */
 uint8_t                 reg_psw;          /* +50 */
 uint8_t                 reg_a;            /* +51 */
 uint8_t                 reg_x;            /* +52 */
 uint8_t                 reg_y;            /* +53 */
 uint8_t                 reg_sp;           /* +54 */
 uint8_t                 reg_halted;       /* +55 */
 int32_t                 opcode_saver;     /* +56 */
 int32_t                 cycle_counter;    /* +60 */
} SPC700ArmState;

#if defined(__cplusplus) && defined(__arm__) && !defined(__thumb__)
static_assert(sizeof(SPC700ArmState) == 64, "SPC700ArmState size mismatch");
static_assert(offsetof(SPC700ArmState, dsp_base_cyc)    == 0,  "offset mismatch");
static_assert(offsetof(SPC700ArmState, dsp_read_limit)  == 4,  "offset mismatch");
static_assert(offsetof(SPC700ArmState, dispatch_tbl)    == 8,  "offset mismatch");
static_assert(offsetof(SPC700ArmState, cycle_hacky_tbl) == 12, "offset mismatch");
static_assert(offsetof(SPC700ArmState, apuram)          == 16, "offset mismatch");
static_assert(offsetof(SPC700ArmState, ipl)             == 20, "offset mismatch");
static_assert(offsetof(SPC700ArmState, control_ptr)     == 24, "offset mismatch");
static_assert(offsetof(SPC700ArmState, ctx)             == 28, "offset mismatch");
static_assert(offsetof(SPC700ArmState, dsp_flush)       == 32, "offset mismatch");
static_assert(offsetof(SPC700ArmState, mmio_read)       == 36, "offset mismatch");
static_assert(offsetof(SPC700ArmState, mmio_write)      == 40, "offset mismatch");
static_assert(offsetof(SPC700ArmState, ipl_hle_step)    == 44, "offset mismatch");
static_assert(offsetof(SPC700ArmState, reg_pc)          == 48, "offset mismatch");
static_assert(offsetof(SPC700ArmState, reg_psw)         == 50, "offset mismatch");
static_assert(offsetof(SPC700ArmState, reg_a)           == 51, "offset mismatch");
static_assert(offsetof(SPC700ArmState, reg_x)           == 52, "offset mismatch");
static_assert(offsetof(SPC700ArmState, reg_y)           == 53, "offset mismatch");
static_assert(offsetof(SPC700ArmState, reg_sp)          == 54, "offset mismatch");
static_assert(offsetof(SPC700ArmState, reg_halted)      == 55, "offset mismatch");
static_assert(offsetof(SPC700ArmState, opcode_saver)    == 56, "offset mismatch");
static_assert(offsetof(SPC700ArmState, cycle_counter)   == 60, "offset mismatch");
#endif

void bb_spc700_arm_run(SPC700ArmState* st);

/* Dispatch table and section bounds exported by apu_spc700_arm.S. */
extern const void* const bb_spc700_arm_dispatch_tbl[256];
extern const uint8_t bb_spc700_arm_hot_start[];
extern const uint8_t bb_spc700_arm_hot_end[];

#ifdef __cplusplus
}
#endif

#endif
