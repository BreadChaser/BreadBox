"""Generate an original CC0 ROM for the upper Game Boy OAM DMA source pages."""
from pathlib import Path
import sys

path = Path(sys.argv[1])
rom = bytearray(0x8000)
rom[0x100:0x104] = bytes.fromhex('00 c3 50 01')
rom[0x134:0x13c] = b'OAM TEST'
rom[0x143] = 0xc0 if path.suffix == '.gbc' else 0
rom[0x14d] = (-sum(rom[0x134:0x14d]) - 25) & 255
code = bytearray.fromhex('f3 31 fe df af e0 40 21 10 c0')

def store(address, value):
    code.extend((0x3e, value, 0xea, address & 255, address >> 8))

for address, value in ((0xc000,0x29),(0xde00,0xa5),(0xdf00,0xc3)):
    store(address,value)

# LDH (DMA),A; wait for all 160 copies in HRAM; RET.
for index, byte in enumerate(bytes.fromhex('e0 46 3e 2c 3d 20 fd c9')):
    store(0xff80+index,byte)
for page in (0xc0,0xe0,0xfe,0xff):
    code.extend((0x3e,page,0xcd,0x80,0xff,0xfa,0,0xfe,0x22))
code.extend(bytes.fromhex('36 7e 18 fe'))
rom[0x150:0x150+len(code)] = code
path.write_bytes(rom)
