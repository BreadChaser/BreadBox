"""Write BBCH files with valid headers for the card reader's boundary tests."""
from pathlib import Path
import struct
import sys
import zlib


def fixture(name, blocks, entries, disk_size=0, compressed_limit=0):
    data = bytearray()
    lines = []
    first = 0
    table_len = 8 + 20 * len(blocks)
    for raw, count in blocks:
        packed = zlib.compress(raw)
        if compressed_limit:
            packed += bytes(compressed_limit - len(packed))
        lines.append(struct.pack('<5I', table_len + len(data), len(packed), len(raw),
                                 zlib.crc32(raw), first))
        data.extend(packed)
        first += count
    table = struct.pack('<I', len(blocks)) + b''.join(lines)
    payload = struct.pack('<I', zlib.crc32(table)) + table + data
    size = disk_size or 44 + len(payload)
    header = struct.pack('<4s6I', b'BBCH', 3, 4, 1, 32, 44, size)
    with (out / f'{name}.bbc').open('wb') as f:
        f.write(header + struct.pack('<I', zlib.crc32(header)))
        f.write(struct.pack('<4sII', b'\xde\xad\xbe\xef', 0, entries))
        f.write(payload)
        f.truncate(size)


out = Path(sys.argv[1])
good = b'c\tFrom previous\t80000004 0001\n'
fixture('previous', [(good, 1)], 1)
fixture('short-row', [(b'c\n', 1)], 1)
fixture('zero-row', [(b'c\tA\t80\x0000004 0001\n', 1)], 1)
fixture('over-file', [(good, 1)], 1, (4 << 20) + 1)
fixture('over-block', [(good, 1)], 1, compressed_limit=65601)
tiny = b'c\tA\t0\n'
fixture('over-entries', [(tiny * 8192, 8192)] * 4 + [(tiny, 1)], 32769)
