"""Bind reviewed relocation slots in accepted core functions to their targets in the image.

A core function's literal pool holds absolute addresses of its data. When frontend code grows past a page, the data
sections move by whole 4 KiB pages (a 16 KiB four-way L1 keeps every set index) and those words change while the
function does not. For a function in OPTED_IN (a reviewed list, each with its evidence; core-literal-reference.json
must list exactly these) and only for its exact accepted fingerprint:
  - each data section's displacement comes from the section headers: NEW's start minus the recorded trunk start; it
    must be a whole number of pages, and every start and end marker of the core's blocks in that section (linker-script
    symbols, not the objects checked) must have moved by exactly as much;
  - every listed slot must equal its recorded word + its section's displacement and carry an R_ARM_ABS32 relocation
    whose symbol, taken by index from the symbol table, is the recorded one: the section's own symbol (by section
    index, never by name) or the named symbol, defined in that section and lying whole inside it. A section-relative
    target lies in exactly one sized symbol (the recorded object at the recorded offset, whole inside the section) or,
    for an unnamed constant, in no symbol and holds the recorded bytes. Every bound name keeps exactly its recorded
    definitions inside the core's own blocks (CORE_REGIONS, as core-first.ld places them, core strings included and the
    libraries' gaps excluded) and as absolute symbols, each by section, offset in it and size
    (an absolute one by value): a definition added, removed, moved or resized there fails. Definitions outside the
    core (frontend statics that share a name) move with frontend changes; they cannot change what a slot points to,
    because the relocation symbol is taken by index and the target must be the one recorded object at the word.
  - each reviewed call slot must be an ARM BL with an R_ARM_CALL relocation against the unique definition of its
    named function in executable code. The decoded branch must land at that function's entry (zero addend).
The slots then count as their recorded words and the function must hash to its exact accepted fingerprint: every
other word (opcodes, branches, unlisted literals) is compared byte for byte.
"""
import json
from pathlib import Path
import struct

import compare

PAGE = 0x1000
REFERENCE = Path(__file__).with_name('core-literal-reference.json')
DATA = ('.rodata', '.data', '.bss')
# The core's own data, exactly as build/3ds/core-first.ld places it: each (output section, start marker, end marker)
# encloses only the core archive's input sections. The libraries' data between the core's blocks (the .rodata gap
# after __psx3d_core_rodata_plain_end, the .bss gap after __psx3d_core_bss_plain_end) is not core. Definitions of a
# bound name inside these ranges are pinned exactly; frontend and library definitions move with their own changes and
# cannot change what a slot points to.
CORE_REGIONS = (
    ('.rodata', '__psx3d_core_rodata_start', '__psx3d_core_rodata_plain_end'),
    ('.rodata', '__psx3d_core_tables_start', '__psx3d_core_tables_end'),
    ('.rodata.core_strings', '__psx3d_core_strings_start', '__psx3d_core_rodata_end'),
    ('.data', '__psx3d_core_data_start', '__psx3d_core_data_end'),
    ('.bss', '__psx3d_core_bss_start', '__psx3d_core_bss_plain_end'),
    ('.bss', '__psx3d_core_bss2_start', '__psx3d_core_bss_end'),
)
# Every start and end marker of the core's blocks in a section: all must move with the section, so a core block can
# neither shift inside it nor change size.
BOUNDARIES = {name: tuple(m for section, lo, hi in CORE_REGIONS if section == name for m in (lo, hi))
              for name, _, _ in CORE_REGIONS}
# The reviewed opt-in list: the reference lists exactly these functions, with evidence here for each layout change.
OPTED_IN = {
    'psxReset': 'The BIOS selector replaces the single memory-reset call before guest execution.',
    'take_rect': 'PlayStation atlas refill (accepted 2026-11-20); its 14 BSS literals moved +0x2000 with frontend '
                 'growth while the code stayed identical. Three calls also follow their atlas helpers when the '
                 'linker repacks them into different text gaps.',
    'c2op_assemble': 'PlayStation GTE dynarec assembly (accepted with trunk 4794048a); its 8 data literals (7 BSS, one '
                     'core constant table) move with the data sections while the code stays identical; covered by the '
                     'same Old A/B/A on the first feature that moves them.',
    'CheckCdrom': 'The accepted disc cadence change (1d979f564) changes only the BL at +0x440. It calls '
                  '__wrap_Apply_Hacks_Cdrom, whose BB_MENU_CODE input section is packed into gaps in .text.',
    'do_cmd_list_skip': 'The small off-screen fill on skipped frames calls frameskip_small_fill in late code, which '
                        'moves whenever cold code before it changes size; every other word stays exact.',
}
# Only these calls may be restored. The recorder also uses this list to keep other relocations out of call entries.
REVIEWED_CALLS = {
    'psxReset': {0xc: '__wrap_psxMemReset'},
    'CheckCdrom': {0x440: '__wrap_Apply_Hacks_Cdrom'},
    'do_cmd_list_skip': {0x3a8: 'frameskip_small_fill'},
    'take_rect': {0x2a4: 'ps1_atlas_window_u32', 0x35c: 'ps1_atlas_fill_u64_rect',
                  0x3b4: 'ps1_atlas_window_u64'},
}


def load(path=REFERENCE):
    functions = json.loads(Path(path).read_text())['functions']
    if set(functions) != set(OPTED_IN):
        raise ValueError(f'core literal reference lists {sorted(functions)}, the reviewed opt-in list {sorted(OPTED_IN)}')
    for name, entry in functions.items():
        calls = [(slot['offset'], slot['symbol']) for slot in entry['slots'] if slot.get('kind') == 'call']
        if sorted(calls) != sorted(REVIEWED_CALLS.get(name, {}).items()):
            raise ValueError(f'{name}: call slots differ from the reviewed opt-in list')
    return functions


class Elf:
    """The tables the checks read, parsed from the ELF itself (never from readelf's printed names): section headers,
    the symbol table (name, value, size, type, section index) and .rel.text (offset, type, symbol index)."""
    SH, SYM, REL = struct.Struct('<10I'), struct.Struct('<IIIBBH'), struct.Struct('<II')

    def __init__(self, path):
        data = Path(path).read_bytes()
        shoff, = struct.unpack_from('<I', data, 32)
        count, names = struct.unpack_from('<HH', data, 48)
        heads = [self.SH.unpack_from(data, shoff + 40 * i) for i in range(count)]
        def text(table, at):
            start = heads[table][4] + at
            return data[start:data.index(0, start)].decode()
        self.sections = {text(names, h[0]): (i, h[3], h[5]) for i, h in enumerate(heads)}   # name: (index, addr, size)
        self.executable = {i for i, h in enumerate(heads) if h[2] & 4}                      # SHF_EXECINSTR
        symtab_index, symtab = next((i, h) for i, h in enumerate(heads) if h[1] == 2)       # SHT_SYMTAB
        self.symbols = []   # (name, value, size, type, section index)
        for at in range(symtab[4], symtab[4] + symtab[5], 16):
            name, value, size, info, _, shndx = self.SYM.unpack_from(data, at)
            self.symbols.append((text(symtab[6], name), value, size, info & 15, shndx))
        self.relocs = {}    # address: (type, symbol index)
        rel = self.sections.get('.rel.text')
        if rel:
            head = heads[rel[0]]
            if head[1] != 9 or head[6] != symtab_index or head[7] != self.sections['.text'][0]:  # SHT_REL, link, info
                raise ValueError('.rel.text does not describe .text relocations against the symbol table')
            for at in range(head[4], head[4] + head[5], 8):
                offset, info = self.REL.unpack_from(data, at)
                self.relocs[offset] = None if offset in self.relocs else (info & 255, info >> 8)


R_ARM_ABS32, R_ARM_CALL = 2, 28
STT_FUNC, STT_SECTION = 2, 3


def sections(elf_path):
    """{name: (index, address, size)} from the section headers (NOBITS too)."""
    return Elf(elf_path).sections


def symbols(elf_path):
    """[(name, address, size, section index or None)] of every symbol."""
    return [(n, v, s, x if 0 < x < 0xff00 else None) for n, v, s, _, x in Elf(elf_path).symbols]


def core_regions(secs, syms):
    """{section index: [(start, end), ...]} of the core's own blocks (CORE_REGIONS), from the linker-script markers;
    each marker must be defined once, inside its section (an end may equal the section's end), with start <= end."""
    values = {}
    for n, v, _, _, _ in syms:
        values.setdefault(n, []).append(v)
    out = {}
    for name, start, end in CORE_REGIONS:
        if name not in secs:
            raise ValueError(f'no {name} section for the core region {start}..{end}')
        index, lo, size = secs[name]
        found = [values.get(start, []), values.get(end, [])]
        if any(len(v) != 1 for v in found):
            raise ValueError(f'core region markers {start}, {end} are defined {[len(v) for v in found]} times, not once')
        (a,), (b,) = found
        if not lo <= a <= b <= lo + size:
            raise ValueError(f'core region {start}..{end} ({a:#x}..{b:#x}) is not inside {name}')
        out.setdefault(index, []).append((a, b))
    return out


def displacements(entry, secs, syms):
    """{section: displacement} for the sections this entry's slots use, from the section headers, each checked against
    the core region boundaries the linker script defines in it."""
    out = {}
    for name, recorded in entry['sections'].items():
        if name not in secs:
            raise ValueError(f'no {name} section')
        shift = secs[name][1] - recorded['address']
        if shift % PAGE:
            raise ValueError(f'{name} moved by {shift:#x}, not a whole number of pages')
        if sorted(recorded['boundaries']) != sorted(BOUNDARIES.get(name, ())):
            raise ValueError(f'{name}: recorded boundaries {sorted(recorded["boundaries"])}, not the core markers '
                             f'{sorted(BOUNDARIES.get(name, ()))}')
        for boundary, address in recorded['boundaries'].items():
            found = [v for n, v, _, _ in syms if n == boundary]
            if found != [address + shift]:
                raise ValueError(f'{boundary} moved to {found}, not by the {name} displacement {shift:#x}')
        out[name] = shift
    return out


class View:
    """What the checks read of one image: symbols by index and by name, the sized symbols over an address, section
    headers (identity is a section index, never a name)."""
    def __init__(self, secs, syms, read, regions=None, executable=()):
        self.secs, self.read, self.syms = secs, read, syms   # syms: [(name, value, size, type, section index)]
        self.regions = regions if regions is not None else core_regions(secs, syms)   # {section index: [(lo, hi)]}
        self.executable = executable

    def symbol(self, index):
        return self.syms[index] if 0 <= index < len(self.syms) else None

    def definitions(self, name):
        return [row for row in self.syms if row[0] == name and row[3] != STT_SECTION and row[4] != 0]

    def defined_as(self, name):
        """Every definition of name, as [section, offset in it, size] (an absolute one: ["ABS", value, size]), sorted:
        the same in two builds whose sections moved by whole pages."""
        names = {i: n for n, (i, _, _) in self.secs.items()}
        rows = []
        for n, value, size, kind, at in self.syms:
            if n != name or kind == STT_SECTION or at == 0:
                continue
            if at == 0xfff1:   # SHN_ABS: anywhere
                rows.append(['ABS', value, size])
            elif not (0 < at < 0xff00 and at in names):
                rows.append(['?', value, size])
            elif any(lo <= value < hi for lo, hi in self.regions.get(at, ())):   # in one of the core's own blocks
                rows.append([names[at], value - self.secs[names[at]][1], size])
        return sorted(rows)

    def covering(self, addr):
        return [row for row in self.syms if row[2] > 0 and row[3] != STT_SECTION and 0 < row[4] < 0xff00
                and row[1] <= addr < row[1] + row[2]]

    def section(self, name):
        return self.secs[name]   # (index, address, size)


def check_slot(name, slot, word, reloc, shift, view):
    where = f'{name}+{slot["offset"]:#x}'
    section = slot['section']
    index, lo, length = view.section(section)
    inside = lambda start, size: lo <= start and start + size <= lo + length
    target = view.symbol(reloc[1]) if reloc else None
    if not reloc or reloc[0] != R_ARM_ABS32 or target is None or target[4] != index or (
            target[3] != STT_SECTION if slot['reloc'] == section else (target[3] == STT_SECTION or target[0] != slot['reloc'])):
        raise ValueError(f'{where}: literal slot is not an ABS32 relocation against {slot["reloc"]} in {section} '
                         f'(the symbol by index, its section by index)')
    if word != slot['word'] + shift:
        raise ValueError(f'{where}: literal slot is {word:#x}, not its recorded {slot["word"]:#x} + the measured '
                         f'{section} displacement {shift:#x}')
    if not inside(word, 1):
        raise ValueError(f'{where}: literal target {word:#x} is outside {section}')
    bound = slot['reloc'] if slot['reloc'] != section else slot.get('symbol')
    if bound is not None and view.defined_as(bound) != sorted(slot['definitions']):
        raise ValueError(f'{where}: the definitions of {bound} are {view.defined_as(bound)}, not the recorded '
                         f'{slot["definitions"]} (each by section, offset and size; absolute ones by value)')
    if slot['reloc'] != section:   # against a named symbol: that symbol, whole inside the section
        if not inside(target[1], target[2]) or word - target[1] != slot['addend']:
            raise ValueError(f'{where}: literal target is {slot["reloc"]}+{word - target[1]} '
                             f'({target[2]} bytes at {target[1]:#x}), not +{slot["addend"]} inside {section}')
        return
    owners = view.covering(word)
    if 'bytes' in slot:   # an unnamed constant: no symbol over it, its recorded bytes
        data = bytes.fromhex(slot['bytes'])
        if owners or view.read(word, len(data)) != data:
            raise ValueError(f'{where}: the unnamed constant at {word:#x} is not the recorded one')
        return
    if len(owners) != 1:
        raise ValueError(f'{where}: {len(owners)} symbols at the literal target, not exactly one')
    symbol, start, size, _, at = owners[0]
    if (symbol, word - start, size, at) != (slot['symbol'], slot['addend'], slot['size'], index) or not inside(start, size):
        names = {i: n for n, (i, _, _) in view.secs.items()}
        raise ValueError(f'{where}: literal target is {symbol}+{word - start} ({size} bytes, {names.get(at, at)}), '
                         f'not {slot["symbol"]}+{slot["addend"]} ({slot["size"]} bytes, {section})')


def check_call(name, slot, word, address, reloc, view):
    where = f'{name}+{slot["offset"]:#x}'
    symbol = slot['symbol']
    target = view.symbol(reloc[1]) if reloc else None
    if not reloc or reloc[0] != R_ARM_CALL or target is None or (target[0], target[3]) != (symbol, STT_FUNC):
        raise ValueError(f'{where}: call slot is not an R_ARM_CALL relocation against function {symbol}')
    if view.definitions(symbol) != [target]:
        raise ValueError(f'{where}: {symbol} must have exactly one definition referenced by the relocation')
    _, start, size, _, index = target
    if index not in view.executable or not any(i == index and lo <= start < lo + length and start + size <= lo + length
                                               for i, lo, length in view.secs.values()):
        raise ValueError(f'{where}: {symbol} is outside an executable section')
    if word >> 24 != 0xeb:
        raise ValueError(f'{where}: call slot is not an ARM BL: {word:#010x}')
    # Linked ELF REL has no explicit addend. Decode the signed displacement and require the exact symbol entry.
    imm24 = word & 0xffffff
    branch = address + 8 + (((imm24 ^ 0x800000) - 0x800000) << 2)
    if branch != start:
        raise ValueError(f'{where}: ARM BL targets {branch:#x}, expected {symbol} at {start:#x} (zero addend)')


def rewind_readback_call(base_path, new_path, base, new):
    """Recognize only GPUfreeze's save-time BL to the rewind readback wrapper."""
    if not new['syms'].get('__wrap_pica_readback_all'):
        return None
    name, offset = 'GPUfreeze', 0x13c
    entries = base['syms'].get(name, [])
    if len(entries) != 1 or entries != new['syms'].get(name):
        raise ValueError(f'{name}: the rewind hook must keep the original entry address')
    at = entries[0] + offset
    base_target = '__wrap_pica_readback_all' if base['syms'].get('__wrap_pica_readback_all') else 'pica_readback_all'
    for path, raw, target in ((base_path, base, base_target),
                              (new_path, new, '__wrap_pica_readback_all')):
        elf = Elf(path)
        view = View(elf.sections, elf.symbols, reader(raw), executable=elf.executable)
        functions = view.definitions(name)
        if len(functions) != 1 or functions[0][1:4] != (entries[0], 0x220, STT_FUNC):
            raise ValueError(f'{name}: the rewind hook requires the original function extent')
        check_call(name, dict(offset=offset, symbol=target), compare.word(raw, at), at, elf.relocs.get(at), view)
    return at


def restore(name, code, address, entry, shifts, relocs, view):
    """code: the function's bytes in NEW at address. Returns them with each listed slot set to its recorded word,
    after checking its relocation and target. Raises ValueError naming the slot."""
    out = bytearray(code)
    seen = set()
    for slot in entry['slots']:
        offset = slot['offset']
        if offset < 0 or offset % 4 or offset + 4 > len(code):
            raise ValueError(f'{name}+{offset:#x}: relocation slot outside the function')
        if offset in seen:
            raise ValueError(f'{name}+{offset:#x}: duplicate relocation slot')
        seen.add(offset)
        word = int.from_bytes(code[offset:offset + 4], 'little')
        at = address + offset
        reloc = relocs.get(at)
        if slot.get('kind') == 'call':
            check_call(name, slot, word, at, reloc, view)
        else:
            if slot['section'] not in shifts:
                raise ValueError(f'{name}+{offset:#x}: no recorded displacement for {slot["section"]}')
            check_slot(name, slot, word, reloc, shifts[slot['section']], view)
        out[offset:offset + 4] = slot['word'].to_bytes(4, 'little')
    return bytes(out)


def reader(elf):
    def read(addr, n):
        for va, off, size, _ in elf['secs']:
            if va <= addr and addr + n <= va + size:
                return elf['data'][off + addr - va:off + addr - va + n]
        return b''
    return read


def accepted_bytes(name, elf, elf_path, address, size, fingerprint, reference=None):
    """The bytes to fingerprint for an accepted core function in NEW: its own, or, for an opted-in function with
    exactly this accepted fingerprint, with its relocation slots checked and restored."""
    code = reader(elf)(address, size)
    if len(code) != size:
        raise ValueError(f'no complete code range at {address:#x} for {size} bytes')
    entry = (reference if reference is not None else load()).get(name)
    if not entry or entry['fingerprint'] != fingerprint:
        return code
    image = Elf(elf_path)
    view = View(image.sections, image.symbols, reader(elf), executable=image.executable)
    return restore(name, code, address, entry, displacements(entry, image.sections, symbols(elf_path)), image.relocs, view)


def record(name, elf_path, fingerprint, constant_bytes=16):
    """Draft the reviewed calls, or the data literals and section boundaries, from a trunk build."""
    elf = compare.load(elf_path)
    image = Elf(elf_path)
    secs, syms = image.sections, symbols(elf_path)
    view = View(secs, image.symbols, reader(elf), executable=image.executable)
    (address, size) = [(v, s) for n, v, s, x in syms if n == name and s > 0][0]
    calls = REVIEWED_CALLS.get(name, {})
    slots = [dict(kind='call', offset=offset, symbol=symbol, word=compare.word(elf, address + offset))
             for offset, symbol in sorted(calls.items())]
    for slot in slots:
        at = address + slot['offset']
        check_call(name, slot, slot['word'], at, image.relocs.get(at), view)
    if name in ('CheckCdrom', 'psxReset', 'do_cmd_list_skip'):
        if compare.code_fingerprint(elf, address, size) != fingerprint:
            raise ValueError(f'{name}: recording a call requires the exact accepted fingerprint')
        return dict(fingerprint=fingerprint, sections={}, slots=slots)
    names = {i: n for n, (i, _, _) in secs.items()}
    used = set()
    for at in range(address, address + size, 4):
        kind, index = image.relocs.get(at) or (0, 0)
        if kind != R_ARM_ABS32:
            continue
        word = compare.word(elf, at)
        section = next((n for n in DATA if secs[n][1] <= word < secs[n][1] + secs[n][2]), None)
        if section is None:
            continue
        target = view.symbol(index)
        slot = dict(offset=at - address, section=section, word=word)
        if target[3] != STT_SECTION:
            slot.update(reloc=target[0], addend=word - target[1], definitions=view.defined_as(target[0]))
        else:
            slot['reloc'] = names[target[4]]
            owners = view.covering(word)
            if owners:
                (symbol, start, length, _, _), = owners
                slot.update(symbol=symbol, addend=word - start, size=length, definitions=view.defined_as(symbol))
            else:
                slot['bytes'] = view.read(word, constant_bytes).hex()
        slots.append(slot)
        used.add(section)
    return dict(fingerprint=fingerprint,
                sections={n: dict(address=secs[n][1], boundaries={b: next(v for m, v, _, _ in syms if m == b)
                                                                  for b in BOUNDARIES[n]}) for n in sorted(used)},
                slots=slots)


if __name__ == '__main__':
    # core_literals.py --record TRUNK.elf NAME...: print draft entries (their accepted fingerprints from the records)
    import sys
    if sys.argv[1:2] != ['--record'] or len(sys.argv) < 4:
        sys.exit(__doc__)
    accepted = json.loads(Path(__file__).with_name('accepted-changes.json').read_text())['functions']
    print(json.dumps({n: record(n, sys.argv[2], accepted[n]['new']['fingerprint']) for n in sys.argv[3:]}, indent=1))
