"""Generate Game Boy and Game Boy Color edge cases for layered video.
usage: fix.py OUTDIR  -> writes <case>.gb and <case>.gbc for every case"""
from pathlib import Path
import sys

out = Path(sys.argv[1]); out.mkdir(parents=True, exist_ok=True)


class Prog:
    def __init__(self):
        self.c = bytearray.fromhex("f3 31 fe df")

    def io(self, reg, v): self.c += bytes((0x3e, v & 255, 0xe0, reg))
    def store(self, a, v): self.c += bytes((0x3e, v & 255, 0xea, a & 255, a >> 8))
    def wait_line(self, n): self.c += bytes((0xf0, 0x44, 0xfe, n, 0x20, 0xfa))
    def nops(self, n): self.c += b"\x00" * n

    def fill_map(self, base, shift):
        # ld hl,base; ld bc,0400; loop: ld a,c; add shift; and 3; ld (hl+),a; dec bc; ld a,b; or c; jr nz
        self.c += bytes((0x21, base & 255, base >> 8, 0x01, 0x00, 0x04, 0x79, 0xc6, shift, 0xe6, 0x03,
                         0x22, 0x0b, 0x78, 0xb1, 0x20, 0xf5))


def tiles(p):
    for r in range(8):
        p.store(0x8000 + 2 * r, 0xf0)                       # tile 0: left half colour 1, right half colour 0
        p.store(0x8010 + 2 * r + 1, 0xff)                   # tile 1: colour 2
        p.store(0x8020 + 2 * r, 0xff)                       # tile 2: colour 1
        p.store(0x8030 + 2 * r, 0xff); p.store(0x8031 + 2 * r, 0xff)   # tile 3: colour 3
        p.store(0x8040 + 2 * r, 0x80 >> r); p.store(0x8041 + 2 * r, 0x01 << r)  # tile 4: asymmetric diagonal


def oam(p, sprites):
    for i, (y, x, t, a) in enumerate(sprites):
        for k, v in enumerate((y, x, t, a)): p.store(0xfe00 + 4 * i + k, v)


def cgb_palettes(p):
    # BG palette 0..3 and OBJ palette 0..7: sprites get pure hues no BG colour uses
    def pal(reg, colors):
        p.io(reg, 0x80)
        for col in colors:
            p.io(reg + 1, col & 255); p.io(reg + 1, col >> 8)
    bg = [0x7fff, 0x03e0 | 0, 0x7c00 | 0x0200, 0x4210]       # white, green-ish, blue-ish, grey
    pal(0x68, bg * 8)
    obj = []
    for pi in range(8):
        obj += [0, 0x001f, 0x7c1f if pi % 2 else 0x03ff, 0x7fe0]   # red, magenta/yellow-ish, yellow
    pal(0x6a, obj)


CASES = {}


def case(name):
    def deco(f): CASES[name] = f; return f
    return deco


def sprites_row(n, y, tile, attr=0, x0=16, step=9):
    return [(y, x0 + step * i, tile, attr) for i in range(n)]


@case("limit10")
def _(p, cgb):
    oam(p, sprites_row(14, 56, 2) + sprites_row(3, 88, 3, 0, 30, 12))
    return 0xf3


@case("overlap")
def _(p, cgb):
    # bg-priority sprite under a normal one, higher index at lower x, and a sprite over tile 4
    oam(p, [(56, 44, 3, 0x80), (56, 48, 2, 0), (72, 60, 3, 0), (72, 56, 2, 0x80), (88, 80, 4, 0), (88, 84, 4, 0x20),
            (104, 80, 4, 0x40), (104, 84, 4, 0x60)])
    return 0xf3


@case("edges")
def _(p, cgb):
    oam(p, [(56, 0, 2, 0), (56, 4, 3, 0), (72, 1, 4, 0), (56, 160, 2, 0), (56, 164, 3, 0), (72, 167, 4, 0),
            (16, 80, 2, 0), (16, 96, 2, 0), (152, 80, 3, 0), (160, 96, 3, 0)])
    return 0xf3


@case("winleft")
def _(p, cgb):
    p.fill_map(0x9c00, 1)
    p.io(0x4a, 40); p.io(0x4b, 3)           # WX 3: the window starts left of the screen edge
    oam(p, [(64, 20, 2, 0), (64, 30, 3, 0x80)])
    return 0xf3


@case("winflip")
def _(p, cgb):
    p.fill_map(0x9c00, 1)
    p.io(0x4a, 30); p.io(0x4b, 60)
    oam(p, [(56, 60, 4, 0), (72, 64, 3, 0x80), (90, 92, 2, 0)])
    return 0xf3


@case("bgoff")
def _(p, cgb):
    oam(p, [(56, 40, 2, 0), (56, 52, 3, 0x80), (72, 60, 4, 0)])
    return 0xf2          # BG/window disabled (DMG), master priority off (CGB)


@case("objoff_mid")
def _(p, cgb):
    oam(p, sprites_row(10, 40, 2) + sprites_row(10, 120, 3))
    return 0xf3


@case("sprites8x16")
def _(p, cgb):
    oam(p, [(56, 40, 4, 0), (56, 52, 2, 0x80), (80, 40, 4, 0x20), (80, 52, 4, 0x40), (110, 90, 2, 0)])
    return 0xf7


def build(name, cgb):
    rom = bytearray(0x8000)
    rom[0x100:0x104] = bytes.fromhex("00 c3 50 01")
    rom[0x134:0x13d] = b"BB REVIEW"
    rom[0x143] = 0xc0 if cgb else 0
    rom[0x14d] = (-sum(rom[0x134:0x14d]) - 25) & 255
    p = Prog()
    p.io(0x40, 0); p.io(0x47, 0xe4); p.io(0x48, 0xe8); p.io(0x49, 0x1b)
    tiles(p)
    p.fill_map(0x9800, 0)
    if cgb:
        cgb_palettes(p)
    lcdc = CASES[name](p, cgb)
    p.io(0x40, lcdc)
    loop = len(p.c)
    if name == "objoff_mid":
        p.wait_line(70); p.io(0x40, lcdc & ~2)
        p.wait_line(100); p.io(0x40, lcdc)
    elif name == "winflip":
        p.wait_line(50); p.io(0x40, lcdc & ~0x20)      # window off mid frame
        p.wait_line(110); p.io(0x40, lcdc)
        p.wait_line(120); p.io(0x4b, 100); p.io(0x4a, 20)
        p.wait_line(2); p.io(0x4b, 60); p.io(0x4a, 30)
    elif name == "bgoff":
        p.wait_line(80); p.io(0x40, lcdc | 1)          # BG on for the lower half
        p.wait_line(130); p.io(0x40, lcdc)
    elif name == "overlap":
        p.wait_line(40); p.io(0x43, 3); p.wait_line(41); p.io(0x43, 0)
        for d, line in enumerate((60, 62, 64, 66, 68)):    # SCX written at different points inside a line
            p.wait_line(line); p.nops(10 + 12 * d); p.io(0x43, 5 + d)
            p.wait_line(line + 1); p.io(0x43, 0)
    elif name == "edges":
        for d, line in enumerate((30, 34, 38)):
            p.wait_line(line); p.nops(20 + 25 * d); p.io(0x47, 0x1b)
            p.wait_line(line + 2); p.io(0x47, 0xe4)
    target = 0x150 + loop
    p.c += bytes((0xc3, target & 255, target >> 8))      # jp loop
    assert len(p.c) < 0x7e00
    rom[0x150:0x150 + len(p.c)] = p.c
    (out / f"{name}.{'gbc' if cgb else 'gb'}").write_bytes(rom)


for n in CASES:
    for cgb in (False, True):
        build(n, cgb)
print(len(CASES) * 2, "fixtures")
