#!/usr/bin/env python3
"""core-blob.py ID...: build each system's libretro core into one namespaced object.

For every system that has systems/<id>/core.mk (PS1 is the app's base core and
has none) this runs the core's own libretro Makefile into build/systems/<id>/,
links the archive into build/systems/<id>/<id>_core_blob.o with every global
symbol prefixed and every section renamed .sys.<id>.*, so the system linker
script (system-linker.py) places its BSS in the shared executable arena and
nothing clashes with the PS1 core. It also writes jit-size.ld: the bytes of
translation cache the core takes from that arena (0 without a JIT).

core.mk keys (make syntax, prefixed with the id; see docs/dev/new-system.md):
  <id>_CORE_DIR       vendored core source, relative to the repository root
  <id>_CORE_MAKE      arguments for its libretro Makefile (platform=ctr ...)
  <id>_CORE_ARCHIVE   the static library that build produces
  <id>_CORE_PREFIX    prefix for every global symbol of the core
  <id>_CORE_JIT_HEADER, <id>_CORE_JIT_DEFINES, <id>_CORE_JIT_EXPR
                      optional: a header of the core, the defines its CTR build
                      uses, and the C expression of its translation-cache bytes
  <id>_CORE_FIXED_CALLS
                      optional: object.o:caller:original:replacement:call_count
  <id>_CORE_WRAP_SYMS  optional: inter-object calls to route to the app's namespaced __wrap_ symbols
  <id>_CORE_RESTORE_DATA
                      1 = every load restores the core's mutable initialized data to
                      its first-bind image (a C++ core with constant-initialized statics)
  <id>_CORE_LOADABLE_KIB
                      the core is not linked into the app: tools/build/core-loadable.py links it on its own
                      at a fixed place in the executable arena (this many KiB) and the app loads it from RomFS
  <id>_CORE_SESSION_MEMORY
                      1 = the core allocates only from a per-launch arena and ends the
                      session instead of failing (tools/build/core_memory.py, systems/<id>/<id>_mem.c)
  <id>_CORE_MEMORY_PROVIDER
                      prefix of an existing session allocator to share (defaults to <id>)
build/3ds/Makefile reads <id>_CORE_INCLUDES and <id>_CORE_LIBS from the same file."""
from pathlib import Path
import os, re, shlex, subprocess, sys, tempfile

from coremk import (ROOT, data_section, loadable_header, loadable_kib, memory_provider,
                    resets_data, session_extent, session_memory, session_slots, settings)
import core_calls
import core_memory
from jobs import make_parallelism

env = dict(os.environ)
arm = Path(env.get('DEVKITARM', '/opt/devkitpro/devkitARM')) / 'bin' / 'arm-none-eabi-'
env.setdefault('CTRULIB', '/opt/devkitpro/libctru')


def build(system, claim_kib=None):
    cfg = settings(system)
    provider = memory_provider(system)
    if cfg.get('PREPARE'):
        subprocess.run(shlex.split(cfg['PREPARE']), cwd=ROOT, env=env, check=True)
    core = ROOT / cfg['DIR']
    out = ROOT / 'build' / 'systems' / system
    out.mkdir(parents=True, exist_ok=True)
    options, descriptors = make_parallelism(env)
    cc_args = []
    if env.get('BB_CCACHE', '1') != '0' and env.get('CCACHE_DIR'):
        cc_args = [f'CC={ROOT}/tools/build/ccache-arm-gcc', f'CXX={ROOT}/tools/build/ccache-arm-g++']
    subprocess.run(['make', '-C', str(out), '-f', str(core / 'Makefile'), 'CORE_DIR=' + str(core),
                    *cfg['MAKE'].split(), *cc_args, *options, 'all'], env=env, pass_fds=descriptors, check=True)
    raw = out / (system + '.raw.o')
    blob = out / (system + '_core_blob.o')
    archive = out / cfg['ARCHIVE']
    newest = max(archive.stat().st_mtime_ns, Path(__file__).stat().st_mtime_ns, (Path(__file__).parent / 'coremk.py').stat().st_mtime_ns,
                 (Path(__file__).parent / 'core_memory.py').stat().st_mtime_ns,
                 (ROOT / 'systems' / system / 'core.mk').stat().st_mtime_ns)
    fixed_calls = {}
    wraps = cfg.get('WRAP_SYMS', '').split()
    wrap_flags = ['--wrap=' + name for name in wraps]
    for spec in cfg.get('FIXED_CALLS', '').split():
        obj, caller, source, target, count = spec.split(':')
        fixed_calls.setdefault(obj, []).append((caller, source, target, int(count)))
    if fixed_calls and not cfg.get('OBJECT_ORDER'):
        sys.exit(f'{system}: fixed call redirection requires an object order')
    if fixed_calls:
        newest = max(newest, Path(core_calls.__file__).stat().st_mtime_ns)
    if cfg.get('OBJECT_ORDER'):
        newest = max(newest, (ROOT/cfg['OBJECT_ORDER']).stat().st_mtime_ns)
    if not blob.exists() or newest > blob.stat().st_mtime_ns:
        if cfg.get('OBJECT_ORDER'):
            # Archive updates append new members: without a manifest an
            # incremental build and a fresh build can have different I-cache sets.
            names = subprocess.check_output([str(arm)+'ar','t',str(archive)],text=True).splitlines()
            if len(names)!=len(set(names)):
                sys.exit('duplicate archive member basename: '+str(archive))
            order = (ROOT/cfg['OBJECT_ORDER']).read_text().splitlines()
            if len(order)!=len(set(order)) or set(order)!=set(names):
                sys.exit('core object-order manifest differs from archive: '+system)
            if not fixed_calls.keys() <= set(order):
                sys.exit(f'{system}: missing fixed call object')
            with tempfile.TemporaryDirectory(dir=out) as td:
                ordered=[]
                for name in order:
                    path=Path(td)/name
                    path.write_bytes(subprocess.check_output([str(arm)+'ar','p',str(archive),name]))
                    for spec in fixed_calls.get(name, ()):
                        core_calls.retarget(path, *spec)
                    ordered.append(str(path))
                subprocess.run([str(arm)+'ld','-r',*wrap_flags,*ordered,'-o',str(raw)],check=True)
        else:
            subprocess.run([str(arm) + 'ld', '-r', *wrap_flags, '--whole-archive', str(archive), '--no-whole-archive', '-o', str(raw)], check=True)
        if session_memory(system):
            # Every allocation and file call of the core goes to its session arena (before the prefix: these stay undefined).
            core_memory.apply(system, raw, str(arm) + 'nm', str(arm) + 'objcopy', provider)
        symbols = subprocess.check_output([str(arm) + 'nm', '-g', '--defined-only', str(raw)], text=True)
        rename = out / 'symbols.txt'
        rename.write_text(''.join('%s %s%s\n' % (line.split()[-1], cfg['PREFIX'], line.split()[-1])
                                  for line in symbols.splitlines() if line.split()))
        sections = subprocess.check_output([str(arm) + 'objdump', '-h', str(raw)], text=True)
        args = [str(arm) + 'objcopy', '--redefine-syms=' + str(rename),
                *('--redefine-sym=__wrap_' + name + '=__wrap_' + cfg['PREFIX'] + name for name in wraps)]
        for line in sections.splitlines():
            words = line.split()
            if len(words) >= 3 and words[0].isdigit():
                name = words[1]
                if any(name == p or name.startswith(p + '.') for p in ('.text', '.rodata', '.data', '.bss', '.init_array', '.fini_array')):
                    # A core that resets its data on load keeps its mutable data in a
                    # section the linker brackets (system-linker.py); the rest is unchanged.
                    renamed = data_section(name, system) if resets_data(system) else None
                    args += ['--rename-section', '%s=%s' % (name, renamed or '.sys.%s%s' % (system, name))]
        subprocess.run(args + [str(raw), str(blob)], check=True)
    subprocess.run([sys.executable, str(ROOT / 'tools/build/retro-bindings.py'),
                    system, cfg['PREFIX'], str(out / ('retro_bindings_' + system + '.c')), cfg.get('HOST_OMIT',''),
                    *(['--restore-data'] if resets_data(system) else []),
                    *(['--session-memory'] if session_memory(system) else []),
                    *(['--memory-provider=' + provider] if provider != system else []),
                    *(['--loadable'] if loadable_kib(system) else []),
                    *(['--core-lifetime'] if cfg.get('LOADABLE_RUNTIME') == 'cxx' else [])], check=True)
    if loadable_kib(system):
        # The loader's room (systems/<id>/<id>_blob.c): the image starts on the arena's first whole page.
        text = loadable_header(system, claim_kib)
        # The app's functions the core calls (its session functions and host hooks, bb_<id>_*): nothing in the app
        # calls them, so the app's link keeps them by name (-u) for the core's second link to find
        # (build/3ds/Makefile; core-loadable.py). Library functions the core calls are not listed: forcing one into the
        # app would change its layout; the core links those it does not find (core_memory.STATIC_MEMBERS).
        names = [n for n in core_memory.undefined(str(arm) + 'nm', blob)
                 if n.startswith((f'bb_{system}_', f'bb_{provider}_mem_'))]
        keep = ''.join('-u %s\n' % n for n in names)
        exports = out / 'app-exports.rsp'
        if not exports.exists() or exports.read_text() != keep:
            exports.write_text(keep)
        header = out / 'loadable.h'
        if not header.exists() or header.read_text() != text:
            header.write_text(text)
    jit = 0
    if 'JIT_EXPR' in cfg:
        # Ask the same preprocessor that compiles the core for its cache sizes.
        expr = subprocess.check_output(
            [str(arm) + 'gcc', '-E', '-P', *cfg.get('JIT_DEFINES', '').split(), '-I' + str(core), '-xc', '-'],
            input='#include "%s"\n%s\n' % (cfg['JIT_HEADER'], cfg['JIT_EXPR']), text=True).strip().splitlines()[-1]
        # Only arithmetic emitted by the trusted cache-size definitions is accepted.
        if not re.fullmatch(r'[0-9xXa-fA-F() +*\t-]+', expr):
            sys.exit('unexpected JIT size expression: ' + expr)
        jit = eval(expr, {'__builtins__': {}}, {})
    jit_ld = out / 'jit-size.ld'
    jit_text = '__bb_%s_jit_bytes = %d;\n' % (system, jit)
    if not jit_ld.exists() or jit_ld.read_text() != jit_text:
        jit_ld.write_text(jit_text)


if __name__ == '__main__':
    slots = session_slots(sys.argv[1:])
    claim_kib = None
    if slots:
        room, session = session_extent(slots)
        claim_kib = (room + session + 4096) // 1024
    for system in sys.argv[1:]:
        build(system, claim_kib)
