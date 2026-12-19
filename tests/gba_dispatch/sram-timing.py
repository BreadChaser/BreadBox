"""Check CPU save-bus clocks against the mGBA/GBATEK byte timings.

Run 128 accesses from the same loop on both buses. Subtract the IWRAM
control (one data clock per access) to cancel instruction and fetch timing.
"""
from pathlib import Path
import subprocess
import sys
import tempfile

import armcore


def build(out, cc):
    prefix = cc.rsplit('gcc', 1)[0]
    core = armcore.root / 'gba-core'
    subprocess.run(['make', '-s', '-j2', '-C', out, '-f', core / 'Makefile',
                    f'CORE_DIR={core}', 'platform=armv6-hardfloat', 'STATIC_LINKING=1',
                    f'CC={cc}', f'CXX={prefix}g++', f'AR={prefix}ar', 'TARGET=core.a',
                    'EXTRA_CFLAGS=-DSMALL_TRANSLATION_CACHE -DROM_BUFFER_SIZE=4 -march=armv6k -mfpu=vfp'],
                   check=True)
    check = out / 'check'
    subprocess.run([cc, '-O2', '-static', '-no-pie', '-Wl,--wrap=update_gba',
                    '-I' + str(core / 'libretro/libretro-common/include'),
                    armcore.here / 'sram-timing.c', out / 'core.a', '-lm', '-o', check], check=True)
    return check, armcore.image(out, cc, 'sram-timing-cart.S', 'cart.gba', 0x08000000)


def check_timing(output, engine):
    rows = {}
    for line in output.splitlines():
        address, op, wait, restored, ticks = line.split()
        rows[int(address, 16), int(op), int(wait), int(restored)] = int(ticks)
    expected = [640, 512, 384, 1152]
    for op, name in enumerate(('LDRB', 'STRB', 'LDRSB')):
        baseline = rows[0x03001234, op, -1, 0]
        for bus in (0x0e001234, 0x0fff1234):
            measured = [128 + rows[bus, op, wait, 0] - baseline for wait in range(4)]
            assert measured == expected, (engine, name, hex(bus), measured, expected)
        assert rows[0x0e001234, op, -1, 0] == rows[0x0e001234, op, 0, 0], (engine, name, 'reset')
        assert rows[0x0e001234, op, 3, 1] == rows[0x0e001234, op, 3, 0], (engine, name, 'state load')
        assert len({rows[0x10001234, op, wait, 0] for wait in range(4)}) == 1, (engine, name, 'invalid')
        print(f'{engine} {name}: 128 save bus accesses take {expected} clocks at WAITCNT 0–3')


cc, qemu = armcore.toolchain()
with tempfile.TemporaryDirectory() as directory:
    check, cart = build(Path(directory), cc)
    selected = sys.argv[1:] or ['0', '1']
    for jit in selected:
        check_timing(armcore.run(qemu, check, cart, jit), ('interpreter', 'dynarec')[int(jit)])
