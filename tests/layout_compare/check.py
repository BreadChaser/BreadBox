#!/usr/bin/env python3
"""tools/layout/compare.py's region matching: gap-packed menu code that leaves the library region is not counted, while a
moved library function, a moved core function and a whole-region shift still are."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools/layout'))
from compare import region_deltas  # noqa: E402

LIB = (0x100000, 0x200000)
CORE = (0x300000, 0x400000)
base = {'memcpy': 0x100100, 'strlen': 0x100200, 'page_turn_style_parse': 0x1a0cb4,   # a menu function in a library gap
        'psxRead8': 0x300100, 'gte_mvmva': 0x300200}
unique = dict(base)


def moved(name, to):
    new = {n: [a] for n, a in base.items()}
    new[name] = [to]
    return new


def shifts(new, region, lib=None, frontend=frozenset()):
    return {d: c for d, c in region_deltas(unique, new, *region, lib, frontend).items() if d}


# nothing moved: nothing counted anywhere
same = {n: [a] for n, a in base.items()}
assert shifts(same, LIB, LIB) == {} and shifts(same, CORE) == {}
# the growth fixture took the menu function's gap: it left the library region, so it is not library code
assert shifts(moved('page_turn_style_parse', 0x2d36b8), LIB, LIB) == {}
# a library function that moved inside the library region is still caught
assert shifts(moved('strlen', 0x100210), LIB, LIB) == {0x10: 1}
# a frontend function in a library gap that moved to another gap inside the region is menu code, not a library function;
# the library function that moved alongside it is still caught
assert shifts(moved('page_turn_style_parse', 0x1a2000), LIB, LIB, {'page_turn_style_parse'}) == {}
assert shifts(moved('strlen', 0x100210), LIB, LIB, {'page_turn_style_parse'}) == {0x10: 1}
# so is the whole library region shifting (its end moves with it)
whole = {n: [a + 0x1000] if LIB[0] <= a < LIB[1] else [a] for n, a in base.items()}
assert shifts(whole, LIB, (LIB[0] + 0x1000, LIB[1] + 0x1000)) == {0x1000: 3}
# a pinned core function that moved is caught: the core rule has no library exemption
assert shifts(moved('gte_mvmva', 0x300204), CORE) == {4: 1}
print('layout-compare: ok')
