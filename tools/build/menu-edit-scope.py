#!/usr/bin/env python3
"""Tell a developer whether a menu edit stays inside the Home image or changes the app.

Usage:
  python3 tools/build/menu-edit-scope.py [BASE_REF]
  python3 tools/build/menu-edit-scope.py --files PATH... [--base-exports FILE --cand-exports FILE]
  python3 tools/build/menu-edit-scope.py [BASE_REF] --verify-elfs BASE.elf CAND.elf

Reads no git history beyond the single diff against BASE_REF (or no git at all when
--files is given). Reuses the Home image manifest/allowlist (tools/build/menu-overlay.py)
and strict ELF identity verification (tools/layout/check-home-image-identity.py).
"""
import argparse
import importlib.util
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
NON_BINARY_PREFIXES = ('tests/', 'docs/')
IMAGE_CHECKS = (
    'make -j5 image-only'
    ' && python3 tools/build/menu-overlay.py verify build/3ds/BreadBox.elf'
    ' && for s in menu-overlay settings-exit settings-b settings-ui settings-spec;'
    ' do bash tools/build/host-tests.sh "$s" || exit 1; done'
    ' && bash tools/build/ci.sh gates'
)


def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def parse_exports_text(text):
    """Parse an exports.txt allowlist into (required_set, optional_set)."""
    required, optional = set(), set()
    for raw in text.splitlines():
        line = raw.split('#', 1)[0].strip()
        if not line:
            continue
        if line.startswith('?'):
            optional.add(line[1:].strip())
        else:
            required.add(line)
    return required, optional


def diff_exports(base_text, cand_text):
    """Return human-readable reasons if the export allowlist changed symbols."""
    b_req, b_opt = parse_exports_text(base_text)
    c_req, c_opt = parse_exports_text(cand_text)
    b_all, c_all = b_req | b_opt, c_req | c_opt
    added = sorted(c_all - b_all)
    removed = sorted(b_all - c_all)
    reclassified = sorted((b_req & c_opt) | (b_opt & c_req))
    reasons = []
    if added:
        label = 'new import' if len(added) == 1 else 'new imports'
        reasons.append(f'{label} {", ".join(added)}')
    if removed:
        label = 'removed import' if len(removed) == 1 else 'removed imports'
        reasons.append(f'{label} {", ".join(removed)}')
    if reclassified:
        reasons.append(f'changed import optionality {", ".join(reclassified)}')
    return reasons


def home_ownership(tree):
    """Collect image-owned paths, manifests, and export allowlist paths from home/ingame manifests."""
    mo = load_module('menu_overlay', tree / 'tools/build/menu-overlay.py')
    owned = set()
    exports_files = {}
    image_specs = []
    for spec in mo.discover_manifests(tree=tree):
        if spec.get('kind') not in ('home', 'ingame'):
            continue
        image_specs.append(spec)
        spec_dir = spec['_dir']
        for rel in list(spec.get('sources', [])) + list(spec.get('dependencies', [])):
            p = (spec_dir / rel).resolve().relative_to(tree.resolve())
            owned.add(p.as_posix())
        exp = spec.get('exports_file')
        if exp:
            ep = (spec_dir / exp).resolve().relative_to(tree.resolve()).as_posix()
            exports_files[ep] = spec
    return owned, exports_files, image_specs, mo


INCLUDE_RE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.M)
APP_SOURCE_DIRS = ('app', 'platform', 'systems', 'core', 'gba-core', 'modules', 'overlays')


def home_included_headers(tree, home_specs, mo):
    """Collect repo-relative header/.inc paths included by Home image sources (via .d files + #include scan)."""
    root = tree.resolve()
    headers = set()
    search_dirs = [root / 'include/breadbox']
    queue = []
    for spec in home_specs:
        sdir = spec['_dir'].resolve()
        search_dirs.append(sdir)
        for inc in spec.get('include_dirs', []):
            search_dirs.append((root / inc).resolve())
        out_dir = root / 'build/modules' / spec['name']
        for rel in spec.get('sources', []):
            p = (sdir / rel).resolve()
            if p.is_file():
                queue.append(p)
            dep = out_dir / (Path(rel).stem + '.d')
            if dep.is_file():
                for dp in mo.parse_depfile(dep):
                    try:
                        r = dp.resolve().relative_to(root).as_posix()
                        if dp.suffix in ('.h', '.inc'):
                            headers.add(r)
                    except ValueError:
                        pass
    seen = set()
    while queue:
        cur = queue.pop()
        if cur in seen or not cur.is_file():
            continue
        seen.add(cur)
        text = cur.read_text(errors='replace')
        for inc_name in INCLUDE_RE.findall(text):
            for d in (cur.parent, *search_dirs):
                cand = (d / inc_name).resolve()
                if cand.is_file() and cand.is_relative_to(root):
                    rel = cand.relative_to(root).as_posix()
                    if cand.suffix in ('.h', '.inc'):
                        headers.add(rel)
                    if cand not in seen:
                        queue.append(cand)
                    break
    return headers


def header_used_by_app(tree, norm_path, owned):
    """Return True if any non-image app source (or app .d file) includes norm_path."""
    root = tree.resolve()
    target = (root / norm_path).resolve()
    # 1. Check compiled app .d files across active and per-config objdirs when present.
    seen_dirs = set()
    build_root = root / 'build/3ds'
    if build_root.is_dir():
        for cand in (build_root / 'build-breadbox', *sorted(build_root.glob('build-breadbox-*'))):
            if not cand.is_dir():
                continue
            real = cand.resolve()
            if real in seen_dirs:
                continue
            seen_dirs.add(real)
            for dep in real.glob('*.d'):
                if norm_path in dep.read_text(errors='replace'):
                    return True
    # 2. Pure-source scan (works with no build directory): check #include "<basename>" or suffix match.
    bname = target.name
    pat = re.compile(r'^\s*#\s*include\s+["<]([^">]*' + re.escape(bname) + r')[">]', re.M)
    for top in APP_SOURCE_DIRS:
        base = root / top
        if not base.is_dir():
            continue
        for p in base.rglob('*'):
            if p.suffix not in ('.c', '.h', '.inc', '.cpp', '.cc') or not p.is_file():
                continue
            rel = p.resolve().relative_to(root).as_posix()
            if rel in owned or rel == norm_path:
                continue
            txt = p.read_text(errors='replace')
            if bname in txt and pat.search(txt):
                return True
    return False


def git_changed_files(tree, base_ref):
    diff = subprocess.check_output(
        ['git', '-C', str(tree), 'diff', '--name-only', base_ref],
        text=True,
    )
    untracked = subprocess.check_output(
        ['git', '-C', str(tree), 'ls-files', '--others', '--exclude-standard'],
        text=True,
    )
    files = {line.strip() for line in (diff + '\n' + untracked).splitlines() if line.strip()}
    return sorted(files)


def git_show_file(tree, base_ref, rel_path):
    res = subprocess.run(
        ['git', '-C', str(tree), 'show', f'{base_ref}:{rel_path}'],
        capture_output=True, text=True,
    )
    return res.stdout if res.returncode == 0 else ''


def classify(tree, changed_files, exports_diffs=None):
    """Classify changed_files into ('image_only' | 'app_changes', reasons, summary_line)."""
    owned, exports_files, home_specs, mo = home_ownership(tree)
    exports_diffs = exports_diffs or {}
    reasons = []
    image_touched = []
    home_headers = None

    for path in sorted(set(changed_files)):
        norm = Path(path).as_posix().lstrip('./')
        if norm in exports_files:
            if norm in exports_diffs:
                base_text, cand_text = exports_diffs[norm]
                exp_reasons = diff_exports(base_text, cand_text)
                if exp_reasons:
                    reasons.extend(exp_reasons)
            else:
                reasons.append(f'changed export allowlist {norm}')
        elif norm in owned:
            image_touched.append(norm)
        elif norm.startswith(NON_BINARY_PREFIXES):
            continue
        elif Path(norm).suffix in ('.h', '.inc'):
            if home_headers is None:
                home_headers = home_included_headers(tree, home_specs, mo)
            if norm in home_headers:
                if header_used_by_app(tree, norm, owned):
                    reasons.append(f'shared header {norm}')
                else:
                    image_touched.append(norm)
            else:
                reasons.append(f'touched app file {norm}')
        else:
            reasons.append(f'touched app file {norm}')

    if reasons:
        line = f'app changes: full layout checks needed because {"; ".join(reasons)}'
        return 'app_changes', reasons, line

    if not changed_files:
        return 'image_only', [], 'image only: app identical, no files changed (0s)'

    line = f'image only: app identical, run {IMAGE_CHECKS} (~2s build, ~25s checks)'
    return 'image_only', [], line


def verify_elfs(tree, base_elf, cand_elf):
    """Run tools/layout/check-home-image-identity.py --strict-app on two ELFs."""
    cmd = [
        sys.executable,
        str(tree / 'tools/layout/check-home-image-identity.py'),
        '--strict-app',
        str(base_elf),
        str(cand_elf),
    ]
    res = subprocess.run(cmd, capture_output=True, text=True)
    return res.returncode == 0, (res.stdout + res.stderr).strip()


def verify_digest(tree, digest_json, cand_elf):
    """Run tools/layout/check-home-image-identity.py --check-digest on a saved digest and ELF."""
    cmd = [
        sys.executable,
        str(tree / 'tools/layout/check-home-image-identity.py'),
        '--check-digest',
        str(digest_json),
        str(cand_elf),
    ]
    res = subprocess.run(cmd, capture_output=True, text=True)
    return res.returncode == 0, (res.stdout + res.stderr).strip()


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('base', nargs='?', default='HEAD',
                    help='Base commit/ref for git diff (default: HEAD; unused when --files is given)')
    ap.add_argument('--files', nargs='*',
                    help='Explicit changed repo-relative paths (skips git completely)')
    ap.add_argument('--base-exports', type=Path,
                    help='Base exports.txt file to compare against --cand-exports (no git)')
    ap.add_argument('--cand-exports', type=Path,
                    help='Candidate exports.txt file to compare against --base-exports (no git)')
    ap.add_argument('--verify-elfs', nargs=2, metavar=('BASE_ELF', 'CAND_ELF'),
                    help='Verify strict app ELF identity via check-home-image-identity.py')
    ap.add_argument('--verify-digest', nargs=2, metavar=('DIGEST_JSON', 'CAND_ELF'),
                    help='Verify app ELF identity against a saved app-elf-digest.json')
    ap.add_argument('--tree', type=Path, default=ROOT,
                    help='Repository root (defaults to this script\'s repository)')
    args = ap.parse_args(argv)

    tree = args.tree.resolve()
    _, exports_files, _, _ = home_ownership(tree)
    exports_diffs = {}

    if args.files is not None:
        changed = list(args.files)
        if args.base_exports is not None or args.cand_exports is not None:
            if args.base_exports is None or args.cand_exports is None:
                ap.error('--base-exports and --cand-exports must be given together')
            base_text = args.base_exports.read_text()
            cand_text = args.cand_exports.read_text()
            for ep in exports_files:
                if ep in changed:
                    exports_diffs[ep] = (base_text, cand_text)
    else:
        changed = git_changed_files(tree, args.base)
        for ep in exports_files:
            if ep in changed:
                base_text = git_show_file(tree, args.base, ep)
                cand_path = tree / ep
                cand_text = cand_path.read_text() if cand_path.is_file() else ''
                exports_diffs[ep] = (base_text, cand_text)

    kind, _, line = classify(tree, changed, exports_diffs)

    if args.verify_elfs:
        ok, detail = verify_elfs(tree, args.verify_elfs[0], args.verify_elfs[1])
        if not ok:
            print('app changes: full layout checks needed because BreadBox.elf differed outside bb_core_app_id')
            if detail:
                print(detail, file=sys.stderr)
            return 1

    if args.verify_digest:
        ok, detail = verify_digest(tree, args.verify_digest[0], args.verify_digest[1])
        if not ok:
            print('app changes: full layout checks needed because BreadBox.elf differed from saved digest')
            if detail:
                print(detail, file=sys.stderr)
            return 1

    print(line)
    return 0


if __name__ == '__main__':
    sys.exit(main())
