"""Generate an original CC0 Game Boy program probing the divider-to-TIMA edge."""
from pathlib import Path
import sys

path = Path(sys.argv[1])
rom = bytearray(0x8000)
rom[0x100:0x104] = bytes.fromhex('00 c3 50 01')
rom[0x134:0x13c] = b'DIV TEST'
rom[0x143] = 0xc0 if path.suffix == '.gbc' else 0
rom[0x14d] = (-sum(rom[0x134:0x14d]) - 25) & 255
code = bytearray.fromhex('f3 31 fe df 21 00 c0')  # DI; stack; WRAM results.

def io(port, value):
    code.extend((0x3e, value, 0xe0, port))

for port, value in ((0x07,0),(0x06,0x42),(0x05,0xfe),(0x0f,0),(0x04,0),(0x07,4)):
    io(port,value)

# Repeated resets with the selected bit low. No expiry even over many periods.
code.extend(bytes.fromhex('06 80 af e0 04 05 20 fb f0 05 22'))
# Wait well into the high half of the 1024-cycle period and reset DIV. Repeat
# from FF and let the delayed TMA reload and interrupt become observable.
for _ in range(2):
    code.extend(bytes(149))
    io(0x04,0)
    code.extend(bytes.fromhex('f0 05 22'))
code.extend(bytes.fromhex('f0 0f e6 04 22 36 7e 18 fe'))
rom[0x150:0x150+len(code)] = code
path.write_bytes(rom)
