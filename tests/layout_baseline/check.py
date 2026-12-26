#!/usr/bin/env python3
"""Exercise the actual CI baseline entry with verified and deliberately broken inputs."""
import copy
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/layout'))
import compare
import reference


def run(*args, **overrides):
    env = dict(os.environ)
    for key in ('BREADBOX_BASELINE_ELF', 'BASELINE_META', 'ACCEPTED_CHANGES'):
        env.pop(key, None)
    env['BB_LAYOUT_TEST'] = '1'
    env.update({key: str(value) for key, value in overrides.items()})
    return subprocess.run(['bash', 'tools/build/ci.sh', *args], cwd=ROOT, env=env, capture_output=True, text=True)


def fails(result, message):
    assert result.returncode != 0, result.stdout + result.stderr
    assert message in result.stdout + result.stderr, result.stdout + result.stderr


meta = json.loads((ROOT / 'tools/layout/baseline.json').read_text())
new = ROOT / 'build/3ds/BreadBox.elf'
assert new.is_file(), 'build first: CI baseline controls need the real ELF and objects'
# Fixed layout window markers share addresses with real objects (pica_rtt_bss follows the bss window). They must
# never name a pointer or branch target, or the accepted fingerprints (the disc reader) change with no code change.
image = compare.load(str(new))
markers = {name for name in image['linker'] if name.startswith('__bb_window_')}
windows = json.loads((ROOT / 'tools/layout/data-pins.json').read_text())['windows']
assert {f'__bb_window_{name}_used' for name in windows} <= markers, markers
assert not any(name.startswith('__bb_window_') for names in image['exact'].values() for name in names)
print('fixed layout window markers name no pointer target PASS')
# Resolve the real independently verified reference, then explicitly prevent builds
# in every negative case. No mock comparator or fake make can make these tests green.
result = subprocess.run([sys.executable, '-I', 'tools/layout/reference.py'], cwd=ROOT, capture_output=True, text=True)
assert result.returncode == 0, result.stderr
base = Path(result.stdout.strip())
(ROOT / 'artifacts').mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(prefix='baseline-controls-', dir=ROOT / 'artifacts') as tmp:
    tmp = Path(tmp)
    empty = tmp / 'empty-cache'
    fails(run('layout', BASELINE_BUILD_REFERENCE=0, LAYOUT_REFERENCE_OUT=empty), 'accepted reference missing')
    fails(run('baseline', BREADBOX_BASELINE_ELF=tmp / 'absent.elf'), 'does not exist')
    foreign = tmp / 'foreign.elf'
    foreign.write_bytes(new.read_bytes())
    image = compare.load(str(new))
    address = image['syms']['video_present_screens'][0]
    raw = bytearray(new.read_bytes())
    for va, offset, size, _ in image['secs']:
        if va <= address < va + size:
            raw[offset + address - va] ^= 1
            break
    foreign.write_bytes(raw)
    fails(run('baseline', BREADBOX_BASELINE_ELF=foreign), 'not the qualified public reference')
    assert 'source_sha256' in meta['public_reference'], 'the active record names its sources by content'
    for key in ('identity_sha256', 'source_sha256', 'qualification_sha256'):
        altered = copy.deepcopy(meta)
        altered['public_reference'][key] = '0' * len(altered['public_reference'][key])
        path = tmp / (key + '.json')
        path.write_text(json.dumps(altered))
        messages = {'identity_sha256': 'reference acceptance/source identity changed',
                    'source_sha256': 'reference acceptance/source identity changed',
                    'qualification_sha256': 'build-2650 qualification manifest identity changed'}
        fails(run('baseline', BASELINE_META=path, BREADBOX_BASELINE_ELF=base), messages[key])
        fails(run('baseline', BASELINE_META=path, BB_LAYOUT_TEST=0), 'BASELINE_META requires BB_LAYOUT_TEST=1')
    # The older kind of record stays readable: a wrong download digest is rejected before extraction/build; no network used.
    cache = tmp / 'bad-archive'
    cache.mkdir()
    (cache / 'source.tar.gz').write_bytes(b'foreign source')
    older = meta['previous_public_reference']
    assert reference.stamp(older) == older['commit']
    try:
        reference.fetch(older, cache / 'source.tar.gz')
        raise AssertionError('a foreign archive was accepted')
    except ValueError as error:
        assert 'source archive has wrong digest' in str(error), error
    # A reference is rebuilt only with the image it was recorded with.
    try:
        reference.fetch(dict(meta['public_reference'], image='another/image@sha256:' + '0' * 64), cache / 'source.tar.gz')
        raise AssertionError('another build image was accepted')
    except ValueError as error:
        assert 'names another image' in str(error), error
    # The public artifact is valid, but the candidate's same-size opcode flip is red
    # through exactly the CI entry used by the layout stage.
    (tmp / 'build-breadbox').symlink_to(ROOT / 'build/3ds/build-breadbox', target_is_directory=True)
    fails(run('layout', str(foreign), BREADBOX_BASELINE_ELF=base), 'FAIL code video_present_screens')
    # The whole-image function diff sees the same flip and nothing else.
    tool = [sys.executable, str(ROOT / 'tools/layout/function-diff.py')]
    same = subprocess.run(tool + [str(new), str(new)], capture_output=True, text=True)
    assert same.returncode == 0 and same.stdout.strip().endswith(' 0 differ'), same.stdout + same.stderr
    flipped = subprocess.run(tool + [str(new), str(foreign)], capture_output=True, text=True)
    assert flipped.returncode == 1 and len(flipped.stdout.splitlines()) == 2, flipped.stdout
    assert flipped.stdout.startswith('code     video_present_screens  1 changed words of '), flipped.stdout
    assert flipped.stdout.strip().endswith(' 1 differ'), flipped.stdout
    # Removing a required pin from the ELF must fail, independent of object names.
    # Rename the definition itself: the linker may merge this name into the
    # tail of a longer symbol name, so a byte search of the string table can miss it.
    missing = tmp / 'missing.elf'
    subprocess.run([compare.TOOLS + 'objcopy', '--redefine-sym', 'video_present_screens=video_present_screenz',
                    str(new), str(missing)], check=True)
    renamed = compare.load(str(missing))['syms']
    assert 'video_present_screens' not in renamed and 'video_present_screenz' in renamed
    fails(run('layout', str(missing), BREADBOX_BASELINE_ELF=base), 'video_present_screens is in the baseline but gone from NEW')
    # Shifting a hot object by a full page preserves its L1 cache set, but
    # violates the shipping data layout even if all instruction bytes match.
    moved_data = tmp / 'moved-data.elf'
    name = 'gpsp_reg'
    address = compare.one(image, name) + 0x1000
    subprocess.run([
        compare.TOOLS + 'objcopy', '--redefine-sym', f'{name}={name}_original',
        '--add-symbol', f'{name}=.sys.exec.gba:{address - compare.one(image, "__bb_gba_bss_start"):#x},global',
        str(new), str(moved_data),
    ], check=True)
    fails(run('baseline', str(moved_data), BREADBOX_BASELINE_ELF=base), f'FAIL data layout: {name} at')
    # With no active record, one changed instruction in a core or a system function is refused.
    for name, message in (('psxRcntUpdate', 'FAIL core code words'), ('gpsp_write_memory16', 'gpsp_write_memory16')):
        address = compare.one(image, name)
        va, offset, _, _ = next(section for section in image['secs'] if section[0] <= address < section[0] + section[2])
        raw = bytearray(new.read_bytes())
        raw[offset + address - va] ^= 1
        altered = tmp / f'{name}-changed.elf'
        altered.write_bytes(raw)
        fails(run('baseline', str(altered), BREADBOX_BASELINE_ELF=base), message)
    result = run('baseline', BREADBOX_BASELINE_ELF=base)
    assert result.returncode == 0, result.stdout + result.stderr
    assert 'recorded 0.9.6.1 reference' in result.stdout

    # Move an unrelated core function's symbol by one ARM word. Its instructions
    # and the qualified disc-reader bytes are untouched.
    name = 'psxRcntUpdate'
    text_addr = next(va for va, _, _, section in image['secs'] if section == '.text')
    moved_addr = compare.one(image, name) + 4
    moved = tmp / 'moved-core.elf'
    subprocess.run([
        compare.TOOLS + 'objcopy', '--redefine-sym', f'{name}={name}_original',
        '--add-symbol', f'{name}=.text:{moved_addr - text_addr:#x},global,function',
        new, moved,
    ], check=True)
    assert compare.load(moved)['syms'][name] == [moved_addr]
    result = run('baseline', str(moved), BREADBOX_BASELINE_ELF=base)
    fails(result, 'FAIL core code (C)')
    assert 'moved, shifts [0, 4]' in result.stdout

print('CI baseline: verified public reference passes and altered references, pins and code fail PASS')
