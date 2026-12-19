"""GBA states made under one BIOS and loaded under another (systems/gba/gba_state_bios.c), on the real core: the
interpreter and the ARM recompiler under qemu (check.c lists the cases). Without the check such loads freeze (printed
for the interpreter: that is the bug)."""
from pathlib import Path
import os, resource, shutil, subprocess, tempfile, zlib
here = Path(__file__).resolve().parent
root = here.parents[1]
cc = os.environ.get('ARM_TEST_CC') or shutil.which('arm-linux-gnueabihf-gcc')
qemu = os.environ.get('ARM_TEST_QEMU') or shutil.which('qemu-arm') or shutil.which('qemu-arm-static')
if not cc or not qemu:
    print('Set ARM_TEST_CC and ARM_TEST_QEMU.')
    raise SystemExit(77)
prefix, suffix = cc.rsplit('gcc', 1)
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
with tempfile.TemporaryDirectory() as directory:
    out = Path(directory)
    core = out / 'core'
    shutil.copytree(root / 'gba-core', core, ignore=shutil.ignore_patterns('*.o', '*.a', '*.so'))
    subprocess.run(['make', '-s', '-j2', '-C', core, 'platform=armv6-hardfloat', f'CC={cc}',
                    f'CXX={prefix}g++{suffix}', 'EXTRA_CFLAGS=-DSMALL_TRANSLATION_CACHE -DROM_BUFFER_SIZE=4'],
                   check=True, capture_output=True)
    subprocess.run([prefix + 'ld', '-r', '--wrap=load_bios', '-o', out / 'core.o', *core.rglob('*.o')], check=True)
    def image(source, target, base, *defs):
        subprocess.run([prefix + 'as', '-mcpu=arm7tdmi', *defs, here / source, '-o', out / 'img.o'], check=True)
        subprocess.run([prefix + 'ld', f'-Ttext={base:#x}', '-e', '_start', out / 'img.o', '-o', out / 'img.elf'], check=True)
        target.parent.mkdir(exist_ok=True)
        subprocess.run([prefix + 'objcopy', '-O', 'binary', out / 'img.elf', target], check=True)
    image('cart.S', out / 'cart.gba', 0x08000000)
    for mode in range(8):
        image('cart.S', out / f'cart{mode}.gba', 0x08000000, '--defsym', f'MODE={mode}')
    image('bios.S', out / 'a' / 'gba_bios.bin', 0)                          # BIOS file A
    image('bios.S', out / 'b' / 'gba_bios.bin', 0, '--defsym', 'VARIANT=1')  # BIOS file B: one byte different
    image('bios_retail.S', out / 'r' / 'gba_bios.bin', 0)                   # the retail layout's stand-in
    retail = zlib.crc32((out / 'r' / 'gba_bios.bin').read_bytes())
    subprocess.run([cc, '-O2', '-static', '-no-pie', '-I' + str(core / 'libretro/libretro-common/include'),
                    '-I' + str(root / 'systems/gba'), '-I' + str(root / 'include/breadbox'), '-DGBA_CORE(n)=n',
                    f'-DGBA_RETAIL_CRC={retail:#x}u', here / 'check.c',
                    root / 'systems/gba/gba_state_bios.c', out / 'core.o', '-Wl,--wrap=fopen',
                    '-lm', '-ldl', '-lrt', '-o', out / 'check'],
                   check=True)
    (out / 'empty').mkdir()
    (out / 'bad').mkdir()
    (out / 'oversized').mkdir()
    (out / 'oversized' / 'gba_bios.bin').write_bytes((out / 'a' / 'gba_bios.bin').read_bytes() + b'\0')
    for jit in ('0', '1'):
        run = subprocess.run([qemu, out / 'check', out / 'cart.gba', out, jit], capture_output=True, text=True, timeout=600)
        print(('interpreter' if jit == '0' else 'recompiler') + ':\n' + run.stdout.strip())
        assert run.returncode == 0, (jit, run.returncode, run.stdout[-500:], run.stderr[-500:])
