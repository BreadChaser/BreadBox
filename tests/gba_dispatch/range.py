"""RAM range invalidation on the real ARM dynarec under qemu: self-modifying code cases against
mGBA's results, and range retirements near RAM cache capacity."""
from pathlib import Path
import os, resource, shutil, subprocess, sys, tempfile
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
growth_trial = '--ram-growth' in sys.argv
growth_define = '-DBB_GBA_TRIAL_RAM_GROW=1' if growth_trial else ''

# Current mGBA (official BIOS) on range-cases-cart.gba. Cases 0..9 are the 23 VRAM words.
MGBA_CASES = [1419, 22, 19, 29, 5, 22, 33, 96, 42, 41, 42, 43, 56, 58, 62, 63, 71, 73, 21073, 83, 100, 110, 91]
MGBA_STATE = [100, 101, 100]
MGBA_CHEAT = [110, 119]
# range-push-cart.gba: PUSH {lr}, PUSH {r4, lr}, a block pushing over itself, a DMA started by the
# LR word, a linked chain, then a master-hook cheat (before and after).
MGBA_PUSH = [17, 27, 37, 47, 53, 60, 69]
# range-halfword-cart.gba: halfword/byte patches where ARM and Thumb blocks share a word (3), blocks
# translated inside a retained marker span and drained (3), an EWRAM chain, the IWRAM wrap (4).
MGBA_HALFWORD = [7, 248, 20, 29, 39, 42, 45, 55, 59, 66]
MGBA_DMA = [21, 32, 43, 54, 65, 111, 77, 82, 90, 94, 105, 121, 132]
NAMES = ['byte stores at block edges', 'byte stores at block edges', 'unaligned halfword', 'unaligned word',
         'word across two Thumb blocks', 'word across two Thumb blocks', 'word across two Thumb blocks',
         'EWRAM mirrors and a linked caller', 'EWRAM mirrors and a linked caller', 'block writes itself (STR)',
         'block writes itself (STM)', 'block writes itself (PUSH)', 'end of IWRAM', 'IWRAM wrap',
         'immediate DMA', 'immediate DMA', 'HBlank DMA', 'VBlank DMA', 'BIOS CpuSet and CpuFastSet',
         'BIOS LZ77 decompression', 'state load', 'cheat', 'DMA started by an earlier STM word']


def cart(out, source, name):
    subprocess.run([prefix + 'as', '-mcpu=arm7tdmi', source, '-o', out / f'{name}.o'], check=True)
    subprocess.run([prefix + 'ld', '-Ttext=0x08000000', '-e', '_start', out / f'{name}.o', '-o',
                    out / f'{name}.elf'], check=True)
    subprocess.run([prefix + 'objcopy', '-O', 'binary', out / f'{name}.elf', out / f'{name}.gba'], check=True)
    return out / f'{name}.gba'


def driver(out, source, name):
    gba = root / 'systems/gba'
    subprocess.run([cc, '-O2', '-marm', '-march=armv6k', '-mfpu=vfp', '-static', '-no-pie',
                    '-I' + str(core), '-I' + str(core / 'libretro/libretro-common/include'), '-I' + str(gba),
                    '-Dgpsp_gba_smc_unchanged=gba_smc_unchanged',
                    '-Dgpsp_gba_ram_cache_capacity=gba_ram_cache_capacity',
                    '-Dgpsp_gba_cpu_config=gba_cpu_config', *growth_define.split(),
                    source, gba / 'gba_smc.c', out / 'gpsp.a', '-lm', '-o', out / name], check=True)
    return out / name


with tempfile.TemporaryDirectory() as directory:
    out = Path(directory)
    subprocess.run(['make', '-s', '-j2', '-C', out, '-f', core / 'Makefile', f'CORE_DIR={core}',
                    'platform=armv6-hardfloat', 'STATIC_LINKING=1', f'CC={cc}', f'CXX={prefix}g++{suffix}',
                    f'AR={prefix}ar', 'EXTRA_CFLAGS=-DBREADBOX_ARENA -DSMALL_TRANSLATION_CACHE '
                    '-DGPSP_INSTRUCTION_PROFILE -DBB_VERIFY_ICACHE -march=armv6k -mfpu=vfp',
                    f'EXTRA_DEFS={growth_define}',
                    'FRONTEND_SUPPORTS_RGB565=1', 'TARGET=gpsp.a'], check=True)
    rom_cache = driver(out, here / 'rom-cache.c', 'rom-cache')
    cartridge = cart(out, here / 'range-cart.S', 'rom-cache-seed')
    fixtures = []
    for name, size in (('eight', 8 << 20), ('mini', 1 << 20), ('partial', (4 << 20) + 1)):
        fixture = out / f'{name}.gba'
        with fixture.open('wb') as file:
            file.write(cartridge.read_bytes())
            file.truncate(size)
        fixtures.append(fixture)
    subprocess.run([qemu, rom_cache, *fixtures], check=True, timeout=30)
    if '--rom-cache-only' in sys.argv:
        sys.exit(0)

    capacity = driver(out, here / 'range-capacity.c', 'capacity')
    capacity_cart = cart(out, here / 'range-cart.S', 'range')
    for options in (('allow',), ('deny',)) if growth_trial else ((),):
        p = subprocess.run([qemu, capacity, capacity_cart, *options], capture_output=True, text=True, timeout=300)
        assert p.returncode == 0, ('range retirement near capacity', p.returncode, p.stderr[-400:])
        print(p.stdout.strip())
    cases = cart(out, here / 'range-cases-cart.S', 'cases')
    run_cases = driver(out, here / 'range-cases.c', 'cases')
    for engine in ('dynarec', 'interpreter'):
        p = subprocess.run([qemu, run_cases, cases, engine], capture_output=True, text=True, timeout=300)
        assert p.returncode == 0, (engine, p.returncode, p.stderr[-400:])
        lines = dict(line.split(' ', 1) for line in p.stdout.splitlines())
        got = [int(v) for v in lines['cases'].split()]
        state = [int(v) for v in lines['state'].split()]
        cheat = [int(v) for v in lines['cheat'].split()]
        wrong = [f'{NAMES[i]} (word {i}): {g}, mGBA {w}' for i, (g, w) in enumerate(zip(got, MGBA_CASES)) if g != w]
        if state != MGBA_STATE:
            wrong.append(f'state load: {state}, mGBA {MGBA_STATE}')
        if cheat != MGBA_CHEAT:
            wrong.append(f'cheat writing code: {cheat}, mGBA {MGBA_CHEAT}')
        assert not wrong, f'{engine}: ' + '; '.join(wrong)
    print('Self-modifying code: all 12 cases match mGBA on the dynarec and the interpreter')


    push = cart(out, here / 'range-push-cart.S', 'push')
    nm = subprocess.run([prefix + 'nm', out / 'push.elf'], capture_output=True, text=True, check=True).stdout
    hook = next(line.split()[0] for line in nm.splitlines() if line.endswith(' main_loop_hook'))
    for engine in ('dynarec', 'interpreter'):
        p = subprocess.run([qemu, run_cases, push, engine, hook], capture_output=True, text=True, timeout=300)
        assert p.returncode == 0, (engine, p.returncode, p.stderr[-400:])
        got = [int(v) for v in p.stdout.split('push', 1)[1].split()]
        assert got == MGBA_PUSH, f'{engine}: PUSH with LR over code {got}, mGBA {MGBA_PUSH}'
    print('Thumb PUSH with LR over translated code, a DMA from the LR word and a master-hook cheat match mGBA')

    halfword = cart(out, here / 'range-halfword-cart.S', 'halfword')
    for engine in ('dynarec', 'interpreter'):
        p = subprocess.run([qemu, run_cases, halfword, engine, 'halfword'], capture_output=True, text=True, timeout=300)
        assert p.returncode == 0, (engine, p.returncode, p.stderr[-400:])
        got = [int(v) for v in p.stdout.split('halfword', 1)[1].split()]
        assert got == MGBA_HALFWORD, f'{engine}: halfword and retained-span cases {got}, mGBA {MGBA_HALFWORD}'
    print('Halfword patches of shared ARM/Thumb words and retained-span drains match mGBA')

    dma = cart(out, here / 'range-dma-cart.S', 'dma')
    for engine in ('dynarec', 'interpreter'):
        p = subprocess.run([qemu, run_cases, dma, engine, 'dma'], capture_output=True, text=True, timeout=300)
        assert p.returncode == 0, (engine, p.returncode, p.stderr[-400:])
        line = p.stdout.split('dma ', 1)[1].strip()
        vals_str, flushes_str = line.split(' flushes ')
        got = [int(v) for v in vals_str.split()]
        f_mid, f_wrap = [int(v) for v in flushes_str.split()]
        assert got == MGBA_DMA, f'{engine}: DMA range cases {got}, expected {MGBA_DMA}'
        if engine == 'dynarec':
            assert f_mid == 0, f'dynarec: non-wrapping DMA triggered {f_mid} full RAM flush(es)'
            assert f_wrap >= 2, f'dynarec: wrap + two-bank DMA missed full RAM flush fallback ({f_wrap})'
    print('DMA range invalidation (inc/dec/fixed/EWRAM/self-overwrite/edges/wrap/two-bank) matches interpreter with 0 single-bank flushes')

    # Pad dma cart to 64 KiB so the ROM page-crossing bulk DMA case reads across 0x08007f00..0x08008100.
    bulk_rom = out / 'bulk.gba'
    raw = dma.read_bytes()
    pad = bytes((i * 131 + 17) & 0xff for i in range(65536 - len(raw)))
    bulk_rom.write_bytes(raw + pad)
    p = subprocess.run([qemu, run_cases, bulk_rom, 'dynarec', 'bulk'], capture_output=True, text=True, timeout=300)
    assert p.returncode == 0, ('bulk DMA differential check', p.returncode, p.stdout[-300:], p.stderr[-400:])
    assert p.stdout.strip() == 'bulk 30', p.stdout
    print('Bulk DMA fast path (30 fast/fallback cases incl. code edges, split ROM pages, VRAM mirror, journal, bus val) matches stock dma_transfer')
