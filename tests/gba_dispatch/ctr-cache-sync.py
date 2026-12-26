"""Run the CTR publication policy against mock cache services."""
from pathlib import Path
from itertools import product
import subprocess
import tempfile

core = Path(__file__).resolve().parents[2] / 'gba-core/cpu_threaded.c'
text = core.read_text()
start = text.index('void translate_icache_sync() {')
sync = text[start:text.index('/* End of Cache invalidation */', start)]
pre = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
typedef uint8_t u8;
#define _3DS 1
#define CTR_CURRENT_PROCESS 0xffff8001u
static u8 rom[4096], ram[4096];
static u8 *rom_translation_ptr, *ram_translation_ptr;
static u8 *last_rom_translation_ptr, *last_ram_translation_ptr;
static u8 *stable_ram_end;
static int ram_jit_written;
static unsigned full, partial, insn;
static int fail;

static void ctr_flush_invalidate_cache(void) { full++; }
static void ctr_invalidate_code_cache(void) { insn++; }
static void platform_cache_sync(void *start, void *end)
{
  assert((u8 *)start < (u8 *)end);
  ctr_flush_invalidate_cache();
}
static int32_t ctr_flush_process_data_cache(uint32_t process, uint32_t start, uint32_t bytes)
{
  assert(process == CTR_CURRENT_PROCESS && start == (uint32_t)(uintptr_t)last_rom_translation_ptr);
  assert(bytes > 0 && bytes <= 2048);
  partial++;
  return fail ? -1 : 0;
}
'''
post = r'''
static void run(unsigned rom_len, unsigned ram_len, int svc_fail, unsigned expected_full,
                unsigned expected_partial, unsigned expected_insn)
{
  last_rom_translation_ptr = rom;
  last_ram_translation_ptr = ram;
  rom_translation_ptr = rom + rom_len;
  ram_translation_ptr = ram + ram_len;
  stable_ram_end = ram;
  ram_jit_written = 1;
  full = partial = insn = 0;
  fail = svc_fail;
  translate_icache_sync();
  assert(last_rom_translation_ptr == rom_translation_ptr && last_ram_translation_ptr == ram_translation_ptr);
  translate_icache_sync();
  assert(full == expected_full && partial == expected_partial && insn == expected_insn);
}
int main(void)
{
  const unsigned range = BB_GBA_TRIAL_ROM_SYNC;
  run(0, 0, 0, 0, 0, 0);
  run(1, 0, 0, !range, range, range);
  run(2048, 0, 0, !range, range, range);
  run(2049, 0, 0, 1, 0, 0);
  run(8, 0, 1, 1, range, 0);
  run(0, 32, 0, 1, 0, 0);
  run(32, 32, 0, 2 - BB_GBA_TRIAL_SMC, 0, 0);
#if STABLE_RAM_JIT
  last_rom_translation_ptr = rom_translation_ptr = rom;
  last_ram_translation_ptr = ram;
  ram_translation_ptr = stable_ram_end = ram + 32;
  full = 0;
  ram_jit_written = 0;
  translate_icache_sync();
  assert(full == 0 && last_ram_translation_ptr == ram_translation_ptr);

  /* A dirty native branch prevents reuse even when the rest of the batch
   * already contains the necessary bytes. */
  last_ram_translation_ptr = ram;
  ram_jit_written = 1;
  translate_icache_sync();
  assert(full == 1 && last_ram_translation_ptr == ram_translation_ptr);
#endif
  printf("CTR cache publication passed, whole-cache coalescing %d, scoped data flush %d\n",
         BB_GBA_TRIAL_SMC, range);
}
'''
with tempfile.TemporaryDirectory() as work:
    source = Path(work) / 'check.c'
    source.write_text(pre + sync + post)
    binary = Path(work) / 'check'
    for smc, scoped, stable in product((0, 1), repeat=3):
        subprocess.run(['cc', '-O2', '-no-pie', '-fsanitize=address,undefined',
                        f'-DBB_GBA_TRIAL_SMC={smc}', f'-DBB_GBA_TRIAL_ROM_SYNC={scoped}',
                        f'-DSTABLE_RAM_JIT={stable}', '-DRAM_CACHE_CAPACITY=sizeof(ram)',
                        '-Dram_translation_cache=ram',
                        source, '-o', binary], check=True)
        subprocess.run([binary], check=True, timeout=10)
