"""Generate an original CC0 probe for STAT coincidence across LCDC restarts."""
from pathlib import Path
import sys

color = sys.argv[1].endswith('.gbc')
rom = bytearray(0x8000)
rom[0x100:0x104] = bytes.fromhex('00 c3 50 01')
rom[0x134:0x13d] = b'STAT TEST'
rom[0x143] = 0xc0 if color else 0
rom[0x14d] = (-sum(rom[0x134:0x14d]) - 25) & 255
program = bytearray.fromhex('f3 31 fe df 21 00 c0')  # DI, stack, results at $C000


def io(register, value):
    program.extend((0x3e, value, 0xe0, register))  # LD A,value; LDH (register),A


def record(register, mask=255):
    program.extend((0xf0, register, 0xe6, mask, 0x22))  # LDH A,(register); AND mask; LDI (HL),A


io(0xff, 0)  # Keep IRQs pending in IF for the probe to read.
io(0x40, 0x80)
io(0x41, 0x40)
for before, after in ((0x90, 1), (0x90, 0), (1, 1), (1, 0)):
    # Wait to leave LY 144, then wait until it rolls around again.
    program.extend(bytes.fromhex('f0 44 fe 90 28 fa f0 44 fe 90 20 fa'))
    io(0x45, before)
    io(0x40, 0)
    io(0x0f, 0)
    record(0x41)
    io(0x45, after)
    record(0x41)
    io(0x40, 0x80)
    record(0x41)
    record(0x0f, 2)

program.extend(bytes.fromhex('36 7e 18 fe'))  # Completion marker and idle.
rom[0x150:0x150 + len(program)] = program
Path(sys.argv[1]).write_bytes(rom)
