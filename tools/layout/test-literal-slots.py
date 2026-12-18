#!/usr/bin/env python3
"""Reviewed string slots (accepted-changes "new_literal_strings" with "new_hash": "release-relative"): a listed literal-pool
word is hashed as the string it points at, every other word exactly as the release-relative fingerprint does. A moved string
keeps the digest; a changed string, a missing NUL, a word that is not a relocated pool pointer, a changed instruction, a
scalar that looks like an address, all fail. The manifest loader rejects unknown keys and incomplete combinations."""
import copy, json, os, struct, tempfile
from pathlib import Path
import accepted, hotcode

TEXT, RO = 0x1000, 0x2000
ABS = ('R_ARM_ABS32', 5)           # relocation type, symbol index: 5 is the section symbol of .rodata.frontend below


class Stub:   # the part of an Image that fingerprint() and string_slot() read
    def __init__(self, words, rodata, relocs, ro_size=64, named=(), tail=b'', kinds=()):
        ro = bytearray(ro_size)
        for at, text in rodata.items():
            ro[at - RO:at - RO + len(text)] = text
        self.elf = {'secs': [(TEXT, 0, 16, '.text'), (RO, 16, ro_size, '.rodata.frontend'), (RO + ro_size, 16 + ro_size, 16, '.rodata.window_end')],
                    'data': struct.pack('<4I', *words) + bytes(ro) + tail.ljust(16, b'\0')}
        self.starts = []
        self.relocs = relocs
        self.symtab = {5: ('SECTION', '2'), 6: ('OBJECT', '2'), 7: ('SECTION', '3'), 8: ('SECTION', '4')}
        self.sections = {1: ('.text', 'PROGBITS', 'AX', TEXT, 16), 2: ('.rodata.frontend', 'PROGBITS', 'A', RO, ro_size),
                         3: ('.rodata.window_end', 'PROGBITS', 'WA', RO + ro_size, 16), 4: ('.bss', 'NOBITS', 'WA', 0x9000, 16)}
        self.path = 'stub'
        self.named = named
        self.mixed, self.letter_at = {n for _, _, n in named if sum(m == n for _, _, m in named) > 1}, {(a, n): l for a, _, n, l in kinds}

    def locate(self, addr):
        for start, size, name in self.named:
            if start <= addr < start + size:
                return (name, addr - start)
        return None


def digest(image, strings, qualify=None):
    i = object.__new__(hotcode.Images)
    i.a = i.b = image
    return i.fingerprint('new', TEXT, 16, i.string_slots('new', TEXT, 16, strings), qualify=qualify)


def fails(image, strings):
    try:
        digest(image, strings)
    except ValueError:
        return True
    return False


LDR, BX = 0xe59f0004, 0xe12fff1e
S = {'8': 'hello'}                                              # the literal at +8 is a reviewed string
base = Stub([LDR, BX, 0x2010, 0x2010], {0x2010: b'hello\0'}, {TEXT + 8: ABS})
moved = Stub([LDR, BX, 0x2020, 0x2010], {0x2020: b'hello\0', 0x2010: b'hello\0'}, {TEXT + 8: ABS})
assert digest(base, S) == digest(moved, S)                      # a moved string keeps the digest
assert digest(base, S) != digest(Stub([LDR, BX, 0x2020, 0x2020], {0x2020: b'hello\0'}, {TEXT + 8: ABS}), S)   # the unlisted word at +12 still counts raw
assert fails(Stub([LDR, BX, 0x2020, 0x2010], {0x2020: b'world\0'}, {TEXT + 8: ABS}), S)           # a changed string
assert digest(base, S) != digest(Stub([LDR + 4, BX, 0x2010, 0x2010], {0x2010: b'hello\0'}, {TEXT + 8: ABS}), S)   # a changed instruction
assert digest(Stub([LDR, 0x00002001, 0x2010, 0x2010], {0x2010: b'hello\0'}, {TEXT + 8: ABS}), S) != \
       digest(Stub([LDR, 0x00002002, 0x2010, 0x2010], {0x2010: b'hello\0'}, {TEXT + 8: ABS}), S)  # an address-like opcode over unnamed zero-filled rodata
assert digest(base, S) != digest(Stub([LDR, BX, 0x2010, 0x2020], {0x2010: b'hello\0'}, {TEXT + 8: ABS}), S)   # an unrelocated scalar that looks like an address: raw
assert fails(Stub([LDR, BX, 0x2010, 0x2010], {0x2010: b'helloX\0'}, {TEXT + 8: ABS}), S)           # the same letters, no NUL (the next object begins there)
assert fails(Stub([LDR, BX, 0x203b, 0x2010], {0x203b: b'hello'}, {TEXT + 8: ABS}, ro_size=64), S)  # ... or the section ends first
assert digest(Stub([LDR, BX, 0x2014, 0x2010], {0x2010: b'not hello\0'}, {TEXT + 8: ABS}), S) == digest(base, S)   # the tail of a merged string is the string
assert digest(Stub([LDR, BX, 0x2030, 0x2010], {}, {TEXT + 8: ABS}), {'8': ''}) == \
       digest(Stub([LDR, BX, 0x2031, 0x2010], {}, {TEXT + 8: ABS}), {'8': ''})                    # the empty string is a NUL
assert fails(Stub([LDR, BX, 0x2010, 0x2010], {0x2010: b'hello\0'}, {}), S)                           # a listed word with no relocation (a scalar)
assert fails(Stub([LDR, BX, 0x2010, 0x2010], {0x2010: b'hello\0'}, {TEXT + 8: ('R_ARM_ABS32', 8)}), S)
assert fails(Stub([LDR, BX, 0x2010, 0x2010], {0x2010: b'hello\0'}, {TEXT + 8: ('R_ARM_REL32', 5)}), S)
# the pointer is bound to its section: a named object's bytes, a symbol that only looks like the section, another section, the section's edge
assert fails(Stub([LDR, BX, 0x2010, 0x2010], {0x2010: b'hello\0'}, {TEXT + 8: ABS}, named=[(0x2008, 16, 'menu_names')]), S)   # inside a named object
assert fails(Stub([LDR, BX, 0x2010, 0x2010], {0x2010: b'hello\0'}, {TEXT + 8: ('R_ARM_ABS32', 6)}), S)                      # relocated against an object symbol, not the section symbol
assert fails(Stub([LDR, BX, 0x2040, 0x2010], {}, {TEXT + 8: ('R_ARM_ABS32', 7)}, tail=b'hello\0'), S)                                         # .rodata.window_end: a writable section
assert fails(Stub([LDR, BX, 0x2040, 0x2010], {}, {TEXT + 8: ABS}, tail=b'hello\0'), S)                                                         # the string lies in the next section, not .rodata.frontend
assert fails(Stub([LDR, BX, 0x203c, 0x2010], {0x203c: b'hel'}, {TEXT + 8: ABS}, ro_size=64), S)                              # the NUL would be past the end of the section
assert fails(base, {'0': 'hello'}) and fails(base, {'12': 'hello'}) and fails(base, {'16': 'hello'}) and fails(base, {'2': 'hello'})   # an instruction, a scalar, outside, unaligned

# a name with definitions of more than one class: the text function and the bss variable of one name, the global and the local memcpy.
# The entry lists the names it qualifies (new_kind_names, fixed when it was recorded); they are qualified whether or not another definition exists.
def bl(at, goal):
    return 0xeb000000 | (((goal - (at + 8)) >> 2) & 0xffffff)
POLL, MEMCPY = [(0x3000, 16, 'input_poll_cb', 'T'), (0x9000, 16, 'input_poll_cb', 'B')], [(0x3100, 16, 'memcpy', 'T'), (0x1100, 16, 'memcpy', 't')]
def digest_of(word0, word1, kinds, qualify):
    named = [(a, z, n) for a, z, n, _ in kinds]
    stub = Stub([word0, word1, 0x2010, 0x2010], {0x2010: b'hello\0'}, {TEXT + 8: ABS}, named=named, kinds=kinds)
    i = object.__new__(hotcode.Images); i.a = i.b = stub
    return i.fingerprint('new', TEXT, 16, i.string_slots('new', TEXT, 16, S), qualify=qualify)
none, listed = None, frozenset({'input_poll_cb', 'memcpy'})
call = lambda t: bl(TEXT + 4, t)
assert digest_of(LDR, 0x3000, POLL, none) == digest_of(LDR, 0x9000, POLL, none)                      # by name alone the function pointer and the variable are one (the old hash)
assert digest_of(LDR, 0x3000, POLL, listed) != digest_of(LDR, 0x9000, POLL, listed)                  # listed, they differ
assert digest_of(LDR, call(0x3100), MEMCPY, listed) != digest_of(LDR, call(0x1100), MEMCPY, listed)  # the global memcpy and the local one differ
assert digest_of(LDR, 0x3000, POLL, listed) != digest_of(LDR, 0x3008, POLL, listed)                  # (an offset into the same symbol still differs)
# the digest does not depend on what else is in the image: the other definition of a listed name leaves, or one arrives under an unrelated name
assert digest_of(LDR, 0x3000, POLL[:1], listed) == digest_of(LDR, 0x3000, POLL, listed)
assert digest_of(LDR, 0x3000, POLL + [(0x4000, 16, 'unrelated', 'T'), (0x9100, 16, 'unrelated', 'B')], listed) == digest_of(LDR, 0x3000, POLL, listed)
# a referenced name that has several kinds of definition here but is not listed is an error, whatever the digest would be
try:
    digest_of(LDR, 0x3000, POLL, frozenset({'memcpy'}))
except ValueError as error:
    assert 'input_poll_cb' in str(error) and 'new_kind_names' in str(error), error
else:
    raise SystemExit('an unlisted ambiguous target must fail')
i = object.__new__(hotcode.Images); i.a = i.b = Stub([LDR, 0x3000, 0x2010, 0x2010], {0x2010: b'hello\0'}, {TEXT + 8: ABS}, named=[(a, z, n) for a, z, n, _ in POLL], kinds=POLL)
assert i.kind_names('new', TEXT, 16) == ['input_poll_cb']                                           # what the recorder writes
assert digest(base, S, frozenset()) == digest(base, S, None) and digest(moved, S, frozenset()) == digest(base, S, frozenset())   # a name with one kind of definition: the digest is unchanged

# what the gate tells a future author: the unlisted unnamed strings, and what a failing slot saw
i = object.__new__(hotcode.Images); i.a = i.b = base
assert i.unnamed_strings('new', TEXT, 16) == {8: b'hello'} and i.unnamed_strings('new', TEXT, 16, skip=('8',)) == {}
try:
    digest(Stub([LDR, BX, 0x2010, 0x2010], {0x2010: b'helloX\0'}, {TEXT + 8: ABS}), S)
except ValueError as error:
    assert "'hello'" in str(error) and "b'helloX'" in str(error) and '+0x8' in str(error), error
else:
    raise SystemExit('a string that runs on must fail')

# the manifest loader
e = {'gate': 'frontend', 'reason': 'r', 'evidence': 'e', 'base': {'size': 16, 'fingerprint': 'a' * 64},
     'new': {'size': 16, 'fingerprint': 'b' * 64}, 'new_literal_strings': {'8': 'hello'}, 'new_hash': 'release-relative'}
with tempfile.TemporaryDirectory() as d:
    p = Path(d) / 'manifest.json'
    os.environ['ACCEPTED_CHANGES'] = str(p)

    def errors_of(entry):
        p.write_text(json.dumps({'functions': {'fn': entry}}))
        errors = []
        accepted.load(entry['gate'], errors)
        return errors
    assert not errors_of(e)
    assert errors_of(dict(e, constants='by-content')) and errors_of(dict(e, misspelt=1))             # unknown keys, including a retired one
    assert errors_of(dict(e, new_hash='anything'))
    assert not errors_of(dict(e, new_kind_names=['input_poll_cb', 'memcpy']))                                  # the recorded names: sorted, distinct
    assert errors_of(dict(e, new_kind_names=['memcpy', 'input_poll_cb'])) and errors_of(dict(e, new_kind_names=[])) and errors_of(dict(e, new_kind_names=['a b']))
    v = copy.deepcopy(e); del v['new_hash']; assert errors_of(dict(v, new_kind_names=['memcpy']))
    v = copy.deepcopy(e); del v['new_literal_strings']; assert errors_of(v)                          # a hash switch without slots
    assert errors_of(dict(e, gate='system')) and errors_of(dict(e, gate='core'))                     # frontend only
    assert errors_of(dict(e, new_literal_strings={'8': 'a\0b'})) and errors_of(dict(e, new_literal_strings={'6': 'a'}))
    assert errors_of(dict(e, base={'size': 16, 'fingerprint': 'a' * 64, 'extra': 1}))                    # exact fields of base and new
    assert errors_of(dict(e, new={'size': 16}))
    p.write_text(json.dumps({'functions': {'fn': e}}).replace('"8": "hello"', '"8": "hello", "8": "world"'))   # a duplicate object key is not "the last one wins"
    errors = []; accepted.load('frontend', errors); assert errors and 'duplicate key' in errors[0], errors
    p.write_text('{"functions": {"fn": %s, "fn": %s}}' % (json.dumps(e), json.dumps(e)))
    errors = []; accepted.load('frontend', errors); assert errors, errors
    v = dict(e); del v['new_hash']; assert not errors_of(v)                                          # the frozen contract is still its own entry kind
print('reviewed string slots: ok')
