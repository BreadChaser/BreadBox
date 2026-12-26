"""Relocation-aware instruction comparison and fingerprints of functions in ELFs.

Shared by check-pinned.py (frontend frame functions) and check-system-pinned.py (system
frame functions and the system core blobs). A word may differ between two images only as

  * a branch (B/BL) or a pointer to the SAME named symbol at the SAME offset, where the
    target must land inside that symbol's own extent [start, start+size) in each image
    (a symbol-relative match is never accepted outside the symbol, so a changed
    instruction cannot hide as a pointer next to a data symbol that moved), or
  * a pointer to the same zero-size/linker symbol address, a pointer to the same unnamed
    read-only block (same gap between the same neighbouring symbols, or identical
    string content), or a renumbered function-local static.

Everything else is a change. fingerprint() hashes a function with the same normalization,
so an accepted change (accepted.py) is pinned to its exact before/after code."""
import bisect, collections, hashlib, os, re, struct, subprocess
import compare

os.environ['LC_ALL'] = 'C'   # nm, readelf and objdump print their English tables whatever the locale

NM = compare.TOOLS + 'nm'
SIZED_KINDS = 'tTdDbBrRvVwW'


def defs(path):
    """{name: [(address, size), ...]} of every sized function (local names repeat)."""
    out = collections.defaultdict(list)
    for line in subprocess.check_output([NM, '-S', path], text=True).splitlines():
        p = line.split()
        if len(p) == 4 and p[2] in 'tT':
            out[p[3]].append((int(p[0], 16), int(p[1], 16)))
    return out


def _local_objects(path):
    # GCC numbers function-local statics across a translation unit. Extraction can
    # renumber cache.8 to cache.10 without changing its identity or representation.
    # Accept this only for a unique (stem, type, size) in each ELF, at its exact base.
    objects = collections.defaultdict(list)
    for line in subprocess.check_output([NM, '-S', path], text=True).splitlines():
        p = line.split()
        if len(p) == 4 and p[2] in 'bdr' and re.search(r'\.\d+$', p[3]):
            objects[(re.sub(r'\.\d+$', '', p[3]), p[2], int(p[1], 16))].append(int(p[0], 16))
    return objects


def _extents(path):
    """Sorted [(start, size, name)] of every sized symbol; one name per start (smallest)."""
    best = {}
    for line in subprocess.check_output([NM, '-n', '-S', path], text=True).splitlines():
        p = line.split()
        if len(p) == 4 and p[2] in SIZED_KINDS and int(p[1], 16) > 0 and not p[3].startswith('$'):
            start, size = int(p[0], 16), int(p[1], 16)
            if start not in best or (-size, p[3]) < (-best[start][0], best[start][1]):
                best[start] = (size, p[3])
    rows = sorted((s, z, n) for s, (z, n) in best.items())
    return rows, [r[0] for r in rows]


def _symbol_classes(path):
    """({(start, name): nm letter}, {names with sized definitions of more than one class}): the letter says what a definition is
    (text, data, bss, read-only data) and whether it is local (keyed by start and name), so the text function input_poll_cb and the bss variable of
    that name, or a local memcpy and the global one, are told apart where the name alone would not."""
    letter_at, letters = {}, collections.defaultdict(set)
    for line in subprocess.check_output([NM, '-n', '-S', path], text=True).splitlines():
        p = line.split()
        if len(p) == 4 and p[2] in SIZED_KINDS and int(p[1], 16) > 0 and not p[3].startswith('$'):
            letter_at[(int(p[0], 16), p[3])] = p[2]
            letters[p[3]].add(p[2])
    return letter_at, {name for name, kinds in letters.items() if len(kinds) > 1}


class Image:
    """One ELF with its loaded sections, symbols and symbol extents."""

    def __init__(self, path):
        self.path = path
        self.elf = compare.load(path)
        self.rows, self.starts = _extents(path)
        self.local = _local_objects(path)
        self.letter_at, self.mixed = _symbol_classes(path)

    def gap(self, addr):
        """(previous symbol, next symbol, gap size, offset in gap) for an address in
        read-only data outside every named symbol (an unnamed constant, a table, a literal
        pool), else None. Equal keys in two images mean the same unnamed block in the same
        place between the same neighbours, wherever the link put it."""
        if not compare.in_rodata(self.elf, addr) or self.locate(addr) is not None:
            return None
        i = bisect.bisect_right(self.starts, addr) - 1
        if i < 0 or i + 1 >= len(self.starts):
            return None
        start, size, name = self.rows[i]
        nstart, _, nname = self.rows[i + 1]
        return (name, nname, nstart - (start + size), addr - (start + size))

    def locate(self, addr):
        """(name, offset) when addr is inside a sized symbol, else None."""
        i = bisect.bisect_right(self.starts, addr) - 1
        if i >= 0:
            start, size, name = self.rows[i]
            if addr < start + size:
                return (name, addr - start)
        return None


class Images:
    def __init__(self, base, new):
        self.a, self.b = Image(base), Image(new)
        self.A, self.B = self.a.elf, self.b.elf
        self.local_moves = {(v[0], self.b.local[k][0]) for k, v in self.a.local.items()
                            if len(v) == 1 and len(self.b.local.get(k, ())) == 1}

    def same(self, x, y):
        """Do two words in BASE and NEW denote the same symbol-relative pointer?"""
        if (x, y) in self.local_moves or (self.A['exact'][x] & self.B['exact'][y]):
            return True
        lx, ly = self.a.locate(x), self.b.locate(y)
        return lx is not None and lx == ly

    def _anonymous(self, image, addr):
        """The bytes of the unnamed read-only constant at addr (a string, a table, a literal
        pool entry): up to the first NUL, the next symbol, the section end, or 256 bytes.
        None when addr is not in read-only data or lies inside a named symbol."""
        elf = image.elf
        if not compare.in_rodata(elf, addr) or image.locate(addr) is not None:
            return None
        for va, off, size, _ in elf['secs']:
            if va <= addr < va + size:
                end = min(size - (addr - va), 256)
                k = bisect.bisect_right(image.starts, addr)
                if k < len(image.starts):
                    end = min(end, image.starts[k] - addr)
                return bytes(elf['data'][off + addr - va:off + addr - va + end]).split(b'\0', 1)[0]

    @staticmethod
    def branch_target(word, at):
        return at + 8 + ((((word & 0xffffff) ^ 0x800000) - 0x800000) << 2)

    def words(self, aa, bb, size):
        """(relocated reference count, [byte offsets of changed words]) of the function at
        aa in BASE against the one at bb in NEW (equal sizes)."""
        A, B = self.A, self.B
        refs, changed = 0, []
        for offset in range(0, size, 4):
            wa, wb = compare.word(A, aa + offset), compare.word(B, bb + offset)
            if wa == wb:
                continue
            if wa is not None and wb is not None:
                if (wa >> 25) & 7 == 5 and (wa ^ wb) >> 24 == 0:
                    if self.same(self.branch_target(wa, aa + offset), self.branch_target(wb, bb + offset)):
                        refs += 1
                        continue
                if self.same(wa, wb):
                    refs += 1
                    continue
                ga = self.a.gap(wa)
                if ga is not None and ga == self.b.gap(wb):
                    refs += 1
                    continue
                left, right = self._anonymous(self.a, wa), self._anonymous(self.b, wb)
                if left is not None and left == right:
                    refs += 1
                    continue
            changed.append(offset)
        return refs, changed

    @staticmethod
    def _tables(image):
        """What a literal-pool pointer's relocation has to be checked against, read once per image from readelf:
        image.relocs {address: (type, symbol index)} for text and frontend read-only data, image.symtab
        {symbol index: (type, section index)}, image.sections {section index: (name, type, flags, address, size)}."""
        if hasattr(image, 'relocs'):
            return
        def run(flag):
            return subprocess.run([compare.TOOLS + 'readelf', flag, '-W', image.path], capture_output=True, text=True,
                                  check=True, timeout=300).stdout
        image.relocs, image.symtab, image.sections = {}, {}, {}
        for block in run('-r').split('\n\n'):
            if block.lstrip().startswith(("Relocation section '.rel.text'", "Relocation section '.rel.rodata.frontend'",
                                          "Relocation section '.rel.bb_hot_", "Relocation section '.rel.bb_app_tail.text'",
                                          "Relocation section '.rel.bb_gba_cold.text'", "Relocation section '.rel.bb_adapter_frames.text'")):
                for line in block.splitlines():
                    f = line.split()
                    if len(f) >= 4 and f[2].startswith('R_ARM_'):
                        image.relocs[int(f[0], 16)] = (f[2], int(f[1], 16) >> 8)
        for line in run('-s').splitlines():
            f = line.split()
            if len(f) >= 7 and f[0].endswith(':') and f[0][:-1].isdigit():
                image.symtab[int(f[0][:-1])] = (f[3], f[6])
        for m in re.finditer(r'^\s*\[\s*(\d+)\]\s+(\S+)\s+(\S+)\s+([0-9a-f]+)\s+[0-9a-f]+\s+([0-9a-f]+)\s+[0-9a-f]+\s*([A-Z]*)\s+\d+\s+\d+',
                             run('-S'), re.M):
            image.sections[int(m[1])] = (m[2], m[3], m[6], int(m[4], 16), int(m[5], 16))

    def _literal_section(self, image, at):
        """The read-only data section an ABS32 relocation at `at` is made against (through the section symbol the
        linker kept), or None: a named symbol, another relocation type, a writable or executable section."""
        self._tables(image)
        reloc = image.relocs.get(at)
        if reloc is None or reloc[0] != 'R_ARM_ABS32':
            return None
        kind, index = image.symtab.get(reloc[1], (None, ''))
        section = image.sections.get(int(index)) if kind == 'SECTION' and index.isdigit() else None
        if section is None or section[1] != 'PROGBITS' or 'A' not in section[2] or set('WX') & set(section[2]):
            return None
        return section

    def string_slot(self, image, at, expected):
        """The reviewed string a literal-pool word points at. The word at `at` must carry an R_ARM_ABS32 relocation
        against the section symbol of an allocated, read-only, non-executable data section, and the string `expected`
        and its terminating NUL must lie inside THAT section, at an address no named symbol covers (a slot is an unnamed
        string; the tail of a merged string is fine, a string that runs into the next symbol or the end of the section
        without its NUL, a string in another section and a string inside a named object are not). ValueError otherwise."""
        section = self._literal_section(image, at)
        if section is None:
            raise ValueError(f'literal at {at:#x} is not a pointer relocated against a read-only data section ({image.relocs.get(at)})')
        name, _, _, start, size = section
        target, want = compare.word(image.elf, at), expected.encode() + b'\0'
        data = next((bytes(image.elf['data'][off + target - va:off + target - va + len(want)])
                     for va, off, length, sname in image.elf['secs'] if sname == name and va == start), None)
        if not (start <= target and target + len(want) <= start + size) or data != want or image.locate(target) is not None:
            seen = self._anonymous(image, target)
            where = image.locate(target)
            raise ValueError(f'literal at {at:#x} must point at the reviewed string {expected!r} with its NUL inside {name}, '
                             f'outside every named symbol; it points at {target:#x}: {seen!r}'
                             + (f' inside {where[0]}' if where else '') + ('' if start <= target < start + size else f' outside {name}'))
        return want[:-1]

    def unnamed_strings(self, side, addr, size, skip=()):
        """{offset: text} of the function's literal-pool pointers to unnamed read-only strings (the candidates for
        "new_literal_strings"), as `accept-change.py --list-strings` prints them."""
        image = self.a if side == 'base' else self.b
        self._tables(image)
        rows = {}
        for at in image.relocs:
            if addr <= at < addr + size and str(at - addr) not in skip and (section := self._literal_section(image, at)):
                word = compare.word(image.elf, at)
                if (word is not None and section[3] <= word < section[3] + section[4] and image.locate(word) is None
                        and (text := self._anonymous(image, word)) is not None):
                    rows[at - addr] = text
        return dict(sorted(rows.items()))

    def string_slots(self, side, addr, size, strings):
        """{offset: token} for a function's reviewed string slots (accepted-changes "new_literal_strings"), each
        verified by string_slot(); the tokens go to fingerprint() as literal_tokens, every other word keeps its
        ordinary hash."""
        image = self.a if side == 'base' else self.b
        tokens = {}
        for key, text in strings.items():
            offset = int(key)
            if offset % 4 or offset + 4 > size:
                raise ValueError(f'string slot +{offset:#x} is outside the function')
            try:
                tokens[offset] = ('string', self.string_slot(image, addr + offset, text))
            except ValueError as error:
                raise ValueError(f'+{offset:#x}: {error}')
        return tokens

    @staticmethod
    def _qualified(image, target, address, names):
        """target is image.locate(address). A name in `names` (an entry's "new_kind_names", fixed when it was recorded) always
        carries the class of the definition it points at, whether or not other definitions of that name exist in this
        image. A name that is not listed but has definitions of several classes here is an error: it would be told apart
        by name alone."""
        if target is None:
            return None
        if target[0] in names:
            return target + (image.letter_at.get((address - target[1], target[0])),)
        if target[0] in getattr(image, 'mixed', ()):
            raise ValueError(f'{target[0]} has definitions of more than one kind in this image but is not in the entry\'s '
                             f'new_kind_names: review which one the function means and list it (accept-change.py --strings does)')
        return target

    def kind_names(self, side, addr, size):
        """The names a function points at (call or pointer) that have definitions of more than one class in the image:
        what a new entry lists as "new_kind_names"."""
        image = self.a if side == 'base' else self.b
        found = set()
        for offset in range(0, size, 4):
            w = compare.word(image.elf, addr + offset)
            if w is None:
                continue
            t = image.locate(self.branch_target(w, addr + offset)) if (w >> 25) & 7 == 5 else None
            t = t or image.locate(w)
            if t is not None and t[0] in image.mixed:
                found.add(t[0])
        return sorted(found)

    def fingerprint(self, side, addr, size, literal_tokens=None, qualify=None):
        """sha256 of the function's words with relocatable references normalized to
        symbol+offset (same normalization as words(); side is 'base' or 'new')."""
        image = self.a if side == 'base' else self.b
        elf = image.elf
        h = hashlib.sha256()
        h.update(struct.pack('<I', size))
        literal_tokens = literal_tokens or {}
        for offset in range(0, size, 4):
            w = compare.word(elf, addr + offset)
            token = literal_tokens.get(offset)
            if token is None and w is not None:
                if (w >> 25) & 7 == 5:
                    goal = self.branch_target(w, addr + offset)
                    t = image.locate(goal)
                    if t is not None:
                        token = ('b', w >> 24, t if qualify is None else self._qualified(image, t, goal, qualify))
                if token is None:
                    t = image.locate(w)
                    if t is not None:
                        token = ('p', t if qualify is None else self._qualified(image, t, w, qualify))
            if isinstance(token, int):
                w, token = token, None
            h.update(repr(token).encode() if token else struct.pack('<I', w or 0))
        return h.hexdigest()

    def frozen_fingerprint(self, side, addr, size, literal_strings=None):
        """Literal-aware contract for newly extracted functions.

        Instructions remain raw except real branch targets. Only disassembler-marked
        .word pools may contain data pointers; opcode integers must never be mistaken
        for pointers into a moved BSS extent. Anonymous strings/blocks use the same
        content/gap identity accepted by words(), rather than their link addresses.
        Release-relative fingerprint() deliberately remains unchanged.
        """
        image = self.a if side == 'base' else self.b
        if not hasattr(image, 'literal_words'):
            dump = subprocess.check_output([compare.TOOLS + 'objdump', '-d', image.path], text=True)
            image.literal_words = {int(m[0], 16) for m in re.findall(
                r'^\s*([0-9a-f]+):\s+[0-9a-f]+\s+(\.word)\b', dump, re.M)}
        h = hashlib.sha256(struct.pack('<I', size))
        for offset in range(0, size, 4):
            at = addr + offset
            w = compare.word(image.elf, at)
            token = None
            if at in image.literal_words:
                # Explicitly reviewed string operands may include the empty
                # label. Do not infer an empty string from arbitrary zero-filled
                # tables: only declared offsets have this semantic contract.
                expected = (literal_strings or {}).get(str(offset))
                if expected is not None:
                    try:
                        token = ('string', self.string_slot(image, at, expected))
                    except ValueError:
                        token = ('string-mismatch', expected, self._anonymous(image, w), w)
                    h.update(repr(token).encode())
                    continue
                target = image.locate(w)
                if target is not None:
                    token = ('p', target)
                else:
                    content = self._anonymous(image, w)
                    if content and all(32 <= c < 127 for c in content):
                        token = ('string', content)
                    else:
                        gap = image.gap(w)
                        if gap is not None:
                            token = ('gap', gap)
            elif (w >> 25) & 7 == 5:
                target = image.locate(self.branch_target(w, at))
                if target is not None:
                    token = ('b', w >> 24, target)
            h.update(repr(token).encode() if token else struct.pack('<I', w or 0))
        return h.hexdigest()
