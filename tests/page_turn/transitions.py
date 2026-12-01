#!/usr/bin/env python3
"""Walk the page-turn log the look-equivalence harnesses write (BB_PAGE_TURN_LOG) against transitions.txt.

Every log line: <program> <scenario> opened=N closed=N started_fwd=N started_back=N frames_fwd=N frames_back=N missed=N,
one per scenario and look. transitions.txt: <program> <scenario> <opened> <closed> [nofwd] [noback].
  * a scenario in the table must ask for exactly its turns;
  * each direction is judged on its own: forward turns asked for need a started turn AND drawn frames, back turns the same.
    `nofwd` / `noback` say that direction legitimately never draws (the menu was left: a question answered yes that
    ends the pause, a board pick that starts the game);
  * a page frame whose page differs from the last one's with no turn armed or playing (missed) fails any scenario.
Known limit: the page is identified by its draw function, so an omitted arm between two pages that share one (the Settings
stack, the PlayStation board tabs) is not seen here; those edges are rows of the table with their counts.
usage: transitions.py <log> <table>"""
import re
import sys
from collections import defaultdict

FIELDS = ('opened', 'closed', 'started_fwd', 'started_back', 'frames_fwd', 'frames_back', 'missed', 'sounds')


def main(log, table):
    want = {}
    for line in open(table):
        line = line.split('#')[0].split()
        if line:
            want[(line[0], line[1])] = (int(line[2]), int(line[3]), set(line[4:]))
    seen = defaultdict(list)
    pattern = re.compile(r'(\S+) (\S+) ' + ' '.join(f'{f}=(\\d+)' for f in FIELDS) + '$')
    for line in open(log):
        m = pattern.match(line.strip())
        if not m:
            sys.exit(f'bad page-turn log line: {line!r}')
        program, scenario, *n = m.groups()
        seen[(program, scenario)].append(dict(zip(FIELDS, map(int, n))))
    bad = []
    for key, rows in sorted(seen.items()):
        for r in rows:
            if r['missed']:
                bad.append(f'{key}: a page changed with no turn ({r["missed"]}x)')
            if key not in want:
                continue
            opened, closed, flags = want[key]
            expected = (0 if 'nofwd' in flags else opened) + (0 if 'noback' in flags else closed)   # one sound for each turn the table says is drawn, none for one that never is
            for flag in flags:
                if flag.startswith('sounds='):   # the script ends on its last press: that turn is asked for but never gets a frame, so it has no sound
                    expected = int(flag[7:])
            if r['sounds'] != expected:
                bad.append(f'{key}: {r["sounds"]} page-turn sounds, the table says {expected} (turns drawn: {opened if "nofwd" not in flags else 0} forward, {closed if "noback" not in flags else 0} back)')
            if (r['opened'], r['closed']) != (opened, closed):
                bad.append(f'{key}: turns {r["opened"]}/{r["closed"]}, the table says {opened}/{closed}')
            if r['opened'] and 'nofwd' not in flags and not (r['started_fwd'] and r['frames_fwd']):
                bad.append(f'{key}: the forward turn was asked for but not drawn (started {r["started_fwd"]}, frames {r["frames_fwd"]})')
            if r['closed'] and 'noback' not in flags and not (r['started_back'] and r['frames_back']):
                bad.append(f'{key}: the back turn was asked for but not drawn (started {r["started_back"]}, frames {r["frames_back"]})')
    for key in want:
        if key not in seen:
            bad.append(f'{key}: in transitions.txt but no harness ran it')
    if bad:
        sys.exit('page turns:\n  ' + '\n  '.join(sorted(set(bad))))
    print(f'page turns: {len(want)} transitions walked in {sum(len(r) for r in seen.values())} runs, each direction drawn, none skipped')


if __name__ == '__main__':
    main(*sys.argv[1:3])
