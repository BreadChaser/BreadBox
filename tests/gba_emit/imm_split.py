"""Compare the generated ARM immediate pieces under both build settings."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
emit = (root / 'gba-core/arm/arm_emit.h').read_text()
first = emit.index('u32 arm_disect_imm_32bit(')
body = emit[first:emit.index('\n#if __ARM_ARCH >= 7', first)]
harness = r'''
static void check(u32 val)
{
  u32 as[4], ar[4], bs[4], br[4];
  u32 n = arm_disect_imm_32bit(val, as, ar);
  assert(n == reference(val, bs, br));
  assert(!memcmp(as, bs, n * sizeof(*as)) && !memcmp(ar, br, n * sizeof(*ar)));
}

int main(void)
{
  for (u32 val = 0; val < 0x10000; val++) {
    for (u32 shift = 0; shift < 32; shift += 2)
      check((val << shift) | (shift ? val >> (32 - shift) : 0));
    check(val | (val << 16));
  }
  u32 value = 2463534242u;
  for (unsigned i = 0; i < 4000000; i++) {
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    check(value);
    check(0x08000000 | (value & 0x01ffffff));
    check(0x03000000 | (value & 0x7fff));
  }
  puts("13,114,112 ARM constants split identically");
}
'''
with tempfile.TemporaryDirectory() as work:
    source = Path(work) / 'check.c'
    source.write_text('#include <assert.h>\n#include <stdint.h>\n#include <stdio.h>\n'
                      '#include <string.h>\ntypedef uint32_t u32;\n'
                      '#define BB_GBA_TRIAL_IMMEDIATES 0\n' + body.replace('arm_disect_imm_32bit', 'reference') +
                      '\n#undef BB_GBA_TRIAL_IMMEDIATES\n#define BB_GBA_TRIAL_IMMEDIATES 1\n' + body + harness)
    binpath = Path(work) / 'check'
    subprocess.run(['cc', '-O2', '-no-pie', '-fsanitize=address,undefined', source, '-o', binpath], check=True)
    subprocess.run([binpath], check=True, timeout=45)
