#!/usr/bin/env python3
"""Original CC0 Game Boy test cartridges for the save-state reload check (tests/gb_state).

Every frame the program reads the joypad into work RAM, mixes it with a frame counter into the sound registers
(so a joypad read made at another emulated moment changes both memory and sound), and every few frames turns the
LCD off and on again (an LCD restart is when the frontend repeats a frame, so a wrong frame-pacing phase after a
reload moves the joypad reads). Variants: DMG or CGB, audible or ultrasonic channels, MBC1 or MBC3 with the real-
time clock read every frame, and the LCD restart period.

    make_rom.py OUT [--color] [--ultrasonic] [--rtc] [--lcd-period N]
"""
import argparse
from pathlib import Path


class Asm:
    def __init__(self, base):
        self.base, self.out, self.labels, self.fixups = base, bytearray(), {}, []

    def b(self, hex_bytes):
        self.out.extend(bytes.fromhex(hex_bytes))

    def io(self, port, value):        # LD A,value / LDH (port),A
        self.out.extend((0x3e, value, 0xe0, port))

    def label(self, name):
        self.labels[name] = self.base + len(self.out)

    def jr(self, opcode, name):       # JR / JR cc to a label
        self.out.extend((opcode, 0))
        self.fixups.append((len(self.out) - 1, name))

    def done(self):
        for at, name in self.fixups:
            offset = self.labels[name] - (self.base + at + 1)
            assert -128 <= offset <= 127, (name, offset)
            self.out[at] = offset & 255
        return bytes(self.out)


def lcd_off_program():
    a = Asm(0x150)
    a.b('f3 31 fe df')  # DI / LD SP,$DFFE
    a.io(0x40, 0)
    a.b('3e 0a ea 00 00')  # Enable MBC1 battery RAM.
    a.label('restart')
    a.b('21 00 a0')  # Start walking the battery at $A000.
    a.label('fill')
    a.b('34 23 7c fe c0')  # Increment SRAM, advance HL and check for $C000.
    a.jr(0x20, 'fill')
    a.jr(0x18, 'restart')
    return a.done()


def program(color, ultrasonic, rtc, period):
    a = Asm(0x150)
    a.b('f3 31 fe df')                            # DI / LD SP,$DFFE
    a.io(0x40, 0)                                 # LCD off
    a.io(0x26, 0x80); a.io(0x24, 0x77); a.io(0x25, 0xff)   # sound on, both sides, all channels
    hi = 0xff if ultrasonic else 0x40             # period 2047: 131 kHz square, far above hearing
    a.io(0x10, 0x00); a.io(0x11, 0x80); a.io(0x12, 0xf0); a.io(0x13, 0x20); a.io(0x14, 0x86)
    a.io(0x16, 0x40); a.io(0x17, 0xf0); a.io(0x18, hi); a.io(0x19, 0x87)
    a.io(0x1a, 0x00)
    for i, v in enumerate(bytes.fromhex('0123456789abcdeffedcba9876543211')):
        a.io(0x30 + i, v)
    a.io(0x1a, 0x80); a.io(0x1b, 0x00); a.io(0x1c, 0x20); a.io(0x1d, hi); a.io(0x1e, 0x87)
    a.io(0x21, 0xf0); a.io(0x22, 0x01 if ultrasonic else 0x35); a.io(0x23, 0x80)
    if rtc:
        a.b('3e 0a ea 00 00')                     # LD A,$0A / LD ($0000),A: RAM and clock on
    a.io(0x47, 0xe4)
    if color:
        a.io(0x68, 0x80)
        for v in bytes.fromhex('ff 7f 1f 00 e0 03 00 7c'):
            a.io(0x69, v)
    a.b('21 00 80 06 10')                         # tile 0: a pattern
    a.label('tile'); a.b('3e 5a 22 3e c3 22 05'); a.jr(0x20, 'tile')
    a.io(0x40, 0x91)                              # LCD on, background on
    a.label('frame')
    a.label('wait_vblank'); a.b('f0 44 fe 90'); a.jr(0x20, 'wait_vblank')   # until LY = 144
    a.b('21 00 c0 34')                            # INC ($C000): the frame counter
    a.b('fa 00 c0 e0 43')                         # SCX follows it: every frame's picture differs
    a.b('fa 01 c0 e0 42')                         # SCY follows the last joypad read
    a.b('3e 20 e0 00 f0 00 f0 00 2f e6 0f 47')    # P14 low, read twice, CPL, AND $0F, LD B,A (directions)
    a.b('3e 10 e0 00 f0 00 f0 00 2f e6 0f cb 37 b0')   # P15 low: buttons in the high nibble, OR B
    a.b('ea 01 c0 47')                            # LD ($C001),A (joypad), LD B,A
    a.b('fa 00 c0 a8 e0 13 e0 22')                # LD A,($C000), XOR B, NR13 and NR43 follow it
    a.b('fa 00 c0 80 e0 1c')                      # + B -> NR32 (wave volume bits follow input and time)
    a.b('3e 86 e0 14')                            # retrigger channel 1 every frame
    if rtc:
        a.b('3e 08 ea 00 40 af ea 00 60 3c ea 00 60 fa 00 a0 ea 02 c0')   # latch, read seconds -> $C002
    a.b('fa 00 c0 e6'); a.out.append(period - 1)  # every `period` frames: restart the LCD
    a.jr(0x20, 'skip')
    a.io(0x40, 0x00)
    a.b('06 40'); a.label('spin'); a.b('05'); a.jr(0x20, 'spin')   # stay off a moment
    a.io(0x40, 0x91)
    a.label('skip')
    a.label('leave_vblank'); a.b('f0 44 fe 90'); a.jr(0x28, 'leave_vblank')   # until LY != 144
    a.jr(0x18, 'frame')
    return a.done()


def cartridge(color, ultrasonic, rtc, period, lcd_off_save):
    rom = bytearray(32 * 1024)
    rom[0x100:0x104] = bytes.fromhex('00 c3 50 01')   # NOP, JP $0150
    rom[0x134:0x13e] = b'BB STATE  '
    rom[0x143] = 0xc0 if color else 0
    rom[0x147:0x14a] = bytes([0x10 if rtc else 0x03, 0, 2])   # MBC3+timer+RAM+battery, or MBC1+RAM+battery
    rom[0x14d] = (-sum(rom[0x134:0x14d]) - 25) & 255
    code = lcd_off_program() if lcd_off_save else program(color, ultrasonic, rtc, period)
    rom[0x150:0x150 + len(code)] = code
    checksum = sum(rom) - rom[0x14e] - rom[0x14f]
    rom[0x14e:0x150] = (checksum & 0xffff).to_bytes(2, 'big')
    return bytes(rom)


def main():
    p = argparse.ArgumentParser()
    p.add_argument('out')
    p.add_argument('--color', action='store_true')
    p.add_argument('--ultrasonic', action='store_true')
    p.add_argument('--rtc', action='store_true')
    p.add_argument('--lcd-off-save', action='store_true')
    p.add_argument('--lcd-period', type=int, default=64, choices=(16, 32, 64, 128))
    args = p.parse_args()
    Path(args.out).write_bytes(cartridge(args.color, args.ultrasonic, args.rtc, args.lcd_period, args.lcd_off_save))


if __name__ == '__main__':
    main()
