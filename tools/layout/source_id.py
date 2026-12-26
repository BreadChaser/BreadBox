#!/usr/bin/env python3
"""One checksum over the files the program is built from: the name a layout reference has, whatever commit carries them.
  source_id.py [COMMIT]     the checksum of a commit, or of the files as they are here; and whether that is the recorded program

Counted is every tracked file a build can read: a line `mode sha256  path` each, sorted by path, then the sha256 of those lines.
Left out are tests, docs, the texts beside them and the layout records and checks, except the files the build reads there (USED)."""
import hashlib
import json
import os
from pathlib import Path
import stat
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUTSIDE = ('tools/layout/', 'tests/', 'docs/', '.github/')
TEXTS = {'.gitignore', '.gitattributes', 'CONTRIBUTING.md', 'CREDITS', 'LICENSE', 'README.md', 'TESTING.md'}
USED = {'docs/settings.md', 'tests/forwarder/stub_acl.py', 'tests/ui_fit/card_font.json', 'tests/ui_fit/card_lines.py',
        'tests/ui_fit/slot_fonts.py', 'tools/layout/data-pins.json', 'tools/layout/gap_budget.py', 'tools/layout/gap-budget.json',
        'tools/layout/check-home-image-identity.py', 'tools/layout/check-menu-overlays.py'}


def counted(path):
    return path in USED or not (path.startswith(OUTSIDE) or path in TEXTS)


def git(*args, data=None):
    env = {key: value for key, value in os.environ.items() if key not in ('GIT_DIR', 'GIT_WORK_TREE', 'GIT_INDEX_FILE')}
    return subprocess.run(['git', '-C', str(ROOT), *args], input=data, env=env, stdout=subprocess.PIPE, check=True).stdout


def checksum(files):
    """files: {path: (git mode, bytes)}"""
    rows = ''.join(f'{files[path][0]} {hashlib.sha256(files[path][1]).hexdigest()}  {path}\n' for path in sorted(files) if counted(path))
    return hashlib.sha256(rows.encode()).hexdigest()


def of_commit(commit):
    rows = [row.split('\t', 1) for row in git('ls-tree', '-r', '-z', commit).decode().split('\0') if row]
    rows = [(path, *meta.split()) for meta, path in rows if counted(path)]
    if modules := [path for path, _, kind, _ in rows if kind != 'blob']:
        raise ValueError(f'{modules[0]}: sources in another repository have no checksum here')
    data = git('cat-file', '--batch', data=''.join(sha + '\n' for *_, sha in rows).encode())
    files, at = {}, 0
    for path, mode, _, _ in rows:
        end = data.index(b'\n', at)
        size = int(data[at:end].split()[2])
        files[path] = mode, data[end + 1:end + 1 + size]
        at = end + 2 + size
    return checksum(files)


def of_file(path):
    mode = path.lstat().st_mode
    if stat.S_ISLNK(mode):
        return '120000', os.readlink(path).encode()
    return '100755' if mode & 0o100 else '100644', path.read_bytes()


def of_tree():
    return checksum({path: of_file(ROOT / path) for path in git('ls-files', '-z').decode().split('\0') if path and counted(path)})


def unknown():
    """Files here that git neither tracks nor ignores and a build could read: with one, this is not the recorded program."""
    return sorted(path for path in git('ls-files', '-z', '--others', '--exclude-standard').decode().split('\0') if path and counted(path))


def commit_with(wanted):
    """The commit of this history that has these sources: the one checked out, or an earlier one that wrote the record."""
    for commit in dict.fromkeys(['HEAD', *git('rev-list', 'HEAD', '--', 'tools/layout/baseline.json').decode().split()]):
        if of_commit(commit) == wanted:
            return git('rev-parse', commit).decode().strip()
    raise ValueError(f'no commit of this history has the recorded sources {wanted} (a shallow clone has only the last one)')


def main(args):
    have, extra = (of_commit(args[0]), []) if args else (of_tree(), unknown())
    want = json.loads((ROOT / 'tools/layout/baseline.json').read_text())['public_reference'].get('source_sha256')
    same = have == want and not extra
    print(have, '(the recorded program)' if same else '(not the recorded sources)' if have != want
          else f'(not the recorded program: {len(extra)} files git does not know, {extra[0]})')
    return not same


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
