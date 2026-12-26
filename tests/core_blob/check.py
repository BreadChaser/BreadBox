#!/usr/bin/env python3
"""The loadable core's build side: the app identity (core-loadable.py), the import rules (core_memory.py) and the
wrappers generated for a loadable core (retro-bindings.py --loadable)."""
from pathlib import Path
import importlib.util, sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/build'))
import core_memory


def module(name, file):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'tools/build' / file)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


loadable = module('core_loadable', 'core-loadable.py')
bindings = module('retro_bindings', 'retro-bindings.py')
out = Path(sys.argv[1])

# Identity: the slot's own bytes never count, every other loaded byte and the segment layout do.
data = bytearray(range(256)) * 16
loads = [(0, 2048, 0x100000, 2048), (2048, 1024, 0x200000, 4096)]
a = loadable.identity(bytes(data), loads, 100)
data[100:116] = a
assert loadable.identity(bytes(data), loads, 100) == a, 'writing the identity must not change it'
for at in (0, 99, 116, 2047, 2048, 3071):
    changed = bytearray(data)
    changed[at] ^= 1
    assert loadable.identity(bytes(changed), loads, 100) != a, f'byte {at} is not covered'
assert loadable.identity(bytes(data), [(0, 2048, 0x100000, 2048), (2048, 1024, 0x200000, 8192)], 100) != a
assert any(a) and len(a) == 16
assert bytes(data[3072:3080]) == bytes(range(0, 8)), 'bytes outside the loaded segments stay out'
assert loadable.image_id(a, 'gb', False) == a
assert loadable.image_id(bytes(16), 'nes', True) == bytes(16)
assert loadable.image_id(b'nes' + bytes(13), 'nes', True) == bytes(15) + b'\1'
assert loadable.image_id(a, 'gb', True) != loadable.image_id(a, 'nes', True)
assert len({loadable.image_id(a, system, True) for system in ('gb', 'nes', 'snes')}) == 3

# Imports: the core's reviewed list, its session functions and the reviewed members' C library state only.
for name in ('memcpy', 'vsnprintf', '__aeabi_uidiv', 'bb_gb_mem_malloc', 'bb_gb_mem_new_array_nothrow',
             'bb_gb_mem_throw_length_error', 'bb_gb_core_head', '__global_locale'):
    assert core_memory.importable(name), name
for name in ('malloc', 'free', '_Znwj', 'fopen', 'abort', 'exit', 'svcControlProcessMemory', 'linearAlloc',
             'bb_exec_claim', 'gpsp_ctr_clear_cache', 'ndrc_bss', 'psxRegs', '__aeabi_atexit'):
    assert not core_memory.importable(name), name
assert core_memory.problems(['__aeabi_atexit'])
assert not core_memory.problems(['__aeabi_uidiv'])
assert {'libc_a-mbstowcs.o', 'new_handler.o'} <= core_memory.STATIC_MEMBERS
for name in ('atexit', '__aeabi_atexit', '__cxa_atexit', '__cxa_thread_atexit', '__register_exitproc'):
    assert not loadable.importable(name, 'snes', 'snes', True), name
    assert loadable.exit_registration_problems({name}), name
assert not loadable.exit_registration_problems({'__libc_fini_array', '__blob_fini_start', 'free'})

# The same calls under 64-bit glibc names and 32-bit glibc names (64-bit offsets and time): one verdict, one rename.
calls64 = ['fopen', 'open', 'fseeko', 'ftello', 'ftruncate', 'lseek', 'readdir', 'stat', 'stat', 'time', 'localtime']
calls32 = ['fopen64', 'open64', 'fseeko64', 'ftello64', 'ftruncate64', 'lseek64', 'readdir64', 'stat64', '__stat64_time64',
           '__time64', '__localtime64']
assert not core_memory.problems(calls64) and not core_memory.problems(calls32)
assert [new for _, new in core_memory.redirects('gb', calls64)] == [new for _, new in core_memory.redirects('gb', calls32)] \
    == ['bb_gb_mem_fopen', 'bb_gb_mem_open_fd']
for a, b in zip(calls64, calls32):
    assert core_memory.importable(a) == core_memory.importable(b), (a, b)
assert not core_memory.importable('fopen64') and not core_memory.importable('open64')   # renamed, never imported
# No pass for 32-bit names of calls that are not reviewed.
for name in ('mmap64', 'fopencookie', 'tmpfile64', 'freopen64', '__mktime64', 'open64_2', 'getdents64'):
    assert core_memory.problems([name]), name

# The wrappers of a loadable core: every entry through the loaded image's table, nothing linked by name.
text = bindings.generate_session('gb', 'gbt_', (), True, True)
assert 'extern void gbt_retro_' not in text and 'extern bool gbt_retro_' not in text
assert 'BB_MENU_OBJECT;' in text and '&& bb_gb_blob;}' in text and 'restore_data' not in text
assert '__bb_gb_init_start' not in text and 'bb_gb_blob->init_start' in text
for i, (_, name, *_) in enumerate(bindings.ENTRIES):
    assert f'#define gbt_retro_{name} ' in text and f'bb_gb_blob->entry[{i}]' in text, name
# (The entry count of core_blob.h is held to ENTRIES by a _Static_assert in the generated image header.)
assert 'gbt_retro_run' in loadable.header_source('gb', 'gbt_', bytes(range(16)))
nes = bindings.generate_session('nes', 'qnes_', loadable=True, provider='gb')
assert 'bb_gb_mem_enter(' in nes and 'bb_nes_mem_' not in nes
assert 'bb_session_system()==&bb_system_nes && bb_nes_blob' in nes
assert 'bb_nes_blob->init_start' in nes and 'bb_nes_blob->entry[' in nes
snes_text = bindings.generate('snes', 'bbfaust_', loadable=True, core_lifetime=True)
assert '->init_start' not in snes_text and '->fini_start' not in snes_text
assert '.activate=' not in snes_text and '.deactivate=' not in snes_text
assert '&& !bb_exit_abandoned()' in snes_text
# A linked core keeps its direct calls.
linked = bindings.generate_session('gb', 'gbt_', (), True, False)
assert 'extern void gbt_retro_run(void);' in linked and 'restore_data' in linked and 'bb_gb_blob' not in linked
try:
    bindings.generate_session('gb', 'gbt_', ('cheat_set',), False, True)
    raise AssertionError('a loadable core with an omitted entry was accepted')
except ValueError:
    pass

# The linker script puts the header first and drops unwinding tables.
script = loadable.script('gb', 0x881000)
assert script.index('.blob.header') < script.index('.text ALIGN') < script.index('.data ALIGN') < script.index('.bss ALIGN')
assert '*(.ARM.exidx*)' in script and '. = 0x881000;' in script
print('core-blob: identity, imports, wrappers and image script pass')

# The layout report's explanation of differing words (tools/layout/config-report.py --maps).
sys.path.insert(0, str(ROOT / 'tools/layout'))
report = module('config_report', '../layout/config-report.py')
import struct as _struct


def image(words, funcs, linker=None, pointers=(), calls=()):
    """funcs: [(address, size, name)]; linker: {address: name} of linker-defined symbols; pointers, calls: the word
    addresses the link relocated (ABS32 / CALL)."""
    linker = linker or {}
    data = b''.join(_struct.pack('<I', w) for w in words)
    exact = {}
    for addr, _, name in funcs:
        exact.setdefault(addr, set()).add(name)
    for addr, name in linker.items():
        exact.setdefault(addr, set()).add(name)
    return dict(secs=[(0x1000, 0, len(data), '.text')], data=data, exact=exact, extent=sorted(funcs),
                linker={name: addr for addr, name in linker.items()},
                relocs={'pointer': set(pointers), 'call': set(calls)})


def bl(at, to):
    return 0xeb000000 | (((to - at - 8) >> 2) & 0xffffff)


# Words at 0x1000..: 0 a call to f (moved 0x2000 -> 0x2100); 1 a pointer to g+4 (moved); 2 the heap start (a linker
# symbol) after late zeroed state; 3 inside a packed menu input in both builds; 4 a real instruction change;
# 5 end - 0x100 (an offset from the moved linker symbol); 6 a constant that changes by g's displacement but points
# into no symbol in either build; 7 a word inside a menu input of the flag-on build only, nonzero in both: a real change;
# 8 flag-off padding (zero) that the flag-on build filled with a menu input; 9 a constant (no relocation) whose two
# values land inside g at the same offset: not a pointer; 10 a branch whose target moved with f but that the link did
# not relocate (a hand-written displacement): not explained either.
P = (0x1004, 0x1008, 0x1014, 0x1018)
off = image([bl(0x1000, 0x2000), 0x3004, 0x5000, 0x11111111, 0xe1a00000, 0x4f00, 0x7004, 0x33333333, 0, 0x3008,
             bl(0x1028, 0x2004)],
            [(0x1000, 0x40, 'code'), (0x2000, 0x40, 'f'), (0x3000, 0x40, 'g')], {0x5000: 'end'}, P, (0x1000,))
on = image([bl(0x1000, 0x2100), 0x3204, 0x5400, 0x22222222, 0xe1a00001, 0x5300, 0x7204, 0x44444444, 0x55555555,
            0x3208, bl(0x1028, 0x2104)],
           [(0x1000, 0x40, 'code'), (0x2100, 0x40, 'f'), (0x3200, 0x40, 'g')], {0x5400: 'end'}, P, (0x1000,))
gaps = ([(0x100c, 0x1010)], [(0x100c, 0x1010), (0x101c, 0x1024)])
why, examples = report.explain(off, on, 0x1000, 0x102c, gaps)
assert why == {'call to moved f': 1, 'pointer to moved g': 1, 'pointer to moved end': 2, 'gap contents': 2,
               'unexplained': 5}, why
assert [e.split()[0] for e in examples] == ['0x1010', '0x1018', '0x101c', '0x1024', '0x1028'], examples
# Assembly without a size (a system call's stub): a relocated call counts as moved only to the start of the same name.
# Not: another name, a place behind the start, a linker symbol, or a branch the link did not relocate.
def stub(to, names, linker=None, calls=(0x1000,)):
    img = image([bl(0x1000, to)], [(0x1000, 0x10, 'code')], linker, (), calls)
    img['exact'].update({at: {name} for at, name in names.items()})
    return img
for new, expected in ((stub(0x2100, {0x2100: 'svcA'}), 'call to moved svcA'), (stub(0x2100, {0x2100: 'svcB'}), 'unexplained'),
                      (stub(0x2104, {0x2100: 'svcA'}), 'unexplained'), (stub(0x2100, {}, {0x2100: 'svcA'}), 'unexplained'),
                      (stub(0x2100, {0x2100: 'svcA'}, calls=()), 'unexplained')):
    assert report.explain(stub(0x2000, {0x2000: 'svcA'}), new, 0x1000, 0x1004, ([], []))[0] == {expected: 1}, expected
# A code range between two linker symbols is compared like one between two functions.
assert report.address(dict(syms={}, linker={'__bb_gba_frame_end': 0x3000}), '__bb_gba_frame_end') == 0x3000
# Pointers into a merged string pool: the same text at a new place counts only inside the string input sections of both
# maps and only from a listed function; other text, a non-string table, or an unlisted (core) function never does.
def strings(pool, user='ui_func'):
    img = image([0, 0, 0], [(0x1000, 0x10, user)])
    img['secs'].append((0x8000, len(img['data']), len(pool), '.rodata.str1.4'))
    img['data'] += pool
    return img
def put(img, values):
    for i, v in enumerate(values):
        img['data'] = img['data'][:4 * i] + _struct.pack('<I', v) + img['data'][4 * i + 4:]
    img['relocs'] = {'pointer': {0x1000 + 4 * i for i in range(len(values))}, 'call': set()}
off_s = strings(b'abc\0hello\0')
on_s = strings(b'zz\0abc\0hello\0')
put(off_s, (0x8004, 0x8004, 0x8000)); put(on_s, (0x8007, 0x8003, 0x8008))   # hello moved; abc -> hello; abc -> 'ello'
pools = ([(0x8000, 0x800a)], [(0x8000, 0x800d)])
why, _ = report.explain(off_s, on_s, 0x1000, 0x100c, ([], []), pools, frozenset({'ui_func'}))
assert why == {'pointer to moved string': 1, 'unexplained': 2}, why
why, _ = report.explain(off_s, on_s, 0x1000, 0x100c, ([], []), pools, frozenset())   # a core function: never excused
assert why == {'unexplained': 3}, why
off_t = strings(b'rtt=auto\0'); on_t = strings(b'xx\0rtt=auto\0')
put(off_t, (0x8004,)); put(on_t, (0x8007,))
assert report.explain(off_t, on_t, 0x1000, 0x1004, ([], []), ([(0x8000, 0x8009)], [(0x8000, 0x800c)]),
                      frozenset({'ui_func'}))[0] == {'pointer to moved string': 1}   # a tail merged into a longer string
# A relocated pointer in PS1 code retargeted from one binary table to another whose first bytes are
# "\x01\0" (equal as C strings): outside the string sections, and from core code, so unexplained.
off_b = strings(b'\x01\0\x07\x08', 'ps1_func'); on_b = strings(b'\x01\0\x09\x0a\x01\0\x0b\x0c', 'ps1_func')
off_b['secs'][-1] = off_b['secs'][-1][:3] + ('.rodata',); on_b['secs'][-1] = on_b['secs'][-1][:3] + ('.rodata',)
put(off_b, (0x8000,)); put(on_b, (0x8004,))
for allowed in (frozenset(), frozenset({'ps1_func'})):
    assert report.explain(off_b, on_b, 0x1000, 0x1004, ([], []), ([], []), allowed)[0] == {'unexplained': 1}
# Heap bounds: only an offset at or below a moved heap-bound symbol counts, never one past a window marker.
off_h = image([0x4f00, 0x9100], [], {0x5000: 'end', 0x9000: '__bb_window_frontend_used'}, (0x1000, 0x1004))
on_h = image([0x5300, 0x9338], [], {0x5400: 'end', 0x9238: '__bb_window_frontend_used'}, (0x1000, 0x1004))
assert report.explain(off_h, on_h, 0x1000, 0x1008, ([], []))[0] == {'pointer to moved end': 1, 'unexplained': 1}
print('core-blob: layout report explains gap contents, moved callees, pointers and strings, and nothing else')

# The image link's map checks: archive members, and the app symbols the image takes (both row shapes of ld's table).
MAP = """Archive member included to satisfy reference by file (symbol)

/opt/devkitpro/devkitARM/arm-none-eabi/lib/armv6k/fpu/libc.a(libc_a-mbstowcs.o)
                              /work/build/systems/gb/gb_core_blob.o (mbstowcs)

Discarded input sections
 .text  0x0 0x0 /opt/x/libc.a(libc_a-other.o)

Cross Reference Table

Symbol                                            File
memcpy                                            /work/build/systems/gb/blob/imports.elf
                                                  /work/build/systems/gb/gb_core_blob.o
unused_import                                     /work/build/systems/gb/blob/imports.elf
own_function                                      /work/build/systems/gb/gb_core_blob.o
                                                  /work/build/systems/gb/blob/blob_header.o
_ZN9a_very_long_symbol_name_that_does_not_fit_the_column_at_all6methodEv
                                                  /work/build/systems/gb/blob/imports.elf
                                                  /work/build/systems/gb/gb_core_blob.o
"""
assert loadable.archive_members(MAP) == {('libc.a', 'libc_a-mbstowcs.o')}
assert loadable.cref_imports(MAP) == {'memcpy', '_ZN9a_very_long_symbol_name_that_does_not_fit_the_column_at_all6methodEv'}
# The image's CRC: written with the field counted as zero, and the reader's CRC is zlib's.
import zlib
header = bytearray(loadable.HEADER_BYTES)
_struct.pack_into('<I', header, 8, loadable.HEADER_BYTES)
sealed = loadable.seal(bytearray(header + bytes(range(256)) * 4))
crc = _struct.unpack_from('<I', sealed, loadable.CRC_AT)[0]
assert crc == zlib.crc32(sealed[:loadable.CRC_AT] + bytes(4) + sealed[loadable.CRC_AT + 4:])
assert loadable.seal(bytearray(sealed)) == sealed
print('core-blob: map parsing (members, both cross-reference row shapes) and the image seal pass')

# The session-state slot of a loadable core (system-linker.py): an INFO overlay at the end of the core's arena slot,
# size-checked, inserted only if requested, with one slot beyond all loadable images.
linker = module('system_linker', 'system-linker.py')
base = 'before\n    .sys.unclaimed __bb_image_end (INFO) : { }\nafter\n'
assert linker.session_state(base, []) == base and linker.session_state(base, [('gb', 0x7b000, 0)]) == base
placed = linker.session_state(base, [('gb', 0x7b000, 0x4000)])
assert '.bb_session.gb ALIGN(ndrc_bss, 0x1000) + 0x7b000 (INFO)' in placed and '*(.bb_session.bss .bb_session.bss.*)' in placed
assert 'ASSERT(SIZEOF(.bb_session.gb) <= 0x4000' in placed and placed.index('.bb_session.gb') < placed.index('.sys.unclaimed')
multi = linker.session_state(base, [('gb', 0x7b000, 0x4000), ('nes', 0xfb000, 0x2000)])
assert '.bb_session.shared ALIGN(ndrc_bss, 0x1000) + 0xfb000 (INFO)' in multi
assert 'ASSERT(SIZEOF(.bb_session.shared) <= 0x4000' in multi
assert multi.count('*(.bb_session.bss .bb_session.bss.*)') == 1
all_three = linker.session_state(base, [('gb', 0x7b000, 0x4000), ('nes', 0xfb000, 0x2000),
                                        ('snes', 0x3fb000, 0x4000)])
assert '.bb_session.shared ALIGN(ndrc_bss, 0x1000) + 0x3fb000 (INFO)' in all_three
assert all_three.count('*(.bb_session.bss .bb_session.bss.*)') == 1
print('core-blob: the session-state overlay fits after every enabled core image')
