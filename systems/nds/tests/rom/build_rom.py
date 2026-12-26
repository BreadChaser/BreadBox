#!/usr/bin/env python3
"""build_rom.py OUT.nds: build the bare-metal ARM9 + ARM7 NDS M3 self-test cartridge. CC0-1.0.

Uses the open ARM GCC toolchain already installed on the build host (arm-none-eabi-gcc or
arm-linux-gnueabihf-gcc + objcopy). Produces a valid .nds cartridge image with header CRC-16
and an embedded test payload at offset 0x8000 for the Slot-1 cartridge read test.
"""
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path


def crc16(data):
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def find_toolchain():
    devkit = Path(os.environ.get("DEVKITARM", "/opt/devkitpro/devkitARM")) / "bin"
    candidates = [
        (os.environ.get("BB_NDS_ARM_CC"), os.environ.get("BB_NDS_ARM_OBJCOPY")),
        (str(devkit / "arm-none-eabi-gcc"), str(devkit / "arm-none-eabi-objcopy")),
        (shutil.which("arm-none-eabi-gcc"), shutil.which("arm-none-eabi-objcopy")),
        (shutil.which("arm-linux-gnueabihf-gcc"), shutil.which("arm-linux-gnueabihf-objcopy")),
    ]
    for cc, oc in candidates:
        if cc and oc and Path(cc).is_file() and Path(oc).is_file():
            return cc, oc
    sys.exit("build_rom.py: no ARM cross compiler (arm-none-eabi-gcc or arm-linux-gnueabihf-gcc) found")


def compile_cpu(cc, objcopy, src, arch, base_addr, tmp, name):
    ld = tmp / f"{name}.ld"
    ld.write_text(
        f"ENTRY(_start)\nSECTIONS {{\n  . = 0x{base_addr:08X};\n"
        f"  .text : {{ *(.text.entry) *(.text*) *(.rodata*) }}\n"
        f"  .data : {{ *(.data*) }}\n"
        f"  .bss  : {{ *(.bss*) *(COMMON) }}\n}}\n"
    )
    elf = tmp / f"{name}.elf"
    out = tmp / f"{name}.bin"
    subprocess.run(
        [
            cc, "-Os", "-marm", f"-march={arch}", "-mfloat-abi=soft",
            "-ffreestanding", "-nostdlib", "-fno-builtin", "-fno-pie", "-no-pie",
            "-fno-stack-protector", "-Wall", "-Wextra", "-Werror",
            "-T", str(ld), str(src), "-o", str(elf),
        ],
        check=True,
    )
    subprocess.run([objcopy, "-O", "binary", str(elf), str(out)], check=True)
    return out.read_bytes()


def build_nds(out_path):
    rom_dir = Path(__file__).resolve().parent
    cc, objcopy = find_toolchain()
    with tempfile.TemporaryDirectory(prefix="bb-nds-rom-") as td:
        tmp = Path(td)
        arm9 = compile_cpu(cc, objcopy, rom_dir / "arm9.c", "armv5te", 0x02000000, tmp, "arm9")
        arm7 = compile_cpu(cc, objcopy, rom_dir / "arm7.c", "armv4t", 0x02380000, tmp, "arm7")

    arm9_off = 0x400
    arm7_off = (arm9_off + len(arm9) + 0x1FF) & ~0x1FF
    payload_off = max(0x8000, (arm7_off + len(arm7) + 0x1FF) & ~0x1FF)
    total_size = payload_off + 0x200

    rom = bytearray(total_size)
    rom[0:10] = b"NDS M3 TST"
    rom[0x0C:0x10] = b"BM3T"
    rom[0x10:0x12] = b"00"
    rom[0x14] = 0  # 128 KiB chip
    struct.pack_into("<IIII", rom, 0x20, arm9_off, 0x02000000, 0x02000000, len(arm9))
    struct.pack_into("<IIII", rom, 0x30, arm7_off, 0x02380000, 0x02380000, len(arm7))
    struct.pack_into("<I", rom, 0x80, total_size)
    struct.pack_into("<I", rom, 0x84, 0x200)
    struct.pack_into("<H", rom, 0x15C, 0xCF56)
    struct.pack_into("<H", rom, 0x15E, crc16(rom[:0x15E]))

    rom[arm9_off:arm9_off + len(arm9)] = arm9
    rom[arm7_off:arm7_off + len(arm7)] = arm7
    # Embedded test words at 0x8000 read via Slot-1 command 0xB7.
    struct.pack_into("<II", rom, 0x8000, 0x4E445333, 0xCAFEBABE)
    Path(out_path).write_bytes(rom)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("usage: build_rom.py OUT.nds")
    build_nds(sys.argv[1])
