"""Original fixtures for the existing Gambatte tile and pixel paths."""
from pathlib import Path
import sys

path = Path(sys.argv[1])
case = path.stem
rom = bytearray(0x8000)
rom[0x100:0x104] = bytes.fromhex("00 c3 50 01")
rom[0x134:0x13d] = b"BB STEREO"
rom[0x143] = 0xc0 if path.suffix == ".gbc" else 0
rom[0x14d] = (-sum(rom[0x134:0x14d]) - 25) & 255
code = bytearray.fromhex("f3 31 fe df")


def io(reg, value):
    code.extend((0x3e, value, 0xe0, reg))


def store(address, value):
    code.extend((0x3e, value, 0xea, address & 255, address >> 8))


def wait_line(line):
    code.extend((0xf0, 0x44, 0xfe, line, 0x20, 0xfa))


io(0x40, 0)
io(0x47, 0xe4)
io(0x48, 0xe8)
io(0x49, 0x1b)
for row in range(8):
    store(0x8000 + 2 * row, 0xf0)
    store(0x8011 + 2 * row, 0xff)
    store(0x8020 + 2 * row, 0xff)
    store(0x8030 + 2 * row, 0xff)
    store(0x8031 + 2 * row, 0xff)

if case == "edge":
    for row in range(18):
        store(0x9800 + row * 32 + 31, 1)
        store(0x9800 + row * 32 + 1, 1)

if case not in ("flat", "off", "raster", "edge", "palette"):
    for x in range(20):
        store(0x9c00 + x, 1)
    io(0x4a, 32)
    io(0x4b, 159 if case == "hud" else 87)
    for index, (x, attr) in enumerate(((24, 0x80), (42, 0), (64, 0x10))):
        for offset, value in enumerate((48, x + 8, 2, attr)):
            store(0xfe00 + index * 4 + offset, value)

if path.suffix == ".gbc":
    for reg, colors in ((0x68, (0x7fff, 0x001f, 0x03e0, 0x7c00)),
                        (0x6a, (0, 0x7fe0, 0x7c1f, 0x03ff))):
        io(reg, 0x80)
        for color in colors:
            io(reg + 1, color & 255)
            io(reg + 1, color >> 8)
    io(0x4f, 1)
    store(0x9800 + 4 * 32 + 5, 0x80)
    if case == "palette":
        for y in range(18):
            for x in range(20):
                store(0x9800 + 32 * y + x, (x & 7) | (0x20 if x & 1 else 0))
    io(0x4f, 0)
    if case == "palette":
        io(0x68, 0x80)
        for bank in range(8):
            for color in range(4):
                rgb = (bank * 3) | (color * 8 << 5) | ((31 - color * 8) << 10)
                io(0x69, rgb & 255)
                io(0x69, rgb >> 8)

lcdc = {"flat": 0x91, "edge": 0x91, "off": 0, "raster": 0x91, "palette": 0x91, "master": 0xf6}.get(case, 0xf7)
io(0x40, lcdc)
if case in ("raster", "palette"):
    loop = len(code)
    wait_line(20)
    io(0x43, 4)
    if case == "raster":
        io(0x47, 0xec)
    else:
        io(0x68, 0)
        io(0x69, 0x1f)
    wait_line(100)
    io(0x43, 0)
    if case == "raster":
        io(0x47, 0xe4)
    else:
        io(0x68, 0)
        io(0x69, 0)
    code.extend((0x18, (loop - len(code) - 2) & 255))
else:
    code.extend((0x18, 0xfe))

rom[0x150:0x150 + len(code)] = code
path.write_bytes(rom)
