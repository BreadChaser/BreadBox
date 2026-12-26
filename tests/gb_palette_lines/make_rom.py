"""Small original Color program: tiles with all four colours, a different palette per map column, and
background palette bytes rewritten in every horizontal blank (as Bionic Commando: Elite Forces does)."""
from pathlib import Path
import sys

rom = bytearray(0x8000)
rom[0x100:0x104] = bytes.fromhex('00 c3 50 01')
title = b'BB PAL LINES'
rom[0x134:0x134 + len(title)] = title
rom[0x143] = 0xc0
rom[0x14d] = (-sum(rom[0x134:0x14d]) - 25) & 255

code = bytearray()
def emit(hexes):
    code.extend(bytes.fromhex(hexes))
def jr_back(op, target):
    code.extend((op, (target - (len(code) + 2)) & 255))

emit('f3 31 fe ff')                      # di; ld sp,$fffe
wait = len(code); emit('f0 44 fe 90'); jr_back(0x20, wait)   # wait for line 144
emit('af e0 40')                         # LCD off
emit('21 00 80 06 08')                   # tile 0: colours 0-3 across each row
tile = len(code); emit('3e 55 22 3e 33 22 05'); jr_back(0x20, tile)
emit('21 00 98 01 00 04')                # map: tile 0 everywhere
fill = len(code); emit('af 22 0b 78 b1'); jr_back(0x20, fill)
emit('3e 01 e0 4f 21 00 98 01 00 04')    # bank 1: palette = column & 7
attr = len(code); emit('7d e6 07 22 0b 78 b1'); jr_back(0x20, attr)
emit('af e0 4f 3e 91 e0 40 0e 00 1e 00')  # bank 0, LCD on, counters
main = len(code); emit('f0 41 e6 03'); jr_back(0x20, main)   # wait for horizontal blank
emit('7b e6 3f f6 80 e0 68 1c')          # BCPS = auto-increment from a moving index
for _ in range(8):
    emit('79 e0 69 0c')                  # BCPD <- counter
leave = len(code); emit('f0 41 e6 03'); jr_back(0x28, leave)
target = 0x150 + main
code.extend((0xc3, target & 255, target >> 8))
rom[0x150:0x150 + len(code)] = code
assert len(rom) == 0x8000, 'the cartridge loader requires two complete 16 KiB banks'
Path(sys.argv[1]).write_bytes(rom)
