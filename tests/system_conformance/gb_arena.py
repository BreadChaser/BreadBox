"""Link the core with separately owned C++ and BSS sections and reload it 50 times.

Two builds run the same gb_arena.c: the native one under the sanitizers, and a
32-bit ARMv6 Linux one (the 3DS word size and compiler flags) under qemu-arm,
where mallinfo2 walks the heap after every session."""
from pathlib import Path
import os, shutil, subprocess
import sys

ARM = 'arm-linux-gnueabihf-'
ARM_FLAGS = ['-march=armv6k', '-marm', '-mfpu=vfp']


def arm_qemu():
    # Debian's qemu-user ships qemu-arm (the build container's), qemu-user-static ships qemu-arm-static.
    if all(shutil.which(t) for t in (ARM + 'g++', ARM + 'ld')):
        return shutil.which('qemu-arm-static') or shutil.which('qemu-arm')
    return None


def link_and_run(root, build, archive, prefix, cflags, sanitizer, runner, games, env, call_sites=False):
    tests = root / 'tests/system_conformance'
    obj = build / 'gb-arena.o'
    bindings = build / 'gb-bindings.c'
    exe = build / 'gb-arena-check'
    subprocess.run([prefix + 'ld', '-r', '--whole-archive', archive,
                    '--no-whole-archive', '-o', obj], check=True)
    # The same data-section rule and session-memory rename core-blob.py applies for the 3DS link.
    sys.path.insert(0, str(root / 'tools/build'))
    from coremk import data_section, resets_data, session_memory
    import core_memory
    assert resets_data('gb') and session_memory('gb')
    # The build check is an allowlist: calls that allocate or map memory behind the rename's back fail it.
    sneaky = ['getcwd', 'realpath', 'sbrk', '_sbrk', 'mmap', 'svcControlMemory', 'svcMapMemoryBlock', 'fmemopen', 'mkstemp',
              '__cxa_allocate_exception', '__cxa_throw', 'abort', 'exit', 'atexit', 'linearAlloc', '_ZNSt6vectorIiE9push_backERKi']
    assert len(core_memory.problems(sneaky)) == len(sneaky), core_memory.problems(sneaky)
    renamed = core_memory.apply('gb', obj, prefix + 'nm', prefix + 'objcopy')
    assert any(new == 'bb_gb_mem_new' for _, new in renamed) and any(new == 'bb_gb_mem_malloc' for _, new in renamed)
    names = [w[1] for w in (l.split() for l in subprocess.check_output([prefix + 'objdump', '-h', obj], text=True).splitlines())
             if len(w) > 2 and w[0].isdigit()]
    data = [a for n in names for a in ('--rename-section', f'{n}={data_section(n, "gb")}') if data_section(n, 'gb')]
    assert data
    subprocess.run([prefix + 'objcopy', '--rename-section', '.init_array=.gb_init',
                    '--rename-section', '.fini_array=.gb_fini', *data, obj], check=True)
    subprocess.run([sys.executable, root / 'tools/build/retro-bindings.py',
                    'gb', '', bindings, '', '--restore-data', '--session-memory'], check=True)
    sources = [tests / 'gb_arena.c', bindings, 'systems/common/retro_host.c',
               'systems/gb/gb_retro.c', 'systems/gb/gb_cart.c', 'systems/common/gb_mem.c']
    objects = []
    for i, source in enumerate(sources):
        output = build / f'gb-arena-{i}.o'
        # BB_GB_MEM_TEST: the allocator's refuse-this-request hook; BB_ARENA_NAMES: call sites by name (dladdr).
        subprocess.run([prefix + 'gcc', '-std=gnu11', '-O1', '-g', '-DBB_GB_MEM_TEST', *(['-DBB_ARENA_NAMES'] if call_sites else []),
                        *cflags, *sanitizer.split(),
                        '-Isystems/common', '-Isystems/gb', '-Iinclude/breadbox',
                        '-Icore/deps/libretro-common/include', '-c', source, '-o', output],
                       cwd=root, check=True)
        objects.append(output)
    # Select the input by basename in the linker script.
    subprocess.run([prefix + 'g++', *cflags, *sanitizer.split(), '-Wl,-T,' + str(tests / 'gb_arena.ld'),
                    *objects, obj.name, *(['-rdynamic', '-ldl'] if call_sites else []), '-o', exe], cwd=build, check=True)
    subprocess.run([*runner, exe, *games], env=env, timeout=900, check=True)


def repeat(root, build, sanitizer, rom, env):
    # BB_GB_ARENA_ROMS=<gb>:<gbc> runs the same cycles on real cartridges.
    games = os.environ.get('BB_GB_ARENA_ROMS', '').split(':') if os.environ.get('BB_GB_ARENA_ROMS') else [rom, rom.with_suffix('.gbc')]
    # Clock and HuC3 fixtures for the restored-clock checks.
    for kind in ('clock', 'huc3'):
        subprocess.run([sys.executable, root / 'systems/gb/tests/make-rom.py', build / f'{kind}.gbc', '--' + kind], check=True)
    # The largest cartridge the launcher lists: 8 MiB of MBC5 with 128 KiB of battery RAM (the fixture program, padded).
    big = bytearray(rom.with_suffix('.gbc').read_bytes())
    big.extend(bytes(8 * 1024 * 1024 - len(big)))
    big[0x147:0x14a] = bytes([0x1b, 8, 4])
    big[0x14d] = (-sum(big[0x134:0x14d]) - 25) & 255
    (build / 'big-mbc5.gbc').write_bytes(big)
    games = games + [str(build / 'big-mbc5.gbc'), f'clock={build / "clock.gbc"}', f'huc3={build / "huc3.gbc"}']
    link_and_run(root, build, build / 'gambatte_libretro.a', '', [], sanitizer, [], games, env, call_sites=True)
    if os.environ.get('BB_GB_ARM_ARENA') == '0':
        print('GB arena ARM leg NOT RUN: turned off by BB_GB_ARM_ARENA=0', flush=True)
        return
    qemu = arm_qemu()
    if not qemu:
        # The build container has both; a silent skip once hid this leg from every gate.
        sys.exit('GB arena ARM leg: needs ' + ARM + 'g++/ld and qemu-arm (tools/build/container.sh has them; '
                 'BB_GB_ARM_ARENA=0 turns the leg off on a machine without them)')
    out = build / 'arm'
    out.mkdir(exist_ok=True)
    subprocess.run(['make', '-s', '-C', out, '-f', root / 'systems/gb/core/Makefile',
                    'CORE_DIR=' + str(root / 'systems/gb/core'), 'CC=' + ARM + 'gcc', 'CXX=' + ARM + 'g++',
                    'AR=' + ARM + 'ar', 'ARCH=' + ' '.join(ARM_FLAGS), '-j' + os.environ.get('BB_BUILD_JOBS', '3')],
                   check=True)
    # glibc's tcache keeps freed chunks counted as in use: switch it off so the
    # per-session heap accounting is exact.
    link_and_run(root, out, out / 'gambatte_libretro.a', ARM, [*ARM_FLAGS, '-static'], '',
                 [qemu], games, dict(env, GLIBC_TUNABLES='glibc.malloc.tcache_count=0'))
