/* GPL-2.0-or-later. Cartridge save-bus timings derived from WAITCNT. */
#include "common.h"

#define SRAM_TIMING_TEXT __attribute__((section(".gba_sram_timing.text")))

extern const u8 ws012_nonseq[];

static SRAM_TIMING_TEXT __attribute__((noinline)) void reload_sram_timing(void)
{
  u8 cycles = 1 + ws012_nonseq[read_ioreg(REG_WAITCNT) & 3];
  ws_cyc_nseq[0xE][0] = ws_cyc_nseq[0xF][0] = cycles;
}

void SRAM_TIMING_TEXT reload_cart_timing(void)
{
  reload_timing_info();
  reload_sram_timing();
}

void SRAM_TIMING_TEXT reload_state_timing(void)
{
  video_reload_counters();
  video_reset_map_pairs();
  reload_sram_timing();
}

#if defined(HAVE_DYNAREC) && defined(ARM_ARCH)
extern void install_sram_byte_handlers(void);

void SRAM_TIMING_TEXT init_emitter_with_sram(bool must_swap)
{
  init_emitter(must_swap);
  install_sram_byte_handlers();
}
#endif
