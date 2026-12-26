#!/usr/bin/env python3
"""diff_gen.py OUT.bin [COUNT [SEED]]: random single-instruction vectors for the differential test (see diff_vec.h).

Straight-line ARM and Thumb instructions only (no branches or PC writes: those are covered by hand-derived tests and the
public ROM suites). Cases whose behaviour the architecture leaves unpredictable, or that differ between the ARM946E-S
and the oracle's ARM926 model (halfword access at an odd address, a stored PC, a block transfer with the base register
in the list and write back) are not generated. GPL-2.0-or-later."""
import random
import struct
import sys

DATA = 0x20000000
SPECIAL = [0, 1, 2, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0xFFFF, 0x10000, 0x8000, 0xFFFF8000, 0x7FFF, 0x80000001]


def build(count, seed):
    rng = random.Random(seed)

    def word():
        return rng.choice(SPECIAL) if rng.random() < 0.3 else rng.getrandbits(32)

    def reg(exclude=()):
        return rng.choice([r for r in range(15) if r not in exclude])

    def ptr(align=4):
        return DATA + 0x800 + (rng.randrange(-0x300, 0x300) // align) * align

    def cond():
        return (0xE if rng.random() < 0.6 else rng.randrange(14)) << 28

    # ---- ARM -------------------------------------------------------------
    def dp():
        opc = rng.randrange(16)
        s = 1 if opc in (8, 9, 10, 11) else rng.randrange(2)
        rd = 0 if opc in (8, 9, 10, 11) else reg()
        form = rng.choice(("imm", "shimm", "shreg"))
        rn = 0 if opc in (13, 15) else (reg() if form == "shreg" else rng.randrange(16))
        if form == "imm":
            op2, i = rng.randrange(16) << 8 | rng.randrange(256), 1
        elif form == "shimm":
            op2, i = rng.randrange(32) << 7 | rng.randrange(4) << 5 | rng.randrange(16), 0
        else:
            op2, i = reg((13,)) << 8 | rng.randrange(4) << 5 | 0x10 | reg(), 0   # PC with a register shift reads +12 on ARM7: not compared
        return cond() | i << 25 | opc << 21 | s << 20 | rn << 16 | rd << 12 | op2, {}

    def mul():
        if rng.random() < 0.5:
            rd, rm, rs, rn = rng.sample(range(15), 4)
            acc = rng.randrange(2)
            return cond() | acc << 21 | rng.randrange(2) << 20 | rd << 16 | (rn if acc else 0) << 12 | rs << 8 | 0x90 | rm, {}
        hi, lo, rm, rs = rng.sample(range(15), 4)
        return cond() | 1 << 23 | rng.randrange(4) << 21 | rng.randrange(2) << 20 | hi << 16 | lo << 12 | rs << 8 | 0x90 | rm, {}

    def dsp():
        k = rng.randrange(8)
        x, y = rng.randrange(2), rng.randrange(2)
        a, b, c, d = rng.sample(range(15), 4)
        if k == 0: return cond() | 0x01000080 | y << 6 | x << 5 | a << 16 | b << 12 | c << 8 | d, {}      # SMLAxy
        if k == 1: return cond() | 0x01200080 | y << 6 | a << 16 | b << 12 | c << 8 | d, {}              # SMLAWy
        if k == 2: return cond() | 0x012000A0 | y << 6 | a << 16 | c << 8 | d, {}                        # SMULWy
        if k == 3: return cond() | 0x01400080 | y << 6 | x << 5 | a << 16 | b << 12 | c << 8 | d, {}      # SMLALxy
        if k == 4: return cond() | 0x01600080 | y << 6 | x << 5 | a << 16 | c << 8 | d, {}              # SMULxy
        if k == 5: return cond() | 0x01000050 | rng.randrange(4) << 21 | a << 16 | b << 12 | c, {}        # QADD QSUB QDADD QDSUB
        return cond() | 0x016F0F10 | b << 12 | c, {}                                                     # CLZ

    def ldst():
        byte, load, pre, up = (rng.randrange(2) for _ in range(4))
        wb = rng.randrange(2) if pre else 0
        rn = reg()
        rd = reg((rn,) if (wb or not pre) else ())
        base = ptr(1 if byte else 4)   # an unaligned word access is not compared: the oracle does not rotate it
        over = {rn: base}
        step = 1 if byte else 4   # word accesses stay aligned
        if rng.random() < 0.5:
            off, i = rng.randrange(0, 0x80, step), 0
        else:
            rm = reg((rn,))
            over[rm] = rng.randrange(0, 0x60, step)
            kind = rng.randrange(3) if byte else 0
            off, i = kind << 5 | rng.randrange(0, 3) << 7 | rm, 1
        return cond() | 2 << 25 | i << 25 | pre << 24 | up << 23 | byte << 22 | wb << 21 | load << 20 | rn << 16 | rd << 12 | off, over

    def pcload():
        up, off = rng.choice(((1, 0), (1, 4), (1, 8), (0, 4)))
        return cond() | 0x051F0000 | rng.randrange(2) << 22 | up << 23 | reg() << 12 | off, {}   # ldr/ldrb rd,[pc,#off]

    def half():
        load, sh = rng.randrange(2), rng.randrange(1, 4)
        pre, up = rng.randrange(2), rng.randrange(2)
        wb = rng.randrange(2) if pre else 0
        imm = rng.randrange(2)
        rn = reg()
        if not load and sh >= 2:   # LDRD / STRD: an even pair, word aligned, base outside the pair
            rd = rng.choice(range(0, 13, 2))
            rn = reg((rd, rd + 1))
            over = {rn: ptr(8)}
            sh_bits = sh
        else:
            rd = reg((rn,) if (wb or not pre) else ())
            sh_bits = sh
            over = {rn: ptr(1 if sh == 2 and load else 2)}
        if imm:
            off = rng.randrange(0, 0x40, 4 if (not load and sh >= 2) else 2)
            lo, hi = off & 15, off >> 4
            low = hi << 8 | lo
        else:
            rm = reg((rn, rd, rd + 1))
            over[rm] = rng.randrange(0, 0x40, 8)
            low = rm
        return cond() | pre << 24 | up << 23 | imm << 22 | wb << 21 | load << 20 | rn << 16 | rd << 12 | sh_bits << 5 | 0x90 | low, over

    def block():
        load, pre, up = (rng.randrange(2) for _ in range(3))
        rn = reg()
        wb = rng.randrange(2)
        mask = 0
        for r in range(15):
            if rng.random() < rng.choice((0.15, 0.4, 0.8)):
                mask |= 1 << r
        if wb:
            mask &= ~(1 << rn)
        if mask == 0:
            mask = 1 << reg((rn,))
        return cond() | 4 << 25 | pre << 24 | up << 23 | wb << 21 | load << 20 | rn << 16 | mask, {rn: ptr(4)}

    def swp():
        rn, rd, rm = rng.sample(range(15), 3)
        byte = rng.randrange(2)   # the oracle faults on an unaligned SWP (it makes it atomic): word swaps stay aligned
        return cond() | 0x01000090 | byte << 22 | rn << 16 | rd << 12 | rm, {rn: ptr(1 if byte else 4)}

    def psr():
        k = rng.randrange(3)
        if k == 0: return cond() | 0x010F0000 | reg() << 12, {}                                  # MRS rd, CPSR
        if k == 1: return cond() | 0x0128F000 | rng.randrange(16), {}                             # MSR CPSR_f, rm
        return cond() | 0x0328F000 | rng.randrange(16) << 8 | rng.randrange(256), {}              # MSR CPSR_f, #imm

    arm_classes = [(dp, 30), (mul, 6), (dsp, 12), (ldst, 14), (pcload, 2), (half, 10), (block, 10), (swp, 2), (psr, 3)]

    # ---- Thumb -------------------------------------------------------------
    def lo(exclude=()):
        return rng.choice([r for r in range(8) if r not in exclude])

    def thumb():
        f = rng.randrange(1, 16)
        over = {}
        if f == 1:
            return rng.randrange(3) << 11 | rng.randrange(32) << 6 | lo() << 3 | lo(), over
        if f == 2:
            return 0x1800 | rng.randrange(2) << 10 | rng.randrange(2) << 9 | rng.randrange(8) << 6 | lo() << 3 | lo(), over
        if f == 3:
            return 0x2000 | rng.randrange(4) << 11 | lo() << 8 | rng.randrange(256), over
        if f == 4:
            return 0x4000 | rng.randrange(16) << 6 | lo() << 3 | lo(), over
        if f == 5:
            rd, rs = reg(), rng.randrange(16)
            return 0x4400 | rng.randrange(3) << 8 | (rd >> 3) << 7 | (rs >> 3) << 6 | (rs & 7) << 3 | (rd & 7), over
        if f == 6:
            return 0x4800 | lo() << 8 | rng.randrange(4), over
        if f == 7:
            rb, ro = lo(), lo()
            if rb == ro: ro = (ro + 1) & 7
            kind = rng.randrange(4)
            byte = kind & 1
            over = {rb: ptr(1 if byte else 4), ro: rng.randrange(0, 0x60, 1 if byte else 4)}
            return 0x5000 | kind << 10 | ro << 6 | rb << 3 | lo(), over
        if f == 8:
            rb, ro = lo(), lo()
            if rb == ro: ro = (ro + 1) & 7
            sh = rng.randrange(4)
            over = {rb: ptr(2), ro: rng.randrange(0, 0x60, 2)}
            if sh == 1: over = {rb: ptr(1), ro: rng.randrange(0, 0x60)}   # LDSB: any alignment
            return 0x5200 | sh << 10 | ro << 6 | rb << 3 | lo(), over
        if f == 9:
            rb = lo()
            b = rng.randrange(2)
            over = {rb: ptr(1 if b else 4)}
            return 0x6000 | b << 12 | rng.randrange(2) << 11 | rng.randrange(32) << 6 | rb << 3 | lo(), over
        if f == 10:
            rb = lo()
            return 0x8000 | rng.randrange(2) << 11 | rng.randrange(32) << 6 | rb << 3 | lo(), {rb: ptr(2)}
        if f == 11:
            return 0x9000 | rng.randrange(2) << 11 | lo() << 8 | rng.randrange(0, 0x40), {13: ptr(4)}
        if f == 12:
            return 0xA000 | rng.randrange(2) << 11 | lo() << 8 | rng.randrange(256), {13: ptr(4)}
        if f == 13:
            return 0xB000 | rng.randrange(2) << 7 | rng.randrange(0x80), {}
        if f == 14:
            load = rng.randrange(2)
            mask = rng.randrange(1, 256)
            return 0xB400 | load << 11 | (0 if load else rng.randrange(2)) << 8 | mask, {13: ptr(4)}
        rb = lo()
        load = rng.randrange(2)
        mask = rng.randrange(1, 256) & ~(1 << rb) or 1 << ((rb + 1) & 7)
        return 0xC000 | load << 11 | rb << 8 | mask, {rb: ptr(4)}

    out = bytearray()
    for _ in range(count):
        regs = [word() for _ in range(15)]
        mode = 1 if rng.random() < 0.35 else 0
        if mode:
            insn, over = thumb()
        else:
            fn = rng.choices([c for c, _ in arm_classes], [w for _, w in arm_classes])[0]
            insn, over = fn()
        for r, v in over.items():
            regs[r] = v
        flags = rng.getrandbits(5) << 27
        out += struct.pack("<20I", mode, insn, flags, rng.getrandbits(32) | 1, *regs, 0)
    return bytes(out)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    count = int(sys.argv[2]) if len(sys.argv) > 2 else 20000
    seed = int(sys.argv[3]) if len(sys.argv) > 3 else 1
    open(sys.argv[1], "wb").write(build(count, seed))
