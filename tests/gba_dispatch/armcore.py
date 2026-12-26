"""Shared by the cartridge timing tests: build the real gpSP core for ARM, link a C driver to it, and
assemble a test cartridge; all run under qemu."""
from pathlib import Path
import os, resource, shutil, subprocess
here = Path(__file__).resolve().parent
root = here.parents[1]


def toolchain():
    cc = os.environ.get('ARM_TEST_CC') or shutil.which('arm-linux-gnueabihf-gcc')
    qemu = os.environ.get('ARM_TEST_QEMU') or shutil.which('qemu-arm') or shutil.which('qemu-arm-static')
    if not cc or not qemu:
        print('Set ARM_TEST_CC and ARM_TEST_QEMU.')
        raise SystemExit(77)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    return cc, qemu


def build(out, cc, driver, cart, flags=()):
    """Returns (driver executable, cartridge) built in the folder out."""
    prefix, suffix = cc.rsplit('gcc', 1)
    core = out / 'core'
    shutil.copytree(root / 'gba-core', core, ignore=shutil.ignore_patterns('*.o', '*.a', '*.so'))
    subprocess.run(['make', '-s', '-j2', '-C', core, 'platform=armv6-hardfloat', f'CC={cc}',
                    f'CXX={prefix}g++{suffix}',
                    'EXTRA_CFLAGS=-DSMALL_TRANSLATION_CACHE -DROM_BUFFER_SIZE=4 ' + ' '.join(flags)],
                   check=True, capture_output=True)
    subprocess.run([prefix + 'ld', '-r', '-o', out / 'core.o', *core.rglob('*.o')], check=True)
    subprocess.run([cc, '-O2', '-static', '-no-pie', *flags, '-I' + str(core / 'libretro/libretro-common/include'),
                    here / driver, out / 'core.o', '-lm', '-ldl', '-lrt', '-o', out / 'check'], check=True)
    return out / 'check', image(out, cc, cart, 'cart.gba', 0x08000000)


def image(out, cc, source, name, base):
    """Assembles source (in this folder) into the raw image out/name, linked at base."""
    prefix = cc.rsplit('gcc', 1)[0]
    stem = out / Path(name).stem
    subprocess.run([prefix + 'as', '-mcpu=arm7tdmi', here / source, '-o', f'{stem}.o'], check=True)
    subprocess.run([prefix + 'ld', f'-Ttext={base:#x}', '-e', '_start', f'{stem}.o', '-o', f'{stem}.elf'], check=True)
    subprocess.run([prefix + 'objcopy', '-O', 'binary', f'{stem}.elf', out / name], check=True)
    return out / name


def run(qemu, check, cart, jit, *args):
    result = subprocess.run([qemu, check, cart, jit, *args], capture_output=True, text=True, timeout=300)
    assert result.returncode == 0, (jit, result.returncode, result.stdout[-300:], result.stderr[-300:])
    return result.stdout
