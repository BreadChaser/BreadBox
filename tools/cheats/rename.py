#!/usr/bin/env python3
"""Re-write packed cheat files with the current name cleanup and tools/cheats/name-fixes.tsv, without the upstream checkout.

  python3 -I tools/cheats/rename.py <directory with ps1.bbc gba.bbc gb.bbc> <output directory>
The result is what pack.py writes from the same upstream commit (same entries and order, only names differ)."""
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pack


def read_db(path):
    d = open(path, 'rb').read()
    magic, ver, keylen, n, io, do, total = struct.unpack_from('<4sIIIIII', d, 0)
    assert magic == b'BBCH' and ver == 3
    records = []
    for i in range(n):
        r = d[io + i * (keylen + 8):io + (i + 1) * (keylen + 8)]
        key = r[:keylen].rstrip(b'\0') if keylen != 4 else r[:4]
        off, count = struct.unpack_from('<2I', r, keylen)
        gt = do + off
        crc, nb = struct.unpack_from('<2I', d, gt)
        entries = []
        for b in range(nb):
            o, pk, tx, tc, first = struct.unpack_from('<5I', d, gt + 8 + b * 20)
            for line in zlib.decompress(d[do + o:do + o + pk]).decode('utf-8').split('\n'):
                p = line.split('\t')
                if len(p) == 3:
                    entries.append((p[0], p[1], p[2]))
        assert len(entries) == count
        records.append((key, entries))
    return keylen, records


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    src, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    for name in ('ps1', 'gba', 'gb'):
        keylen, records = read_db(os.path.join(src, name + '.bbc'))
        print(name, pack.write_db(os.path.join(out, name + '.bbc'), keylen, records, name), 'bytes')


if __name__ == '__main__':
    main()
