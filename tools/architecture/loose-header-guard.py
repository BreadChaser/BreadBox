#!/usr/bin/env python3
"""One save rule for loose-header files (issue #9; reviews of f4578dda..e04287ac), enforced at every save entry point.

A loose-header file (gba_cart_loose_header: listed only by mGBA's header rule, e.g. a ROM hack) adopts no old save,
Continue or postcard, is asked nothing, marks nothing it does not own, and is never a peer or claimant (before any
check budget). Favorites and play time are out of scope (cosmetic; ownership-round3/SIMPLIFY-review.md). This guard
fails when a save entry or a library walk does not consult the one predicate, consults it without using the result in
a condition, or consults it only after it has counted, checked or adopted; and when a new public gba_legacy_* entry
(any return type) is not classified here. `--self-test` (run by host-tests) proves it catches each of those mistakes."""
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]   # tools/architecture/ -> repo
sys.path.insert(0, str(ROOT / 'tests/look_equivalence'))
from extract import function

PREDICATE = 'gba_cart_loose_header'
FILES = {'cart': 'systems/gba/gba_cart.c', 'legacy': 'systems/gba/gba_legacy.c'}
ADOPTING = {'gba_legacy_import': 'gba_legacy_import', 'gba_legacy_replace': 'gba_legacy_replace',
            'gba_legacy_continue_peek': 'continue_search'}   # entry -> the function that must consult the predicate
READING_ONLY = {'gba_legacy_continue_forget', 'gba_legacy_complete', 'gba_legacy_preferred',
                'gba_legacy_save_copies_absent', 'gba_legacy_find_names',
                'gba_legacy_claim_source', 'gba_legacy_claim_path'}
# statements that adopt, read old families, claim, or count/check peers
ADOPTION = ('receipt_read(', 'run_import(', 'revisit(', 'copy_family(', 'scan_families(', 'claim_family(',
            'previous_in_library(', 'gba_legacy_complete(', 'gba_saveid_preferred(', 'receipt_path(', 'safe_write(',
            'family_continue(', 'opendir(')
COUNTING = ('work.total++', 'work->total++', 'candidate(', 'peer_identity(', 'peer_cache_key(', 'titles[')


def statement(body, pos):
    start = max(body.rfind(';', 0, pos), body.rfind('{', 0, pos), body.rfind('}', 0, pos)) + 1
    ends = [i for i in (body.find(';', pos), body.find('{', pos)) if i >= 0]
    return body[start:min(ends) if ends else len(body)].strip()


def in_condition(body, pos):
    s = statement(body, pos)
    return bool(re.match(r'(if|while|return)\b', s)) or '?' in s


def consults(body, call, before, where, errors):
    """call must occur, every occurrence in a condition, the first before any `before` token."""
    found = [m.start() for m in re.finditer(re.escape(call), body)]
    if not found:
        errors.append(f'{where}: does not consult {call}')
        return
    for pos in found:
        if not in_condition(body, pos):
            errors.append(f'{where}: the result of {call} is not used in a condition')
    first = min((body.find(t) for t in before if body.find(t) >= 0), default=None)
    if first is not None and found[0] > first:
        errors.append(f'{where}: {call} is consulted only after it has counted, checked or adopted')


def check(text):
    errors = []
    cart, legacy = text['cart'], text['legacy']
    if cart.count('bool ' + PREDICATE + '(') != 1:
        errors.append('gba_cart.c: the predicate must be defined exactly once')
    for rel, body in text.get('all', {}).items():
        if 'gba_cart_nintendo_header' in body:
            errors.append(f'{rel}: a second header predicate (use {PREDICATE})')
    # every public gba_legacy_* entry, whatever it returns, is classified
    public = set(re.findall(r'^(?!static\b)(?:PSX3D_COLD\s+)?[A-Za-z_][\w \t*]*?\b(gba_legacy_\w+)\s*\([^;{}]*\)\s*\{',
                            legacy, re.M))
    unclassified = public - set(ADOPTING) - READING_ONLY
    if unclassified:
        errors.append(f'gba_legacy.c: unclassified public entries {sorted(unclassified)} (classify them in '
                      f'tools/architecture/{Path(__file__).name})')
    for entry, consulted in ADOPTING.items():
        if consulted != entry and consulted + '(' not in function(legacy, entry):
            errors.append(f'gba_legacy.c {entry}: does not reach {consulted}')
        consults(function(legacy, consulted), PREDICATE + '(', ADOPTION, f'gba_legacy.c {consulted}', errors)
    # every walk over the library skips loose-header peers before counting or checking them
    for name in sorted(set(re.findall(r'^(?:static\s+)?(?:PSX3D_COLD\s+)?[\w \t*]+?\b(\w+)\s*\([^;{]*\)\s*\{', legacy, re.M))):
        if name in ('library_entry', 'loose_peer'):
            continue
        try:
            body = function(legacy, name)
        except AssertionError:
            continue
        for walk in re.finditer(r'library_entry\(', body):
            rest = body[walk.end():]
            skip = rest.find('loose_peer(')
            counted = min((rest.find(t) for t in COUNTING if rest.find(t) >= 0), default=-1)
            nxt = rest.find('library_entry(')
            if skip < 0 or (nxt >= 0 and skip > nxt):
                errors.append(f'gba_legacy.c {name}: a library walk without a loose-header skip')
            elif not in_condition(rest, skip):
                errors.append(f'gba_legacy.c {name}: the result of loose_peer is not used in a condition')
            elif counted >= 0 and counted < skip:
                errors.append(f'gba_legacy.c {name}: a library walk counts or checks a peer before skipping loose-header ones')
    consults(function(legacy, 'loose_peer'), PREDICATE + '(', (), 'gba_legacy.c loose_peer', errors)
    for rel, body in text.get('gba', {}).items():
        if Path(rel).name not in ('gba_saveid.c', 'gba_legacy.c') and re.search(r'gba_legacy_(import|replace)\(', body):
            errors.append(f'{rel}: calls a legacy adoption entry outside the save identity')
    return errors


def load():
    text = {k: (ROOT / v).read_text() for k, v in FILES.items()}
    text['all'] = {str(p.relative_to(ROOT)): p.read_text(errors='replace')
                   for d in ('systems', 'app') for p in (ROOT / d).rglob('*.[ch]')}
    text['gba'] = {str(p.relative_to(ROOT)): p.read_text() for p in sorted((ROOT / 'systems/gba').glob('*.c'))}
    return text


def self_test():
    """Each known mistake, applied to the real sources, must be caught."""
    def mutated(key, old, new):
        text = load()
        assert text[key].count(old) == 1, (key, old[:60])
        text[key] = text[key].replace(old, new)
        return check(text)
    cases = {
        'a discarded predicate result':
            ('legacy', 'if (gba_cart_loose_header(cart->header)) { strcpy(preferred, id); return true; }',
             '(void)gba_cart_loose_header(cart->header);'),
        'a check placed after counting':
            ('legacy', 'if (!claims || loose_peer(&peer)) continue;\n        work.total++;',
             'if (!claims) continue;\n        work.total++;\n        if (loose_peer(&peer)) continue;'),
        'an unclassified public entry returning unsigned':
            ('legacy', 'bool gba_legacy_complete(const char *id)',
             'unsigned gba_legacy_adopt_count(const char *p) { (void)p; return 0; }\nbool gba_legacy_complete(const char *id)'),
        'a library walk without the skip':
            ('legacy', 'if (!claims || loose_peer(&peer)) continue;', 'if (!claims) continue;'),
        'an import that consults the predicate after reading old files':
            ('legacy', 'if (gba_cart_loose_header(cart->header)) { strcpy(preferred, id); return true; }\n',
             ''),
    }
    for name, (key, old, new) in cases.items():
        assert mutated(key, old, new), f'the guard missed {name}'
    print(f'loose-header guard self-test: {len(cases)} planted mistakes caught PASS')


if '--self-test' in sys.argv:
    self_test()
errors = check(load())
assert not errors, '\n'.join(errors)
print('loose-header save rule: one predicate, results used in conditions before any counting or adoption; import, '
      'replacement, Home preview and every peer walk PASS')
