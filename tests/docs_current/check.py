#!/usr/bin/env python3
"""Documentation must not describe retired targets or an old system ABI."""
import re
import sys
from pathlib import Path
from urllib.parse import unquote, urlsplit
root = Path(__file__).resolve().parents[2]
abi = re.search(r'#define\s+BB_SYSTEM_ABI\s+(\d+)', (root / 'include/breadbox/bb_system.h').read_text()).group(1)
layer = (root / 'docs/dev/system-layer.md').read_text()
assert f'`BB_SYSTEM_ABI` is **{abi}**' in layer, f'system-layer.md must name ABI {abi}'
assert f'(ABI {abi})' in layer
# Current build docs: no APP switch, no PSX3D build target.
retired = re.compile(r'make (?:-j\d+ )?APP=|\bmake both\b|APP=psx3d bash|psx3d/PSX3D\.(?:3dsx|elf|cia)')
for name in ('README.md', 'docs/building.md', 'docs/dev/new-system.md'):
    text = (root / name).read_text()
    # building.md names the rejected switch once, on purpose.
    text = text.replace('`APP=psx3d` is rejected', '')
    m = retired.search(text)
    assert not m, f'{name}: retired build instruction {m.group(0)!r}'
readme = (root / 'README.md').read_text()
assert 'real hardware qualification is pending' not in readme
assert 'built from the same source tree as PSX3D' not in readme
assert 'Game Boy Advance has its own emulator and renderer' in readme, 'README must say GBA has its own core and renderer'

# Every relative Markdown link in tracked docs must point to a checked-in target.
import subprocess
tracked = subprocess.check_output(['git', 'ls-files', '*.md'], cwd=root, text=True).splitlines()
links = re.compile(r'!?\[[^]]*\]\(([^)]+)\)')
dead = []
for name in tracked:
    path = root / name
    for target in links.findall(path.read_text(errors='replace')):
        target = target.strip().split()[0].strip('<>')
        parsed = urlsplit(target)
        if parsed.scheme or target.startswith('#'):
            continue
        dest = (path.parent / unquote(parsed.path)).resolve()
        if not dest.exists():
            dead.append(f'{name}: {target}')
assert not dead, 'broken relative Markdown links:\n' + '\n'.join(dead)
# The compatibility pages are generated from docs/compatibility/*.json (tools/compat_pages.py): they must match
# the data, and the file-type rows must match the extension lists in systems/*/sys_*.c.
done = subprocess.run([sys.executable, '-I', str(root / 'tools/compat_pages.py'), '--check'], text=True, capture_output=True)
assert done.returncode == 0, done.stderr + done.stdout
# Negative controls: the check must catch a wrong file-type cell and the rules about evidence.
import copy
import importlib.util
spec = importlib.util.spec_from_file_location('compat_pages', root / 'tools/compat_pages.py')
cp = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cp)
games, feats = cp.load()
assert not cp.check_rules(games, feats)
def broken(edit_games=None, edit_feats=None):
    g, f = copy.deepcopy(games), copy.deepcopy(feats)
    if edit_games:
        edit_games(g)
    if edit_feats:
        edit_feats(f)
    return cp.check_rules(g, f)
def set_cell(f, row, system, value):
    for grp in f['groups']:
        for r in grp['rows']:
            if r['id'] == row:
                r['cells'][system] = value
assert broken(edit_feats=lambda f: set_cell(f, 'ext.zip', 'ps1', 'Yes')), 'a zip claim for PlayStation must fail'
assert broken(edit_feats=lambda f: set_cell(f, 'ext.nes', 'nes', 'No')), 'a missing .nes must fail'
gb_game = lambda g: next(x for x in g['games'] if x['system'] == 'gb')
assert broken(lambda g: gb_game(g)['old'].update(rating='Great', evidence='emulator')), 'an emulator Great must fail'
assert broken(lambda g: gb_game(g)['old'].update(evidence='emulator')), 'an emulator speed must fail'
assert broken(lambda g: gb_game(g)['old'].update(version='')), 'a rating without a version must fail'
print('docs describe the current build and ABI and relative links PASS', abi)
