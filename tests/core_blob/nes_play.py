"""Attach the real QuickNES object to the native form of its generated loadable entries."""
import importlib.util
import os
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[2]
build, archive, rom = map(Path, sys.argv[1:4])
sys.path.insert(0, str(root / 'tools/build'))
from coremk import memory_provider
import core_memory


def run(*args):
    subprocess.run(list(map(str, args)), cwd=root, check=True)


bindings = root / 'tools/build/retro-bindings.py'
provider = memory_provider('nes')
wrapper = build / 'nes-bindings.c'
run(sys.executable, bindings, 'nes', 'qnes_', wrapper, '--session-memory',
    f'--memory-provider={provider}', '--loadable')
obj = build / 'nes-linked.o'
run('ld', '-r', '--whole-archive', archive, '--no-whole-archive', '-o', obj)
core_memory.apply('nes', obj, 'nm', 'objcopy', provider)
run('objcopy', '--rename-section', '.init_array=.nes_test_init',
    '--rename-section', '.fini_array=.nes_test_fini', obj)

spec = importlib.util.spec_from_file_location('bindings', bindings)
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
table = build / 'nes-linked-table.c'
entries = [f' header->entry[{i}] = (uintptr_t)retro_{name};'
           for i, (_, name, *_rest) in enumerate(module.ENTRIES)]
arrays = [f'nes_{kind}_{end}' for kind in ('init', 'fini') for end in ('start', 'end')]
addresses = [f' header->{symbol.removeprefix("nes_")} = (uintptr_t){symbol};' for symbol in arrays]
table.write_text('\n'.join(['#include "core_blob.h"', '#include <libretro.h>',
                            *(f'extern const char {symbol}[];' for symbol in arrays),
                            'void nes_linked_table(bb_core_blob_header *header)', '{',
                            *addresses, *entries, '}\n']))
objects = []
san = os.environ.get('BB_NES_CONFORMANCE_SAN', '').split()
for index, src in enumerate((wrapper, table, Path('tests/core_blob/nes_play.c'),
                             Path('systems/common/gb_mem.c'), Path('systems/common/retro_host.c'))):
    dest = build / f'nes-host-{index}.o'
    run('cc', '-std=gnu11', '-O1', '-g', *san, '-Iinclude/breadbox', '-Isystems/common',
        '-Icore/deps/libretro-common/include', '-c', src, '-o', dest)
    objects.append(dest)
exe = build / 'nes-play'
run('c++', '-no-pie', *san, *objects, obj, '-Wl,-T,tests/core_blob/nes_play.ld', '-pthread', '-lm', '-o', exe)
run(exe, rom)
