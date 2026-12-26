#!/usr/bin/env python3
"""core-loadable.py: the second link of a loadable core (core.mk <id>_CORE_LOADABLE_KIB; docs/dev/loadable-core.md).

  stamp APP.elf          write the app's identity into it (bb_core_app_id: the first 16 bytes of a SHA-256 of every
                         loaded byte of the app with those 16 bytes zero), after every app link
  link ID APP.elf SYS... link build/systems/ID/ID_core_blob.o at the fixed address inside the executable arena (the
                         page-aligned start of ndrc_bss), its calls to the C library and to the app's session functions
                         resolved to the app's own addresses (a symbol file cut from APP.elf, like --just-symbols), the
                         few library members the app does not have linked into the image; then check what it imports and
                         write assets/romfs/cores/ID.bin (the image) and build/systems/ID/blob/ID_core.elf (its symbols)
  verify APP.elf SYS...  before packaging: the RomFS images are the ones linked against APP.elf (identity, CRC)
  clean SYS...           remove assets/romfs/cores/ID.bin of systems this build (SYS...) does not have

Run by build/3ds/Makefile right after the app's link, so every app relink relinks the core: the image names the app's
identity and the loader refuses it in any other app."""
from pathlib import Path
import hashlib, os, re, struct, subprocess, sys, zlib

sys.path.insert(0, str(Path(__file__).resolve().parent))
from coremk import ROOT, image_room, loadable_kib, memory_provider, settings
import core_memory

ARM = Path(os.environ.get('DEVKITARM', '/opt/devkitpro/devkitARM')) / 'bin' / 'arm-none-eabi-'
ID_SYMBOL = 'bb_core_app_id'
ID_BYTES = 16
ARCH = ['-march=armv6k', '-mtune=mpcore', '-mfloat-abi=hard', '-mtp=soft']


def tool(name, *args, **kw):
    return subprocess.check_output([str(ARM) + name, *map(str, args)], text=True, **kw)


def elf_layout(path):
    """(sections: name -> (addr, offset, size, type), loads: [(offset, filesz, vaddr, memsz)]) of a 32-bit ELF."""
    data = Path(path).read_bytes()
    if data[:4] != b'\x7fELF' or data[4] != 1 or data[5] != 1:
        sys.exit(f'{path}: not a 32-bit little-endian ELF')
    phoff, shoff = struct.unpack_from('<II', data, 28)
    phentsize, phnum, shentsize, shnum, shstrndx = struct.unpack_from('<HHHHH', data, 42)
    loads = []
    for i in range(phnum):
        ptype, off, vaddr, _, filesz, memsz = struct.unpack_from('<IIIIII', data, phoff + i * phentsize)
        if ptype == 1:
            loads.append((off, filesz, vaddr, memsz))
    heads = [struct.unpack_from('<IIIIIIIIII', data, shoff + i * shentsize) for i in range(shnum)]
    strtab = heads[shstrndx][4]
    sections = {}
    for name, stype, flags, addr, off, size, *_ in heads:
        end = data.index(b'\0', strtab + name)
        sections[data[strtab + name:end].decode()] = (addr, off, size, stype, flags)
    return data, sections, loads


def symbol(path, name):
    """(address, size) of a defined symbol, which must exist once."""
    found = [line.split() for line in tool('nm', '-S', '--defined-only', path).splitlines()]
    found = [f for f in found if len(f) == 4 and f[3] == name]
    if len(found) != 1:
        sys.exit(f'{path}: expected one sized {name}, found {len(found)}')
    return int(found[0][0], 16), int(found[0][1], 16)


def file_offset(sections, address, size):
    for name, (addr, off, sz, stype, _) in sections.items():
        if stype != 8 and addr and addr <= address and address + size <= addr + sz:   # 8: NOBITS
            return off + address - addr
    sys.exit(f'no file bytes hold {address:#x}')


def identity(data, loads, slot):
    """The app's identity: its loaded bytes with the identity slot zero, and where they load."""
    h = hashlib.sha256()
    for off, filesz, vaddr, memsz in loads:
        part = bytearray(data[off:off + filesz])
        if off <= slot < off + filesz:
            part[slot - off:slot - off + ID_BYTES] = bytes(ID_BYTES)
        h.update(struct.pack('<III', vaddr, filesz, memsz))
        h.update(part)
    out = h.digest()[:ID_BYTES]
    return out if any(out) else b'\1' + out[1:]


def stamp(app):
    data, sections, loads = elf_layout(app)
    address, size = symbol(app, ID_SYMBOL)
    if size != ID_BYTES:
        sys.exit(f'{ID_SYMBOL} is {size} bytes, expected {ID_BYTES}')
    slot = file_offset(sections, address, size)
    value = identity(data, loads, slot)
    if data[slot:slot + ID_BYTES] != value:
        with open(app, 'r+b') as f:
            f.seek(slot)
            f.write(value)
    return value


def app_id(app):
    data, sections, loads = elf_layout(app)
    address, size = symbol(app, ID_SYMBOL)
    slot = file_offset(sections, address, size)
    value = data[slot:slot + ID_BYTES]
    if value != identity(data, loads, slot):
        sys.exit(f'{app}: identity not written (core-loadable.py stamp)')
    return value


def header_source(system, prefix, value):
    """The image's first bytes (include/breadbox/core_blob.h), generated from the same entry list as the app's wrappers."""
    import importlib.util
    spec = importlib.util.spec_from_file_location('retro_bindings', Path(__file__).with_name('retro-bindings.py'))
    bindings = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(bindings)
    entries = bindings.ENTRIES
    lines = ['/* Generated by core-loadable.py. */', '#include "core_blob.h"',
             'extern char __blob_base[], __blob_file_bytes[], __blob_mem_bytes[];   /* absolute: their addresses are the sizes */',
             'extern char __blob_init_start[], __blob_init_end[], __blob_fini_start[], __blob_fini_end[];',
             'extern char __blob_text_start[], __blob_text_end[];']
    lines += [f'extern char {prefix}retro_{name}[];' for _, name, *_ in entries]
    lines += [f'_Static_assert({len(entries)} == BB_CORE_BLOB_ENTRIES, "entry table and core_blob.h differ");',
              f'_Static_assert(sizeof(bb_core_blob_header) == {HEADER_BYTES} && '
              f'__builtin_offsetof(bb_core_blob_header, image_crc) == {CRC_AT}, "core_blob.h and core-loadable.py differ");',
              '__attribute__((used, section(".bb_core_blob.header"))) const bb_core_blob_header bb_core_blob = {',
              ' .magic = BB_CORE_BLOB_MAGIC, .format = BB_CORE_BLOB_FORMAT, .header_bytes = sizeof(bb_core_blob_header),',
              ' .entries = BB_CORE_BLOB_ENTRIES,',
              ' .app_id = {' + ','.join('0x%02x' % b for b in value) + '},',
              ' .base = (uint32_t)__blob_base, .file_bytes = (uint32_t)__blob_file_bytes, .mem_bytes = (uint32_t)__blob_mem_bytes,',
              ' .init_start = (uint32_t)__blob_init_start, .init_end = (uint32_t)__blob_init_end,',
              ' .fini_start = (uint32_t)__blob_fini_start, .fini_end = (uint32_t)__blob_fini_end,',
              ' .entry = {' + ','.join(f'(uint32_t){prefix}retro_{name}' for _, name, *_ in entries) + '},',
              ' .text_start = (uint32_t)__blob_text_start, .text_end = (uint32_t)__blob_text_end,',
              ' .image_crc = 0,   /* written by core-loadable.py into the RomFS image */', '};', '']
    return '\n'.join(lines)


def script(system, base, exceptions=False):
    if not re.fullmatch(r'[a-z][a-z0-9]{1,7}', system):
        sys.exit('invalid system id ' + system)
    s = system
    unwind = '''
  .ARM.extab : { *(.ARM.extab*) *(.gcc_except_table*) }
  .ARM.exidx ALIGN(4) : {
    __exidx_start = .;
    *(.ARM.exidx*)
    __exidx_end = .;
  }
''' if exceptions else ''
    def constructor_entries(section):
        if exceptions:
            return f'KEEP(*(.{section})) KEEP(*(.sys.{s}.{section}))'
        return f'KEEP(*(.{section} .sys.{s}.{section}))'

    discard_unwind = '' if exceptions else '*(.ARM.exidx*) *(.ARM.extab*) *(.gcc_except_table*) '
    return f'''/* Generated by core-loadable.py: the {system} core at its fixed place in the executable arena. */
ENTRY(bb_core_blob)
SECTIONS
{{
  . = {base:#x};
  __blob_base = .;
  .blob.header : {{ KEEP(*(.bb_core_blob.header)) }}
  .text ALIGN(16) : {{
    __blob_text_start = .;
    *(.text .text.* .sys.{s}.text .sys.{s}.text.* .glue_7 .glue_7t .vfp11_veneer .v4_bx)
    __blob_text_end = .;
  }}
  .rodata ALIGN(16) : {{ *(.rodata .rodata.* .sys.{s}.rodata .sys.{s}.rodata.* .data.rel.ro .data.rel.ro.* .sys.{s}.data.rel.ro .sys.{s}.data.rel.ro.*) }}
{unwind}  .init_array ALIGN(4) : {{
    __blob_init_start = .;
    KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*) SORT_BY_INIT_PRIORITY(.sys.{s}.init_array.*)))
    {constructor_entries('init_array')}
    __blob_init_end = .;
  }}
  .fini_array ALIGN(4) : {{
    __blob_fini_start = .;
    KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*) SORT_BY_INIT_PRIORITY(.sys.{s}.fini_array.*)))
    {constructor_entries('fini_array')}
    __blob_fini_end = .;
  }}
  .data ALIGN(16) : {{
    *(.data .data.* .sys.{s}.data .sys.{s}.data.* .sysdata.{s} .sysdata.{s}.*)
    . = ALIGN(4);
    __blob_file_end = .;
  }}
  .bss ALIGN(16) (NOLOAD) : {{
    *(.bss .bss.* COMMON .sys.{s}.bss .sys.{s}.bss.*)
    . = ALIGN(16);
  }}
  __blob_mem_end = ALIGN(0x1000);
  __blob_file_bytes = ABSOLUTE(__blob_file_end - __blob_base);
  __blob_mem_bytes = ABSOLUTE(__blob_mem_end - __blob_base);
  /* Built without exceptions: no unwinding tables in the image. */
  /DISCARD/ : {{ {discard_unwind}*(.eh_frame*) *(.comment) *(.note*) }}
}}
'''


# The sections a correct image has (no GOT, PLT, dynamic relocations or thread-local data: fixed address, no PIC).
IMAGE_SECTIONS = {'.blob.header', '.text', '.rodata', '.init_array', '.fini_array', '.data', '.bss'}


def image_id(value, system, multiple):
    """Bind a core to both its app and its system when images share an address."""
    if not multiple or not any(value):
        return value
    tag = system.encode('ascii').ljust(ID_BYTES, b'\0')
    tagged = bytes(a ^ b for a, b in zip(value, tag))
    return tagged if any(tagged) else bytes(ID_BYTES - 1) + b'\1'


def link(system, app, systems):
    cfg = settings(system)
    prefix = cfg['PREFIX']
    exceptions = cfg.get('LOADABLE_RUNTIME') == 'cxx'
    span = image_room(system)   # from the arena's first whole page, the slot's session state excluded (loadable.h)
    obj = ROOT / 'build' / 'systems' / system / f'{system}_core_blob.o'
    out = obj.parent / 'blob'   # not a source folder of the app's build (build/3ds/Makefile compiles build/systems/<id>/*.c)
    out.mkdir(exist_ok=True)
    value = image_id(app_id(app), system, len(systems) > 1)
    arena, _ = symbol(app, 'ndrc_bss')
    base = (arena + 0xfff) & ~0xfff
    header_c, header_o = out / 'blob_header.c', out / 'blob_header.o'
    text = header_source(system, prefix, value)
    if not header_c.exists() or header_c.read_text() != text:
        header_c.write_text(text)
    subprocess.run([str(ARM) + 'gcc', *ARCH, '-O2', '-std=gnu11', '-I', str(ROOT / 'include/breadbox'), '-c',
                    str(header_c), '-o', str(header_o)], check=True)
    ld = out / 'blob.ld'
    ld.write_text(script(system, base, exceptions))
    # The app's symbols the core may resolve against: every global the app defines that the core does not define.
    own = set()
    for o in (obj, header_o):
        own |= {f[-1] for f in (l.split() for l in tool('nm', '-g', '--defined-only', o).splitlines()) if f}
    app_globals = {f[-1] for f in (l.split() for l in tool('nm', '-g', '--defined-only', app).splitlines())
                   if len(f) == 3 and f[1] not in 'Uw'}
    keep = out / 'imports.keep'
    # Only what the core may take from the app (core_memory.importable): anything else it needs fails the link or
    # comes from the reviewed library members, never from an app function by accident.
    provider = memory_provider(system)
    keep.write_text(''.join(n + '\n' for n in sorted(app_globals - own) if importable(n, system, provider, exceptions)))
    imports = out / 'imports.elf'
    subprocess.run([str(ARM) + 'objcopy', '--extract-symbol', '--strip-all', '--keep-symbols=' + str(keep), app, imports],
                   check=True)
    elf, mapfile = out / f'{system}_core.elf', out / f'{system}_core.map'
    libraries = ['-lsupc++', '-lc', '-lm', '-lgcc']
    if exceptions:
        ctru = os.environ.get('CTRULIB', '/opt/devkitpro/libctru')
        libraries = [f'-L{ctru}/lib', '-lstdc++', '-lctru', '-lsysbase', *libraries]
    subprocess.run([str(ARM) + 'gcc', *ARCH, '-nostartfiles', '-nodefaultlibs', '-T', str(ld),
                    '-Wl,--gc-sections,--use-blx,--no-demangle,--no-warn-rwx-segments,-Map,' + str(mapfile) + ',--cref',
                    '-Wl,-R,' + str(imports), str(header_o), str(obj),
                    '-Wl,--start-group', *libraries, '-Wl,--end-group', '-o', str(elf)], check=True)
    problems = check(system, provider, elf, mapfile, imports, base, span, exceptions)
    if problems:
        sys.exit(f'core {system}: the loadable image is not acceptable:\n  ' + '\n  '.join(problems))
    image = out / f'{system}.bin'
    unwind_sections = ['--only-section=.ARM.extab', '--only-section=.ARM.exidx'] if exceptions else []
    subprocess.run([str(ARM) + 'objcopy', '-O', 'binary', '--only-section=.blob.header', '--only-section=.text',
                    '--only-section=.rodata', '--only-section=.init_array', '--only-section=.fini_array',
                    '--only-section=.data', *unwind_sections, str(elf), str(image)], check=True)
    raw = bytearray(image.read_bytes())
    # An image with no initialized data ends in alignment padding that objcopy leaves out: the header still counts it.
    want = struct.unpack_from('<I', raw, 36)[0]
    if len(raw) < want and want - len(raw) < 64:
        raw += bytes(want - len(raw))
    blob = seal(raw)
    file_bytes, mem_bytes = struct.unpack_from('<II', blob, 36)
    if struct.unpack_from('<I', blob, 0)[0] != 0x42434242 or len(blob) != file_bytes or blob[16:32] != value:
        sys.exit(f'core {system}: image header does not describe the image ({len(blob)} bytes, header {file_bytes})')
    image.write_bytes(blob)
    dest = ROOT / 'assets' / 'romfs' / 'cores' / f'{system}.bin'
    dest.parent.mkdir(parents=True, exist_ok=True)
    if not dest.exists() or dest.read_bytes() != blob:
        dest.write_bytes(blob)
    print(f'core {system}: {file_bytes} bytes at {base:#x}, {mem_bytes} in memory of {span}; app {value.hex()}')


# include/breadbox/core_blob.h: the header's size and where its CRC field is (format 2).
HEADER_BYTES, CRC_AT = 156, 152


def seal(blob):
    """The image with its CRC-32 (zlib, the CRC field counted as zero) written into the header."""
    if struct.unpack_from('<I', blob, 8)[0] != HEADER_BYTES:
        sys.exit('core image header size differs from core-loadable.py HEADER_BYTES (core_blob.h changed?)')
    blob[CRC_AT:CRC_AT + 4] = bytes(4)
    struct.pack_into('<I', blob, CRC_AT, zlib.crc32(bytes(blob)))
    return bytes(blob)


def archive_members(text):
    """{(archive, member)} the link pulled from libraries (the map's first section)."""
    head = text.split('Allocating common symbols')[0].split('Discarded input sections')[0]
    return set(re.findall(r'^[^\s(]*/([^/\s(]+\.a)\(([^)]+)\)$', head, re.M))


def cref_imports(text, marker='imports.elf'):
    """Symbols defined by the app's symbol file and referenced by the image, from the map's cross reference table.
    A row is `NAME FILE` (the defining file first) with the referencing files indented below it; a name too long for
    its column stands alone and its defining file is the first indented line."""
    cref = text.split('Cross Reference Table', 1)[1] if 'Cross Reference Table' in text else ''
    used, name, definer = set(), None, None
    for line in cref.splitlines()[1:]:
        if not line.strip():
            continue
        fields = line.split()
        if not line[0].isspace():
            name, definer = fields[0], (fields[1] if len(fields) > 1 else None)
        elif name and definer is None:
            definer = fields[0]
        elif name and definer.endswith(marker):
            used.add(name)
    return used


# C++ exception handlers and heap objects inside a loadable image use the SDK
# runtime. File I/O, allocator and libctru objects share the app's system state.
CXX_APP_IMPORTS = frozenset("""
    malloc free calloc realloc strdup aligned_alloc memalign
    _malloc_r _free_r _calloc_r _realloc_r _memalign_r
    __impure_ptr _impure_ptr _global_impure_ptr __getreent __errno __sinit
    _close _fstat _isatty _lseek _open _read _sbrk _write _getpid _kill _exit
    __malloc_lock __malloc_unlock __env_lock __env_unlock
    __libc_lock_acquire __libc_lock_acquire_recursive __libc_lock_release
    __libc_lock_release_recursive __libc_lock_try_acquire __libc_lock_try_acquire_recursive
    __libc_cond_broadcast __libc_cond_signal __libc_cond_wait __libc_cond_wait_recursive
    stdout stderr stdin open close fstat read write lseek ftruncate stat
    fopen fclose fseek ftell gettimeofday clock_gettime strerror snprintf puts
    printf vfprintf __assert_func abort
    threadCreate threadJoin threadFree svcCreateSemaphore svcCloseHandle
    svcWaitSynchronization svcReleaseSemaphore svcGetProcessorID svcSleepThread svcGetSystemTick
""".split())

# Image teardown is explicit through its own .fini_array. A registration in
# the app's process-exit table could outlive the image.
EXIT_REGISTRATION = frozenset({
    'atexit', 'on_exit', '__cxa_atexit', '__aeabi_atexit',
    '__cxa_thread_atexit', '__cxa_thread_atexit_impl', '__register_exitproc',
})


def exit_registration_problems(symbols):
    return [f'process-exit registration {name} linked into the image'
            for name in sorted(EXIT_REGISTRATION.intersection(symbols))]


def importable(name, system, provider, exceptions):
    if name in EXIT_REGISTRATION:
        return False
    if exceptions:
        # An unwinder linked into the app only knows the app's exidx table.
        if name.startswith('__aeabi_unwind_cpp_'):
            return False
        if name in CXX_APP_IMPORTS or name.startswith(f'bb_{system}_'):
            return True
        if system == 'snes' and name == 'crc32':
            return True
    return core_memory.importable(name, provider)


def check(system, provider, elf, mapfile, imports, base, span, exceptions=False):
    problems = []
    _, sections, _ = elf_layout(elf)
    accepted = IMAGE_SECTIONS | {'.ARM.extab', '.ARM.exidx'} if exceptions else IMAGE_SECTIONS
    for name, (addr, off, size, stype, flags) in sections.items():
        if flags & 2 and size and name not in accepted:   # SHF_ALLOC
            problems.append(f'unexpected loaded section {name}')
    syms = {f[-1]: int(f[0], 16) for f in (l.split() for l in tool('nm', elf).splitlines()) if len(f) == 3}
    problems.extend(exit_registration_problems(syms))
    if syms.get('__blob_base') != base or syms.get('__blob_mem_end', span + base + 1) - base > span:
        problems.append(f'image {syms.get("__blob_mem_end", 0) - base} bytes does not fit {span} at {base:#x}')
    text = Path(mapfile).read_text()
    # Library members linked into the image: only the reviewed ones (core_memory.STATIC_MEMBERS).
    members = archive_members(text)
    for archive, member in sorted(members):
        if member not in core_memory.STATIC_MEMBERS and not (
                exceptions and archive in {'libstdc++.a', 'libsupc++.a', 'libsysbase.a', 'libgcc.a', 'libc.a', 'libm.a', 'libctru.a'}):
            problems.append(f'library member {archive}({member}) linked into the image: not on '
                            'core_memory.STATIC_MEMBERS')
    # Every app symbol the image calls or reads: the core's reviewed imports and those of the reviewed members.
    for name in sorted(cref_imports(text)):
        if not importable(name, system, provider, exceptions):
            problems.append(f'imports {name} from the app: not on core_memory._ALLOWED / STATIC_IMPORTS')
    return problems


def verify(app, systems):
    """Before packaging: each loadable core of this build is in RomFS, is the image linked against this very app
    (identity) and sealed (CRC), and equals the one its last link wrote; a build without it has no image folder."""
    value = None
    loadable = [s for s in systems if (ROOT / 'systems' / s / 'core.mk').exists() and loadable_kib(s)]
    folder = ROOT / 'assets' / 'romfs' / 'cores'
    for system in loadable:
        value = value or app_id(app)
        expected = image_id(value, system, len(loadable) > 1)
        dest, linked = folder / f'{system}.bin', ROOT / 'build' / 'systems' / system / 'blob' / f'{system}.bin'
        if not dest.exists() or not linked.exists():
            sys.exit(f'core {system}: no image in RomFS: relink the app (make) before packaging')
        blob = dest.read_bytes()
        if blob != linked.read_bytes() or blob[16:32] != expected or seal(bytearray(blob)) != blob:
            sys.exit(f'core {system}: the RomFS image is not the one linked against {app}: relink the app (make)')
    expected_names = {f'{system}.bin' for system in loadable}
    stray = sorted(p.name for p in folder.iterdir() if p.name not in expected_names) if folder.is_dir() else []
    if stray:
        sys.exit(f'RomFS cores/ holds unexpected images {stray} (make cleans unused core images)')
    print('core images verified: ' + (' '.join(loadable) or 'none in this build'))


def clean(systems):
    """Remove the RomFS image of every loadable core that is not in this build (SYSTEMS of the make)."""
    keep = {s for s in systems if (ROOT / 'systems' / s / 'core.mk').exists() and loadable_kib(s)}
    folder = ROOT / 'assets' / 'romfs' / 'cores'
    for stale in sorted(folder.glob('*.bin')):
        if stale.stem not in keep:
            stale.unlink()
            print(f'core {stale.stem}: not in this build, removed {stale.relative_to(ROOT)}')
    # An empty folder would still be in the RomFS (the 3DSX and CIA would differ from a build that never had one).
    if folder.is_dir() and not any(folder.iterdir()):
        folder.rmdir()


if __name__ == '__main__':
    if sys.argv[1:2] == ['stamp'] and len(sys.argv) == 3:
        print('app identity ' + stamp(sys.argv[2]).hex())
    elif sys.argv[1:2] == ['link'] and len(sys.argv) >= 4:
        link(sys.argv[2], sys.argv[3], sys.argv[4:])
    elif sys.argv[1:2] == ['verify'] and len(sys.argv) >= 3:
        verify(sys.argv[2], sys.argv[3:])
    elif sys.argv[1:2] == ['clean']:
        clean(sys.argv[2:])
    else:
        sys.exit(__doc__)
