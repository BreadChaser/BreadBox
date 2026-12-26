#!/usr/bin/env python3
"""Build an original SNES test ROM with a red backdrop and a looping tone."""
# GPL-2.0-or-later.
from pathlib import Path
import sys

ROM_BYTES = 32768
SPC_SOURCE = 0x9000
SPC_ENTRY = 0x0200


def sound_program():
    code = bytearray()

    # Sample directory 0 at $0300: start and loop at $0400.
    # One looping, filter-0 BRR block with a square wave.
    for addr, values in (
        (0x0300, (0, 4, 0, 4)),
        (0x0400, (0xC3, 0x77, 0x77, 0x77, 0x77, 0x99, 0x99, 0x99, 0x99)),
    ):
        for offset, value in enumerate(values):
            dest = addr + offset
            code.extend((0xE8, value, 0xC5, dest & 0xff, dest >> 8))  # MOV A,#imm; MOV !abs,A

    # Set stereo master/voice volume, the directory and pitch before key-on.
    for reg, value in (
        (0x6C, 0x20), (0x0C, 0x7F), (0x1C, 0x7F), (0x5D, 3), (0x5C, 0),
        (0, 0x7F), (1, 0x7F), (2, 0), (3, 4), (4, 0), (5, 0), (7, 0x7F), (0x4C, 1),
    ):
        code.extend((0x8F, reg, 0xF2, 0x8F, value, 0xF3))  # MOV $F2,#reg; MOV $F3,#value
    code.extend((0x2F, 0xFE))  # BRA to itself
    return code


def cpu_program(sound_size):
    code = bytearray((0x78, 0x18, 0xFB, 0xE2, 0x20, 0xC2, 0x10))  # SEI; CLC; XCE; SEP #$20; REP #$10

    def store(addr, value):
        code.extend((0xA9, value, 0x8D, addr & 0xff, addr >> 8))

    def wait_for_accumulator(addr):
        code.extend((0xCD, addr & 0xff, addr >> 8, 0xD0, 0xFB))  # CMP abs; BNE to CMP

    store(0x4200, 0)
    store(0x2100, 0x80)
    store(0x2121, 0)
    store(0x2122, 31)
    store(0x2122, 0)
    store(0x2100, 15)

    code.extend((0xA9, 0xAA))
    wait_for_accumulator(0x2140)
    code.extend((0xA9, 0xBB))
    wait_for_accumulator(0x2141)
    store(0x2142, SPC_ENTRY & 0xff)
    store(0x2143, SPC_ENTRY >> 8)
    store(0x2141, 1)
    store(0x2140, 0xCC)
    wait_for_accumulator(0x2140)

    code.extend((0xA2, 0, 0))  # LDX #0
    repeat = len(code)
    code.extend((0xBD, SPC_SOURCE & 0xff, SPC_SOURCE >> 8, 0x8D, 0x41, 0x21))  # LDA abs,X; STA $2141
    code.extend((0x8A, 0x8D, 0x40, 0x21))  # TXA; STA $2140
    wait_for_accumulator(0x2140)
    code.extend((0xE8, 0xE0, sound_size, 0))  # INX; CPX #sound_size
    code.extend((0xD0, (repeat - len(code) - 2) & 0xff))

    store(0x2141, 0)
    code.extend((0x8A, 0x1A, 0x8D, 0x40, 0x21, 0x80, 0xFE))  # TXA; INC A; STA $2140; BRA to itself
    return code


def rom_image(chip_type=0, ram_size=0, subchip=0):
    sound = sound_program()
    assert 0 < len(sound) < 256
    cpu = cpu_program(len(sound))
    rom = bytearray(ROM_BYTES)
    rom[:len(cpu)] = cpu
    index = SPC_SOURCE - 0x8000
    rom[index:index + len(sound)] = sound
    rom[0x7FBF] = subchip
    rom[0x7FC0:0x7FD5] = b"SNES PICTURE AND TONE"
    rom[0x7FD5:0x7FDC] = bytes((0x20, chip_type, 5, ram_size, 1, 0x33, 0))
    rom[0x7FFC:0x7FFE] = (0x8000).to_bytes(2, "little")
    checksum = (sum(rom) + 510) & 0xffff
    rom[0x7FDC:0x7FE0] = (checksum ^ 0xffff).to_bytes(2, "little") + checksum.to_bytes(2, "little")
    return rom


if __name__ == "__main__":
    variant = sys.argv[2] if len(sys.argv) > 2 else "tone"
    chip_type, ram_size, subchip = {
        "tone": (0, 0, 0),
        "unsupported-chip": (0xF3, 0, 0xFF),
        "battery": (2, 1, 0),
    }[variant]
    Path(sys.argv[1]).write_bytes(rom_image(chip_type, ram_size, subchip))
