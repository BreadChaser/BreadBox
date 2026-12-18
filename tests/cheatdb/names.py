"""Name cleanup and fixes of the packed lists: repaired text, the renamed timer cheat, the dropped one that did nothing."""
import os
import sys

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
sys.path.insert(0, os.path.join(root, 'tools/cheats'))
import pack
import rename

assert pack.clean_name('Kirby &amp; Co') == 'Kirby & Co'
assert pack.clean_name('PokÃ\u0083Â©mon') == 'Pokémon'
assert pack.clean_name('Café') == 'Café'          # real accents stay
assert pack.clean_name('plain') == 'plain'
shipped = os.path.join(root, 'assets/romfs/cheats')
for name in ('ps1', 'gba', 'gb'):
    _, records = rename.read_db(os.path.join(shipped, name + '.bbc'))
    for key, entries in records:
        for kind, desc, code in entries:
            assert '&amp;' not in desc and 'Ã' not in desc, (name, desc)
            if name == 'ps1' and key.startswith(b'CTR - Crash Team Racing (USA) (GameShark)'):
                assert desc != 'Time Always 0:00:00'
            if name == 'ps1' and key.startswith(b'Metal Gear Solid (USA) (Disc 1) (GameShark)'):
                assert desc != 'FAMAS Rifle And Ammo', 'it froze the picture on the Rev 1 disc'
            if name == 'ps1' and key.startswith(b'Resident Evil 3 - Nemesis (USA) (GameShark)'):
                assert desc not in ('Bloody Water', 'Tiny Character When Entering A Save Room') and not desc.startswith('Turbo/Slowmo'), desc
            if name == 'gb' and key == bytes.fromhex('2c27ec70'):
                assert desc != 'Unlimited Time', 'the Super Mario Land entry that does not stop the timer is out'
_, ps1 = rename.read_db(os.path.join(shipped, 'ps1.bbc'))
ctr = dict(ps1)[b'CTR - Crash Team Racing (USA) (GameShark)']
assert any(d.startswith('Freeze timer') and c == '80035012+2400' for _, d, c in ctr)
print('cheat names PASS')
