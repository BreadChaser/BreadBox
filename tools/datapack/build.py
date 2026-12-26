#!/usr/bin/env python3
"""Assemble a data pack (docs/data-pack.md): the section files and the manifest the app fetches.

    python3 -I tools/datapack/build.py --out DIR --pack N --date YYYY-MM-DD [--app-min N]
        [--cheats DIR] [--presets DIR] [--preset-schema N] [--cover-presets FILE] [--only NAME,NAME] [--newer-than N]
    python3 -I tools/datapack/build.py --out DIR --pack N --date YYYY-MM-DD --builtin    # the off switch

--cheats holds ps1.bbc, gba.bbc, gb.bbc and optional nes.bbc (tools/cheats/pack.py writes them); --presets
holds the preset files (default assets/romfs/presets). --cover-presets is an optional .bbcp box-art preset file
(tools/presets/cover_presets.py); omit it and the pack has no cover-presets section, so existing builds stay
byte-identical. --preset-schema defaults to PRESET_SCHEMA_VERSION in
include/breadbox/preset_pack.h. DIR must not exist or be empty. The same inputs and numbers give the same bytes. The folder
is checked with validate.py before the command succeeds, and the manifest is written last. Publishes nothing.
"""
import argparse
import hashlib
import os
import pathlib
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import validate  # noqa: E402

REPO = pathlib.Path(__file__).resolve().parents[2]
CHEAT_FILES = {'cheats-ps1': 'ps1.bbc', 'cheats-gba': 'gba.bbc', 'cheats-gb': 'gb.bbc', 'cheats-nes': 'nes.bbc'}


def fail(msg):
    sys.exit('datapack build: ' + msg)


def source(path, cap):
    try:
        data = validate.bounded_read(path, cap)
    except OSError as e:
        fail(str(e))
    if len(data) > cap:
        fail('%s exceeds %d bytes' % (path, cap))
    return data


def settings_archive(folder, cap):
    """VERSION first, then every *.ini but defaults.ini by name."""
    names = sorted(p.name for p in folder.glob('*.ini') if p.name != 'defaults.ini')
    out = bytearray(b'PSX3D-PRESETS 1\n')
    if len(names) >= validate.SETTINGS_FILES_MAX:
        fail('too many game settings files')
    for name in [validate.SETTINGS_VERSION_FILE] + names:
        room = cap - len(out) - len(b'END\n')
        data = source(folder / name, max(0, min(validate.SETTINGS_FILE_MAX, room)))
        entry = b'%s %d\n' % (name.encode(), len(data))
        if len(entry) + len(data) > room:
            fail('game settings archive exceeds its size limit')
        out.extend(entry)
        out.extend(data)
    out += b'END\n'
    return bytes(out)


def settings_numbers(folder, schema):
    version_text = source(folder / validate.SETTINGS_VERSION_FILE, 7)
    if not re.fullmatch(rb'[1-9][0-9]{0,5}\n', version_text):
        fail('VERSION must be one positive number and a newline')
    d = re.search(r'^defaults_version\s*=\s*(\d+)\s*$', source(folder / 'defaults.ini', validate.SETTINGS_FILE_MAX).decode('utf-8'), re.M)
    if not d:
        fail('defaults.ini has no defaults_version')
    return int(version_text), schema, int(d.group(1))


def manifest_text(pack, day, app_min, builtin, sections):
    def one(s):
        keys = ('name', 'format', 'size', 'sha256', 'file') + tuple(k for k in validate.SETTINGS_ONLY if k in s)
        return '{' + ','.join('"%s":%s' % (k, '"%s"' % s[k] if isinstance(s[k], str) else s[k]) for k in keys) + '}'
    return '{"format":1,"pack":%d,"date":"%s","app_min":%d,"builtin":%s,"sections":[%s]}\n' % (
        pack, day, app_min, 'true' if builtin else 'false', ','.join(one(s) for s in sections))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--out', required=True, type=pathlib.Path)
    ap.add_argument('--pack', required=True, type=int)
    ap.add_argument('--date', required=True)
    ap.add_argument('--app-min', type=int, default=0)
    ap.add_argument('--cheats', type=pathlib.Path, default=REPO / 'assets/romfs/cheats')
    ap.add_argument('--presets', type=pathlib.Path, default=REPO / 'assets/romfs/presets')
    ap.add_argument('--preset-schema', type=int)
    ap.add_argument('--cover-presets', type=pathlib.Path, help='a .bbcp box-art preset file (tools/presets/cover_presets.py); omitted, the pack has no cover-presets section')
    ap.add_argument('--only', help='comma separated section names (default: every section whose input exists)')
    ap.add_argument('--builtin', action='store_true', help='a pack with no sections that sends every app back to its built-in data')
    ap.add_argument('--newer-than', type=int, help='refuse a pack number that is not above this (the last published one)')
    a = ap.parse_args()

    if a.out.exists() and any(a.out.iterdir()):
        fail('%s is not empty' % a.out)
    sections, files = [], {}
    room = validate.PACK_TOTAL_MAX
    if not a.builtin:
        only = set(a.only.split(',')) if a.only else None
        known = set(CHEAT_FILES) | {'game-settings', 'cover-presets'}
        if only and only - known:
            fail('unknown section(s): ' + ', '.join(sorted(only - known)))
        for name, fname in CHEAT_FILES.items():
            if only is not None and name not in only:
                continue
            p = a.cheats / fname
            if not p.is_file():
                if only is not None:
                    fail('%s is missing' % p)
                continue
            data = source(p, min(room, validate.SECTION_CAP[name]))
            room -= len(data)
            sections.append({'name': name, 'format': validate.CHEAT_FORMAT, 'file': 'cheats-%s.bbc' % name[7:],
                             '_bytes': data})
        if (only is None or 'game-settings' in only) and (a.presets / 'defaults.ini').is_file():
            schema = a.preset_schema
            if not schema:
                header = (REPO / 'include/breadbox/preset_pack.h').read_text()
                schema = int(re.search(r'^#define PRESET_SCHEMA_VERSION (\d+)$', header, re.M).group(1))
            version, schema, defaults = settings_numbers(a.presets, schema)
            sections.append({'name': 'game-settings', 'format': validate.SETTINGS_FORMAT, 'file': 'game-settings.pack',
                             'version': version, 'schema': schema, 'defaults': defaults, '_bytes': settings_archive(a.presets, min(room, validate.SECTION_CAP['game-settings']))})
        elif only is not None and 'game-settings' in only:
            fail('%s has no defaults.ini' % a.presets)
        if a.cover_presets:
            if only is None or 'cover-presets' in only:
                data = source(a.cover_presets, validate.SECTION_CAP['cover-presets'])
                room -= len(data)
                sections.append({'name': 'cover-presets', 'format': validate.COVER_PRESETS_FORMAT,
                                 'file': 'cover-presets.bbcp', '_bytes': data})
        elif only is not None and 'cover-presets' in only:
            fail('--only cover-presets needs --cover-presets FILE')
        if not sections:
            fail('nothing to put in the pack (use --builtin for the off switch)')
    for s in sections:
        data = s.pop('_bytes')
        s['size'] = len(data)
        s['sha256'] = hashlib.sha256(data).hexdigest()
        files[s['file']] = data

    text = manifest_text(a.pack, a.date, a.app_min, a.builtin, sections)
    a.out.mkdir(parents=True, exist_ok=True)
    for name, data in files.items():
        (a.out / name).write_bytes(data)
    (a.out / 'manifest.json').write_text(text)   # last: a half-written folder has no manifest
    problems = validate.validate(str(a.out), a.newer_than)
    if problems:
        for p in problems:
            print('datapack build: ' + p, file=sys.stderr)
        fail('the pack just built does not pass validate.py; it was left in %s for a look' % a.out)
    print('datapack build: pack %d, %d section(s), %d bytes of data in %s' % (
        a.pack, len(sections), sum(len(d) for d in files.values()), a.out))


if __name__ == '__main__':
    main()
