#!/usr/bin/env python3
"""Read the results of cheat_audit.py and say what each entry earned.

  summarize.py RESULTS.jsonl [...]   -> per game counts on stdout; --tsv FILE appends name-fixes.tsv lines (leave out / rename)

Verdict per entry (a = the written value lands and sticks in RAM, b = the game neither crashes, hangs nor freezes the picture):
  broken     crashed or hung (b) when switched on at either point, or the picture froze at both points while the control moved;
             a fixed-value code whose value never lands at either point although the control shows it could   -> left out
  early      lands only when on before the game starts (mid-game it does not)                                -> name says so
  late       lands only mid-game (before start it does not)                                                    -> ships as is
  works      lands at both points (or, for codes that are not fixed writes, runs without a crash at both)     -> ships
  unproven   the fixed value was already there in the control (nothing to see), or no writes to look at       -> ships as is"""
import argparse
import collections
import json
import os
import sys


def verdict(row):
    runs = row['runs']
    bad = [p for p, r in runs.items() if 'crash' in r or 'error' in r]
    if bad:
        return 'broken', 'crashed or hung when switched on %s' % ' and '.join(bad)
    if all(r.get('frozen') for r in runs.values()):
        return 'broken', 'the picture froze at both points'
    if row['writes']:
        lands = {p: (r['lands'] and not r['vacuous']) for p, r in runs.items()}
        failed = {p: (not r['lands'] and not r['vacuous']) for p, r in runs.items()}
        proven = {p for p, v in lands.items() if v}
        if len(failed) == len(runs) and all(failed.values()):
            return 'broken', 'the value never lands'
        if failed.get('mid') and lands.get('before'):
            return 'early', 'lands only when on before the game starts'
        if failed.get('before') and lands.get('mid'):
            return 'late', 'lands only mid-game'
        if proven:
            return 'works', ''
        return 'unproven', 'the value was already there'
    return 'works', 'runs without a crash'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('files', nargs='+')
    ap.add_argument('--tsv')
    a = ap.parse_args()
    out = []
    for path in a.files:
        game = os.path.basename(path)[:-6]
        count = collections.Counter()
        byclass = collections.defaultdict(collections.Counter)
        rows = [json.loads(l) for l in open(path)]
        for row in rows:
            v, why = verdict(row)
            count[v] += 1
            byclass[row['class']][v] += 1
            if v in ('broken', 'early'):
                out.append((row['list'], row['name'], v, why, row['code']))
        print('%s: %d entries: %s' % (game, len(rows), ', '.join('%s %d' % kv for kv in sorted(count.items()))))
        for k, c in sorted(byclass.items()):
            print('   %-7s %s' % (k, ', '.join('%s %d' % kv for kv in sorted(c.items()))))
    if a.tsv:
        with open(a.tsv, 'a', encoding='utf-8') as f:
            for lst, name, v, why, code in out:
                new = '-' if v == 'broken' else name + ' (switch on before the game starts)'
                f.write('ps1\t%s\t%s\t%s\t%s (run on a host core: %s)\n' % (lst, name, new, v, why))
    return 0


if __name__ == '__main__':
    sys.exit(main())
