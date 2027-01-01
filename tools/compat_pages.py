#!/usr/bin/env python3
"""Compatibility pages from one data set.

Reads docs/compatibility/games.json (one entry per game) and docs/compatibility/features.json
(what works where) and writes:
  docs/compatibility.md                 index: feature tables, counts, links
  docs/compatibility/<system>.md        one table per system
and, with --wiki DIR, the same pages in GitHub wiki form.

  tools/compat_pages.py            write the pages
  tools/compat_pages.py --check    fail if a page does not match the data, or if a file-type row of
                                   the feature table disagrees with the extension lists in the code
"""
import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / 'docs/compatibility/games.json'
FEATURES = ROOT / 'docs/compatibility/features.json'
REPO_URL = 'https://github.com/BreadChaser/BreadBox'
HEADER = '<!-- Made from docs/compatibility/*.json by tools/compat_pages.py -->\n'

SYSTEMS = [  # id, page title, short title, wiki page
    ('ps1', 'PlayStation', 'PlayStation', 'Compatibility-PlayStation'),
    ('gba', 'Game Boy Advance', 'Game Boy Advance', 'Compatibility-Game-Boy-Advance'),
    ('gb', 'Game Boy and Game Boy Color', 'Game Boy / Color', 'Compatibility-Game-Boy'),
    ('nes', 'NES', 'NES', 'Compatibility-NES'),
]
FILES = {'ps1': 'playstation', 'gba': 'game-boy-advance', 'gb': 'game-boy', 'nes': 'nes'}
RATINGS = ['Perfect', 'Great', 'Playable', 'Not playable', "Doesn't start", 'Starts']
EVIDENCE = {'console', 'player-report', 'emulator'}
CONSOLES = (('old', 'Old 3DS'), ('new', 'New 3DS'))
FEATURE_SYSTEMS = (('ps1', 'PlayStation'), ('gba', 'Game Boy Advance'), ('gb', 'Game Boy / Color'), ('nes', 'NES'))
FEATURE_SHORT = (('ps1', 'PS1'), ('gba', 'GBA'), ('gb', 'GB'), ('nes', 'NES'))


def load():
    return json.loads(DATA.read_text(encoding='utf-8')), json.loads(FEATURES.read_text(encoding='utf-8'))


def sort_key(g):
    return (re.sub(r'[^a-z0-9]', '', g['title'].lower()), g.get('region', ''), g.get('revision', ''))


def esc(text):
    return text.replace('|', '\\|').replace('\n', ' ')


def issue_link(n, wiki=False):
    return f'[#{n}]({REPO_URL}/issues/{n})'


# ---------------------------------------------------------------- game cells
def headline_speed(c):
    """The speed shown in the cell: the newest measured version, Auto frameskip when it was measured, the slowest scene."""
    if not c['speed']:
        return None
    ver = c['speed'][-1]['version']
    rows = [s for s in c['speed'] if s['version'] == ver]
    auto = [s for s in rows if 'Auto' in s['setting']]
    rows = auto or rows
    return min(min(s['percent'], 100) for s in rows)


def rating_cell(c, wiki=False):
    """Text of one console column: the rating, the headline speed and a star for an emulator result."""
    r = c['rating']
    if not r:
        if c['evidence'] == 'player-report':
            return 'Reported' + (f' {issue_link(c["issue"], wiki)}' if c['issue'] else '')
        return '\u2013'
    star = '*' if c['evidence'] == 'emulator' else ''
    sp = headline_speed(c)
    speed = f', {sp}% speed' if sp is not None else ''
    link = f' {issue_link(c["issue"], wiki)}' if c['issue'] else ''
    return f'{r}{star}{speed}{link}'


def speed_one(s):
    pct = min(s['percent'], 100)
    setting = s['setting'].replace('Frameskip ', '').lower() if s['setting'].startswith('Frameskip ') else s['setting']
    out = f'{setting} {pct}%' if setting else (f'{pct}% on average' if s.get('worst') is not None else f'{pct}%')
    if s.get('worst') is not None:
        out += f', worst second {s["worst"]:g}%'
    return out


def speed_text(c):
    """All measured speeds of the newest measured version, grouped by scene."""
    if not c['speed']:
        return ''
    ver = c['speed'][-1]['version']
    rows = [s for s in c['speed'] if s['version'] == ver]
    scenes = []
    for s in rows:
        if s['scene'] not in scenes:
            scenes.append(s['scene'])
    parts = []
    for sc in scenes:
        mine = [s for s in rows if s['scene'] == sc]
        txt = ', '.join(speed_one(s) for s in mine)
        if mine and all(s['setting'].startswith('Frameskip ') for s in mine):
            txt = 'frameskip ' + txt
        parts.append(txt if sc == 'Start of the game' else f'{sc}: {txt}')
    return '; '.join(parts) + '.'


def note_cell(g):
    out = []
    for key, label in CONSOLES:
        c = g[key]
        bits = [c['note'], speed_text(c)]
        bits += [f'Earlier ({e["version"]}): {e["note"]}' for e in c.get('earlier', [])]
        text = ' '.join(b for b in bits if b).strip()
        # An emulator-only row has nothing to say but its version, which the key gives once.
        if c['evidence'] == 'emulator' and not text:
            continue
        if text or c['version']:
            short = label.replace(' 3DS', '')
            head = f'**{short}** ({c["version"]}):' if c['version'] else f'**{short}:**'
            out.append(f'{head} {text}'.rstrip(':').rstrip() if not text else f'{head} {text}')
    pc = g.get('pc')
    if pc:
        out.append(f'PC check ({pc["version"]}): {pc["note"] or "started."}')
    if g.get('tuned'):
        out.append('Tuned settings for ' + ' and '.join(dict(CONSOLES)[k] for k in g['tuned']) + '.')
    if g.get('note'):
        out.append(g['note'])
    return esc(' '.join(out))


def game_name(g):
    name = g['title']
    tags = [t for t in (g.get('revision', ''), g.get('region', '')) if t]
    if tags:
        name += ' (' + ', '.join(tags) + ')'
    return esc(name)


def console_result_cell(g, wiki=False):
    old_s = esc(rating_cell(g['old'], wiki))
    new_s = esc(rating_cell(g['new'], wiki))
    head = f'Old: {old_s} · New: {new_s}'
    notes = note_cell(g)
    return f'{head}<br>{notes}' if notes else head


def system_table(games, wiki=False):
    lines = ['| Game | Result |', '|---|---|']
    for g in sorted(games, key=sort_key):
        lines.append(f'| {game_name(g)} | {console_result_cell(g, wiki)} |')
    return '\n'.join(lines)


# ---------------------------------------------------------------- counts
def count(games):
    res = {}
    for key, _ in CONSOLES:
        c = {r: 0 for r in RATINGS}
        c['Starts (emulator only)'] = 0
        c['Reported, no rating'] = 0
        c['Not tested'] = 0
        for g in games:
            x = g[key]
            if x['rating']:
                if x['rating'] == 'Starts' and x['evidence'] == 'emulator':
                    c['Starts (emulator only)'] += 1
                else:
                    c[x['rating']] += 1
            elif x['evidence'] == 'player-report':
                c['Reported, no rating'] += 1
            else:
                c['Not tested'] += 1
        res[key] = c
    return res


def count_table(games):
    c = count(games)
    rows = RATINGS + ['Starts (emulator only)', 'Reported, no rating', 'Not tested']
    lines = ['| | Old 3DS | New 3DS |', '|---|---:|---:|']
    for r in rows:
        lines.append(f'| {r} | {c["old"][r]} | {c["new"][r]} |')
    lines.append(f'| **Games listed** | {len(games)} | {len(games)} |')
    pc = sum(1 for g in games if g.get('pc') and not g['old']['rating'] and not g['new']['rating'])
    if pc:
        lines.append('')
        lines.append(f'{pc} of these were checked only on a PC. They have no result for either console.')
    return '\n'.join(lines)


# ---------------------------------------------------------------- features
def is_no(v):
    return re.match(r'No\b', v) is not None


def feature_cell(v):
    if isinstance(v, str):
        return v
    old, new = v['old'], v['new']
    if old == new:
        return old
    if is_no(old) and new == 'Yes':
        return 'New only'
    if is_no(old) and new.startswith('Yes '):
        return 'New only ' + new[4:]
    return f'Old: {old}; New: {new}'


def note_numbers(feats):
    """Notes are numbered in the order their rows appear."""
    order = {}
    for grp in feats['groups']:
        for r in grp['rows']:
            for i in r.get('notes', []):
                order.setdefault(i, len(order) + 1)
    return order


def feature_summary(row):
    vals = [(short, feature_cell(row['cells'][sid])) for sid, short in FEATURE_SHORT]
    unique = {v for _, v in vals}
    if len(unique) == 1:
        v = next(iter(unique))
        return f'{v} (all four)'
    # Group systems that share the exact same cell value, preserving system order
    groups = []
    for short, v in vals:
        if v == '\u2014':
            continue
        if row.get('id', '').startswith('ext.') and v == 'No':
            continue
        for g_val, g_sys in groups:
            if g_val == v:
                g_sys.append(short)
                break
        else:
            groups.append((v, [short]))
    if not groups:
        return 'No (all four)'
    if len(groups) == 1 and len(groups[0][1]) == 4:
        return f'{groups[0][0]} (all four)'
    return '; '.join(f'{", ".join(sys_list)}: {v}' for v, sys_list in groups)


def feature_table(group, order):
    lines = [f'### {group["title"]}', '', '| Feature | Support |', '|---|---|']
    for r in group['rows']:
        label = esc(r['label'])
        if r.get('notes'):
            label += ' ' + ' '.join(f'[{order[i]}](#note-{order[i]})' for i in r['notes'])
        lines.append(f'| {label} | {esc(feature_summary(r))} |')
    return '\n'.join(lines)


def feature_notes(feats, order):
    lines = []
    for old, new in sorted(order.items(), key=lambda kv: kv[1]):
        lines.append(f'<a id="note-{new}"></a>**{new}.** {feats["notes"][str(old)]}')
        lines.append('')
    return '\n'.join(lines).rstrip()


# ---------------------------------------------------------------- pages
KEY = """**Ratings** (the same five as the [Game report form]({url}/issues/new/choose)):
Perfect (plays like the real thing), Great (small issues, fully playable),
Playable (noticeable problems, but you can finish it), Not playable (too slow or too broken),
Doesn't start. **Starts** means the game was only checked to start; it says nothing about how it plays.

- A star (\\*) marks a result seen in an emulator on a PC, not on a console (a test build made a few days before 0.9.0).
- **Reported** is a player report with no rating; the note says what was reported.
- \u2013 means nobody has tried this game on that console. It is not a bad sign.
- Old 3DS and New 3DS are always separate. A result on one never counts for the other.
- A player report counts only for the console, version and region it names.
- Speed is given only where it was measured on a console; the Notes say with which version. 100% is full speed.
  It was measured in the scene named, not over the whole game. "A build before 0.9.6" is a test build made while preparing 0.9.6.
- **Not tested** in the feature tables means it is in the program but nobody has tried it on a console yet.
  **\u2014** means it does not apply.
""".replace('{url}', REPO_URL)

PS1_INTRO = """BreadBox's PlayStation emulator comes from PSX3D 0.5.2. The start-up checks and player reports
below were made with PSX3D, on a PC; they are listed in the Notes column and give no rating for a console.

**Start-up checks (63 discs).** Each disc was started from scratch in a PC simulator for about 100 seconds of
game time with the built-in BIOS. A real BIOS ran the same discs for comparison. This checks that the game
starts and gets to the scene in the notes, not speed or sound. {reached} of {checked} reached their scene. Two did not:
**Gran Turismo** (hangs after its loading screen with the built-in BIOS) and **Mega Man Legends 2**
(black after the intro). These checks do not establish full playthroughs, sound or general battery-save
preservation. All checked discs are US (NTSC-U).

**Speed** on real consoles, scene by scene, is in [Performance](performance.md) (measured with 0.9.0).
Where a newer run on a console exists, the speed in this table is from that run. A speed is for the saved scene
named, not for the whole game."""

GBA_PROBLEMS = """### Not supported

- The 64 MB Game Boy Advance Video cartridges (Shrek, Shrek 2, Shark Tale) don't start. Other cartridges over 32 MB start with their first 32 MB mapped, as mGBA does.
- ROMs patched for flash carts (for example SuperCard). They are not shown in the Collection; the original dumps work.
- Gyro and tilt sensors, rumble, the link cable and the e-Reader. WarioWare: Twisted! starts, but its minigames need the gyro.

### Known problems

- **Activision Anthology**: the menus work; entering a game shows a link-cable message and stops.
- **Game Boy Advance Video - Disney Channel Collection - Volume 2** and **Cartoon Network Collection - Special Edition** (Rev 5 dumps): white, frozen picture, as in other emulators. BreadBox keeps running, and the pause menu works.
- **ChuChu Rocket!** reached a link-cable notice in one run where mGBA reached a puzzle; not confirmed."""

GBA_INTRO = """**Start-up checks.** 301 cartridges were each started on a 3DS emulator (Old 3DS model) and in a PC
build of BreadBox's Game Boy Advance emulator, and compared with mGBA, with the built-in BIOS. They ran on a
test build a few days before 0.9.0, with scripted START and A presses. The table lists {listed} of them; the others are patched or oversized
files that the Collection does not show. {starts} of the {listed} start; two of those (Ms. Pac-Man - Maze Madness,
and Game Boy Advance Video - Disney Channel Collection - Volume 1, when the cartridge's own rewind was used)
stopped in that run, were fixed for 0.9.0 and were checked on a real Old 3DS. {bad} have a problem, listed above.
An emulator result is shown as Starts with a star.

**Saves** (battery saves, Continue, postcards, Start over, power cut) were checked on 12 games covering SRAM,
EEPROM 512 B and 8 KB, and Flash 64 KB and 128 KB. The save files match the ones mGBA writes.

**Speed** on real consoles: see [Performance](performance.md#game-boy-advance). A speed is for the scene named, not for the whole game."""

GB_INTRO = """Game Boy and Game Boy Color games play from one shelf. The games above were started on real consoles in
builds made before 0.9.6, and their speed was measured; the list is short. Nobody has rated how they play."""

NES_INTRO = """Two NES games have been started on a console, both on a New 3DS: The Legend of Zelda with 0.9.6 and
Super Mario Bros. with a build before 0.9.6. No NES game has been tried on an Old 3DS. BreadBox's NES support also
passed its checks on an Old 3DS and a New 3DS with test programs made for the purpose (a game with a battery save,
a scrolling game and one with a large cartridge): launch, pause, postcards, rewind, fast forward and battery
saves worked. Bundled cheats were not part of that check."""

INTROS = {'ps1': PS1_INTRO, 'gba': GBA_INTRO, 'gb': GB_INTRO, 'nes': NES_INTRO}
ONE_LINERS = {
    'ps1': 'PlayStation games tested on Old 3DS, New 3DS and start-up checks.',
    'gba': 'Game Boy Advance games tested on Old 3DS, New 3DS and start-up checks.',
    'gb': 'Game Boy and Game Boy Color games checked on real 3DS consoles.',
    'nes': 'NES games and test programs checked on real 3DS consoles.',
}
EMPTY = {'nes': '_No games are listed yet._'}

TELL = f"""## Tell us what you find

Open an issue with your console, the system, the game, its region and `Logs/log.txt`
(see [CONTRIBUTING](../CONTRIBUTING.md)). The **Game report** form is the quickest way.
A report counts for the console, version and region it names."""

TELL_SUB = TELL.replace('../CONTRIBUTING.md', '../../CONTRIBUTING.md')


def system_page(sid, games, wiki=False, sub=True):
    title = dict((s[0], s[1]) for s in SYSTEMS)[sid]
    mine = [g for g in games if g['system'] == sid]
    pcs = [g for g in mine if g.get('pc')]
    intro = INTROS[sid].format(
        reached=sum(1 for g in pcs if g['pc']['result'] == 'reached'), checked=len(pcs),
        listed=sum(1 for g in mine if g['old']['evidence'] in ('emulator', 'console')), starts=sum(1 for g in mine if g['old']['rating'] == 'Starts'),
        bad=sum(1 for g in mine if g['old']['rating'] in ("Doesn't start", 'Not playable')))
    if wiki:
        intro = (intro.replace('(performance.md#game-boy-advance)', f'({REPO_URL}/blob/main/docs/performance.md#game-boy-advance)')
                 .replace('(performance.md)', f'({REPO_URL}/blob/main/docs/performance.md)'))
    else:
        intro = intro.replace('(performance.md#game-boy-advance)', '(../performance.md#game-boy-advance)').replace('(performance.md)', '(../performance.md)')
    body = [f'# Compatibility: {title}', '', ONE_LINERS[sid], '']
    if not wiki:
        perf_href = '../performance.md#game-boy-advance' if sid == 'gba' else '../performance.md'
        body += [f'[Back to Compatibility](../compatibility.md) · [Back to the README](../../README.md) · [Performance]({perf_href})', '']
    if sid == 'gba':
        body += [GBA_PROBLEMS, '']
    body += ['## Games', '', 'A dash (`\u2013`) means nobody has tried that game on that console yet.', '']
    body.append(system_table(mine, wiki) if mine else EMPTY[sid])
    body += ['', '## How many', '', count_table(mine) if mine else '_No games listed._', '']
    body += [
        '<details>',
        '<summary>How these were checked and how to read ratings</summary>',
        '',
        intro,
        '',
        KEY.strip(),
        '',
        '</details>',
        '',
    ]
    text = '\n'.join(body)
    if wiki:
        return text.rstrip() + '\n\n## Tell the project what you find\n\nOpen an [issue](' + REPO_URL + '/issues/new/choose) with the **Game report** form. A report counts for the console, version and region it names.\n'
    return HEADER + text.rstrip() + '\n\n' + TELL_SUB + '\n'


def index_page(games, feats, wiki=False):
    order = note_numbers(feats)
    tables = [feature_table(g, order) for g in feats['groups']]
    tell_anchor = '#tell-the-project-what-you-find' if wiki else '#tell-us-what-you-find'
    out = [
        '# Compatibility',
        '',
        f'What works on each system, and which games have been tried on real consoles (if yours is not listed, [tell us how it runs]({tell_anchor})).',
        '',
    ]
    if not wiki:
        out += ['[Back to the README](../README.md) · [Performance](performance.md) · [Known issues](known-issues.md)', '']
    out += ['## Games by system', '']
    for sid, long_name, short, wiki_name in SYSTEMS:
        mine = [g for g in games if g['system'] == sid]
        link = f'({wiki_name})' if wiki else f'(compatibility/{FILES[sid]}.md)'
        out.append(f'- [{long_name}]{link}: {len(mine)} games listed; {sum(1 for g in mine if g["old"]["rating"] and g["old"]["evidence"] != "emulator")} with a result from a console on Old 3DS, '
                   f'{sum(1 for g in mine if g["new"]["rating"] and g["new"]["evidence"] != "emulator")} on New 3DS.')
    out += ['', '## What works where', '',
            'Old 3DS and New 3DS are shown apart where they differ. **Not tested** means it is in the app but has not been tried on a console.', '']
    for t in tables:
        out += [t, '']
    out += [
        '## All games together',
        '',
        count_table(games),
        '',
        '<details>',
        '<summary>How to read the ratings</summary>',
        '',
        KEY.strip(),
        '',
        '</details>',
        '',
        '## Table notes',
        '',
        feature_notes(feats, order),
        '',
    ]
    out += ['## Known problems', '',
            '- Demanding PlayStation games run below full speed on an Old 3DS. See [Performance](' + ('' if not wiki else REPO_URL + '/blob/main/docs/') + 'performance.md).',
            '- Real 3D (New 3DS) and some PlayStation picture effects have drawing problems.',
            '- European PlayStation discs with LibCrypt protection need a matching `.sbi` file next to the disc image.',
            '- Game Boy Advance: see the [list of known problems and unsupported hardware](' + (FILES_LINK(wiki, 'gba')) + ').', '']
    if wiki:
        out += ['## Tell the project what you find', '',
                'Open an [issue](' + REPO_URL + '/issues/new/choose) with the **Game report** form. Include your console, the system, the game, its region, the BreadBox version and `Logs/log.txt`.', '']
        return '\n'.join(out).rstrip() + '\n'
    return HEADER + '\n'.join(out).rstrip() + '\n\n' + TELL + '\n'


def FILES_LINK(wiki, sid):
    if wiki:
        return dict((s[0], s[3]) for s in SYSTEMS)[sid]
    return f'compatibility/{FILES[sid]}.md#not-supported'


def wiki_first_line():
    return '*This page describes BreadBox 0.9.6.1. The last public release is 0.9.6.*\n\n'


def pages(games_doc, feats):
    games = games_doc['games']
    out = {'docs/compatibility.md': index_page(games, feats)}
    for sid, _, _, _ in SYSTEMS:
        out[f'docs/compatibility/{FILES[sid]}.md'] = system_page(sid, games)
    return out


def wiki_pages(games_doc, feats):
    games = games_doc['games']
    out = {'Compatibility.md': wiki_first_line() + index_page(games, feats, wiki=True)}
    for sid, _, _, wname in SYSTEMS:
        out[wname + '.md'] = wiki_first_line() + system_page(sid, games, wiki=True)
    return out


# ---------------------------------------------------------------- checks
def code_extensions():
    found = {}
    for sid in ('ps1', 'gba', 'gb', 'nes'):
        text = (ROOT / f'systems/{sid}/sys_{sid}.c').read_text(encoding='utf-8')
        m = re.search(r'static const char \*const extensions\[\]\s*=\s*\{([^}]*)\}', text)
        if not m:
            raise SystemExit(f'compat: no extension list in systems/{sid}/sys_{sid}.c')
        found[sid] = set(re.findall(r'"(\.[a-z0-9]+)"', m.group(1)))
    return found


def check_rules(games_doc, feats):
    errors = []
    for g in games_doc['games']:
        for key, _ in CONSOLES:
            c = g[key]
            if c['rating'] not in ('',) + tuple(RATINGS):
                errors.append(f'{g["title"]}: unknown rating {c["rating"]!r}')
            if c['rating'] and c['evidence'] not in EVIDENCE:
                errors.append(f'{g["title"]} ({key}): a rating needs evidence console, player-report or emulator')
            if c['evidence'] == 'emulator' and c['rating'] not in ('Starts', "Doesn't start", 'Not playable'):
                errors.append(f'{g["title"]} ({key}): an emulator result may only be Starts or a failure')
            if c['speed'] and c['evidence'] != 'console':
                errors.append(f'{g["title"]} ({key}): speed only from a console')
            if any(not s['version'] for s in c['speed']):
                errors.append(f'{g["title"]} ({key}): every speed needs a version')
            if c['rating'] and not c['version']:
                errors.append(f'{g["title"]} ({key}): a rating needs the version tested')
    ext = code_extensions()
    listed = set()
    for grp in feats['groups']:
        for r in grp['rows']:
            for e in r.get('exts', []):
                listed.add(e)
                for sid, _ in FEATURE_SYSTEMS:
                    cell = r['cells'][sid]
                    vals = [cell] if isinstance(cell, str) else [cell['old'], cell['new']]
                    accepted = any(not is_no(v) for v in vals)
                    in_code = e in ext[sid]
                    refused = sid in r.get('refused', {})
                    if in_code and not accepted and not refused:
                        errors.append(f'file types: {e} is in the code list of {sid} but the table says {vals[0]!r}')
                    if not in_code and accepted:
                        errors.append(f'file types: the table says {e} works on {sid} ({vals[0]!r}) but the code list has no {e}')
                    if refused and not in_code:
                        errors.append(f'file types: {e} is marked refused on {sid} but is no longer in its code list')
    for sid, exts in ext.items():
        for e in sorted(exts - listed):
            errors.append(f'file types: {e} is accepted by {sid} in the code but has no row in the feature table')
    return errors


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--check', action='store_true')
    ap.add_argument('--wiki', metavar='DIR', help='also write the wiki pages into DIR')
    args = ap.parse_args()
    games_doc, feats = load()
    errors = check_rules(games_doc, feats)
    want = pages(games_doc, feats)
    if args.check:
        for rel, text in want.items():
            p = ROOT / rel
            if not p.exists() or p.read_text(encoding='utf-8') != text:
                errors.append(f'{rel} does not match the data: run python3 tools/compat_pages.py')
        if errors:
            print('compatibility pages FAIL', file=sys.stderr)
            for e in errors:
                print('  ' + e, file=sys.stderr)
            return 1
        print(f'compatibility pages match the data and the code PASS ({len(games_doc["games"])} games)')
        return 0
    if errors:
        for e in errors:
            print('  ' + e, file=sys.stderr)
        return 1
    for rel, text in want.items():
        p = ROOT / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text, encoding='utf-8')
    if args.wiki:
        d = Path(args.wiki)
        d.mkdir(parents=True, exist_ok=True)
        for name, text in wiki_pages(games_doc, feats).items():
            (d / name).write_text(text, encoding='utf-8')
    print(f'wrote {len(want)} pages')
    return 0


if __name__ == '__main__':
    sys.exit(main())
