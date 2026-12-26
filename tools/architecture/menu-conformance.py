#!/usr/bin/env python3
"""Menu and en.txt conformance check across every system under systems/<id>/.

Validates every system adapter (systems/<id>/sys_<id>.c) against the shared menu contract and
the shared description table (assets/romfs/text/en.txt), with a shrinking baseline of known
legacy gaps in tools/architecture/menu-conformance-baseline.json.

Checks performed for every discovered system (gb, gba, nes, ps1, snes, and any future system):
  1. Shared en.txt integrity: non-empty, no malformed lines, no duplicate keys, no empty values.
  2. System descriptor completeness: .abi == BB_SYSTEM_ABI, .id matches folder, .name,
     .short_name, .extensions, .models, .budget, .package.
  3. Shared menu ownership: flags legacy .settings_model, .pause_rows, and .save == NULL.
  4. Common settings parity: every system declares the shared common setting slots
     (screen_size, smoothing, show_fps, rewind, buttons, cheats) with no duplicate keys and
     no disallowed legacy rows (such as per-system "audio").
  5. en.txt help-key coverage: every bb_setting_desc row declares a .desc_key that exists in
     assets/romfs/text/en.txt; every BB_SET_CHOICE value slug (<desc_key>.<slug>, matching
     app/ui/bb_text.c value_name()) exists in en.txt; and every <id>.* description key
     referenced in system settings adapters exists in en.txt.

Baseline rules (shrinking only; never reads git history):
  - Any new conformance gap fails with a one-sentence fix hint.
  - Any fixed gap fails as STALE until removed with --update, keeping the baseline true.
  - --update only shrinks the baseline and refuses any new gap.

Usage:
  python3 tools/architecture/menu-conformance.py             check against baseline
  python3 tools/architecture/menu-conformance.py --summary   print per-system gap counts
  python3 tools/architecture/menu-conformance.py --list      list every gap
  python3 tools/architecture/menu-conformance.py --update    shrink baseline (refuses additions)
"""
import argparse
import importlib.util
import json
import re
import sys
from pathlib import Path

BASELINE_REL = 'tools/architecture/menu-conformance-baseline.json'
TEXT_TABLE_REL = 'assets/romfs/text/en.txt'
FIX_HINT = 'put the words in the shared text file and declare the row in the descriptor'

# Common setting slots expected on every system (accepted legacy aliases on the right).
COMMON_SLOTS = (
    ('screen_size', ('screen_size', 'stretch')),
    ('smoothing', ('filter', 'smoothing', 'smooth')),
    ('show_fps', ('show_fps',)),
    ('rewind', ('rewind',)),
    ('buttons', ('buttons',)),
    ('cheats', ('cheats',)),
)

# Legacy per-system rows that must not appear on any new system and must shrink to zero.
DISALLOWED_SETTING_KEYS = frozenset({'audio'})

# Valid enum names for bb_setting_desc fields.
VALID_KINDS = frozenset({'BB_SET_CHOICE', 'BB_SET_TOGGLE', 'BB_SET_SLIDER', 'BB_SET_ACTION'})
VALID_CATS = frozenset({
    'BB_CAT_DISPLAY', 'BB_CAT_AUDIO', 'BB_CAT_CONTROLS',
    'BB_CAT_SAVES', 'BB_CAT_CHEATS', 'BB_CAT_ADVANCED',
})

# Load the shared C lexer/comment-stripper from sibling system-ui-guard.py without duplicating code.
_GUARD_SPEC = importlib.util.spec_from_file_location(
    '_system_ui_guard', Path(__file__).with_name('system-ui-guard.py')
)
_GUARD = importlib.util.module_from_spec(_GUARD_SPEC)
_GUARD_SPEC.loader.exec_module(_GUARD)


def value_slug(value):
    """Exact Python match for app/ui/bb_text.c value_name()."""
    out = []
    gap = True
    for ch in value or '':
        if ('A' <= ch <= 'Z') or ('a' <= ch <= 'z') or ('0' <= ch <= '9'):
            out.append(ch.lower())
            gap = False
        elif not gap:
            out.append('_')
            gap = True
    return ''.join(out).rstrip('_')


def load_en_txt(root):
    """Parse assets/romfs/text/en.txt -> ({key: value}, [hard_errors])."""
    path = Path(root) / TEXT_TABLE_REL
    if not path.is_file():
        return {}, [f'{TEXT_TABLE_REL}: missing shared text table']
    keys = {}
    errors = []
    for lineno, raw in enumerate(path.read_text(encoding='utf-8', errors='replace').splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith('#'):
            continue
        if '=' not in line:
            errors.append(f'{TEXT_TABLE_REL}:{lineno}: malformed line without "="')
            continue
        k, v = line.split('=', 1)
        if not k or not re.match(r'^[a-z0-9_]+(?:\.[a-z0-9_]+)*$', k):
            errors.append(f'{TEXT_TABLE_REL}:{lineno}: invalid key {k!r}')
            continue
        if not v:
            errors.append(f'{TEXT_TABLE_REL}:{lineno}: empty text for key {k!r}')
            continue
        if k in keys:
            errors.append(f'{TEXT_TABLE_REL}:{lineno}: duplicate key {k!r}')
            continue
        keys[k] = v
    if not keys:
        errors.append(f'{TEXT_TABLE_REL}: no entries found')
    return keys, errors


def parse_designated_struct(tokens, open_brace, close_brace):
    """Return {field_name: [tokens]} for a top-level designated initializer `{ .a = ..., .b = ... }`."""
    fields = {}
    for elem in _GUARD.extract_brace_elements(tokens, open_brace, close_brace):
        if len(elem) >= 4 and elem[0][1] == '.' and elem[1][0] == 'id' and elem[2][1] == '=':
            fields[elem[1][1]] = elem[3:]
    return fields


def find_struct_init(tokens, type_name, var_name=None):
    """Find `{ ... }` initializer for `<type_name> <var_name> ... = { ... }`. Returns (open, close) or None."""
    n = len(tokens)
    for i in range(n):
        if tokens[i] != ('id', type_name):
            continue
        is_extern = (i > 0 and tokens[i - 1][1] == 'extern') or (i > 1 and tokens[i - 2][1] == 'extern')
        if is_extern:
            continue
        if i + 1 >= n or tokens[i + 1][0] != 'id':
            continue
        if var_name is not None and tokens[i + 1][1] != var_name:
            continue
        j = i + 2
        while j < n and tokens[j][1] not in ('=', ';'):
            if tokens[j][1] == '(':
                close = _GUARD.find_matching(tokens, j, '(', ')')
                j = close + 1 if close > j else j + 1
            elif tokens[j][1] == '[':
                close = _GUARD.find_matching(tokens, j, '[', ']')
                j = close + 1 if close > j else j + 1
            else:
                j += 1
        if j < n and tokens[j][1] == '=' and j + 1 < n and tokens[j + 1][1] == '{':
            close = _GUARD.find_matching(tokens, j + 1, '{', '}')
            if close > j + 1:
                return j + 1, close
    return None


def parse_settings_table(tokens, consts, string_arrays):
    """Parse `bb_setting_desc settings[] = { ... }` into list of row dicts."""
    span = find_struct_init(tokens, 'bb_setting_desc')
    if not span:
        return []
    rows = []
    for elem in _GUARD.extract_brace_elements(tokens, span[0], span[1]):
        if not elem:
            continue
        row = {'key': None, 'label': None, 'kind': None, 'category': None,
               'models': None, 'desc_key': None, 'values_name': None, 'values': None}
        if elem[0][1] == '{' and elem[-1][1] == '}':
            inner = elem[1:-1]
            for part in _GUARD.split_top_level_commas(inner):
                if len(part) >= 4 and part[0][1] == '.' and part[1][0] == 'id' and part[2][1] == '=':
                    fname = part[1][1]
                    rhs = part[3:]
                    if fname in ('key', 'label', 'desc_key') and len(rhs) == 1:
                        row[fname] = _GUARD.resolve_str_token(rhs[0], consts)
                    elif fname in ('kind', 'category', 'models') and len(rhs) == 1 and rhs[0][0] == 'id':
                        row[fname] = rhs[0][1]
                    elif fname == 'values' and len(rhs) == 1 and rhs[0][0] == 'id':
                        row['values_name'] = rhs[0][1]
                        row['values'] = string_arrays.get(rhs[0][1])
        elif len(elem) >= 4 and elem[0][0] == 'id' and elem[1][1] == '(':
            # Macro helper like TOGGLE("frame_blend", "LCD ghosting", BB_CAT_DISPLAY)
            close = _GUARD.find_matching(elem, 1, '(', ')')
            args = _GUARD.split_top_level_commas(elem[2:close]) if close > 1 else []
            if len(args) >= 3:
                row['key'] = _GUARD.resolve_str_token(args[0][0], consts) if len(args[0]) == 1 else None
                row['label'] = _GUARD.resolve_str_token(args[1][0], consts) if len(args[1]) == 1 else None
                row['category'] = args[2][0][1] if len(args[2]) == 1 and args[2][0][0] == 'id' else None
                if elem[0][1] == 'TOGGLE':
                    row['kind'] = 'BB_SET_TOGGLE'
                    row['models'] = 'BB_MODEL_ALL'
        if row['key'] or row['label']:
            rows.append(row)
    return rows


def scan_model_desc_keys(sys_dir, sid):
    """Find `<sid>.*` description key string literals in system settings adapters."""
    found = set()
    prefix = f'{sid}.'
    for p in sorted(sys_dir.glob('*settings*.c')):
        cleaned = _GUARD.filter_preprocessor(_GUARD.strip_comments(p.read_text(errors='replace')))
        for kind, val in _GUARD.tokenize(cleaned):
            if kind == 'str' and val.startswith(prefix) and re.match(r'^[a-z0-9_]+\.[a-z0-9_.]+$', val):
                found.add(val)
    return sorted(found)


def check_system(root, sid, en_keys):
    """Return (hard_errors, gaps_set) for systems/<sid>/sys_<sid>.c."""
    hard_errors = []
    gaps = set()
    sys_dir = Path(root) / 'systems' / sid
    adapter = sys_dir / f'sys_{sid}.c'
    if not adapter.is_file():
        return [f'{sid}: missing systems/{sid}/sys_{sid}.c'], gaps

    raw = adapter.read_text(encoding='utf-8', errors='replace')
    cleaned = _GUARD.filter_preprocessor(_GUARD.strip_comments(raw))
    tokens = _GUARD.tokenize(cleaned)
    consts = _GUARD.collect_const_strings(tokens)
    string_arrays = _GUARD.parse_string_arrays(tokens)

    span = find_struct_init(tokens, 'bb_system_t', f'bb_system_{sid}')
    if not span:
        return [f'{sid}: sys_{sid}.c does not define const bb_system_t bb_system_{sid}'], gaps

    desc = parse_designated_struct(tokens, span[0], span[1])

    # Hard structural requirements (never baseline-exempted)
    if desc.get('abi') != [('id', 'BB_SYSTEM_ABI')]:
        hard_errors.append(f'{sid}: .abi must be BB_SYSTEM_ABI')
    if not desc.get('id') or _GUARD.resolve_str_token(desc['id'][0], consts) != sid:
        hard_errors.append(f'{sid}: .id must equal "{sid}"')
    for req in ('name', 'short_name', 'extensions', 'models', 'budget'):
        val = desc.get(req)
        if not val or val == [('id', 'NULL')] or val == [('num', '0')]:
            hard_errors.append(f'{sid}: descriptor missing required .{req}')

    # Shrinkable conformance gaps (tracked in baseline)
    pkg = desc.get('package')
    if not pkg or pkg == [('id', 'NULL')]:
        gaps.add('descriptor:missing-package')

    sm = desc.get('settings_model')
    if sm and sm != [('id', 'NULL')]:
        gaps.add('architecture:uses-settings-model')

    sv = desc.get('save')
    if not sv or sv == [('id', 'NULL')]:
        gaps.add('architecture:missing-shared-save-ops')

    pr = desc.get('pause_rows')
    if pr and pr != [('id', 'NULL')]:
        gaps.add('architecture:uses-custom-pause-rows')

    # Settings descriptor rows
    rows = parse_settings_table(tokens, consts, string_arrays)
    seen_keys = set()
    for row in rows:
        k = row['key']
        if not k or not row['label']:
            hard_errors.append(f'{sid}: setting row missing .key or .label')
            continue
        if k in seen_keys:
            hard_errors.append(f'{sid}: duplicate setting key {k!r}')
        seen_keys.add(k)
        if row['kind'] and row['kind'] not in VALID_KINDS:
            hard_errors.append(f'{sid}: setting {k!r} has unknown kind {row["kind"]}')
        if row['category'] and row['category'] not in VALID_CATS:
            hard_errors.append(f'{sid}: setting {k!r} has unknown category {row["category"]}')
        if k in DISALLOWED_SETTING_KEYS:
            gaps.add(f'setting:disallowed-row:{k}')
        dk = row['desc_key']
        if not dk:
            gaps.add(f'en-txt:missing-desc-key:{k}')
        else:
            if dk not in en_keys:
                hard_errors.append(f'{sid}: setting {k!r} desc_key {dk!r} missing from {TEXT_TABLE_REL}')
            elif row['kind'] == 'BB_SET_CHOICE' and row['values']:
                for choice in row['values']:
                    slug_key = f'{dk}.{value_slug(choice)}'
                    if slug_key not in en_keys:
                        gaps.add(f'en-txt:missing-choice-key:{slug_key}')

    # Common settings parity
    for slot_name, aliases in COMMON_SLOTS:
        if not any(a in seen_keys for a in aliases):
            gaps.add(f'setting:missing-common:{slot_name}')

    # Verify every <sid>.* description key referenced by legacy settings models exists in en.txt
    for mkey in scan_model_desc_keys(sys_dir, sid):
        if mkey not in en_keys:
            hard_errors.append(f'{sid}: settings model references missing {TEXT_TABLE_REL} key {mkey!r}')

    return hard_errors, gaps


def discover_systems(root):
    systems_dir = Path(root) / 'systems'
    if not systems_dir.is_dir():
        return []
    return sorted(
        d.name for d in systems_dir.iterdir()
        if d.is_dir() and d.name != 'common' and (d / f'sys_{d.name}.c').is_file()
    )


def load_baseline(path):
    data = json.loads(Path(path).read_text())
    if not isinstance(data, dict) or not isinstance(data.get('systems'), dict):
        raise ValueError('baseline JSON must contain a "systems" object')
    out = {}
    for sid, items in data['systems'].items():
        if not isinstance(items, list) or not all(isinstance(x, str) and x for x in items):
            raise ValueError(f'system {sid!r} baseline must be a list of non-empty gap keys')
        if len(items) != len(set(items)):
            raise ValueError(f'system {sid!r} baseline contains duplicate entries')
        out[sid] = set(items)
    return out


def write_baseline(path, gaps_by_sys):
    payload = {
        'version': 1,
        'note': (
            'Shrinking baseline of legacy menu and en.txt conformance gaps per system. '
            'The list may only shrink: remove fixed gaps with menu-conformance.py --update.'
        ),
        'systems': {
            sid: sorted(gaps)
            for sid, gaps in sorted(gaps_by_sys.items())
            if gaps
        },
    }
    Path(path).parent.mkdir(parents=True, exist_ok=True)
    Path(path).write_text(json.dumps(payload, indent=2) + '\n')


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--root', default=str(Path(__file__).resolve().parents[2]),
                    help='repository root to check')
    ap.add_argument('--baseline', default=None,
                    help='baseline JSON path (default: <root>/tools/architecture/menu-conformance-baseline.json)')
    ap.add_argument('--update', action='store_true',
                    help='shrink baseline to match current tree (refuses any new gap)')
    ap.add_argument('--list', action='store_true',
                    help='list every conformance gap')
    ap.add_argument('--summary', action='store_true',
                    help='print per-system gap totals')
    args = ap.parse_args(argv)

    root = Path(args.root).resolve()
    baseline_path = Path(args.baseline) if args.baseline else root / BASELINE_REL

    systems = discover_systems(root)
    if not systems:
        print(f'menu-conformance: FAIL no systems found under {root}/systems', file=sys.stderr)
        return 1

    en_keys, hard_errors = load_en_txt(root)
    gaps_by_sys = {}
    for sid in systems:
        sys_hard, sys_gaps = check_system(root, sid, en_keys)
        hard_errors.extend(sys_hard)
        gaps_by_sys[sid] = sys_gaps

    total_gaps = sum(len(v) for v in gaps_by_sys.values())

    if args.list:
        for sid, gaps in sorted(gaps_by_sys.items()):
            for g in sorted(gaps):
                print(f'{sid}\t{g}')

    if args.summary:
        for sid in systems:
            print(f'  {sid:<8s} {len(gaps_by_sys[sid]):4d}')
        print(f'  {"TOTAL":<8s} {total_gaps:4d}')

    for err in hard_errors:
        print(f'FAIL {err} — {FIX_HINT}')

    if args.update:
        if hard_errors:
            print(f'menu-conformance: FAIL {len(hard_errors)} hard errors; fix them before --update', file=sys.stderr)
            return 1
        if baseline_path.exists():
            try:
                stored = load_baseline(baseline_path)
            except Exception as exc:
                print(f'menu-conformance: FAIL unusable baseline {baseline_path}: {exc}', file=sys.stderr)
                return 1
            new_gaps = []
            for sid, gaps in sorted(gaps_by_sys.items()):
                for g in sorted(gaps - stored.get(sid, set())):
                    new_gaps.append(f'{sid}: {g} — {FIX_HINT}')
            if new_gaps:
                for line in new_gaps:
                    print('NEW  ' + line, file=sys.stderr)
                print('menu-conformance: --update only shrinks the baseline; fix new gaps instead', file=sys.stderr)
                return 1
        write_baseline(baseline_path, gaps_by_sys)
        print(f'menu-conformance: wrote baseline ({total_gaps} gaps across {len(systems)} systems) to {baseline_path}')
        return 0

    if not baseline_path.exists():
        print(f'menu-conformance: FAIL baseline missing ({baseline_path}); run with --update to create it', file=sys.stderr)
        return 1

    try:
        stored = load_baseline(baseline_path)
    except Exception as exc:
        print(f'menu-conformance: FAIL unusable baseline {baseline_path}: {exc}', file=sys.stderr)
        return 1

    additions, stale = [], []
    all_sids = sorted(set(gaps_by_sys) | set(stored))
    for sid in all_sids:
        cur = gaps_by_sys.get(sid, set())
        want = stored.get(sid, set())
        for g in sorted(cur - want):
            additions.append(f'{sid}: {g} — {FIX_HINT}')
        for g in sorted(want - cur):
            stale.append(
                f'{sid}: stale baseline gap {g} — '
                'remove it with: python3 tools/architecture/menu-conformance.py --update'
            )

    for line in additions:
        print('NEW  ' + line)
    for line in stale:
        print('STALE ' + line)

    summary_str = ', '.join(f'{sid}={len(gaps_by_sys[sid])}' for sid in systems)
    if hard_errors or additions or stale:
        print(
            f'menu-conformance: FAIL ({len(hard_errors)} hard, {len(additions)} new, {len(stale)} stale; '
            f'{len(systems)} systems: {summary_str})',
            file=sys.stderr,
        )
        return 1

    print(f'menu-conformance: PASS ({len(systems)} systems, {len(en_keys)} en.txt keys, {total_gaps} baseline gaps: {summary_str})')
    return 0


if __name__ == '__main__':
    sys.exit(main())
