#!/usr/bin/env python3
"""Verify Continue protection through the production system descriptors in a 3DS ELF."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tools/layout'))
from core_literals import Elf

arm = Path(os.environ.get('DEVKITARM', '/opt/devkitpro/devkitARM')) / 'bin'
with tempfile.TemporaryDirectory() as scratch:
    obj = Path(scratch) / 'fields.o'
    subprocess.run([arm / 'arm-none-eabi-gcc', '-I' + str(root / 'include/breadbox'),
                    '-x', 'c', '-c', '-o', obj, '-'], check=True, text=True, input='''
#include <stddef.h>
#include "bb_system.h"
const unsigned offsets[] = {offsetof(bb_system_t, save), offsetof(bb_save_ops, protect_continue)};
''')
    save, protect = struct.unpack('<II', Elf(obj).contents('.rodata'))

def read(image, address, size):
    for slot, start, count in image.sections.values():
        if slot in image.allocated and start <= address and address + size <= start + count:
            header = image.headers[slot]
            if header[1] != 8:
                start = header[4] + address - start
                return image.data[start:start + size]
    raise ValueError(f'unmapped data at {address:#x}')

for name in sys.argv[1:]:
    program = Elf(name)
    symbols = {}
    for symbol, address, _, _, section in program.symbols:
        if section in program.allocated:
            symbols.setdefault(symbol, set()).add(address)
    for system in ('gba', 'gb', 'nes', 'snes'):
        descriptor = symbols.get('bb_system_' + system)
        if descriptor is None and system != 'gba':
            continue
        address, = descriptor
        pointer, = struct.unpack('<I', read(program, address + save, 4))
        assert read(program, pointer + protect, 1) == b'\x01', (name, system)
        print(f'{name}: the linked {system} save adapter protects Continue')
    if 'bb_system_ps1' in symbols:
        assert symbols['continue_frozen'] == symbols['bb_save_continue_held']
        print(f'{name}: PlayStation uses the shared Continue guard at its original variable')
