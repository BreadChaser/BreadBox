/* SPDX-License-Identifier: GPL-2.0-or-later */
#define FIRE_IDLE_TEXT __attribute__((section(".gba_fire.text"), noipa))
#define arm_idle_pc_arm idle_loop_target_pc
/* The selected Thumb idle PC lives in the last spare userdef slot of reg[]:
 * a fixed address, so linking more zeroed state never moves its references. */
#define arm_idle_pc_thumb reg[REG_USERDEF + 31]

extern u8 *gamepak_buffers[32];
void arm_update_gba_firered_thumb(void);

/* FireRed and LeafGreen Rev 1 share this wait byte for byte. */
static inline bool firered_family_wait(const u8 *rom)
{
  u32 code = readaddress32(rom, 0xac);       /* no string pointer */
  return rom[0xbc] == 1 && (code == 0x45525042 || code == 0x45475042) &&  /* BPRE, BPGE */
         readaddress16(rom, 0x8be) == 0x8b91 &&
         readaddress32(rom, 0x8c0) == 0x40081c18 &&
         readaddress32(rom, 0x8c4) == 0xd0fa2800;
}

static inline uintptr_t select_arm_idle_thumb(void)
{
  arm_idle_pc_thumb = idle_loop_target_pc;
#ifndef TRACE_INSTRUCTIONS
  const u8 *rom = gamepak_buffers[0];
  if (rom && gamepak_size >= 0x8c8 && firered_family_wait(rom)) {
    arm_idle_pc_thumb = 0x080008c6;
    return (uintptr_t)arm_update_gba_firered_thumb;
  }
#endif
  return (uintptr_t)arm_update_gba_idle_thumb;
}

static FIRE_IDLE_TEXT void init_arm_idle_handlers(u32 *slots)
{
  slots[armfn_gbaup_idle_arm]   = (u32)(uintptr_t)arm_update_gba_idle_arm;
  slots[armfn_gbaup_idle_thumb] = (u32)select_arm_idle_thumb();
  slots[armfn_gbaup_arm]        = (u32)(uintptr_t)arm_update_gba_arm;
  slots[armfn_gbaup_thumb]      = (u32)(uintptr_t)arm_update_gba_thumb;
}

FIRE_IDLE_TEXT s32 firered_idle_cycles(s32 cycles, u32 last, u32 base, u32 mask)
{
  if (cycles >= 0 && base == 0x030030f0 && mask == 1 && !(last & 1) &&
      last == readaddress16(iwram, 0x8000 + 0x310c) &&
      cheat_master_hook - 0x080008be > 8) {
    /* These laps only read IWRAM and leave the same registers and flags.
     * Land on the same schedule check as repeated native branches, including
     * its overshoot: five ROM fetches and the emitter's halfword load charge. */
    const s32 lap = 17;
    return cycles % lap - lap;
  }
  return cycles;
}
