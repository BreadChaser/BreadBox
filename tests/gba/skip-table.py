"""Every idle-skip entry in gba-core/gba_over.h must close a short loop in its cartridge.

The interpreter matches an entry as the loop's first instruction and the dynarec as the branch that
closes it, so an entry must be one or the other of a short loop. For each entry whose cartridge is found in
BB_GBA_LIBRARY (a folder of .gba files, searched recursively), the entry must be either
- a Thumb or ARM branch whose path returns to or before it within 128 bytes (the loop's closing
  branch), or
- the first instruction of a pure poll loop (no call or return) closed by a backward branch within
  32 bytes, or
- an entry listed in KNOWN below, with the reason the dynarec leaves it alone.
Cartridges are never part of the repository: without a library only the rules themselves are checked,
on the loop shapes of the entries above."""
import os
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
# (game code, header revision, entry): why the Thumb dynarec does not skip there.
KNOWN = {
    ('BPRE', 1, 0x080008b2): 'FireRed: exact wait handler at 080008c6 (firered_idle.h)',
    ('BPGE', 1, 0x080008b2): 'LeafGreen: same wait as FireRed, same handler',
    ('AWRE', 1, 0x0803880a): 'Advance Wars: the loop calls a function every lap, not a pure wait',
    ('AW2E', 0, 0x08036e2a): 'Advance Wars 2: the early exit of a check its caller repeats (upstream gpSP choice)',
}


def entries():
    text = (ROOT / 'gba-core/gba_over.h').read_text()
    for m in re.finditer(r'//\s*(.*?)\n\s*"([A-Z0-9]{4})",\s*/\* gamepak_code', text):
        t = re.search(r'0x([0-9a-fA-F]+),\s*/\* idle_loop_target_pc', text[m.end():m.end() + 400])
        if t and int(t.group(1), 16):
            yield m.group(1), m.group(2), int(t.group(1), 16)


def branch(op, at):
    if op >> 12 == 0xd and (op >> 8) & 0xf < 0xe:
        return at + 4 + 2 * struct.unpack('b', bytes([op & 0xff]))[0]
    if op >> 11 == 0x1c:
        o = op & 0x7ff
        return at + 4 + 2 * (o - 2048 if o & 0x400 else o)
    return None


SHORT = 128


def arm_loop(rom, start):
    word = struct.unpack_from('<I', rom, start)[0]
    if (word >> 25) & 7 != 5 or (word >> 24) & 1 or word >> 28 == 0xf:
        return False
    offset = word & 0xffffff
    target = start + 8 + 4 * (offset - (1 << 24) if offset & 0x800000 else offset)
    return target <= start and start - target <= SHORT


def closes_loop(rom, entry):
    start = entry - 0x08000000
    if start % 4 == 0 and arm_loop(rom, start):
        return True
    first = struct.unpack_from('<H', rom, start)[0]
    target = branch(first, start)
    if target is not None:                       # the entry is the branch: follow it back
        for _ in range(4):
            if target <= start:
                return start - target <= SHORT
            op = struct.unpack_from('<H', rom, target)[0]
            nxt = branch(op, target)
            if nxt is None:
                return False
            target = nxt
        return False
    for at in range(start, start + 32, 2):       # the entry starts a pure poll
        op = struct.unpack_from('<H', rom, at)[0]
        # BL halves, BX, POP {pc}, SWI, MOV/ADD pc: a call, a return or a jump, not a poll.
        if (op >> 11 in (0x1e, 0x1f) or op & 0xff00 in (0x4700, 0xbd00, 0xdf00)
                or op & 0xff87 in (0x4687, 0x4487)):
            return False
        target = branch(op, at)
        if target == start:
            return True
        if target is not None and target <= at:
            return False
    return False


def self_check():
    def rom(at, code):
        data = bytearray(at + len(code) + 64)
        data[at:at + len(code)] = code
        return bytes(data)
    poll = bytes.fromhex('0888 9f28 fcd8')                  # Rebelstar 0800041a: ldrh; cmp; bhi 41a
    calls = bytes.fromhex('2068 0028 00f0 06f8 fae7')       # Advance Wars: ldr; cmp; bl; b back
    branch = bytes.fromhex('fad0')                          # Drill Dozer: the entry is the beq back
    arm = bytes.fromhex('fdffff1a')                         # an ARM bne back over 4 bytes
    assert closes_loop(rom(0x41a, poll), 0x0800041a)
    assert not closes_loop(rom(0x41a, calls), 0x0800041a)
    for jump in ('05df', 'f746', 'f744'):                  # swi #5; mov pc, lr; add pc, lr
        assert not closes_loop(rom(0x41a, bytes.fromhex('0888' + jump + 'fcd8')), 0x0800041a)
    assert closes_loop(rom(0x41a, branch), 0x0800041a)
    assert closes_loop(rom(0x400, arm), 0x08000400)
    assert not closes_loop(rom(0x41a, bytes.fromhex('0888 9f28 fcd9')[:4] + bytes.fromhex('00e0')), 0x0800041a)


def main():
    library = os.environ.get('BB_GBA_LIBRARY')
    if not library or not Path(library).is_dir():
        self_check()
        print('Idle-skip rules hold on the known loop shapes (set BB_GBA_LIBRARY to check every entry)')
        return 0
    roms = {}
    for path in Path(library).rglob('*.gba'):
        try:
            with path.open('rb') as f:
                head = f.read(0xc0)
        except OSError:
            continue
        if len(head) == 0xc0:
            roms.setdefault((head[0xac:0xb0].decode('latin1'), head[0xbc]), path)
    checked, wrong = 0, []
    for title, code, entry in entries():
        for (c, rev), path in roms.items():
            if c != code:
                continue
            rom = path.read_bytes()
            checked += 1
            if (code, rev, entry) in KNOWN or (entry - 0x08000000 + 2 <= len(rom) and closes_loop(rom, entry)):
                continue
            wrong.append(f'{code} rev {rev} {entry:08x} {title} ({path.name})')
    assert checked, 'no table cartridge found in the library'
    assert not wrong, 'idle-skip entries that do not close a short loop:\n  ' + '\n  '.join(wrong)
    print(f'Idle-skip table: {checked} entries close a short loop in their cartridges')
    return 0


sys.exit(main())
