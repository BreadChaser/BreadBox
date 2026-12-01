"""A routine that rewrites its own loop body (like the hacks' sound mixer) on the real ARM dynarec
under qemu: the same SRAM checksum as the interpreter, and one RAM code flush per burst of
writes instead of one per write. Edges (burst-edge.c): a reset or a state load forgets the storm
of code writes before it, and a branch out of the memory map during a burst stops at the same
PC as without one."""
from pathlib import Path
import os, re, resource, shutil, subprocess, tempfile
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
                    f'CXX={prefix}g++{suffix}', 'EXTRA_CFLAGS=-DSMALL_TRANSLATION_CACHE -DROM_BUFFER_SIZE=4 '
                    '-DGPSP_INSTRUCTION_PROFILE'], check=True, capture_output=True)
    subprocess.run([prefix + 'ld', '-r', '-o', out / 'core.o', *core.rglob('*.o')], check=True)
    subprocess.run([cc, '-O2', '-static', '-no-pie', '-I' + str(core / 'libretro/libretro-common/include'),
                    root / 'tests/gba_arm_exact/runner.c', out / 'core.o', '-lm', '-ldl', '-lrt',
                    '-o', out / 'runner'], check=True)
    subprocess.run([prefix + 'as', '-mcpu=arm7tdmi', here / 'burst-cart.S', '-o', out / 'cart.o'], check=True)
    subprocess.run([prefix + 'ld', '-Ttext=0x08000000', '-e', '_start', out / 'cart.o', '-o', out / 'cart.elf'],
                   check=True)
    subprocess.run([prefix + 'objcopy', '-O', 'binary', out / 'cart.elf', out / 'cart.gba'], check=True)
    def cart(name, label=None, *defs):
        label = label or name
        subprocess.run([prefix + 'as', '-mcpu=arm7tdmi', *defs, here / f'{name}.S', '-o', out / f'{label}.o'],
                       check=True)
        subprocess.run([prefix + 'ld', '-Ttext=0x08000000', '-e', '_start', out / f'{label}.o', '-o',
                        out / f'{label}.elf'], check=True)
        subprocess.run([prefix + 'objcopy', '-O', 'binary', out / f'{label}.elf', out / f'{label}.gba'], check=True)
        return out / f'{label}.gba'
    subprocess.run([cc, '-O2', '-static', '-no-pie', '-I' + str(core / 'libretro/libretro-common/include'),
                    here / 'burst-edge.c', out / 'core.o', '-lm', '-ldl', '-lrt', '-o', out / 'edge'], check=True)
    for edge_cart, mode in ((out / 'cart.gba', 'reset'), (out / 'cart.gba', 'load'),
                            (cart('wild-cart'), 'wild'), (out / 'wild-cart.gba', 'wild-storm'),
                            (cart('identical-cart'), 'identical'), (cart('frame-end-cart'), 'frame-end'),
                            (cart('frame-end-cart', 'fe-arm', '--defsym', 'ARM_ONLY=1'), 'frame-end-arm'),
                            (cart('frame-end-cart', 'fe-thumb', '--defsym', 'THUMB_ONLY=1'), 'frame-end-thumb')):
        edge = subprocess.run([qemu, out / 'edge', edge_cart, mode], capture_output=True, text=True, timeout=120)
        assert edge.returncode == 0, (mode, edge.returncode, edge.stdout[-300:], edge.stderr[-300:])
        print(edge.stdout.strip())
    rows = {}
    for jit in ('1', '0'):
        log = subprocess.run([qemu, out / 'runner', jit, out / 'cart.gba', '30', '0', '-', '/dev/null'],
                             env=dict(os.environ, SAVE_OUT=str(out / f'save{jit}')),
                             capture_output=True, text=True, timeout=300)
        assert log.returncode == 0, (jit, log.returncode, log.stdout[-300:], log.stderr[-300:])
        log = log.stdout
        profile = list(map(int, re.search(r'^PROFILE (.*)$', log, re.M)[1].split()))
        rows[jit] = ((out / f'save{jit}').read_bytes()[:5], profile[17])
    (checksum, flushes), (reference, _) = rows['1'], rows['0']
    assert reference[4] == 0x5a and checksum == reference, (checksum.hex(), reference.hex())
    # 1200 calls, each rewriting its variant word and 4 slots: one flush per call (a flush per
    # write would be at least 5 per call).
    assert 0 < flushes <= 1250, flushes
    print(f'Self-rewriting loop: checksum equals the interpreter, {flushes} RAM code flushes for 1200 calls')
