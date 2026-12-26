#!/usr/bin/env python3
"""Check a data pack folder (docs/data-pack.md): the manifest, then every file it names.

    python3 -I tools/datapack/validate.py PACK_DIR [--newer-than N]

Exit status 1 and one line per problem when anything is wrong. The data pack reader in the app is checked against
the same manifest vectors. The producer also checks unknown keys and expects the app's current section formats.
"""
from functools import lru_cache
import hashlib
import os
from pathlib import Path
import re
import shlex
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import zlib
from datetime import date

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / 'tools/cheats'))
sys.path.insert(0, str(REPO / 'tools/presets'))
import nes_catalog
import cover_presets

MANIFEST_MAX = 4096
SECTIONS_MAX = 8
SECTION_CAP = {'cheats-ps1': 4 << 20, 'cheats-gba': 4 << 20, 'cheats-gb': 4 << 20,
               'cheats-nes': 1 << 20, 'game-settings': 512 << 10, 'cover-presets': 1 << 20}
OTHER_CAP = 1 << 20
PACK_TOTAL_MAX = 8 << 20
CHEAT_FORMAT = 3                      # BBCH version, app/ui/bb_cheatdb.c
CHEAT_TYPES = {'cheats-ps1': 'p', 'cheats-gba': 'c', 'cheats-gb': 'gn', 'cheats-nes': 'nr'}
CHEAT_KEY_MAX = 128                   # BB_CHEATDB_MAX_KEY
CHEAT_BLOCK_MAX = 64 << 10            # BB_CHEATDB_MAX_BLOCK
CHEAT_BLOCKS_MAX = 4096               # BB_CHEATDB_MAX_BLOCKS
CHEAT_DESC_MAX = 255
SETTINGS_FORMAT = 1                   # "PSX3D-PRESETS 1" archive, app/services/datapack_files.c
COVER_PRESETS_FORMAT = 1              # "BBCP" box-art presets, tools/presets/cover_presets.py
SETTINGS_FILES_MAX = 256
SETTINGS_FILE_MAX = 512 * 255
SETTINGS_VERSION_FILE = 'VERSION'

TOP_KEYS = ('format', 'pack', 'date', 'app_min', 'builtin', 'sections')
SECTION_KEYS = ('name', 'format', 'size', 'sha256', 'file', 'version', 'schema', 'defaults')
SECTION_REQUIRED = ('name', 'format', 'size', 'sha256', 'file')
SETTINGS_ONLY = ('version', 'schema', 'defaults')
NAME_RE = re.compile(r'^[a-z0-9]+(-[a-z0-9]+)*$')
FILE_RE = re.compile(r'^[a-z0-9][a-z0-9._-]*$')


class Bad(Exception):
    pass


# ---------------------------------------------------------------- manifest reader
class Reader:
    def __init__(self, text):
        self.s, self.i = text, 0

    def ws(self):
        while self.i < len(self.s) and self.s[self.i] in ' \t\r\n':
            self.i += 1

    def eat(self, ch):
        self.ws()
        if self.i >= len(self.s) or self.s[self.i] != ch:
            raise Bad('manifest: expected %r at byte %d' % (ch, self.i))
        self.i += 1

    def peek(self):
        self.ws()
        return self.s[self.i] if self.i < len(self.s) else ''

    def string(self, limit):
        self.eat('"')
        start = self.i
        while self.i < len(self.s) and self.s[self.i] != '"':
            c = self.s[self.i]
            if c == '\\' or not ' ' <= c <= '~':
                raise Bad('manifest: character not allowed in a string at byte %d' % self.i)
            self.i += 1
        if self.i >= len(self.s):
            raise Bad('manifest: string never ends')
        value = self.s[start:self.i]
        self.i += 1
        if len(value) > limit:
            raise Bad('manifest: string longer than %d' % limit)
        return value

    def number(self):
        self.ws()
        start = self.i
        while self.i < len(self.s) and self.s[self.i].isdigit() and self.s[self.i] in '0123456789':
            self.i += 1
        if self.i == start or self.i - start > 9 or (self.i - start > 1 and self.s[start] == '0'):
            raise Bad('manifest: number expected (up to 9 digits) at byte %d' % start)
        return int(self.s[start:self.i])

    def word(self, w):
        self.ws()
        if not self.s.startswith(w, self.i):
            raise Bad('manifest: expected %s at byte %d' % (w, self.i))
        self.i += len(w)

    def value(self):
        c = self.peek()
        if c == '"':
            return self.string(80)
        if c and c in 'tf':
            self.word('true' if c == 't' else 'false')
            return c == 't'
        return self.number()

    def object(self, allowed, nested=None):
        """-> dict; every key once, only the allowed ones. `nested` names the one key whose value is a list of objects."""
        self.eat('{')
        out = {}
        while True:
            key = self.string(31)
            if key not in allowed:
                raise Bad('manifest: unknown key %r' % key)
            if key in out:
                raise Bad('manifest: key %r twice' % key)
            self.eat(':')
            if key == nested:
                out[key] = self.array()
            else:
                out[key] = self.value()
            c = self.peek()
            if c == ',':
                self.i += 1
                continue
            self.eat('}')
            return out

    def array(self):
        self.eat('[')
        items = []
        if self.peek() == ']':
            self.i += 1
            return items
        while True:
            items.append(self.object(SECTION_KEYS))
            if self.peek() == ',':
                self.i += 1
                continue
            self.eat(']')
            return items

    def document(self):
        obj = self.object(TOP_KEYS, 'sections')
        self.ws()
        if self.i != len(self.s):
            raise Bad('manifest: text after the closing brace')
        return obj


def parse_manifest(raw):
    """bytes -> checked manifest dict (raises Bad)."""
    if len(raw) > MANIFEST_MAX:
        raise Bad('manifest: %d bytes, the limit is %d' % (len(raw), MANIFEST_MAX))
    if b'\0' in raw:
        raise Bad('manifest: a zero byte')
    try:
        text = raw.decode('ascii')
    except UnicodeDecodeError:
        raise Bad('manifest: not ASCII')
    m = Reader(text).document()
    for k in TOP_KEYS:
        if k not in m:
            raise Bad('manifest: %r missing' % k)
    if type(m['format']) is not int or m['format'] != 1:
        raise Bad('manifest: format %r is not 1' % m['format'])
    if not isinstance(m['pack'], int) or isinstance(m['pack'], bool) or not 1 <= m['pack'] <= 999999:
        raise Bad('manifest: pack must be a number from 1 to 999999')
    if not isinstance(m['app_min'], int) or isinstance(m['app_min'], bool) or not 0 <= m['app_min'] <= 65535:
        raise Bad('manifest: app_min must be a number from 0 to 65535')
    if not isinstance(m['builtin'], bool):
        raise Bad('manifest: builtin must be true or false')
    d = m['date']
    if not isinstance(d, str) or not re.fullmatch(r'\d{4}-\d{2}-\d{2}', d):
        raise Bad('manifest: date must look like 2026-12-12')
    try:
        date.fromisoformat(d)
    except ValueError:
        raise Bad('manifest: %r is not a day' % d)
    secs = m['sections']
    if len(secs) > SECTIONS_MAX:
        raise Bad('manifest: more than %d sections' % SECTIONS_MAX)
    if m['builtin'] and secs:
        raise Bad('manifest: a builtin pack (the off switch) carries no sections')
    names, files = set(), set()
    for s in secs:
        for k in SECTION_REQUIRED:
            if k not in s:
                raise Bad('manifest: a section has no %r' % k)
        name, file = s['name'], s['file']
        if not isinstance(name, str) or not NAME_RE.match(name) or len(name) > 31:
            raise Bad('manifest: section name %r not allowed' % (name,))
        if name in names:
            raise Bad('manifest: section %s twice' % name)
        names.add(name)
        if not isinstance(file, str) or not FILE_RE.match(file) or len(file) > 63 or file == 'manifest.json' or '..' in file:
            raise Bad('manifest: file name %r not allowed (lower case letters, digits . _ - only, no path)' % (file,))
        if name == 'cheats-nes' and file != 'cheats-nes.bbc':
            raise Bad('cheats-nes: file name must be cheats-nes.bbc')
        if name == 'cover-presets' and file != 'cover-presets.bbcp':
            raise Bad('cover-presets: file name must be cover-presets.bbcp')
        if file in files:
            raise Bad('manifest: file %s used twice' % file)
        files.add(file)
        for k in ('format', 'size'):
            if not isinstance(s[k], int) or isinstance(s[k], bool) or s[k] < 1:
                raise Bad('%s: %s must be a positive number' % (name, k))
        if not isinstance(s['sha256'], str) or not re.fullmatch(r'[0-9a-f]{64}', s['sha256']):
            raise Bad('%s: sha256 must be 64 lower case hex digits' % name)
        if s['size'] > SECTION_CAP.get(name, OTHER_CAP):
            raise Bad('%s: size %d is over its cap %d' % (name, s['size'], SECTION_CAP.get(name, OTHER_CAP)))
        extra = [k for k in SETTINGS_ONLY if k in s]
        if name == 'game-settings':
            if len(extra) != 3 or any(not isinstance(s[k], int) or isinstance(s[k], bool) or not 1 <= s[k] <= 999999
                                      for k in SETTINGS_ONLY):
                raise Bad('game-settings: version, schema and defaults are required numbers from 1 to 999999')
        elif extra:
            raise Bad('%s: %s only belong to game-settings' % (name, ', '.join(extra)))
    if sum(s['size'] for s in secs) > PACK_TOTAL_MAX:
        raise Bad('manifest: sections add up to over %d bytes' % PACK_TOTAL_MAX)
    return m


# ---------------------------------------------------------------- cheat lists (BBCH 3)
def u32(b, off):
    return struct.unpack_from('<I', b, off)[0]


def check_cheats(data, name):
    """The reader's checks (app/ui/bb_cheatdb.c), run over the whole file in one pass, plus: keys strictly ascending, every
    block's text valid, every byte of the data used. Raises Bad."""
    types = CHEAT_TYPES[name]
    if len(data) < 32:
        raise Bad('%s: shorter than its header' % name)
    magic, ver, key, count, index, dat, size = struct.unpack_from('<4s6I', data, 0)
    if magic != b'BBCH' or ver != CHEAT_FORMAT:
        raise Bad('%s: not a BBCH version %d file' % (name, CHEAT_FORMAT))
    if zlib.crc32(data[:28]) & 0xFFFFFFFF != u32(data, 28):
        raise Bad('%s: header checksum wrong' % name)
    want_key = {'cheats-ps1': None, 'cheats-gba': 4, 'cheats-gb': 4, 'cheats-nes': nes_catalog.KEY.size}[name]
    if key < 4 or key > CHEAT_KEY_MAX or key % 4 or (want_key and key != want_key):
        raise Bad('%s: key length %d not allowed' % (name, key))
    if count < 1 or count > 1 << 20 or index != 32 or index + count * (key + 8) != dat or dat > size:
        raise Bad('%s: header fields disagree' % name)
    if size != len(data):
        raise Bad('%s: header says %d bytes, the file has %d' % (name, size, len(data)))
    span = size - dat
    used, tables, prev = [], {}, None
    for r in range(count):
        rec = index + r * (key + 8)
        k = data[rec:rec + key]
        if name == 'cheats-nes' and not nes_catalog.valid_layout(*nes_catalog.KEY.unpack(k)[1:]):
            raise Bad('%s: record %d: unsupported cartridge layout' % (name, r))
        if prev is not None and k <= prev:
            raise Bad('%s: record %d: keys are not strictly ascending' % (name, r))
        prev = k
        off, entries = struct.unpack_from('<2I', data, rec + key)
        if not 1 <= entries <= 32768 or off + 8 > span:
            raise Bad('%s: record %d: table outside the data or no entries or too many entries' % (name, r))
        if (off, entries) not in tables:
            tables[(off, entries)] = check_table(data, dat, span, off, entries, types, name, used)
    # no byte of the data is left unexplained
    used.sort()
    at = 0
    for a, b in used:
        if a > at:
            raise Bad('%s: %d unused bytes in the data at %d' % (name, a - at, at))
        at = max(at, b)
    if at != span:
        raise Bad('%s: %d unused bytes at the end of the data' % (name, span - at))


def check_table(data, dat, span, off, entries, types, name, used):
    base = dat + off
    n = u32(data, base + 4)
    if not 1 <= n <= CHEAT_BLOCKS_MAX or off + 8 + n * 20 > span:
        raise Bad('%s: table at %d: block count %d not allowed' % (name, off, n))
    if zlib.crc32(data[base + 4:base + 8 + n * 20]) & 0xFFFFFFFF != u32(data, base):
        raise Bad('%s: table at %d: checksum wrong' % (name, off))
    used.append((off, off + 8 + n * 20))
    blocks = [struct.unpack_from('<5I', data, base + 8 + i * 20) for i in range(n)]
    for i, (boff, packed, text, crc, first) in enumerate(blocks):
        nxt = blocks[i + 1][4] if i + 1 < n else entries
        if (i == 0 and first) or nxt <= first or nxt > entries:
            raise Bad('%s: table at %d: block %d entry numbers do not follow' % (name, off, i))
        if not text or text > CHEAT_BLOCK_MAX or not 1 <= packed <= CHEAT_BLOCK_MAX + 64 or boff + packed > span:
            raise Bad('%s: table at %d: block %d size or place not allowed' % (name, off, i))
        raw = data[dat + boff:dat + boff + packed]
        try:
            stream = zlib.decompressobj()
            body = stream.decompress(raw, text + 1)
            if len(body) == text and (not stream.eof or stream.unused_data or stream.unconsumed_tail):
                raise zlib.error('incomplete or trailing stream data')
        except zlib.error:
            raise Bad('%s: table at %d: block %d does not inflate' % (name, off, i))
        if len(body) != text:
            raise Bad('%s: table at %d: block %d inflates to %d bytes, not %d' % (name, off, i, len(body), text))
        if zlib.crc32(body) & 0xFFFFFFFF != crc:
            raise Bad('%s: table at %d: block %d text checksum wrong' % (name, off, i))
        check_text(body, nxt - first, types, name, off, i)
        used.append((boff, boff + packed))
    return n


def check_text(body, want, types, name, off, i):
    where = '%s: table at %d: block %d' % (name, off, i)
    try:
        text = body.decode('utf-8')
    except UnicodeDecodeError:
        raise Bad(where + ': text is not UTF-8')
    if not text.endswith('\n'):
        raise Bad(where + ': text does not end with a line end')
    lines = text[:-1].split('\n')
    if len(lines) != want:
        raise Bad(where + ': %d entries, the table says %d' % (len(lines), want))
    for line in lines:
        parts = line.split('\t', 2)
        if len(parts) != 3 or len(parts[0]) != 1 or parts[0] not in types:
            raise Bad(where + ': an entry is not "<type>\\t<description>\\t<code>" with a type of this list')
        desc, code = parts[1], parts[2]
        if not desc or not code or len(desc.encode('utf-8')) > CHEAT_DESC_MAX or any(ord(c) < 32 for c in desc + code):
            raise Bad(where + ': an entry has an empty or too long description, an empty code or a control character')
        if name == 'cheats-nes' and nes_catalog.classify_code(code) != (parts[0], code):
            raise Bad(where + ': invalid NES code or code type')


# ---------------------------------------------------------------- game settings archive
def check_settings(data, section):
    """dp_unpack's rules (app/services/datapack_files.c): header line, "<name> <size>\\n<bytes>" per file, "END\\n", nothing after;
    VERSION is one number and equals the manifest's `version`."""
    pos = 0

    def line():
        nonlocal pos
        end = data.find(b'\n', pos)
        if end < 0 or end - pos > 95 or any(not 32 <= c <= 126 for c in data[pos:end]):
            raise Bad('game-settings: a header line is missing or not plain text at byte %d' % pos)
        text = data[pos:end].decode('ascii')
        pos = end + 1
        return text

    if line() != 'PSX3D-PRESETS 1':
        raise Bad('game-settings: not a PSX3D-PRESETS 1 archive')
    files, have_version = {}, False
    while True:
        l = line()
        if l == 'END':
            break
        name, sp, size = l.partition(' ')
        if not sp or not re.fullmatch(r'[0-9]+', size) or int(size) < 1 or int(size) > SETTINGS_FILE_MAX:
            raise Bad('game-settings: bad entry line %r' % l)
        if len(files) == SETTINGS_FILES_MAX:
            raise Bad('game-settings: more than %d files' % SETTINGS_FILES_MAX)
        if name != SETTINGS_VERSION_FILE and not (re.fullmatch(r'[a-z0-9-]{1,59}\.ini', name) and name != 'defaults.ini'):
            raise Bad('game-settings: file name %r not allowed' % name)
        if name in files:
            raise Bad('game-settings: %s twice' % name)
        body = data[pos:pos + int(size)]
        if len(body) != int(size):
            raise Bad('game-settings: %s is cut off' % name)
        pos += int(size)
        files[name] = body
        if name == SETTINGS_VERSION_FILE:
            have_version = True
            if body != b'%d\n' % section['version']:
                raise Bad('game-settings: VERSION is not %d' % section['version'])
        elif b'\0' in body:
            raise Bad('game-settings: %s holds a zero byte' % name)
    if not have_version:
        raise Bad('game-settings: no VERSION file')
    if pos != len(data):
        raise Bad('game-settings: %d bytes after END' % (len(data) - pos))
    if len(files) < 2:
        raise Bad('game-settings: no preset files')
    with TemporaryDirectory(prefix='breadbox-presets-') as layer:
        for name, body in files.items():
            (Path(layer) / name).write_bytes(body)
        checker = preset_checker().name
        cmd = [str(Path(checker) / 'check'), str(REPO / 'assets/romfs/presets'), layer,
               str(section['version']), str(len(files) - 1), str(section['defaults']), str(section['schema'])]
        result = subprocess.run(cmd, capture_output=True, text=True)
        if result.returncode:
            why = next((line for line in result.stderr.splitlines() if 'rejected' in line), '')
            raise Bad("game-settings: the app's preset parser refused the archive" + (': ' + why if why else ''))


# ---------------------------------------------------------------- cover presets (BBCP 1)
def check_cover_presets(data):
    """cover_presets.parse_bbcp's rules (tools/presets/cover_presets.py): header, CRC-32, sorted unique keys, valid
    normalized crop/cutout coordinates 0..1000, x0 < x1, y0 < y1, reserved flag bits clear, and the 1 MiB cap."""
    try:
        records = cover_presets.parse_bbcp(data)
    except cover_presets.BadPack as e:
        raise Bad('cover-presets: ' + str(e))
    for i, rec in enumerate(records):
        for p in cover_presets.check_record(rec):
            raise Bad('cover-presets: record %d: %s' % (i, p))


@lru_cache(maxsize=1)
def preset_checker():
    folder = TemporaryDirectory(prefix='breadbox-preset-check-')
    includes = ('tests/app/host', 'app/ui', 'include/breadbox', 'platform/3ds', 'core/deps/libretro-common/include')
    command = shlex.split(os.environ.get('HOSTCC', 'cc')) + ['-std=gnu11', '-O2']
    command += ['-I' + str(REPO / name) for name in includes]
    command += [str(REPO / 'tools/datapack/preset-check.c'), str(REPO / 'systems/ps1/presets.c'),
                '-o', str(Path(folder.name) / 'check')]
    try:
        subprocess.run(command, capture_output=True, text=True, check=True)
    except (OSError, subprocess.CalledProcessError) as e:
        folder.cleanup()
        raise Bad('game-settings: could not build the preset checker: ' + (getattr(e, 'stderr', None) or str(e))) from e
    return folder


def bounded_read(path, limit):
    with open(path, 'rb') as stream:
        return stream.read(limit + 1)



# ---------------------------------------------------------------- the folder
def validate(folder, newer_than=None):
    """-> list of problem lines (empty: the pack is good)."""
    problems = []
    path = os.path.join(folder, 'manifest.json')
    try:
        raw = bounded_read(path, MANIFEST_MAX)
    except OSError:
        return ['manifest.json is missing']
    try:
        m = parse_manifest(raw)
    except Bad as e:
        return [str(e)]
    if newer_than is not None and m['pack'] <= newer_than:
        problems.append('pack %d is not newer than %d (the number only goes up)' % (m['pack'], newer_than))
    listed = {'manifest.json'}
    for s in m['sections']:
        listed.add(s['file'])
        p = os.path.join(folder, s['file'])
        if not os.path.isfile(p):
            problems.append('%s: file %s is missing' % (s['name'], s['file']))
            continue
        try:
            data = bounded_read(p, s['size'])
        except OSError as e:
            problems.append('%s: could not read %s: %s' % (s['name'], s['file'], e))
            continue
        if len(data) > s['size']:
            problems.append('%s: %s is larger than %d bytes' % (s['name'], s['file'], s['size']))
            continue
        if len(data) != s['size']:
            problems.append('%s: %s is %d bytes, the manifest says %d' % (s['name'], s['file'], len(data), s['size']))
            continue
        if hashlib.sha256(data).hexdigest() != s['sha256']:
            problems.append('%s: SHA-256 of %s does not match the manifest' % (s['name'], s['file']))
            continue
        try:
            if s['name'] in CHEAT_TYPES:
                if s['format'] != CHEAT_FORMAT:
                    raise Bad('%s: format %d is not %d' % (s['name'], s['format'], CHEAT_FORMAT))
                check_cheats(data, s['name'])
            elif s['name'] == 'game-settings':
                if s['format'] != SETTINGS_FORMAT:
                    raise Bad('game-settings: format %d is not %d' % (s['format'], SETTINGS_FORMAT))
                check_settings(data, s)
            elif s['name'] == 'cover-presets':
                if s['format'] != COVER_PRESETS_FORMAT:
                    raise Bad('cover-presets: format %d is not %d' % (s['format'], COVER_PRESETS_FORMAT))
                check_cover_presets(data)
        except Bad as e:
            problems.append(str(e))
    for f in sorted(os.listdir(folder)):
        if f not in listed:
            problems.append('%s is in the folder but not in the manifest' % f)
    return problems


def main():
    args = sys.argv[1:]
    newer = None
    if '--newer-than' in args:
        i = args.index('--newer-than')
        newer = int(args[i + 1])
        del args[i:i + 2]
    if len(args) != 1:
        sys.exit(__doc__)
    problems = validate(args[0], newer)
    for p in problems:
        print('datapack: ' + p)
    if problems:
        sys.exit(1)
    print('datapack: %s is a good pack' % args[0])


if __name__ == '__main__':
    main()
