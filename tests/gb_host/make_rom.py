"""Small original GB cheats and CGB hardware probe programs."""
from pathlib import Path
import sys

path = Path(sys.argv[1])
rom = bytearray(0x10000 if path.suffix == ".gb" else 0x8000)
rom[0x100:0x104] = bytes.fromhex('00 c3 50 01')
rom[0x134:0x13f] = b'BB IO PROBE'
rom[0x143] = 0xc0 if path.suffix == '.gbc' else 0
if path.suffix == '.gb':
    rom[0x147:0x149] = bytes((1, 1))  # MBC1, four 16 KiB banks.
rom[0x14d] = (-sum(rom[0x134:0x14d]) - 25) & 255
code = bytearray.fromhex('f3 31 fe df 21 00 c0')

def io(register, value):
    code.extend((0x3e, value, 0xe0, register))

def record(register):
    code.extend((0xf0, register, 0x22))

def store(address, value):
    code.extend((0x3e, value, 0xea, address & 255, address >> 8))

def probe(address):
    code.extend((0xfa, address & 255, address >> 8, 0x22))

if path.suffix == '.gb':
    rom[0x4000] = 0x36
    rom[0x8000] = 0x47
    rom[0x40] = 0xd9  # RETI. The GameShark applies when VBlank dispatches.
    io(0x40, 0x91)
    io(0xff, 1)
    code.extend((0xfb, 0))
    store(0xc123, 0)
    loop = len(code)
    store(0x2000, 1)
    code.extend(bytes.fromhex('fa 00 40 ea 00 c0'))
    store(0x2000, 2)
    code.extend(bytes.fromhex('fa 00 40 ea 01 c0'))
    code.extend((0x18, (loop - len(code) - 2) & 255))
else:
    io(0x4d, 0)
    record(0x4d)
    io(0x4d, 1)
    code.extend(bytes.fromhex('10 00'))
    record(0x4d)
    io(0x02, 0)
    record(0x02)
    io(0x02, 2)
    record(0x02)
    io(0x01, 0)
    io(0x02, 0x83)
    code.extend(bytes(256))
    record(0x01)
    io(0x02, 0x80)  # External clock: no peer to shift our byte.
    io(0x01, 0xff)
    code.extend(bytes(32))
    record(0x01)
    io(0x02, 0)
    record(0x55)
    io(0x56, 0)
    record(0x56)
    io(0x56, 0xc1)
    record(0x56)
    io(0x40, 0)
    io(0x4f, 1)
    store(0xc100, 0xc3)
    for reg, val in ((0x51,0xc1),(0x52,0),(0x53,0),(0x54,0),(0x55,0)):
        io(reg,val)
    probe(0x8000)
    io(0x40, 0x91)
    store(0xc110, 0x79)
    store(0xc120, 0xde)
    for reg, val in ((0x51,0xc1),(0x52,0x10),(0x53,0),(0x54,0x10),(0x55,0x81)):
        io(reg,val)
    record(0x55)
    code.extend(bytes.fromhex('f0 44 fe 05 38 fa'))
    record(0x55)
    io(0x40, 0)
    probe(0x8010)
    probe(0x8020)
    io(0x68, 0x8f)
    record(0x68)
    io(0x69, 0x1f)
    record(0x68)
    io(0x68, 0x8f)
    record(0x69)
    # SVBK 0 aliases bank 1, while bank 2 keeps its own contents.
    io(0x70, 1)
    store(0xd000, 0x59)
    io(0x70, 2)
    store(0xd000, 0xa6)
    io(0x70, 0)
    record(0x70)
    probe(0xd000)
    io(0x70, 2)
    probe(0xd000)

    # Cancel a six-block transfer after the first HBlank.
    store(0x8030, 0)
    store(0x8040, 0)
    store(0xc130, 0x49)
    store(0xc140, 0x47)
    io(0x40, 0x91)
    for reg, val in ((0x51,0xc1),(0x52,0x30),(0x53,0),(0x54,0x30),(0x55,0x85)):
        io(reg,val)
    code.extend(bytes.fromhex('f0 55 fe 05 28 fa'))  # One block has moved.
    record(0x55)
    io(0x55, 0)
    record(0x55)
    code.extend(bytes.fromhex('f0 44 fe 05 38 fa'))  # Let several more HBlanks pass.
    record(0x55)
    io(0x40, 0)
    probe(0x8030)
    probe(0x8040)
    # Rewrite an active transfer during mode 2, after one of six blocks.
    for i in range(6):
        store(0x8050 + 16 * i, 0)
        store(0xc150 + 16 * i, 0x65 + i)
    io(0x40, 0x91)
    for reg, val in ((0x51,0xc1),(0x52,0x50),(0x53,0),(0x54,0x50),(0x55,0x85)):
        io(reg,val)
    code.extend(bytes.fromhex('f0 55 fe 05 28 fa'))  # One block has moved.
    code.extend(bytes.fromhex('f0 41 e6 03 fe 02 20 f8'))  # Wait for mode 2.
    io(0x55, 0x82)
    record(0x55)
    code.extend(bytes.fromhex('f0 44 fe 0a 38 fa'))
    record(0x55)
    io(0x40, 0)
    for i in range(6):
        probe(0x8050 + 16 * i)
    code.extend(bytes.fromhex('36 7e 18 fe'))
rom[0x150:0x150 + len(code)] = code
path.write_bytes(rom)
