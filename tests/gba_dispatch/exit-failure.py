"""A failed deferred-exit allocation leaves no half-built block published: after a full cache
reset at several points, the first exit-list allocation fails once; the run must equal the run
without the failure (picture and sound transcript), on the real ARM dynarec under qemu."""
from pathlib import Path
import os, resource, shutil, subprocess, tempfile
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
# Each qemu run takes a few seconds alone but many times that on a loaded gate host;
# the limit only has to catch a run that never ends.
RUN_LIMIT = 600
with tempfile.TemporaryDirectory() as directory:
    out = Path(directory)
    subprocess.run(['make', '-s', '-j2', '-C', out, '-f', core / 'Makefile', f'CORE_DIR={core}',
                    'platform=armv6-hardfloat', 'STATIC_LINKING=1', f'CC={cc}', f'CXX={prefix}g++{suffix}',
                    f'AR={prefix}ar', 'EXTRA_CFLAGS=-DBREADBOX_ARENA -DSMALL_TRANSLATION_CACHE '
                    '-DGPSP_INSTRUCTION_PROFILE -DBB_VERIFY_ICACHE -march=armv6k -mfpu=vfp',
                    'FRONTEND_SUPPORTS_RGB565=1', 'TARGET=gpsp.a'], check=True)
    gba = root / 'systems/gba'
    subprocess.run([cc, '-O2', '-marm', '-march=armv6k', '-mfpu=vfp', '-static', '-no-pie',
                    '-I' + str(core), '-I' + str(core / 'libretro/libretro-common/include'), '-I' + str(gba),
                    '-Dgpsp_gba_smc_unchanged=gba_smc_unchanged',
                    '-Dgpsp_gba_ram_cache_capacity=gba_ram_cache_capacity',
                    '-Dgpsp_gba_cpu_config=gba_cpu_config', '-Wl,--wrap=realloc,--wrap=malloc',
                    here / 'exit-failure.c', gba / 'gba_smc.c', out / 'gpsp.a', '-lm', '-o', out / 'check'],
                   check=True)
    subprocess.run([prefix + 'as', '-mcpu=arm7tdmi', '--defsym', 'GUEST_BLOCKS=2304',
                    here / 'cache-cart.S', '-o', out / 'cart.o'], check=True)
    subprocess.run([prefix + 'ld', '-Ttext=0x08000000', '-e', '_start', out / 'cart.o', '-o', out / 'cart.elf'],
                   check=True)
    subprocess.run([prefix + 'objcopy', '-O', 'binary', out / 'cart.elf', out / 'cart.gba'], check=True)
    subprocess.run([prefix + 'as', '-mcpu=arm7tdmi', here / 'exit-cart.S', '-o', out / 'ram.o'], check=True)
    subprocess.run([prefix + 'ld', '-Ttext=0x08000000', '-e', '_start', out / 'ram.o', '-o', out / 'ram.elf'],
                   check=True)
    subprocess.run([prefix + 'objcopy', '-O', 'binary', out / 'ram.elf', out / 'ram.gba'], check=True)
    regions = set()
    for cart, reset in (('cart', 2), ('cart', 5), ('cart', 9), ('ram', 2), ('ram', 6), ('ram', 11)):
        runs = []
        for mode in ('none', 'fail'):
            p = subprocess.run([qemu, out / 'check', out / f'{cart}.gba', mode, str(reset)],
                               capture_output=True, timeout=RUN_LIMIT)
            assert p.returncode == 0, (reset, mode, p.returncode, p.stderr[-400:])
            runs.append(p.stdout)
            if mode == 'fail':
                regions.add(p.stderr.decode().split('region ')[-1].strip())
        assert runs[0] == runs[1], f'{cart}: reset at frame {reset}: the run after the failed allocation differs'
    subprocess.run([prefix + 'as', '-mcpu=arm7tdmi', here / 'nest-cart.S', '-o', out / 'nest.o'], check=True)
    subprocess.run([prefix + 'ld', '-Ttext=0x08000000', '-e', '_start', out / 'nest.o', '-o', out / 'nest.elf'],
                   check=True)
    subprocess.run([prefix + 'objcopy', '-O', 'binary', out / 'nest.elf', out / 'nest.gba'], check=True)
    nested = []
    for mode in ('none', 'g256'):
        p = subprocess.run([qemu, out / 'check', out / 'nest.gba', mode, '99'], capture_output=True, timeout=RUN_LIMIT)
        assert p.returncode == 0, (mode, p.returncode, p.stderr[-400:])
        assert ('injected=1' in p.stderr.decode()) == (mode != 'none'), p.stderr[-200:]
        nested.append(p.stdout)
    assert nested[0] == nested[1], 'a block translated before a failed exit-list growth kept an unlinked branch'
    print('Exit-list growth failure while linking nested blocks: identical picture and sound')
    subprocess.run([prefix + 'as', '-mcpu=arm7tdmi', here / 'rom-flush-cart.S', '-o', out / 'rf.o'], check=True)
    subprocess.run([prefix + 'ld', '-Ttext=0x08000000', '-e', '_start', out / 'rf.o', '-o', out / 'rf.elf'],
                   check=True)
    subprocess.run([prefix + 'objcopy', '-O', 'binary', out / 'rf.elf', out / 'rf.gba'], check=True)
    p = subprocess.run([qemu, out / 'check', out / 'rf.gba', 'none', '99'], capture_output=True, timeout=RUN_LIMIT,
                       env=dict(os.environ, CHECK_LINKS='1'))
    assert p.returncode == 0, ('ROM cache overflow left a RAM branch to discarded code', p.returncode, p.stderr[-400:])
    print('ROM cache overflow: a RAM branch to a ROM-cache bridge stayed valid')
    p = subprocess.run([qemu, out / 'check', out / 'rf.gba', 'none', '99'], capture_output=True, timeout=RUN_LIMIT,
                       env=dict(os.environ, CHECK_LINKS='1', SLOT_ZERO='1'))
    assert p.returncode == 0, ('a flush left the IWRAM block at offset 0', p.returncode, p.stderr[-400:])
    print('ROM cache overflow: an IWRAM block alone at offset 0 was dropped with the RAM code')
    # Code-write burst edges on this (BreadBox) build of the core, as burst.py on the plain one.
    subprocess.run([cc, '-O2', '-marm', '-march=armv6k', '-mfpu=vfp', '-static', '-no-pie', '-DARENA',
                    '-I' + str(core / 'libretro/libretro-common/include'), '-I' + str(gba),
                    '-Dgpsp_gba_smc_unchanged=gba_smc_unchanged',
                    '-Dgpsp_gba_ram_cache_capacity=gba_ram_cache_capacity', '-Dgpsp_gba_cpu_config=gba_cpu_config',
                    here / 'burst-edge.c', gba / 'gba_smc.c', out / 'gpsp.a', '-lm', '-o', out / 'edge'], check=True)
    subprocess.run([prefix + 'as', '-mcpu=arm7tdmi', here / 'wild-cart.S', '-o', out / 'wild.o'], check=True)
    subprocess.run([prefix + 'ld', '-Ttext=0x08000000', '-e', '_start', out / 'wild.o', '-o', out / 'wild.elf'],
                   check=True)
    subprocess.run([prefix + 'objcopy', '-O', 'binary', out / 'wild.elf', out / 'wild.gba'], check=True)
    subprocess.run([prefix + 'as', '-mcpu=arm7tdmi', here / 'identical-cart.S', '-o', out / 'same.o'], check=True)
    subprocess.run([prefix + 'ld', '-Ttext=0x08000000', '-e', '_start', out / 'same.o', '-o', out / 'same.elf'],
                   check=True)
    subprocess.run([prefix + 'objcopy', '-O', 'binary', out / 'same.elf', out / 'same.gba'], check=True)
    for label, defs in (('fe', []), ('fe-arm', ['--defsym', 'ARM_ONLY=1']), ('fe-thumb', ['--defsym', 'THUMB_ONLY=1'])):
        subprocess.run([prefix + 'as', '-mcpu=arm7tdmi', *defs, here / 'frame-end-cart.S', '-o', out / f'{label}.o'],
                       check=True)
        subprocess.run([prefix + 'ld', '-Ttext=0x08000000', '-e', '_start', out / f'{label}.o', '-o',
                        out / f'{label}.elf'], check=True)
        subprocess.run([prefix + 'objcopy', '-O', 'binary', out / f'{label}.elf', out / f'{label}.gba'], check=True)
    for edge_cart, mode in (('nest', 'reset'), ('nest', 'load'), ('wild', 'wild'), ('wild', 'wild-storm'),
                            ('same', 'identical'), ('fe', 'frame-end'), ('fe-arm', 'frame-end-arm'),
                            ('fe-thumb', 'frame-end-thumb')):
        p = subprocess.run([qemu, out / 'edge', out / f'{edge_cart}.gba', mode], capture_output=True, text=True,
                           timeout=RUN_LIMIT)
        assert p.returncode == 0, (mode, p.returncode, p.stdout[-300:], p.stderr[-300:])
    print('Code-write bursts: a reset or state load forgets the storm; a branch out of the map during a '
          'burst stops where it does without one; stores of the same value are no code change; a change on '
          "a frame's last instruction counts in that frame (ARM and Thumb)")
    assert regions == {'3', '8'}, regions   # failures hit both a ROM and an IWRAM translation
    print('Exit-list allocation failure after a cache reset: identical picture and sound '
          '(ROM and IWRAM blocks)')

    subprocess.run([prefix + 'as', '-mcpu=arm7tdmi', here / 'range-cart.S', '-o', out / 'range.o'], check=True)
    subprocess.run([prefix + 'ld', '-Ttext=0x08000000', '-e', '_start', out / 'range.o',
                    '-o', out / 'range.elf'], check=True)
    subprocess.run([prefix + 'objcopy', '-O', 'binary', out / 'range.elf', out / 'range.gba'], check=True)
    for mode in ('byte', 'halfword', 'stm', 'push-lr'):
        runs = []
        for variant in (None, 'REFUSE_RANGE_TABLE', 'INTERPRETER'):
            env = dict(os.environ, RANGE_CHECK=mode)
            if variant:
                env[variant] = '1'
            p = subprocess.run([qemu, out / 'check', out / 'range.gba', 'none', '99'],
                               capture_output=True, timeout=RUN_LIMIT, env=env)
            assert p.returncode == 0, (mode, variant, p.stderr[-400:])
            runs.append(p.stdout)
        assert runs[0] == runs[1] == runs[2], f'{mode}: picture or PCM differs'
    print('An IWRAM patch through a mirror retires its old entry and preserves both incoming callers')
    print('Allocation failure uses a full cache reset with the same guest outputs')
