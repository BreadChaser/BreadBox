#!/usr/bin/env python3
"""shrink_fixture.py BASE.elf BASE.map PROFILE MIN_BYTES | --check BASE.elf SHRUNK.elf: shrink the frontend's zeroed state in a layout-check copy.

The largest frontend objects' zeroed variables (objects the linker profile does not place by name) leave the
zeroed-state window for a section outside the image, until at least MIN_BYTES have left. The link is a test
only (never run): it proves that a smaller window keeps every pinned address, the TLS block and what follows.
The profile is rewritten in place; the moved objects and bytes are printed."""
from collections import Counter
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import compare  # noqa: E402

WILDCARDS = '\t\t*(.bss)\n\t\t*(.bss.*)\n'
OUTSIDE = 0xE1F00000  # far above the image and unlike any constant (0x40000000 is 2.0f); the test link is never run


def placed(path):
    """(address, size, input section, object) of the map's input sections (a one-line or two-line entry)."""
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
        yield int(address, 16), int(size, 16), name, file


def victims(elf, map_path, profile, need):
    image = compare.load(elf)
    lo, hi = compare.one(image, '__psx3d_frontend_bss_start'), compare.one(image, '__tls_start')
    sizes, first = Counter(), {}
    for address, size, section, file in placed(map_path):
        name = Path(file).name
        if (lo <= address < hi and size and section.startswith('.bss') and re.fullmatch(r'[\w.-]+\.o', name)
                and not re.search(r'(?<![\w.-])' + re.escape(name) + r'\(', profile)):
            sizes[name] += size
            first[name] = min(first.get(name, address), address)
    # From the end of the window back: only the window's tail shrinks, so the test sees exactly what the pad
    # must hold (the TLS block and everything after it), and no frontend variable slides down inside the window.
    chosen, total = [], 0
    for name in sorted(sizes, key=lambda name: -first[name]):
        if total >= need:
            break
        chosen.append(name)
        total += sizes[name]
    if total < need:
        sys.exit(f'shrink_fixture: only {total} bytes of movable frontend zeroed state, {need} needed')
    return chosen, total


def shrink(profile, names):
    if profile.count(WILDCARDS) != 1:
        sys.exit('shrink_fixture: the frontend .bss wildcards changed in the linker profile')
    excluded = ' '.join(f'*{name}' for name in names)
    profile = profile.replace(WILDCARDS, f'\t\t*(EXCLUDE_FILE ({excluded}) .bss)\n'
                              f'\t\t*(EXCLUDE_FILE ({excluded}) .bss.*)\n')
    rules = ''.join(f'*{name}(.bss .bss.*) ' for name in names)
    end = profile.rindex('}')
    return profile[:end] + f'\t.layout_shrunk {OUTSIDE:#x} (NOLOAD) : {{ {rules}}} :NONE\n' + profile[end:]


def unmoved(base_path, new_path):
    """Failures: an address at or after the base's TLS block whose names differ in NEW (outside the test section)."""
    base, new = compare.load(base_path), compare.load(new_path)
    start = compare.one(base, '__tls_start')
    view = lambda image: {at: names for at, names in image['exact'].items() if start <= at < OUTSIDE}
    a, b = view(base), view(new)
    return [f'{at:#x}: {sorted(a.get(at, ()))} -> {sorted(b.get(at, ()))}' for at in sorted(set(a) | set(b))
            if a.get(at) != b.get(at)]


def main(argv):
    if len(argv) == 4 and argv[1] == '--check':
        failures = unmoved(argv[2], argv[3])
        if failures:
            sys.exit('FAIL after a smaller zeroed-state window these addresses changed:\n  ' + '\n  '.join(failures[:20]))
        print('PASS the TLS block and every address after the zeroed-state window kept their names')
        return
    if len(argv) != 5:
        sys.exit(__doc__.split('\n')[0])
    elf, map_path, profile_path, need = argv[1], argv[2], Path(argv[3]), int(argv[4])
    profile = profile_path.read_text()
    names, total = victims(elf, map_path, profile, need)
    profile_path.write_text(shrink(profile, names))
    print(f'{total} bytes of zeroed state moved out of the window: {" ".join(names)}')


if __name__ == '__main__':
    main(sys.argv)
