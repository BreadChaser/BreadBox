"""Generate an original CC0 probe for an interrupt stack push through IE."""
from pathlib import Path
import sys

path = Path(sys.argv[1])
rom = bytearray(0x8000)
rom[0x100:0x104] = bytes.fromhex('00 c3 50 01')
rom[0x134:0x13c] = b'IRQ TEST'
rom[0x143] = 0xc0 if path.suffix == '.gbc' else 0
rom[0x14d] = (-sum(rom[0x134:0x14d]) - 25) & 255
rom[0:3] = bytes.fromhex('c3 80 01')  # Cancelled dispatch routes to $0000.
rom[0x50:0x52] = bytes.fromhex('18 fe')  # Normal timer dispatch leaves no marker.
# Clear IF; enable timer only; SP=0; EI; request timer. On the first
# stack write the return address high byte is $01, so timer IE is cleared.
start=bytes.fromhex('f3 af e0 0f 3e 04 e0 ff 31 00 00 fb 00 e0 0f 18 fe')
rom[0x150:0x150+len(start)]=start
finish=bytes.fromhex('21 00 c0 36 7e 23 f0 0f e6 04 77 18 fe')
rom[0x180:0x180+len(finish)]=finish
path.write_bytes(rom)
