#!/usr/bin/env python3
"""Issue #9: about 200 GBA ROMs, many of them Pokemon hacks, and some never reach the Collection.

Builds 250 synthetic games in one folder: ordinary ROMs, 30 hacks that keep one game code and title (BPEE,
"POKEMON EMER") but differ in content, and the header oddities hacks ship with. Runs the real index scan
(tests/bb_index/check.c list) and checks that every file mGBA would play is listed once, under its own key.
Usage: hacks.py <dir with ./check> <repo root> [--fixtures-only]"""
from pathlib import Path
import re, subprocess, sys, zipfile

tmp, root = Path(sys.argv[1]), Path(sys.argv[2])
source = (root / 'systems/gba/gba_cart.c').read_text()
logo = bytes(int(x, 16) for x in re.findall(r'0x[0-9a-fA-F]+', re.search(r'nintendo_logo\[156\] = \{(.*?)\};', source, re.S)[1]))


def header(title, code, complement=True, good_logo=True):
    h = bytearray(192)
    h[0:4] = b'\x2e\x00\x00\xea'   # b to the entry point, as every ROM starts
    h[4:160] = logo if good_logo else bytes(156)
    h[0xa0:0xac] = title.encode().ljust(12, b'\0')[:12]
    h[0xac:0xb0] = code.encode()
    h[0xb0:0xb2] = b'01'
    h[0xb2] = 0x96
    h[0xbd] = (-sum(h[0xa0:0xbd]) - 0x19) & 255
    if not complement:
        h[0xbd] ^= 0x5a
    return bytes(h)


def rom(h, seed, size=4096):
    """A minimal valid program: the header's entry branch lands on `b .` at 0xC0, so a core runs it (an idle loop)
    instead of executing data; the bytes after it only make each game's content (and identity) its own."""
    loop = b'\xfe\xff\xff\xea'
    body = bytes((seed * 31 + i * 7) & 255 for i in range(size - len(h) - len(loop)))
    return h + loop + body


folder = tmp / 'hacks/roms/gba'
folder.mkdir(parents=True)
want = {}   # file name -> why it must be listed


def put(name, data, why):
    (folder / name).write_bytes(data)
    want[name] = why


for i in range(177):
    put(f'Game {i:03}.gba', rom(header(f'GAME{i:03}', f'G{i:03}'[:4]), i), 'ordinary')
for i in range(30):   # Emerald hacks keep BPEE and the title; content differs
    put(f'Emerald hack {i:02}.gba', rom(header('POKEMON EMER', 'BPEE'), 1000 + i), 'same code and title')
for i in range(8):    # a hack that renamed its internal title without fixing the complement byte
    put(f'Renamed hack {i}.gba', rom(header(f'UNBOUND{i}', 'BPRE', complement=False), 2000 + i), 'bad complement')
for i in range(2):
    put(f'No logo {i}.gba', rom(header(f'NOLOGO{i}', 'BPRE', good_logo=False), 3000 + i), 'no Nintendo logo')
for i, size in enumerate((3 * 1024 * 1024 + 123, 17 * 1024 * 1024 - 5, 300000)):
    put(f'Odd size {i}.gba', rom(header(f'ODD{i}', 'BPRE'), 4000 + i, 8192), 'size not a power of two')
    with (folder / f'Odd size {i}.gba').open('ab') as f:
        f.truncate(size)
put('Big hack.gba', rom(header('BIG', 'BPEE'), 5000), 'over 32 MiB')
with (folder / 'Big hack.gba').open('ab') as f:
    f.truncate(40 * 1024 * 1024)
for i in range(5):
    with zipfile.ZipFile(folder / f'Zipped {i}.zip', 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr(f'Zipped {i}.gba', rom(header('POKEMON EMER', 'BPEE'), 6000 + i))
    want[f'Zipped {i}.zip'] = 'zipped'
for i in range(2):
    put(f'UPPER CASE {i}.GBA', rom(header(f'UPPER{i}', 'BPRE'), 7000 + i), 'upper-case extension')
put('L' * 200 + '.gba', rom(header('LONGNAME', 'BPRE'), 8000), 'long name')
put('Pokémon Ünicode.gba', rom(header('UNICODE', 'BPRE'), 8001), 'non-ASCII name')
for i in range(20):
    put(f'Fire Red hack {i:02}.gba', rom(header('POKEMON FIRE', 'BPRE'), 9000 + i), 'same code and title')
# Not games: a .sav and a text file stay out.
(folder / 'Emerald hack 00.sav').write_bytes(bytes(131072))
(folder / 'readme.txt').write_text('hi')

if sys.argv[3:] == ['--fixtures-only']:
    raise SystemExit(0)

out = subprocess.run(['./check', 'list', 'hacks/roms'], cwd=tmp, capture_output=True, text=True, check=True).stdout
rows = [line.split('\t') for line in out.splitlines() if '\t' in line]
listed = {Path(p).name: key for p, key in rows}
missing = sorted(set(want) - set(listed))
keys = [key for _, key in rows]
by_reason = {}
for name in missing:
    by_reason.setdefault(want[name], []).append(name)
print(f'{len(want)} games, {len(rows)} rows, {len(set(keys))} distinct keys')
for why, names in sorted(by_reason.items()):
    print(f'  MISSING {len(names)} ({why}): {names[:3]}')
assert len(keys) == len(set(keys)), 'two rows share a key'
assert not set(listed) - set(want), sorted(set(listed) - set(want))
assert not missing, by_reason
print('250 GBA games incl. 50 hacks sharing a game code and title, odd headers and sizes: every one listed once PASS')
