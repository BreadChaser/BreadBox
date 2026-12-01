"""Post-boot register probe cartridges (original, GPL-2.0-or-later): boot_rom.py OUT.(gb|gbc) [zero-checksum|mbc1].

At 0x100 the program stores the registers the boot ROM handed over, before changing any flag:
C000 A, C001 B, C002 C, C003 D, C004 E, C005 H, C006 L, C007 F, C008/C009 SP, then loops.
.gbc: a Color-only header (0x143 = C0). zero-checksum: the title is chosen so the header checksum at 0x14D is 00
(a plain Game Boy then hands over F = 80 instead of B0; Pan Docs, Power Up Sequence).
mbc1: a 1 MiB MBC1 cartridge that, after recording, switches the 0000-3FFF window to bank 20 (mode 1, upper bits 1),
where 0x14D reads 00: a reset must still take F from the cartridge's real header (bank 0)."""
from pathlib import Path
import sys

path = Path(sys.argv[1])
mbc1 = len(sys.argv) > 2 and sys.argv[2] == 'mbc1'
rom = bytearray(0x100000 if mbc1 else 0x8000)
code = bytes.fromhex(
    'ea 00 c0'          # ld (c000),a
    '78 ea 01 c0'       # ld a,b ; ld (c001),a   (ld changes no flag)
    '79 ea 02 c0'       # c
    '7a ea 03 c0'       # d
    '7b ea 04 c0'       # e
    '7c ea 05 c0'       # h
    '7d ea 06 c0'       # l
    'f5 e1'             # push af ; pop hl: L = F as handed over
    '7d ea 07 c0'       # ld a,l ; ld (c007),a
    '08 08 c0')         # ld (c008),sp
if mbc1:
    code += bytes.fromhex('3e 01 ea 00 60 ea 00 40')   # ld a,1 ; ld (6000),a: mode 1 ; ld (4000),a: upper bits 1
code += bytes.fromhex('18 fe')                         # jr $
rom[0x100:0x100 + len(code)] = code
rom[0x134:0x13f] = b'BB BOOT REG'
rom[0x143] = 0xC0 if path.suffix == '.gbc' else 0x00
if mbc1:
    rom[0x147], rom[0x148] = 0x01, 0x05   # MBC1, 1 MiB (64 banks); bank 20 is all zero


def checksum():
    return (-sum(rom[0x134:0x14D]) - 25) & 255


if len(sys.argv) > 2 and sys.argv[2] == 'zero-checksum':
    rom[0x13E] = (rom[0x13E] + checksum()) & 255   # one title byte absorbs the difference: the checksum becomes 00
    assert checksum() == 0
rom[0x14D] = checksum()
path.write_bytes(rom)
