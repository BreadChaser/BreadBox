"""Exercise native reuse on a protected page and in the ARM replay."""
import os
from pathlib import Path
import re
import runpy
import shutil
from struct import unpack_from
import subprocess
import sys
import tempfile

runpy.run_path(str(Path(__file__).with_name('native-copy.py')))


def irq_replay():
    root = Path(__file__).resolve().parents[2]
    cc = os.getenv('ARM_TEST_CC') or shutil.which('arm-linux-gnueabihf-gcc')
    qemu = os.getenv('ARM_TEST_QEMU') or shutil.which('qemu-arm') or shutil.which('qemu-arm-static')
    if not cc or not qemu:
        raise SystemExit('Set ARM_TEST_CC and ARM_TEST_QEMU')
    prefix, suffix = cc.rsplit('gcc', 1)
    with tempfile.TemporaryDirectory() as work:
        here = Path(work)
        tests = Path(__file__).resolve().parent
        plugin = here/'icache-shadow.so'
        pkg_config = shutil.which('pkg-config')
        glib_flags = subprocess.run([pkg_config, '--cflags', 'glib-2.0'], capture_output=True,
                                    text=True).stdout.split() if pkg_config else []
        subprocess.run(['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-fPIC', '-shared',
                        *glib_flags, tests/'icache-plugin.c', '-o', plugin], check=True)
        def make_cart(name, defines):
            cart = here/(name+'.gba')
            obj, elf = cart.with_suffix('.o'), cart.with_suffix('.elf')
            subprocess.run([prefix+'as', '-mcpu=arm7tdmi', *defines, tests/'stable-jit-cart.S', '-o', obj], check=True)
            subprocess.run([prefix+'ld', '-Ttext=0x08000000', '-e', '_start', obj, '-o', elf], check=True)
            subprocess.run([prefix+'objcopy', '-O', 'binary', elf, cart], check=True)
            cart.write_bytes(cart.read_bytes().ljust(4096, b'\0'))
            return cart

        cart = make_cart('irq', [])
        multi_cart = make_cart('irq-multi', ['--defsym', 'MULTI_IRQ=1']) if '--retain' in sys.argv else None
        runner_source = root/'tests/gba_arm_exact/runner.c'
        driver = here/'runner.c'
        loan = r'''
#include <stddef.h>
extern void *map_jit_block(unsigned bytes);
bool bb_gba_jit(void **rom, void **ram, size_t rom_bytes, size_t ram_bytes)
{
#if BB_VERIFY_RETAIN_GROWTH
  ram_bytes = 1024 * 1024;
#endif
  *rom = map_jit_block(rom_bytes + ram_bytes);
  *ram = *rom ? (unsigned char *)*rom + rom_bytes : NULL;
  return *rom != NULL;
}
bool bb_gba_jit_can_grow(void) { return true; }
'''
        # The cache plugin copies its executable image on every publication.
        # A slow host frame must not invoke the emulator's uninstrumented 2 s guard.
        # The subprocess timeouts still bound a replay that stalls.
        driver.write_text(runner_source.read_text().replace('now()-frame_start>2.0', 'now()-frame_start>10.0')
            .replace('#include <libretro.h>', '#include <libretro.h>\n' + loan)
            .replace('jit=atoi(argv[1]);',
            'extern void gba_cpu_config(unsigned); gba_cpu_config(23); jit=atoi(argv[1]);')
            .replace('for(frame=0;frame<frames;frame++) {frame_start=now();', '''
 for(frame=0;frame<frames;frame++) {frame_start=now();
#ifdef BB_VERIFY_RETAIN_GROWTH
    if (frame == 100 && getenv("BB_IRQ_RELOAD")) {
      extern void gba_verify_retain_growth(void);
      gba_verify_retain_growth();
    }
#endif
    if (frame == 120 && getenv("BB_IRQ_RELOAD")) {
      size_t n = retro_serialize_size();
      void *saved = malloc(n);
      if (!saved || !retro_serialize(saved, n) || !retro_unserialize(saved, n)) return 13;
      free(saved);
    }''').replace(
            ' unsigned long long profile[20];', '''
#ifdef BB_GBA_TRIAL_STABLE_DIAGNOSTIC
 extern unsigned stable_ram_batches;
 printf("STABLE %u\\n", stable_ram_batches);
#endif
#ifdef BB_GBA_TRIAL_RETAIN_DIAGNOSTIC
 extern unsigned gba_retain_hits, gba_retain_refused_swi;
 printf("RETAIN %u %u\\n", gba_retain_hits, gba_retain_refused_swi);
#endif
 unsigned long long profile[20];'''))
        checks = []
        multi_checks = []
        modes = ('base', 'stable', 'retain') if '--retain' in sys.argv else ('base', 'stable')
        for name in modes:
            flags = '' if name == 'base' else '-DBB_GBA_TRIAL_STABLE_JIT=1 -DBB_GBA_TRIAL_STABLE_DIAGNOSTIC=1'
            if multi_cart:
                flags += ' -DBB_GBA_TRIAL_RAM_GROW=1 -DBB_VERIFY_RETAIN_GROWTH=1'
            if name == 'retain':
                flags += ' -DBB_GBA_TRIAL_RETAIN=1 -DBB_GBA_TRIAL_RETAIN_DIAGNOSTIC=1'
            build = here/name
            build.mkdir()
            gba = root/'gba-core'
            verify_growth = '-DBB_VERIFY_RETAIN_GROWTH=1 ' if multi_cart else ''
            subprocess.run(['make', '-s', '-j2', '-C', build, '-f', gba/'Makefile', f'CORE_DIR={gba}',
                            'platform=armv6-hardfloat', 'STATIC_LINKING=1', f'CC={cc}',
                            f'CXX={prefix}g++{suffix}', f'AR={prefix}ar', f'EXTRA_DEFS={flags}',
                            'EXTRA_CFLAGS=-DBREADBOX_ARENA -DSMALL_TRANSLATION_CACHE -DBB_VERIFY_ICACHE '
                            '-DBB_VERIFY_ICACHE_SHADOW ' + verify_growth +
                            '-march=armv6k -mfpu=vfp', 'FRONTEND_SUPPORTS_RGB565=1', 'TARGET=core.a'], check=True)
            executable = build/'replay'
            subprocess.run([cc, '-O2', '-static', '-marm', '-march=armv6k', '-mfpu=vfp', *flags.split(),
                            '-I'+str(gba/'libretro/libretro-common/include'), driver, tests/'icache-shadow.c',
                            build/'core.a', '-lm', '-o', executable], check=True)
            battery, state = build/'irq.sav', build/'irq.state'
            shadow = build/'icache-shadow.bin'
            with shadow.open('wb') as stream:
                stream.truncate(16 + (11 << 20))
            proc = subprocess.run([qemu, '-plugin', f'{plugin},shadow={shadow}', executable,
                                   '1', cart, '160', '0', '-', '/dev/null', '-', '-', state],
                  env=dict(os.environ, AUDIT='1', REQUIRE_JIT='1', SAVE_OUT=str(battery), BB_ICACHE_SHADOW=str(shadow)),
                  cwd=build, text=True, capture_output=True, timeout=150)
            assert proc.returncode == 0, proc.stderr
            fetches = re.search(r'I-cache shadow checked (\d+) ROM and (\d+) RAM instructions', proc.stderr)
            assert fetches and all(int(total) > 0 for total in fetches.groups()), proc.stderr
            print(fetches[0] + f' ({name})')
            log = proc.stdout
            saved = battery.read_bytes()
            # Same synchronized visible-line sequence as mGBA.
            assert unpack_from('<4IB', saved) == (16000, 16000, 0, 3153221824, 0x5a), log
            checks.append((saved, state.read_bytes(), next(line for line in log.splitlines() if line.startswith('frames='))))
            if name == 'stable':
                reused = int(next(line.split()[1] for line in log.splitlines() if line.startswith('STABLE ')))
                assert reused > 0, log
                shadow.unlink()
                with shadow.open('wb') as stream:
                    stream.truncate(16 + (11 << 20))
                negative = subprocess.run([qemu, '-plugin', f'{plugin},shadow={shadow}', executable,
                                           '1', cart, '15', '0', '-', '/dev/null'],
                    env=dict(os.environ, REQUIRE_JIT='1', BB_ICACHE_SHADOW=str(shadow), BB_ICACHE_STALE_RAM='1'),
                    cwd=build, text=True, capture_output=True, timeout=30)
                assert negative.returncode and 'stale JIT instruction' in negative.stderr, negative.stderr
                print('I-cache shadow rejected a deliberately unpublished RAM instruction')
            if name == 'retain':
                hits = int(next(line.split()[1] for line in log.splitlines() if line.startswith('RETAIN ')))
                assert hits > 0, log
                print(f'Retained native code reused {hits} times')
            if multi_cart and name != 'stable':
                shadow.unlink()
                with shadow.open('wb') as stream:
                    stream.truncate(16 + (11 << 20))
                multi = subprocess.run([qemu, '-plugin', f'{plugin},shadow={shadow}', executable,
                                        '1', multi_cart, '165', '0', '-', '/dev/null', '-', '-', state],
                    env=dict(os.environ, AUDIT='1', REQUIRE_JIT='1', SAVE_OUT=str(battery),
                             BB_ICACHE_SHADOW=str(shadow), BB_IRQ_RELOAD='1'),
                    cwd=build, text=True, capture_output=True, timeout=240)
                assert multi.returncode == 0, multi.stderr
                saved = battery.read_bytes()
                assert saved[16] == 0x5a and unpack_from('<I', saved, 32) == (64,)
                irq_mask = 0
                for at in range(36, 548, 8):
                    irq_mask |= unpack_from('<H', saved, at)[0]
                assert irq_mask & 0x32 == 0x32, hex(irq_mask)
                multi_checks.append((saved, state.read_bytes(), next(line for line in multi.stdout.splitlines() if line.startswith('frames='))))
                if name == 'retain':
                    used, refused = next(line.split()[1:] for line in multi.stdout.splitlines() if line.startswith('RETAIN '))
                    assert int(used) > 0 and int(refused) > 0, multi.stdout
        assert all(output == checks[0] for output in checks), 'IRQ replay changed battery, state or output'
        if multi_cart:
            assert multi_checks[0] == multi_checks[1], 'Retained links, cycle timestamps or state reload changed output'
            print('Retained links match through code changes, division, timer cascades, IRQs, cache growth and state reload')
        print(f'Identical IWRAM writes at 16,000 HBlank IRQs match. {reused} native publications skipped.')


if '--arm' in sys.argv:
    irq_replay()
