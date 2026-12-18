"""Check the exact accepted code within the pinned PlayStation disc code extent.

The reference baseline keeps its public identity. This manifest is consumed
only by the reference comparison, never by the frontend-growth control links.
"""
import hashlib
import json
import re
import sys

import accepted, compare
from hotcode import Image, Images, defs

PREFIX = '__psx3d_core_'
BUILD_TIME = re.compile(
    rb'build time: [A-Z][a-z]{2} [ 0-3][0-9] [0-9]{4} [0-9]{2}:[0-9]{2}:[0-9]{2}\n'
)
# Only regions which the release comparison independently requires to move as a block.
REGIONS = (
    ('rodata_start', 'rodata_plain_end'),
    ('tables_start', 'tables_end'),
    ('strings_start', 'rodata_end'),
    ('data_start', 'data_end'),
    ('bss_start', 'bss_plain_end'),
    ('bss2_start', 'bss_end'),
)
CD_CYCLES_PER_SECTOR = 33868800 // 75
# These timer literals can have the same numeric value as a linked address.
# Keep them exact, even when frontend growth moves BSS across them.
SEEK_TIMING_LITERALS = {
    'cdrLidSeekInterrupt': (26 * CD_CYCLES_PER_SECTOR, 30 * CD_CYCLES_PER_SECTOR),
    'cdrInterrupt': (4100000, 15 * CD_CYCLES_PER_SECTOR, 16 * CD_CYCLES_PER_SECTOR),
}


def extent(elf):
    return (compare.one(elf, 'psx3d_core_align') + 0x4f0,
            compare.one(elf, 'cdrSeekTime'),
            compare.one(elf, 'cdrRead2'),
            compare.one(elf, PREFIX + 'text_end'))


def symbols(elf, start, end):
    return [(name, address - start) for name, addresses in sorted(elf['syms'].items())
            for address in sorted(addresses) if start <= address < end]


def disc_identity(path, cold, seek=False):
    image = Image(path)
    elf = image.elf
    reader_start, seek_start, seek_end, _ = extent(elf)
    start, end = (seek_start, seek_end) if seek else (reader_start, seek_start)
    functions = defs(path)
    bodies = []
    for name in cold:
        if len(functions.get(name, [])) != 1:
            raise ValueError(f'{name}: expected one late-linked disc reader function')
        (address, size), = functions[name]
        if address < compare.one(elf, '__psx3d_libs_text_end'):
            raise ValueError(f'{name}: disc reader helper is no longer late-linked')
        bodies.append((address, size, name))
    bodies.sort()
    region_bounds = [(n, compare.one(elf, PREFIX + n), compare.one(elf, PREFIX + last))
                     for n, last in REGIONS]
    spans = [(start, end)] + [(va, va + size) for va, size, _ in bodies]
    literals = set().union(*(compare.literal_words(path, lo, hi) for lo, hi in spans))
    timing_words = set()
    if seek:
        for name, values in SEEK_TIMING_LITERALS.items():
            (address, size), = functions[name]
            timing_words.update(at for at in literals if address <= at < address + size
                                and compare.word(elf, at) in values)

    def outside(address):
        if start <= address < end:
            return address
        for name, lo, hi in region_bounds:
            if lo <= address < hi:
                return (name, address - lo)
        if address in elf['exact']:
            return ('symbol', sorted(elf['exact'][address]))
        return image.locate(address) or address

    digest = hashlib.sha256()

    def put(row):
        digest.update(json.dumps(row, separators=(',', ':')).encode() + b'\n')

    put((start, end, symbols(elf, start, end), [row for row in image.rows if start <= row[0] < end]))
    for lo, hi in spans:
        if lo != start:
            put((image.locate(lo), hi - lo))
        for address in range(lo, hi, 4):
            value = compare.word(elf, address)
            if value is None:
                raise ValueError(f'no executable word at {address:#x}')
            if address in literals:
                put(('literal', value if address in timing_words else outside(value)))
            elif (value >> 25) & 7 == 5:
                put(('branch', value >> 24, outside(Images.branch_target(value, address))))
            else:
                put(value)
    return dict(size=end - start, fingerprint=digest.hexdigest())


def core_strings(elf):
    for va, offset, size, name in elf['secs']:
        if name == '.rodata.core_strings':
            return va, elf['data'][offset:offset + size]
    raise ValueError('missing core string pool')


def string_relocations(base_path, new_path, base, new, start, end):
    """Match only marked literal words whose core string moved within its pool."""
    before, after = core_strings(base), core_strings(new)
    literals = compare.literal_words(base_path, start, end) & compare.literal_words(new_path, start, end)
    relocations = {}
    for addr in sorted(literals):
        a = compare.word(base, addr) - before[0]
        b = compare.word(new, addr) - after[0]
        if a == b or not (0 <= a < len(before[1]) and 0 <= b < len(after[1])):
            continue
        old_string = before[1][a:before[1].index(b'\0', a)]
        new_string = after[1][b:after[1].index(b'\0', b)]
        # This log literal follows SOURCE_DATE_EPOCH in each build.
        build_time = compare.nearest(base, addr) == ('emu_core_init', 136)
        if old_string == new_string or (build_time and BUILD_TIME.fullmatch(old_string)
                                       and BUILD_TIME.fullmatch(new_string)):
            relocations[addr] = (a, b)
    fingerprint = hashlib.sha256(json.dumps(relocations, separators=(',', ':')).encode()).hexdigest()
    return relocations, fingerprint


def record_helpers(record, base):
    if not isinstance(record, dict):
        raise ValueError('expected a PS1 disc layout record')
    for key in ('reason', 'evidence'):
        if not isinstance(record.get(key), str) or not record[key].strip():
            raise ValueError(f'{key} is required')
    if record['base'] == record['new']:
        raise ValueError('stale PS1 disc qualification')
    cold = record['cold_functions']
    if (not isinstance(cold, list) or not all(isinstance(name, str) for name in cold)
            or len(set(cold)) != len(cold)
            or any(name in base['syms'] for name in cold)):
        raise ValueError('expected distinct new late-linked function names')
    return cold


def check_identity(record, side, path, cold, label, seek):
    identity = disc_identity(path, cold, seek)
    if identity != record[side]:
        raise ValueError(f'{side} {label} code/layout differs from its accepted identity ({identity})')


def load_acceptance(base_path, new_path, base, new):
    entries = json.loads(accepted.manifest_path().read_text())
    if 'ps1_disc_reader' not in entries:
        return None
    seek = 'ps1_cdrom_seek' in entries
    reader_start, seek_start, seek_end, core_end = extent(base)
    if extent(base) != extent(new):
        raise ValueError('core text boundaries differ from the qualified placement')
    record = entries['ps1_disc_reader']
    cold = record_helpers(record, base)
    check_identity(record, 'base', base_path, [], 'disc reader', False)
    check_identity(record, 'new', new_path, cold, 'disc reader', False)
    print(f'ok   accepted disc reader, {seek_start - reader_start} bytes at the original address')
    if seek:
        seek_record = entries['ps1_cdrom_seek']
        cold = record_helpers(seek_record, base)
        check_identity(seek_record, 'base', base_path, [], 'CD-ROM seek', True)
        read_error = entries.get('ps1_cdrom_read_error')
        label = 'CD-ROM seek'
        if read_error is not None:
            # Both changes touch cdrInterrupt. Extend the exact seek identity
            # with the follow-up, checking the final range and all its helpers.
            extra_helpers = record_helpers(read_error, base)
            if seek_record['new'] != read_error['base'] or set(cold).intersection(extra_helpers):
                raise ValueError('CD-ROM read error record must follow the seek record')
            seek_record, cold = read_error, cold + extra_helpers
            label = 'CD-ROM seek and read error'
        check_identity(seek_record, 'new', new_path, cold, label, True)
        print(f'ok   accepted {label} changes, {seek_end - seek_start} bytes at the original address')
    tail = seek_end if seek else seek_start
    relocations, fingerprint = string_relocations(base_path, new_path, base, new, tail, core_end)
    if fingerprint != record['string_relocations']:
        raise ValueError('core string relocations differ from the accepted record')
    return tail, relocations


if __name__ == '__main__':
    if len(sys.argv) < 3:
        sys.exit('usage: core_disc_layout.py BASE.elf NEW.elf [--seek] [cold function names]')
    bp, np, *names = sys.argv[1:]
    seek = names[:1] == ['--seek']
    if seek:
        names.pop(0)
    base, new = compare.load(bp), compare.load(np)
    record = dict(reason='', evidence='', cold_functions=names,
                  base=disc_identity(bp, [], seek), new=disc_identity(np, names, seek))
    if not seek:
        _, start, _, end = extent(base)
        _, record['string_relocations'] = string_relocations(bp, np, base, new, start, end)
    print(json.dumps(record, indent=1))
