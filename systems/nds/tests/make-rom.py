#!/usr/bin/env python3
"""make-rom.py OUT.nds: a header-only Nintendo DS cartridge fixture. CC0-1.0.

The header is valid for BreadBox's library checks (checksum, code ranges, capacity) and the two code areas
are branch-to-self loops. It carries no Nintendo logo and no SDK code, so a real DS and a real core refuse it:
it is for the stand-in core's host and emulator tests only, never for a console.
"""
import struct
import sys


def crc16(data):
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def build(title=b"BBTEST", code=b"BBTE"):
    arm9_offset, arm7_offset, code_size = 0x200, 0x400, 0x100
    header = bytearray(0x200)
    header[0:len(title)] = title
    header[0x0C:0x10] = code
    header[0x10:0x12] = b"00"
    header[0x14] = 0  # 128 KiB chip
    struct.pack_into("<IIII", header, 0x20, arm9_offset, 0x02000000, 0x02000000, code_size)
    struct.pack_into("<IIII", header, 0x30, arm7_offset, 0x02380000, 0x02380000, code_size)
    struct.pack_into("<I", header, 0x80, 0x500)    # used ROM size
    struct.pack_into("<I", header, 0x84, 0x200)    # header size
    struct.pack_into("<H", header, 0x15C, 0xCF56)  # the logo checksum field, no logo bytes
    struct.pack_into("<H", header, 0x15E, crc16(header[:0x15E]))
    loop = struct.pack("<I", 0xEAFFFFFE) * (code_size // 4)  # b .
    return bytes(header) + loop + bytes(0x400 - 0x300) + loop


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    open(sys.argv[1], "wb").write(build())
