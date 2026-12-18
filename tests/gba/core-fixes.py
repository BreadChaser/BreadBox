#!/usr/bin/env python3
"""Two gpSP core fixes, run from the production source:
1. update_timers(): an overflowed timer's counter register shows its reload value at once. It read 0 until the
   next tick; GBA Video carts read Timer 1 right after its overflow IRQ, took 0 as a full lap and decoded ~4 billion
   samples over their own state (Disney Vol. 1 crash), and Ms. Pac-Man - Maze Madness hung at frame 1024.
2. A branch into memory nothing can execute: every region either translates or gets the bridge entry (no -1 jump),
   and the bridge sleeps the CPU until the next interrupt when the target is not VRAM."""
from pathlib import Path
import re, subprocess, tempfile
r = Path(__file__).resolve().parents[2]
main = (r / 'gba-core/main.c').read_text()
a = main.index('static unsigned update_timers(')
timers = main[a:main.index('\nvoid init_main(void)', a)]
cpu = (r / 'gba-core/cpu.cc').read_text()
a = cpu.index('u32 function_cc execute_arm_vram(u32 cycles)')
bridge = cpu[a:cpu.index('\nvoid init_cpu(void)', a)]
threaded = (r / 'gba-core/cpu_threaded.c').read_text()
lookup = re.search(r'#ifdef HAVE_VRAM_INTERPRETER\n(.*?)#else', threaded, re.S)[1]
bridged = re.search(r'#define pc_region_bridged\(r\)\s*\\\n(.*?)\n\n', threaded, re.S)[1]
sound = (r / 'gba-core/sound.c').read_text()
a = sound.index('unsigned sound_timer(')
stimer = sound[a:sound.index('\nvoid sound_reset_fifo(', a)]
for name, body in (('update_timers', timers), ('execute_arm_vram', bridge), ('sound_timer', stimer)):
    assert body.count('{') == body.count('}'), name

code = r'''#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef int32_t s32; typedef uint32_t u32; typedef u16 irq_type;
#define function_cc
#define TIMER_INACTIVE 0
#define TIMER_PRESCALE 1
#define TIMER_CASCADE 2
#define IRQ_TIMER0 0x0008
#define REG_TM0D 0x80
#define REG_TMXD(n) (REG_TM0D + (2 * (n)))
#define REG_PC 15
#define REG_CPSR 16
#define CPU_HALT_STATE 18
#define CPU_ACTIVE 0
#define CPU_HALT 1
#define PROFILE_EVENT(n) ((void)0)
#define cycles_to_run(c) ((c) & 0x7FFF)
#define completed_frame(c) ((c) & 0x80000000)
static u16 io_registers[0x200];
#define write_ioreg(regnum, val) io_registers[(regnum)] = (u16)(val)
typedef struct { s32 count; u32 reload, prescale, frequency_step, direct_sound_channels, irq, status; } timer_type;
static timer_type timer[4];
static unsigned sound_timer(u32 step, u32 channel) { (void)step; (void)channel; return 0; }
''' + timers + r'''
static u32 reg[64];
static bool vram_interpreter_active, vram_interpreter_smc;
static unsigned updates, interpreted;
static u32 update_gba(int cycles) { (void)cycles; updates++; return 0x80000000; }
static u32 execute_arm_internal(u32 cycles, bool vram_only) { (void)cycles; assert(vram_only); interpreted++; return 0; }
''' + bridge + r'''
#define pc_region_bridged(r) ''' + bridged.replace('\\\n', ' ') + r'''
static bool region_entered(unsigned pcregion)
{
  switch (pcregion) {
''' + lookup.split('#define vram_lookup_region', 1)[1].replace('\\', '').strip() + r'''
  case 0x0: case 0x2: case 0x3: case 0x8 ... 0xD:
    return true;
  }
  return false;
}
static void start(unsigned i, u32 reload, u32 prescale, u32 status)
{
  timer[i] = (timer_type){ .reload = reload, .prescale = prescale, .status = status, .irq = 1 };
  timer[i].count = (s32)(reload << prescale);
  write_ioreg(REG_TMXD(i), -(s32)reload);
}
int main(void)
{
  /* Timer 0 at sample rate, Timer 1 counting its overflows: a 0x800-sample ring (the Video carts' setup). */
  for (unsigned i = 0; i < 4; i++) timer[i].status = TIMER_INACTIVE;
  start(0, 512, 0, TIMER_PRESCALE);
  start(1, 0x800, 0, TIMER_CASCADE);
  assert(io_registers[REG_TMXD(1)] == 0xF800);
  irq_type irq = 0;
  for (unsigned lap = 0; lap < 3; lap++) {
    for (unsigned sample = 0; sample < 0x800; sample++) {
      update_timers(&irq, 512);
      u16 seen = io_registers[REG_TMXD(1)];
      assert(seen >= 0xF800);   /* never 0: the count the game reads stays inside its ring */
      assert(seen == (u16)(0xF800 + (sample + 1) % 0x800));
      assert(io_registers[REG_TMXD(0)] == (u16)(0x10000 - 512));
    }
    assert(irq & (IRQ_TIMER0 << 1));
    irq = 0;
  }
  /* A prescaled timer overflowing inside one step shows the reload plus the cycles past it. */
  start(2, 100, 6, TIMER_PRESCALE);
  update_timers(&irq, (100 << 6) + (3 << 6));
  assert(io_registers[REG_TMXD(2)] == (u16)(0x10000 - 100 + 3));

  /* Every region the dynarec can be asked to run is translated or bridged: none falls through to ~0. */
  for (unsigned region = 0; region <= 0xFF; region++) {
    assert(region_entered(region));
    bool bridged = pc_region_bridged(region);
    assert(bridged == !(region == 0 || region == 2 || region == 3 || (region >= 8 && region <= 0xD)));
  }
  /* The bridge: VRAM is interpreted; a wild target sleeps until the next interrupt (frames go on). */
  reg[REG_PC] = 0x06000100; reg[CPU_HALT_STATE] = CPU_ACTIVE;
  execute_arm_vram(100);
  assert(interpreted == 1 && reg[CPU_HALT_STATE] == CPU_ACTIVE);
  const u32 wild[] = { 0x1f411f40, 0x01fffdfe, 0xe0200002, 0x04000000, 0x05000000, 0x07000000, 0x0e000000 };
  for (unsigned i = 0; i < sizeof(wild) / sizeof(*wild); i++) {
    unsigned before = updates;
    reg[REG_PC] = wild[i]; reg[CPU_HALT_STATE] = CPU_ACTIVE;
    assert(completed_frame(execute_arm_vram(100)));
    assert(reg[CPU_HALT_STATE] == CPU_HALT && updates == before + 1 && interpreted == 1);
  }
  puts("gpSP core fixes: overflowed timers show their reload (cascade + prescaled), every PC region "
       "translates or bridges, a wild jump sleeps the CPU instead of branching to -1: PASS");
}
'''
sound_code = r'''#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int8_t s8; typedef uint32_t u32; typedef int32_t s32; typedef int64_t s64;
typedef u32 fixed8_24;
#define fp8_24_fractional_part(x) ((x) & 0xFFFFFFu)
#define BUFFER_SIZE 65536
enum { DIRECT_SOUND_INACTIVE = 0, DIRECT_SOUND_RIGHT = 1, DIRECT_SOUND_LEFT = 2, DIRECT_SOUND_LEFTRIGHT = 3 };
typedef struct {
  s8 fifo[32]; u32 fifo_base, fifo_top, fifo_fractional, buffer_index, volume_halve, status;
} direct_sound_struct;
typedef struct { u32 direct_sound_channel; } dma_stub;
static direct_sound_struct direct_sound_channel[2];
static dma_stub dma[4];
static u32 sound_on = 1;
static s32 sound_buffer[BUFFER_SIZE];
static void dma_transfer(unsigned ch, int *ret) { (void)ch; *ret += 1; }
''' + stimer + r'''
int main(void)
{
  dma[1].direct_sound_channel = 99;
  dma[2].direct_sound_channel = 99;
  /* Exhaustive check of 32-bit vs 64-bit rounding across all 511 possible diffs and all 65536 fractions. */
  for (int d = -255; d <= 255; d++) {
    s32 diff = d * 128;
    s32 diff7 = diff >> 7;
    for (u32 f = 0; f < 65536; f++) {
      s32 ref = (s32)((((s64)diff * f) + (1 << 15)) >> 16);
      s32 fast = ((diff7 * (s32)f) + (1 << 8)) >> 9;
      assert(ref == fast);
    }
  }
  /* Exercise the real sound_timer() body for RIGHT, LEFT, LEFTRIGHT x volume_halve {0,1} x extremes. */
  const s8 vals[] = { -128, -127, -1, 0, 1, 64, 126, 127 };
  for (u32 mode = DIRECT_SOUND_RIGHT; mode <= DIRECT_SOUND_LEFTRIGHT; mode++) {
    for (u32 vol = 0; vol <= 1; vol++) {
      for (unsigned ia = 0; ia < sizeof(vals); ia++) {
        for (unsigned ib = 0; ib < sizeof(vals); ib++) {
          direct_sound_struct *ds = &direct_sound_channel[0];
          memset(ds, 0, sizeof(*ds));
          ds->fifo[0] = vals[ia];
          ds->fifo[1] = vals[ib];
          ds->fifo_top = 20;
          ds->volume_halve = vol;
          ds->status = mode;
          ds->fifo_fractional = (ia * 0x13579u + ib * 0x2468au) & 0xFFFFFFu;
          u32 step = 0x555555u;
          s32 cur = (vals[ia] * 256) >> vol;
          s32 nxt = (vals[ib] * 256) >> vol;
          s32 expect[16] = {0};
          u32 frac = ds->fifo_fractional, idx = 0;
          while (frac <= 0xFFFFFFu) {
            s32 s = cur + (s32)((((s64)(nxt - cur) * (frac >> 8)) + (1 << 15)) >> 16);
            if (mode & 2) expect[idx] += s;
            if (mode & 1) expect[idx + 1] += s;
            frac += step;
            idx = (idx + 2) % BUFFER_SIZE;
          }
          memset(sound_buffer, 0, 16 * sizeof(s32));
          sound_timer(step, 0);
          assert(ds->buffer_index == idx && ds->fifo_fractional == (frac & 0xFFFFFFu));
          assert(memcmp(sound_buffer, expect, 16 * sizeof(s32)) == 0);
        }
      }
    }
  }
  puts("gpSP sound_timer 32-bit interpolation: 33,488,896 exhaustive + 384 live sound_timer cases exact: PASS");
}
'''
with tempfile.TemporaryDirectory() as d:
    p = Path(d)
    (p / 'test.c').write_text(code)
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wno-unused-function', '-fsanitize=address,undefined',
                    str(p / 'test.c'), '-o', str(p / 'test')], check=True)
    subprocess.run([str(p / 'test')], check=True)
    (p / 'sound_test.c').write_text(sound_code)
    subprocess.run(['cc', '-O2', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    str(p / 'sound_test.c'), '-o', str(p / 'sound_test')], check=True)
    subprocess.run([str(p / 'sound_test')], check=True)
