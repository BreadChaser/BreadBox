"""Generate original CC0 Game Boy banking probes. Results are written to WRAM."""
from pathlib import Path
import sys
from zlib import crc32

CASES = {
    'mbc1': (64, 0x03, 3),
    'mbc1m': (64, 0x01, 0),
    'mbc2': (16, 0x06, 0),
    'plain': (2, 0x08, 2),
    'battery': (2, 0x09, 2),
    'nt_new': (64, 0x1b, 2),
    'nt_new_small': (1, 0x19, 0),
    'bbd': (64, 0x1b, 0),
}


def match_signature(page, start, end, patch, signature):
    """Solve the CRC bits in a synthetic test image without using cartridge bytes."""
    baseline = crc32(page[start:end])
    basis = {}
    for bit in range(32):
        offset, mask = patch + bit // 8, 1 << (bit % 8)
        page[offset] ^= mask
        value = crc32(page[start:end]) ^ baseline
        page[offset] ^= mask
        combination = 1 << bit
        while value:
            pivot = value.bit_length() - 1
            if pivot not in basis:
                basis[pivot] = value, combination
                break
            vector, bits = basis[pivot]
            value ^= vector
            combination ^= bits
    difference = signature ^ baseline
    while difference:
        vector, bits = basis[difference.bit_length() - 1]
        for bit in range(32):
            if bits & (1 << bit):
                page[patch + bit // 8] ^= 1 << (bit % 8)
        difference ^= vector
    assert crc32(page[start:end]) == signature


def cartridge(case):
    count, mapper, ram = CASES[case]
    page = bytearray(0x4000)
    page[0x100:0x104] = bytes.fromhex('00 c3 50 01')  # NOP, JP $0150
    if case == 'mbc1m':
        # Identical subheaders are the multicart signature. No boot ROM is used.
        page[0x104:0x106] = bytes.fromhex('ce ed')
    page[0x134:0x13d] = b'BANK TEST'
    page[0x147:0x14a] = bytes((mapper, max(count.bit_length() - 2, 0), ram))
    if case in ('nt_new', 'nt_new_small', 'bbd'):
        page[0x143] = 0x80
    page[0x14d] = (-sum(page[0x134:0x14d]) - 25) & 255
    code = bytearray.fromhex('f3 31 fe df')  # DI, LD SP,$DFFE

    def store(address, value):
        code.extend((0x3e, value, 0xea, address & 255, address >> 8))

    def probe(address, result):
        code.extend((0xfa, address & 255, address >> 8, 0xea, result, 0xc0))

    if case == 'nt_new':
        match_signature(page, 0x100, 0x150, 0x104, 0x0c5047ee)
        store(0x2000, 9)
        probe(0x4300, 0)
        store(0x7000, 0xaa)
        store(0x0000, 0x0a)
        store(0x1400, 0x55)
        store(0x2800, 56)
        store(0x2400, 29)
        store(0xa000, 0x5a)
        store(0xa200, 0xbc)
        store(0xc006, 0)
    elif case == 'nt_new_small':
        match_signature(page, 0x100, 0x150, 0x104, 0x0c5047ee)
        store(0xff40, 0)
        store(0xff4f, 1)
        store(0x8300, 0xb7)  # A bad ROM mapping would read this VRAM byte.
        store(0x1400, 0x55)
        probe(0x0300, 0)
    elif case == 'bbd':
        match_signature(page, 0x184, 0x1b4, 0x184, 0xc7d8c1df)
        store(0x2000, 9)
        store(0x2001, 4)
        probe(0x4300, 0)
        store(0x2080, 5)
        probe(0x4300, 1)
        store(0x2001, 5)
        store(0x2100, 0x29)
        code.extend(bytes.fromhex('c3 b5 01'))  # JP over the synthetic secondary logo.
        code.extend(bytes(0x1b5 - 0x150 - len(code)))
    elif case == 'mbc1':
        store(0x0000, 0x0a)
        store(0x4000, 1)
        store(0x2000, 0)
        probe(0x4300, 0)
        store(0x6000, 1)
        store(0x4000, 1)
        store(0xa000, 0x5a)
        store(0x2000, 3)
    elif case == 'mbc1m':
        store(0x4000, 1)
        store(0x2000, 0x10)
        probe(0x4300, 0)
        store(0x6000, 1)
    elif case == 'mbc2':
        store(0x0000, 0x0a)
        store(0x0100, 2)
        probe(0x4300, 0)
        store(0xa000, 0xbc)
        store(0xa200, 0xab)
        store(0x2100, 0)
    else:
        store(0xa000, 0x35)
        probe(0xa000, 0)
        store(0x0000, 0x0a)  # The pre-fix mapper needed this for the fixture state.
        store(0xa000, 0xbc)
        store(0xa200, 0xab)

    # Re-read banks after state load without overwriting any mapper registers.
    loop = len(code)

    addresses = [(0x4300, 2), (0xa000, 3), (0xa200, 4)]
    if case != 'bbd':
        addresses.insert(0, (0x6300 if case.startswith('nt_new') else 0x0300, 1))
    for address, result in addresses:
        probe(address, result)
    store(0xc005, 0x7e)
    if case in ('mbc1', 'mbc1m', 'nt_new'):
        # Keep all pre-fix instruction addresses through this loop's tail.
        # Select button keys and wait here until the host presses A.
        code.extend(bytes.fromhex('3e 10 e0 00 f0 00 e6 01'))
        code.extend((0x20, (loop - len(code) - 2) & 255))
        code.extend(bytes.fromhex('fa 06 c0 b7'))  # Only write once.
        code.extend((0x20, (loop - len(code) - 2) & 255))
        store(0xc006, 1)
        if case == 'mbc1m':
            store(0x4000, 1)
        elif case == 'nt_new':
            store(0x3000, 0)  # Keep the low eight bits of the preceding 16 KiB write.
        else:
            store(0x2000, 4)
    code.extend((0x18, (loop - len(code) - 2) & 255))
    if case == 'bbd':
        code[0x184 - 0x150:0x1b4 - 0x150] = page[0x184:0x1b4]
    page[0x150:0x150 + len(code)] = code
    rom = bytearray(page * count)
    for bank in range(count):
        if case.startswith('nt_new'):
            rom[0x4000 * bank + 0x300] = bank * 2
            rom[0x4000 * bank + 0x2300] = bank * 2 + 1
        else:
            rom[0x4000 * bank + 0x300] = bank
    return rom


if __name__ == '__main__':
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    for case in CASES:
        (out / f'{case}.gb').write_bytes(cartridge(case))
