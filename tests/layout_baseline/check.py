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
from hotcode import Image, Images
from system_literals import SystemLiterals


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


def check_pinned_string_relocation(new, tmp, names, literals, string):
    # A relink can move an anonymous merged string. Move the linked ABS32
    # operands in the fixture and leave their relocations intact.
    source = Image(str(new))
    image = source.elf
    accepted = json.loads((ROOT / 'tools/layout/accepted-changes.json').read_text())['functions']
    raw = bytearray(new.read_bytes())
    ro_va, ro_file, ro_size, _ = next(row for row in image['secs'] if row[3] == '.rodata.frontend')
    string_file = raw.index(bytes(len(string) + 2), ro_file, ro_file + ro_size) + 1
    target = ro_va + string_file - ro_file
    raw[string_file:string_file + len(string)] = string
    text_va, text_file, _, _ = next(row for row in image['secs'] if row[3] == '.text')
    for name in names:
        address = compare.one(image, name)
        # The region of the string this fixture moves (a function can bind several strings).
        region, = [r for r in literals.reference['functions'][name]['regions']
                   if r['length'] == len(string) and literals.bytes_at(source, compare.word(image, address + r['words'][0][0]),
                                                                       len(string)) == string]
        (offset, addend), = region['words']
        assert addend == 0
        original = compare.word(image, address + offset)
        assert original != target and literals.bytes_at(source, original, len(string)) == string
        field = text_file + address + offset - text_va
        raw[field:field + 4] = target.to_bytes(4, 'little')
    moved = tmp / 'lookup-strings-relocated.elf'
    moved.write_bytes(raw)
    pair = Images(str(new), str(moved))
    for name in names:
        address = compare.one(image, name)
        fingerprint = accepted[name]['new']['fingerprint']
        size = accepted[name]['new']['size']
        assert pair.fingerprint('base', address, size) != pair.fingerprint('new', address, size), name
        for side, obj in (('base', pair.a), ('new', pair.b)):
            words = literals.words(obj, name, address, fingerprint)
            assert words and pair.fingerprint(side, address, size, words) == fingerprint, name
    raw[string_file] ^= 1
    changed = tmp / 'lookup-string-changed.elf'
    changed.write_bytes(raw)
    corrupted = Image(str(changed))
    for name in names:
        try:
            literals.words(corrupted, name, compare.one(image, name), accepted[name]['new']['fingerprint'])
        except ValueError as error:
            assert f'{name}: read-only literal bytes changed' in str(error)
        else:
            raise AssertionError(f'{name} accepted modified diagnostic text')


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
    check_pinned_string_relocation(new, tmp, ('gpsp_block_lookup_address_arm', 'gpsp_block_lookup_address_thumb'),
                                   SystemLiterals(), b'bad jump %x (%x)\n\0')
    check_pinned_string_relocation(new, tmp, ('game_apt',), SystemLiterals('frontend-literal-reference.json'),
                                   b'written\0')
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
    for key in ('identity_sha256', 'commit', 'qualification_sha256'):
        altered = copy.deepcopy(meta)
        altered['public_reference'][key] = '0' * len(altered['public_reference'][key])
        path = tmp / (key + '.json')
        path.write_text(json.dumps(altered))
        messages = {'identity_sha256': 'not the qualified public reference',
                    'commit': 'reference acceptance/source identity changed',
                    'qualification_sha256': 'build-2650 qualification manifest identity changed'}
        fails(run('baseline', BASELINE_META=path, BREADBOX_BASELINE_ELF=base), messages[key])
        fails(run('baseline', BASELINE_META=path, BB_LAYOUT_TEST=0), 'BASELINE_META requires BB_LAYOUT_TEST=1')
    # Wrong download digest is rejected before extraction/build; no network used.
    cache = tmp / 'bad-archive'
    cache.mkdir()
    (cache / 'source.tar.gz').write_bytes(b'foreign source')
    fails(run('baseline', LAYOUT_REFERENCE_OUT=cache), 'source archive has wrong digest')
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
    # The PlayStation settings entry accepts relocated path format strings
    # only when their bytes still match the reviewed text.
    fn = compare.one(image, 'gamecfg_load')
    target = compare.word(image, fn + 0x98)
    va, offset, _, _ = next(section for section in image['secs']
                           if section[3] == '.rodata.frontend' and section[0] <= target < section[0] + section[2])
    raw = bytearray(new.read_bytes())
    start = offset + target - va
    expected_path = b'sdmc:/3ds/BreadBox/games/%s.ini\0'
    assert raw[start:start + len(expected_path)] == expected_path
    raw[start] = ord('x')
    different_path = tmp / 'different-gamecfg-path.elf'
    different_path.write_bytes(raw)
    fails(run('baseline', str(different_path), BREADBOX_BASELINE_ELF=base),
          'gamecfg_load: candidate differs from the accepted change')
    # Literal addresses can relocate, but the accepted jump-table bytes must
    # remain intact. Mutate the table without touching the pinned function.
    altered_table = tmp / 'altered-table.elf'
    raw = bytearray(new.read_bytes())
    fn = image['syms']['gpsp_write_memory16'][0]
    table = compare.word(image, fn + 0x294)
    for va, offset, size, name in image['secs']:
        if name == '.rodata.frontend' and va <= table < va + size:
            raw[offset + table - va] ^= 1
            break
    altered_table.write_bytes(raw)
    fails(run('baseline', str(altered_table), BREADBOX_BASELINE_ELF=base), 'gpsp_write_memory16: read-only literal bytes changed')
    # The pause configuration in gba_run contains eight pointers in a
    # literal pool. Another local function of the same name is a wrong target.
    literals = SystemLiterals()
    fn = compare.one(image, 'gba_run')
    runner = literals.reference['functions']['gba_run']
    pause_config, = [region for region in runner['regions'] if region.get('pointers')]
    (reference, addend), = pause_config['words']
    table = compare.word(image, fn + reference) - addend
    va, offset, _, _ = next(section for section in image['secs']
                           if section[3] == '.rodata.frontend' and section[0] <= table < section[0] + section[2])
    raw = bytearray(new.read_bytes())
    current = compare.word(image, table + 8)
    other = next(addr for addr in image['syms']['draw_top'] if addr != current)
    field = offset + table + 8 - va
    raw[field:field + 4] = other.to_bytes(4, 'little')
    redirected = tmp / 'redirected-pause-config.elf'
    redirected.write_bytes(raw)
    fingerprint = runner['fingerprint']
    try:
        literals.words(Image(str(redirected)), 'gba_run', fn, fingerprint)
    except ValueError as error:
        assert 'read-only region pointer at +0x8 changed' in str(error)
    else:
        raise AssertionError('altered GBA pause pointer passed')

    # Driver 2's legacy fingerprints bind both the table contents and the
    # exact scalar words whose numeric values once overlapped BSS.
    translate = compare.one(image, 'gpsp_translate_block_arm')
    thumb = compare.one(image, 'gpsp_translate_block_thumb')
    thumb_lookup = compare.one(image, 'gpsp_block_lookup_translate_thumb')
    recorded = literals.reference['functions']
    thumb_scalar = recorded['gpsp_block_lookup_translate_thumb']['scalars'][0]
    # That scalar is an instruction word of trunk's body that reads as a BSS address. It is
    # checked while the accepted body is that one; a reviewed new body need not contain it.
    accepted_new = json.loads((ROOT / 'tools/layout/accepted-changes.json').read_text())['functions']
    thumb_scalar_active = (recorded['gpsp_block_lookup_translate_thumb']['fingerprint']
                           == accepted_new['gpsp_block_lookup_translate_thumb']['new']['fingerprint'])
    translate_table = recorded['gpsp_translate_block_arm']['regions'][0]['words'][0][0]
    translate_scalar = recorded['gpsp_translate_block_arm']['scalars'][0]['offsets'][0]
    thumb_table = recorded['gpsp_translate_block_thumb']['regions'][0]['words'][0][0]
    # The GBA runner keeps a plain number that a relink can place inside a
    # function, and the index renderer's table of unnamed path strings.
    raw_scalar = compare.one(image, 'gba_run') + 6348
    # The serial divider constant in gpsp_write_siocnt reads as a branch into frontend code once that grows.
    siocnt_scalar = compare.one(image, 'gpsp_write_siocnt') + 0x274
    path_table = compare.word(image, compare.one(image, 'gba_index_gpu_render') + 6468)
    for address, label, message in (
        (compare.word(image, translate + translate_table), 'driver2-table', 'read-only literal bytes changed'),
        (translate + translate_scalar, 'driver2-scalar', 'scalar literal changed'),
        (compare.word(image, thumb + thumb_table), 'thumb-table', 'read-only literal bytes changed'),
        *([(thumb_lookup + thumb_scalar['offsets'][0], 'thumb-lookup-scalar', 'scalar literal changed')]
          if thumb_scalar_active else []),
        (raw_scalar, 'gba-run-raw-scalar', 'gba_run+0x18cc: scalar literal changed'),
        (siocnt_scalar, 'siocnt-raw-scalar', 'gpsp_write_siocnt+0x274: scalar literal changed'),
        (compare.word(image, path_table + 4) + 20, 'index-path-string', 'gba_index_gpu_render: read-only region pointer at +0x4 changed'),
    ):
        va, offset, _, _ = next(section for section in image['secs']
                               if section[0] <= address < section[0] + section[2])
        raw = bytearray(new.read_bytes())
        raw[offset + address - va] ^= 1
        altered = tmp / f'{label}.elf'
        altered.write_bytes(raw)
        fails(run('baseline', str(altered), BREADBOX_BASELINE_ELF=base), message)
    result = run('baseline', BREADBOX_BASELINE_ELF=base)
    assert result.returncode == 0, result.stdout + result.stderr
    assert 'verified public 0.9.0 reference' in result.stdout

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
    assert 'ok   accepted disc reader' in result.stdout
    fails(result, 'FAIL core code (C)')
    assert 'moved, shifts [0, 4]' in result.stdout

    # Bind the late-linked instructions and keep the lid delay exact when its
    # numeric value overlaps the relocated BSS.
    lid_delay = compare.one(image, 'cdrLidSeekInterrupt') + 0x348
    assert compare.word(image, lid_delay) == 11741184
    for symbol, address, label in (
        ('chd_refill', compare.one(image, 'chd_refill'), 'disc reader'),
        ('cdrFinishSeek', compare.one(image, 'cdrFinishSeek'), 'CD-ROM seek and read error'),
        ('cdrDeliverPendingRead', compare.one(image, 'cdrDeliverPendingRead'), 'CD-ROM seek and read error'),
        ('lid-delay', lid_delay, 'CD-ROM seek and read error'),
    ):
        changed = bytearray(new.read_bytes())
        va, offset, _, _ = next(section for section in image['secs']
                               if section[0] <= address < section[0] + section[2])
        changed[offset + address - va] ^= 1
        helper = tmp / f'changed-{symbol}.elf'
        helper.write_bytes(changed)
        fails(run('baseline', str(helper), BREADBOX_BASELINE_ELF=base),
              f'new {label} code/layout differs from its accepted identity')

    # The movie decoder record requires the exact accepted body. A neighboring
    # core function still goes through the ordinary instruction comparison.
    for name, message in (
        ('putquadrgb24', 'putquadrgb24: candidate differs from the accepted change'),
        ('yuv2rgb24', 'FAIL core code words'),
    ):
        address = compare.one(image, name)
        va, offset, _, _ = next(section for section in image['secs']
                               if section[0] <= address < section[0] + section[2])
        changed = bytearray(new.read_bytes())
        changed[offset + address - va] ^= 1
        altered = tmp / f'{name}-changed.elf'
        altered.write_bytes(changed)
        fails(run('baseline', str(altered), BREADBOX_BASELINE_ELF=base), message)

    # The atlas refill's data-address literals are bound to the image's measured .bss displacement (core_literals.py):
    # its code words, its call to the pinned helper, a slot moved onto another object, and attempts to bypass
    # d1fdd375 all fail: every slot redirected into another buffer under same-name aliases, one relocation retargeted
    # to .text with the same bytes, the target object's symbol moved to .data.
    import struct
    raw = new.read_bytes()
    U, SH, SYM, REL = struct.Struct('<I'), struct.Struct('<10I'), struct.Struct('<IIIBBH'), struct.Struct('<II')
    shoff, = U.unpack_from(raw, 32)
    count, names_at = struct.unpack_from('<HH', raw, 48)
    heads = [SH.unpack_from(raw, shoff + 40 * i) for i in range(count)]
    def text_at(table, at):
        pos = heads[table][4] + at
        return raw[pos:raw.index(0, pos)].decode()
    secs = {text_at(names_at, h[0]): h for h in heads}
    symtab = secs['.symtab']
    syms = [(p, SYM.unpack_from(raw, p)) for p in range(symtab[4], symtab[4] + symtab[5], 16)]
    def sym_named(name):
        return next((p, v) for p, v in syms if text_at(symtab[6], v[0]) == name)
    take_entry, take_sym = sym_named('take_rect')
    def file_at(offset):
        return secs['.text'][4] + take_sym[1] - secs['.text'][3] + offset
    rel_text = secs['.rel.text']
    records = json.loads((ROOT / 'tools/layout/core-literal-reference.json').read_text())['functions']['take_rect']['slots']
    relocated_helper = next(s['offset'] for s in records if s.get('kind') == 'call')
    slots = [s for s in records if s.get('kind') != 'call']
    cell_slot = next(s['offset'] for s in slots if s['symbol'] == 'cell_rows')
    active_slot = next(s['offset'] for s in slots if s['symbol'] == 'active')
    helper_call = next(off for off in range(0, min(s['offset'] for s in slots), 4)
                       if (U.unpack_from(raw, file_at(off))[0] & 0x0f000000) == 0x0b000000)
    first_rel = next(p for p in range(rel_text[4], rel_text[4] + rel_text[5], 8)
                     if REL.unpack_from(raw, p)[0] == take_sym[1] + cell_slot)
    def attack(kind):
        b = bytearray(raw)
        if kind == 'opcode':
            b[file_at(0x10)] ^= 1
        elif kind == 'helper-call':
            b[file_at(helper_call)] ^= 1
        elif kind == 'relocated-helper':
            b[file_at(relocated_helper)] ^= 1
        elif kind == 'slot-elsewhere':
            b[file_at(cell_slot) + 1] ^= 0x10
        elif kind == 'wrong-reloc':
            index = next(i for i, (_, v) in enumerate(syms) if v[3] & 15 == 3 and heads[v[5]] == secs['.text'])
            U.pack_into(b, first_rel + 4, (index << 8) | 2)
        elif kind == 'wrong-shndx':
            at, _ = sym_named('cell_rows')
            struct.pack_into('<H', b, at + 14, heads.index(secs['.data']))
        elif kind == 'duplicate-targets':
            spare = iter(p for p, v in syms if v[3] == 4)   # file-name symbols: no other check reads them
            packets = sym_named('packets')[1]
            for slot in slots:
                word = U.unpack_from(raw, file_at(slot['offset']))[0]   # this build's pointer (its data may have moved)
                original = next(v for p, v in syms if text_at(symtab[6], v[0]) == slot['symbol']
                                and v[1] + slot['addend'] == word)
                pointer = word + 0x66000
                assert packets[1] < pointer - slot['addend'] < pointer - slot['addend'] + slot['size'] <= packets[1] + packets[2]
                SYM.pack_into(b, next(spare), original[0], pointer - slot['addend'], *original[2:])
                U.pack_into(b, file_at(slot['offset']), pointer)
        elif kind == 'duplicate-name-only':   # a second cell_rows away from every literal
            at, file_row = next((p, v) for p, v in syms if v[3] == 4 and len(text_at(symtab[6], v[0])) >= 5)
            _, cell = sym_named('cell_rows')
            SYM.pack_into(b, at, cell[0], cell[1] - 0x100, *cell[2:])
        elif kind == 'wrong-reloc-same-name':   # a .text symbol merely NAMED .bss as the relocation's target
            index, (at, file_row) = next((i, (p, v)) for i, (p, v) in enumerate(syms)
                                         if v[3] == 4 and len(text_at(symtab[6], v[0])) >= 5)
            name_at = heads[symtab[6]][4] + file_row[0]
            b[name_at:name_at + 5] = b'.bss\0'
            SYM.pack_into(b, at, file_row[0], secs['.text'][3], 0, 0, 0, heads.index(secs['.text']))
            U.pack_into(b, first_rel + 4, (index << 8) | 2)
        elif kind == 'absolute-duplicate':   # cell_rows defined once more as an absolute symbol (SHN_ABS)
            at, _ = next((p, v) for p, v in syms if v[3] == 4 and len(text_at(symtab[6], v[0])) >= 5)
            _, cell = sym_named('cell_rows')
            SYM.pack_into(b, at, cell[0], cell[1], cell[2], cell[3], cell[4], 0xfff1)
        elif kind in ('active-moved', 'frontend-active-moved'):
            # a frontend static named active (outside the core's own .bss) moved by four bytes: frontend changes move
            # these freely; moved INTO the core's own .bss it is a new pinned definition of a bound name and fails
            _, core = sym_named('__psx3d_core_bss_start')
            _, core_end = sym_named('__psx3d_core_bss_end')
            at, other = next((p, v) for p, v in syms if text_at(symtab[6], v[0]) == 'active'
                             and heads[v[5]] == secs['.bss'] and not core[1] <= v[1] < core_end[1])
            moved_to = core[1] + 8 if kind == 'active-moved' else other[1] + 4
            SYM.pack_into(b, at, other[0], moved_to, *other[2:])
        elif kind in ('active-core-strings', 'active-library-gap'):
            # that frontend active moved into the core's strings section (a core block of its own output section), or
            # into the libraries' .bss between the core's two .bss blocks (not core: not pinned)
            _, core = sym_named('__psx3d_core_bss_start')
            _, core_end = sym_named('__psx3d_core_bss_end')
            at, other = next((p, v) for p, v in syms if text_at(symtab[6], v[0]) == 'active'
                             and heads[v[5]] == secs['.bss'] and not core[1] <= v[1] < core_end[1])
            if kind == 'active-core-strings':
                _, start = sym_named('__psx3d_core_strings_start')
                where, index = start[1] + 8, heads.index(secs['.rodata.core_strings'])
            else:
                _, gap = sym_named('__psx3d_core_bss_plain_end')
                where, index = gap[1] + 4, heads.index(secs['.bss'])
            SYM.pack_into(b, at, other[0], where, other[2], other[3], other[4], index)
        elif kind == 'named-past-section':   # ndrc_g (a named relocation target) made to reach past the end of .bss
            at, ndrc = sym_named('ndrc_g')
            bss = secs['.bss']
            SYM.pack_into(b, at, ndrc[0], ndrc[1], bss[3] + bss[5] - ndrc[1] + 0x40, *ndrc[3:])
        return b
    for kind, message in (
        ('opcode', 'take_rect: candidate differs from the accepted change'),
        ('helper-call', 'take_rect: candidate differs from the accepted change'),
        ('relocated-helper', f'take_rect+{relocated_helper:#x}: ARM BL targets'),
        ('slot-elsewhere', f'take_rect+{cell_slot:#x}: literal slot'),
        ('duplicate-targets', f'take_rect+{cell_slot:#x}: literal slot is'),
        ('wrong-reloc', f'take_rect+{cell_slot:#x}: literal slot is not an ABS32 relocation against .bss'),
        ('wrong-reloc-same-name', f'take_rect+{cell_slot:#x}: literal slot is not an ABS32 relocation against .bss'),
        ('duplicate-name-only', f'take_rect+{cell_slot:#x}: the definitions of cell_rows are'),
        ('named-past-section', 'c2op_assemble+0x57c: the definitions of ndrc_g are'),
        ('absolute-duplicate', f'take_rect+{cell_slot:#x}: the definitions of cell_rows are'),
        ('active-moved', f'take_rect+{active_slot:#x}: the definitions of active are'),
        ('active-core-strings', f'take_rect+{active_slot:#x}: the definitions of active are'),
        ('wrong-shndx', f'take_rect+{cell_slot:#x}: the definitions of cell_rows are [], not'),
    ):
        altered = tmp / f'take-rect-{kind}.elf'
        altered.write_bytes(attack(kind))
        fails(run('baseline', str(altered), BREADBOX_BASELINE_ELF=base), message)
    for kind in ('frontend-active-moved', 'active-library-gap'):   # outside the core's blocks: not pinned
        altered = tmp / f'take-rect-{kind}.elf'
        altered.write_bytes(attack(kind))
        result = run('baseline', str(altered), BREADBOX_BASELINE_ELF=base)
        assert 'the definitions of' not in result.stdout + result.stderr, result.stdout + result.stderr

print('CI baseline: verified public reference passes and altered references, pins, PS1 code and GBA table fail PASS')
