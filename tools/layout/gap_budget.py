"""The alignment-gap budget: how much room the gaps still have for marked menu code, constants, data and
late zeroed state, per build kind (shipping, gb_on, nes_on, folders_on).

The link (tools/build/menu-layout.py) prints one line `Menu layout gaps: {json}` with, per kind, the gap
room in total (after the unmarked code in the fixed windows), what marked definitions use and what is free.
It warns under the alarm's `warn` and fails under its `fail` (gap-budget.json `alarm`).

The bookkeeping never makes two branches edit the same line:
- gap-budget.json `free` is the free room measured at one base commit (`base`). Branches do not edit it.
- Every branch that takes (or frees) room declares that draw in a file of its own,
  tools/layout/gap-budget.d/<feature>.json: {"shipping": {"text": 8512, "rodata": 280}, "gb_on": {...}}
  (bytes taken; negative frees; omitted kinds are 0). The files stay in trunk after the merge. A file without
  "gb_on" takes its shipping draw in the Game Boy build too. The NES build starts from the Game Boy
  build, and a declaration only needs "nes_on" when its draw differs in that build. The folder layout
  (folders_on: SD folders and Save Slots, -DBB_NEW_GAME_FOLDERS=1) starts from the NES build the same way.
- The layout gate requires: measured free == base free - the sum of every declaration in the tree, within
  `tolerance` bytes per kind; and the measured free room above the alarm floors.
Two branches that each add their own file rebase onto each other without a conflict and without editing a
number again. `--summary` prints the base, every declaration and the projected free room; `merge-check`
(tools/build/merge-to-trunk.sh) refuses a merge whose projected room would cross a fail floor.

  python3 tools/layout/gap_budget.py check KIND BUILD.log   (KIND: shipping (folders_on ledger), gb_on or nes_on)
  python3 tools/layout/gap_budget.py --summary | merge-check [REV]
  python3 tools/layout/gap_budget.py fixture BUILD.log PERCENT   (check.sh: growth fixture sizes)
"""
import json
from pathlib import Path
import re
import subprocess
import sys

KINDS = ('text', 'rodata', 'data', 'late_bss')
BUILDS = ('shipping', 'gb_on', 'nes_on', 'folders_on')
INHERIT = {'gb_on': 'shipping', 'nes_on': 'gb_on', 'folders_on': 'nes_on'}
PROFILES = {'shipping': 'folders_on'}  # immutable historical ledger keys
CHECK_KINDS = ('shipping', 'gb_on', 'nes_on')
FILE = Path(__file__).with_name('gap-budget.json')
DRAWS = Path(__file__).with_name('gap-budget.d')
LINE = re.compile(r'^Menu layout gaps: (\{.*\})$', re.M)


def draws(folder=DRAWS):
    """{feature: {build kind: {kind: bytes}}} from gap-budget.d."""
    found = {}
    for path in sorted(Path(folder).glob('*.json')) if Path(folder).is_dir() else ():
        entry = json.loads(path.read_text())
        for build, sizes in entry.items():
            if build not in BUILDS or set(sizes) - set(KINDS) or not all(
                    isinstance(v, int) for v in sizes.values()):
                raise ValueError(f'{path}: expected builds {BUILDS} with kinds {KINDS}')
        found[path.stem] = entry
    return found


def at_revision(rev):
    """(budget, declarations) as committed at a git revision (merge-to-trunk.sh checks the branch head)."""
    def show(path):
        return subprocess.check_output(['git', 'show', f'{rev}:{path}'], text=True)
    names = subprocess.check_output(['git', 'ls-tree', '--name-only', rev, 'tools/layout/gap-budget.d/'],
                                    text=True).split()
    declared = {Path(name).stem: json.loads(show(name)) for name in names if name.endswith('.json')}
    return json.loads(show('tools/layout/gap-budget.json')), declared


def resolve(build, entry):
    """Find the recorded values for this build or its nearest baseline."""
    while build not in entry and build in INHERIT:
        build = INHERIT[build]
    return entry.get(build)


def drawn(build, declared):
    """Bytes each declaration takes in the selected build."""
    entries = [resolve(build, entry) or {} for entry in declared.values()]
    return {kind: sum(entry.get(kind, 0) for entry in entries) for kind in KINDS}


def expected(build, budget, declared):
    """The free room the tree should measure: base minus every declared draw (None without a base)."""
    base = resolve(build, budget['free'])
    if base is None:
        return None
    total = drawn(build, declared)
    return {kind: base[kind] - total[kind] for kind in KINDS}


def feature_name():
    """This tree's branch name, the default declaration file name."""
    try:
        name = subprocess.check_output(['git', 'rev-parse', '--abbrev-ref', 'HEAD'], text=True,
                                       stderr=subprocess.DEVNULL, cwd=Path(__file__).parent).strip()
    except (OSError, subprocess.CalledProcessError):
        name = ''
    return re.sub(r'[^\w.-]+', '-', name).strip('-') if name and name != 'HEAD' else 'your-feature'


def load(path=FILE):
    return json.loads(Path(path).read_text())


def gaps_line(room):
    """The line the link prints: room = {kind: {'total', 'marked', 'free'}}."""
    return 'Menu layout gaps: ' + json.dumps(room, sort_keys=True)


def parse(log_text):
    """The last gap line of a build log, or None when the link did not pack (no menu layout)."""
    found = LINE.findall(log_text)
    return json.loads(found[-1]) if found else None


def alarms(room, budget):
    """(warnings, failures) for free room under the alarm floors."""
    warnings, failures = [], []
    for kind, floor in budget['alarm'].items():
        free = room[kind]['free']
        if free < floor['fail']:
            failures.append(f'{kind} gap room {free} B is under the fail floor {floor["fail"]} B')
        elif free < floor['warn']:
            warnings.append(f'{kind} gap room {free} B is under the warning floor {floor["warn"]} B')
    return warnings, failures


def table(room, want):
    rows = [f'  {"kind":8} {"total":>8} {"marked":>8} {"free":>8} {"expected":>9} {"off by":>8}']
    for kind in KINDS:
        entry = room[kind]
        goal = want.get(kind) if want else None
        change = '' if goal is None else f'{entry["free"] - goal:+d}'
        rows.append(f'  {kind:8} {entry["total"]:8d} {entry["marked"]:8d} {entry["free"]:8d} '
                    f'{"-" if goal is None else goal:>9} {change:>8}')
    return '\n'.join(rows)


def check(build, log_text, budget, declared=None):
    """(ok, message) for one build kind's measured gap room against base minus the declared draws."""
    declared = draws() if declared is None else declared
    room = parse(log_text)
    if room is None:
        return True, f'gap budget {build}: this build did not pack menu code (no gap room line); nothing to check'
    want = expected(build, budget, declared)
    lines = [f'gap budget {build} (bytes; expected = base {budget.get("base", "?")} minus '
             f'{len(declared)} declared draws in tools/layout/gap-budget.d):', table(room, want)]
    if want is None:
        lines.append(f'FAIL gap budget {build}: no base. Record "free": {{"{build}": '
                     + json.dumps({k: room[k]['free'] for k in KINDS}) + '} in tools/layout/gap-budget.json')
        return False, '\n'.join(lines)
    tolerance = budget.get('tolerance', 256)
    off = {kind: room[kind]['free'] - want[kind] for kind in KINDS if abs(room[kind]['free'] - want[kind]) > tolerance}
    warnings, failures = alarms(room, budget)
    lines += [f'WARN {line}' for line in warnings] + [f'FAIL {line}' for line in failures]
    if off:
        name = feature_name()
        mine = resolve(build, declared.get(name, {})) or {}
        fix = {kind: mine.get(kind, 0) - off.get(kind, 0) for kind in KINDS if mine.get(kind, 0) - off.get(kind, 0)}
        lines.append(f'FAIL gap budget {build}: measured free room differs from the declarations by {off} '
                     f'(tolerance {tolerance} B). Declare this branch\'s draw in tools/layout/gap-budget.d/{name}.json: '
                     + json.dumps({build: fix}) + ' (bytes taken; it shows in the diff and conflicts with no other branch)')
    else:
        lines.append(f'gap budget {build}: matches the declarations')
    return not off and not failures, '\n'.join(lines)


def summary(budget, declared):
    lines = [f'gap budget base {budget.get("base", "?")} (tools/layout/gap-budget.json), '
             f'{len(declared)} declared draws (tools/layout/gap-budget.d; shipping product = folders_on):']
    for build in BUILDS:
        base = resolve(build, budget['free'])
        if base is None:
            lines.append(f'  {build}: no base yet')
            continue
        lines.append(f'  {build} base free: ' + json.dumps(base))
        for name, entry in declared.items():
            if build in entry:   # an empty gb_on entry takes nothing there (not its shipping draw)
                lines.append(f'    {name}: takes ' + json.dumps(entry[build]))
            elif inherited := resolve(build, entry):
                lines.append(f'    {name}: takes inherited draw ' + json.dumps(inherited))
        lines.append(f'  {build} projected free: ' + json.dumps(expected(build, budget, declared)))
    return '\n'.join(lines)


def merge_check(budget, declared):
    """Failures: a build kind whose projected free room (base minus all declarations) is under a fail floor."""
    failures = []
    for build in BUILDS:
        want = expected(build, budget, declared)
        if want is None:
            continue
        failures += [f'{build}: {line}' for line in alarms({k: {'free': v} for k, v in want.items()}, budget)[1]]
    return failures


STRING = 88  # bytes of one fixture string literal with its alignment


def fixture(room, percent):
    """Growth fixture sizes that fill percent of the free gap room of each kind: (256-byte functions,
    512-byte constant tables, 256-byte data arrays, late zeroed bytes, string literals, the over-full count of
    256-byte functions). The fixed parts (a 64-byte zeroed array, one int, a small constructor) fit the rest."""
    fill = percent / 100
    strings = 24 if room['rodata']['free'] * fill >= 4096 else 4
    consts = max(0, int(room['rodata']['free'] * fill - strings * STRING) // 512)
    data = max(0, int(room['data']['free'] * fill) // 256 - 1)
    late = max(16, int(room['late_bss']['free'] * fill) - 64)
    return (int(room['text']['free'] * fill) // 256, consts, data, late, strings, room['text']['free'] // 256 + 16)


def main(argv):
    if argv[1:] == ['--summary']:
        print(summary(load(), draws()))
        return 0
    if argv[1:2] == ['merge-check'] and len(argv) <= 3:
        budget, declared = at_revision(argv[2]) if len(argv) == 3 else (load(), draws())
        failures = merge_check(budget, declared)
        print(summary(budget, declared))
        for line in failures:
            print(f'FAIL projected gap room: {line}')
        return 1 if failures else 0
    if len(argv) == 4 and argv[1] == 'fixture':
        room = parse(Path(argv[2]).read_text(errors='replace'))
        if room is None:
            sys.exit('gap_budget.py: the build log has no "Menu layout gaps" line')
        print(*fixture(room, int(argv[3])))
        return 0
    if len(argv) != 4 or argv[1] != 'check':
        sys.exit('usage: gap_budget.py check KIND BUILD.log | --summary | merge-check [REV] | fixture BUILD.log PERCENT')
    if argv[2] not in CHECK_KINDS:
        sys.exit(f'gap_budget.py: unsupported check kind {argv[2]!r} (expected one of {", ".join(CHECK_KINDS)})')
    ok, message = check(PROFILES.get(argv[2], argv[2]), Path(argv[3]).read_text(errors='replace'), load())
    print(message)
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main(sys.argv))
