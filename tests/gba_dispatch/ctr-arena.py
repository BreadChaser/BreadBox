"""Exercise the production device JIT bridge with a simulated loan."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]

with tempfile.TemporaryDirectory() as directory:
    out = Path(directory)
    (out / 'check.c').write_text('''
#include <assert.h>
#include "bb_system.h"
#include "gpsp_config.h"

const bb_system_t bb_system_gba = {0};
static const bb_system_t other = {0};
static const bb_system_t *active = &bb_system_gba;
unsigned gpsp_gba_ram_cache_capacity;
bool bb_gba_jit(void **rom, void **ram, size_t rom_size, size_t ram_size);
enum { rom_bytes = 2 * 1024 * 1024 };
static unsigned char arena[rom_bytes + RAM_TRANSLATION_CACHE_LARGE_SIZE
                           + GBA_RAM_RANGE_STORAGE_BYTES];
static size_t available;
static unsigned loans;

const bb_system_t *bb_session_system(void) { return active; }

void *bb_exec_arena(size_t *bytes)
{
    ++loans;
    *bytes = available;
    return available ? arena : NULL;
}
int main(void)
{
    void *rom, *ram;
    const size_t small = RAM_TRANSLATION_CACHE_SMALL_SIZE;
    const size_t large = RAM_TRANSLATION_CACHE_LARGE_SIZE;

    available = rom_bytes + small + GBA_RAM_RANGE_STORAGE_BYTES - 1;
    assert(!bb_gba_jit(&rom, &ram, rom_bytes, small));
    assert(!rom && !ram);
    ++available;
    assert(bb_gba_jit(&rom, &ram, rom_bytes, small));
    assert(gpsp_gba_ram_cache_capacity == small);
    assert(rom == arena && ram == arena + rom_bytes);

    gpsp_gba_ram_cache_capacity = large;
    assert(!bb_gba_jit(&rom, &ram, rom_bytes, small));
    assert(!rom && !ram);
    available = sizeof(arena) - 1;
    assert(!bb_gba_jit(&rom, &ram, rom_bytes, small));
    assert(!rom && !ram);
    available = sizeof(arena);
    assert(bb_gba_jit(&rom, &ram, rom_bytes, small));
    assert(rom == arena && ram == arena + rom_bytes);
    assert(gpsp_gba_ram_cache_capacity == large);

    assert(!bb_gba_jit(&rom, &ram, rom_bytes, SIZE_MAX));
    assert(!rom && !ram);
    assert(!bb_gba_jit(&rom, &ram, SIZE_MAX, small));
    assert(!rom && !ram);
    available = 0;
    assert(!bb_gba_jit(&rom, &ram, rom_bytes, small));
    assert(!rom && !ram);
    active = &other;
    unsigned previous = loans;
    assert(!bb_gba_jit(&rom, &ram, rom_bytes, small));
    assert(!rom && !ram && loans == previous);
    return 0;
}
''')
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                    '-I' + str(root / 'include/breadbox'), '-I' + str(root / 'gba-core'),
                    out / 'check.c', root / 'systems/gba/gba_jit.c', '-o', out / 'check'], check=True)
    subprocess.run([out / 'check'], check=True)
    print('GBA device JIT loan: small and large cache boundaries include range storage')
