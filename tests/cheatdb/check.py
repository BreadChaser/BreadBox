"""tools/cheats/pack.py: code classification and normalizing, game matching, and the file it writes.

  python3 -I tests/cheatdb/check.py <work directory>
"""
import importlib.util
import os
import struct
import subprocess
import sys
import zlib

repo = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
spec = importlib.util.spec_from_file_location('pack', os.path.join(repo, 'tools', 'cheats', 'pack.py'))
pack = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pack)
work = sys.argv[1]


def eq(got, want, what):
    assert got == want, '%s: got %r, wanted %r' % (what, got, want)


# GBA CodeBreaker vectors: kept codes get one "XXXXXXXX YYYY" word per code, joined with '+'
for code, want in [
    ('82003AB0+0063', ('c', '82003AB0 0063')),
    ('82003AB0 0063', ('c', '82003AB0 0063')),
    ('000084F5+000A+100193C0+0007', ('c', '000084F5 000A+100193C0 0007')),
    ('320000200063', ('c', '32000020 0063')),                 # run together, as some lists write it
    ('D0000020+0004', ('c', 'D0000020 0004')),                # a pad check with one button, as mGBA reads it
    ('D0000020+000C', ('e', 'D0000020 000C')),                # two buttons: gpSP would fire on either one
    ('D0000130+0004', ('e', 'D0000130 0004')),                # a variant it does not
    ('900A8409+51B5', ('e', '900A8409 51B5')),                # encrypted seed: gpSP cannot decrypt
    ('D8BAE4D9+4864DCE5', ('e', 'D8BAE4D9+4864DCE5')),        # eight plus eight digits (GameShark/Action Replay)
    ('3300075C+00??', None), ('320232DA+000X', None), ('', None), ('not a code', None),
]:
    eq(pack.classify_gba(code), want, 'gba ' + code)

# Game Boy vectors
for code, want in [
    ('01630AC0', ('g', '01630AC0')),
    ('01630ac0+01630AC1', ('g', '01630AC0+01630AC1')),
    ('91630AC0', ('b', '91630AC0')),                          # a GameShark type the core ignores
    ('01630AC0+91630AC0', ('b', '01630AC0+91630AC0')),        # one code the core ignores: the cheat is not offered
    ('188-86D-6EA', ('n', '188-86D-6EA')),
    ('77E-D0A+18E-D1A-4CA', ('n', '77E-D0A+18E-D1A-4CA')),
    ('$0D24206E', ('b', '$0D24206E')),
    ('01??DCC4', None), ('01XXDCC4', None), ('', None),
]:
    eq(pack.classify_gb(code), want, 'gb ' + code)

# Names: a cheat file belongs to the games of its title whose region it names
games = [('Test Quest (USA)', 'AXVE', 1), ('Test Quest (Europe) (En,Fr)', 'AXVP', 2), ('Test Quest (Japan)', 'AXVJ', 3),
         ('Test Quest (USA) (Beta)', 'AXVB', 4), ('Other (USA)', 'AAAA', 5)]
by_title = {}
for n, s, c in games:
    by_title.setdefault(pack.norm(pack.split_name(n)[0]), []).append((n, s, c))


def keys(name):
    return sorted(s for _, s, _ in pack.match_keys(name, by_title))


eq(keys('Test Quest (USA, Europe) (Code Breaker).cht'), ['AXVE', 'AXVP'], 'both regions')
eq(keys('Test Quest (USA) (Code Breaker).cht'), ['AXVE'], 'one region')
eq(keys('Test Quest (World) (Code Breaker).cht'), ['AXVE', 'AXVJ', 'AXVP'], 'world, no beta')
eq(keys('Test Quest (Germany).cht'), [], 'a region with no game')
eq(keys('Missing Game (USA).cht'), [], 'unknown title')
eq(keys('Test Quest.cht'), [], 'no region and several candidates: no guess')
eq(keys('Test_Quest (USA).cht'), ['AXVE'], 'punctuation')

# The files it writes
fixture = os.path.join(work, 'fixture')
out = os.path.join(work, 'packed')
subprocess.run([sys.executable, '-I', os.path.join(repo, 'tests', 'cheatdb', 'fixture.py'), fixture], check=True)
subprocess.run([sys.executable, '-I', os.path.join(repo, 'tools', 'cheats', 'pack.py'), fixture, out], check=True,
               stdout=subprocess.DEVNULL)


def read_db(name, where=None):
    d = open(os.path.join(where or out, name), 'rb').read()
    magic, ver, kl, cnt, io, do, size, hcrc = struct.unpack('<4s7I', d[:32])
    eq((magic, ver, size, hcrc), (b'BBCH', 3, len(d), zlib.crc32(d[:28]) & 0xFFFFFFFF), name + ' header')
    eq(io + cnt * (kl + 8), do, name + ' index end')
    records, last = {}, None
    for i in range(cnt):
        r = d[io + i * (kl + 8):io + (i + 1) * (kl + 8)]
        key = r[:kl].rstrip(b'\0')
        assert last is None or key > last, name + ' index must be sorted'
        last = key
        off, entries = struct.unpack('<2I', r[kl:])
        crc, nblocks = struct.unpack('<2I', d[do + off:do + off + 8])
        table = d[do + off + 4:do + off + 8 + nblocks * 20]
        eq(zlib.crc32(table) & 0xFFFFFFFF, crc, name + ' table crc')
        lines = []
        for j in range(nblocks):
            boff, packed, text_size, tcrc, first = struct.unpack('<5I', table[4 + j * 20:24 + j * 20])
            eq(first, len(lines), name + ' block starts at its first entry')
            text = zlib.decompress(d[do + boff:do + boff + packed])
            eq((len(text), zlib.crc32(text) & 0xFFFFFFFF), (text_size, tcrc), name + ' block')
            assert text_size < 12000, 'a block stays small: %d' % text_size
            lines += [l.split('\t') for l in text.decode('utf-8').split('\n')[:-1]]
        eq(len(lines), entries, name + ' entry count')
        records[key] = lines
    return records


gba = read_db('gba.bbc')
K1, K2 = bytes.fromhex('11111111'), bytes.fromhex('22222222')
eq(sorted(gba), [K1, K2], 'gba keys are the ROM CRC-32s; a game with only unrunnable codes has no list at all')
eq(gba[K1], gba[K2], 'both regions share the list')
eq([e[0] for e in gba[K1]], ['c', 'c', 'c', 'c'], 'gba: codes the core cannot run, and templates, are left out')
eq(gba[K1][3][1], 'Quote "inside" and café', 'quotes and accents survive')
eq(gba[K1][2][2], '32000020 0063', 'joined code split')

gb = read_db('gb.bbc')
eq(sorted(gb), [struct.pack('>I', 0x0000B160), struct.pack('>I', 0x0BADF00D), struct.pack('>I', 0xDEADBEEF)], 'gb keys (Game Boy and Color together)')
eq(len(gb[struct.pack('>I', 0x0000B160)]), 8190, 'a list past 256 is whole')
eq([e[0] for e in gb[struct.pack('>I', 0xDEADBEEF)]], ['g', 'n'], 'gb: a GameShark type the core ignores is left out')
eq(gb[struct.pack('>I', 0x0BADF00D)][0][1], 'Vidas infinitas café', 'a Latin-1 list is read as Latin-1')

ps1 = read_db('ps1.bbc')
eq(sorted(ps1), [b'Test Game (Europe) (Game Buster)', b'Test Game (USA) (GameShark)'], 'ps1 keys are file names')
usa = ps1[b'Test Game (USA) (GameShark)']
eq([e[1][:12] for e in usa], ['Infinite Liv', 'Infinite hea'], 'a template and an empty code are left out')
assert len(usa[1][1]) > 150, 'a long description is kept whole'
eq(usa[1][1].endswith('x' * 20), True, 'long description ends intact')

# A separate list full of naming problems: the same name and code twice, a name that documents a
# typed value with '?', a one-letter name, and two distinct codes that share one name. --lint flags
# the first three without dropping the two distinct cheats.
lint_fix = os.path.join(work, 'lint-fixture')


def lint_put(rel, data):
    p = os.path.join(lint_fix, rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, 'w', encoding='utf-8') as fh:
        fh.write(data)


def cht(entries):
    text = 'cheats = %d\n\n' % len(entries)
    for i, (d, c) in enumerate(entries):
        text += 'cheat%d_desc = "%s"\ncheat%d_code = "%s"\ncheat%d_enable = false\n\n' % (i, d, i, c, i)
    return text


lint_put('metadat/no-intro/Nintendo - Game Boy Advance.dat', '''clrmamepro (
	name "Nintendo - Game Boy Advance"
)
game (
	name "Lint Game (USA)"
	rom ( name "Lint Game (USA).gba" size 8388608 crc 44444444 serial "ALGE" )
	serial "ALGE"
)
''')
# the packer packs every system, so the empty others must exist too
os.makedirs(os.path.join(lint_fix, 'cht/Nintendo - Game Boy Color'), exist_ok=True)
lint_put('metadat/no-intro/Nintendo - Game Boy Color.dat', 'clrmamepro (\n\tname "x"\n)\n')
lint_put('metadat/no-intro/Nintendo - Game Boy.dat', '''clrmamepro (
	name "Nintendo - Game Boy"
)
game (
	name "Control Game (USA)"
	rom ( name "Control Game (USA).gb" size 65536 crc AABBCCDD )
)
''')
# a raw cp1252 smart quote (a C1 control byte after the latin-1 read): clean_name repairs it to
# curly quotes and --lint flags the control byte in the source.
os.makedirs(os.path.join(lint_fix, 'cht/Nintendo - Game Boy'), exist_ok=True)
with open(os.path.join(lint_fix, 'cht/Nintendo - Game Boy/Control Game (USA) (GameShark).cht'), 'wb') as fh:
    fh.write(b'cheats = 1\n\ncheat0_desc = "He said \x93hi\x94"\ncheat0_code = "01630AC0"\ncheat0_enable = false\n\n')
lint_put('cht/Sony - PlayStation/Lint Game (USA) (GameShark).cht', cht([('Infinite Lives', '80001000 0009')]))
lint_put('cht/Nintendo - Game Boy Advance/Lint Game (USA) (Code Breaker).cht', cht([
    ('Max Money', '82003AB0+0063'),
    ('Max Money', '82003AB0+0063'),
    ('Start with ?? lives', '82003AB0+0064'),
    ('A', '82003AB0+0065'),
    ('Invincible', '82003AB0+0066'),
    ('Invincible', '82003AB0+0067'),
]))
lint_out = os.path.join(work, 'lint-out')
lint = subprocess.run([sys.executable, '-I', os.path.join(repo, 'tools', 'cheats', 'pack.py'),
                       '--lint', lint_fix, lint_out], check=True, capture_output=True, text=True).stdout
for want in ('duplicate: 1', 'placeholder: 1', 'single-letter: 1', 'control: 1',
             'gba 44444444 duplicate Max Money', 'gba 44444444 placeholder Start with ?? lives',
             'gba 44444444 single-letter A', 'gb aabbccdd control He said \x93hi\x94'):
    assert want in lint, '--lint report missing %r:\n%s' % (want, lint)
lint_gba = read_db('gba.bbc', lint_out)
eq([e[2] for e in lint_gba[bytes.fromhex('44444444')]],
   ['82003AB0 0063', '82003AB0 0064', '82003AB0 0065', '82003AB0 0066', '82003AB0 0067'],
   'a duplicate name+code is kept once; two distinct codes that share a name are both kept')
# the control-byte name is repaired to real curly quotes in the packed list
lint_gb = read_db('gb.bbc', lint_out)
eq(lint_gb[struct.pack('>I', 0xAABBCCDD)][0][1], 'He said \u201chi\u201d', 'a cp1252 smart quote is repaired')
print('cheat database packer PASS')
