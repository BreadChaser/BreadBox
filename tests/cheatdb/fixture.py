"""A tiny libretro-database tree for the cheat list tests: python3 -I fixture.py <directory>."""
import os
import sys

root = sys.argv[1]


def put(rel, data):
    path = os.path.join(root, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(data if isinstance(data, bytes) else data.encode('utf-8'))


def cht(entries):
    out = 'cheats = %d\n\n' % len(entries)
    for i, (d, c) in enumerate(entries):
        out += 'cheat%d_desc = "%s"\ncheat%d_code = "%s"\ncheat%d_enable = false\n\n' % (i, d, i, c, i)
    return out


LONG = 'Infinite health for every character in the party, also keeps the stamina bar full during the long ' \
       'boss fights and the underwater levels (press L+R to toggle it back off) ' + 'x' * 20

# PlayStation: key = file name
put('cht/Sony - PlayStation/Test Game (USA) (GameShark).cht', cht([
    ('Infinite Lives "N. Sanity Beach" Stage', '80001000 0009'),
    ('Needs a value', '80001002 00??'),
    ('No code', ''),
    (LONG, '80001004 0063+80001006 0063'),
]))
put('cht/Sony - PlayStation/Test Game (Europe) (Game Buster).cht', cht([('Pal only', '80002000 0001')]))

# GBA: key = CRC-32 of the ROM (big endian), from the no-intro list of retail dumps
put('metadat/no-intro/Nintendo - Game Boy Advance.dat', '''clrmamepro (
	name "Nintendo - Game Boy Advance"
)
game (
	name "Test Quest (USA)"
	rom ( name "Test Quest (USA).gba" size 8388608 crc 11111111 serial "AXVE" )
	serial "AXVE"
)
game (
	name "Locked Game (USA)"
	rom ( name "Locked Game (USA).gba" size 8388608 crc 33333333 serial "ALKE" )
	serial "ALKE"
)
game (
	name "Test Quest (Europe) (En,Fr)"
	rom ( name "Test Quest (Europe) (En,Fr).gba" size 8388608 crc 22222222 serial "AXVP" )
	serial "AXVP"
)
''')
put('cht/Nintendo - Game Boy Advance/Test Quest (USA, Europe) (Code Breaker).cht', cht([
    ('Max Money', '82003AB0+0063'),
    ('Two lines', '000084F5+000A+100193C0+0007'),
    ('Joined', '320000200063'),
    ('Eight plus eight', 'D8BAE4D9+4864DCE5'),
    ('Template', '3300075C+00??'),
    ('Quote "inside" and café', '32000010+0063'),
]))
put('cht/Nintendo - Game Boy Advance/Locked Game (USA) (Code Breaker).cht', cht([('Only encrypted', '900A8409+51B5'), ('Plain-looking after the seed', '82003AB0+0063'), ('Eight plus eight', 'D8BAE4D9+4864DCE5')]))
# a title that is not in the list: no key, so it is left out
put('cht/Nintendo - Game Boy Advance/Unknown Game (USA) (Code Breaker).cht', cht([('Whatever', '82003AB0+0063')]))

# Game Boy: key = CRC-32 of the ROM (big endian)
put('metadat/no-intro/Nintendo - Game Boy.dat', '''clrmamepro (
	name "Nintendo - Game Boy"
)
game (
	name "Pocket Test (USA)"
	rom ( name "Pocket Test (USA).gb" size 65536 crc DEADBEEF )
)
game (
	name "Big Pocket (USA)"
	rom ( name "Big Pocket (USA).gb" size 65536 crc 0000B160 )
)
''')
put('metadat/no-intro/Nintendo - Game Boy Color.dat', '''clrmamepro (
	name "Nintendo - Game Boy Color"
)
game (
	name "Colour Test (World)"
	rom ( name "Colour Test (World).gbc" size 131072 crc 0BADF00D )
)
''')
put('cht/Nintendo - Game Boy/Pocket Test (USA) (GameShark).cht', cht([
    ('Infinite Lives', '01630AC0'),
    ('Other type', '91630AC0'),
    ('Game Genie', '188-86D-6EA'),
    ('Typed value', '01XXDCC4'),
]))
# a Latin-1 file (not UTF-8)
put('cht/Nintendo - Game Boy Color/Colour Test (World) (GameShark).cht', cht([('Vidas infinitas café', '01030AC0')]).encode('latin-1'))

# the worst list shipped has 8,189 entries (long codes too: a 1,300-character line)
put('cht/Nintendo - Game Boy/Big Pocket (USA) (GameShark).cht', cht(
    [('Big cheat %d' % i, '01%02X%04X' % (i % 256, 0xC000 + i)) for i in range(8189)] +
    [('Long code', '+'.join('01%02X%04X' % (i % 256, 0xE000 + i) for i in range(144)))]))
