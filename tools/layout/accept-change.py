#!/usr/bin/env python3
"""Print accepted-changes.json stubs for functions whose code changed on purpose.
accept-change.py [--strings JSON | --list-strings] --gate frontend|system|core BASE.elf NEW.elf NAME...
--list-strings prints every unnamed string a function's literal pool points at (offset: text) for review; --strings
'{"offset": "text", ...}' records those reviewed slots (frontend): the function keeps its release-relative hash and takes only
them by what they say, so a link that moves the strings does not move the record
Fills in sizes and fingerprints; reason and evidence are left empty on purpose and must be
written by the reviewer (the gate rejects an entry without them)."""
import json, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import accepted, compare, hotcode
a = sys.argv[1:]
strings, listing = None, False
if a[:1] == ['--strings']: strings, a = json.loads(a[1]), a[2:]
elif a[:1] == ['--list-strings']: listing, a = True, a[1:]
if len(a) < 5 or a[0] != '--gate' or a[1] not in accepted.GATES:
    sys.exit(__doc__)
gate, base, new, names = a[1], a[2], a[3], a[4:]
if strings and gate != 'frontend': sys.exit('--strings: frontend gate only')
img = hotcode.Images(base, new)
bd, nd = hotcode.defs(base), hotcode.defs(new)
out = {}
for name in names:
    if name not in bd or name not in nd:
        sys.exit(f'{name}: not a function in both images')
    (ba, bs), (na, ns) = bd[name][0], nd[name][0]
    if gate == 'core':
        if len(bd[name]) != 1 or bd[name] != nd[name]:
            sys.exit(f'{name}: core function must be unique and keep its address and size')
        before = compare.code_fingerprint(img.A, ba, bs)
        after = compare.code_fingerprint(img.B, na, ns)
    elif listing:
        for offset, text in img.unnamed_strings('new', na, ns).items():
            print(f'{name}+{offset:#x}: {text!r}')
        continue
    elif strings:
        before = img.fingerprint('base', ba, bs)
        kinds = img.kind_names('new', na, ns)
        after = img.fingerprint('new', na, ns, img.string_slots('new', na, ns, strings), qualify=frozenset(kinds))
    else:
        before, after = img.fingerprint('base', ba, bs), img.fingerprint('new', na, ns)
    out[name] = {'gate': gate, 'reason': '', 'evidence': '',
                 'base': {'size': bs, 'fingerprint': before},
                 'new': {'size': ns, 'fingerprint': after}}
    if strings:
        out[name].update(new_literal_strings=strings, new_hash='release-relative')
        if kinds: out[name]['new_kind_names'] = kinds
    if ba & 4095 != na & 4095:
        out[name]['new_page_offset'] = na & 4095
        out[name]['page_reason'] = ''
        if out[name]['base'] == out[name]['new']:
            out[name]['change'] = 'page-only'
print(json.dumps(out, indent=1))
