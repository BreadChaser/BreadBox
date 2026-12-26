#!/usr/bin/env python3
"""Check the shipping image's fixed core data addresses, load extents and fixed layout windows.

Every pinned address must equal its recorded value, and every freely growing frontend block must fit the fixed
window it ends in (tools/build/system-linker.py). The windows are what keep the pins: a block that shrinks leaves
padding, one that would grow past its window's end fails here and at the link, never by moving the pins."""
import argparse
from collections import Counter
import json
from pathlib import Path
import subprocess
import sys

import candidate_output
from compare import TOOLS, load


def load_extents(headers):
    # File and memory extents are rounded as the 3DS loader maps them.
    extents = {}
    for line in headers.splitlines():
        fields = line.split()
        if fields[:1] != ['LOAD']:
            continue
        flags = ''.join(fields[6:-1])
        if flags in extents:
            raise ValueError(f'duplicate {flags} load segment')
        address, file_size, memory_size = (int(fields[index], 16) for index in (2, 4, 5))
        extents[flags] = (address, (file_size + 4095) & ~4095, (memory_size + 4095) & ~4095)
    return extents


# Windows padded by a section of their own, which ends with one word.
SECTION = ('rodata', 'data')


def room(elf, pins):
    used = load(str(elf))['linker']
    return {name: int(end, 16) - (4 if name in SECTION else 0) - used[f'__bb_window_{name}_used']
            for name, end in pins['windows'].items()}


def check(elf, pins):
    image = load(str(elf))
    headers = subprocess.check_output([TOOLS + 'readelf', '-lW', elf], text=True)
    actual = load_extents(headers)
    expected = {flags: tuple(int(value, 16) for value in extent)
                for flags, extent in pins['load'].items()}
    if actual != expected:
        yield f'load addresses and file/memory sizes {actual!r}, expected {expected!r}'
    for name, end in pins['windows'].items():
        used, limit = image['linker'].get(f'__bb_window_{name}_used'), int(end, 16) - (4 if name in SECTION else 0)
        if used is None:
            yield f'window {name}: no __bb_window_{name}_used (link with the generated core-first-breadbox.ld)'
        elif used > limit:
            yield (f'window {name} is {used - limit} bytes too full (ends at {end}): mark the new definitions '
                   'BB_MENU_CODE / BB_MENU_CONST / BB_MENU_DATA / BB_LATE_BSS (include/breadbox/cold_code.h)')
    yield from check_hot(image, pins.get('hot', {}), hot_definitions(elf) if pins.get('hot') else [])
    for name, address in pins['symbols'].items():
        if image['syms'].get(name) != [int(address, 16)]:
            got = ', '.join(hex(value) for value in image['syms'].get(name, ())) or 'missing'
            yield f'{name} at {got}, expected {address}'


def hot_definitions(elf):
    rows = subprocess.check_output([TOOLS + 'nm', '-S', '--defined-only', elf], text=True).splitlines()
    return [(int(f[0], 16), int(f[1], 16), f[3]) for f in map(str.split, rows) if len(f) == 4]


def check_hot(image, hot, sized):
    """Every hot block (per-frame emulation code outside the pinned cores) at its recorded place, holding exactly
    its recorded definitions at their addresses and sizes: hot code is only ever pinned, never packed."""
    for name, block in hot.items():
        start, end = (image['linker'].get(f'__bb_hot_{name}_{edge}') for edge in ('start', 'end'))
        if (start, end) != (int(block['start'], 16), int(block['end'], 16)):
            yield (f'hot block {name} at {start and hex(start)}..{end and hex(end)}, expected {block["start"]}..'
                   f'{block["end"]}: hot code moved (it needs an Old 3DS A/B/A and a reviewed data-pins.json edit)')
            continue
        got = sorted((n, a, s) for a, s, n in sized if start <= a < end)
        want = sorted((n, int(a, 16), int(s, 16)) for n, (a, s) in block['definitions'].items())
        if got != want:
            extra = sorted({n for n, *_ in got} - {n for n, *_ in want})
            changed = sorted(n for n, *rest in want if (n, *rest) not in got)
            yield (f'hot block {name}: definitions differ (not pinned: {extra or "-"}; moved, resized or gone: '
                   f'{changed or "-"}). Hot code is pinned in tools/layout/data-pins.json "hot"; a change there '
                   'needs an Old 3DS A/B/A')


# Systems outside the shipping set (ps1 + gba) whose builds have no fixed windows and other addresses
# (config-report.py reports what they move). Game Boy is not one: its core is a loadable image
# (docs/dev/loadable-core.md), so a Game Boy build has the shipping layout and is checked like it.
OPTIONAL = ('nes',)


def optional_systems(elf):
    names = subprocess.check_output([TOOLS + 'nm', '--defined-only', elf], text=True).split()
    return [system for system in OPTIONAL if f'__bb_{system}_bss_start' in names]


def draft(elf, template):
    """Measure the existing contract's symbols and every linker-declared hot block."""
    image = load(str(elf))
    headers = subprocess.check_output([TOOLS + 'readelf', '-lW', elf], text=True)
    segments = {flags: [hex(value) for value in extent]
                for flags, extent in load_extents(headers).items()}
    if set(segments) != set(template['load']):
        raise ValueError('layout candidate has different load segment flags')
    markers = image['linker']
    windows = {name: hex(markers[f'__bb_window_{name}_end']) for name in template['windows']}
    symbols = {}
    for name in template['symbols']:
        (address,) = image['syms'][name]
        symbols[name] = hex(address)
    sized = hot_definitions(elf)
    prefix, suffix = '__bb_hot_', '_start'
    names = {name[len(prefix):-len(suffix)] for name in markers
             if name.startswith(prefix) and name.endswith(suffix)}
    if removed := set(template['hot']) - names:
        raise ValueError(f'layout candidate dropped hot blocks: {sorted(removed)}')
    hot = {}
    for name in sorted(names):
        start = markers[f'{prefix}{name}_start']
        end = markers[f'{prefix}{name}_end']
        rows = sorted((symbol, address, size) for address, size, symbol in sized if start <= address < end)
        if not rows or any(count > 1 for count in Counter(symbol for symbol, _, _ in rows).values()):
            raise ValueError(f'hot block {name} is empty or has duplicate symbol names')
        retained = template['hot'].get(name, {}).get('definitions', {})
        if missing := set(retained) - {symbol for symbol, _, _ in rows}:
            raise ValueError(f'layout candidate dropped definitions from {name}: {sorted(missing)}')
        hot[name] = {'start': hex(start), 'end': hex(end),
                     'definitions': {symbol: [hex(address), hex(size)] for symbol, address, size in rows}}
    measured = {**template, 'load': segments, 'windows': windows, 'symbols': symbols, 'hot': hot}
    if failures := list(check(elf, measured)):
        raise ValueError('\n'.join(failures))
    return measured


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pins', type=Path, default=Path(__file__).with_name('data-pins.json'))
    parser.add_argument('--write-candidate', type=Path)
    parser.add_argument('elf', type=Path, nargs='+')
    args = parser.parse_args()
    pins = json.loads(args.pins.read_text())
    if args.write_candidate:
        if len(args.elf) != 1 or optional_systems(args.elf[0]):
            parser.error('--write-candidate requires one shipping ELF')
        try:
            candidate_output.write(args.write_candidate, draft(args.elf[0], pins))
        except (KeyError, OSError, ValueError) as error:
            sys.exit(f'FAIL candidate data pins: {error}')
        return
    for arg in args.elf:
        if extra := optional_systems(arg):
            print(f'SKIP {arg}: built with {" and ".join(extra)} on; the pins and fixed windows cover the shipping '
                  'systems (ps1 gba) only. tools/layout/config-report.py SHIPPING.elf THIS.elf shows what moved.')
            continue
        failures = list(check(Path(arg), pins))
        if failures:
            sys.exit('\n'.join('FAIL data layout: ' + line for line in failures))
        print(f'PASS {arg}: fixed load extents, {len(pins["symbols"])} core data pins, '
              f'{sum(len(b["definitions"]) for b in pins.get("hot", {}).values())} hot definitions and '
              f'{len(pins["windows"])} fixed windows (bytes free {room(Path(arg), pins)})')


if __name__ == '__main__':
    main()
