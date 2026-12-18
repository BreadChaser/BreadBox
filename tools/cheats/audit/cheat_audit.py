#!/usr/bin/env python3
"""Run every bundled PlayStation cheat of a game on a host libretro core and record what happens.

  cheat_audit.py --core pcsx_rearmed_libretro.so --bios-dir DIR --disc GAME.cue --route ROUTE.txt --checkpoint FRAMES \
                 --db assets/romfs/cheats/ps1.bbc --keys "Crash Bandicoot (USA) (GameShark)" --out results.jsonl

Each cheat is switched on at two points: BEFORE the game starts (from the freshly loaded disc, cheats set, then the route runs to
the checkpoint: no saved state is involved) and MID-game (from a state saved at the checkpoint). Every run is a forked child, so a
crash or a hang costs one run, never the batch. Before-start runs go in groups of cheats that touch different places, and a group
that fails is run again one by one.
Recorded per run: (a) for constant-write codes (80 / 30 types) whether the value lands in main RAM and sticks, compared with a
control run without cheats (a code whose value is already there in the control proves nothing and is "vacuous"); (b) the child
ended normally within the time limit and the picture was not frozen while the control's moved; (c) the class of the name (lives,
health, time, money, items) so the report can count per class. Codes with conditions or other types (D0.., E0.., 50.., ...)
are only run for (b)."""
import argparse
import json
import os
import re
import signal
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import libretro_host
import rename

OPTIONS = {
    'pcsx_rearmed_region': 'auto', 'pcsx_rearmed_bios': 'auto', 'pcsx_rearmed_show_bios_bootlogo': 'enabled_no_pcsx',
    'pcsx_rearmed_psxclock': 'auto', 'pcsx_rearmed_cd_readahead': '0', 'pcsx_rearmed_spu_thread': 'disabled',
    'pcsx_rearmed_frameskip_type': 'disabled', 'pcsx_rearmed_dithering': 'enabled', 'pcsx_rearmed_memcard1': 'libretro',
    'pcsx_rearmed_memcard2': 'none',
}
CLASSES = [('lives', r'\blives?\b|\bcontinues?\b'), ('health', r'health|energy|\bhp\b|vitality|life bar|\blife\b|armou?r|shield'),
           ('time', r'\btime\b|timer|clock'), ('money', r'money|gil|cash|credits?|coins?|\bcr\b|gold|wumpa|fruit|points|\bexp\b'),
           ('items', r'item|ammo|weapon|bomb|key|potion|materia|magic|\bmp\b|spell')]


def klass(name):
    low = name.lower()
    for label, pattern in CLASSES:
        if re.search(pattern, low):
            return label
    return 'other'


def const_writes(code):
    """[(ram offset, width, value)] when every line of the code is a constant write (80 = 16 bit, 30 = 8 bit), else None."""
    parts = code.split('+')
    if len(parts) % 2:
        return None
    out = []
    for i in range(0, len(parts), 2):
        a, v = parts[i].strip().upper(), parts[i + 1].strip().upper()
        if len(a) != 8 or len(v) != 4:
            return None
        try:
            addr, val = int(a, 16), int(v, 16)
        except ValueError:
            return None
        kind = addr >> 24
        if kind == 0x80 and addr & 1 == 0:
            out.append((addr & 0x1FFFFF, 2, val))
        elif kind == 0x30:
            out.append((addr & 0x1FFFFF, 1, val & 0xFF))
        else:
            return None
    return out


def schedule_from(path):
    spans = []
    if path:
        for line in open(path):
            if line.strip():
                a, b, m = line.split()
                spans.append((int(a), int(b), int(m, 16)))

    def mask(frame):
        for a, b, m in spans:
            if a <= frame < b:
                return m
        return 0
    return mask


def read(ram, offset, width):
    return ram[offset] | (ram[offset + 1] << 8) if width == 2 else ram[offset]


def watch_run(core, frames, watch):
    """run frames, sampling the watched (offset, width) pairs after each; -> ({'off:width': [values]}, picture hashes)"""
    ram = core.ram()
    samples = {'%d:%d' % w: [] for w in watch}
    pictures = []
    for _ in range(frames):
        core.run(1)
        for off, width in watch:
            samples['%d:%d' % (off, width)].append(read(ram, off, width))
        pictures.append(core.picture_hash())
    return samples, pictures


def judge(writes, samples, control):
    """(lands, sticks, vacuous) over all writes of one entry"""
    lands = sticks = True
    vacuous = True
    for off, width, val in writes:
        seen = samples['%d:%d' % (off, width)]
        ctl = control['%d:%d' % (off, width)]
        equal = sum(1 for v in seen if v == val)
        if equal == 0:
            lands = False
        if equal * 2 < len(seen):
            sticks = False
        if sum(1 for v in ctl if v != val) * 2 >= len(ctl):
            vacuous = False   # the control differs from the cheat's value most of the time: the test can tell
    return lands, sticks, vacuous


def pool(tasks, work, jobs, timeout):
    """tasks: {key: payload}. work(payload) runs in a forked child and returns a JSON-able dict. -> {key: result}
    A child writes its result to a file (a pipe would fill up and block it before the parent reads)."""
    import tempfile
    pending = list(tasks)
    running, results = {}, {}

    def reap(block):
        while running:
            try:
                pid, status = os.waitpid(-1, 0 if block else os.WNOHANG)
            except ChildProcessError:
                return
            if pid == 0:
                return
            key, path = running.pop(pid)
            try:
                with open(path, 'rb') as f:
                    data = f.read()
            finally:
                os.unlink(path)
            if os.WIFSIGNALED(status):
                results[key] = {'crash': 'hung (the time limit)' if os.WTERMSIG(status) == signal.SIGALRM
                                else 'signal %d' % os.WTERMSIG(status)}
            elif data:
                results[key] = json.loads(data)
            else:
                results[key] = {'crash': 'exit %d without result' % os.WEXITSTATUS(status)}
            if block:
                return

    while pending or running:
        while pending and len(running) < jobs:
            key = pending.pop(0)
            fd, path = tempfile.mkstemp(prefix='audit-')
            os.close(fd)
            pid = os.fork()
            if pid == 0:
                signal.alarm(timeout)
                try:
                    res = work(tasks[key])
                except Exception as exc:
                    res = {'error': repr(exc)}
                with open(path, 'w') as f:
                    json.dump(res, f)
                os._exit(0)
            running[pid] = (key, path)
        reap(True)
    return results


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--core', required=True)
    ap.add_argument('--bios-dir', required=True)
    ap.add_argument('--disc', required=True)
    ap.add_argument('--route', default='')
    ap.add_argument('--checkpoint', type=int, required=True)
    ap.add_argument('--db', required=True)
    ap.add_argument('--keys', required=True, help='list names, separated by |')
    ap.add_argument('--out', required=True)
    ap.add_argument('--window', type=int, default=60)
    ap.add_argument('--timeout', type=int, default=600)
    ap.add_argument('--jobs', type=int, default=4)
    ap.add_argument('--group', type=int, default=6, help='cheats switched on together in the before-start runs')
    ap.add_argument('--limit', type=int, default=0)
    ap.add_argument('--only', default='', help='only the entries whose name contains this text')
    ap.add_argument('--points', default='before,mid')
    a = ap.parse_args()
    keys = [k.encode() for k in a.keys.split('|')]
    entries, seen = [], set()
    _, records = rename.read_db(a.db)
    for key, lst in records:
        if key in keys:
            for kind, desc, code in lst:
                if (desc, code) not in seen:
                    seen.add((desc, code))
                    entries.append({'list': key.decode(), 'name': desc, 'code': code, 'class': klass(desc),
                                    'writes': const_writes(code), 'runs': {}})
    if a.only:
        entries = [e for e in entries if a.only.lower() in e['name'].lower()]
    if a.limit:
        entries = entries[:a.limit]
    watch = sorted({(off, w) for e in entries for off, w, _ in (e['writes'] or [])})
    core = libretro_host.Core(a.core, a.bios_dir, OPTIONS)
    core.load(a.disc)
    route = schedule_from(a.route)
    points = a.points.split(',')
    start = time.time()

    def to_checkpoint():
        core.run(a.checkpoint - core.frames, route)

    # ---- before the game starts: the disc is loaded and no frame has run ----
    if 'before' in points:
        def control_work(_):
            to_checkpoint()
            s, p = watch_run(core, a.window, watch)
            return {'samples': s, 'pictures': p}
        ctl = pool({'ctl': None}, control_work, 1, a.timeout)['ctl']
        if 'samples' not in ctl:
            sys.exit('the control run failed: %r' % ctl)
        control_before = ctl['samples']

        def group_work(idxs):
            core.cheats([entries[i]['code'] for i in idxs])
            to_checkpoint()
            s, p = watch_run(core, a.window, watch)
            frozen = len(set(p[-30:])) == 1 and len(set(ctl['pictures'][-30:])) > 1
            res = {}
            for i in idxs:
                r = {'frozen': frozen, 'frames': core.frames}
                if entries[i]['writes']:
                    r['lands'], r['sticks'], r['vacuous'] = judge(entries[i]['writes'], s, control_before)
                res[str(i)] = r
            return res

        # groups of cheats that write different places (a pair writing the same place with two values would fight)
        groups, cur, taken = [], [], set()
        for i, e in enumerate(entries):
            addrs = {(off, w) for off, w, _ in (e['writes'] or [])}
            if cur and (len(cur) >= a.group or (addrs & taken) or not e['writes']):
                groups.append(cur)
                cur, taken = [], set()
            cur.append(i)
            taken |= addrs
            if not e['writes']:
                groups.append(cur)
                cur, taken = [], set()
        if cur:
            groups.append(cur)
        first = pool({tuple(g): g for g in groups}, group_work, a.jobs, a.timeout)
        singles = []
        for g in groups:
            res = first[tuple(g)]
            if 'crash' in res or 'error' in res or any(not res[str(i)].get('lands', True) and not res[str(i)].get('vacuous') for i in g):
                singles += g
            else:
                for i in g:
                    entries[i]['runs']['before'] = res[str(i)]
        if singles:
            again = pool({i: [i] for i in singles}, group_work, a.jobs, a.timeout)
            for i in singles:
                res = again[i]
                entries[i]['runs']['before'] = res[str(i)] if str(i) in res else res
        sys.stderr.write('before-start runs done in %.0f s (%d groups, %d run again one by one)\n'
                         % (time.time() - start, len(groups), len(singles)))

    # ---- mid-game: a state saved at the checkpoint ----
    if 'mid' in points:
        to_checkpoint()
        statec = core.save()
        core.restore(statec)
        core.cheats([])
        control, control_pics = watch_run(core, a.window, watch)

        def mid_work(i):
            core.restore(statec)
            core.cheats([entries[i]['code']])
            s, p = watch_run(core, a.window, watch)
            r = {'frozen': len(set(p[-30:])) == 1 and len(set(control_pics[-30:])) > 1, 'frames': core.frames}
            if entries[i]['writes']:
                r['lands'], r['sticks'], r['vacuous'] = judge(entries[i]['writes'], s, control)
            return r
        mids = pool({i: i for i in range(len(entries))}, mid_work, a.jobs, a.timeout)
        for i in range(len(entries)):
            entries[i]['runs']['mid'] = mids[i]
        sys.stderr.write('mid-game runs done in %.0f s\n' % (time.time() - start))
    with open(a.out, 'w') as out:
        for e in entries:
            out.write(json.dumps({k: e[k] for k in ('list', 'name', 'code', 'class', 'writes', 'runs')}) + '\n')


if __name__ == '__main__':
    main()
