"""Generate immutable numbered fixture files and a little card filesystem."""
import hashlib
import json
from pathlib import Path
import shutil
import struct
import sys
import zlib


def cheat(text=b'c\tWorking code\t00000000 0000\n', key=b'ABCD', *, broken_table=False, broken_crc=False,
          extra_key=None, bad_zlib=False):
    packed = zlib.compress(text)
    if bad_zlib:
        packed = b'bad zlib'
    table = struct.pack('<6I', 1, 28, len(packed), len(text), zlib.crc32(text) ^ broken_crc, 0)
    table = struct.pack('<I', zlib.crc32(table) ^ broken_table) + table
    keys = [key] if extra_key is None else [key, extra_key]
    records = b''.join(k + struct.pack('<II', 0, 1) for k in keys)
    data = 32 + len(records)
    head = struct.pack('<4s6I', b'BBCH', 3, len(key), len(keys), 32, data,
                       data + len(table) + len(packed))
    return head + struct.pack('<I', zlib.crc32(head)) + records + table + packed


def settings(version, name='r4.ini', data=None, end=b'END\n'):
    if data is None:
        data = (builtin / name).read_bytes()
    version = f'{version}\n'.encode()
    fields = [(b'VERSION', version), (name.encode(), data)]
    return b'PSX3D-PRESETS 1\n' + b''.join(n + b' ' + str(len(v)).encode() + b'\n' + v for n, v in fields) + end


def pack(n, sections=(), *, app_min=0, builtin=False, mutate=None):
    target = dest / 'server' / str(n)
    target.mkdir(parents=True)
    manifest = {'format': 1, 'pack': n, 'date': '2026-12-01', 'app_min': app_min,
                'builtin': builtin, 'sections': []}
    for name, fmt, fname, body, extra in sections:
        item = {'name': name, 'format': fmt, 'size': len(body), 'sha256': hashlib.sha256(body).hexdigest(),
                'file': fname, **extra}
        if mutate:
            body = mutate(body)
        (target / fname).write_bytes(body)
        manifest['sections'].append(item)
    (target / 'manifest.json').write_text(json.dumps(manifest))


def gba(data):
    return ('cheats-gba', 3, 'gba.bbc', data, {})


def prefs(data, version, schema=1):
    defaults = int(next(row.split('=')[1] for row in (builtin / 'defaults.ini').read_text().splitlines()
                        if row.startswith('defaults_version')))
    return ('game-settings', 1, 'settings.pack', data, {'version': version, 'schema': schema, 'defaults': defaults})


src, dest = map(Path, sys.argv[1:])
builtin = src / 'assets/romfs/presets'
shutil.copytree(builtin, dest / 'romfs:/presets')
(dest / 'romfs:/cheats').mkdir()
(dest / 'romfs:/cheats/gba.bbc').write_bytes(cheat(b'c\tBuilt in\t00000000 0000\n'))
(dest / 'sliced.bbc').write_bytes(cheat(extra_key=b'ABCE'))
(dest / 'sdmc:/3ds/BreadBox').mkdir(parents=True)
baseline = int((builtin / 'VERSION').read_text())
valid = cheat()
pack(1, (gba(valid), prefs(settings(baseline + 1), baseline + 1)))
pack(2, (gba(valid), prefs(settings(baseline + 1), baseline + 1)))
pack(3, (gba(valid),), app_min=33333)
changed = cheat(b'c\tChanged download\t00000000 0004\n')
pack(4, (gba(changed),), mutate=lambda b: b[:-1] + bytes([b[-1] ^ 1]))
pack(5, (gba(changed),), mutate=lambda b: b[:-1])
pack(6, (gba(changed),), mutate=lambda b: b + b'!')
pack(7, (gba(cheat(broken_table=True)),))
pack(8, (gba(cheat(broken_crc=True)),))
pack(9, (gba(cheat(b'c\tBad\tbroken\0code\n')),))
pack(10, (gba(cheat(extra_key=b'ABCD')),))
pack(11, (gba(cheat(bad_zlib=True)),))
pack(12, (gba(cheat(b'p\tWrong core\t00000000 0000\n')),))
pack(13, (prefs(settings(baseline + 1, '../outside.ini', b'text'), baseline + 1),))
pack(14, (prefs(settings(baseline + 2), baseline + 1),))
pack(15, (prefs(settings(baseline + 2, data=b'[bad-section]\n'), baseline + 2),))
pack(16, (prefs(settings(baseline + 2, end=b'END\nextra'), baseline + 2),))
pack(17, (('cheats-gba', 4, 'gba.bbc', b'new format', {}), prefs(settings(baseline + 1), baseline + 1, schema=2),
          ('future-data', 1, 'future.txt', b'future', {})))
pack(18, builtin=True)
pack(19, (gba(cheat(b'c\tChanged code\t00000000 0001\n')), prefs(settings(baseline + 3), baseline + 3)))
pack(20, (gba(valid), prefs(settings(baseline + 4), baseline + 4)))
pack(21, (gba(valid),))
pack(22, (gba(cheat(b'c\tNew code\t00000000 0002\n')),))
pack(23, (gba(cheat(b'c\tAnother code\t00000000 0003\n')),))

nes_key = struct.pack(">IIIHBB", 0x12345678, 16384, 0, 0, 0, 0)
def nes_pack(n, data, filename='cheats-nes.bbc'):
    pack(n, (('cheats-nes', 3, filename, data, {}),))

nes_pack(24, cheat(b'r\tMapped work RAM\t0003:0A\n', nes_key))
nes_pack(25, cheat(b'r\tBattery write\t6003:0A\n', nes_key))
nes_pack(26, cheat(b'n\tGame Genie\tSXIOPO\n', nes_key), 'nes.bbc')
