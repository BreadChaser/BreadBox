"""Compare actual ARM gpSP output at both production RAM cache sizes."""
from pathlib import Path
import filecmp
import os
import resource
import shutil
import signal
import subprocess
import tempfile

here = Path(__file__).resolve().parent
root = here.parents[1]
core = root / 'gba-core'
cc = os.environ.get('ARM_TEST_CC') or shutil.which('arm-linux-gnueabihf-gcc')
qemu = os.environ.get('ARM_TEST_QEMU') or shutil.which('qemu-arm') or shutil.which('qemu-arm-static')
if not cc or not qemu:
    print('Set ARM_TEST_CC and ARM_TEST_QEMU.')
    raise SystemExit(77)
prefix, suffix = cc.rsplit('gcc', 1)
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))

with tempfile.TemporaryDirectory() as directory:
    out = Path(directory)
    subprocess.run([
        'make', '-s', '-j1', '-C', out, '-f', core / 'Makefile',
        f'CORE_DIR={core}', 'platform=armv6-hardfloat', 'STATIC_LINKING=1',
        f'CC={cc}', f'CXX={prefix}g++{suffix}', f'AR={prefix}ar',
        'EXTRA_CFLAGS=-DBREADBOX_ARENA -DSMALL_TRANSLATION_CACHE -DGPSP_INSTRUCTION_PROFILE -DBB_VERIFY_NATIVE_REUSE '
        '-march=armv6k -mfpu=vfp',
        'FRONTEND_SUPPORTS_RGB565=1', 'TARGET=gpsp.a',
    ], check=True)
    gba = root / 'systems/gba'
    subprocess.run([
        cc, '-O2', '-Wall', '-Wextra', '-Werror', '-marm', '-march=armv6k',
        '-mfpu=vfp', '-static', '-no-pie', '-I' + str(core),
        '-I' + str(core / 'libretro/libretro-common/include'), '-I' + str(gba),
        '-Dgpsp_gba_smc_unchanged=gba_smc_unchanged',
        '-Dgpsp_gba_ram_cache_capacity=gba_ram_cache_capacity',
        '-Dgpsp_gba_cpu_config=gba_cpu_config',
        here / 'cache-replay.c', gba / 'gba_smc.c', out / 'gpsp.a',
        '-lm', '-o', out / 'replay',
    ], check=True)
    for blocks, large_overflow in ((2304, False), (7680, True)):
        subprocess.run([prefix + 'as', '-mcpu=arm7tdmi', '--defsym', f'GUEST_BLOCKS={blocks}',
                        here / 'cache-cart.S', '-o', out / 'cart.o'], check=True)
        subprocess.run([prefix + 'ld', '-Ttext=0x08000000', '-e', '_start',
                        out / 'cart.o', '-o', out / 'cart.elf'], check=True)
        subprocess.run([prefix + 'objcopy', '-O', 'binary', out / 'cart.elf',
                        out / 'cache.gba'], check=True)
        results = []
        for identity in ('0', '386f7a56'):
            result = subprocess.check_output(
                [qemu, out / 'replay', out / 'cache.gba', identity, out / identity],
                cwd=out, text=True, timeout=60,
            )
            results.append(tuple(map(int, result.strip().splitlines()[-1].split())))
        (before_size, before_flushes), (after_size, after_flushes) = results
        assert before_size == 384 * 1024 and after_size == 1024 * 1024, results
        assert before_flushes > after_flushes + 1, results
        assert after_flushes > 1 if large_overflow else after_flushes == 0, results
        assert filecmp.cmp(out / '0', out / '386f7a56', shallow=False)
        print(f'{blocks} RAM blocks: exact RGB565, PCM and states, '
              f'{before_flushes} -> {after_flushes} RAM flushes')

    subprocess.run([prefix + 'as', '-mcpu=arm7tdmi', here / 'reuse-cart.S',
                    '-o', out / 'reuse.o'], check=True)
    subprocess.run([prefix + 'ld', '-Ttext=0x08000000', '-e', '_start',
                    out / 'reuse.o', '-o', out / 'reuse.elf'], check=True)
    subprocess.run([prefix + 'objcopy', '-O', 'binary', out / 'reuse.elf',
                    out / 'reuse.gba'], check=True)
    subprocess.run([qemu, out / 'replay', out / 'reuse.gba', '0',
                    out / 'reuse-transcript', 'reuse'], cwd=out, check=True, timeout=120)
    subprocess.run([qemu, out / 'replay', out / 'reuse.gba', '0',
                    out / 'capacity-transcript', 'capacity'], cwd=out, check=True, timeout=120)
    for mode in ('fragmented', 'no-room'):
        subprocess.run([qemu, out / 'replay', out / 'reuse.gba', '0',
                        out / f'{mode}-transcript', mode], cwd=out, check=True, timeout=120)
        assert filecmp.cmp(out / 'reuse-transcript', out / f'{mode}-transcript', shallow=False), mode
    mismatch = subprocess.run([qemu, out / 'replay', out / 'reuse.gba', '0',
                               out / 'mismatch-transcript', 'mismatch'], cwd=out, timeout=120,
                              stderr=subprocess.PIPE, text=True)
    assert mismatch.returncode == -signal.SIGABRT, mismatch.stderr
    assert 'first native word delta at 0:' in mismatch.stderr, mismatch.stderr
    print('Native reuse verifier aborted on one changed retained byte')
