"""The packer's GBA code rules against the shared vectors, the per-file encryption seed and the Game Genie check."""
import os
import sys

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
sys.path.insert(0, os.path.join(root, 'tools/cheats'))
import pack

bad = 0
for line in open(os.path.join(root, 'tests/cheatdb/gba_code_vectors.txt')):
    if line.startswith('#') or not line.strip('\n'):
        continue
    kind, code = line.rstrip('\n').split('\t')
    if (kind == 'ok') != pack.gba_code_ok(code):
        print('MISMATCH', kind, code)
        bad += 1
assert not bad
# classification: plain CodeBreaker is c, anything gpSP cannot run as written is e
assert pack.classify_gba('32000010 0063')[0] == 'c'
assert pack.classify_gba('54EA36996E4A')[0] == 'e'          # ciphertext: a super code with 0x6E4A words is not there
assert pack.classify_gba('D0000020 000C+32000012 0063')[0] == 'e'
# Game Genie: the complemented address nibble must be 8..F (ROM is 0000..7FFF)
assert pack.classify_gb('009-1E1-3B7')[0] == 'b' and pack.classify_gb('30C-C53')[0] == 'b'
assert pack.classify_gb('FA6-DBB-4C1')[0] == 'n' and pack.classify_gb('051-BBF-F7E')[0] == 'n'
# a game whose entries all went leaves no empty record in the packed file
import tempfile, rename
out = tempfile.mkdtemp()
pack.write_db(os.path.join(out, 'x.bbc'), 4, [(b'AAAA', []), (b'BBBB', [('c', 'One', '32000010 0001')])], 'gba')
_, records = rename.read_db(os.path.join(out, 'x.bbc'))
assert [k for k, _ in records] == [b'BBBB'], records
# nothing the app would refuse is shipped (28 entries installed a bogus master hook, 60 ran payload words behind a false check)
import rename as _rename
_, shipped = _rename.read_db(os.path.join(root, 'assets/romfs/cheats/gba.bbc'))
failing = [(k.hex(), d) for k, entries in shipped for _, d, c in entries if not pack.gba_code_ok(c)]
assert not failing, failing[:5]
print('GBA codes (packer) PASS')
