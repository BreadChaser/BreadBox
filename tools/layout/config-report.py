#!/usr/bin/env python3
"""config-report.py [--require] [--maps OFF.map ON.map] OFF.elf ON.elf [LABEL]: what an optional system (Game Boy) does
to the shipping layout.

Compares the shipping build (OFF, ps1 + gba) with the same tree built with the system switched on (ON) and
reports, without failing: the load segments and mapped memory, each of the 55 pinned addresses of
data-pins.json (held, or moved by how many pages), the PlayStation core code and the GBA frame code word by
word, and where the added code, constants, data and zeroed state went. The shipping build itself is judged by
check-data-pins.py and baseline-check.sh; this report is what decides whether a build with the system on can
reuse the shipping build's Old 3DS speed measurements (only if every pin holds and no word differs).
--maps: the two builds' link maps; then each differing word is explained, or not: inside a packed menu input in either
build (the alignment gaps), a call or branch to the same function that moved, or a pointer to the same symbol that
moved (a frontend function after flag-only code in the frontend's fixed window, the heap start after late zeroed state).
--require: exit 1 unless every pin holds, the load segments are the same, and (with --maps) every differing word of the
speed-relevant code is explained (the Game Boy core is a loadable image, docs/dev/loadable-core.md: the gate holds a
Game Boy build to the shipping layout); without --maps no word may differ."""
import bisect
import re
from collections import Counter
import json
from pathlib import Path
import subprocess
import sys

from compare import TOOLS, load, nearest, word

PAGE = 0x1000
# Code ranges whose words decide the PlayStation and GBA speed (start symbol, end symbol).
CODE = (('PlayStation core code', '__psx3d_core_text_start', '__psx3d_core_text_end'),
        ('libraries', '__psx3d_libs_text_start', '__psx3d_libs_text_end'),
        ('frontend frame code', '__psx3d_frontend_text_start', '__psx3d_frontend_hot_end'),
        ('GBA frame code', '__bb_gba_host_frame_start', '__bb_gba_frame_end'))
# Core code whose pointers into the string pool must never be excused by "the same text moved" (the PS1 and GBA cores).
CORE_RANGES = ('PlayStation core code', 'GBA frame code')
# Functions outside the cores whose pointers to a string may show the same text at a new place in the merged pool
# (reviewed one by one; empty: the Game Boy build keeps the shipping string pool exactly).
MOVED_STRING_FUNCTIONS = frozenset()
# Linker symbols whose move may explain a pointer at a fixed offset from them: the heap's start, which late zeroed state
# (BB_LATE_BSS) pushes up inside the last mapped page. A pointer counts only when it lies at or below the symbol by at
# most 1 MiB (the heap-size literals of the startup and memory-probe code).
HEAP_BOUNDS = frozenset({'__end__', 'end', '_end', '__bss_end__', '__bb_image_end'})


def address(image, name):
    found = image['syms'].get(name) or ([image['linker'][name]] if name in image['linker'] else [])
    return found[0] if len(found) == 1 else None


def segments(path):
    out = {}
    for line in subprocess.check_output([TOOLS + 'readelf', '-lW', path], text=True).splitlines():
        fields = line.split()
        if fields[:1] == ['LOAD']:
            out[''.join(fields[6:-1])] = tuple(int(fields[i], 16) for i in (2, 4, 5))
    return out


def sections(path):
    sizes = {}
    for line in subprocess.check_output([TOOLS + 'size', '-A', path], text=True).splitlines()[2:]:
        fields = line.split()
        if len(fields) == 3 and int(fields[2]) and not fields[0].startswith(('.debug', '.comment', '.ARM.attr')):
            sizes[fields[0]] = int(fields[1])
    return sizes


def words(off, on, lo, hi):
    same = differ = 0
    for at in range(lo, hi, 4):
        if word(off, at) == word(on, at):
            same += 1
        else:
            differ += 1
    return same, differ


def string_inputs(path):
    """[(start, end)] of every merged string input section (.rodata.str*) in a link map."""
    text = Path(path).read_text().split('Linker script and memory map', 1)[-1]
    found = [(int(m[1], 16), int(m[1], 16) + int(m[2], 16)) for m in
             re.finditer(r'^ \.rodata\.str\S*\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s', text, re.M) if int(m[1], 16)]
    return sorted(found)


def menu_inputs(path):
    """[(start, end)] of every packed menu input (.bb_menu.*: the alignment gaps' contents) in a link map."""
    text = Path(path).read_text().split('Linker script and memory map', 1)[-1]
    found = [(int(m[1], 16), int(m[1], 16) + int(m[2], 16)) for m in
             re.finditer(r'^ \.bb_menu\.\S+\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s', text, re.M) if int(m[1], 16)]
    return sorted(found)


def extents(path):
    """[(address, size, name)] of every sized symbol, by address (functions and objects with their extents)."""
    rows = []
    for line in subprocess.check_output([TOOLS + 'nm', '-n', '-S', '--defined-only', path], text=True).splitlines():
        p = line.split()
        if len(p) == 4 and int(p[1], 16) and not p[3].startswith('$'):
            rows.append((int(p[0], 16), int(p[1], 16), p[3]))
    return sorted(rows)


POINTER_RELOCS = ('R_ARM_ABS32', 'R_ARM_TARGET1')
CALL_RELOCS = ('R_ARM_CALL', 'R_ARM_JUMP24', 'R_ARM_PC24')


def relocations(path):
    """{'pointer': {address, ...}, 'call': {address, ...}}: where the link resolved a symbol (the app is linked with
    --emit-relocs, so the final ELF keeps every relocation at its final address)."""
    found = {'pointer': set(), 'call': set()}
    for line in subprocess.check_output([TOOLS + 'readelf', '-rW', path], text=True).splitlines():
        p = line.split()
        if len(p) >= 3 and re.fullmatch(r'[0-9a-f]{8}', p[0]):
            kind = 'pointer' if p[2] in POINTER_RELOCS else 'call' if p[2] in CALL_RELOCS else None
            if kind:
                found[kind].add(int(p[0], 16))
    return found


def cstring(elf, x):
    """The NUL-terminated text from x to its end in a read-only section, else None. x may be inside a longer string:
    the linker merges a string into another that ends with it ("auto" into "rtt=auto")."""
    for va, off, size, name in elf['secs']:
        if name.startswith('.rodata') and va <= x < va + size:
            data, at, end = elf['data'], off + x - va, off + size
            stop = data.find(b'\0', at, end)
            return data[at:stop] if stop > at else None
    return None


def inside(elf, x):
    """(symbol, offset) when x lies inside a sized symbol's extent, else None."""
    rows = elf['extent']
    i = bisect.bisect_right(rows, (x, 1 << 32, '')) - 1
    # Symbols do not nest in practice; look back a few in case a zero-offset alias shares the address.
    for j in range(i, max(i - 4, -1), -1):
        if rows[j][0] <= x < rows[j][0] + rows[j][1]:
            return rows[j][2], x - rows[j][0]
    return None


def explain(off, on, lo, hi, gaps, strings=None, functions=frozenset()):
    """Counter of why words in [lo, hi) differ; key 'unexplained' for the rest (with examples). gaps: the packed menu
    inputs of each build ([(start, end)] off, on). A word is gap contents if it is inside a menu input in both builds,
    or in one of them while the other build has padding (zero) there. A call or pointer counts as moved only when its
    target lies inside the same symbol at the same offset in both builds (or is the same linker symbol, or the same
    offset below a moved heap bound), and both builds have a relocation of that kind at the word (no constant or
    instruction that merely changed by a symbol's displacement counts). strings: the merged string input sections of
    each map; a pointer to the same NUL-terminated text at a new place in them counts only from a function in
    functions (never from the PS1 or GBA core: report() passes none there)."""
    def in_gap(ranges, x):
        i = bisect.bisect_right(ranges, (x, 1 << 32)) - 1
        return i >= 0 and ranges[i][0] <= x < ranges[i][1]
    def target(w, at):
        o = w & 0xffffff
        return at + 8 + 4 * (o - (1 << 24) if o & 0x800000 else o)
    relocated = lambda kind, at: at in off['relocs'][kind] and at in on['relocs'][kind]
    unsized = lambda x, y: off['exact'].get(x, set()) & on['exact'].get(y, set()) - set(off['linker']) - set(on['linker'])
    why, examples = Counter(), []
    for at in range(lo, hi, 4):
        a, b = word(off, at), word(on, at)
        if a == b:
            continue
        g_off, g_on = in_gap(gaps[0], at), in_gap(gaps[1], at)
        if a is None or b is None:
            why['unexplained'] += 1
            if len(examples) < 5:
                examples.append(hex(at))
        elif (g_off and g_on) or (g_off and b == 0) or (g_on and a == 0):
            why['gap contents'] += 1
        elif (a >> 25) & 7 == 5 and a >> 24 == b >> 24 and relocated('call', at) and inside(off, target(a, at)) and \
                inside(off, target(a, at)) == inside(on, target(b, at)):
            why['call to moved ' + inside(off, target(a, at))[0]] += 1
        elif (a >> 25) & 7 == 5 and a >> 24 == b >> 24 and relocated('call', at) and not inside(off, target(a, at)) and \
                not inside(on, target(b, at)) and unsized(target(a, at), target(b, at)):   # assembly without a size: its start only
            why['call to moved ' + min(unsized(target(a, at), target(b, at)))] += 1
        elif not relocated('pointer', at):
            why['unexplained'] += 1
            if len(examples) < 5:
                examples.append(f'{at:#x} {a:#010x} -> {b:#010x} (no relocation)')
        elif off['exact'].get(a, set()) & on['exact'].get(b, set()) & set(off['linker']):   # a linker symbol
            why['pointer to moved ' + sorted(off['exact'][a] & on['exact'][b] & set(off['linker']))[0]] += 1
        elif inside(off, a) and inside(off, a) == inside(on, b):
            why['pointer to moved ' + inside(off, a)[0]] += 1
        elif strings and inside(on, at) and inside(on, at)[0] in functions and in_gap(strings[0], a) and \
                in_gap(strings[1], b) and cstring(off, a) is not None and cstring(off, a) == cstring(on, b):
            why['pointer to moved string'] += 1   # the same text, elsewhere in the merged string pool
        elif moved := next((n for n, v in sorted(off['linker'].items()) if n in HEAP_BOUNDS and n in on['linker'] and
                            on['linker'][n] - v == b - a != 0 and 0 <= v - a <= 0x100000), None):
            why['pointer to moved ' + moved] += 1   # an offset from a linker symbol that moved (heap bounds)
        else:
            why['unexplained'] += 1
            if len(examples) < 5:
                examples.append(f'{at:#x} {a:#010x} -> {b:#010x}')
    return why, examples


def report(off_path, on_path, label, maps=None):
    off, on = load(off_path), load(on_path)
    pins = json.loads(Path(__file__).with_name('data-pins.json').read_text())
    lines = [f'== {label} layout against the shipping build']
    a, b = segments(off_path), segments(on_path)
    mapped = lambda s: sum((memsz + PAGE - 1) // PAGE * PAGE for _, _, memsz in s.values())
    for flags in sorted(set(a) | set(b)):
        (va, fa, ma), (vb, fb, mb) = a.get(flags, (0, 0, 0)), b.get(flags, (0, 0, 0))
        lines.append(f'segment {flags:3} {va:#x} file {fa:#x} mem {ma:#x} -> {vb:#x} file {fb:#x} mem {mb:#x}'
                     f'  ({(vb - va) // PAGE:+d} pages start, {(mb - ma + PAGE - 1) // PAGE:+d} pages size)')
    lines.append(f'mapped memory {mapped(a)} -> {mapped(b)} bytes ({mapped(b) - mapped(a):+d})')
    held, moves = 0, Counter()
    for name, value in pins['symbols'].items():
        was, now = int(value, 16), address(on, name)
        if now == was:
            held += 1
        else:
            shift = 'missing' if now is None else (f'{(now - was) // PAGE:+d} pages' if (now - was) % PAGE == 0
                                                   else f'{now - was:+#x} bytes')
            moves[shift] += 1
            lines.append(f'  pin {name} {value} -> {"missing" if now is None else hex(now)} ({shift})')
    lines.append(f'pins held: {held} of {len(pins["symbols"])}' +
                 (f'; moved: {dict(moves)}' if moves else ''))
    clean = held == len(pins['symbols']) and {k: (v, f) for k, (v, f, _) in a.items()} == \
        {k: (v, f) for k, (v, f, _) in b.items()} and mapped(a) == mapped(b)
    gaps = (menu_inputs(maps[0]), menu_inputs(maps[1])) if maps else None
    strings = (string_inputs(maps[0]), string_inputs(maps[1])) if maps else None
    off['extent'], on['extent'] = extents(off_path), extents(on_path)
    off['relocs'], on['relocs'] = relocations(off_path), relocations(on_path)
    for what, lo_name, hi_name in CODE:
        lo, hi = address(off, lo_name), address(off, hi_name)
        if lo is None or hi is None or (address(on, lo_name), address(on, hi_name)) != (lo, hi):
            lines.append(f'{what}: range moved or missing ({lo_name}..{hi_name})')
            clean = False
            continue
        same, differ = words(off, on, lo, hi)
        if gaps is None or not differ:
            clean &= not differ
            lines.append(f'{what}: {same + differ} words, {differ} differ')
            continue
        why, examples = explain(off, on, lo, hi, gaps, strings,
                                frozenset() if what in CORE_RANGES else MOVED_STRING_FUNCTIONS)
        clean &= not why['unexplained']
        moved = Counter({k.split(' ', 3)[-1]: v for k, v in why.items() if k.startswith(('call', 'pointer'))})
        lines.append(f'{what}: {same + differ} words, {differ} differ: {why["gap contents"]} gap contents, '
                     f'{sum(moved.values())} calls/pointers to moved symbols, {why["unexplained"]} unexplained')
        if moved:
            lines.append('  moved: ' + ', '.join(f'{n} ({c})' for n, c in moved.most_common(8)))
        for example in examples:
            lines.append('  unexplained word ' + example)
    x, y = sections(off_path), sections(on_path)
    grown = {name: y.get(name, 0) - x.get(name, 0) for name in sorted(set(x) | set(y)) if y.get(name, 0) != x.get(name, 0)}
    lines.append(f'added per section (bytes): {grown}')
    report.clean = clean
    lines.append(('VERDICT: every pin holds and every speed-relevant word is the same or explained above (gap contents, '
                  'moved callees and pointers): the shipping layout holds' if gaps else
                  'VERDICT: every pin and every speed-relevant word is unchanged: the shipping speed measurements apply')
                 if clean else
                 'VERDICT: pins or speed-relevant words differ: the shipping Old 3DS speed measurements do not apply')
    return '\n'.join(lines)


if __name__ == '__main__':
    args = [a for a in sys.argv[1:] if a != '--require']
    maps = None
    if '--maps' in args:
        i = args.index('--maps')
        maps, args = args[i + 1:i + 3], args[:i] + args[i + 3:]
    if len(args) not in (2, 3) or (maps is not None and len(maps) != 2):
        sys.exit('usage: config-report.py [--require] [--maps OFF.map ON.map] OFF.elf ON.elf [LABEL]')
    print(report(args[0], args[1], args[2] if len(args) == 3 else 'Game Boy on', maps))
    if '--require' in sys.argv and not report.clean:
        sys.exit('config-report: the build with the system on does not keep the shipping layout')
