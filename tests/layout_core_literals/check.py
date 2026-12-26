#!/usr/bin/env python3
"""core_literals: an accepted core function's data-address literals bound to the image's measured displacements.
Passes: the data sections moved by whole pages, each section header and every start and end marker of its core blocks agree, and every
listed slot is its recorded word + its section's displacement, with its recorded ABS32 relocation (resolved by symbol
index to its real section index), landing on its recorded target: a named symbol whole inside the section, the one
object covering it, or an unnamed constant's bytes; every bound name keeps its recorded definitions in the core's own blocks (core-first.ld's markers: core constants,
tables, strings, data and both .bss blocks; not the libraries' gaps) by section, offset and size; absolute by value.
Each attack fails on its own (reviews of d1fdd375 and 2ea75a11):
  - every slot redirected into another buffer under same-name aliases (duplicate-targets);
  - a definition of a bound name added anywhere (duplicate-name-only), also as an absolute symbol, or an unbound
    one moved by four bytes, resized or removed (each definition is recorded by section, offset and size);
  - a relocation retargeted to .text, to another named symbol, or to a .text symbol merely NAMED .bss (wrong-reloc);
  - the target moved to another section, or a named symbol starting or ending outside its section (wrong-shndx);
  - an alias over a target; an unnamed constant changed or covered;
  - a section shift that is not whole pages, or region boundaries that did not move with it;
  - a function in the reference but not in the reviewed opt-in list (or the reverse);
and any changed word that is not a listed slot (an opcode, the pinned helper call) still changes the fingerprint."""
import hashlib
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
from unittest.mock import patch

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/layout'))
import core_literals
from core_literals import R_ARM_ABS32, R_ARM_CALL, STT_FUNC, STT_SECTION

BASE = 0x169ca4
TEXT, RODATA, STRINGS, BSS, DATA = 1, 3, 4, 25, 15
SECS = {'.text': (TEXT, 0x100000, 0x370000), '.rodata': (RODATA, 0x471000, 0x29400),
        '.rodata.core_strings': (STRINGS, 0x49c400, 0x7800), '.data': (DATA, 0x4f0000, 0x26000),
        '.bss': (BSS, 0x517000, 0xd2b52c)}
# the core's blocks as core-first.ld places them; the libraries' gaps 0x47f000..0x48245c and 0x600000..0x602058
MARKERS = {'__psx3d_core_rodata_start': (0x471df8, RODATA), '__psx3d_core_rodata_plain_end': (0x47f000, RODATA),
           '__psx3d_core_tables_start': (0x48245c, RODATA), '__psx3d_core_tables_end': (0x49a000, RODATA),
           '__psx3d_core_strings_start': (0x49c400, STRINGS), '__psx3d_core_rodata_end': (0x4a3c00, STRINGS),
           '__psx3d_core_data_start': (0x4f01c0, DATA), '__psx3d_core_data_end': (0x5054ec, DATA),
           '__psx3d_core_bss_start': (0x5174a0, BSS), '__psx3d_core_bss_plain_end': (0x600000, BSS),
           '__psx3d_core_bss2_start': (0x602058, BSS), '__psx3d_core_bss_end': (0x10f4ac8, BSS)}
def bounds(section):
    return {m: MARKERS[m][0] for m in core_literals.BOUNDARIES[section]}
entry = {'sections': {'.bss': {'address': 0x517000, 'boundaries': bounds('.bss')},
                      '.rodata': {'address': 0x471000, 'boundaries': bounds('.rodata')}},
         'slots': [
             {'offset': 8, 'section': '.bss', 'reloc': '.bss', 'symbol': 'cell_rows', 'addend': 0, 'size': 128,
              'definitions': [['.bss', 0x10e35ac - 0x517000, 128]], 'word': 0x10e35ac},
             {'offset': 12, 'section': '.bss', 'reloc': '.bss', 'symbol': 'active', 'addend': 28, 'size': 8192,
              'definitions': [['.bss', 0x10e15ac - 0x517000, 8192], ['.bss', 0x10e0000 - 0x517000, 64]], 'word': 0x10e15c8},
             {'offset': 16, 'section': '.bss', 'reloc': 'psxRegs', 'addend': 0,
              'definitions': [['.bss', 0x5174f0 - 0x517000, 0x200]], 'word': 0x5174f0},
             {'offset': 20, 'section': '.rodata', 'reloc': '.rodata', 'bytes': '2105050505', 'word': 0x482a0e},
         ]}
# (name, value, size, type, section index); the first four are the section symbols relocations point at
OBJECTS = [('', 0, 0, STT_SECTION, TEXT), ('', 0x471000, 0, STT_SECTION, RODATA), ('', 0x517000, 0, STT_SECTION, BSS),
           ('', 0x4f0000, 0, STT_SECTION, DATA),
           ('cell_rows', 0x10e35ac, 128, 1, BSS), ('active', 0x10e15ac, 8192, 1, BSS), ('active', 0x10e0000, 64, 1, BSS),
           ('dynarec_local', 0x5174a0, 0x1000, 1, BSS), ('psxRegs', 0x5174f0, 0x200, 1, BSS),
           ('packets', 0x1140000, 0x40000, 1, BSS), ('CSWTCH.1577', 0x482ad4, 12, 1, RODATA),
           # a frontend static sharing a bound name, outside the core's own data, then the core block markers
           ('active', 0x1f00000, 64, 1, BSS)] + [(m, v, 0, 0, x) for m, (v, x) in MARKERS.items()]
SEC_SYMBOL = {'.text': 0, '.rodata': 1, '.bss': 2, '.data': 3}
accepted = [0xe92d4ff0, 0xeb0c1605, 0x10e35ac, 0x10e15c8, 0x5174f0, 0x482a0e, 0xe8bd8ff0]
fingerprint = hashlib.sha256(b''.join(w.to_bytes(4, 'little') for w in accepted)).hexdigest()
RELOCS = {BASE + 8: (R_ARM_ABS32, 2), BASE + 12: (R_ARM_ABS32, 2), BASE + 16: (R_ARM_ABS32, 8), BASE + 20: (R_ARM_ABS32, 1)}


def world(shift, extra=(), replace=None, constant=b'\x21\x05\x05\x05\x05', rodata_shift=None, bss_size=None):
    rshift = shift if rodata_shift is None else rodata_shift
    rows = []
    for i, (n, v, s, k, x) in enumerate(OBJECTS):
        moved = v + (rshift if x in (RODATA, STRINGS) else shift if x in (BSS, DATA) else 0)
        rows.append((replace or {}).get(i, (n, moved, s, k, x)))
    secs = {n: (i, a + (rshift if n.startswith('.rodata') else shift if n in ('.bss', '.data') else 0), z) for n, (i, a, z) in SECS.items()}
    regions = core_literals.core_regions(secs, rows + list(extra))
    if bss_size is not None:   # a short .bss header alone (the core's blocks as built)
        secs['.bss'] = (secs['.bss'][0], secs['.bss'][1], bss_size)
    view = core_literals.View(secs, rows + list(extra), lambda addr, n: {0x482a0e + rshift: constant}.get(addr, b'')[:n],
                              regions)
    return view, {'.bss': shift, '.rodata': rshift}


def code(words):
    return b''.join(w.to_bytes(4, 'little') for w in words)


def check(words, shift=0x2000, relocs=None, **kw):
    view, shifts = world(shift, **kw)
    out = core_literals.restore('take_rect', code(words), BASE, entry, shifts, relocs or RELOCS, view)
    return hashlib.sha256(out).hexdigest() == fingerprint


def fails(message, call):
    try:
        call()
    except ValueError as error:
        assert message in str(error), error
        return
    raise AssertionError('passed: ' + message)


moved = [accepted[0], accepted[1], *(w + 0x2000 for w in accepted[2:6]), accepted[6]]
assert check(accepted, shift=0)                    # the trunk build itself
assert check(moved)                                # data moved two pages, the function did not
assert not check([accepted[0] ^ 1] + moved[1:])    # an opcode changed
assert not check(moved[:1] + [0xeb0c1e05] + moved[2:])   # the call to the pinned atlas helper changed

# duplicate-targets: aliases inside packets, every slot redirected there by +0x66000
redirect = [accepted[0], accepted[1], *(w + 0x66000 for w in accepted[2:6]), accepted[6]]
fails('not its recorded', lambda: check(redirect, shift=0, extra=[('cell_rows', 0x10e35ac + 0x66000, 128, 1, BSS)]))
# duplicate-name-only: a second definition of a bound name anywhere (no literal points at it); also a named one
fails('the definitions of cell_rows are', lambda: check(moved, extra=[('cell_rows', 0x700000, 128, 1, BSS)]))
fails('the definitions of active are', lambda: check(moved, extra=[('active', 0x710000, 8, 1, BSS)]))
fails('the definitions of psxRegs are', lambda: check(moved, extra=[('psxRegs', 0x10f0000, 0x200, 1, BSS)]))
# absolute-duplicate: cell_rows once more as an absolute symbol (SHN_ABS); active-moved: an unbound definition of a
# bound name moved by four bytes (count, section and size unchanged); an unbound one resized; one removed
fails('the definitions of cell_rows are', lambda: check(moved, extra=[('cell_rows', 0x10e55ac, 128, 1, 0xfff1)]))
fails('the definitions of active are', lambda: check(moved, replace={6: ('active', 0x10e2000 + 4, 64, 1, BSS)}))
fails('the definitions of active are', lambda: check(moved, replace={6: ('active', 0x10e2000, 65, 1, BSS)}))
fails('the definitions of active are', lambda: check(moved, replace={6: ('other', 0x10e2000, 64, 1, BSS)}))
# frontend-moved: a frontend static named active, outside the core's own data, moves or resizes with frontend changes
assert check(moved, replace={11: ('active', 0x1f02000 + 8, 64, 1, BSS)})
assert check(moved, replace={11: ('active', 0x1f02000, 72, 1, BSS)})
# ...but a new definition of a bound name that starts inside the core's own data still fails, in every core block:
# the second .bss block, the first, the core constants, the core tables and the core strings section
for at, x in ((0x10f2000, BSS), (0x5184a0 + 0x2000, BSS), (0x472000 + 0x2000, RODATA), (0x483000 + 0x2000, RODATA),
              (0x49c800 + 0x2000, STRINGS)):
    fails('the definitions of active are', lambda: check(moved, extra=[('active', at, 4, 1, x)]))
# the libraries' gaps between the core's blocks are not core: a definition there is not pinned
assert check(moved, extra=[('active', 0x600100 + 0x2000, 4, 1, BSS)])
assert check(moved, extra=[('active', 0x480000 + 0x2000, 4, 1, RODATA)])
# the block markers themselves: each defined once and inside its section
fails('defined [2, 1] times', lambda: check(moved, extra=[('__psx3d_core_strings_start', 0x49c400, 0, 0, STRINGS)]))
fails('is not inside .rodata.core_strings', lambda: check(moved, replace={
    len(OBJECTS) - 7: ('__psx3d_core_rodata_end', 0x4a4000 + 0x2000, 0, 0, STRINGS)}))
# wrong-reloc: to .text's section symbol; to another named symbol; to a .text symbol merely named ".bss"; none at all
fails('not an ABS32 relocation against .bss', lambda: check(moved, relocs={**RELOCS, BASE + 8: (R_ARM_ABS32, 0)}))
fails('not an ABS32 relocation against psxRegs', lambda: check(moved, relocs={**RELOCS, BASE + 16: (R_ARM_ABS32, 7)}))
fake = len(OBJECTS)
fails('not an ABS32 relocation against .bss', lambda: check(moved, extra=[('.bss', 0x100000, 0, STT_SECTION, TEXT)],
                                                              relocs={**RELOCS, BASE + 8: (R_ARM_ABS32, fake)}))
fails('not an ABS32 relocation against .bss', lambda: check(moved, extra=[('.bss', 0x100000, 0, 0, BSS)],
                                                              relocs={**RELOCS, BASE + 8: (R_ARM_ABS32, fake)}))
fails('not an ABS32 relocation against .bss', lambda: check(moved, relocs={k: v for k, v in RELOCS.items() if k != BASE + 8}))
# wrong-shndx: cell_rows or psxRegs in .data; a named symbol starting before or reaching past its section
fails("the definitions of cell_rows are [], not", lambda: check(moved, replace={4: ('cell_rows', 0x10e55ac, 128, 1, DATA)}))
fails('not an ABS32 relocation against psxRegs', lambda: check(moved, replace={8: ('psxRegs', 0x5194f0, 0x200, 1, DATA)}))
def named_only(**kw):   # the psxRegs slot alone: an oversized psxRegs would also cover the other slots' targets
    view, shifts = world(0x2000, **kw)
    only = dict(entry, slots=[entry['slots'][2]])
    core_literals.restore('take_rect', code(moved), BASE, only, shifts, RELOCS, view)
fails('the definitions of psxRegs are', lambda: named_only(replace={8: ('psxRegs', 0x5194f0, 0xd2b52c, 1, BSS)}))   # resized
# the same psxRegs record, but .bss now ends inside it: the named symbol no longer lies whole inside its section
fails('not +0 inside .bss', lambda: named_only(bss_size=0x5f0))
# an alias over a section-relative target; the unnamed constant changed or covered
fails('2 symbols at the literal target', lambda: check(moved, extra=[('cell_rows2', 0x10e55ac, 128, 1, BSS)]))
fails('unnamed constant', lambda: check(moved, constant=b'\x21\x05\x05\x05\x06'))
fails('unnamed constant', lambda: check(moved, extra=[('table', 0x482a0e + 0x2000, 16, 1, RODATA)]))
# a slot pointing elsewhere in the right object; a section moved by its own, different shift
fails('not its recorded', lambda: check(moved[:2] + [moved[2] + 4] + moved[3:]))
fails('displacement 0x3000', lambda: check(moved, rodata_shift=0x3000))

# the displacements: whole pages per section, measured from the headers, the region boundaries moved by them
secs = {'.bss': (25, 0x517000 + 0x2000, 0), '.rodata': (3, 0x471000 + 0x2000, 0)}
syms = [(m, v + 0x2000, 0, x) for m, (v, x) in MARKERS.items()]
assert core_literals.displacements(entry, secs, syms) == {'.bss': 0x2000, '.rodata': 0x2000}
fails('not a whole number of pages', lambda: core_literals.displacements(entry, dict(secs, **{'.bss': (25, 0x517010, 0)}), syms))
def marker_at(name, value):
    return [(m, value if m == name else v, s, x) for m, v, s, x in syms]
fails('not by the .rodata displacement', lambda: core_literals.displacements(entry, secs, marker_at('__psx3d_core_rodata_start', 0x471df8)))
# the ends move with the section too: a core block that grew or shrank by a word fails
fails('__psx3d_core_bss_end moved', lambda: core_literals.displacements(entry, secs, marker_at('__psx3d_core_bss_end', 0x10f4ac8 + 0x2004)))
fails('__psx3d_core_tables_end moved', lambda: core_literals.displacements(entry, secs, marker_at('__psx3d_core_tables_end', 0x49a000 + 0x1ffc)))
# a recorded entry must list every start and end marker of the section's core blocks
short = dict(entry, sections=dict(entry['sections'], **{'.bss': {'address': 0x517000, 'boundaries': {'__psx3d_core_bss_start': 0x5174a0}}}))
fails('not the core markers', lambda: core_literals.displacements(short, secs, syms))

# the reviewed opt-in list and the reference list the same functions, each with its evidence
real = json.loads(core_literals.REFERENCE.read_text())
assert set(real['functions']) == set(core_literals.OPTED_IN) and all(core_literals.OPTED_IN.values())
core_literals.load()

CALLER, CALL_OFFSET, TRUNK_TARGET = 0x10ea0c, 0x440, 0x35adbc
CALL_SITE = CALLER + CALL_OFFSET
CALL_NAME = '__wrap_Apply_Hacks_Cdrom'
MENU_TEXT, MENU_START = 26, 0x480000
CALL_SECS = {**SECS, '.bb_menu.text': (MENU_TEXT, MENU_START, 0x4000)}
CALL_SLOT, = real['functions']['CheckCdrom']['slots']


def bl(target):
    return 0xeb000000 | (((target - CALL_SITE - 8) // 4) & 0xffffff)


def caller(word):
    return code([0xe92d4ff0] + [0xe1a00000] * (CALL_OFFSET // 4 - 1) + [word]
                + [0xe1a00000] * (530 - CALL_OFFSET // 4))


recorded_code = caller(bl(TRUNK_TARGET))
call_fingerprint = hashlib.sha256(recorded_code).hexdigest()
call_reference = {'CheckCdrom': dict(real['functions']['CheckCdrom'], fingerprint=call_fingerprint)}
assert CALL_SLOT == {'kind': 'call', 'offset': CALL_OFFSET, 'symbol': CALL_NAME, 'word': bl(TRUNK_TARGET)}
# The skipped fill walker binds its one late helper by name, and its reference belongs to the accepted record.
SKIP = real['functions']['do_cmd_list_skip']
assert [(s['kind'], s['offset'], s['symbol']) for s in SKIP['slots']] == [('call', 0x3a8, 'frameskip_small_fill')]
records = json.loads((core_literals.REFERENCE.parent / 'history/accepted-changes.json').read_text())['functions']
assert all(entry['fingerprint'] == records[name]['new']['fingerprint'] for name, entry in real['functions'].items())


def check_call(target=TRUNK_TARGET, section=TEXT, word=None, reloc=(R_ARM_CALL, len(OBJECTS)),
               symbol=CALL_NAME, kind=STT_FUNC, extra=(), fingerprint=call_fingerprint, change_other_word=False):
    row = (symbol, target, 28, kind, section)
    image = SimpleNamespace(sections=CALL_SECS, symbols=OBJECTS + [row, *extra], executable={TEXT, MENU_TEXT},
                            relocs={CALL_SITE: reloc})
    raw = caller(bl(target) if word is None else word)
    if change_other_word:
        raw = code([0xe92d4ff1]) + raw[4:]
    elf = {'secs': [(CALLER, 0, len(raw), '.text')], 'data': raw}
    with patch.object(core_literals, 'Elf', return_value=image):
        return core_literals.accepted_bytes('CheckCdrom', elf, 'fixture.elf', CALLER, len(raw), fingerprint,
                                            call_reference)


gap_target = MENU_START + 0x484
def rewind_hook(wrapped, wrong=False):
    start = CALL_SITE - 0x13c
    def image(use_wrapper, bad=False):
        target = '__wrap_pica_readback_all' if use_wrapper else 'pica_readback_all'
        symbols = OBJECTS + [('GPUfreeze', start, 0x220, STT_FUNC, TEXT), (target, TRUNK_TARGET, 28, STT_FUNC, TEXT)]
        elf = SimpleNamespace(sections=SECS, symbols=symbols, executable={TEXT},
                              relocs={CALL_SITE: (R_ARM_CALL, len(OBJECTS) + 1)})
        raw = dict(syms={name: [addr] for name, addr, *_ in symbols},
                   secs=[(CALL_SITE, 0, 4, '.text')], data=code([bl(TRUNK_TARGET + (4 if bad else 0))]))
        return elf, raw
    before, base = image(wrapped, wrong)
    after, new = image(True)
    with patch.object(core_literals, 'Elf', side_effect=[before, after]):
        return core_literals.rewind_readback_call('base', 'new', base, new)


for wrapped in (False, True):
    assert rewind_hook(wrapped) == CALL_SITE
    fails('ARM BL targets', lambda: rewind_hook(wrapped, True))


assert check_call() == recorded_code
assert check_call(TRUNK_TARGET + 0x484) == recorded_code   # menu gap packed inside output .text, as on trunk
assert check_call(gap_target, MENU_TEXT) == recorded_code  # or in a dedicated executable section
assert check_call(CALLER - 0x100) == recorded_code         # negative BL displacement
assert check_call(gap_target, MENU_TEXT, fingerprint='other') == caller(bl(gap_target))
assert hashlib.sha256(check_call(gap_target, MENU_TEXT, change_other_word=True)).hexdigest() != call_fingerprint
for opcode in (0xea, 0xfa, 0x0b):
    fails('not an ARM BL', lambda: check_call(word=(opcode << 24) | (bl(TRUNK_TARGET) & 0xffffff)))
fails('not an R_ARM_CALL', lambda: check_call(reloc=(R_ARM_ABS32, len(OBJECTS))))
fails('not an R_ARM_CALL', lambda: check_call(reloc=None))
fails('not an R_ARM_CALL', lambda: check_call(symbol='another_function'))
fails('not an R_ARM_CALL', lambda: check_call(kind=STT_SECTION))
fails('zero addend', lambda: check_call(word=bl(TRUNK_TARGET + 4)))
fails('ARM BL targets', lambda: check_call(gap_target, MENU_TEXT, word=bl(TRUNK_TARGET)))
fails('exactly one definition', lambda: check_call(extra=[(CALL_NAME, gap_target, 28, STT_FUNC, MENU_TEXT)]))
fails('exactly one definition', lambda: check_call(extra=[(CALL_NAME, TRUNK_TARGET, 0, 0, 0xfff1)]))
fails('exactly one definition', lambda: check_call(section=0))
fails('outside an executable section', lambda: check_call(SECS['.bss'][1], BSS))
fails('outside an executable section', lambda: check_call(MENU_START + 0x3ffc, MENU_TEXT))

with tempfile.TemporaryDirectory() as tmp:
    extra = dict(real, functions=dict(real['functions'], putquadrgb24=real['functions']['take_rect']))
    path = Path(tmp) / 'reference.json'
    path.write_text(json.dumps(extra))
    fails('the reviewed opt-in list', lambda: core_literals.load(path))
    extra = dict(real, functions={**real['functions'], 'CheckCdrom': dict(real['functions']['CheckCdrom'], slots=[])})
    path.write_text(json.dumps(extra))
    fails('call slots differ from the reviewed opt-in list', lambda: core_literals.load(path))
print('core literal binding: per-section page displacements, ABS32 relocations by symbol and section index, recorded '
      'definitions in every core block, start and end markers, symbols whole inside their section; aliases, retargets, renamed sections, moved or '
      'oversized symbols, changed constants, opt-in sidecars refused PASS')
print('core call binding: reviewed ARM BL follows a unique executable function entry; other words and wrong targets fail PASS')
