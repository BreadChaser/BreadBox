/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include "common.h"

extern timer_type timer[4];
extern s32 video_count;

u32 reg[64];
u16 io_registers[512];
dma_transfer_type dma[DMA_CHAN_CNT];
u32 cheat_master_hook = ~0U;
int serial_mode;
u32 serial_irq_cycles;

static unsigned polls, sound, scans, transfers, serial_ticks;
static unsigned expected_sound_tick, expected_sound_line, expected_sound_phase;
static irq_type interrupts;

void process_cheats(void) { assert(false); }
void render_gbc_sound(void) { assert(false); }
void video_reload_counters(void) { assert(false); }
void update_scanline(void) { scans++; }

cpu_alert_type dma_transfer(unsigned channel, int *cycles)
{
  assert(channel == 3 && read_ioreg(REG_VCOUNT) == 159);
  /* The baseline exposes pre-HBlank DISPSTAT until this DMA returns. */
  assert(!(read_ioreg(REG_DISPSTAT) & 2));
  transfers++;
  *cycles += 5;
  return CPU_ALERT_NONE;
}

unsigned sound_timer(fixed8_24 step, u32 channel)
{
  assert(step == channel + 1 && sound == channel);
  assert(cpu_ticks == expected_sound_tick);
  assert(read_ioreg(REG_VCOUNT) == expected_sound_line);
  assert((read_ioreg(REG_DISPSTAT) & 2) == expected_sound_phase);
  sound++;
  return 0;
}

bool update_serial(unsigned cycles)
{
  serial_ticks += cycles;
  if (serial_irq_cycles) {
    assert(cycles <= serial_irq_cycles);
    serial_irq_cycles -= cycles;
    return !serial_irq_cycles;
  }
  return false;
}

u32 serial_next_event(void) { return serial_irq_cycles ? serial_irq_cycles : ~0U; }

cpu_alert_type flag_interrupt(irq_type irq)
{
  interrupts |= irq;
  write_ioreg(REG_IF, interrupts);
  return CPU_ALERT_NONE;
}

u32 check_and_raise_interrupts(void)
{
  polls++;
  if (!interrupts)
    return 0;
  reg[CPU_HALT_STATE] = CPU_ACTIVE;
  return 1;
}

static void sleeping_line(void)
{
  init_main();
  memset(reg, 0, sizeof(reg));
  memset(io_registers, 0, sizeof(io_registers));
  memset(dma, 0, sizeof(dma));
  for (unsigned i = 0; i < DMA_CHAN_CNT; i++)
    dma[i].start_type = DMA_INACTIVE;
  serial_mode = SERIAL_MODE_DISABLED;
  serial_irq_cycles = 0;
  polls = sound = scans = transfers = serial_ticks = interrupts = 0;
  reg[CPU_HALT_STATE] = CPU_HALT;
  execute_cycles = video_count = 7;
  write_ioreg(REG_IE, 0x3fff);
  write_ioreg(REG_VCOUNT, 199);
  write_ioreg(REG_DISPSTAT, (201 << 8) | 0x23);
}

static void test_vblank(unsigned timer_tick, int link_mode)
{
  sleeping_line();
  serial_mode = link_mode;
  if (timer_tick) {
    timer[0] = (timer_type){timer_tick, 4096, 0, 1, TIMER_DS_CHANNEL_A, 0, TIMER_PRESCALE};
    timer[1] = (timer_type){1, 5, 0, 2, TIMER_DS_CHANNEL_B, 0, TIMER_CASCADE};
    expected_sound_tick = timer_tick;
    expected_sound_line = 200;
    expected_sound_phase = timer_tick > 967 ? 2 : 0;
  }
  assert(update_gba(0) == (0x40000000 | 960));
  assert(cpu_ticks == 1239);
  assert(serial_ticks == ((!BB_GBA_TRIAL_SERIAL || link_mode) ? cpu_ticks : 0));
  assert(read_ioreg(REG_VCOUNT) == 201 && (read_ioreg(REG_DISPSTAT) & 7) == 5);
  assert(interrupts == IRQ_VCOUNT && scans == 0 && transfers == 0);
  assert(sound == (timer_tick ? 2u : 0u));
  if (timer_tick) {
    assert(timer[0].count == (int)(4096 + timer_tick - cpu_ticks));
    assert(timer[1].count == 5 && read_ioreg(REG_TM1D) == (u16)-5);
  }
  unsigned folded = BB_GBA_TRIAL_SCHEDULER && !link_mode && (!timer_tick || timer_tick == 1239);
  assert(polls == (BB_GBA_TRIAL_IRQ ? 1 : 3 - folded + (timer_tick == 1100)));
}

int main(void)
{
  test_vblank(0, SERIAL_MODE_DISABLED);
  test_vblank(1239, SERIAL_MODE_DISABLED); /* sound DMA tie with the line boundary */
  test_vblank(1100, SERIAL_MODE_DISABLED); /* sound observes HBlank mid-line */
  test_vblank(967, SERIAL_MODE_DISABLED);  /* timers run before the HBlank edge */
  test_vblank(0, SERIAL_MODE_RFU);

  sleeping_line();
  serial_irq_cycles = 1100;
  assert(update_gba(0) == (0x40000000 | 139));
  assert(serial_irq_cycles == 0 && serial_ticks == 1100 && cpu_ticks == 1100);
  assert(interrupts == IRQ_SERIAL && (read_ioreg(REG_DISPSTAT) & 7) == 3);

  sleeping_line();
  write_ioreg(REG_VCOUNT, 200);
  write_ioreg(REG_DISPSTAT, (201 << 8) | 0x31);
  assert(update_gba(0) == (0x40000000 | 272));
  assert(cpu_ticks == 7 && (read_ioreg(REG_DISPSTAT) & 7) == 3 && interrupts == IRQ_HBLANK);

  sleeping_line();
  reg[CPU_HALT_STATE] = CPU_ACTIVE;
  write_ioreg(REG_VCOUNT, 159);
  write_ioreg(REG_DISPSTAT, 0);
  dma[3].start_type = DMA_START_HBLANK;
  assert(update_gba(0) == 267);
  assert(polls == !BB_GBA_TRIAL_IRQ && scans == 1 && transfers == 1 && read_ioreg(REG_DISPSTAT) == 2);
  printf("GBA line IRQ, HBlank DMA and cascaded sound timers, scheduler trial %d: passed\n",
         BB_GBA_TRIAL_SCHEDULER);
}
