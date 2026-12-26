#!/usr/bin/env python3
"""Mechanical dependency closure for tools/build/host-tests.sh.

Computes conservative diff-based Tier 1 host suites (tools/build/ci.sh tier1).

Usage:
  python3 tools/build/host-suite-deps.py --select BASE..HEAD [--explain]
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]

SOURCE_EXTS = {'.c', '.cc', '.cpp', '.cxx', '.h', '.hpp', '.inc', '.inl', '.def', '.s', '.S'}
SCRIPT_EXTS = {'.sh', '.py', '.mk'}
INCLUDE_RE = re.compile(r'^\s*#\s*include\s*(?:"([^"]+)"|<([^>]+)>)', re.M)
SCRIPT_INCLUDE_RE = re.compile(r'#\s*include\s*(?:"([^"]+)"|<([^>]+)>)')
DASH_INCLUDE_RE = re.compile(r'(?:-include\s+|--include=)(\S+)')
PATH_TOKEN_RE = re.compile(
    r'''(?:["'`\s=(:/}]|^)((?:app|apps|assets|build|core|docs|gba-core|include|modules|overlays|platform|psx3d|systems|tests|tools)/[A-Za-z0-9_./*+{},-]+)'''
)
DIR_TOKEN_RE = re.compile(
    r'''(?:["'`\s=(:/}]|^)((?:app|apps|assets|build|core|docs|gba-core|include|modules|overlays|platform|psx3d|systems|tests|tools)(?:/[A-Za-z0-9_.-]+)*)'''
)

# Always-on save-safety, migration, import, and recovery core: never skipped on any tier.
SAVE_SAFETY_SUITES = frozenset({
    'sd-paths', 'ps1-save-move', 'psx3d-import', 'gba-legacy',
    'gba-move-settled', 'import_metadata_gba', 'gen-tx', 'save-safety',
    'save-service', 'save-slots', 'slot-map', 'save-convert',
    'gba-save-safety', 'gba-state-owner', 'setup-work', 'ps1-continue',
    'ps1-back', 'save-names', 'postcard-delete',
    'gba-identity', 'gba-backup-bound', 'owner-state', 'doodle',
})

# Fast repo/UI/architecture guards: always run on Tier 1 (< 30 s total).
QUICK_GUARD_SUITES = frozenset({
    'shell-guard', 'loose-header-guard', 'ownership-guard', 'include-graph',
    'arch-gates', 'ui-confirm-classes', 'ui-guard', 'ui-follow', 'docs-current',
    'repo-hygiene', 'ui-consistency', 'ui-wording', 'ui-strings', 'card-headers',
    'update-lines', 'credits', 'whats-new', 'title-version', 'app-version',
    'host-runner', 'tier1-select',
})

# Changes to core build/test harness files conservatively run all suites.
GLOBAL_TRIGGER_PREFIXES = (
    'Makefile',
    'apps/breadbox.mk',
    'build/3ds/Makefile',
    'tools/build/',
    'tests/common/',
)


def expand_braces(token):
    m = re.search(r'\{([^{}]+)\}', token)
    if not m:
        return [token]
    pre, body, post = token[:m.start()], m.group(1), token[m.end():]
    out = []
    for part in body.split(','):
        out.extend(expand_braces(pre + part + post))
    return out


def strip_sh_comments(text):
    return '\n'.join(line for line in text.splitlines() if not line.lstrip().startswith('#'))


def parse_suites(host_tests_path):
    """Return [(name, command_text)] in declaration order, handling multiline bash -c blocks."""
    lines = host_tests_path.read_text().splitlines()
    suites = []
    i = 0
    while i < len(lines):
        m = re.match(r'^run\s+(\S+)\s+(.*)$', lines[i])
        if m:
            name, rest = m.group(1), m.group(2)
            cmd_lines = [rest]
            if re.search(r"bash\s+-c\s+'\s*$", rest):
                i += 1
                while i < len(lines):
                    cmd_lines.append(lines[i])
                    if re.match(r"^'\s+", lines[i]) or lines[i].strip() == "'":
                        break
                    i += 1
            suites.append((name, '\n'.join(cmd_lines)))
        i += 1
    return suites


def parse_profile_cc_needs(root):
    cc_wrapper = root / 'tools/build/host-profile-cc.sh'
    if not cc_wrapper.is_file():
        return {}
    text = cc_wrapper.read_text()
    needs = {}
    for m in re.finditer(r'"([A-Za-z0-9_./-]+\.c)\s+([A-Za-z0-9_./-]+\.c)"', text):
        needs.setdefault(m.group(1), set()).add(m.group(2))
    return needs


def repo_files(root):
    """Tracked files (or walked files if root is a non-git temp fixture)."""
    r = subprocess.run(['git', '-C', str(root), 'ls-files'], capture_output=True, text=True)
    if r.returncode == 0 and r.stdout.strip():
        return set(r.stdout.splitlines())
    out = set()
    for p in root.rglob('*'):
        if p.is_file() and '.git' not in p.parts:
            out.add(p.relative_to(root).as_posix())
    return out


def analyze_repo(root=ROOT):
    root = Path(root)
    tracked = repo_files(root)
    by_base = {}
    for p in tracked:
        if Path(p).suffix in SOURCE_EXTS:
            by_base.setdefault(os.path.basename(p), []).append(p)
    needs = parse_profile_cc_needs(root)
    suites = parse_suites(root / 'tools/build/host-tests.sh')

    results = {}
    order = []
    for name, cmd in suites:
        order.append(name)
        deps = set()
        compiled_c = set()
        inc_dirs = set()
        py_dirs = set()
        for m in re.finditer(r'-I(?:\$\{?\w+\}?/)?([A-Za-z0-9_./-]+)', cmd):
            d = m.group(1).rstrip('/')
            if (root / d).is_dir():
                inc_dirs.add(d)
        for m in PATH_TOKEN_RE.finditer(cmd):
            for exp in expand_braces(m.group(1).rstrip('",\'():;{}[]')):
                if exp in tracked:
                    deps.add(exp)

        visited = set()
        queue = list(deps)
        is_repo_wide = False
        inline_texts = [cmd]

        def resolve_includes(src_text, cdir, pattern=INCLUDE_RE):
            search = [cdir] + sorted(inc_dirs) + [
                'include/breadbox', 'systems/common', 'app/ui', 'platform/3ds',
                'core/include', 'core/deps/libretro-common/include',
            ]
            for m in pattern.finditer(src_text):
                inc = m.group(1) or m.group(2)
                resolved = None
                for d in search:
                    if not d:
                        continue
                    cand = os.path.normpath(os.path.join(d, inc))
                    if cand in tracked:
                        resolved = cand
                        break
                if resolved:
                    if resolved not in deps:
                        deps.add(resolved)
                        queue.append(resolved)
                else:
                    # Conservative: when an include basename matches 1+ tracked files, include all candidates.
                    for cand in by_base.get(os.path.basename(inc), ()):
                        if cand not in deps:
                            deps.add(cand)
                            queue.append(cand)

        while queue or inline_texts:
            if inline_texts:
                text = inline_texts.pop()
                cur_rel = None
                cur_suf = '.sh'
                cur_name = ''
            else:
                cur_rel = queue.pop()
                if cur_rel in visited:
                    continue
                visited.add(cur_rel)
                if cur_rel in ('tools/build/host-tests.sh', 'tools/build/host-profile-cc.sh'):
                    continue
                fp = root / cur_rel
                if not fp.is_file() or fp.stat().st_size > 2_000_000:
                    continue
                cur_suf = fp.suffix
                cur_name = fp.name
                if cur_suf not in (SOURCE_EXTS | SCRIPT_EXTS | {'.json', '.txt', '.md'}) and cur_name not in ('Makefile', 'GNUmakefile'):
                    continue
                text = fp.read_text(errors='replace')

            is_script = cur_suf in SCRIPT_EXTS or cur_name in ('Makefile', 'GNUmakefile')
            if is_script:
                nc = strip_sh_comments(text)
                if cur_suf == '.py':
                    if re.search(r'\b(rglob|git\s+ls-files|os\.walk)\b', nc):
                        is_repo_wide = True
                else:
                    if re.search(r'\b(git\s+ls-files|grep\s+-r|find\s+(?:app|systems|include|tests|tools|docs))\b', nc):
                        is_repo_wide = True

                for m in DIR_TOKEN_RE.finditer(nc):
                    d = m.group(1).rstrip('/')
                    if (root / d).is_dir():
                        py_dirs.add(d)

                if cur_rel and cur_suf == '.py':
                    cdir = str(Path(cur_rel).parent)
                    search_py = [cdir] + sorted(py_dirs)
                    for m in re.finditer(r'^\s*(?:from\s+([A-Za-z0-9_]+)\s+import|import\s+([A-Za-z0-9_]+))', text, re.M):
                        mod = m.group(1) or m.group(2)
                        for d in search_py:
                            cand = f'{d}/{mod}.py'
                            if cand in tracked and cand not in deps:
                                deps.add(cand)
                                queue.append(cand)
                for m in re.finditer(r'-I(?:\$\{?\w+\}?/)?([A-Za-z0-9_./-]+)', nc):
                    d = m.group(1).rstrip('/')
                    if (root / d).is_dir():
                        inc_dirs.add(d)
                for m in DASH_INCLUDE_RE.finditer(nc):
                    h = m.group(1).strip('"\'')
                    if h in tracked and h not in deps:
                        deps.add(h)
                        queue.append(h)
                    else:
                        for cand in by_base.get(os.path.basename(h), ()):
                            if cand not in deps:
                                deps.add(cand)
                                queue.append(cand)
                for m in PATH_TOKEN_RE.finditer(nc):
                    raw = m.group(1).rstrip('",\'():;[]')
                    for exp in expand_braces(raw):
                        exp = exp.rstrip('",\'():;{}[]')
                        if exp in ('tools/build/host-tests.sh', 'tools/build/host-profile-cc.sh'):
                            continue
                        if '*' in exp:
                            rx = re.compile('^' + re.escape(exp).replace(r'\*', '[^/]*') + '$')
                            for t in tracked:
                                if rx.match(t) and t not in deps:
                                    deps.add(t)
                                    queue.append(t)
                        elif exp in tracked and exp not in deps:
                            deps.add(exp)
                            queue.append(exp)
                # Scan #include lines inside scripts/heredocs/Python C-string templates too (e.g. theme-values).
                resolve_includes(text, str(Path(cur_rel).parent) if cur_rel else '', SCRIPT_INCLUDE_RE)
                if cur_rel:
                    cdir = str(Path(cur_rel).parent)
                    for m in re.finditer(r'''(?:^|[\s"'/=$({:])([A-Za-z0-9_.-]+\.(?:c|cc|cpp|h|inc|sh|py|json|txt|mk))''', nc, re.M):
                        cand = f'{cdir}/{m.group(1)}'
                        if cand in tracked and cand not in deps:
                            deps.add(cand)
                            queue.append(cand)
                    if re.search(r'(?:\$\w+|\{[^}]+\})\.(?:c|h|inc|sh|py)', nc) and cdir.startswith('tests/') and cdir != 'tests':
                        prefix = cdir + '/'
                        for t in tracked:
                            if t.startswith(prefix) and t not in deps:
                                deps.add(t)
                                queue.append(t)
                    for m in re.finditer(r'(\.\./[A-Za-z0-9_./-]+\.(?:c|cc|cpp|h|inc|sh|py|mk))', nc):
                        cand = os.path.normpath(os.path.join(cdir, m.group(1)))
                        if cand in tracked and cand not in deps:
                            deps.add(cand)
                            queue.append(cand)

            if cur_rel is not None and cur_suf in SOURCE_EXTS:
                compiled_c.add(cur_rel)
                for extra in needs.get(cur_rel, ()):
                    if extra in tracked and extra not in deps:
                        deps.add(extra)
                        queue.append(extra)
                resolve_includes(text, str(Path(cur_rel).parent))

        results[name] = {
            'deps': deps,
            'compiled_c': compiled_c,
            'is_repo_wide': is_repo_wide,
        }
    return order, results, tracked


def select_tier1(changed_files, order, results, tracked):
    """Conservatively compute Tier 1 suites for a list of changed repo-relative paths."""
    all_set = set(order)
    reasons = {}
    for f in changed_files:
        if any(f == p or f.startswith(p) for p in GLOBAL_TRIGGER_PREFIXES):
            return list(order), {s: f'global:{f}' for s in order}, f'global-trigger:{f}'

    selected = set()
    for s in sorted(SAVE_SAFETY_SUITES & all_set):
        selected.add(s)
        reasons[s] = 'always-on-save-safety'
    for s in sorted(QUICK_GUARD_SUITES & all_set):
        selected.add(s)
        reasons.setdefault(s, 'always-on-guard')

    changed_set = set(changed_files)
    # Track which changed files were claimed by at least one real (non-runner-meta) suite's dependency closure.
    meta_suites = frozenset({'tier1-select', 'host-runner'})
    claimed_files = set()

    for name in order:
        info = results[name]
        if info['is_repo_wide']:
            selected.add(name)
            reasons.setdefault(name, 'repo-wide-check')
        direct = info['deps'] & changed_set
        if direct:
            selected.add(name)
            if name not in meta_suites:
                claimed_files |= direct
            reasons.setdefault(name, f'dep:{sorted(direct)[0]}')
            continue
        for cf in changed_files:
            if cf.startswith('tools/layout/') and name in (
                'layout-compare', 'core-literals', 'layout-budget',
                'build-contract', 'trunk-gate', 'app-targets',
            ):
                selected.add(name)
                claimed_files.add(cf)
                reasons.setdefault(name, f'layout:{cf}')
                break
            if cf.startswith('modules/resident/') and any(d.startswith('modules/resident/') for d in info['deps']):
                selected.add(name)
                claimed_files.add(cf)
                reasons.setdefault(name, f'module:{cf}')
                break
            if cf.startswith('overlays/'):
                ov = '/'.join(Path(cf).parts[:2]) + '/'
                if any(d.startswith(ov) for d in info['deps']):
                    selected.add(name)
                    claimed_files.add(cf)
                    reasons.setdefault(name, f'overlay:{cf}')
                    break
            if cf.startswith('assets/romfs/') and any(d.startswith('assets/romfs/') or 'romfs' in d for d in info['deps']):
                selected.add(name)
                claimed_files.add(cf)
                reasons.setdefault(name, f'romfs:{cf}')
                break
            for core_dir in ('core/', 'gba-core/', 'systems/gb/core/', 'systems/nes/core/', 'systems/snes/core/'):
                if cf.startswith(core_dir) and any(d.startswith(core_dir) for d in info['deps']):
                    selected.add(name)
                    claimed_files.add(cf)
                    reasons.setdefault(name, f'core:{cf}')
                    break
            parts = Path(cf).parts
            if len(parts) >= 3 and parts[0] == 'tests':
                sub = f'tests/{parts[1]}/'
                if sub not in ('tests/app/', 'tests/room/', 'tests/gba/', 'tests/gba_dispatch/'):
                    if any(d.startswith(sub) for d in info['deps']):
                        selected.add(name)
                        claimed_files.add(cf)
                        reasons.setdefault(name, f'test-dir:{cf}')
                        break
                elif len(parts) >= 4 and parts[1] == 'app':
                    sub3 = f'tests/app/{parts[2]}/'
                    if any(d.startswith(sub3) for d in info['deps']):
                        selected.add(name)
                        claimed_files.add(cf)
                        reasons.setdefault(name, f'test-dir:{cf}')
                        break

    # Conservative fallback: any changed file outside docs/ that was not claimed by at least one
    # suite's dependency closure falls back to running ALL suites (never silently drops unknown files).
    doc_only_files = frozenset({'README.md', 'CHANGELOG.md', 'LICENSE'})
    for cf in changed_files:
        if cf in claimed_files:
            continue
        if cf.startswith('docs/') or cf in doc_only_files:
            continue
        return list(order), {s: f'unclaimed:{cf}' for s in order}, f'conservative-fallback:{cf}'

    ordered = [s for s in order if s in selected]
    return ordered, reasons, 'selective'


def diff_files(root, spec):
    out = subprocess.check_output(['git', '-C', str(root), 'diff', '--name-only', spec], text=True)
    return [line.strip() for line in out.splitlines() if line.strip()]


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--root', type=Path, default=ROOT)
    ap.add_argument('--select', metavar='BASE..HEAD', required=True)
    ap.add_argument('--explain', action='store_true')
    args = ap.parse_args(argv)

    order, results, tracked = analyze_repo(args.root)
    changed = diff_files(args.root, args.select)
    selected, reasons, mode = select_tier1(changed, order, results, tracked)
    if args.explain:
        print(f'# mode={mode} changed_files={len(changed)} selected={len(selected)}/{len(order)}')
        for s in selected:
            print(f'{s}\t{reasons.get(s, "")}')
    else:
        for s in selected:
            print(s)
    return 0


if __name__ == '__main__':
    sys.exit(main())
