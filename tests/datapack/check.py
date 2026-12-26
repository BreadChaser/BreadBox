"""Data pack builder and validator (tools/datapack): a good pack from today's shipped data and from a small fixture, the
manifest vectors, and every kind of damage.

  python3 -I tests/datapack/check.py <work directory>
"""
import hashlib
import importlib.util
import os
import re
import shutil
import struct
import subprocess
import sys
import zlib

repo = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
work = sys.argv[1]
os.makedirs(work, exist_ok=True)


def load(name, rel):
    spec = importlib.util.spec_from_file_location(name, os.path.join(repo, rel))
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


validate = load('validate', 'tools/datapack/validate.py')
cheatpack = load('cheatpack', 'tools/cheats/pack.py')
BUILD = os.path.join(repo, 'tools/datapack/build.py')
failures = []


def check(cond, what):
    if not cond:
        failures.append(what)
        print('FAIL ' + what)


def build(out, *args):
    return subprocess.run([sys.executable, '-I', BUILD, '--out', out, '--date', '2026-12-12'] + list(args),
                          capture_output=True, text=True)


def read(p):
    with open(p, 'rb') as f:
        return f.read()


def write(p, data):
    with open(p, 'wb') as f:
        f.write(data)


def sha(b):
    return hashlib.sha256(b).hexdigest()


def fresh(name):
    p = os.path.join(work, name)
    if os.path.exists(p):
        shutil.rmtree(p)
    return p


# ------------------------------------------------------------ 1. the files that ship make a good pack, byte for byte
real = fresh('real')
r = build(real, '--pack', '1')
check(r.returncode == 0, 'build from the shipped data: ' + r.stderr + r.stdout)
check(validate.validate(real) == [], 'the pack built from the shipped data validates')
for sec, src in (('cheats-ps1', 'ps1.bbc'), ('cheats-gba', 'gba.bbc'), ('cheats-gb', 'gb.bbc')):
    check(read(os.path.join(real, sec + '.bbc')) == read(os.path.join(repo, 'assets/romfs/cheats', src)), sec + ' is byte for byte the shipped list')
again = fresh('real2')
build(again, '--pack', '1')
check(all(read(os.path.join(real, f)) == read(os.path.join(again, f)) for f in os.listdir(real)) and
      sorted(os.listdir(real)) == sorted(os.listdir(again)), 'the same inputs give the same bytes')
m = validate.parse_manifest(read(os.path.join(real, 'manifest.json')))
check([s['name'] for s in m['sections']] == ['cheats-ps1', 'cheats-gba', 'cheats-gb', 'game-settings'], 'four sections, in order')
gs = m['sections'][-1]
check(gs['version'] == int(read(os.path.join(repo, 'assets/romfs/presets/VERSION'))), 'game-settings version is the VERSION file')
# Reproduce the legacy archive framing directly from the shipped files.
shipped = os.path.join(repo, 'assets/romfs/presets')
members = ['VERSION'] + sorted(f for f in os.listdir(shipped) if f.endswith('.ini') and f != 'defaults.ini')
expected = []
for name in members:
    payload = read(os.path.join(shipped, name))
    expected.append(f'{name} {len(payload)}\n'.encode() + payload)
check(read(os.path.join(real, 'game-settings.pack')) == b'PSX3D-PRESETS 1\n' + b''.join(expected) + b'END\n',
      'the game settings archive is byte for byte the shipped preset data in the legacy framing')
check(len(read(os.path.join(real, 'manifest.json'))) < 1024, 'the manifest of the first pack is small')

# ------------------------------------------------------------ 2. a small pack from a fixture tree (fast to damage)
tree = fresh('tree')
subprocess.run([sys.executable, '-I', os.path.join(repo, 'tests/cheatdb/fixture.py'), tree], check=True)
cheats = fresh('cheats')
subprocess.run([sys.executable, '-I', os.path.join(repo, 'tools/cheats/pack.py'), tree, cheats], check=True, capture_output=True)
presets = fresh('presets')
os.makedirs(presets)
shipped_presets = os.path.join(repo, 'assets/romfs/presets')
version_file = read(os.path.join(shipped_presets, 'VERSION'))
version_entry = b'VERSION %d\n' % len(version_file) + version_file
for name in ('VERSION', 'defaults.ini'):
    shutil.copyfile(os.path.join(shipped_presets, name), os.path.join(presets, name))
alpha_data = read(os.path.join(shipped_presets, 'r4.ini'))
write(os.path.join(presets, 'alpha.ini'), alpha_data)
shutil.copyfile(os.path.join(shipped_presets, 'rayman.ini'), os.path.join(presets, 'beta-two.ini'))
small = fresh('small')
r = build(small, '--pack', '5', '--app-min', '25807', '--cheats', cheats, '--presets', presets, '--preset-schema', '1')
check(r.returncode == 0, 'build from the fixture: ' + r.stderr)
check(validate.validate(small) == [], 'the fixture pack validates: %s' % validate.validate(small))
check(validate.validate(small, newer_than=4) == [], 'newer than 4')
check(any('newer' in p for p in validate.validate(small, newer_than=5)), 'a pack number that did not go up is refused')
check(any('newer' in p for p in validate.validate(small, newer_than=9)), 'a lower pack number is refused')

# the off switch
off = fresh('off')
r = build(off, '--pack', '6', '--builtin')
check(r.returncode == 0 and validate.validate(off) == [] and os.listdir(off) == ['manifest.json'], 'a builtin pack is a manifest alone')
check(validate.parse_manifest(read(os.path.join(off, 'manifest.json')))['builtin'] is True, 'builtin is true')

# the builder's own refusals
check(build(fresh('o1'), '--pack', '0').returncode != 0, 'pack 0 refused')
check(build(fresh('o2'), '--pack', '5', '--newer-than', '5', '--cheats', cheats, '--presets', presets, '--preset-schema', '1').returncode != 0,
      'a pack number that did not go up is refused by the builder')
check(build(fresh('o3'), '--pack', '5', '--only', 'cheats-other', '--cheats', cheats).returncode != 0, 'unknown section refused')
check(build(fresh('o4'), '--pack', '5', '--cheats', fresh('empty-c'), '--presets', fresh('empty-p')).returncode != 0, 'an empty pack is refused')
check(build(os.path.join(small), '--pack', '6', '--cheats', cheats).returncode != 0, 'a folder that is not empty is refused')
only = fresh('only')
check(build(only, '--pack', '2', '--only', 'cheats-gb', '--cheats', cheats).returncode == 0 and
      sorted(os.listdir(only)) == ['cheats-gb.bbc', 'manifest.json'], '--only builds one section')

nes_data = fresh('nes-data')
os.makedirs(nes_data)
nes_input = os.path.join(nes_data, 'nes.bbc')
nes_key = struct.pack('>IIIHBB', 0xD1AA7532, 32768, 8192, 1, 0, 0)
nes_codes = [('n', 'Valid compare', 'SZEAAPPP'), ('r', 'Valid mirror', '1FFF:AA')]
cheatpack.write_db(nes_input, 16, [(nes_key, nes_codes)], 'nes')
nes_pack = fresh('nes-pack')
check(build(nes_pack, '--pack', '7', '--only', 'cheats-nes', '--cheats', nes_data).returncode == 0,
      'optional NES v3 section builds')
check(read(os.path.join(nes_pack, 'cheats-nes.bbc')) == read(nes_input), 'NES section keeps its BBCH bytes')
check(validate.validate(nes_pack) == [], 'optional NES v3 section validates')

# ------------------------------------------------------------ 3. the manifest vectors
for n, line in enumerate(open(os.path.join(repo, 'tests/datapack/manifest-vectors.txt'), encoding='utf-8'), 1):
    line = line.rstrip('\n')
    if not line or line.startswith('#'):
        continue
    verdict, _, text = line.partition(' ')
    text = text[1:] if text.startswith(' ') and not text.lstrip().startswith('{') else text
    try:
        validate.parse_manifest(text.encode())
        got = 'ok'
    except validate.Bad:
        got = 'bad'
    check(got == ('ok' if verdict == 'ok' else 'bad'), 'manifest vector line %d: %s wanted, %s got' % (n, verdict, got))
check(validate.parse_manifest.__doc__ is not None, 'parse_manifest is documented')
for bigger in (b'{' + b' ' * 5000 + b'}', b'{"format":1}\0', '{"format":1,"pack":7,"date":"2026-12-12é"}'.encode()):
    try:
        validate.parse_manifest(bigger)
        check(False, 'an oversized, zero-byte or non-ASCII manifest is refused')
    except validate.Bad:
        pass


# ------------------------------------------------------------ 4. damage
def copy_of(src, name):
    dst = fresh(name)
    shutil.copytree(src, dst)
    return dst


def manifest_of(folder):
    return read(os.path.join(folder, 'manifest.json')).decode()


def patch_file(folder, section_file, new_bytes):
    """Replace a section file and keep the manifest's size and SHA-256 true to it (so the deeper check runs)."""
    old = read(os.path.join(folder, section_file))
    write(os.path.join(folder, section_file), new_bytes)
    text = manifest_of(folder)
    text = text.replace(sha(old), sha(new_bytes))
    text = re.sub(r'("size":)%d(,"sha256":"%s")' % (len(old), sha(new_bytes)), r'\g<1>%d\2' % len(new_bytes), text)
    write(os.path.join(folder, 'manifest.json'), text.encode())


def expect(folder, word, what):
    problems = validate.validate(folder)
    check(bool(problems) and any(word in p for p in problems), '%s: wanted a problem naming %r, got %s' % (what, word, problems))
    shutil.rmtree(folder)


# files and manifest
d = copy_of(small, 'd1'); os.remove(os.path.join(d, 'manifest.json')); expect(d, 'manifest.json is missing', 'no manifest')
d = copy_of(small, 'd2'); os.remove(os.path.join(d, 'cheats-gb.bbc')); expect(d, 'is missing', 'a section file missing')
d = copy_of(small, 'd3'); write(os.path.join(d, 'cheats-gb.bbc'), read(os.path.join(d, 'cheats-gb.bbc'))[:-1]); expect(d, 'bytes, the manifest says', 'a cut file')
d = copy_of(small, 'd4'); b = bytearray(read(os.path.join(d, 'cheats-gb.bbc'))); b[40] ^= 1; write(os.path.join(d, 'cheats-gb.bbc'), bytes(b)); expect(d, 'SHA-256', 'a flipped byte')
d = copy_of(small, 'd5'); write(os.path.join(d, 'stray.txt'), b'x'); expect(d, 'stray.txt', 'a file the manifest does not name')
d = copy_of(small, 'd6'); os.mkdir(os.path.join(d, 'sub')); expect(d, 'sub', 'a folder in the pack')
d = copy_of(small, 'd7'); write(os.path.join(d, 'manifest.json'), manifest_of(d).replace('"format":3', '"format":4', 1).encode()); expect(d, 'format 4', 'a cheat format the app does not read')
d = copy_of(small, 'd8'); write(os.path.join(d, 'manifest.json'), manifest_of(d).replace('"format":1,"size"', '"format":2,"size"').encode()); expect(d, 'format 2', 'a settings format the app does not read')

# the cheat file: each field the reader checks, with the manifest kept true so the check under test is the one that runs
bbc = read(os.path.join(small, 'cheats-gb.bbc'))
ps1 = read(os.path.join(small, 'cheats-ps1.bbc'))


def header_fixed(b, **fields):
    """b with header fields replaced and the header checksum made true again."""
    names = ['magic', 'ver', 'key', 'count', 'index', 'data', 'size']
    vals = dict(zip(names, struct.unpack_from('<4s6I', b, 0)))
    vals.update(fields)
    head = struct.pack('<4s6I', *[vals[n] for n in names])
    return head + struct.pack('<I', zlib.crc32(head) & 0xFFFFFFFF) + b[32:]


def damage_cheats(name, section_file, data, word, what):
    d = copy_of(small, name)
    patch_file(d, section_file, data)
    expect(d, word, what)


for i, (width, bad_key, codes, message) in enumerate((
        (4, nes_key[:4], nes_codes, 'key length'),
        (16, struct.pack('>IIIHBB', 1, 24576, 8192, 1, 0, 0), nes_codes, 'cartridge layout'),
        (16, struct.pack('>IIIHBB', 1, 32768, 1, 1, 0, 0), nes_codes, 'cartridge layout'),
        (16, struct.pack('>IIIHBB', 1, 32768, 8192, 6, 0, 0), nes_codes, 'cartridge layout'),
        (16, struct.pack('>IIIHBB', 1, 32768, 8192, 1, 16, 0), nes_codes, 'cartridge layout'),
        (16, struct.pack('>IIIHBB', 1, 32768, 8192, 1, 0, 2), nes_codes, 'cartridge layout'),
        (16, nes_key, [('n', 'Missing flag', 'SZAAAPPP')], 'invalid NES code'),
        (16, nes_key, [('r', 'Out of bounds', '2000:FF')], 'invalid NES code'),
        (16, nes_key, [('n', 'Wrong type', '1FFF:AA')], 'invalid NES code'),
)):
    bad = copy_of(nes_pack, 'bad-nes-%d' % i)
    cheatpack.write_db(nes_input, width, [(bad_key, codes)], 'nes')
    patch_file(bad, 'cheats-nes.bbc', read(nes_input))
    expect(bad, message, 'NES layout or code corruption %d' % i)
bad = copy_of(nes_pack, 'oversize-nes')
patch_file(bad, 'cheats-nes.bbc', b'\0' * ((1 << 20) + 1))
expect(bad, 'over its cap', 'NES section has a 1 MiB cap')
bad = copy_of(nes_pack, 'renamed-nes')
write(os.path.join(bad, 'manifest.json'), manifest_of(bad).replace('cheats-nes.bbc', 'other.bbc').encode())
expect(bad, 'file name must be', 'NES section has a canonical file name')
bad = copy_of(nes_pack, 'duplicate-nes')
cheatpack.write_db(nes_input, 16, [(nes_key, nes_codes), (nes_key, nes_codes)], 'nes')
patch_file(bad, 'cheats-nes.bbc', read(nes_input))
expect(bad, 'not strictly ascending', 'NES section refuses duplicate keys')


damage_cheats('c1', 'cheats-gb.bbc', b'XXXX' + bbc[4:], 'not a BBCH', 'wrong magic')
damage_cheats('c3', 'cheats-gb.bbc', bbc[:31], 'shorter than its header', 'cut inside the header')
damage_cheats('c4', 'cheats-gb.bbc', bbc[:28] + b'\0\0\0\0' + bbc[32:], 'header checksum', 'a bad header checksum')
damage_cheats('c5', 'cheats-gb.bbc', header_fixed(bbc, ver=2), 'not a BBCH', 'an older version number')
damage_cheats('c6', 'cheats-gb.bbc', header_fixed(bbc, key=8), 'key length', 'a key length that is not 4 for a Game Boy list')
damage_cheats('c7', 'cheats-gb.bbc', header_fixed(bbc, key=0), 'key length', 'key length 0')
damage_cheats('c8', 'cheats-gb.bbc', header_fixed(bbc, count=struct.unpack_from('<I', bbc, 12)[0] + 1), 'disagree', 'a record count that moves the data')
damage_cheats('c9', 'cheats-gb.bbc', header_fixed(bbc, size=len(bbc) + 8), 'header says', 'a size field that is not the file size')
damage_cheats('c10', 'cheats-gb.bbc', header_fixed(bbc, index=40), 'disagree', 'an index that is not at 32')
damage_cheats('c11', 'cheats-gb.bbc', header_fixed(bbc, count=0), 'disagree', 'no records')

# extra bytes at the end, size field and checksum made true: nothing may be left unexplained
damage_cheats('c12', 'cheats-gb.bbc', header_fixed(bbc + b'\0' * 16, size=len(bbc) + 16), 'unused bytes', 'bytes after the last block')

# an index whose keys are out of order: swap the first two records
count, key = struct.unpack_from('<I', bbc, 12)[0], struct.unpack_from('<I', bbc, 8)[0]
if count >= 2:
    r0, r1 = bbc[32:32 + key + 8], bbc[32 + key + 8:32 + 2 * (key + 8)]
    damage_cheats('c13', 'cheats-gb.bbc', bbc[:32] + r1 + r0 + bbc[32 + 2 * (key + 8):], 'ascending', 'keys out of order')
else:
    failures.append('the Game Boy fixture list needs two games')
# a record pointing past the data
rec = 32
damage_cheats('c14', 'cheats-gb.bbc', bbc[:rec + key] + struct.pack('<I', 0x7FFFFFF0) + bbc[rec + key + 4:], 'outside the data', 'a table past the data')
damage_cheats('c15', 'cheats-gb.bbc', bbc[:rec + key + 4] + struct.pack('<I', 0) + bbc[rec + key + 8:], 'no entries', 'a record with no entries')
# more entries than the blocks hold
ent = struct.unpack_from('<I', bbc, rec + key + 4)[0]
damage_cheats('c16', 'cheats-gb.bbc', bbc[:rec + key + 4] + struct.pack('<I', ent + 5) + bbc[rec + key + 8:], 'entr', 'a record claiming more entries')

# inside one table: find the first game's table and its first block
data_off = struct.unpack_from('<I', bbc, 20)[0]
t_off = struct.unpack_from('<I', bbc, rec + key)[0]
t = data_off + t_off
nblocks = struct.unpack_from('<I', bbc, t + 4)[0]
b_off, b_packed, b_text, b_crc, b_first = struct.unpack_from('<5I', bbc, t + 8)


def with_table(field, value, recrc=True):
    """The table at t with one field of block 0 changed; the table checksum redone unless recrc is False."""
    b = bytearray(bbc)
    struct.pack_into('<I', b, t + 8 + field * 4, value)
    if recrc:
        struct.pack_into('<I', b, t, zlib.crc32(bytes(b[t + 4:t + 8 + nblocks * 20])) & 0xFFFFFFFF)
    return bytes(b)


damage_cheats('c17', 'cheats-gb.bbc', with_table(2, b_text + 1, recrc=False), 'table at', 'a table whose checksum no longer matches')
damage_cheats('c18', 'cheats-gb.bbc', with_table(2, b_text + 1), 'inflates to', 'a block whose text size is wrong')
damage_cheats('c19', 'cheats-gb.bbc', with_table(3, b_crc ^ 1), 'text checksum', 'a block whose text checksum is wrong')
damage_cheats('c20', 'cheats-gb.bbc', with_table(1, 0), 'size or place', 'a block with no packed bytes')
damage_cheats('c21', 'cheats-gb.bbc', with_table(2, 0), 'size or place', 'a block with no text')
damage_cheats('c22', 'cheats-gb.bbc', with_table(2, 70000), 'size or place', 'a block text over the limit')
damage_cheats('c23', 'cheats-gb.bbc', with_table(0, len(bbc)), 'size or place', 'a block outside the data')
damage_cheats('c24', 'cheats-gb.bbc', with_table(4, 1), 'entry numbers', 'a first block that does not start at entry 0')
b = bytearray(bbc); b[data_off + b_off + 3] ^= 0xFF
damage_cheats('c25', 'cheats-gb.bbc', bytes(b), 'inflate', 'a block that does not inflate')


# blocks written with wrong content (made with the real writer so everything else is true)
def one_game_list(path, system, key, entries, keylen):
    cheatpack.STATS.update(blocks=0, max_block_text=0, max_blocks=0)
    cheatpack.write_db(path, keylen, [(key, entries)], system)
    return read(path)


def damaged_list(name, fname, system, key, keylen, entries, word, what, raw_names=False):
    d = copy_of(small, name)
    if raw_names:   # the packer cleans control bytes out of names; the validator must still refuse a list that has one
        cleaner, cheatpack.clean_name = cheatpack.clean_name, lambda desc: desc
    try:
        patch_file(d, fname, one_game_list(os.path.join(work, name + '.bbc'), system, key, entries, keylen))
    finally:
        if raw_names:
            cheatpack.clean_name = cleaner
    expect(d, word, what)


damaged_list('e1', 'cheats-gb.bbc', '', b'\1\2\3\4', 4, [('c', 'wrong type for this list', '0123')], 'type of this list', 'a GBA type in a Game Boy list')
damaged_list('e2', 'cheats-gba.bbc', '', b'\1\2\3\4', 4, [('g', 'wrong type for this list', '0123')], 'type of this list', 'a Game Boy type in a GBA list')
damaged_list('e3', 'cheats-ps1.bbc', '', b'Game', 4, [('x', 'unknown type', '8000')], 'type of this list', 'an unknown type')
damaged_list('e4', 'cheats-ps1.bbc', '', b'Game', 4, [('p', '', '8000 0001')], 'empty', 'an empty description')
damaged_list('e5', 'cheats-ps1.bbc', '', b'Game', 4, [('p', 'no code here', '')], 'empty', 'an empty code')
damaged_list('e6', 'cheats-ps1.bbc', '', b'Game', 4, [('p', 'bell \x07 inside', '8000 0001')], 'control', 'a control character', raw_names=True)
good_one = one_game_list(os.path.join(work, 'good-one.bbc'), '', b'Game', [('p', 'Infinite lives', '8000 0001'), ('p', 'Infinite health', '8000 0002')], 4)
d = copy_of(small, 'e7')
patch_file(d, 'cheats-ps1.bbc', good_one)
check(validate.validate(d) == [], 'a one-game PlayStation list validates: %s' % validate.validate(d))
shutil.rmtree(d)

# ps1 key: a name with a case difference sorts as bytes; two equal keys are refused
cheatpack.STATS.update(blocks=0, max_block_text=0, max_blocks=0)
two = os.path.join(work, 'two.bbc')
cheatpack.write_db(two, 4, [(b'Aaaa', [('p', 'one', '8000 0001')]), (b'Bbbb', [('p', 'two', '8000 0002')])], '')
two_b = read(two)
b = bytearray(two_b)
b[32 + 12:32 + 16] = b[32:32 + 4]   # the second record gets the first one's key
d = copy_of(small, 'e8'); patch_file(d, 'cheats-ps1.bbc', bytes(b)); expect(d, 'ascending', 'two records with one key')

# ------------------------------------------------------------ 5. the settings archive
pack_bytes = read(os.path.join(small, 'game-settings.pack'))


def damage_settings(name, data, word, what, version=None):
    d = copy_of(small, name)
    patch_file(d, 'game-settings.pack', data)
    expect(d, word, what)


damage_settings('s1', pack_bytes[:-4], 'header line', 'no END')
damage_settings('s2', pack_bytes + b'x', 'after END', 'a byte after END')
damage_settings('s3', pack_bytes.replace(b'PSX3D-PRESETS 1', b'PSX3D-PRESETS 2'), 'not a PSX3D-PRESETS 1', 'another archive version')
damage_settings('s4', pack_bytes.replace(version_entry, b'VERSION 1\n0'), 'VERSION is not', 'a VERSION that is not the manifest\'s')
damage_settings('s5', pack_bytes.replace(b'alpha.ini', b'Alpha.ini'), 'not allowed', 'a file name with a capital')
damage_settings('s6', pack_bytes.replace(b'alpha.ini', b'../a.ini'), 'not allowed', 'a path in a file name')
damage_settings('s7', pack_bytes.replace(b'alpha.ini', b'defaults.ini'), 'not allowed', 'defaults.ini inside the archive')
damage_settings('s8', pack_bytes.replace(b'beta-two.ini', b'alpha.ini'), 'twice', 'a file twice')
alpha = b'alpha.ini %d' % len(alpha_data)
check(alpha in pack_bytes, 'the fixture archive holds alpha.ini with its size')
damage_settings('s9', pack_bytes.replace(alpha, b'alpha.ini 0'), 'bad entry line', 'a size of 0')
damage_settings('s10', pack_bytes.replace(alpha, b'alpha.ini 99999999'), 'bad entry line', 'a size over the cap')
damage_settings('s10b', pack_bytes.replace(alpha, b'alpha.ini 9999'), 'cut off', 'a size past the end')
damage_settings('s11', pack_bytes.replace(alpha, b'alpha.ini x7'), 'bad entry line', 'a size that is not a number')
damage_settings('s12', pack_bytes.replace(version_entry, b''), 'no VERSION', 'no VERSION file')
damage_settings('s13', pack_bytes.replace(alpha_data, b'\0' + alpha_data[1:], 1), 'zero byte', 'a zero byte in a preset')
damage_settings('s14', b'PSX3D-PRESETS 1\n' + version_entry + b'END\n', 'no preset files', 'a pack with no presets')
damage_settings('s15', pack_bytes.replace(b'\n', b'\r\n', 1), 'header', 'a CR LF line end')
many = b'PSX3D-PRESETS 1\n' + version_entry + b''.join(b'g%d.ini 1\nx' % i for i in range(300)) + b'END\n'
damage_settings('s16', many, 'more than', 'too many files')

damage_settings('s20', pack_bytes.replace(alpha_data, b'[' + alpha_data[1:], 1), 'preset parser refused',
                'a section the app parser does not accept')
damage_cheats('c26', 'cheats-gb.bbc', with_table(2, b_text - 1), 'inflates to', 'a block over its declared output length')
over = fresh('over-input')
os.makedirs(over)
with open(os.path.join(over, 'gb.bbc'), 'wb') as oversized:
    oversized.truncate(validate.SECTION_CAP['cheats-gb'] + 1)
check(build(fresh('oversized'), '--pack', '8', '--only', 'cheats-gb', '--cheats', over).returncode != 0,
      'builder refuses an input larger than its cap')

# An otherwise valid deflate stream with enough empty stored blocks to exceed the packed cap.
body = b'g\tA\t0100ABCD\n'
normal = zlib.compress(body)
large_stream = normal[:2] + b'\0\0\0\xff\xff' * 13120 + normal[2:]
assert len(large_stream) > 65600 and zlib.decompress(large_stream) == body
table = struct.pack('<6I', 1, 28, len(large_stream), len(body), zlib.crc32(body), 0)
table = struct.pack('<I', zlib.crc32(table)) + table
head = struct.pack('<4s6I', b'BBCH', 3, 4, 1, 32, 44, 44 + len(table) + len(large_stream))
damaged = head + struct.pack('<I', zlib.crc32(head)) + struct.pack('<4s2I', b'game', 0, 1) + table + large_stream
damage_cheats('c27', 'cheats-gb.bbc', damaged, 'size or place', 'a block over the packed-byte cap')

too_many = one_game_list(os.path.join(work, 'wide.bbc'), '', b'game',
                         [('g', 'Code', '0100ABCD')] * 32769, 4)
damage_cheats('c28', 'cheats-gb.bbc', too_many, 'too many entries', 'a game over the entry cap')
check(build(fresh('wrong-schema'), '--pack', '6', '--only', 'game-settings',
            '--preset-schema', '99').returncode != 0, 'builder refuses a settings schema the app does not read')

# the settings numbers the manifest must carry
d = copy_of(small, 's17')
write(os.path.join(d, 'manifest.json'), manifest_of(d).replace(',"schema":1', '').encode())
expect(d, 'version, schema and defaults', 'game-settings without its schema')

print('datapack checks: %d failed' % len(failures))
sys.exit(1 if failures else 0)
