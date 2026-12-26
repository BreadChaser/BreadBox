#!/usr/bin/env python3
"""Pack the libretro-database cheat lists into one indexed file per system (romfs:/cheats/<system>.bbc).

  python3 -I tools/cheats/pack.py <libretro-database checkout> <output directory>
  python3 -I tools/cheats/pack.py --nes-only <libretro-database checkout> <output directory> --nes-headers <catalogue.json>

With --lint (before the other arguments) the packer also reports quality problems found in the source:
control bytes in a final name, the same name and code listed twice, a name that documents a typed
value with '?', and one-character placeholder names.

Systems: ps1 (key = file name), gba and gb (Game Boy and Color): key = CRC-32 of the whole ROM (big endian), taken from the
no-intro list of retail dumps, so a ROM hack or a modified file never gets a list made for the original.
NES keys combine the No-Intro headerless (.unh) CRC of PRG and CHR with the verified cartridge layout.
Format (little endian), read by app/ui/bb_cheatdb.c (version 3):
  header 32 bytes: "BBCH", version 3, key length, record count, index offset, data offset, file size, header CRC-32
  record: key (key length bytes) + offset of the game's table in the data + entry count (2 x u32)
  game table: CRC-32 of the rest, block count, then per block: offset of its compressed text in the data, compressed
    size, text size, text CRC-32, number of the block's first entry (5 x u32)
  block: zlib of about 4 KiB of lines "<type>\t<description>\t<code>\n" (whole entries), so a row can be read without
    inflating a whole game: the app keeps a small index and two or three blocks in memory, never the list.
Types: p PlayStation, c GBA CodeBreaker, g Game Boy GameShark, n Game Genie, r NES RAM or mixed.
Left out (the core cannot run them, so a list of them would only be switches that do nothing): GBA codes in a
format gpSP cannot run (encrypted seeds, eight plus eight digits) and Game Boy GameShark types other than 01.
Also left out: an empty code, or a code that still needs a typed value ("?", "XX").
"""
import html
import os
import re
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import nes_catalog

GBA_CODE_MAX = 1023   # gpSP refuses a longer code ("Cheats are too big")
HEX = re.compile(r'^[0-9A-Fa-f]+$')
DEVICES = re.compile(r'\s*\((Code Breaker|CodeBreaker|GameShark|Game Genie|Xploder|Game Buster|Action Replay|'
                     r'GB Compatible|SGB Enhanced|diff|DuckStation)\)', re.I)
REGIONS = {'usa', 'europe', 'japan', 'world', 'germany', 'france', 'spain', 'italy', 'australia', 'korea', 'china',
           'asia', 'brazil', 'canada', 'netherlands', 'sweden', 'denmark', 'norway', 'russia', 'taiwan', 'unknown',
           'finland', 'hong kong', 'scandinavia', 'poland', 'portugal', 'greece', 'mexico'}
NOT_RETAIL = re.compile(r'\((Beta|Proto|Demo|Sample|Kiosk|Possible|Unl|Pirate)', re.I)


def norm(text):
    return re.sub(r'[^a-z0-9]', '', text.lower())


def split_name(name):
    """-> (title, regions set or None, text of all parentheses)"""
    title = re.split(r'\s+\(', name, maxsplit=1)[0]
    groups = re.findall(r'\(([^()]*)\)', name)
    regions = None
    if groups:
        parts = [p.strip().lower() for p in groups[0].split(',')]
        if parts and all(p in REGIONS for p in parts):
            regions = set(parts)
    return title, regions, groups


def read_text(path):
    with open(path, 'rb') as f:
        raw = f.read()
    try:
        return raw.decode('utf-8')
    except UnicodeDecodeError:
        return raw.decode('latin-1')


def cht_entries(text):
    desc, code = {}, {}
    for m in re.finditer(r'^cheat(\d+)_desc\s*=\s*"(.*)"\s*$', text, re.M):
        desc[int(m.group(1))] = m.group(2)
    for m in re.finditer(r'^cheat(\d+)_code\s*=\s*"(.*)"\s*$', text, re.M):
        code[int(m.group(1))] = m.group(2)
    return [(re.sub(r'\s+', ' ', desc[i]).strip(), code[i].strip()) for i in sorted(desc) if i in code]


def gba_words(code):
    """The words of a CodeBreaker code as gpSP reads them ("AAAAAAAA VVVV" pairs, any non-hex text between), or None."""
    text = re.sub(r'[^0-9A-Fa-f]', ' ', code)
    words = re.findall(r'[0-9A-Fa-f]+', text)
    out = []
    i = 0
    while i < len(words):
        if len(words[i]) == 12:
            out.append((int(words[i][:8], 16), int(words[i][8:], 16)))
            i += 1
        elif len(words[i]) == 8 and i + 1 < len(words) and len(words[i + 1]) == 4:
            out.append((int(words[i], 16), int(words[i + 1], 16)))
            i += 2
        else:
            return None
    return out or None


def gba_parse(code):
    """gba-core/cheats.c cheat_parse, step for step (and systems/gba/gba_cheat_code.c, the same port in C): every character that is
    not a hex digit is a space, and a word is sscanf("%08x %04hx") at a position that moves on by exactly 13, then over spaces.
    -> [(address, value)] or None when the core would not take the whole code."""
    if len(code) >= 1024:
        return None
    buf = ''.join(c if c in '0123456789abcdefABCDEF' else ' ' for c in code)
    pos, words = 0, []
    while pos < len(buf):
        p = pos
        while p < len(buf) and buf[p] == ' ':
            p += 1
        m = re.match(r'[0-9A-Fa-f]{1,8}', buf[p:])
        if not m:
            break
        p += len(m.group(0))
        x = int(m.group(0), 16)
        while p < len(buf) and buf[p] == ' ':
            p += 1
        m2 = re.match(r'[0-9A-Fa-f]{1,4}', buf[p:])
        if not m2:
            break
        words.append((x, int(m2.group(0), 16)))
        pos += 13
        while pos < len(buf) and buf[pos] == ' ':
            pos += 1
        if len(words) >= 64:
            break
    return words if words and pos >= len(buf) else None


GBA_SIZES = {2: 0x40000, 3: 0x8000, 4: 0x400, 5: 0x400, 6: 0x18000, 7: 0x400, 14: 0x10000}
GBA_COND = (7, 10, 11, 12, 13, 15)


def _gba_fits(addr, extra, nbytes):
    size = GBA_SIZES.get((addr >> 24) & 15, 0)
    off = (addr & 0xFFFFFF) + extra
    return bool(size) and (addr & 0xFFFFFF) < size and off + nbytes <= size


def gba_code_ok(code):
    """What the app runs (systems/gba/gba_cheat_code.c, the same rules and test vectors): plain CodeBreaker that gpSP takes whole
    and executes inside the memory it names, with no encryption seed or master-hook word anywhere (the core scans every word),
    no slide or super code behind a check (a false check skips one word, not the payload), and button checks only as
    D0000020 with one of the ten buttons."""
    words = gba_parse(code)
    if not words:
        return False
    n = len(words)
    i = 0
    while i < n:
        addr, val = words[i]
        op, a = addr >> 28, addr & 0x0FFFFFFF
        if op == 9:
            return False
        if op in (0, 1):
            i += 1
            continue
        if op == 13:
            if addr != 0xD0000020 or not val or val > 0x3FF or val & (val - 1):
                return False
            i += 1
            continue
        if op in (4, 5):
            if i and (words[i - 1][0] >> 28) in GBA_COND:
                return False
            if not GBA_SIZES.get((a >> 24) & 15):
                return False
            if op == 4:
                if i + 1 >= n or (words[i + 1][0] >> 28) in (1, 9):
                    return False
                count, step = words[i + 1][0] & 0xFFFF, words[i + 1][1]
                if not count or count > 0x400 or not _gba_fits(a, (count - 1) * step, 2):
                    return False
                i += 2
            else:
                nbytes = val * 2
                need = (nbytes + 5) // 6
                if not val or i + need > n - 1 or not _gba_fits(a, 0, nbytes):
                    return False
                if any((words[i + k][0] >> 28) in (1, 9) for k in range(1, need + 1)):
                    return False
                i += need + 1
            continue
        if op in GBA_COND:
            if not 2 <= ((a >> 24) & 15) <= 14:
                return False
            i += 1
            continue
        if op not in (2, 3, 6, 8, 14):
            return False
        width = 1 if op == 3 else (4 if op == 14 and a & 1 else 2)
        base = a & ~1 if op == 14 else a
        if not _gba_fits(base, 0, width):
            return False
        i += 1
    return True


def classify_gba(code):
    """-> (type, normalized code) or None to drop"""
    found = _classify_gba(code)
    return found if found and len(found[1]) <= GBA_CODE_MAX else None


def _classify_gba(code):
    if not code or '?' in code:
        return None
    tokens = [t for t in re.split(r'[+;\s]+', code) if t]
    if not tokens or len(code) > GBA_CODE_MAX:
        return None
    if any(re.search(r'[Xx]', t) for t in tokens):
        return None
    if not all(HEX.match(t) for t in tokens):
        return None
    flat = ''.join(tokens)
    if all(len(t) == 12 for t in tokens) or (all(len(t) == 8 for t in tokens[0::2]) and all(len(t) == 4 for t in tokens[1::2])
                                              and len(tokens) % 2 == 0):
        words = [flat[i:i + 12] for i in range(0, len(flat), 12)] if all(len(t) == 12 for t in tokens) else \
            [tokens[i] + tokens[i + 1] for i in range(0, len(tokens), 2)]
        norm = '+'.join(w[:8] + ' ' + w[8:] for w in words)
        return ('c' if gba_code_ok(norm) else 'e'), norm
    return 'e', '+'.join(t.upper() for t in tokens)   # 8+8 GameShark / Action Replay (usually encrypted)


def classify_gb(code):
    if not code or '?' in code:
        return None
    tokens = [t for t in re.split(r'[+;\s]+', code) if t]
    if not tokens or any(re.search(r'[Xx]', t) and not re.match(r'^[0-9A-Fa-f]{3}-', t) for t in tokens):
        return None
    kinds = set()
    out = []
    for t in tokens:
        if re.match(r'^[0-9A-Fa-f]{3}-[0-9A-Fa-f]{3}(-[0-9A-Fa-f]{3})?$', t):
            if int(t[6], 16) < 8:   # the complemented address nibble: ROM is 0000..7FFF; Gambatte masks, mGBA ignores: not a code
                kinds.add('b')
            else:
                kinds.add('n')
            out.append(t.upper())
        elif re.match(r'^[0-9A-Fa-f]{8}$', t):
            kinds.add('g' if t[:2] == '01' else 'b')
            out.append(t.upper())
        else:
            kinds.add('b')
            out.append(t.upper())
    if kinds == {'n'}:
        return 'n', '+'.join(out)
    if kinds == {'g'}:
        return 'g', '+'.join(out)
    return 'b', '+'.join(out)   # mixed or unknown: not applied as a whole


def parse_dat(path, rom_suffix=None, digests=None):
    """Return (name, serial, CRC-32) entries. Optionally retain the selected ROMs' SHA-1s."""
    text = read_text(path)
    games = []
    for g in re.finditer(r'^game \((.*?)^\)', text, re.M | re.S):
        body = g.group(1)
        nm = re.search(r'^\s*(?:name|comment) "(.*?)"', body, re.M)
        sr = re.search(r'serial "(.*?)"', body)
        if not nm:
            continue
        crc_pattern = r'crc ([0-9A-Fa-f]{8})'
        if rom_suffix is None:
            first_crc = re.search(crc_pattern, body)
            crcs = [first_crc.group(1)] if first_crc else []
        else:
            rom_pattern = r'rom \( name "[^"\n]+%s"[^\n]*?\b' % re.escape(rom_suffix)
            by_hash = re.findall(rom_pattern + crc_pattern + r'([^\n]*)', body)
            crcs = [crc for crc, _ in by_hash]
            if digests is not None:
                for crc, fields in by_hash:
                    digest = re.search(r'\bsha1 ([\da-fA-F]{40})\b', fields)
                    if digest:
                        digests.setdefault((nm.group(1), int(crc, 16)), set()).add(digest[1].lower())
        for crc in crcs:
            games.append((nm.group(1), sr.group(1) if sr else '', int(crc, 16)))
    return games


def match_keys(file_name, games_by_title):
    """The DAT entries (name, serial, crc) a cheat file belongs to: same title, a region both name."""
    base = DEVICES.sub('', file_name[:-4])
    title, regions, _ = split_name(base)
    found = games_by_title.get(norm(title), [])
    out = []
    for name, serial, crc in found:
        if NOT_RETAIL.search(name) and norm(name) != norm(base):
            continue
        _, gregions, _ = split_name(name)
        if norm(name) == norm(base) or regions is None or gregions is None or 'world' in regions or 'world' in gregions \
                or (regions & gregions):
            out.append((name, serial, crc))
    if regions is None and len({(s or str(c)) for _, s, c in out}) > 1 and not any(norm(n) == norm(base) for n, _, _ in out):
        return []   # an unmarked region with several candidates: do not guess
    return out


def merge(lists):
    """Entries of several files for one game: the same code once, the longer description kept."""
    order, by_code = [], {}
    for kind, desc, code in lists:
        k = code.upper()
        if k in by_code:
            if len(desc) > len(by_code[k][1]):
                by_code[k] = (kind, desc, code)
            continue
        by_code[k] = (kind, desc, code)
        order.append(k)
    return [by_code[k] for k in order]


# Windows-1252 C1 code points (0x80..0x9f) and the characters they name. The five undefined
# positions (0x81, 0x8d, 0x8f, 0x90, 0x9d) are left out: a byte there is a stray byte that is kept
# as its own value so a double-encoded UTF-8 sequence split on it still round-trips (see clean_name).
CP1252_C1 = {
    0x80: '\u20ac', 0x82: '\u201a', 0x83: '\u0192', 0x84: '\u201e', 0x85: '\u2026', 0x86: '\u2020',
    0x87: '\u2021', 0x88: '\u02c6', 0x89: '\u2030', 0x8a: '\u0160', 0x8b: '\u2039', 0x8c: '\u0152',
    0x8e: '\u017d', 0x91: '\u2018', 0x92: '\u2019', 0x93: '\u201c', 0x94: '\u201d', 0x95: '\u2022',
    0x96: '\u2013', 0x97: '\u2014', 0x98: '\u02dc', 0x99: '\u2122', 0x9a: '\u0161', 0x9b: '\u203a',
    0x9c: '\u0153', 0x9e: '\u017e', 0x9f: '\u0178',
}
CP1252_REV = {v: b for b, v in CP1252_C1.items()}


def _repair_double_utf8(desc):
    """One round of the double-encoded UTF-8 repair: re-encode the text as Windows-1252 (a stray C1
    byte keeps its own value, so a split quote like "â€\x9d" reassembles) and re-decode as UTF-8.
    Returns desc unchanged when it is not a clean single-byte text."""
    raw = bytearray()
    for ch in desc:
        o = ord(ch)
        if o < 0x80 or 0xa0 <= o <= 0xff:
            raw.append(o)               # ASCII and Latin-1
        elif 0x80 <= o <= 0x9f:
            raw.append(o)               # a stray C1 byte, kept as itself
        elif ch in CP1252_REV:
            raw.append(CP1252_REV[ch])  # a Windows-1252 character (€, œ, …)
        else:
            return desc                 # not a single-byte text: leave it alone
    try:
        return bytes(raw).decode('utf-8')
    except UnicodeDecodeError:
        return desc


def _normalize_c1(desc):
    """A stray Windows-1252 byte read as a single-byte codec arrives as a C1 control character
    (U+0080..U+009f): map the defined ones to their real characters, and drop the undefined ones and
    every other C0/C1 control so no control byte reaches a packed title."""
    out = []
    for ch in desc:
        o = ord(ch)
        if 0x80 <= o <= 0x9f:
            rep = CP1252_C1.get(o)
            if rep:
                out.append(rep)
            # else: an undefined byte, dropped
        elif o >= 0x20 and o != 0x7f:
            out.append(ch)
    return ''.join(out)


def clean_name(desc):
    """Upstream descriptions carry HTML entities ("&amp;") and double-encoded UTF-8 ("PokÃ\x83Â©mon",
    "â€œ" for a smart quote): both are repaired. A stray Windows-1252 byte (the 0x9d that splits a
    quote in half) is reassembled as part of a double-encoded sequence, or normalized/dropped when it
    is not, so no control byte ever reaches a packed title."""
    desc = html.unescape(desc)
    for _ in range(4):
        fixed = _repair_double_utf8(desc)
        if fixed == desc:
            break
        desc = fixed
    return _normalize_c1(desc)


def load_name_fixes():
    """tools/cheats/name-fixes.tsv: system <TAB> list key (file name / ROM CRC in hex) <TAB> old name <TAB> new name <TAB> why.
    A fix is added only after the cheat was run and its effect was seen not to match its name (see the file)."""
    fixes = {}
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'name-fixes.tsv')
    if os.path.exists(path):
        for line in open(path, encoding='utf-8'):
            if line.strip() and not line.startswith('#'):
                system, key, old, new = line.rstrip('\n').split('\t')[:4]
                fixes[(system, key, old)] = new
    return fixes


BLOCK_TARGET = 4096   # a block ends once its text reaches this (an entry is never split)


def build_blocks(entries):
    """-> [(compressed, text size, text CRC-32, first entry)] for one game's entries"""
    blocks, text, first = [], bytearray(), 0
    for i, (k, d, c) in enumerate(entries):
        if len(d.encode('utf-8')) > 255:
            raise ValueError('description over 255 bytes: ' + d[:40])
        text += ('%s\t%s\t%s\n' % (k, d.replace('\t', ' '), c)).encode('utf-8')
        if len(text) >= BLOCK_TARGET or i == len(entries) - 1:
            blocks.append((zlib.compress(bytes(text), 9), len(text), zlib.crc32(bytes(text)) & 0xFFFFFFFF, first))
            text, first = bytearray(), i + 1
    return blocks


STATS = {'blocks': 0, 'max_block_text': 0, 'max_blocks': 0}

# Quality problems found while packing, when --lint is on: (system, key label, issue, description).
# Issue kinds: 'control' (a control byte in the final name), 'duplicate' (the same name and code
# listed more than once), 'placeholder' (a name that documents a typed value with '?'), and
# 'single-letter' (a one-character placeholder name).
LINT = []
LINT_ON = False


def note_lint(system, key_label, issue, desc):
    if LINT_ON:
        LINT.append((system, key_label, issue, desc))


def lint_report():
    """-> a text summary of the quality problems found while packing, grouped by issue kind."""
    counts = {}
    for system, key_label, issue, desc in LINT:
        counts[issue] = counts.get(issue, 0) + 1
    if not LINT:
        return 'lint: no problems'
    lines = ['lint: %d problems' % len(LINT)]
    for issue in sorted(counts):
        lines.append('  %s: %d' % (issue, counts[issue]))
    for system, key_label, issue, desc in LINT:
        lines.append('  %s %s %s %s' % (system, key_label, issue, desc))
    return '\n'.join(lines)


def write_db(path, keylen, records, system=''):
    """records: list of (key bytes of keylen, entries). Equal entry lists share their blocks and table."""
    records.sort(key=lambda r: r[0])
    fixes = load_name_fixes()
    def key_label(key):
        return key.decode('utf-8') if system == 'ps1' else key.hex()
    clean = []
    for key, entries in records:
        label = key_label(key)
        out = []
        for k, d, c in entries:
            if any(o < 0x20 or 0x7f <= o <= 0x9f for o in map(ord, d)):
                note_lint(system, label, 'control', d)   # a stray byte the cleaner repairs
            name = clean_name(d)
            name = fixes.get((system, label, name), name)   # "-" = left out
            if name == '-':
                continue
            if '?' in name:
                note_lint(system, label, 'placeholder', name)
            elif len(name) == 1:
                note_lint(system, label, 'single-letter', name)
            out.append((k, name, c))
        if out:
            clean.append((key, out))
    records = clean
    count = len(records)
    index_off = 32
    data_off = index_off + count * (keylen + 8)
    data, seen, index = bytearray(), {}, bytearray()
    for key, entries in records:
        sig = tuple(entries)
        if sig not in seen:
            table = bytearray()
            blocks = build_blocks(entries)
            for comp, size, crc, first in blocks:
                table += struct.pack('<5I', len(data), len(comp), size, crc, first)
                data += comp
                STATS['max_block_text'] = max(STATS['max_block_text'], size)
            STATS['blocks'] += len(blocks)
            STATS['max_blocks'] = max(STATS['max_blocks'], len(blocks))
            body = struct.pack('<I', len(blocks)) + bytes(table)
            seen[sig] = len(data)
            data += struct.pack('<I', zlib.crc32(body) & 0xFFFFFFFF) + body
        index += key.ljust(keylen, b'\0') + struct.pack('<2I', seen[sig], len(entries))
    total = data_off + len(data)
    head = struct.pack('<4s6I', b'BBCH', 3, keylen, count, index_off, data_off, total)
    head += struct.pack('<I', zlib.crc32(head) & 0xFFFFFFFF)
    with open(path, 'wb') as f:
        f.write(head + index + data)
    return total


def pack_ps1(root, out):
    folder = os.path.join(root, 'cht', 'Sony - PlayStation')
    records, longest, biggest, kept = [], 0, (0, ), 0
    for f in sorted(os.listdir(folder)):
        if not f.endswith('.cht'):
            continue
        entries, seen = [], set()
        for desc, code in cht_entries(read_text(os.path.join(folder, f))):
            if not code or '?' in code or not desc:
                continue
            if (desc, code) in seen:
                note_lint('ps1', f, 'duplicate', desc)
                continue
            seen.add((desc, code))
            entries.append(('p', desc, code))
        if not entries:
            continue
        kept += len(entries)
        biggest = max(biggest, (len(entries), f))
        name = f[:-4].encode('utf-8')
        longest = max(longest, len(name))
        records.append((name, entries))
    keylen = (longest + 1 + 3) // 4 * 4
    size = write_db(os.path.join(out, 'ps1.bbc'), keylen, records, 'ps1')
    return 'ps1: %d files, %d entries (none cut; the longest list: %d entries, %s), %d bytes' % (len(records), kept, biggest[0], biggest[1], size)


def pack_nintendo(root, out, systems, outname, classify, nes_keys=None):
    """One file for the systems named (Game Boy and Game Boy Color share one: their ROM CRC-32s never collide)."""
    per_key, unmatched, matched_files, files_total = {}, [], 0, 0
    for system in systems:
        folder = os.path.join(root, 'cht', 'Nintendo - ' + system)
        digests = {} if nes_keys is not None else None
        games = parse_dat(os.path.join(root, 'metadat', 'no-intro', 'Nintendo - %s.dat' % system),
                          '.unh' if nes_keys is not None else None, digests)
        by_title, by_crc = {}, {}
        for name, serial, crc in games:
            by_title.setdefault(norm(split_name(name)[0]), []).append((name, serial, crc))
            if nes_keys is not None:
                by_crc.setdefault(crc, set()).add(name)
        for f in sorted(os.listdir(folder)):
            if not f.endswith('.cht'):
                continue
            files_total += 1
            found = match_keys(f, by_title)
            if nes_keys is not None:
                # NES ROM patches can affect the wrong code on a different revision or region.
                title = norm(DEVICES.sub('', f[:-4]))
                found = [game for game in found if norm(game[0]) == title]
                keys = []
                for name, _, crc in found:
                    hashes = digests.get((name, crc), ())
                    if len(by_crc[crc]) == 1 and len(hashes) == 1:
                        keys.extend(nes_keys.get((name, crc, next(iter(hashes))), ()))
            else:
                keys = [struct.pack('>I', crc) for _, _, crc in found]
            entries = []
            listed = cht_entries(read_text(os.path.join(folder, f)))
            # A CodeBreaker file with an encryption seed (an entry that is one 9xxxxxxx word, "(M) Must Be On") holds only ciphertext after
            # it: gpSP cannot decrypt, and read as plain it is garbage that writes anywhere. The whole file is left out.
            seeded = classify is classify_gba and any(len(w) == 1 and (w[0][0] >> 28) == 9 for _, code in listed
                                                      for w in [gba_words(code) or [(0, 0), (0, 0)]])
            for desc, code in listed:
                c = classify(code)
                if c and desc:
                    entries.append(('e' if seeded and c[0] == 'c' else c[0], desc, c[1]))
            if not keys:
                unmatched.append(f)
                continue
            matched_files += 1
            for key in keys:
                per_key.setdefault(key, []).extend(entries)
    records, kept, left_out = [], 0, 0
    for key, lists in per_key.items():
        runnable = [e for e in lists if e[0] in 'cgnr']
        left_out += len(lists) - len(runnable)
        seen_pairs = set()
        for kind, desc, code in runnable:
            if (desc, code) in seen_pairs:
                note_lint(outname[:-4], key.hex(), 'duplicate', desc)
            seen_pairs.add((desc, code))
        merged = merge(runnable)
        if merged:
            records.append((key, merged))
            kept += len(merged)
    if nes_keys is not None and not records:
        raise ValueError("no cheat lists matched an audited NES cartridge layout")
    size = write_db(os.path.join(out, outname), nes_catalog.KEY.size if nes_keys is not None else 4,
                    records, outname[:-4])
    return '%s: %d of %d cheat files matched a known game, %d keys, %d entries (%d the core cannot run left out), %d bytes' % (
        outname, matched_files, files_total, len(records), kept, left_out, size)


def main():
    global LINT_ON
    args = sys.argv[1:]
    LINT_ON = '--lint' in args
    args = [a for a in args if a != '--lint']
    nes_only = '--nes-only' in args[:1]
    if nes_only:
        args = args[1:]
        if len(args) != 4 or args[2] != '--nes-headers':
            sys.exit(__doc__)
        try:
            nes_keys = nes_catalog.catalogue(args[3])
        except (OSError, TypeError, KeyError, ValueError) as error:
            sys.exit(f"NES catalogue: {error}")
        args = args[:2]
    if len(args) != 2:
        sys.exit(__doc__)
    root, out = args
    os.makedirs(out, exist_ok=True)
    if nes_only:
        try:
            print(pack_nintendo(root, out, ['Nintendo Entertainment System'], 'nes.bbc',
                                nes_catalog.classify_code, nes_keys))
        except ValueError as error:
            sys.exit(f"NES catalogue: {error}")
    else:
        print(pack_ps1(root, out))
        print(pack_nintendo(root, out, ['Game Boy Advance'], 'gba.bbc', classify_gba))
        print(pack_nintendo(root, out, ['Game Boy', 'Game Boy Color'], 'gb.bbc', classify_gb))
    print('blocks: %(blocks)d, the largest block text %(max_block_text)d bytes, the most blocks in one game %(max_blocks)d' % STATS)
    if LINT_ON:
        print(lint_report())


if __name__ == '__main__':
    main()
