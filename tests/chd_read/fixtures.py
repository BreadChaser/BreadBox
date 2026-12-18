#!/usr/bin/env python3
"""Build synthetic damaged CHDs and exercise them through the production readers."""
from pathlib import Path
import struct
import subprocess
import sys
import zlib

ROOT = Path(__file__).resolve().parents[2]
HUNK = 2448 * 2


def truncated(path):
    # Three logical hunks: the second points beyond EOF, the third is still readable.
    header = bytearray(124)
    header[:8] = b'MComprHD'
    struct.pack_into('>II', header, 8, 124, 5)
    struct.pack_into('>QQQII', header, 32, HUNK * 3, 124, 0, HUNK, 2448)
    raw = header + struct.pack('>III', 1, 4, 2)
    path.write_bytes(raw + bytes(HUNK - len(raw)) + b'1' * HUNK + b'3' * HUNK +
                     bytes(HUNK) + b'2' * HUNK)
    with path.open('r+b') as image:
        image.truncate(HUNK * 3)


def compressed(path):
    # v4 has an explicit map, so only the compressed hunk (not the map) is corrupt.
    header = bytearray(108)
    header[:8] = b'MComprHD'
    struct.pack_into('>IIIIIQQI', header, 8, 108, 4, 0, 1, 3, HUNK * 3, 0, HUNK)
    blocks = []
    for byte in (b'1', b'2', b'3'):
        codec = zlib.compressobj(wbits=-15)
        blocks.append(codec.compress(byte * HUNK) + codec.flush())
    # Deflate BTYPE=3 is reserved and must be rejected by the real decoder.
    blocks[1] = b'\x07' * len(blocks[1])
    offset = len(header) + 16 * 4
    entries = []
    for block in blocks:
        size = len(block)
        entries.append(struct.pack('>QIHBB', offset, 0, size & 65535, size >> 16, 0x11))
        offset += size
    path.write_bytes(header + b''.join(entries) + b'EndOfListCookie\0' + b''.join(blocks))


def converted(path):
    # A real single-hunk CHD. Its old descriptor still names the deleted BIN.
    header = bytearray(124)
    header[:8] = b'MComprHD'
    struct.pack_into('>II', header, 8, 124, 5)
    struct.pack_into('>QQQII', header, 32, HUNK, 124, 2 * HUNK, HUNK, 2448)
    data = header + struct.pack('>I', 1)
    metadata = b'TRACK:1 TYPE:MODE2_RAW SUBTYPE:NONE FRAMES:2\0'
    path.write_bytes(data + bytes(HUNK - len(data)) + b'K' * HUNK +
                     struct.pack('>4sIQ', b'CHTR', len(metadata), 0) + metadata)
    path.with_suffix('.cue').write_text(
        'FILE "pre-conversion.bin" BINARY\n'
        '  TRACK 01 MODE2/2352\n'
        '    INDEX 01 00:00:00\n'
    )


def main():
    tmp = Path(sys.argv[1])
    flags = sys.argv[2:]
    chdr = ROOT / 'core/deps/libchdr'
    names = ('bitstream', 'cdrom', 'chd', 'codec_cdfl', 'codec_cdlz', 'codec_cdzl',
             'codec_cdzs', 'codec_flac', 'codec_huff', 'codec_lzma', 'codec_zlib',
             'codec_zstd', 'flac', 'huffman')
    sources = [chdr / 'src' / f'libchdr_{name}.c' for name in names]
    sources += [chdr / 'deps/lzma-26.02/src/LzmaDec.c', chdr / 'deps/zstd-1.5.7/zstddeclib.c']
    # Match the target's miniz decoder and disabled per-hunk CRC checks. The test
    # rejects an invalid compressed stream, independent of optional CRC checks.
    sources += [chdr / 'deps/miniz-3.1.2/miniz.c']
    flags += ['-DUSE_MINIZ', '-DMINIZ_NO_STDIO', '-DMINIZ_NO_ARCHIVE_APIS',
              '-DMINIZ_NO_DEFLATE_APIS', '-DVERIFY_BLOCK_CRC=0', '-DWANT_RAW_DATA_SECTOR=0',
              '-include', str(chdr / 'include/libchdr/chdconfig.h'), '-DUSE_LIBRETRO_VFS',
              '-I' + str(chdr / 'deps/miniz-3.1.2'),
              '-I' + str(chdr / 'deps/lzma-26.02/include')]
    common = ROOT / 'core/deps/libretro-common'
    sources += [common / (name + '.c') for name in
                ('compat/compat_strl', 'compat/compat_posix_string', 'compat/fopen_utf8',
                 'encodings/encoding_utf', 'file/file_path', 'file/file_path_io', 'file/retro_dirent',
                 'streams/file_stream', 'streams/file_stream_transforms', 'string/stdstring',
                 'string/rstrtod', 'time/rtime', 'vfs/vfs_implementation')]
    objects = []
    for i, source in enumerate(sources):
        obj = tmp / f'chd-{i}.o'
        subprocess.run(['cc', *flags, '-w', '-c', str(source), '-o', str(obj)], check=True)
        objects.append(str(obj))
    exe = tmp / 'fixtures'
    controller = ROOT / 'core/libpcsxcore/cdrom.c'
    subprocess.run(['cc', *flags, str(ROOT / 'tests/chd_read/check.c'), str(controller), *objects,
                    '-Wl,--gc-sections', '-lm', '-o', str(exe)], check=True)
    truncated(tmp / 'truncated.chd')
    compressed(tmp / 'corrupt.chd')
    subprocess.run([str(exe), str(tmp / 'truncated.chd'), str(tmp / 'corrupt.chd')], check=True)
    cue_exe = tmp / 'cue-sidecar'
    subprocess.run(['cc', *flags, str(ROOT / 'tests/cue_tracks/check.c'), *objects,
                    '-Wl,--gc-sections', '-lm', '-o', str(cue_exe)], check=True)
    converted(tmp / 'converted.chd')
    subprocess.run([str(cue_exe), str(tmp / 'converted.chd')], check=True)


if __name__ == '__main__':
    main()
