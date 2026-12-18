#!/usr/bin/env python3
"""Save-state replay check: for each scene, run N frames uninterrupted, then the
same frames with a save and load at every TRIP point (and one load in a fresh
process). Every frame after each point must match: picture, sound, guest RAM,
VRAM, CPU cycle and the whole serialized state.

  check.py --runner RUNNER --qemu QEMU --options INI --out DIR SCENE.json
SCENE.json: [{"name": ..., "cue": ..., "state": ..., "keys": optional}]
"""
import argparse
import concurrent.futures
import json
import os
from pathlib import Path
import subprocess

COLUMNS = 'frame cycle pic aud ram vram state pica'.split()

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('scenes', type=Path)
p.add_argument('--runner', type=Path, required=True)
p.add_argument('--qemu', required=True)
p.add_argument('--options', type=Path, required=True)
p.add_argument('--out', type=Path, required=True)
p.add_argument('--points', type=int, default=20)
p.add_argument('--every', type=int, default=30)
p.add_argument('--after', type=int, default=600)
p.add_argument('--jobs', type=int, default=2)
p.add_argument('--only')
a = p.parse_args()


def run(work, name, cue, state, frames, env):
    log = work / f'{name}.txt'
    e = dict(os.environ, **env)
    with log.open('w') as out, (work / f'{name}.err').open('w') as err:
        r = subprocess.run([a.qemu, str(a.runner), cue, state, str(frames), str(a.options)],
                           env=e, stdout=out, stderr=err, timeout=7200)
    rows = [l.split() for l in log.read_text().splitlines()[1:]]
    return r.returncode, {int(x[0]): x for x in rows}


def first_split(base, other):
    for fr in sorted(other):
        if fr not in base:
            return fr, 'missing'
        diff = [c for c, x, y in zip(COLUMNS, base[fr], other[fr]) if x != y]
        if diff:
            return fr, diff
    return None


def scene(s):
    work = a.out / s['name']
    work.mkdir(parents=True, exist_ok=True)
    points = [a.every * (i + 1) for i in range(a.points)]
    frames = points[-1] + a.after
    env = {'KEYS': s['keys']} if s.get('keys') else {}
    cross = points[len(points) // 2]
    rc0, base = run(work, 'plain', s['cue'], s['state'], frames,
                    dict(env, STATE_OUT=str(work / 'cross.state'), STATE_OUT_AT=str(cross)))
    rc1, trip = run(work, 'trips', s['cue'], s['state'], frames, dict(env, TRIPS=','.join(map(str, points))))
    rc2, fresh = run(work, 'fresh', s['cue'], str(work / 'cross.state'), frames - cross, dict(env, START=str(cross)))
    res = dict(name=s['name'], frames=frames, points=points, cross=cross, exit=[rc0, rc1, rc2],
               trips=first_split(base, trip), fresh=first_split(base, fresh))
    res['pass'] = not any(res['exit']) and len(base) == frames and len(trip) == frames and \
        len(fresh) == frames - cross and res['trips'] is None and res['fresh'] is None
    (work / 'result.json').write_text(json.dumps(res, indent=1))
    return res


scenes = json.loads(a.scenes.read_text())
if a.only:
    scenes = [s for s in scenes if s['name'] in a.only.split(',')]
a.out.mkdir(parents=True, exist_ok=True)
with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
    results = list(ex.map(scene, scenes))
for r in results:
    print(('PASS' if r['pass'] else 'FAIL'), r['name'], 'trips', r['trips'], 'fresh', r['fresh'], 'exit', r['exit'])
(a.out / 'results.json').write_text(json.dumps(results, indent=1))
raise SystemExit(0 if all(r['pass'] for r in results) else 1)
