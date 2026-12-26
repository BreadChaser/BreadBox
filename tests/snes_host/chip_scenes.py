#!/usr/bin/env python3
"""Generate original CC0 SNES test ROMs for OBC1 and S-RTC."""
# GPL-2.0-or-later.
from pathlib import Path


def words(values):
    return b"".join((v & 0xFFFF).to_bytes(2, "little") for v in values)


class Asm65816:
    """Minimal 65816 assembler (M=1 8-bit A, X=0 16-bit X/Y) at $00:8000."""

    def __init__(self, base=0x8000):
        self.base = base
        self.code = bytearray()
        self.labels = {}
        self.fixups = []

    def pc(self):
        return self.base + len(self.code)

    def label(self, name):
        self.labels[name] = self.pc()

    def emit(self, *bs):
        self.code.extend(bs)

    def store(self, addr, val):
        self.emit(0xA9, val & 0xFF, 0x8D, addr & 0xFF, (addr >> 8) & 0xFF)

    def store16(self, addr, val):
        self.store(addr, val & 0xFF)
        self.store(addr + 1, (val >> 8) & 0xFF)

    def store_long(self, addr24, val):
        self.emit(0xA9, val & 0xFF, 0x8F, addr24 & 0xFF, (addr24 >> 8) & 0xFF, (addr24 >> 16) & 0xFF)

    def lda_imm(self, val):
        self.emit(0xA9, val & 0xFF)

    def lda_dp(self, dp):
        self.emit(0xA5, dp & 0xFF)

    def sta_dp(self, dp):
        self.emit(0x85, dp & 0xFF)

    def lda_abs(self, addr):
        self.emit(0xAD, addr & 0xFF, (addr >> 8) & 0xFF)

    def sta_abs(self, addr):
        self.emit(0x8D, addr & 0xFF, (addr >> 8) & 0xFF)

    def lda_long(self, addr24):
        self.emit(0xAF, addr24 & 0xFF, (addr24 >> 8) & 0xFF, (addr24 >> 16) & 0xFF)

    def sta_long(self, addr24):
        self.emit(0x8F, addr24 & 0xFF, (addr24 >> 8) & 0xFF, (addr24 >> 16) & 0xFF)

    def cmp_imm(self, val):
        self.emit(0xC9, val & 0xFF)

    def branch(self, op, target):
        self.fixups.append(("rel8", len(self.code) + 1, target))
        self.emit(op, 0)

    def beq(self, target):
        self.branch(0xF0, target)

    def bne(self, target):
        self.branch(0xD0, target)

    def bmi(self, target):
        self.branch(0x30, target)

    def bpl(self, target):
        self.branch(0x10, target)

    def bra(self, target):
        self.branch(0x80, target)

    def jmp(self, target):
        self.fixups.append(("abs16", len(self.code) + 1, target))
        self.emit(0x4C, 0, 0)

    def jsr(self, target):
        self.fixups.append(("abs16", len(self.code) + 1, target))
        self.emit(0x20, 0, 0)

    def assert_eq(self, expected, fail_code, fail_label="fail"):
        ok = f"_ok_{len(self.code)}"
        self.cmp_imm(expected)
        self.beq(ok)
        self.lda_imm(fail_code)
        self.jmp(fail_label)
        self.label(ok)

    def finish(self):
        for kind, pos, target in self.fixups:
            dest = self.labels[target]
            if kind == "rel8":
                delta = dest - (self.base + pos + 1)
                assert -128 <= delta <= 127, f"Branch out of range to {target}: {delta}"
                self.code[pos] = delta & 0xFF
            elif kind == "abs16":
                self.code[pos] = dest & 0xFF
                self.code[pos + 1] = (dest >> 8) & 0xFF
        return bytes(self.code)


def _init_ppu_prefix(a, data):
    """Minimal PPU setup: backdrop CGRAM[0] + BG1 tile strip on row 20 (leaves top-left pixel backdrop)."""
    a.emit(0x78, 0x18, 0xFB, 0xE2, 0x20, 0xC2, 0x10)  # SEI; CLC; XCE; SEP #$20; REP #$10
    for reg, val in (
        (0x4200, 0x00), (0x420C, 0x00), (0x2100, 0x80), (0x2115, 0x80),
        (0x2105, 0x01), (0x2107, 0x00), (0x210B, 0x01), (0x212C, 0x01), (0x212D, 0x00),
    ):
        a.store(reg, val)

    # Tile 0 = blank (all 0s), Tile 1 = solid index-1 4bpp tile at VRAM $1000
    tile_data = bytes(32) + bytes((0xFF, 0x00) * 8 + (0x00, 0x00) * 8)
    tmap = bytearray(2048)
    for x in range(32):
        # Put tile 1 on tile row 10 (y=80..87), keeping y=0..79 pure backdrop color CGRAM[0]!
        off = (10 * 32 + x) * 2
        tmap[off] = 1
        tmap[off + 1] = 0

    data[0x4000:0x4000 + len(tmap)] = tmap
    data[0x4800:0x4800 + len(tile_data)] = tile_data

    # DMA tilemap to VRAM $0000
    a.store16(0x2116, 0x0000)
    a.store(0x4300, 0x01)
    a.store(0x4301, 0x18)
    a.store16(0x4302, 0xC000)
    a.store(0x4304, 0x00)
    a.store16(0x4305, len(tmap))
    a.store(0x420B, 0x01)

    # DMA tiles to VRAM $1000
    a.store16(0x2116, 0x1000)
    a.store16(0x4302, 0xC800)
    a.store16(0x4305, len(tile_data))
    a.store(0x420B, 0x01)

    # Initial palette: CGRAM[0]=yellow (in progress), CGRAM[1]=white
    a.store(0x2121, 0x00)
    a.store(0x2122, 0xFF)
    a.store(0x2122, 0x03)
    a.store(0x2122, 0xFF)
    a.store(0x2122, 0x7F)


def _emit_pass_fail(a):
    """Emit green-pass helper (falls through to caller's loop) and red-fail halt handler."""
    a.label("pass_setup")
    a.store(0x2121, 0x00)
    a.store(0x2122, 0xE0)  # RGB555 pure green = 0x03E0
    a.store(0x2122, 0x03)
    a.store(0x2100, 0x0F)
    a.store(0x00, 0xAA)    # WRAM $00 = pass marker
    a.store(0x01, 0x00)    # WRAM $01 = frame counter
    a.jmp("frame_loop")

    a.label("fail")
    a.sta_dp(0x00)         # WRAM $00 = failing assertion ID
    a.store(0x212C, 0x00)  # disable BG1
    a.store(0x2121, 0x00)
    a.lda_dp(0x00)
    a.emit(0x29, 0xE0)     # fail_id bits 7..5 -> G[2:0]
    a.emit(0x09, 0x1F)     # R = 31
    a.sta_abs(0x2122)
    a.lda_dp(0x00)
    a.emit(0x29, 0x1F)     # fail_id bits 4..0 -> B[4:0]
    a.emit(0x0A, 0x0A)
    a.sta_abs(0x2122)
    a.store(0x2100, 0x0F)
    a.label("fail_halt")
    a.bra("fail_halt")


def _emit_wait_vblank(a, tag):
    a.label(f"w1_{tag}")
    a.lda_abs(0x4212)
    a.bmi(f"w1_{tag}")
    a.label(f"w2_{tag}")
    a.lda_abs(0x4212)
    a.bpl(f"w2_{tag}")


def _finalize_rom(data, code, title, chipset, rom_size_code, ram_size_code, dev_id, subchip=0):
    assert len(code) < 0x3F00, f"{title}: code overflow {len(code):#x}"
    data[:len(code)] = code
    data[0x7FBF] = subchip
    data[0x7FC0:0x7FD5] = title.encode()[:21].ljust(21, b" ")
    data[0x7FD5:0x7FDC] = bytes((0x20, chipset, rom_size_code, ram_size_code, 1, dev_id, 0))
    data[0x7FFC:0x7FFE] = words([0x8000])
    total = (sum(data) + 510) & 0xFFFF
    data[0x7FDC:0x7FE0] = words([total ^ 0xFFFF, total])
    return bytes(data)


def obc1_rom():
    """CC0 OBC1 test ROM: tests $7FF0-$7FF7, base swap $7C00/$7800, 2-bit packing, mirror $80:, live loop."""
    data = bytearray(65536)
    a = Asm65816()
    _init_ppu_prefix(a, data)

    # Clear target SRAM bytes
    a.store(0x7E00, 0x00)
    a.store(0x7E01, 0x00)
    a.store(0x7A00, 0x00)
    a.store(0x6000, 0x5C)
    a.lda_abs(0x6000)
    a.assert_eq(0x5C, 1)

    # 1. Base $7C00 ($7FF5=0), index 0 ($7FF6=0)
    a.store(0x7FF5, 0x00)
    a.store(0x7FF6, 0x00)
    a.store(0x7FF0, 0x11)
    a.store(0x7FF1, 0x22)
    a.store(0x7FF2, 0x33)
    a.store(0x7FF3, 0x44)
    a.store(0x7FF4, 0x02)

    for i, (addr, exp) in enumerate(((0x7C00, 0x11), (0x7C01, 0x22), (0x7C02, 0x33),
                                     (0x7C03, 0x44), (0x7E00, 0x02), (0x7FF0, 0x11), (0x7FF4, 0x02))):
        a.lda_abs(addr)
        a.assert_eq(exp, 2 + i)

    # 2. Index 1, 2, 3 pack into $7E00 without clobbering sibling 2-bit slots
    a.store(0x7FF6, 0x01)
    a.store(0x7FF4, 0x03)
    a.lda_abs(0x7E00)
    a.assert_eq(0x0E, 10)

    a.store(0x7FF6, 0x02)
    a.store(0x7FF4, 0x01)
    a.lda_abs(0x7E00)
    a.assert_eq(0x1E, 11)

    a.store(0x7FF6, 0x03)
    a.store(0x7FF4, 0x03)
    a.lda_abs(0x7E00)
    a.assert_eq(0xDE, 12)

    # 3. Index 5 -> $7C14..$7C17 and $7E01 bits 3..2
    a.store(0x7FF6, 0x05)
    a.store(0x7FF0, 0x77)
    a.store(0x7FF4, 0x02)
    a.lda_abs(0x7C14)
    a.assert_eq(0x77, 13)
    a.lda_abs(0x7E01)
    a.assert_eq(0x08, 14)

    # 4. Base $7800 ($7FF5=1), index 0
    a.store(0x7FF5, 0x01)
    a.store(0x7FF6, 0x00)
    a.store(0x7FF0, 0xAA)
    a.store(0x7FF4, 0x03)
    a.lda_abs(0x7800)
    a.assert_eq(0xAA, 15)
    a.lda_abs(0x7A00)
    a.assert_eq(0x03, 16)
    a.lda_abs(0x7C00)
    a.assert_eq(0x11, 17)

    # 5. Bank $80 mirror check
    a.store_long(0x807FF5, 0x00)
    a.lda_long(0x807FF0)
    a.assert_eq(0x11, 18)

    _emit_pass_fail(a)

    # Per-frame live loop exercising OBC1 state across save-state boundaries
    a.label("frame_loop")
    _emit_wait_vblank(a, "obc1")
    a.emit(0xE6, 0x01)        # INC $01 (frame)
    a.lda_dp(0x01)
    a.emit(0x29, 0x7F)        # AND #$7F
    a.sta_abs(0x7FF6)
    a.lda_dp(0x01)
    a.sta_abs(0x7FF0)
    a.emit(0x49, 0x55)        # EOR #$55
    a.sta_abs(0x7FF1)
    a.lda_dp(0x01)
    a.emit(0x29, 0x03)        # AND #$03
    a.sta_abs(0x7FF4)
    # Read back X byte and feed into BG1 H-scroll + CGRAM[1]
    a.lda_abs(0x7FF0)
    a.emit(0xC5, 0x01)        # CMP $01
    a.bne("obc1_live_err")
    a.sta_abs(0x210D)
    a.emit(0x9C, 0x0D, 0x21)  # STZ $210D
    a.store(0x2121, 0x01)
    a.lda_abs(0x7FF4)
    a.sta_abs(0x2122)
    a.lda_abs(0x7FF1)
    a.emit(0x29, 0x7F)
    a.sta_abs(0x2122)
    a.jmp("frame_loop")

    a.label("obc1_live_err")
    a.lda_imm(0x99)
    a.jmp("fail")

    return _finalize_rom(data, a.finish(), "SNES OBC1 TEST       ", chipset=0x25,
                         rom_size_code=6, ram_size_code=3, dev_id=0x33)


def srtc_rom():
    """CC0 S-RTC test ROM: tests power-on epoch, reset, set-time, weekday, leap-year 2000-02-29 tick."""
    data = bytearray(65536)
    a = Asm65816()
    _init_ppu_prefix(a, data)

    # 1. Verify deterministic power-on epoch: 1996-01-01 00:00:00 Monday (weekday=1)
    a.store(0x2801, 0x0D)
    expected_init = (0x0F, 0, 0, 0, 0, 0, 0, 1, 0, 1, 6, 9, 9, 1, 0x0F)
    for idx, exp in enumerate(expected_init):
        a.lda_abs(0x2800)
        a.emit(0x29, 0x0F)
        a.assert_eq(exp, 1 + idx)

    # 2. Test reset command ($0E, $04) -> all 13 digits become 0
    a.store(0x2801, 0x0E)
    a.store(0x2801, 0x04)
    a.store(0x2801, 0x0D)
    a.lda_abs(0x2800)
    a.emit(0x29, 0x0F)
    a.assert_eq(0x0F, 20)
    for idx in range(13):
        a.lda_abs(0x2800)
        a.emit(0x29, 0x0F)
        a.assert_eq(0x00, 21 + idx)

    # 3. Set 2000-02-28 23:59:59 (Monday -> weekday=1; next second ticks to leap day 2000-02-29 Tuesday=2!)
    a.store(0x2801, 0x0E)
    a.store(0x2801, 0x00)
    set_nibbles = (9, 5, 9, 5, 3, 2, 8, 2, 2, 0, 0, 0x0A)
    for nib in set_nibbles:
        a.store(0x2801, nib)

    # Verify readback via bank $80 mirror too
    a.store_long(0x802801, 0x0D)
    a.lda_long(0x802800)
    a.emit(0x29, 0x0F)
    a.assert_eq(0x0F, 40)
    for idx, exp in enumerate(set_nibbles + (1,)):
        a.lda_long(0x802800)
        a.emit(0x29, 0x0F)
        a.assert_eq(exp, 41 + idx)

    _emit_pass_fail(a)

    # Per-frame live loop: read all 13 nibbles each frame, verify 2000-02-29 leap-day rollover at 1.0s!
    a.label("frame_loop")
    _emit_wait_vblank(a, "srtc")
    a.emit(0xE6, 0x01)        # INC $01 (frame)
    a.store(0x2801, 0x0D)
    a.lda_abs(0x2800)         # leading 0x0F
    a.emit(0x29, 0x0F)
    a.assert_eq(0x0F, 60)
    for i in range(13):
        a.lda_abs(0x2800)
        a.emit(0x29, 0x0F)
        a.sta_dp(0x10 + i)
    # If second rolled over to 0 (after ~60 frames), verify leap day 2000-02-29 00:00:0x Tuesday (wday=2)!
    a.lda_dp(0x11)            # sec_hi: 5 before tick, 0 after tick
    a.bne("srtc_pre_tick")
    a.lda_dp(0x16)            # day_lo == 9
    a.assert_eq(9, 61)
    a.lda_dp(0x17)            # day_hi == 2
    a.assert_eq(2, 62)
    a.lda_dp(0x18)            # month == 2
    a.assert_eq(2, 63)
    a.lda_dp(0x1C)            # weekday == 2 (Tuesday)
    a.assert_eq(2, 64)
    a.label("srtc_pre_tick")
    # Drive BG1 scroll and CGRAM[1] from frame + live clock nibbles
    a.lda_dp(0x01)
    a.emit(0x18, 0x65, 0x10)  # CLC; ADC sec_lo
    a.sta_abs(0x210D)
    a.emit(0x9C, 0x0D, 0x21)
    a.store(0x2121, 0x01)
    a.lda_dp(0x10)            # sec_lo
    a.emit(0x0A, 0x0A)
    a.emit(0x05, 0x16)        # ORA day_lo
    a.sta_abs(0x2122)
    a.lda_dp(0x1C)            # weekday
    a.sta_abs(0x2122)
    a.jmp("frame_loop")

    return _finalize_rom(data, a.finish(), "SNES SRTC TEST       ", chipset=0x55,
                         rom_size_code=6, ram_size_code=3, dev_id=0x33)


def generate_batch1_chips(output_dir):
    out = Path(output_dir)
    out.mkdir(parents=True, exist_ok=True)
    (out / "chip-obc1.sfc").write_bytes(obc1_rom())
    (out / "chip-srtc.sfc").write_bytes(srtc_rom())
