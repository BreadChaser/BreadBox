#!/usr/bin/env python3
"""Generate original CC0 SNES scenes and enhancement-chip test ROMs."""
# GPL-2.0-or-later.
from pathlib import Path
import sys

from test_rom import rom_image
from chip_scenes import generate_batch1_chips


def words(values):
    return b"".join(value.to_bytes(2, "little") for value in values)


def characters(bpp):
    result = []
    for tile in range(32):
        planes = [[] for _ in range(bpp // 2)]
        for y in range(8):
            row = [0 if (x + y + tile) % 5 == 0 else 1 + (x // 2 + y + tile) % ((1 << bpp) - 1)
                   for x in range(8)]
            for pair in range(bpp // 2):
                planes[pair].append(sum(((value >> (pair * 2)) & 1) << (7 - x) |
                                        ((value >> (pair * 2 + 1)) & 1) << (15 - x)
                                        for x, value in enumerate(row)))
        for plane in planes:
            result.extend(plane)
    return words(result)


def tilemap(seed):
    return words(((x + y + seed) & 15) | (((x // 4 + y) & 7) << 10) |
                 (((x + y // 2) & 1) << 13) | ((x & 1) << 14) | ((y & 1) << 15)
                 for y in range(32) for x in range(32))


def mode1_rom(dense_hdma=False, color_math=False):
    data = bytearray(32768)
    code = bytearray((0x78, 0x18, 0xFB, 0xE2, 0x20, 0xC2, 0x10))
    payload = 0x1000

    def store(reg, value):
        code.extend((0xA9, value, 0x8D, reg & 255, reg >> 8))

    def store16(reg, value):
        store(reg, value & 255)
        store(reg + 1, value >> 8)

    def stage(blob):
        nonlocal payload
        address = 0x8000 + payload
        data[payload:payload + len(blob)] = blob
        payload += len(blob)
        return address

    def dma(address, mode, register, blob):
        store16(0x2116, address)
        store(0x4300, mode)
        store(0x4301, register)
        store16(0x4302, stage(blob))
        store(0x4304, 0)
        store16(0x4305, len(blob))
        store(0x420B, 1)

    for reg, val in (
        (0x4200, 0), (0x420C, 0), (0x2100, 0x80), (0x2115, 0x80),
        (0x2105, 0x29), (0x2107, 0x01), (0x2108, 0x0A), (0x2109, 0x10),
        (0x210A, 0x14), (0x210B, 0x32), (0x210C, 0x65), (0x2101, 2), (0x212C, 0x17),
    ):
        store(reg, val)
    if color_math:
        for reg, val in ((0x212D, 0x06), (0x212E, 0), (0x212F, 0), (0x2130, 0x02),
                         (0x2131, 0x77), (0x2132, 0xEF), (0x2133, 0)):
            store(reg, val)
    else:
        for reg in (0x212D, 0x212E, 0x212F, 0x2130, 0x2131, 0x2133):
            store(reg, 0)
    store(0x210F, 5)
    store(0x210F, 0)
    store(0x2110, 9)
    store(0x2110, 0)
    for address, seed in ((0, 0), (0x400, 2), (0x800, 4), (0xC00, 6), (0x1000, 8), (0x1400, 10)):
        dma(address, 1, 0x18, tilemap(seed))
    for address, bpp in ((0x2000, 4), (0x3000, 4), (0x4000, 4), (0x5000, 2), (0x6000, 2)):
        dma(address, 1, 0x18, characters(bpp))
    store(0x2121, 0)
    colors = words(((i * 13) & 31) | ((i * 7 + 5) & 31) << 5 | ((i * 31 + 3) & 31) << 10
                   for i in range(256))
    dma(0, 0, 0x22, colors)
    store16(0x2102, 0)
    objects = bytes((45, 32, 3, 0x30, 50, 36, 8, 0x50, 135, 87, 9, 0xB0)) + bytes((0, 248, 0, 0)) * 125
    dma(0, 0, 0x04, objects + bytes((0x22,)) + bytes(31))
    if dense_hdma:
        for channel in (0, 1, 3, 4, 5, 6, 7):
            base = 0x4300 + channel * 16
            register = 0x0D + channel - (channel > 2)
            scroll = b"".join(bytes((0xF0,)) + words((line * (channel + 1)) & 511
                                                     for line in range(start, start + 112))
                              for start in (0, 112)) + bytes(1)
            store(base, 2)
            store(base + 1, register)
            store16(base + 2, stage(scroll))
            store(base + 4, 0)
        store(0x4320, 3)
        store(0x4321, 0x21)
        store16(0x4322, stage(bytes((112, 1, 1, 31, 0, 112, 1, 1, 0, 0x7C, 0))))
        store(0x4324, 0)
        store(0x420C, 255)
        store(0x2100, 15)
        code.extend((0x80, 0xFE))
    else:
        store(0x420C, 0)
        store(0x2100, 15)
        store(0x00, 0)
        store(0x01, 0)
        loop = len(code)
        w1 = len(code)
        code.extend((0xAD, 0x12, 0x42, 0x10, (w1 - (len(code) + 5)) & 0xFF))
        code.extend((0xE6, 0x00, 0xD0, 0x02, 0xE6, 0x01))
        code.extend((0xA5, 0x00, 0x8D, 0x0D, 0x21, 0xA5, 0x01, 0x8D, 0x0D, 0x21))
        w2 = len(code)
        code.extend((0xAD, 0x12, 0x42, 0x30, (w2 - (len(code) + 5)) & 0xFF))
        code.extend((0x80, (loop - (len(code) + 2)) & 0xFF))

    assert len(code) < 0x1000 and payload < 0x7FC0
    data[:len(code)] = code
    title = "SNES COLORMATH HDMA  " if color_math else "SNES MODE1 SCROLLING "
    data[0x7FC0:0x7FD5] = title.encode()[:21].ljust(21, b" ")
    data[0x7FD5:0x7FDC] = bytes((0x20, 0, 5, 0, 1, 0x33, 0))
    data[0x7FFC:0x7FFE] = words([0x8000])
    total = (sum(data) + 510) & 0xFFFF
    data[0x7FDC:0x7FE0] = words([total ^ 0xFFFF, total])
    return data


def mode7_rom():
    image = bytearray(32768)
    code = bytearray((0x78, 0x18, 0xFB, 0xE2, 0x20, 0xC2, 0x10))
    payload = 0x1000

    def store(addr, value):
        code.extend((0xA9, value, 0x8D, addr & 255, addr >> 8))

    def store_pair(addr, value):
        store(addr, value & 255)
        store(addr + 1, value >> 8)

    def store_latched(addr, value):
        store(addr, value & 255)
        store(addr, value >> 8)

    def dma(word_address, mode, register, data):
        nonlocal payload
        store_pair(0x2116, word_address)
        store(0x4300, mode)
        store(0x4301, register)
        store_pair(0x4302, 0x8000 + payload)
        store(0x4304, 0)
        store_pair(0x4305, len(data))
        image[payload:payload + len(data)] = data
        payload += len(data)
        store(0x420B, 1)

    for addr, value in ((0x4200, 0), (0x420C, 0), (0x2100, 0x80), (0x2105, 7), (0x211A, 0), (0x212C, 1)):
        store(addr, value)
    for addr in (0x212D, 0x212E, 0x212F, 0x2130, 0x2131, 0x2133):
        store(addr, 0)
    for addr, value in zip(range(0x211B, 0x2121), (256, 64, -64, 256, 128, 112)):
        store_latched(addr, value & 65535)
    store_latched(0x210D, 48)
    store_latched(0x210E, 24)
    store(0x2115, 0)
    dma(0, 0, 0x18, bytes((x // 4 + 3 * y) & 15 for y in range(128) for x in range(128)))
    store(0x2115, 0x80)
    dma(0, 0, 0x19, bytes(1 + (tile * 7 + x * 5 + y * 3) % 63
                          for tile in range(16) for y in range(8) for x in range(8)))
    store(0x2121, 0)
    dma(0, 0, 0x22, words((i * 3 & 31) << 10 | (i * 5 & 31) << 5 | (i * 7 & 31)
                          for i in range(64)))
    store(0x2100, 15)
    code.extend((0x80, 0xFE))
    assert len(code) < 0x1000 and payload < 0x7FC0
    image[:len(code)] = code
    image[0x7FC0:0x7FD5] = b"SNES MODE 7 WORKLOAD "
    image[0x7FD5:0x7FDC] = bytes((0x20, 0, 5, 0, 1, 0x33, 0))
    image[0x7FFC:0x7FFE] = words([0x8000])
    checksum = (sum(image) + 510) & 0xFFFF
    image[0x7FDC:0x7FE0] = words([checksum ^ 0xFFFF, checksum])
    return image


def chip_rom(title, chipset, ram_size=0, subchip=0, mode="simple"):
    data = bytearray(65536)
    code = bytearray((0x78, 0x18, 0xFB, 0xE2, 0x20, 0xC2, 0x10))
    payload = 0x2000

    def store(reg, val):
        code.extend((0xA9, val, 0x8D, reg & 255, reg >> 8))

    def store16(reg, val):
        store(reg, val & 255)
        store(reg + 1, val >> 8)

    def stage(blob):
        nonlocal payload
        addr = 0x8000 + payload
        data[payload:payload + len(blob)] = blob
        payload += len(blob)
        return addr

    def dma(vram_addr, dmode, reg, blob):
        store16(0x2116, vram_addr)
        store(0x4300, dmode)
        store(0x4301, reg)
        store16(0x4302, stage(blob))
        store(0x4304, 0)
        store16(0x4305, len(blob))
        store(0x420B, 1)

    for reg, val in ((0x4200, 0), (0x420C, 0), (0x2100, 0x80), (0x2115, 0x80),
                     (0x2105, 0x01), (0x2107, 0x00), (0x2108, 0x04), (0x210B, 0x21),
                     (0x212C, 0x03), (0x212D, 0x00)):
        store(reg, val)
    dma(0x0000, 1, 0x18, tilemap(1))
    dma(0x0400, 1, 0x18, tilemap(5))
    dma(0x1000, 1, 0x18, characters(4))
    dma(0x2000, 1, 0x18, characters(4))
    store(0x2121, 0)
    colors = words(((i * 19) & 31) | ((i * 7 + 5) & 31) << 5 | ((i * 13 + 3) & 31) << 10 for i in range(64))
    dma(0, 0, 0x22, colors)
    store(0x2100, 15)
    if mode == "sa1":
        for reg, val in ((0x2203, 0x00), (0x2204, 0x84), (0x2200, 0x00)):
            store(reg, val)
        data[0x0400:0x0407] = bytes((0x78, 0x18, 0xFB, 0xEA, 0xEA, 0x80, 0xFC))
    elif mode == "sfx":
        for reg, val in ((0x3034, 0x00), (0x3038, 0x00), (0x3039, 0x01), (0x303A, 0x18), (0x301E, 0x00), (0x301F, 0x84)):
            store(reg, val)
        data[0x0400:0x0404] = bytes((0x01, 0x05, 0xFD, 0x01))
    code.extend((0xEA, 0x80, 0xFD))
    assert len(code) < 0x400 and payload < 0x7FC0, f"chip overflow {len(code)} {payload:#x}"
    data[:len(code)] = code
    data[0x7FBF] = subchip
    data[0x7FC0:0x7FD5] = title.encode()[:21].ljust(21, b" ")
    data[0x7FD5:0x7FDC] = bytes((0x20, chipset, 6, ram_size, 1, 0x33, 0))
    data[0x7FFC:0x7FFE] = words([0x8000])
    total = (sum(data) + 510) & 0xFFFF
    data[0x7FDC:0x7FE0] = words([total ^ 0xFFFF, total])
    return data


def ppu_feature_rom(title, bg_mode, tm, ts=0, mosaic=0, screen_mode=0,
                    cgwsel=0, cgadsub=0, coldata=0, windows=False,
                    opt_table=False, sprites_34=False, mode7_extbg=False,
                    brightness=15, m7sel=0, sprites_hv=False, hdma_addsub=False,
                    oam_rot=False, hdma_m7=False, hdma_win=False, hdma_cgram=False):
    data = bytearray(32768)
    code = bytearray((0x78, 0x18, 0xFB, 0xE2, 0x20, 0xC2, 0x10))
    payload = 0x1000

    def store(reg, value):
        code.extend((0xA9, value, 0x8D, reg & 255, reg >> 8))

    def store16(reg, value):
        store(reg, value & 255)
        store(reg + 1, value >> 8)

    def store_latched(reg, value):
        store(reg, value & 255)
        store(reg, value >> 8)

    def stage(blob):
        nonlocal payload
        address = 0x8000 + payload
        data[payload:payload + len(blob)] = blob
        payload += len(blob)
        return address

    def dma(address, mode, register, blob):
        store16(0x2116, address)
        store(0x4300, mode)
        store(0x4301, register)
        store16(0x4302, stage(blob))
        store(0x4304, 0)
        store16(0x4305, len(blob))
        store(0x420B, 1)

    for reg, val in ((0x4200, 0), (0x420C, 0), (0x2100, 0x80), (0x2115, 0x80)):
        store(reg, val)
    store(0x2105, bg_mode)
    store(0x2106, mosaic)
    store(0x2107, 0x00)
    store(0x2108, 0x04)
    store(0x2109, 0x08)
    store(0x210A, 0x0C)
    store(0x210B, 0x21)
    store(0x210C, 0x43)
    store(0x2101, 0x03)  # OBJ chr at $6000
    store(0x212C, tm)
    store(0x212D, ts)
    store(0x2130, cgwsel)
    store(0x2131, cgadsub)
    if coldata:
        store(0x2132, coldata)
    store(0x2133, screen_mode | (0x40 if mode7_extbg else 0))

    if windows:
        store(0x2123, 0x32)  # W1/W2 enable BG1/BG2
        store(0x2124, 0x23)  # BG3/BG4
        store(0x2125, 0x22)  # OBJ/Color window
        store(0x2126, 24)    # W1 left
        store(0x2127, 220)   # W1 right
        store(0x2128, 60)    # W2 left
        store(0x2129, 190)   # W2 right
        store(0x212A, 0x05)  # Window mask logic
        store(0x212B, 0x01)
        store(0x212E, tm)
        store(0x212F, ts)
    else:
        for reg in (0x2123, 0x2124, 0x2125, 0x212E, 0x212F):
            store(reg, 0)

    if mode7_extbg or m7sel or hdma_m7:
        store(0x211A, m7sel)
        for addr, val in zip(range(0x211B, 0x2121), (256, 48, -48, 256, 128, 112)):
            store_latched(addr, val & 0xFFFF)
        store_latched(0x210D, 32)
        store_latched(0x210E, 16)
        store(0x2115, 0)
        dma(0, 0, 0x18, bytes((x // 4 + 3 * y) & 15 for y in range(128) for x in range(128)))
        store(0x2115, 0x80)
        dma(0, 0, 0x19, bytes(1 + ((tile * 7 + x * 5 + y * 3) & 0xFF)
                              for tile in range(16) for y in range(8) for x in range(8)))
    else:
        for address, seed in ((0, 0), (0x400, 3), (0x800, 7), (0xC00, 11)):
            if opt_table and address == 0x800:
                # Offset-per-tile table on BG3: alternating H/V offsets with layer enable bits
                opt = words((((x * 3 + y) & 0x3FF) | 0x2000 | (0x8000 if (y & 1) else 0))
                            for y in range(32) for x in range(32))
                dma(address, 1, 0x18, opt)
            else:
                dma(address, 1, 0x18, tilemap(seed))
        m = bg_mode & 7
        bpp0 = 8 if m in (3, 4) else (2 if m == 0 else 4)
        bpp1 = 2 if m in (0, 4, 5) else 4
        dma(0x1000, 1, 0x18, characters(bpp0))
        dma(0x2000, 1, 0x18, characters(bpp1))
        dma(0x3000, 1, 0x18, characters(2))
        dma(0x4000, 1, 0x18, characters(2))
        dma(0x6000, 1, 0x18, characters(4))

    store(0x2121, 0)
    colors = words(((i * 17) & 31) | ((i * 11 + 3) & 31) << 5 | ((i * 23 + 7) & 31) << 10
                   for i in range(256))
    dma(0, 0, 0x22, colors)

    store16(0x2102, 0)
    if sprites_34:
        # 40 sprites on scanline y=64 (triggers >32 range & >34 tile-per-line limits) + varied priorities
        objs = bytearray()
        for i in range(40):
            x = (i * 6) & 0xFF
            y = 64 + (i // 36) * 16
            tile = (i & 15) + 1
            attr = ((i & 3) << 4) | ((i & 7) << 1)
            objs.extend((x, y, tile, attr))
        objs.extend(bytes((0, 248, 0, 0)) * (128 - 40))
        # High OAM table: mix 8x8 and 16x16 sizes
        hi = bytes((0xAA,)) * 10 + bytes(22)
        dma(0, 0, 0x04, bytes(objs) + hi)
    elif sprites_hv:
        # Mix 8x8 and 16x16 sprites with all 4 H/V flip combinations (attr bits 6-7)
        objs = bytearray()
        for i in range(24):
            x = 16 + (i % 8) * 28
            y = 32 + (i // 8) * 48
            tile = (i & 15) + 1
            attr = ((i & 3) << 6) | ((i & 3) << 4) | ((i & 7) << 1)
            objs.extend((x, y, tile, attr))
        objs.extend(bytes((0, 248, 0, 0)) * (128 - 24))
        # Alternating 8x8 (bit=0) and 16x16 (bit=1): 0x22 = sprites 0,2 small; 1,3 large
        hi = bytes((0x22,)) * 6 + bytes(26)
        dma(0, 0, 0x04, bytes(objs) + hi)
    else:
        objs = bytes((32, 40, 2, 0x30, 80, 60, 5, 0x20, 140, 90, 7, 0x10)) + bytes((0, 248, 0, 0)) * 125
        dma(0, 0, 0x04, objs + bytes((0x02,)) + bytes(31))

    if oam_rot:
        store(0x2102, 0x10)
        store(0x2103, 0x80)  # OAM priority rotation enabled (bit 7)

    hdma_en = 0
    if hdma_addsub:
        # HDMA ch1 -> $2131 (CGADSUB): top 112 lines full add (0x37), bottom 112 lines full subtract (0xB7)
        hdma_tbl = bytes((112, 0x37, 112, 0xB7, 0x00))
        store(0x4310, 0x00)
        store(0x4311, 0x31)
        store16(0x4312, stage(hdma_tbl))
        store(0x4314, 0)
        hdma_en |= 0x02
    if hdma_m7:
        # HDMA ch2 -> $211B (M7A) continuous 2-write-same-reg (mode 2) per scanline
        tbl = bytearray()
        for blk in range(0, 224, 112):
            tbl.append(0x80 | 112)
            for y in range(blk, blk + 112):
                v = (128 + y * 2) & 0xFFFF
                tbl.extend((v & 0xFF, v >> 8))
        tbl.append(0)
        store(0x4320, 0x02)
        store(0x4321, 0x1B)
        store16(0x4322, stage(bytes(tbl)))
        store(0x4324, 0)
        hdma_en |= 0x04
    if hdma_win:
        # HDMA ch3 -> $2126/$2127 (WH0/WH1) per-line spotlight window
        tbl = bytearray()
        for blk in range(0, 224, 112):
            tbl.append(0x80 | 112)
            for y in range(blk, blk + 112):
                d = abs(y - 112) // 2
                tbl.extend((16 + d, 240 - d))
        tbl.append(0)
        store(0x4330, 0x01)
        store(0x4331, 0x26)
        store16(0x4332, stage(bytes(tbl)))
        store(0x4334, 0)
        hdma_en |= 0x08
    if hdma_cgram:
        # HDMA ch4 -> $2121/$2122 (CGADD=0, CGDATA lo/hi) per-line backdrop sky gradient (mode 3: 2x reg0, 2x reg1)
        tbl = bytearray()
        for blk in range(0, 224, 112):
            tbl.append(0x80 | 112)
            for y in range(blk, blk + 112):
                c = ((y >> 3) & 31) | (((31 - (y >> 3)) & 31) << 10)
                tbl.extend((0, 0, c & 0xFF, c >> 8))
        tbl.append(0)
        store(0x4340, 0x03)
        store(0x4341, 0x21)
        store16(0x4342, stage(bytes(tbl)))
        store(0x4344, 0)
        hdma_en |= 0x10
    if hdma_en:
        store(0x420C, hdma_en)

    store(0x2100, brightness & 0x0F)
    code.extend((0x80, 0xFE))
    assert len(code) < 0x1000 and payload < 0x7FC0, f"overflow {len(code)} {payload:#x}"
    data[:len(code)] = code
    data[0x7FC0:0x7FD5] = title.encode()[:21].ljust(21, b" ")
    data[0x7FD5:0x7FDC] = bytes((0x20, 0, 5, 0, 1, 0x33, 0))
    data[0x7FFC:0x7FFE] = words([0x8000])
    total = (sum(data) + 510) & 0xFFFF
    data[0x7FDC:0x7FE0] = words([total ^ 0xFFFF, total])
    return data


def skip_obs_rom():
    """CC0 scene that triggers sprite range-over + time-over and latches H/V + $213E + $4210/$4212 into WRAM."""
    data = bytearray(32768)
    code = bytearray((0x78, 0x18, 0xFB, 0xE2, 0x20, 0xC2, 0x10))

    def store(reg, val):
        code.extend((0xA9, val, 0x8D, reg & 255, reg >> 8))

    # Forced blank, Mode 1, OBJ enabled
    for reg, val in ((0x4200, 0), (0x420C, 0), (0x2100, 0x80), (0x2105, 1), (0x2101, 0), (0x212C, 0x10), (0x212D, 0)):
        store(reg, val)

    # Load 36 8x8 sprites all at y=40 (triggers both range-over >=32 and time-over >34)
    # Place remaining 92 sprites off-screen at y=240.
    oam = bytearray(512)
    for s in range(128):
        if s < 36:
            oam[s * 4 + 0] = (s * 7) & 0xFF
            oam[s * 4 + 1] = 40
            oam[s * 4 + 2] = s & 0x0F
            oam[s * 4 + 3] = 0x20
        else:
            oam[s * 4 + 0] = 0
            oam[s * 4 + 1] = 240
    oam_hi = bytearray([0xAA] * 9 + [0x00] * 23)  # 16x16 for first 36 sprites -> triggers both range-over (32) and time-over (34 tiles)
    oam_addr = 0x8000 + 0x1000
    data[0x1000:0x1200] = oam
    data[0x1200:0x1220] = oam_hi

    # DMA OAM + OAMHI ($2102/$2103 = 0, DMA ch0 -> $2104, 544 bytes)
    store(0x2102, 0)
    store(0x2103, 0)
    store(0x4300, 0x00)
    store(0x4301, 0x04)
    store(0x4302, oam_addr & 0xFF)
    store(0x4303, oam_addr >> 8)
    store(0x4304, 0)
    store(0x4305, 544 & 0xFF)
    store(0x4306, 544 >> 8)
    store(0x420B, 1)

    # Zero WRAM $0000..$0007
    for z in range(8):
        code.extend((0x64, z))  # STZ dp

    # Enable screen (full brightness)
    store(0x2100, 15)

    # Main loop: wait for VBlank end, wait for VBlank start, latch H/V, read $213C/$213D/$213E/$4210/$4212 into WRAM
    loop = len(code)
    # Wait while in VBlank ($4212 bit 7 == 1)
    w1 = len(code)
    code.extend((0xAD, 0x12, 0x42, 0x30, (w1 - (len(code) + 5)) & 0xFF))  # LDA $4212; BMI w1
    # Wait until VBlank starts ($4212 bit 7 == 0)
    w2 = len(code)
    code.extend((0xAD, 0x12, 0x42, 0x10, (w2 - (len(code) + 5)) & 0xFF))  # LDA $4212; BPL w2
    # Latch H/V counter ($2137)
    code.extend((0xAD, 0x37, 0x21))
    # Accumulate $213C (lo/hi), $213D (lo/hi), $213E (STAT77 overflow flags), $4210 (RDNMI), $4212 (HVBJOY) into WRAM $00..$06
    for idx, reg in enumerate((0x213C, 0x213C, 0x213D, 0x213D, 0x213E, 0x4210, 0x4212)):
        code.extend((0xAD, reg & 0xFF, reg >> 8, 0x45, idx, 0x85, idx))  # LDA reg; EOR dp; STA dp
    # Branch back to loop
    code.extend((0x80, (loop - (len(code) + 2)) & 0xFF))

    assert len(code) < 0x1000
    data[:len(code)] = code
    data[0x7FC0:0x7FD5] = b"SNES SKIP OBS TEST   "
    data[0x7FD5:0x7FDC] = bytes((0x20, 0, 5, 0, 1, 0x33, 0))
    data[0x7FFC:0x7FFE] = words([0x8000])
    total = (sum(data) + 510) & 0xFFFF
    data[0x7FDC:0x7FE0] = words([total ^ 0xFFFF, total])
    return data


def busy_sound_program():
    """SPC700 program driving 2 active DSP voices + echo (<240 bytes for 8-bit IPL counter)."""
    code = bytearray()
    for addr, values in (
        (0x0300, (0, 4, 0, 4)),
        (0x0400, (0xC3, 0x77, 0x77, 0x77, 0x77, 0x99, 0x99, 0x99, 0x99)),
    ):
        for offset, value in enumerate(values):
            dest = addr + offset
            code.extend((0xE8, value, 0xC5, dest & 0xFF, dest >> 8))
    regs = [
        (0x6D, 0x20), (0x7D, 0x02), (0x0D, 0x30), (0x2C, 0x20), (0x3C, 0x20),
        (0x0C, 0x7F), (0x1C, 0x7F), (0x5D, 3), (0x5C, 0), (0x4D, 0x03), (0x6C, 0x00),
    ]
    for v, pitch_hi in enumerate((0x04, 0x06)):
        b = v << 4
        regs.extend(((b + 0, 0x60), (b + 1, 0x60), (b + 2, 0), (b + 3, pitch_hi),
                     (b + 4, 0), (b + 5, 0), (b + 7, 0x7F)))
    regs.append((0x4C, 0x03))  # KON voices 0..1 + echo
    for reg, val in regs:
        code.extend((0x8F, reg, 0xF2, 0x8F, val, 0xF3))
    code.extend((0x2F, 0xFE))
    return code


def busy_rom(title, color_math=False, stream_tiles=16, stream_pal=16):
    """Real-game-like 64 KiB Mode 1 scene: 128 distinct 4bpp tiles (misses 512-slot tile cache),
    per-frame VRAM tile DMA, CGRAM palette DMA, OAM movement, scrolling, and 4 active DSP voices."""
    data = bytearray(65536)
    code = bytearray((0x78, 0x18, 0xFB, 0xE2, 0x20, 0xC2, 0x10))
    payload = 0x1000

    def store(reg, val):
        code.extend((0xA9, val, 0x8D, reg & 255, reg >> 8))

    def store16(reg, val):
        store(reg, val & 255)
        store(reg + 1, val >> 8)

    def stage(blob):
        nonlocal payload
        addr = 0x8000 + payload
        data[payload:payload + len(blob)] = blob
        payload += len(blob)
        return addr

    def dma(vram_addr, dmode, reg, blob):
        store16(0x2116, vram_addr)
        store(0x4300, dmode)
        store(0x4301, reg)
        store16(0x4302, stage(blob))
        store(0x4304, 0)
        store16(0x4305, len(blob))
        store(0x420B, 1)

    def wait_acc(addr):
        code.extend((0xCD, addr & 0xFF, addr >> 8, 0xD0, 0xFB))

    # 128 distinct 4bpp tiles (4096 bytes) + 2 distinct tilemaps referencing all 128 tiles
    tiles4 = bytearray()
    for t in range(128):
        p0, p1 = bytearray(), bytearray()
        for y in range(8):
            r0 = ((t * 7 + y * 13) ^ 0x5A) & 0xFF
            r1 = ((t * 11 + y * 5) ^ 0xA5) & 0xFF
            r2 = ((t * 3 + y * 17) ^ 0x3C) & 0xFF
            r3 = ((t * 19 + y * 9) ^ 0xC3) & 0xFF
            p0.extend((r0, r1))
            p1.extend((r2, r3))
        tiles4.extend(p0)
        tiles4.extend(p1)
    tmap0 = words((((x + y * 31) & 127) | (((x + y) & 7) << 10) | (((x ^ y) & 1) << 13))
                  for y in range(32) for x in range(32))
    tmap1 = words(((((x * 3 + y * 17) ^ 0x3F) & 127) | (((x + y + 2) & 7) << 10) | ((y & 1) << 13))
                  for y in range(32) for x in range(32))
    tmap2 = tilemap(9)
    colors = words(((i * 17 + 3) & 31) | ((i * 11 + 5) & 31) << 5 | ((i * 23 + 7) & 31) << 10 for i in range(256))

    # Stage 4-voice SPC700 driver in bank 0
    spc = busy_sound_program()
    assert len(spc) < 256
    spc_addr = stage(spc)
    tiles4_addr = stage(tiles4)
    colors_addr = stage(colors)

    for reg, val in ((0x4200, 0), (0x420C, 0), (0x2100, 0x80), (0x2115, 0x80),
                     (0x2105, 0x09), (0x2107, 0x00), (0x2108, 0x04), (0x2109, 0x08),
                     (0x210B, 0x21), (0x210C, 0x03), (0x2101, 0x01)):
        store(reg, val)
    store(0x212C, 0x17)
    store(0x212D, 0x06 if color_math else 0x00)
    store(0x2130, 0x02 if color_math else 0x00)
    store(0x2131, 0x77 if color_math else 0x00)
    if color_math:
        store(0x2132, 0xEE)

    dma(0x0000, 1, 0x18, tmap0)
    dma(0x0400, 1, 0x18, tmap1)
    dma(0x0800, 1, 0x18, tmap2)
    # BG0 chr at $1000, BG1 chr at $2000 (different data: shifted by 1024 bytes!), BG2 at $3000
    store16(0x2116, 0x1000); store(0x4300, 1); store(0x4301, 0x18); store16(0x4302, tiles4_addr); store(0x4304, 0); store16(0x4305, 4096); store(0x420B, 1)
    store16(0x2116, 0x2000); store(0x4300, 1); store(0x4301, 0x18); store16(0x4302, tiles4_addr + 512); store(0x4304, 0); store16(0x4305, 3584); store(0x420B, 1)
    dma(0x3000, 1, 0x18, characters(2))
    store(0x2121, 0); store(0x4300, 0); store(0x4301, 0x22); store16(0x4302, colors_addr); store(0x4304, 0); store16(0x4305, 512); store(0x420B, 1)

    # Upload 4-voice SPC700 driver via IPL
    code.extend((0xA9, 0xAA)); wait_acc(0x2140)
    code.extend((0xA9, 0xBB)); wait_acc(0x2141)
    store(0x2142, 0x00); store(0x2143, 0x02); store(0x2141, 1); store(0x2140, 0xCC); wait_acc(0x2140)
    code.extend((0xA2, 0, 0))
    rep = len(code)
    code.extend((0xBD, spc_addr & 0xFF, spc_addr >> 8, 0x8D, 0x41, 0x21))
    code.extend((0x8A, 0x8D, 0x40, 0x21)); wait_acc(0x2140)
    code.extend((0xE8, 0xE0, len(spc), 0))
    code.extend((0xD0, (rep - len(code) - 2) & 0xFF))
    store(0x2141, 0)
    code.extend((0x8A, 0x1A, 0x8D, 0x40, 0x21))

    # Initialize 24 active sprites in WRAM $0200..$041F + frame counter at $00
    code.extend((0x64, 0x00))  # STZ $00 (frame counter)
    store(0x2100, 15)

    # Per-frame loop: wait VBlank, DMA 512 B tiles + 32 B palette + OAM update + scroll
    loop = len(code)
    w1 = len(code)
    code.extend((0xAD, 0x12, 0x42, 0x30, (w1 - (len(code) + 5)) & 0xFF))  # wait VBlank end
    w2 = len(code)
    code.extend((0xAD, 0x12, 0x42, 0x10, (w2 - (len(code) + 5)) & 0xFF))  # wait VBlank start
    code.extend((0xE6, 0x00))  # INC $00 (frame)
    # Scroll BG0/BG1/BG2 every frame
    for reg in (0x210D, 0x210F, 0x2111):
        code.extend((0xA5, 0x00, 0x8D, reg & 0xFF, reg >> 8, 0x9C, reg & 0xFF, reg >> 8))
    # Update stream_tiles 4bpp tiles in VRAM $1000 every frame from shifting ROM offset
    if stream_tiles > 0:
        nbytes = stream_tiles * 32
        store16(0x2116, 0x1000)
        store(0x4300, 1); store(0x4301, 0x18)
        code.extend((0xA5, 0x00, 0x8D, 0x02, 0x43))  # DMA src low = frame
        store(0x4303, (tiles4_addr >> 8) & 0xFF); store(0x4304, 0); store16(0x4305, nbytes); store(0x420B, 1)
    # Update stream_pal palette entries in CGRAM every frame
    if stream_pal > 0:
        pbytes = stream_pal * 2
        store(0x2121, 1); store(0x4300, 0); store(0x4301, 0x22)
        code.extend((0xA5, 0x00, 0x8D, 0x02, 0x43))
        store(0x4303, (colors_addr >> 8) & 0xFF); store(0x4304, 0); store16(0x4305, pbytes); store(0x420B, 1)
    # Move 16 sprites in OAM every frame
    store16(0x2102, 0)
    code.extend((0xA2, 0, 0))
    ol = len(code)
    code.extend((0x8A, 0x0A, 0x0A, 0x0A, 0x18, 0x65, 0x00, 0x8D, 0x04, 0x21))  # X = (i*8 + frame)
    code.extend((0x8A, 0x0A, 0x0A, 0x18, 0x69, 24, 0x8D, 0x04, 0x21))          # Y = 24 + i*4
    code.extend((0x8A, 0x18, 0x65, 0x00, 0x8D, 0x04, 0x21))                    # tile = (i + frame)
    code.extend((0xA9, 0x30, 0x8D, 0x04, 0x21))                                # attr
    code.extend((0xE8, 0xE0, 16, 0, 0xD0, (ol - len(code) - 2) & 0xFF))
    code.extend((0x4C, (0x8000 + loop) & 0xFF, (0x8000 + loop) >> 8))

    assert len(code) < 0x1000 and payload < 0x7FC0, f"busy overflow {len(code)} {payload:#x}"
    data[:len(code)] = code
    data[0x7FC0:0x7FD5] = title.encode()[:21].ljust(21, b" ")
    data[0x7FD5:0x7FDC] = bytes((0x20, 0, 6, 0, 1, 0x33, 0))
    data[0x7FFC:0x7FFE] = words([0x8000])
    total = (sum(data) + 510) & 0xFFFF
    data[0x7FDC:0x7FE0] = words([total ^ 0xFFFF, total])
    return data


def generate_all(output_dir):
    out = Path(output_dir)
    out.mkdir(parents=True, exist_ok=True)
    (out / "tone.sfc").write_bytes(rom_image())
    (out / "mode1-scroll.sfc").write_bytes(mode1_rom(dense_hdma=False, color_math=False))
    (out / "mode7.sfc").write_bytes(mode7_rom())
    (out / "colormath-hdma.sfc").write_bytes(mode1_rom(dense_hdma=True, color_math=True))
    (out / "chip-dsp1.sfc").write_bytes(chip_rom("SNES DSP1 TEST       ", chipset=0x05))
    (out / "chip-cx4.sfc").write_bytes(chip_rom("SNES CX4 TEST        ", chipset=0xF3, subchip=0x10))
    (out / "chip-sdd1.sfc").write_bytes(chip_rom("SNES SDD1 TEST       ", chipset=0x45, ram_size=5))
    (out / "chip-superfx.sfc").write_bytes(chip_rom("SNES SFX ACTIVE TEST ", chipset=0x15, ram_size=5, mode="sfx"))
    (out / "chip-sa1.sfc").write_bytes(chip_rom("SNES SA1 ACTIVE TEST ", chipset=0x35, ram_size=5, mode="sa1"))
    # D1 PPU feature coverage scenes (every BG mode 0-7, EXTBG, OPT 2/4/6, hires 5/6, mosaic, sprites 34-limit, windows, color math)
    (out / "ppu-mode0-mosaic.sfc").write_bytes(ppu_feature_rom("SNES MODE0 MOSAIC    ", bg_mode=0, tm=0x1F, mosaic=0x3F))
    (out / "ppu-mode2-opt.sfc").write_bytes(ppu_feature_rom("SNES MODE2 OPT       ", bg_mode=2, tm=0x13, opt_table=True))
    (out / "ppu-mode3-8bpp.sfc").write_bytes(ppu_feature_rom("SNES MODE3 8BPP      ", bg_mode=3, tm=0x13))
    (out / "ppu-mode4-opt.sfc").write_bytes(ppu_feature_rom("SNES MODE4 OPT       ", bg_mode=4, tm=0x13, opt_table=True))
    (out / "ppu-mode5-hires.sfc").write_bytes(ppu_feature_rom("SNES MODE5 HIRES     ", bg_mode=5, tm=0x13, ts=0x13))
    (out / "ppu-mode6-hires-opt.sfc").write_bytes(ppu_feature_rom("SNES MODE6 HIRES OPT ", bg_mode=6, tm=0x11, ts=0x11, opt_table=True))
    (out / "ppu-mode7-extbg.sfc").write_bytes(ppu_feature_rom("SNES MODE7 EXTBG     ", bg_mode=7, tm=0x13, mode7_extbg=True))
    (out / "ppu-sprites-34.sfc").write_bytes(ppu_feature_rom("SNES SPRITES 34LIMIT ", bg_mode=1, tm=0x11, sprites_34=True))
    (out / "ppu-windows-cm.sfc").write_bytes(ppu_feature_rom("SNES WINDOWS CM      ", bg_mode=1, tm=0x17, ts=0x06, cgwsel=0x60, cgadsub=0xDF, coldata=0xEC, windows=True))
    (out / "ppu-direct-color.sfc").write_bytes(ppu_feature_rom("SNES DIRECT COLOR    ", bg_mode=3, tm=0x13, cgwsel=0x01))
    (out / "ppu-interlace-448.sfc").write_bytes(ppu_feature_rom("SNES INTERLACE 448I  ", bg_mode=5, tm=0x13, ts=0x13, screen_mode=0x01))
    (out / "ppu-skip-obs.sfc").write_bytes(skip_obs_rom())
    (out / "ppu-sprites-hv-sizes.sfc").write_bytes(ppu_feature_rom("SNES SPRITES HV SIZE ", bg_mode=1, tm=0x13, sprites_hv=True))
    (out / "ppu-brightness-fade.sfc").write_bytes(ppu_feature_rom("SNES BRIGHTNESS FADE ", bg_mode=1, tm=0x17, brightness=7))
    (out / "ppu-pseudo-hires.sfc").write_bytes(ppu_feature_rom("SNES PSEUDO HIRES    ", bg_mode=1, tm=0x13, ts=0x04, screen_mode=0x08))
    (out / "ppu-mode7-m7sel.sfc").write_bytes(ppu_feature_rom("SNES MODE7 M7SEL     ", bg_mode=7, tm=0x11, m7sel=0xC3))
    (out / "ppu-cm-full-addsub.sfc").write_bytes(ppu_feature_rom("SNES CM FULL ADDSUB  ", bg_mode=1, tm=0x13, ts=0x04, cgwsel=0x02, cgadsub=0x37, coldata=0xEC, hdma_addsub=True))
    (out / "ppu-mode3-16x16.sfc").write_bytes(ppu_feature_rom("SNES MODE3 16X16     ", bg_mode=0x33, tm=0x13))
    (out / "busy-mode1-dma.sfc").write_bytes(busy_rom("SNES BUSY MODE1 DMA  ", color_math=False))
    (out / "busy-colormath-dma.sfc").write_bytes(busy_rom("SNES BUSY CM DMA     ", color_math=True))
    (out / "ppu-pal-stream16.sfc").write_bytes(busy_rom("SNES PAL STREAM 16   ", color_math=False, stream_tiles=0, stream_pal=16))
    (out / "ppu-tile-stream64.sfc").write_bytes(busy_rom("SNES TILE STREAM 64  ", color_math=False, stream_tiles=64, stream_pal=0))
    (out / "ppu-oam-rot-overflow.sfc").write_bytes(ppu_feature_rom("SNES OAM ROT OVERFLW ", bg_mode=1, tm=0x11, sprites_34=True, oam_rot=True))
    (out / "ppu-mode7-hdma.sfc").write_bytes(ppu_feature_rom("SNES MODE7 HDMA      ", bg_mode=7, tm=0x11, hdma_m7=True))
    (out / "ppu-window-hdma.sfc").write_bytes(ppu_feature_rom("SNES WINDOW HDMA     ", bg_mode=1, tm=0x17, windows=True, hdma_win=True))
    (out / "ppu-cgram-hdma.sfc").write_bytes(ppu_feature_rom("SNES CGRAM HDMA      ", bg_mode=1, tm=0x11, hdma_cgram=True))
    generate_batch1_chips(out)


if __name__ == "__main__":
    generate_all(sys.argv[1])
