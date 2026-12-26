"""An unchanged native block must be publishable without writing to its code page."""
from pathlib import Path
import subprocess
import tempfile

core = Path(__file__).resolve().parents[2] / 'gba-core/arm/native_reuse.h'
source = core.read_text()
begin = source.find('static inline __attribute__((always_inline)) bool reuse_equal_words(')
if begin < 0:
    begin = source.index('void reuse_copy_native(')
end = source.index('\n#endif', begin)
copy_native = source[begin:end]

prelude = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
typedef uint8_t u8;
typedef uint32_t u32;
#define address32(bytes, at) (*(u32 *)((u8 *)(bytes) + (at)))
static u8 *stable_ram_end;
static bool ram_jit_written;
struct reuse_exit { u32 target, offset; };
struct reuse_entry { u32 native_size; unsigned exit_count; struct reuse_exit exits[2]; };
'''
checks = r'''
int main(void)
{
  size_t page = sysconf(_SC_PAGESIZE);
  u32 *code = mmap(NULL, page, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  assert(code != MAP_FAILED);
  u32 saved[] = {0xe2822001, 0xea000000, 0xe12fff1e, 0x1a000000};
  struct reuse_entry entry = {sizeof(saved), 2, {{0, 4}, {0, 12}}};
  memcpy(code, saved, sizeof(saved));
  code[1] |= 0x24;
  code[3] |= 0x42;
  stable_ram_end = (u8 *)code;
  assert(mprotect(code, page, PROT_READ) == 0);
  reuse_copy_native((u8 *)code, (const u8 *)saved, &entry);
  assert(!ram_jit_written && stable_ram_end == (u8 *)code + sizeof(saved));
  assert(code[1] == 0xea000024 && code[3] == 0x1a000042);

  assert(mprotect(code, page, PROT_READ | PROT_WRITE) == 0);
  code[0] = 0xe2822002;
  code[3] = 0x0a000042;
  stable_ram_end = (u8 *)code;
  reuse_copy_native((u8 *)code, (const u8 *)saved, &entry);
  assert(ram_jit_written && stable_ram_end == (u8 *)code + sizeof(saved));
  assert(code[0] == saved[0] && code[1] == 0xea000024 && code[3] == saved[3]);

  entry.exits[1].offset = 0;
  stable_ram_end = (u8 *)code;
  ram_jit_written = false;
  reuse_copy_native((u8 *)code, (const u8 *)saved, &entry);
  assert(ram_jit_written && stable_ram_end == (u8 *)code);
  assert(memcmp(code, saved, sizeof(saved)) == 0);
  munmap(code, page);
  puts("Stable JIT native writes, relinks and conservative fallback passed");
}
'''

with tempfile.TemporaryDirectory() as work:
    test = Path(work) / 'check.c'
    binary = Path(work) / 'check'
    test.write_text(prelude + copy_native + checks)
    subprocess.run(['cc', '-O2', '-no-pie', '-fsanitize=address,undefined', test, '-o', binary], check=True)
    subprocess.run([binary], check=True, timeout=10)
