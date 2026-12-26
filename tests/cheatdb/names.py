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

# A stray Windows-1252 byte (the 0x9d that splits a smart quote in half) must not defeat the repair:
# the double-encoded quotes reassemble into real curly quotes instead of leaking a control byte.
kirby = 'Choose Which Item The â€œStuffed Kirbyâ€\x9d Is Thinking (You Choose The Item You Want)'
assert pack.clean_name(kirby) == 'Choose Which Item The \u201cStuffed Kirby\u201d Is Thinking (You Choose The Item You Want)'

# A lone smart quote read as a cp1252 byte arrives as a C1 control and becomes the real quote.
assert pack.clean_name('He said \u0093hi\u0094') == 'He said \u201chi\u201d'
assert pack.clean_name('It\u0092s \u2018great\u2019') == 'It\u2019s \u2018great\u2019'
# An undefined C1 byte that is not part of a repairable sequence is dropped, never kept.
assert pack.clean_name('A\x9dB') == 'AB'
assert pack.clean_name('Left\x81\x8d\x8f\x90Right') == 'LeftRight'
# Names that are already clean (real accents, punctuation, curly quotes) stay exactly as they are.
assert pack.clean_name('\u201cAlready curly\u201d \u2014 em dash \u2013 en dash') == '\u201cAlready curly\u201d \u2014 em dash \u2013 en dash'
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
