#!/usr/bin/env python3
"""The alignment-gap budget: the link's gap line, the declared-draw check, the alarm floors, the fixture sizes."""
import copy
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/layout'))
import gap_budget as g

room = {'text': {'total': 270000, 'marked': 6000, 'free': 200000}, 'rodata': {'total': 15000, 'marked': 30, 'free': 14000},
        'data': {'total': 2900, 'marked': 0, 'free': 2900}, 'late_bss': {'total': 3800, 'marked': 556, 'free': 3240}}
log = 'linking BreadBox.elf\nMenu layout gaps: {"stale": 1}\n' + g.gaps_line(room) + '\nbuilt\n'
assert g.parse(log) == room and g.parse('no packing here\n') is None
budget = copy.deepcopy(g.load())
assert set(budget["alarm"]) == set(g.KINDS) and all(0 <= v["fail"] < v["warn"] for v in budget["alarm"].values())
assert g.PROFILES == {'shipping': 'folders_on'}
assert set(budget['free']) == {'shipping', 'gb_on'}
try:
    g.main(['gap_budget.py', 'check', 'loose', '/dev/null'])
except SystemExit as err:
    assert 'unsupported check kind' in str(err), str(err)
else:
    raise AssertionError('retired loose profile check must be refused')
record = {k: v['free'] for k, v in room.items()}

budget['free']['shipping'] = {**record, 'text': record['text'] + 8192 + 4096, 'late_bss': record['late_bss'] + 40}
# Two branches, each with its own declaration: together they explain the measured room exactly.
both = {'bg-scan': {'shipping': {'text': 8192, 'late_bss': 40}}, 'covers': {'shipping': {'text': 4096}, 'gb_on': {'text': 9}}}
ok, text = g.check('shipping', log, budget, both)
assert ok and 'matches the declarations' in text and '2 declared draws' in text, text
ok, text = g.check('shipping', log, budget, {**both, 'covers': {'shipping': {'text': 4096 + 100}}})   # within tolerance
assert ok, text
one = {'covers': both['covers']}                           # bg-scan took 8 KiB and declared nothing
ok, text = g.check('shipping', log, budget, one)
assert not ok and "differs from the declarations by {'text': -8192}" in text, text
assert '"text": 8192' in text and 'gap-budget.d/' in text, text
over = {**both, 'bg-scan': {'shipping': {'text': 20000, 'late_bss': 40}}}   # declares more than it takes
assert not g.check('shipping', log, budget, over)[0]
# A Game Boy build holds the shipping code: bg-scan (shipping only) takes its draw there too; covers says its own.
assert g.drawn('gb_on', both) == {'text': 8192 + 9, 'rodata': 0, 'data': 0, 'late_bss': 40}
# The folder layout starts from the NES build (which starts from the Game Boy one) and adds its own draw.
assert g.drawn('folders_on', both) == g.drawn('nes_on', both) == g.drawn('gb_on', both)
folders = {**both, 'folders': {'folders_on': {'text': 7000, 'data': -1000}}}
assert g.drawn('folders_on', folders) == {'text': 8192 + 9 + 7000, 'rodata': 0, 'data': -1000, 'late_bss': 40}
assert g.drawn('nes_on', folders) == g.drawn('nes_on', both)
assert g.expected('shipping', budget, both) == record
nobase = copy.deepcopy(budget)
nobase['free']['shipping'] = None
ok, text = g.check('shipping', log, nobase, both)
assert not ok and 'no base' in text, text
ok, text = g.check('gb_on', 'Game Boy linked into the app\n', budget, both)
assert ok and 'did not pack' in text, text
# Merge time: base minus all declarations against the fail floors; the summary lists every draw.
assert g.merge_check(budget, both) == []
greedy = {**both, 'greedy': {'shipping': {'text': record['text'] - budget['alarm']['text']['fail'] + 1}}}
assert g.merge_check(budget, greedy) and 'fail floor' in g.merge_check(budget, greedy)[0]
summary = g.summary(budget, both)
assert 'bg-scan: takes' in summary and 'covers: takes' in summary and 'projected free' in summary, summary
# Declaration files: shapes other than {build: {kind: int}} are refused.
import json, tempfile
with tempfile.TemporaryDirectory() as folder:
    (Path(folder) / 'a.json').write_text(json.dumps({'shipping': {'text': 5}}))
    assert g.draws(folder) == {'a': {'shipping': {'text': 5}}}
    (Path(folder) / 'b.json').write_text(json.dumps({'shipping': {'code': 5}}))
    try:
        g.draws(folder)
    except ValueError as error:
        assert 'b.json' in str(error)
    else:
        raise AssertionError('a malformed declaration was accepted')
print('gap budget: per-branch declarations add up, an undeclared or overstated draw fails, merge floors: PASS')

low = copy.deepcopy(room)
low['text']['free'] = budget['alarm']['text']['warn'] - 1
assert g.alarms(low, budget) == ([f'text gap room {low["text"]["free"]} B is under the warning floor '
                                  f'{budget["alarm"]["text"]["warn"]} B'], [])
low['text']['free'] = budget['alarm']['text']['fail'] - 1
warnings, failures = g.alarms(low, budget)
assert not warnings and failures and 'fail floor' in failures[0]
budget['free']['shipping'] = {k: v['free'] for k, v in low.items()}
assert not g.check('shipping', g.gaps_line(low), budget, {})[0]               # under the fail floor fails even if recorded
print('gap budget alarm: warning and failure floors PASS')

pieces, consts, data, late, strings, over = g.fixture(room, 75)
assert pieces * 256 <= 0.75 * 200000 < (pieces + 1) * 256 and over * 256 > room['text']['free']
assert strings * g.STRING + consts * 512 <= 0.75 * 14000 and data * 256 <= 0.75 * 2900 and 16 <= late <= 0.75 * 3240
tight = copy.deepcopy(room)
tight['rodata']['free'] = 3000
tight['data']['free'] = 200
small = g.fixture(tight, 75)
assert (small[1], small[2], small[4]) == (3, 0, 4), small   # few strings, no data arrays when room is tight
print('growth fixture sized from the free room PASS')
