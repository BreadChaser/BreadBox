#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint32_t u32;
typedef int32_t s32;
typedef int8_t s8;
#include <stdbool.h>
#define MIN(a, b) ((a) < (b) ? (a) : (b))

static u32 idle_loop_target_pc = 0x080008b2;
static u32 cheat_master_hook = UINT32_MAX;
static u32 gamepak_size;
static u8 iwram[0x10000];
u8 *gamepak_buffers[32];
enum { REG_USERDEF = 32 };
static u32 reg[64];

static u32 readaddress16(const u8 *base, unsigned offset)
{
  return base[offset] | (u32)base[offset + 1] << 8;
}

static u32 readaddress32(const u8 *base, unsigned offset)
{
  return readaddress16(base, offset) | readaddress16(base, offset + 2) << 16;
}

enum {armfn_gbaup_idle_arm, armfn_gbaup_idle_thumb, armfn_gbaup_arm, armfn_gbaup_thumb};
static u32 arm_update_gba_idle_arm(u32 pc) { return pc; }
static u32 arm_update_gba_idle_thumb(u32 pc) { return pc; }
static u32 arm_update_gba_arm(u32 pc) { return pc; }
static u32 arm_update_gba_thumb(u32 pc) { return pc; }
#include "../../gba-core/arm/firered_idle.h"
void arm_update_gba_firered_thumb(void) {}

int main(void)
{
  u8 rom[0x8c8] = {0};
  static const u8 loop[] = {0x91, 0x8b, 0x18, 0x1c, 0x08, 0x40, 0x00, 0x28, 0xfa, 0xd0};
  gamepak_size = sizeof(rom);
  gamepak_buffers[0] = rom;
  memcpy(rom + 0xac, "BPRE", 4);
  memcpy(rom + 0x8be, loop, sizeof(loop));

  assert(select_arm_idle_thumb() == (uintptr_t)arm_update_gba_idle_thumb);
  assert(arm_idle_pc_thumb == 0x080008b2);
  rom[0xbc] = 1;
  assert(select_arm_idle_thumb() == (uintptr_t)arm_update_gba_firered_thumb);
  assert(arm_idle_pc_thumb == 0x080008c6);
  assert(arm_idle_pc_arm == 0x080008b2);
  u32 handlers[4];
  init_arm_idle_handlers(handlers);
  assert(handlers[armfn_gbaup_idle_thumb] == (u32)(uintptr_t)arm_update_gba_firered_thumb);
  assert(handlers[armfn_gbaup_idle_arm] == (u32)(uintptr_t)arm_update_gba_idle_arm);

  for (unsigned i = 0; i < sizeof(loop); i++) {
    rom[0x8be + i] ^= 1;
    assert(select_arm_idle_thumb() == (uintptr_t)arm_update_gba_idle_thumb);
    assert(arm_idle_pc_thumb == 0x080008b2);
    rom[0x8be + i] ^= 1;
  }
  rom[0xac] = 'X';
  assert(select_arm_idle_thumb() == (uintptr_t)arm_update_gba_idle_thumb);

  iwram[0x8000 + 0x310d] = 0x42;
  for (s32 cycles = -20; cycles <= 4096; cycles++) {
    s32 repeated = cycles;
    while (repeated >= 0)
      repeated -= 17;
    assert(firered_idle_cycles(cycles, 0x4200, 0x030030f0, 1) == repeated);
  }

  assert(firered_idle_cycles(17, 0, 0x030030f0, 1) == 17);
  /* A direct entry with the VBlank flag already set exits on the next lap. */
  iwram[0x8000 + 0x310c] = 1;
  assert(firered_idle_cycles(17, 0x4201, 0x030030f0, 1) == 17);
  iwram[0x8000 + 0x310c] = 0;
  assert(firered_idle_cycles(17, 0x4200, 0x030030ee, 1) == 17);
  assert(firered_idle_cycles(17, 0x4200, 0x030030f0, 2) == 17);
  for (cheat_master_hook = 0x080008be; cheat_master_hook <= 0x080008c6; cheat_master_hook += 2)
    assert(firered_idle_cycles(17, 0x4200, 0x030030f0, 1) == 17);

  /* LeafGreen Rev 1 has the same wait. */
  rom[0xac] = 'B'; memcpy(rom + 0xac, "BPGE", 4);
  assert(select_arm_idle_thumb() == (uintptr_t)arm_update_gba_firered_thumb);
  assert(arm_idle_pc_thumb == 0x080008c6);

  puts("FireRed Thumb wait uses the taken edge and preserves the scheduler phase");
  puts("LeafGreen Rev 1 shares FireRed's wait");
  return 0;
}
