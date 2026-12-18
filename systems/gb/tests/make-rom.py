#!/usr/bin/env python3
"""Generate original CC0 GB and GBC conformance cartridges without a boot ROM."""
from pathlib import Path
import sys


def cartridge(color):
    rom = bytearray(32 * 1024)
    rom[0x100:0x104] = bytes.fromhex('00 c3 50 01')  # NOP, JP $0150
    rom[0x134:0x13e] = b'BB TEST GB'
    rom[0x143] = 0xc0 if color else 0  # CGB-only or DMG
    rom[0x147:0x14a] = bytes([0x10 if color else 0x03, 0, 2])  # 8 KiB battery
    rom[0x14d] = (-sum(rom[0x134:0x14d]) - 25) & 255
    program = bytearray()

    def code(hex_bytes):
        program.extend(bytes.fromhex(hex_bytes))

    def io(port, value):
        program.extend((0x3e, value, 0xe0, port))  # LD A,value / LDH (port),A

    code('f3 31 fe df')             # DI / LD SP,$dffe
    io(0x40, 0)                     # LCD off while writing VRAM
    io(0x47, 0xe4)                  # DMG background shades
    if color:
        io(0x68, 0x80)              # CGB palette 0, enable auto-increment
        for value in bytes.fromhex('ff 7f 1f 00 e0 03 00 7c'):
            io(0x69, value)
    code('21 00 80 06 08')          # HL = tile 0, B = 8 rows
    code('3e aa 22 3e cc 22 05 20 f7')
    code('3e 0a ea 00 00')         # enable cartridge SRAM
    io(0x26, 0x80)                  # enable APU
    io(0x24, 0x77)                  # volume
    io(0x25, 0x11)                  # route pulse 1 to both speakers
    io(0x11, 0x80)
    io(0x12, 0xf0)
    io(0x13, 0x00)
    io(0x14, 0x87)                  # trigger a continuous tone
    io(0x40, 0x91)                  # LCD on
    code('21 00 c0 36 00')          # frame counter
    # Wait for VBlank, scroll and update battery once, then wait for visible scanlines.
    code('f0 44 fe 90 38 fa 34 7e e0 43 ea 00 a0 f0 44 fe 90 30 fa 18 eb')
    rom[0x150:0x150 + len(program)] = program
    return rom


def clock_cartridge(huc3=False):
    """MBC3 + timer (or HuC3) cartridge that latches the clock and copies its registers to battery RAM."""
    rom = bytearray(32 * 1024)
    rom[0x100:0x104] = bytes.fromhex('00 c3 50 01')  # NOP, JP $0150
    rom[0x134:0x13e] = b'BB TEST RTC'[:10]
    rom[0x143] = 0xc0                               # CGB only
    rom[0x147:0x14a] = bytes([0xfe if huc3 else 0x10, 0, 2])  # HuC3 or MBC3+TIMER+RAM+BATTERY, 8 KiB RAM
    rom[0x14d] = (-sum(rom[0x134:0x14d]) - 25) & 255
    program = bytearray()

    def code(hex_bytes):
        program.extend(bytes.fromhex(hex_bytes))

    code('f3 31 fe df')                  # DI / LD SP,$dffe
    if not huc3:
        code('3e 0a ea 00 00')          # enable RAM and clock registers
        code('3e 00 ea 00 60 3e 01 ea 00 60')   # latch: write 0 then 1 to $6000
        for i, reg in enumerate(range(8, 13)):   # S, M, H, DL, DH
            code('3e %02x ea 00 40 fa 00 a0 ea %02x c0' % (reg, i))   # select, read, keep in WRAM
        code('3e 00 ea 00 40')          # RAM bank 0
        for i in range(5):
            code('fa %02x c0 ea %02x a0' % (i, i))   # copy into battery RAM
    code('18 fe')                        # JR $ (idle)
    rom[0x150:0x150 + len(program)] = program
    return rom


path = Path(sys.argv[1])
if '--clock' in sys.argv:
    path.write_bytes(clock_cartridge())
elif '--huc3' in sys.argv:
    path.write_bytes(clock_cartridge(huc3=True))
else:
    path.write_bytes(cartridge(path.suffix == '.gbc'))
