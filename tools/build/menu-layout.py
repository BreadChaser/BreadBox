#!/usr/bin/env python3
"""Place annotated menus in existing linker padding before the release link.

Marked definitions (cold_code.h BB_MENU_CODE / BB_MENU_CONST / BB_MENU_DATA) go into the alignment gaps.
A file marked BB_MENU_OBJECT is handled whole: a copy of its object, with its code, constants (string
literals too) and initialized data renamed into menu inputs and its zeroed variables into the late zeroed
block, replaces it in the link. Fixed layout windows (system-linker.py) are checked on a probe link first."""
from collections import defaultdict
from dataclasses import dataclass, replace
import bisect
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'layout'))
import gap_budget  # noqa: E402  (tools/layout/gap_budget.py)


KINDS = ('text', 'rodata', 'data')
INPUT = re.compile(r'\.bb_menu\.(text|rodata|data)\.\S+\Z')
MENU_OBJECT = '.bb_menu_object'  # cold_code.h BB_MENU_OBJECT
MENU_OBJECT_TEXT_CONST = '.bb_menu_object_text_const'
MENU_TEXT_STRINGS = '.bb_menu_text_strings'  # cold_code.h BB_MENU_TEXT_STRINGS
# A menu object's sections: (pattern, new name, objcopy flags). Flags drop SHF_MERGE, so the linker never
# merges the object's strings into the shared pool, which would move it.
MENU_RENAMES = ((re.compile(r'\.text(?:\.(.+))?'), '.bb_menu.text.', 'alloc,load,readonly,code,contents'),
                (re.compile(r'\.(?:psx3d_cold|bb_late_cold)\.text(?:\.(.+))?'), '.bb_menu.text.cold.',
                 'alloc,load,readonly,code,contents'),
                (re.compile(r'\.rodata(?:\.(.+))?'), '.bb_menu.rodata.', 'alloc,load,readonly,data,contents'),
                (re.compile(r'\.data(?:\.(.+))?'), '.bb_menu.data.', 'alloc,load,data,contents'),
                (re.compile(r'\.bss(?:\.(.+))?'), '.bb_late.bss', None))
PADDING = re.compile(r'(?m)^[ \t]*\. = (?:0x[0-9a-f]+|ABSOLUTE\(0x[0-9a-f]+\)|'
                     r'\. \+ \(\(0x[0-9a-f]+ - \.\) & 0xfff\)|'
                     r'MAX\(\., (?:__bb_disc_text_start|__psx3d_core_rodata_start) \+ 0x[0-9a-f]+\));')
PROBE = '/* Menu layout probe section. */'
INCLUDE = re.compile(r'(?m)^[ \t]*INCLUDE ([^ \r\n]+)[ \t]*$')
# Fixed layout windows (system-linker.py): the check, then the window's slot or padding line.
WINDOW = re.compile(r'(?m)^([ \t]*)ASSERT\(ABSOLUTE\(\.\)(?: \+ \w+)? <= (0x[0-9a-f]+), "fixed layout window (\w+) \((\w+): ([^)]*)\)'
                    r'[^\n]*\n((?:[ \t]*__bb_menu_begin_\d+ = ABSOLUTE\(\.\);\n)?[ \t]*)'
                    r'\. = (?:ABSOLUTE\((0x[0-9a-f]+)\)|(MAX\([^\n]*\)));$')
# Where each window's contents start, for the overflow report (the previous window's end otherwise).
WINDOW_START = {'frontend': '__bb_window_frontend_start', 'sysconst': '__psx3d_frontend_rodata_start',
                'data': '__psx3d_frontend_data_start', 'bss': '__psx3d_frontend_bss_start'}
WINDOW_SYMBOLS = {'text': 'tTwW', 'rodata': 'rR', 'data': 'dD', 'bss': 'bB'}
MARK = {'text': 'functions BB_MENU_CODE, or the whole file BB_MENU_OBJECT',
        'rodata': 'constants: string literals and tables of a file marked BB_MENU_OBJECT go to the gaps; '
                  'a single table can be BB_MENU_CONST',
        'data': 'initialized variables BB_MENU_DATA, or the whole file BB_MENU_OBJECT',
        'bss': 'zeroed variables BB_LATE_BSS (they then follow everything pinned, in the image\'s last page: '
               'late_bss in the link output), or the whole file BB_MENU_OBJECT'}


@dataclass(frozen=True)
class Input:
    file: str
    section: str
    kind: str
    size: int
    alignment: int


@dataclass(frozen=True)
class Slot:
    kind: str
    begin: int
    limit: int


def inputs(objects, objdump):
    # One objdump per archive: its listing gives no end marker before a following plain object.
    plain = [path for path in objects if not path.endswith('.a')]
    for group in ([plain] if plain else []) + [[path] for path in objects if path.endswith('.a')]:
        yield from group_inputs(group, objdump)


def group_inputs(objects, objdump):
    output = subprocess.check_output([objdump, '-h', *objects], text=True)
    file = archive = None
    for line in output.splitlines():
        if line.startswith('In archive '):
            # A static library (the PlayStation core): its members are placed as *library:member
            archive = Path(line.removeprefix('In archive ').rstrip(':')).name
            if not re.fullmatch(r'[a-zA-Z0-9_.-]+\.a', archive):
                raise ValueError(f'unsafe menu input archive {archive!r}')
            continue
        if ': ' in line and 'file format' in line:
            file = Path(line.split(': ', 1)[0]).name
        fields = line.split()
        if len(fields) < 7 or not (tag := INPUT.fullmatch(fields[1])):
            continue
        if not file or not re.fullmatch(r'[a-zA-Z0-9_.-]+\.o', file):
            raise ValueError(f'unsafe menu input filename {file!r}')
        name = f'{archive}:{file}' if archive else file   # placed as *archive.a:member.o (the leading * is added for every input)
        yield Input(name, fields[1], tag[1], int(fields[2], 16), 1 << int(fields[6].removeprefix('2**')))


def object_sections(objects, objdump):
    """{object: [section name, ...]} from objdump -h."""
    found, file = {}, None
    for line in subprocess.check_output([objdump, '-h', *objects], text=True).splitlines():
        if ': ' in line and 'file format' in line:
            file = line.split(': ', 1)[0]
            found[file] = []
        elif file and len(fields := line.split()) >= 7 and fields[0].isdigit():
            found[file].append(fields[1])
    return found


def menu_renames(sections):
    """objcopy arguments that turn a menu object's sections into menu inputs and late zeroed state."""
    arguments = []
    text_const = MENU_OBJECT_TEXT_CONST in sections
    text_strings = MENU_TEXT_STRINGS in sections
    for section in sections:
        for pattern, prefix, flags in MENU_RENAMES:
            if match := pattern.fullmatch(section):
                if text_const and prefix == '.bb_menu.rodata.':
                    prefix = '.bb_menu.text.rodata.'
                elif text_strings and re.fullmatch(r'\.rodata\.str\d+\.\d+', section):
                    prefix = '.bb_menu.text.'
                name = prefix if flags is None else prefix + (match[1] or section.lstrip('.'))
                arguments.append(f'--rename-section={section}={name}' + (f',{flags}' if flags else ''))
    return arguments


def menu_object_copies(objects, root, arm, script):
    """Copies of the BB_MENU_OBJECT objects with their sections renamed: {original path: copy path}."""
    copies = {}
    for path, sections in object_sections(objects, arm + 'objdump').items():
        if MENU_OBJECT not in sections and MENU_OBJECT_TEXT_CONST not in sections:
            continue
        copy = root / Path(path).name
        if re.search(r'(?<![\w.-])' + re.escape(copy.name) + r'\(', script):
            raise ValueError(f'{copy.name} is placed by name in the linker script: it cannot be BB_MENU_OBJECT')
        subprocess.run([arm + 'objcopy', *menu_renames(sections), path, str(copy)], check=True)
        copies[path] = str(copy)
    return copies


def padding_slots(script):
    # The PlayStation core's whole text span is fingerprinted, including the
    # holes between its entry points. Start with the library block after it.
    edges = [script.index(marker) for marker in (
        '/* Libraries: compiler/libc assembly', '/* =========== RODATA', '/* =========== DATA',
        '\n\t.bss ALIGN')]
    return [(kind, start + match.start(), start + match.end())
            for kind, start, stop in zip(KINDS, edges, edges[1:])
            for match in PADDING.finditer(script[start:stop])]


def rewrite(script, slots, replacements):
    for (_, start, end), body in reversed(list(zip(slots, replacements, strict=True))):
        script = script[:start] + body + script[end:]
    return script


def windows(script):
    return [(match[3], int(match[2], 16), match[4], match[5]) for match in WINDOW.finditer(script)]


def open_windows(script):
    # The probe measures how full each window is, so it must link even when one overflows.
    return WINDOW.sub(lambda match: match[1] + match[6] + '. = ' + (match[8] or f'MAX(ABSOLUTE(.), ABSOLUTE({match[7]}))') + ';',
                      script)


def map_inputs(path):
    """(address, size, input section, object file name) of every placed input section in a GNU ld map."""
    pending = None
    for line in Path(path).read_text().splitlines():
        fields = line.split()
        if line.startswith(' .') and len(fields) == 1:
            pending = fields[0]
            continue
        if len(fields) == 4 and line.startswith((' .', ' COMMON')) and fields[1].startswith('0x'):
            name, address, size, file = fields
        elif pending and len(fields) == 3 and fields[0].startswith('0x') and fields[1].startswith('0x'):
            (address, size, file), name = fields, pending
        else:
            pending = None
            continue
        pending = None
        if int(address, 16) and int(size, 16):
            yield int(address, 16), int(size, 16), name, Path(file.split('(')[0]).name


def changed_sources():
    """Basenames of the C files this branch changed against trunk (committed or not); empty without git."""
    try:
        top = subprocess.check_output(['git', 'rev-parse', '--show-toplevel'], text=True, stderr=subprocess.DEVNULL).strip()
        base = subprocess.check_output(['git', '-C', top, 'merge-base', 'HEAD', 'trunk'], text=True,
                                       stderr=subprocess.DEVNULL).strip()
        names = subprocess.check_output(['git', '-C', top, 'diff', '--name-only', base, '--', '*.c', '*.h'],
                                        text=True, stderr=subprocess.DEVNULL).split()
    except (OSError, subprocess.CalledProcessError):
        return set()
    return {Path(name).stem for name in names}


def window_report(elf, script, nm, map_path, changed):
    """The first overflowing window of the probe link (later ones may only be pushed by it), with the
    definitions in it (by name, with their object file) from the files this branch changed against trunk, then
    its largest ones. A definition's file is the one of the input section that holds it (the link map)."""
    symbols, sized = {}, []
    for line in subprocess.check_output([nm, '-S', '--defined-only', elf], text=True).splitlines():
        fields = line.split()
        symbols[fields[-1]] = int(fields[0], 16)
        if len(fields) == 4 and int(fields[1], 16):
            sized.append((int(fields[0], 16), int(fields[1], 16), fields[2], fields[3]))
    placed = sorted(map_inputs(map_path))
    starts = [entry[0] for entry in placed]

    def file_of(address):
        index = bisect.bisect_right(starts, address) - 1
        return placed[index][3] if index >= 0 and address < placed[index][0] + placed[index][1] else '?'

    previous = 0
    for name, limit, kind, what in windows(script):
        used = symbols[f'__bb_window_{name}_used']
        start = symbols.get(WINDOW_START.get(name), previous)
        previous = limit + (4 if kind in ('rodata', 'data') else 0)
        if used <= limit:
            continue
        inside = sorted(((size, f'{symbol} ({file_of(address)})', file_of(address))
                         for address, size, type_, symbol in sized
                         if start <= address < used and type_ in WINDOW_SYMBOLS[kind]), reverse=True)
        mine = [row for row in inside if Path(row[2]).stem in changed]
        listing = ''
        if mine:
            listing += '  In this window from files changed on this branch against trunk:\n' + ''.join(
                f'    {size:6d}  {label}\n' for size, label, _ in mine[:10])
        listing += '  Largest in this window:\n' + ''.join(f'    {size:6d}  {label}\n' for size, label, _ in inside[:6])
        return (f'fixed layout window {name} ({what}) is {used - limit} bytes too full. It ends at {limit:#x} so '
                'that nothing after it moves (tools/layout/data-pins.json "windows").\n'
                f'  Mark the new or grown {MARK[kind]} (include "cold_code.h"); the link then packs them where '
                'nothing moves. docs/building.md "When the link says a window is full". Later windows are checked '
                'after this one fits.\n' + listing)
    return None


def room(script, measured, remaining, sections, elf, arm):
    """Gap room per kind ({'total', 'marked', 'free'}; free is exact, after alignment) and the bytes still free
    for unmarked growth in each fixed window (that room is also gap room: marked code in it moves on)."""
    gaps = {kind: {'total': sum(slot.limit - slot.begin for slot in measured if slot.kind == kind),
                   'marked': sum(part.size for part in sections if part.kind == kind),
                   'free': sum(slot.limit - slot.begin for slot in remaining if slot.kind == kind)} for kind in KINDS}
    symbols = dict(reversed(line.split()[::2]) for line in
                   subprocess.check_output([arm + 'nm', '--defined-only', elf], text=True).splitlines())
    free = {name: limit - int(symbols[f'__bb_window_{name}_used'], 16) for name, limit, *_ in windows(script)}
    # BB_LATE_BSS and menu objects' zeroed variables end the image: they may fill its last mapped page only
    # (the data segment's mapped size is pinned).
    late = next((int(fields[2], 16) for fields in map(str.split, subprocess.check_output(
        [arm + 'objdump', '-h', str(elf)], text=True).splitlines()) if len(fields) > 2 and fields[1] == '.bb_late_bss'), 0)
    late_free = -int(symbols['__bb_late_bss_used'], 16) & 0xfff
    gaps['late_bss'] = {'total': late + late_free, 'marked': late, 'free': late_free}
    return gaps, free


def gap_alarm(gaps):
    """Warn, or stop the link, when the gap room for marked definitions runs low (gap-budget.json alarm).
    BB_GAP_ALARM=0 turns it off for the layout check's deliberately filled fixture builds."""
    if os.environ.get('BB_GAP_ALARM') == '0':
        return
    budget = gap_budget.load()
    if os.environ.get('BB_GAP_TEST_HOOKS_GB') == '1':   # the Game Boy test-hook build (hooks-link.sh): its own fail floor
        for kind, floor in budget.get('test_hooks_gb_fail', {}).items():
            if kind in budget['alarm']:
                budget['alarm'][kind]['fail'] = floor
    warnings, failures = gap_budget.alarms(gaps, budget)
    for line in warnings:
        print(f'menu layout: WARNING {line}: gap room is running out (tools/layout/gap-budget.json)', flush=True)
    if failures:
        raise ValueError('; '.join(failures) + '. The alignment gaps that keep the pinned layout are nearly full: '
                         'make room before adding marked code (docs/building.md "Gap room budget")')


def probe_script(script, slots):
    lines = []
    for index, (_, start, stop) in enumerate(slots):
        lines.append(f'\t\t__bb_menu_begin_{index} = ABSOLUTE(.);\n'
                     + script[start:stop]
                     + f'\n\t\t__bb_menu_limit_{index} = ABSOLUTE(.);')
    return rewrite(script, slots, lines).replace(
        # An allocated section outside every segment, after the image: the probe keeps what marked code uses
        # (library functions and their constants) exactly as the final link does, while an INFO section would
        # let --gc-sections drop them from the probe and the final link outgrow what the probe measured.
        PROBE, '.bb_menu_probe ALIGN(0x1000) (NOLOAD) : { *(.bb_menu.*) } :NONE')


def measured_slots(elf, slots, nm):
    symbols = {}
    for line in subprocess.check_output([nm, '--defined-only', elf], text=True).splitlines():
        address, _, name = line.split()
        if name.startswith(('__bb_menu_begin_', '__bb_menu_limit_')):
            symbols[name] = int(address, 16)
    return [Slot(kind, symbols[f'__bb_menu_begin_{index}'], symbols[f'__bb_menu_limit_{index}'])
            for index, (kind, _, _) in enumerate(slots)]


def pack(sections, slots):
    return pack_room(sections, slots)[0]


def pack_room(sections, slots):
    """The packing and every slot's remaining range after it."""
    remaining = list(slots)
    packed = defaultdict(list)
    # Late additions must not reorder existing callees referenced by pinned instructions.
    def placement_order(part):
        return (part.section.startswith('.bb_menu.text.tail.'), -part.size, -part.alignment, part.file, part.section)
    for section in sorted(sections, key=placement_order):
        choices = []
        for index, slot in enumerate(remaining):
            offset = (slot.begin + section.alignment - 1) & -section.alignment
            if section.kind == slot.kind and offset + section.size <= slot.limit:
                choices.append((slot.limit - offset - section.size, index, offset))
        if not choices:
            largest = max((slot.limit - slot.begin for slot in remaining if slot.kind == section.kind), default=0)
            raise ValueError(f'{section.file} {section.section} needs {section.size} bytes '
                             f'aligned to {section.alignment}, largest remaining {section.kind} slot is {largest}')
        _, index, offset = min(choices)
        packed[index].append(section)
        remaining[index] = replace(remaining[index], begin=offset + section.size)
    return packed, remaining


def file_pattern(name, copied=False):
    """An ld input pattern for exactly this object. A suffix wildcard (*ui.o) would also take the same-numbered
    section of every object whose name ends the same way (whatsnew_ui.o). A one-character class is still a
    pattern, so a plain object keeps its place in the link order; a menu object's copy is named with its folder."""
    if ':' in name:   # archive.a:member.o, a member of a static library (the PlayStation core) given with its folder
        return f'*/{name}'
    return f'*/{name}' if copied else f'[{name[0]}]{name[1:]}'


def located_objects(objects):
    """Names of the objects whose pattern must be */name: a menu object's copy and any object given with a folder
    (a core's blob). A bare [n]ame pattern only finds an object that was named without one."""
    return frozenset(Path(path).name for path in objects if '/' in path)


def packed_script(script, slots, measured, packed, copied=frozenset()):
    lines = []
    for index, (_, start, stop) in enumerate(slots):
        if index not in packed:
            lines.append(script[start:stop])
            continue
        slot = measured[index]
        placements = [f'\t\t{file_pattern(part.file, part.file in copied)}({part.section})' for part in packed[index]]
        lines.append('\n'.join([*placements, f'\t\t. = ABSOLUTE({slot.limit:#x});']))
    return rewrite(script, slots, lines)


MAP_INPUT = re.compile(r'(?m)^ (\.bb_menu\.(?:text|rodata|data)\.\S+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+)$')


def source_name(source):
    """A map's input source as the packer names it: member.o, or archive.a:member.o for a library member."""
    if source.endswith(')') and '(' in source:
        archive, member = source[:-1].split('(', 1)
        return f'{Path(archive).name}:{member}'
    return Path(source).name


def map_parts(link_map):
    """Separate discarded input sections from the final layout."""
    heading = 'Linker script and memory map'
    discarded, separator, linked = link_map.partition(f'\n{heading}\n')
    if not separator:
        raise ValueError(f'link map is missing "{heading}"')
    return discarded, linked


def pack_live_inputs(sections, slots, probe_map):
    """Keep the established slot order and count only space consumed by live inputs."""
    discarded_part, _ = map_parts(probe_map)
    discarded = {(source_name(source), section) for section, _, _, source in MAP_INPUT.findall(discarded_part)}
    live = [part for part in sections if (part.file, part.section) not in discarded]
    try:
        packed, remaining = pack_room(sections, slots)
    except ValueError:
        # A section that the probe already discarded cannot make a real gap overflow.
        if len(live) == len(sections):
            raise
        packed, remaining = pack_room(live, slots)
        return packed, remaining, live
    if len(live) == len(sections):
        return packed, remaining, live
    # Keep every selector in the emitted linker script. The final link already
    # garbage-collects these inputs, so their selectors preserve placement.
    live_set = set(live)
    remaining = list(slots)
    for index, parts in packed.items():
        slot = slots[index]
        end = slot.begin
        for part in parts:
            if part in live_set:
                end = ((end + part.alignment - 1) & -part.alignment) + part.size
        remaining[index] = replace(slot, begin=end)
    return packed, remaining, live


def check_placement(link_map, packed, measured, probe_discarded=frozenset()):
    """Every packed input must sit in the gap it was packed into, and no other menu input may be linked:
    a core archive or object left off the packer's arguments, or a member renamed after packing, would
    otherwise become an orphan section the link accepts silently (or drop under --gc-sections)."""
    discarded_part, linked_part = map_parts(link_map)
    discarded = {(source_name(source), section) for section, _, _, source in MAP_INPUT.findall(discarded_part)}
    placed = defaultdict(list)
    for section, address, size, source in MAP_INPUT.findall(linked_part):
        placed[source_name(source), section].append((int(address, 16), int(size, 16)))
    expected = {(part.file, part.section): measured[index] for index, parts in packed.items() for part in parts}
    errors = []
    for file, section in sorted(placed.keys() - expected.keys()):
        if (file, section) in probe_discarded:
            errors.append(f'{file} {section} was discarded in the probe link but retained in the final link '
                          '(gap room would be undercounted)')
        else:
            errors.append(f'{file} {section} is linked but was not given to the menu layout (add its object or '
                          'archive to the packer\'s inputs in build/3ds/Makefile)')
    for (file, section), slot in expected.items():
        where = placed.get((file, section), [])
        if not where and (file, section) in discarded:   # unused: --gc-sections dropped it
            continue
        if len(where) != 1 or not (slot.begin <= where[0][0] and where[0][0] + where[0][1] <= slot.limit):
            errors.append(f'{file} {section} was not linked into its gap {slot.begin:#x}-{slot.limit:#x} '
                          f'(found at {[hex(address) for address, _ in where] or "no address: missing or renamed"})')
    if errors:
        raise ValueError('\n  '.join(['packed menu inputs do not match the link:', *errors]))


def link(script_path, objects, command):
    arm = Path(os.environ['DEVKITARM']) / 'bin/arm-none-eabi-'
    with tempfile.TemporaryDirectory(prefix='menu-layout-', dir=Path.cwd()) as temporary:
        root = Path(temporary)
        script = INCLUDE.sub(lambda include: Path(include[1]).read_text(), script_path.read_text())
        copies = menu_object_copies(objects, root, str(arm), script)
        objects = [copies.get(path, path) for path in objects]
        command = [copies.get(arg, arg) for arg in command]
        if copies:
            print(f'Menu layout: menu objects {sorted(Path(path).name for path in copies)}', flush=True)
        link_in(root, script_path, objects, command, arm)


def link_in(root, script_path, objects, command, arm):
    sections = list(inputs(objects, str(arm) + 'objdump'))
    if not sections and not windows(script_path.read_text()):
        subprocess.run(command, check=True)
        return
    # Include the GBA core's frame pins before locating its padding. Like ld,
    # resolve these paths from the application object directory.
    script = INCLUDE.sub(lambda include: Path(include[1]).read_text(), script_path.read_text())
    for kind in KINDS:
        script = script.replace(f'*(.bb_menu.{kind}.*)', '')
    slots = padding_slots(script)
    profile = root / script_path.name
    elf = root / 'probe.elf'
    # The probe has no window checks: it must link even when a window overflows, to measure it.
    profile.write_text(open_windows(probe_script(script, slots)))
    env = dict(os.environ, TOPDIR=str(root), LC_ALL='C')
    probe = [f'-Wl,-Map,{root / "probe.map"}' if arg.startswith('-Wl,-Map,') else arg for arg in command]
    if not any(arg.startswith('-Wl,-Map,') for arg in probe):
        probe.append(f'-Wl,-Map,{root / "probe.map"}')
    probe[probe.index('-o') + 1] = str(elf)
    subprocess.run(probe, env=env, check=True)
    if report := window_report(elf, script, str(arm) + 'nm', root / 'probe.map', changed_sources()):
        raise ValueError(report)
    measured = measured_slots(elf, slots, str(arm) + 'nm')
    measured_bytes = {kind: sum(slot.limit - slot.begin for slot in measured if slot.kind == kind)
                      for kind in KINDS}
    print(f'Menu layout padding: {measured_bytes}', flush=True)
    packed, remaining, live = pack_live_inputs(sections, measured, (root / 'probe.map').read_text())
    gaps, free = room(script, measured, remaining, live, elf, str(arm))
    gap_alarm(gaps)
    copied = located_objects(objects)
    profile.write_text(packed_script(script, slots, measured, packed, copied))
    maps = [arg.removeprefix('-Wl,-Map,') for arg in command if arg.startswith('-Wl,-Map,')]
    if not maps:
        maps = [str(root / 'final.map')]
        command = [*command, f'-Wl,-Map,{maps[0]}']
    subprocess.run(command, env=env, check=True)
    try:
        # The probe may undercount only if the final link retains a discarded
        # input. Fail the link instead of reporting space occupied by such input.
        live_set = set(live)
        live_placements = {index: [part for part in parts if part in live_set]
                           for index, parts in packed.items()}
        probe_discarded = frozenset((part.file, part.section) for part in sections if part not in live_set)
        check_placement(Path(maps[-1]).read_text(), live_placements, measured, probe_discarded)
    except ValueError:
        output = Path(command[command.index('-o') + 1])
        output.replace(output.with_name(output.name + '.misplaced'))   # make must not keep it
        raise
    used_slots = sum(bool(parts) for parts in live_placements.values())
    print(f'Menu layout: {sum(part.size for part in live)} bytes fit in {used_slots} alignment gaps')
    print(gap_budget.gaps_line(gaps))
    print(f'Menu layout fixed windows: {free}')


if __name__ == '__main__':
    try:
        separator = sys.argv.index('--')
        link(Path(sys.argv[1]), sys.argv[2:separator], sys.argv[separator + 1:])
    except ValueError as error:
        sys.exit(f'menu layout: {error}')
    except subprocess.CalledProcessError as error:
        sys.exit(error.returncode)
