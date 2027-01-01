#!/usr/bin/env python3
"""The checksum of the program's sources: which files count, that it follows content only, and that history finds them again."""
import contextlib
import io
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/layout'))
import source_id

for path in ('core/libpcsxcore/cdrom.c', 'gba-core/cpu.cc', 'app/ui/main.c', 'assets/romfs/x', 'Makefile', 'build/3ds/Makefile', 'images/home/exports.txt',
             'tools/build/system-linker.py', 'CHANGELOG.md', 'tests/forwarder/stub_acl.py', 'a-new-folder/x.c',
             'tools/layout/data-pins.json', 'tools/layout/gap_budget.py', 'tools/layout/gap-budget.json', 'tools/layout/check-home-image-identity.py'):
    assert source_id.counted(path), path
for path in ('tools/layout/accepted-changes.json', 'tools/layout/baseline.json', 'tests/core/run.sh', 'docs/building.md', 'README.md', '.github/workflows/build.yml'):
    assert not source_id.counted(path), path
# Every file of tools/layout that the build, or the check it ends with, names is counted.
for script in ('Makefile', 'build/3ds/Makefile', 'tools/build/system-linker.py', 'tools/build/menu-layout.py', 'tools/layout/check-home-image-identity.py'):
    for path in re.findall(r'(?:TOPDIR|CURDIR)\)/../../(tools/layout/[\w.-]+)|ROOT */ *.(tools/layout/[\w.-]+)', (ROOT / script).read_text()):
        assert source_id.counted(''.join(path)), (script, path)
# The build's own checks read a document and files of the tests: they must run where only counted files are.
with tempfile.TemporaryDirectory() as folder:
    for path in subprocess.check_output(['git', '-C', str(ROOT), 'ls-files', '-z'], text=True).split('\0'):
        if path and source_id.counted(path) and not path.startswith(('core/deps/', 'gba-core/')):
            (Path(folder) / path).parent.mkdir(parents=True, exist_ok=True)
            (Path(folder) / path).write_bytes((ROOT / path).read_bytes())
    for tool in (['tools/build/changelog.py', 'CHANGELOG.md', 'apps/breadbox/version.h', 'notes.h'], ['tools/presets/check.py']):
        subprocess.run([sys.executable, *tool], cwd=folder, check=True)
plain = lambda data: ('100644', data)
one = {'core/a.c': plain(b'1'), 'app/b.c': plain(b'2'), 'tests/t.py': plain(b'3')}
assert source_id.checksum(one) == source_id.checksum(dict(reversed(one.items()), **{'tests/t.py': plain(b'4'), 'tools/layout/x.json': plain(b'5')}))
for other in ({**one, 'core/a.c': plain(b'2')}, {**one, 'core/new.c': plain(b'')}, {'core/A.c': plain(b'1'), 'app/b.c': plain(b'2')},
              {'core/a.c': plain(b'2'), 'app/b.c': plain(b'1')}, {**one, 'core/a.c': ('100755', b'1')}, {**one, 'core/a.c': ('120000', b'1')}):
    assert source_id.checksum(other) != source_id.checksum(one)

with tempfile.TemporaryDirectory() as folder:
    source_id.ROOT = root = Path(folder)
    git = lambda *args: subprocess.run(['git', '-C', folder, '-c', 'user.name=x', '-c', 'user.email=x@example.invalid', *args], check=True, capture_output=True, text=True,
                                       env={k: v for k, v in os.environ.items() if not k.startswith('GIT_')}).stdout.strip()
    def commit(files):
        for name, data in files.items():
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_bytes(data)
        git('add', '-A')
        git('commit', '-q', '--allow-empty', '-m', 'x')
        return git('rev-parse', 'HEAD')
    git('init', '-q')
    program = commit({'core/a b.c': b'line\n', 'app/empty.c': b'', 'assets/raw': bytes(range(256)) * 3})
    wanted = source_id.of_commit('HEAD')
    assert wanted == source_id.of_tree()
    recorded = commit({'tools/layout/baseline.json': b'{}', 'docs/x.md': b'x'})
    assert source_id.of_commit('HEAD') == wanted and source_id.commit_with(wanted) == recorded      # the recording commit changes nothing
    commit({'core/a b.c': b'later\n'})
    commit({'docs/x.md': b'y'})
    assert source_id.of_commit('HEAD') != wanted and source_id.commit_with(wanted) == recorded       # found again from later work
    (root / 'core/a b.c').write_bytes(b'line\n')
    assert source_id.of_tree() == wanted and source_id.of_commit('HEAD') != wanted            # the files as they are here
    # What the tool says about the files here: the recorded program only without a file git does not know, with modes and links as recorded.
    def says(*args):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            code = source_id.main(list(args))
        assert (code == 0) == ('(the recorded program)' in out.getvalue())
        return out.getvalue().split('(')[1]
    (root / 'tools/layout/baseline.json').write_text(json.dumps(dict(public_reference=dict(source_sha256=wanted))))
    assert says() == 'the recorded program)\n' and says(recorded) == 'the recorded program)\n' and says('HEAD').startswith('not the recorded sources')
    (root / 'app/new.c').write_bytes(b'')
    assert says() == 'not the recorded program: 1 files git does not know, app/new.c)\n'
    (root / 'app/new.c').rename(root / 'docs/new.c')
    assert says() == 'the recorded program)\n'
    (root / 'app/empty.c').chmod(0o755)
    assert says().startswith('not the recorded sources')
    (root / 'app/empty.c').chmod(0o644)
    (root / 'core/a b.c').unlink()
    (root / 'core/a b.c').symlink_to('line\n')      # a link that reads like the file did
    assert says().startswith('not the recorded sources')
    try:
        source_id.commit_with('0' * 64)
        raise AssertionError('sources nobody has were found')
    except ValueError as error:
        assert 'no commit of this history' in str(error)
    del program

# The public repository gets each release as one commit, without the commits before it. While this tree has the version of the
# recorded reference, the recorded sources must therefore be its own: found where this tree is the only commit there is.
# (A record of an earlier commit was found here and nowhere else: the 0.9.6.1 export stopped at it.)
public = json.loads((ROOT / 'tools/layout/baseline.json').read_text())['public_reference']
version = re.search(r'^#define BB_VERSION "([0-9.]+)"$', (ROOT / 'apps/breadbox/version.h').read_text(), re.M)[1]
# A later commit may correct texts of that release: then its history has the recorded sources, and no other counted file differs.
TEXT_ONLY = {'CHANGELOG.md', 'tools/compat_pages.py'}


def texts_after(wanted):
    """The commit with the recorded sources, when this tree differs from it in texts only."""
    base = source_id.commit_with(wanted)
    changed = {path for path in source_id.git('diff', '--name-only', '--no-renames', '-z', base).decode().split('\0') if path and source_id.counted(path)}
    assert changed <= TEXT_ONLY, f'sources changed after the recorded {base[:12]}: {sorted(changed - TEXT_ONLY)}'
    return base


with tempfile.TemporaryDirectory() as folder:
    source_id.ROOT = root = Path(folder)
    commit = lambda: source_id.git('-c', 'user.name=x', '-c', 'user.email=x@example.invalid', 'commit', '-q', '-m', 'x')
    source_id.git('init', '-q')
    (root / 'tools/layout').mkdir(parents=True)
    for path, text in (('a.c', '1'), ('CHANGELOG.md', 'old'), ('tools/layout/baseline.json', '{}')):
        (root / path).write_text(text)
    source_id.git('add', '-A')
    commit()
    first, wanted = source_id.git('rev-parse', 'HEAD').decode().strip(), source_id.of_commit('HEAD')
    (root / 'CHANGELOG.md').write_text('new')
    source_id.git('add', '-A')
    commit()
    assert source_id.of_commit('HEAD') != wanted and texts_after(wanted) == first
    (root / 'a.c').write_text('2')
    source_id.git('add', '-A')
    commit()
    try:
        texts_after(wanted)
    except AssertionError as error:
        assert "['a.c']" in str(error)
    else:
        raise SystemExit('a changed source passed as a text')
source_id.ROOT = ROOT

if public['version'] == version and source_id.of_tree() != public['source_sha256']:
    print(f'the {version} reference is {texts_after(public["source_sha256"])[:12]}, this tree corrects its texts only PASS')
elif public['version'] == version:
    source_id.ROOT = ROOT
    tracked = [path for path in source_id.git('ls-files', '-z').decode().split('\0') if path and (ROOT / path).is_symlink() | (ROOT / path).is_file()]
    with tempfile.TemporaryDirectory() as folder:
        source_id.ROOT = root = Path(folder)
        for path in tracked:
            (root / path).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / path, root / path, follow_symlinks=False)
        source_id.git('init', '-q')
        source_id.git('add', '-A', '-f')
        source_id.git('-c', 'user.name=x', '-c', 'user.email=x@example.invalid', 'commit', '-q', '-m', 'one commit')
        assert source_id.commit_with(public['source_sha256']) == source_id.git('rev-parse', 'HEAD').decode().strip()
    print(f'the {version} reference is this tree: found in a repository of one commit PASS')
else:
    print(f'the reference is {public["version"]}, this tree is {version}: its sources are in the public history of that release')
print('source checksum: content only, records and tests left out, found again in history PASS')
