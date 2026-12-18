"""Reviewed per-function changes for the frontend, system and PS1 core gates.

An intentional change to a pinned function is accepted only through an entry that records,
for that one function: why, what evidence supports it, and the exact before/after
(size + code fingerprint). The entry matches only that
pair: if the baseline function is not the recorded `base`, or the candidate drifts from
the recorded `new`, or the function did not change at all, the gate fails. Page offsets
stay pinned (the base page) unless the entry names `new_page_offset` with a `page_reason`.
Print a stub for a changed function with tools/layout/accept-change.py."""
import json, os, re
from pathlib import Path

HERE = Path(__file__).resolve().parent
GATES = ('frontend', 'system', 'core')
KEYS = {'gate', 'reason', 'evidence', 'base', 'new', 'change', 'new_page_offset', 'page_reason', 'symbol',
        'new_literal_strings', 'new_hash', 'new_kind_names'}


def manifest_path():
    return Path(os.environ.get('ACCEPTED_CHANGES') or HERE / 'accepted-changes.json')


def profile_path():
    """A layout profile's own records (folders by default, empty for loose). Its entries replace the
    manifest's entries of the same key for that build only, so a change that exists only in that profile never
    touches the default build's records."""
    default = None if os.environ.get('ACCEPTED_CHANGES') else HERE / 'accepted-changes-folders.json'
    p = os.environ.get('ACCEPTED_CHANGES_PROFILE', default)
    return Path(p) if p else None


def _text(v):
    return isinstance(v, str) and bool(v.strip())


def _no_duplicates(pairs):
    keys = [k for k, _ in pairs]
    if len(keys) != len(set(keys)):
        raise ValueError('duplicate key ' + repr(next(k for k in keys if keys.count(k) > 1)))
    return dict(pairs)


def load(gate, errors):
    """{name: entry} of this gate; validation problems are appended to errors."""
    try:
        data = json.loads(manifest_path().read_text(), object_pairs_hook=_no_duplicates)
        functions = data['functions']
        assert isinstance(functions, dict)
    except Exception as e:
        errors.append(f'accepted-changes manifest {manifest_path()} unusable: {e}')
        return {}
    if profile_path():
        try:
            extra = json.loads(profile_path().read_text())['functions']
            assert isinstance(extra, dict)
            functions = {**functions, **extra}
        except Exception as e:
            errors.append(f'accepted-changes profile {profile_path()} unusable: {e}')
            return {}
    mine = {}
    for entry_key, e in functions.items():
        name = e.get('symbol', entry_key) if isinstance(e,dict) else entry_key
        if not isinstance(name,str) or not re.fullmatch(r'[A-Za-z_.$][A-Za-z0-9_.$]*',name):
            errors.append(f'accepted-changes: {entry_key}: invalid symbol');continue
        if not isinstance(e, dict) or e.get('gate') not in GATES:
            errors.append(f'accepted-changes: {name}: needs "gate": one of {GATES}')
            continue
        if e.get('change', 'code') not in ('code', 'page-only'):
            errors.append(f'accepted-changes: {name}: unknown change kind')
        if e.get('change') == 'page-only' and ('new_page_offset' not in e or not _text(e.get('page_reason'))):
            errors.append(f'accepted-changes: {name}: page-only needs an explicit offset and page_reason')
        for key in ('reason', 'evidence'):
            if not _text(e.get(key)):
                errors.append(f'accepted-changes: {name}: needs a non-empty "{key}"')
        for key in ('reason', 'page_reason'):
            if isinstance(e.get(key), str) and re.search(r'\{[^{}]*\}', e[key]):
                errors.append(f'accepted-changes: {name}: unresolved placeholder in "{key}"')
        for side in ('base', 'new'):
            s = e.get(side)
            if not (isinstance(s, dict) and set(s) == {'size', 'fingerprint'} and isinstance(s.get('size'), int) and s['size'] > 0
                    and isinstance(s.get('fingerprint'), str) and re.fullmatch(r'[0-9a-f]{64}', s['fingerprint'])):
                errors.append(f'accepted-changes: {name}: "{side}" needs size and a sha256 fingerprint')
        unknown = sorted(set(e) - KEYS)
        if unknown:
            errors.append(f'accepted-changes: {name}: unknown key {unknown}')
        if 'new_hash' in e and not (e['new_hash'] == 'release-relative' and 'new_literal_strings' in e):
            errors.append(f'accepted-changes: {name}: "new_hash" is only "release-relative", beside "new_literal_strings"')
        kinds = e.get('new_kind_names', [])
        if 'new_kind_names' in e and not (e.get('new_hash') == 'release-relative' and isinstance(kinds, list) and kinds
                                          and all(isinstance(k, str) and re.fullmatch(r'[A-Za-z_.$][A-Za-z0-9_.$]*', k) for k in kinds)
                                          and kinds == sorted(set(kinds))):
            errors.append(f'accepted-changes: {name}: "new_kind_names" is a sorted list of distinct symbol names, beside new_hash release-relative')
        if 'new_literal_strings' in e:
            strings = e['new_literal_strings']
            size = e.get('new', {}).get('size', 0) if isinstance(e.get('new'), dict) else 0
            if not (e['gate'] == 'frontend' and isinstance(size, int) and isinstance(strings, dict)
                    and strings and all(re.fullmatch(r'0|[1-9][0-9]{0,6}', k) and int(k) % 4 == 0
                                        and int(k) + 4 <= size and isinstance(v, str) and v.isascii()
                                        and '\0' not in v for k, v in strings.items())):
                errors.append(f'accepted-changes: {name}: expected frontend string literals at aligned new-body offsets')
        if 'new_page_offset' in e and not (isinstance(e['new_page_offset'], int) and 0 <= e['new_page_offset'] < 4096
                                           and e['new_page_offset'] % 4 == 0 and _text(e.get('page_reason'))):
            errors.append(f'accepted-changes: {name}: new_page_offset needs a 4-aligned page offset and a "page_reason"')
        if e.get('gate') == gate:
            if name in mine:errors.append(f'accepted-changes: duplicate {gate} symbol {name}')
            mine[name] = e
    return mine


def judge(name, entry, base, new, new_pages):
    """base/new = (address, size, fingerprint). Returns None when the entry accepts exactly
    this change, else the reason it does not."""
    if (base[1], base[2]) != (entry['base']['size'], entry['base']['fingerprint']):
        return f'{name}: the baseline function is not the recorded "base" (size {base[1]}); the baseline moved, re-review the entry'
    if (new[1], new[2]) != (entry['new']['size'], entry['new']['fingerprint']):
        return f'{name}: candidate differs from the accepted change (size {new[1]}, fingerprint {new[2][:12]}, accepted {entry["new"]["size"]}/{entry["new"]["fingerprint"][:12]}): re-review it'
    unchanged = base[1:] == new[1:]
    if entry.get('change') == 'page-only':
        if not unchanged:
            return f'{name}: page-only entry cannot accept code or size changes'
        if base[0] & 4095 == new[0] & 4095:
            return f'{name}: stale page-only entry: the page offset did not change'
        if 'new_page_offset' not in entry or not _text(entry.get('page_reason')):
            return f'{name}: page-only entry needs explicit offset and page_reason'
    elif unchanged:
        return f'{name}: accepted change but the function is unchanged: delete the entry'
    want = entry.get('new_page_offset', base[0] & 4095)
    if want not in new_pages:
        return f'{name}: page offset {sorted(new_pages)} but the accepted change expects {want:#x}'
    return None
