#!/usr/bin/env python3
"""The production IWRAM dispatch clear (cpu_threaded.c reuse_invalidate_dispatch) never writes
outside the table: empty, single-slot and random code ranges, and the full range [0, 0x8000].
flush_dynarec_caches sets it and clears at once (save-state load and rewind through savestate.c,
enabling the dynarec); init_dynarec_caches sets it at power-on and reset (init_main), and the next
RAM flush clears it. A guard word on each side of the table must survive every clear."""
from pathlib import Path
import re, subprocess, tempfile
root = Path(__file__).resolve().parents[2]
s = (root/'gba-core/cpu_threaded.c').read_text()
a = s.index('static DISPATCH_FLUSH_TEXT void __attribute__((noipa)) reuse_invalidate_dispatch')
b = s.index('\n}\n', a) + 3
helper = s[a:b]
# The full-flush paths set exactly this range before flushing.
for fn in ('void init_dynarec_caches(void)', 'void flush_dynarec_caches(void)'):
    body = s[s.index(fn):s.index('\n}\n', s.index(fn))]
    assert 'iwram_code_min = 0;' in body and 'iwram_code_max = 0x8000;' in body, fn
flush = s[s.index('void flush_dynarec_caches(void)'):]
assert 'flush_translation_cache_ram();' in flush[:flush.index('\n}\n')]
for path, call in (('gba-core/savestate.c', 'flush_dynarec_caches'), ('gba-core/libretro/libretro.c', 'flush_dynarec_caches')):
    assert call in (root/path).read_text(), (path, call)
code = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t u32;
#define MIN(a,b) ((a) < (b) ? (a) : (b))
#define DISPATCH_FLUSH_TEXT
static u32 iwram_code_min, iwram_code_max, reuse_ram_flushes;
''' + helper + r'''
enum { WORDS = 0x8000 / 4 };
static u32 area[WORDS + 2];
static void clear(u32 min, u32 max)
{
  for (u32 i = 1; i <= WORDS; i++) area[i] = 0;
  if (max >= min) for (u32 i = min >> 2; i <= MIN(max >> 2, WORDS - 1); i++) area[1 + i] = i | 1;
  area[0] = area[WORDS + 1] = 0x12345678;
  iwram_code_min = min; iwram_code_max = max;
  reuse_invalidate_dispatch(area + 1, 0, WORDS * 4);
  assert(area[0] == 0x12345678 && area[WORDS + 1] == 0x12345678);
  for (u32 i = 1; i <= WORDS; i++) assert(!area[i]);
}
int main(void)
{
  clear(~0u, 0);              /* nothing translated since the last flush */
  clear(0, 0); clear(0x7ffc, 0x7ffc); clear(0x7ffc, 0x7fff);
  clear(0, 0x8000);           /* init, state load, rewind, reset */
  srand(7);
  for (int n = 0; n < 20000; n++) {
    u32 x = rand() & 0x7fff, y = rand() & 0x7fff;
    clear(MIN(x, y), x > y ? x : y);
  }
  puts("IWRAM dispatch clear: guards intact for empty, last-slot, full-flush and random ranges");
}
'''
with tempfile.TemporaryDirectory() as d:
    d = Path(d); (d/'t.c').write_text(code)
    subprocess.run(['cc', '-std=gnu11', '-O1', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    str(d/'t.c'), '-o', str(d/'t')], check=True)
    subprocess.run([str(d/'t')], check=True)
