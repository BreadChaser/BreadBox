"""Box-art presets (tools/presets/cover_presets.py) and its `cover-presets` data-pack section: the analyzer, the
deterministic .bbcp pack/read round-trip, each kind of corruption the checker refuses, and the build.py + validate.py
end-to-end with --cover-presets (and the byte-identical build without it).

  python3 -I tests/datapack/cover_presets.py <work directory>
"""
import hashlib
import importlib.util
import os
import re
import shutil
import struct
import subprocess
import sys
import zlib

repo = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
work = sys.argv[1]
os.makedirs(work, exist_ok=True)


def load(name, rel):
    spec = importlib.util.spec_from_file_location(name, os.path.join(repo, rel))
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


cover_presets = load('cover_presets', 'tools/presets/cover_presets.py')
validate = load('validate', 'tools/datapack/validate.py')
BUILD = os.path.join(repo, 'tools/datapack/build.py')
COVER_PRESETS = os.path.join(repo, 'tools/presets/cover_presets.py')
failures = []


def check(cond, what):
    if not cond:
        failures.append(what)
        print('FAIL ' + what)


def read(p):
    with open(p, 'rb') as f:
        return f.read()


def write(p, data):
    with open(p, 'wb') as f:
        f.write(data)


def sha(b):
    return hashlib.sha256(b).hexdigest()


def fresh(name):
    p = os.path.join(work, name)
    if os.path.exists(p):
        shutil.rmtree(p)
    os.makedirs(p)
    return p


# ------------------------------------------------------------ PNG fixtures (8-bit RGBA, decodable by the stdlib reader)

def write_png(path, w, h, rgba):
    def chunk(t, d):
        c = struct.pack('>I', len(d)) + t + d
        return c + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    raw = b''.join(b'\x00' + bytes(rgba[y * w * 4:(y + 1) * w * 4]) for y in range(h))
    ihdr = struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)
    png = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', ihdr) + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b'')
    write(path, png)


def cover_rgba(w=200, h=280):
    rgba = bytearray(w * h * 4)
    for y in range(h):
        for x in range(w):
            i = (y * w + x) * 4
            if x < 30 or x >= w - 30 or y < 30 or y >= h - 30:
                rgba[i:i + 4] = bytes((250, 250, 250, 255))
            else:
                rgba[i:i + 4] = bytes((30, 60, 200, 255))
    for y in range(90, 150):
        for x in range(70, 130):
            i = (y * w + x) * 4
            rgba[i:i + 4] = bytes((220, 30, 30, 255))
    return w, h, bytes(rgba)


def logo_rgba(w=200, h=80):
    rgba = bytearray(w * h * 4)
    for y in range(h):
        for x in range(w):
            i = (y * w + x) * 4
            if 60 <= x < 140 and 20 <= y < 60:
                rgba[i:i + 4] = bytes((20, 20, 20, 255))
            else:
                rgba[i:i + 4] = bytes((0, 0, 0, 0))
    return w, h, bytes(rgba)


# ------------------------------------------------------------ the analyzer and the .bbcp round trip

def rec(key, cl=0, ct=0, cr=1000, cb=1000, ll=0, lt=0, lr=0, lb=0, bg=0, fg=0, edge=0, flags=1):
    return struct.pack('<Q12H', key, cl, ct, cr, cb, ll, lt, lr, lb, bg, fg, edge, flags)


def raw_bbcp(records):
    header = struct.pack('<4sIII', b'BBCP', 1, len(records), 0)
    data = b''.join(records)
    crc = zlib.crc32(data, zlib.crc32(header)) & 0xffffffff
    return header + struct.pack('<I', crc) + data


check(cover_presets.self_test(), 'cover_presets self-test')

w, h, rgba = cover_rgba()
lw, lh, lrgba = logo_rgba()
rec1 = cover_presets.make_record('ps1', 'Alpha Test', rgba, w, h, lrgba, lw, lh)
rec2 = cover_presets.make_record('ps1', 'Beta Test', rgba, w, h)
key1, key2 = struct.unpack('<Q', rec1[:8])[0], struct.unpack('<Q', rec2[:8])[0]
check(len(rec1) == 32 and len(rec2) == 32, 'a record is 32 bytes')
check(key1 != key2, 'two games get two keys')

# flags: crop found, logo found, logo is dark ink
f1 = struct.unpack_from('<H', rec1, 30)[0]
check(f1 & cover_presets.F_HAS_CROP, 'the bordered cover has a crop rect')
check(f1 & cover_presets.F_HAS_LOGO, 'the logo has ink bounds')
check(f1 & cover_presets.F_LOGO_DARK, 'the dark logo is marked dark')
check(not (f1 & cover_presets.F_RESERVED), 'no reserved flag bits set')

packed = cover_presets.pack_records(sorted([rec1, rec2], key=lambda r: struct.unpack('<Q', r[:8])[0]))
packed2 = cover_presets.pack_stream(rec2 + rec1)   # unsorted input stream is sorted inside pack
check(packed == packed2, 'pack sorts the record stream, same inputs give the same bytes')
check(packed == cover_presets.pack_stream(rec1 + rec2), 'deterministic pack')
records = cover_presets.parse_bbcp(packed)
check(len(records) == 2 and records[0][0] < records[1][0], 'records read back sorted by key')
check(all(cover_presets.check_record(r) == [] for r in records), 'round-tripped records are valid')

# ------------------------------------------------------------ every kind of corruption the checker refuses

def expect_bad(data, word, what):
    try:
        cover_presets.parse_bbcp(data)
        check(False, what + ': parse_bbcp accepted it')
    except cover_presets.BadPack as e:
        check(word in str(e), '%s: wanted %r, got %r' % (what, word, str(e)))


good = packed
bad = bytearray(good)
bad[16] ^= 1
expect_bad(bytes(bad), 'checksum', 'a corrupt CRC')
# a flipped colour byte inside a record (not the key, so the sort order is untouched) is a checksum mismatch
bad = bytearray(good)
bad[cover_presets.BBCP_HEADER + cover_presets.BBCP_CRC + 24] ^= 0xFF
expect_bad(bytes(bad), 'checksum', 'a corrupt record colour byte')
expect_bad(raw_bbcp([rec(200), rec(100)]), 'strictly ascending', 'keys out of order')
expect_bad(raw_bbcp([rec(100), rec(100)]), 'strictly ascending', 'duplicate keys')
bad = bytearray(good)
bad[0] ^= 1
expect_bad(bytes(bad), 'not a BBCP', 'a wrong magic')
bad = bytearray(good)
struct.pack_into('<I', bad, 4, 2)
expect_bad(bytes(bad), 'format 2', 'a wrong format')

# out-of-range and inverted crop rects (checked at the record level, by validate)
check(cover_presets.check_record((1, 2000, 0, 1000, 1000, 0, 0, 0, 0, 0, 0, 0, 1)) != [], 'a crop coordinate over 1000')
check(cover_presets.check_record((1, 900, 0, 100, 1000, 0, 0, 0, 0, 0, 0, 0, 1)) != [], 'an inverted crop rect')
check(cover_presets.check_record((1, 0, 0, 1000, 1000, 0, 0, 0, 0, 0, 0, 0, 1 << 4)) != [], 'a reserved flag bit set')

# the 1 MiB cap: a header that claims enough records to exceed it (checksum kept true so the cap check runs)
big = struct.pack('<4sIII', b'BBCP', 1, 32768, 0)
big += struct.pack('<I', zlib.crc32(b'\x00' * (32768 * 32), zlib.crc32(big)) & 0xffffffff) + b'\x00' * (32768 * 32)
expect_bad(big, 'over the 1 MiB cap', 'a pack over the cap')
check(len(big) > cover_presets.BBCP_CAP, 'the oversized fixture really is over the cap')

# ------------------------------------------------------------ build.py + validate.py end-to-end

fixture = fresh('fixture')
cover1 = os.path.join(fixture, 'alpha.png')
cover2 = os.path.join(fixture, 'beta.png')
write_png(cover1, w, h, rgba)
write_png(cover2, w, h, rgba)
logo_dir = fresh('logos')
write_png(os.path.join(logo_dir, 'alpha.png'), lw, lh, lrgba)

r = subprocess.run([sys.executable, '-I', COVER_PRESETS, 'analyze', '--system', 'ps1', '--logo-dir', logo_dir,
                    '--out', os.path.join(fixture, 'records.bin'), '--dir', fixture], capture_output=True, text=True)
check(r.returncode == 0, 'analyze runs: ' + r.stderr)
r = subprocess.run([sys.executable, '-I', COVER_PRESETS, 'pack', '--out', os.path.join(fixture, 'out.bbcp'),
                    os.path.join(fixture, 'records.bin')], capture_output=True, text=True)
check(r.returncode == 0, 'pack runs: ' + r.stderr)
bbcp = read(os.path.join(fixture, 'out.bbcp'))
check(cover_presets.parse_bbcp(bbcp) is not None, 'the packed file parses')

pack = fresh('pack')
r = subprocess.run([sys.executable, '-I', BUILD, '--out', pack, '--pack', '9', '--date', '2026-12-20',
                    '--only', 'cover-presets', '--cover-presets', os.path.join(fixture, 'out.bbcp')],
                   capture_output=True, text=True)
check(r.returncode == 0, 'build with --cover-presets: ' + r.stderr + r.stdout)
check(validate.validate(pack) == [], 'a cover-presets pack validates: %s' % validate.validate(pack))
check(read(os.path.join(pack, 'cover-presets.bbcp')) == bbcp, 'the section file is byte for byte the preset input')
m = validate.parse_manifest(read(os.path.join(pack, 'manifest.json')))
check([s['name'] for s in m['sections']] == ['cover-presets'], 'the cover-presets section is present')

# a bad cover-presets section is refused through the real validator
def patch(folder, new_bytes):
    old = read(os.path.join(folder, 'cover-presets.bbcp'))
    write(os.path.join(folder, 'cover-presets.bbcp'), new_bytes)
    text = read(os.path.join(folder, 'manifest.json')).decode()
    text = text.replace(sha(old), sha(new_bytes))
    text = re.sub(r'("size":)%d(,"sha256":"%s")' % (len(old), sha(new_bytes)), r'\g<1>%d\2' % len(new_bytes), text)
    write(os.path.join(folder, 'manifest.json'), text.encode())


def expect_pack_reject(name, new_bytes, word):
    d = os.path.join(work, name)
    if os.path.exists(d):
        shutil.rmtree(d)
    shutil.copytree(pack, d)
    patch(d, new_bytes)
    problems = validate.validate(d)
    check(bool(problems) and any(word in p for p in problems),
          '%s: wanted a problem naming %r, got %s' % (name, word, problems))
    shutil.rmtree(d)


bad = bytearray(bbcp)
bad[16] ^= 1
expect_pack_reject('d-crc', bytes(bad), 'checksum')
bad = bytearray(bbcp)
bad[cover_presets.BBCP_HEADER + cover_presets.BBCP_CRC + 24] ^= 0xFF
expect_pack_reject('d-color', bytes(bad), 'checksum')
bad = bytearray(bbcp)
struct.pack_into('<I', bad, 4, 2)
expect_pack_reject('d-fmt', bytes(bad), 'format 2')
expect_pack_reject('d-unsorted', raw_bbcp([rec(200), rec(100)]), 'strictly ascending')

# the builder refuses an input over the cap
over = fresh('over')
write(os.path.join(over, 'x.bbcp'), b'\x00' * ((1 << 20) + 1))
r = subprocess.run([sys.executable, '-I', BUILD, '--out', fresh('over-out'), '--pack', '9', '--date', '2026-12-20',
                    '--only', 'cover-presets', '--cover-presets', os.path.join(over, 'x.bbcp')],
                   capture_output=True, text=True)
check(r.returncode != 0, 'builder refuses a cover-presets input larger than its cap')

# --only cover-presets without the flag is refused
r = subprocess.run([sys.executable, '-I', BUILD, '--out', fresh('nofile'), '--pack', '9', '--date', '2026-12-20',
                    '--only', 'cover-presets'], capture_output=True, text=True)
check(r.returncode != 0, '--only cover-presets without --cover-presets is refused')

# ------------------------------------------------------------ the build is byte-identical without --cover-presets

a, b = fresh('no-preset-a'), fresh('no-preset-b')
r = subprocess.run([sys.executable, '-I', BUILD, '--out', a, '--pack', '9', '--date', '2026-12-20',
                    '--builtin'], capture_output=True, text=True)
check(r.returncode == 0, 'a builtin pack still builds: ' + r.stderr)
subprocess.run([sys.executable, '-I', BUILD, '--out', b, '--pack', '9', '--date', '2026-12-20', '--builtin'],
               capture_output=True, text=True)
check(sorted(os.listdir(a)) == sorted(os.listdir(b)) and all(read(os.path.join(a, f)) == read(os.path.join(b, f))
      for f in os.listdir(a)), 'the same inputs (no cover-presets) give the same bytes')

print('cover-presets checks: %d failed' % len(failures))
sys.exit(1 if failures else 0)
