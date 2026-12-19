#!/usr/bin/env python3
"""A GBA save state continues exactly like straight play (rewind, postcards and Continue all restore states).

A synthetic cartridge (cart.c: timers, all sound channels, direct sound DMA, HBlank DMA, affine background, sprites,
blending, a battery it reads and writes) plays with a changing joypad. check.c runs it twice: straight to frame N+600
(saving at N), and in a fresh process that loads the game, loads the state and plays on. Work RAM, video memory,
palette, sprites, I/O registers, CPU registers, every picture and the whole sound stream must match, frame by frame,
as must the battery file at the end. The battery file is the card's: a state never carries it, and loading one never
touches it (the harness hands the fresh process the file the straight run had at that moment).
Also: a fresh process WITHOUT that battery must differ (the test can see the difference it guards against); a state
loaded over a newer battery leaves it alone. Interpreter on the host; the ARM recompiler under qemu when available.
"""
from pathlib import Path
import os, resource, shutil, subprocess, sys, tempfile

here = Path(__file__).resolve().parent
root = here.parents[1]
cc_arm = os.environ.get('ARM_TEST_CC') or shutil.which('arm-linux-gnueabihf-gcc')
qemu = os.environ.get('ARM_TEST_QEMU') or shutil.which('qemu-arm') or shutil.which('qemu-arm-static')
if not cc_arm:
    print('Set ARM_TEST_CC (an arm-linux-gnueabihf cross compiler).')
    raise SystemExit(77)
prefix, suffix = cc_arm.rsplit('gcc', 1)
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
RUN = 600                      # frames played after the state
SAVES = (37, 301, 677)         # where the states are made
jobs = str(max(2, (os.cpu_count() or 4) // 2))
# the frontend's lookup of the padding field (and the BIOS stamp's file) is under test: the unprefixed core, as in gba-state-bios
EXTRA = ['-I' + str(root / 'systems/gba'), '-I' + str(root / 'include/breadbox'), '-DGBA_CORE(n)=n']
BIOS_C = root / 'systems/gba/gba_state_bios.c'


def sh(args, **kw):
    r = subprocess.run([str(a) for a in args], capture_output=True, text=True, **kw)
    if r.returncode:
        raise SystemExit(f'{args[0]} failed:\n{r.stdout[-2000:]}{r.stderr[-3000:]}')
    return r


def build_carts(out):
    for name, defs in (('sram', []), ('eeprom', ['-DEEPROM'])):
        elf, rom = out / f'{name}.elf', out / f'{name}.gba'
        sh([cc_arm, '-marm', '-mcpu=arm7tdmi', '-mfloat-abi=soft', '-O2', '-ffreestanding', '-nostdlib', '-fno-builtin',
            '-fno-tree-loop-distribute-patterns', '-Wall', '-Wextra', *defs, '-T', here / 'link.ld',
            here / 'cart.c', '-o', elf])
        sh([prefix + 'objcopy', '-O', 'binary', elf, rom])
        if name == 'eeprom':   # the signature sits past the first megabyte: the core only guesses the backup type
            data = rom.read_bytes()
            rom.write_bytes(data + bytes(0x140000 - len(data)) + b'EEPROM_V124\0')


def build_host(out):
    core = out / 'core-host'
    shutil.copytree(root / 'gba-core', core, ignore=shutil.ignore_patterns('*.o', '*.a', '*.so'))
    obj = out / 'obj-host'
    obj.mkdir()
    sh(['make', '-s', f'-j{jobs}', '-C', obj, '-f', core / 'Makefile', f'CORE_DIR={core}', 'HAVE_DYNAREC=0',
        'STATIC_LINKING=1', 'TARGET=core.a'])
    sh(['cc', '-O1', '-g', '-std=gnu11', '-static', '-no-pie', '-I' + str(core / 'libretro/libretro-common/include'), *EXTRA,
        here / 'check.c', BIOS_C, obj / 'core.a', '-Wl,--wrap=time', '-lstdc++', '-lm', '-o', out / 'check-host'])
    return [out / 'check-host']


def build_arm(out):
    core = out / 'core-arm'
    shutil.copytree(root / 'gba-core', core, ignore=shutil.ignore_patterns('*.o', '*.a', '*.so'))
    sh(['make', '-s', f'-j{jobs}', '-C', core, 'platform=armv6-hardfloat', f'CC={cc_arm}', f'CXX={prefix}g++{suffix}',
        'EXTRA_CFLAGS=-DSMALL_TRANSLATION_CACHE -DROM_BUFFER_SIZE=4'])
    sh([prefix + 'ld', '-r', '-o', out / 'core-arm.o', *core.rglob('*.o')])
    sh([cc_arm, '-O1', '-std=gnu11', '-static', '-no-pie', '-I' + str(core / 'libretro/libretro-common/include'), *EXTRA,
        here / 'check.c', BIOS_C, out / 'core-arm.o', '-Wl,--wrap=time', '-lstdc++', '-lm', '-o', out / 'check-arm'])
    return [qemu, out / 'check-arm']


def run(check, rom, save_at, total, work, mode, battery=None, drc=False, state='state.bin', old_state=False, future=False):
    env = dict(os.environ)
    env.pop('BATTERY', None)
    env.pop('DRC', None)
    if old_state:
        env['OLD_STATE'] = '1'
    if future:
        env['FUTURE'] = '1'
    if battery:
        env['BATTERY'] = str(battery)
    if drc:
        env['DRC'] = '1'
    r = subprocess.run([*map(str, check), rom, '-', '-', '-', str(save_at), str(total), work / 'r', mode, work / state],
                       cwd=work, env=env, capture_output=True, text=True, timeout=1800)
    assert r.returncode == 0, (mode, r.returncode, r.stdout[-300:], r.stderr[-600:])


def frames(path):
    return [l.split() for l in Path(path).read_text().splitlines() if l[:1].isdigit()]


def pcm(path):
    return Path(path).read_bytes()


def compare(work, save_at, total):
    """The first difference between straight play (A) and the fresh process (B), or None."""
    a, b = frames(work / 'r.A.txt'), frames(work / 'r.B.txt')
    a = [row for row in a if int(row[0]) >= save_at]
    if len(a) != len(b) or len(b) != total - save_at + 1:
        return f'{len(a)} vs {len(b)} frames'
    for ra, rb in zip(a, b):
        for x, y in zip(ra[2:], rb[2:]):   # skip the frame number and the running sample count
            key = x.split('=')[0]
            if key == 'snd':   # the sound is compared as one stream below
                continue
            if x != y and not (ra[0] == str(save_at) and key == 'pic'):   # no picture yet at the state
                return f'frame {ra[0]}: A {x} B {y}'
    # The sound is one stream: the frontend's fractional readout phase restarts at 0 (as it always did), which moves
    # where a frame's batch ends by at most a sample, never what is heard.
    sa = [int(r[1].split('=')[1]) for r in a]
    sb = [int(r[1].split('=')[1]) for r in b]
    tail = pcm(work / 'r.A.pcm')[sa[0] * 4:]
    got = pcm(work / 'r.B.pcm')[sb[0] * 4:]
    n = min(len(tail), len(got))
    if abs(len(tail) - len(got)) > 8 or tail[:n] != got[:n]:
        at = next((i for i in range(n) if tail[i] != got[i]), n) // 4
        return f'sound stream differs from sample {at} of {len(tail) // 4} (frame {at // 547 + save_at})'
    if (work / 'r.A.sav').read_bytes() != (work / 'r.B.sav').read_bytes():
        return 'battery file differs at the end'
    if 'battery-untouched-by-load=1' not in (work / 'r.B.txt').read_text():
        return 'loading the state changed the battery'
    return None


def scenario(check, rom, name, save_at, drc, tmp):
    work = Path(tempfile.mkdtemp(dir=tmp))
    total = save_at + RUN
    run(check, rom, save_at, total, work, 'A', drc=drc)
    run(check, rom, save_at, total, work, 'B', battery=work / 'state.bin.sav', drc=drc)
    why = compare(work, save_at, total)
    assert not why, f'{name} state at frame {save_at}: {why}'
    return work


def main():
    with tempfile.TemporaryDirectory(prefix='bb-gba-state-exact-') as d:
        out = Path(d)
        build_carts(out)
        engines = [('interpreter', build_host(out), False)]
        if qemu:
            engines.append(('recompiler under qemu', build_arm(out), True))
        for label, check, drc in engines:
            for cart in ('sram', 'eeprom'):
                rom = out / f'{cart}.gba'
                for save_at in (SAVES if not drc else SAVES[1:2]):
                    scenario(check, rom, f'{label}, {cart} cartridge', save_at, drc, out)
            rom = out / 'sram.gba'
            # the guarded difference: a fresh process with a blank battery is a different game, and the test sees it
            work = Path(tempfile.mkdtemp(dir=out))
            run(check, rom, 301, 301 + RUN, work, 'A', drc=drc)
            blank = work / 'blank.sav'
            blank.write_bytes(b'\xff' * 0x20000)
            run(check, rom, 301, 301 + RUN, work, 'B', battery=blank, drc=drc)
            assert compare(work, 301, 301 + RUN), f'{label}: a blank battery went unnoticed'
            # a damaged or cut state never makes the state extension read or write out of bounds (guard page) or loop
            work = Path(tempfile.mkdtemp(dir=out))
            fuzz = subprocess.run([*map(str, check), rom, '-', '-', '-', '40', '41', work / 'r', 'A', work / 'state.bin'], cwd=work,
                                  env=dict(os.environ, FUZZ='1'), capture_output=True, text=True, timeout=600)
            assert fuzz.returncode == 0 and 'fuzz:' in fuzz.stdout and 'remembered state:' in fuzz.stdout, f'{label}: state fuzzing failed ({fuzz.returncode}) {fuzz.stdout[-200:]} {fuzz.stderr[-200:]}'
            # an older state (without the keys added for exactness) still loads and continues like straight play,
            # except for the sound that was in flight; a state from a newer version is refused and the game goes on
            work = Path(tempfile.mkdtemp(dir=out))
            run(check, rom, 301, 301 + RUN, work, 'A', drc=drc)
            run(check, rom, 301, 301 + RUN, work, 'B', battery=work / 'state.bin.sav', drc=drc, old_state=True)
            a = [r for r in frames(work / 'r.A.txt') if int(r[0]) >= 301]
            b = frames(work / 'r.B.txt')
            assert len(a) == len(b) and all([x for x in ra[2:] if not x.startswith('snd') and not (i == 0 and x.startswith('pic'))] ==
                                            [y for y in rb[2:] if not y.startswith('snd') and not (i == 0 and y.startswith('pic'))]
                                            for i, (ra, rb) in enumerate(zip(a, b))), \
                f'{label}: an older state no longer continues like straight play'
            plain = Path(tempfile.mkdtemp(dir=out))
            run(check, rom, 301, 301 + RUN, plain, 'A', drc=drc)
            refused = Path(tempfile.mkdtemp(dir=out))
            run(check, rom, 301, 301 + RUN, refused, 'A', drc=drc, future=True)
            assert (plain / 'r.A.txt').read_text() == (refused / 'r.A.txt').read_text() and \
                pcm(plain / 'r.A.pcm') == pcm(refused / 'r.A.pcm'), f'{label}: refusing a future state disturbed the game'
            # a state loaded over a NEWER battery (the card moved on after the postcard): the load leaves it alone
            work = Path(tempfile.mkdtemp(dir=out))
            run(check, rom, 100, 100 + 400, work, 'A', drc=drc)
            newer = work / 'r.A.sav'
            run(check, rom, 100, 100 + 400, work, 'B', battery=newer, drc=drc, state='state.bin')
            assert 'battery-untouched-by-load=1' in (work / 'r.B.txt').read_text(), f'{label}: a state load touched the battery'
            print(f'{label}: states at frames {list(SAVES if not drc else SAVES[1:2])} x {RUN} frames identical to straight play '
                  f'(RAM, video, registers, pictures, sound, battery); blank battery detected; older states still load; a future state is refused; newer battery untouched PASS')


if __name__ == '__main__':
    main()
