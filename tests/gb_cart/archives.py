"""Original test cartridges, including a maximum-size Color image."""
import sys
import zipfile
from pathlib import Path

root = Path(sys.argv[1])


def archive(name, entries, compression=zipfile.ZIP_DEFLATED):
    with zipfile.ZipFile(root / name, 'w', compression) as z:
        for entry, data in entries:
            z.writestr(entry, data)


def game(color):
    data = bytearray(8388608 if color else 32768)
    data[0x134:0x13b] = b'BB TEST'
    data[0x143] = 0xc0 if color else 0
    data[0x147:0x14a] = bytes([0x1b, 8 if color else 0, 4])
    data[0x14d] = (-sum(data[0x134:0x14d]) - 25) & 255
    for i in range(0x200, len(data), 512):
        data[i:i+4] = i.to_bytes(4, 'little')
    return data


rom = game(False)
inner = 'games/Inner [USA].GB'
(root / 'Game [USA].gb').write_bytes(rom)
archive('Game [USA].zip', [('__MACOSX/._junk.gb', b'x'), (inner, rom), ('Read me.txt', b'test')])
archive('Color [USA].ZIP', [('games/Inner [USA].gbc', game(True))])
archive('Misnamed.zip', [('Mono.gbc', rom)])
archive('Empty.zip', [])
archive('Notes.zip', [('notes.txt', b'test')])
archive('Several.zip', [(inner, rom), ('another.gbc', rom)])
for ext in ['gba', 'nes']:
    archive(ext + '.zip', [(inner, rom), ('other.' + ext, rom)])
archive('Oversized.zip', [(inner, bytes(8388608 + 16384))])
archive('Encrypted.zip', [(inner, rom)])
path = root / 'Encrypted.zip'
data = bytearray(path.read_bytes())
data[6] |= 1
data[data.index(b'PK\x01\x02') + 8] |= 1
path.write_bytes(data)
(root / 'Truncated.zip').write_bytes(data[:-22])
archive('Corrupt.zip', [(inner, rom)], zipfile.ZIP_STORED)
path = root / 'Corrupt.zip'
data = bytearray(path.read_bytes())
data[data.index(rom) + len(rom) - 1] ^= 1
path.write_bytes(data)
(root / 'Odd [USA].gb').write_bytes(rom + b'x')
archive('Odd [USA].zip', [(inner, rom + b'x')])
archive('Same [USA].zip', [(inner, rom)], zipfile.ZIP_STORED)
changed = rom.copy()
changed[1024] ^= 1  # outside all listing windows
archive('Replacement [Rev 2].zip', [(inner, changed)], zipfile.ZIP_STORED)
rom[-1] ^= 1
archive('Other [Rev 1].zip', [(inner, rom)])
