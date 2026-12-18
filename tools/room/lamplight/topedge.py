#!/usr/bin/env python3
"""The top-edge check: no dark band and no sliver of ceiling along the top of the picture, from any camera position.

The owner's "black bar": with the ceiling at 2.6 m, Home's top rows showed the wall's last 10 cm under the ceiling,
where the bake's contact shadow of the joint darkens it (a dark band the full width of the picture), and at the
right a one-pixel strip of the ceiling itself. Judged here on the room file, drawn as the app draws it
(preview.py) from every camera position the app rests in or glides through (the positions of room_bbr.c: Home
leaning to each place, each place, the bookcase's wall and shelf views, samples of the glides and of the Quit turn:
45 positions, every style; Home also from both eyes of the 3D view), in the top 12 % of the picture (TOP rows):

1. Dark band. On wall pixels the light (the picture divided by the texel there) of a row is compared, column by
   column, with the same wall plane LOOK rows further down. A row fails when it is darker by more than DROP (as a
   share) over more than WIDTH of the picture's columns: a band along the top edge. A lamp's pool, the sun's shafts
   and the corner's falloff are local or gradual and stay well under it.
2. Ceiling. No ceiling pixel may show in more than RUN columns of those rows.

    topedge.py ROOM.bbr [--json OUT] [--only NAME]      exit status 1 when a view fails

Needs NumPy (the pinned Blender's, or any Python that has it).
"""
import argparse
import hashlib
import json
import math
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import preview  # noqa: E402

TOP = 29          # rows: 12 % of 240
LOOK = 30         # rows further down a row is compared with (the contact shadow reaches 0.4 m: 28 rows of Home)
DROP = 0.12       # a row this much darker than the wall below it ...
WIDTH = 0.45      # ... over this share of the picture's 400 columns is a band (a lamp's pool running out is narrower)
RUN = 12          # columns of ceiling in the top rows
PLACES = ('continue', 'library', 'settings', 'together', 'share')


def lerp(a, b, k):
    return a + (b - a) * k


def mix(a, b, k):
    p = [lerp(a[i], b[i], k) for i in range(6)]
    return p + [1 / lerp(1 / a[6], 1 / b[6], k), lerp(a[7], b[7], k), math.exp(lerp(math.log(a[8]), math.log(b[8]), k))]


def home(f, focus=None):
    b = list(f['anchors']['pose.home'][:9])
    a = f['anchors'].get('focus.' + focus) if focus else None
    if a:
        b[0] = lerp(b[0], a[0], .025)
        b[3], b[4], b[5] = lerp(b[3], a[0], .05), lerp(b[4], a[1], .035), lerp(b[5], a[2], .025)
    return b


def wall_range(f):
    c = f['anchors']['case']
    gap, base = c[3], c[9]
    top, x = base + c[4] * gap, c[0] + c[1] * c[2] / 2
    half = c[1] * c[2] / 2 + c[7] / 2 - 2
    D = half * 300 / 200
    for _ in range(4):
        D = half * 300 / 200 * (D - 120.0 / 300 * 40.0) / math.sqrt(D * D + 40.0 * 40.0)
    hi = top + 30 - 120.0 / 300 * D
    return (lambda y: [x, y + 40.0, -D, x, y, 0.0, 300.0, 40.0, D]), min(base + 2 * gap, hi), hi


def section(camx, base, hmax, pk):
    D = lerp(max(341.0, 540.0 * (hmax + 34) / 240), 660.0, pk)
    y = base + hmax / 2 - 3 + 20 * pk
    return [camx, y + 8, -D, camx, y, 0.0, 600.0, 12.0, D]


def eye(pose, side):
    """The pose from one eye of the 3D view at full slider: the camera half its eye distance to the side."""
    pos, R, _U, _W, _F = preview.camera(pose)
    p = list(pose)
    for i in range(3):
        p[i] += R[i] * pose[7] * side / 2
    return p


def poses(f):
    """[(name, pose)]: the app's camera positions (home_pose, room_wall_pose, room_section_pose, room_mix)."""
    A = f['anchors']
    out = [('home', home(f))] + [('home:' + p, home(f, p)) for p in PLACES]
    wall, lo, hi = wall_range(f)
    at = {}
    for p in PLACES:
        if p != 'library':
            at[p] = list(A['pose.' + p][:9])
            out.append(('at:' + p, at[p]))
    for i in range(5):
        y = lerp(lo, hi, i / 4)
        out.append(('wall:%d' % round(y), wall(y)))
    at['library'] = wall(lerp(lo, hi, .5))
    c = A['case']
    for camx in (c[0] + c[1] / 2, c[0] + c[1] * (c[2] - .5)):
        for base in (c[9], c[9] + (c[4] - 1) * c[3]):
            for pk in (0.0, 1.0):
                out.append(('shelf:%d,%d,%d' % (round(camx), round(base), pk), section(camx, base, 130.0, pk)))
    for p, to in at.items():
        a = home(f, p)
        for k in (.2, .4, .6, .8):
            out.append(('glide:%s:%.1f' % (p, k), mix(a, to, k)))
    for k in (.5, 1.0):
        h = home(f, 'library')
        a = .28 * k
        dx, dz = h[3] - h[0], h[5] - h[2]
        h[3], h[5] = h[0] + dx * math.cos(a) + dz * math.sin(a), h[2] - dx * math.sin(a) + dz * math.cos(a)
        out.append(('quit:%.1f' % k, h))
    for name, p in out[:6]:
        out += [(name + ':left eye', eye(p, -1)), (name + ':right eye', eye(p, 1))]
    return out


def surfaces(f):
    """Per triangle: 1, 2, 3 the back, left and right wall planes (wainscot included), 4 the ceiling, 0 anything else:
    from the floor's extent and the highest downward face of the `static` part."""
    g = f['parts']['static']
    T = f['I'][:len(f['I']) // 3 * 3].reshape(-1, 3).astype(np.int64)
    P = f['V'][:, 0:3].astype(np.float64)[T]
    n = np.cross(P[:, 1] - P[:, 0], P[:, 2] - P[:, 0])
    first, count = g['first'] // 3, g['count'] // 3
    own = np.zeros(len(T), bool)
    own[first:first + count] = True
    floor = own & (np.abs(P[:, :, 1]) < 1).all(1) & (n[:, 1] > 0)          # the floor's extent is the room's
    x0, x1, zb = P[floor][:, :, 0].min(), P[floor][:, :, 0].max(), P[floor][:, :, 2].max()
    top = P[own & (n[:, 1] < 0)][:, :, 1].max()
    on = lambda a, v: (np.abs(P[:, :, a] - v) < 25).all(1)
    out = np.zeros(len(T), np.int32)
    out[on(2, zb) & (n[:, 2] < 0)] = 1
    out[on(0, x0) & (n[:, 0] > 0)] = 2
    out[on(0, x1) & (n[:, 0] < 0)] = 3
    out[(np.abs(P[:, :, 1] - top) < 60).all(1) & (n[:, 1] < 0)] = 4
    out[~own] = 0
    return out


def judge(f, surf, style, pose):
    aux = {}
    raw = preview.render(f, style, pose, dither=False, aux=aux).astype(np.float64)
    tri = aux['tri'] // 3
    s = np.where(aux['tri'] >= 0, surf[np.maximum(tri, 0)], 0)
    with np.errstate(divide='ignore', invalid='ignore'):
        light = np.where(aux['texel'] > 0, raw / aux['texel'], np.nan)
    light = np.nanmean(light, axis=-1)
    wall = (s >= 1) & (s <= 3)
    worst = dict(row=-1, share=0.0, drop=0.0)
    for r in range(TOP):
        both = wall[r] & wall[r + LOOK] & (s[r] == s[r + LOOK]) & np.isfinite(light[r]) & (light[r + LOOK] > 0)
        if not both.any():
            continue
        drop = 1 - light[r][both] / light[r + LOOK][both]
        share = float((drop > DROP).sum()) / 400
        if share > worst['share']:
            worst = dict(row=r, share=round(share, 3), drop=round(float(np.median(drop[drop > DROP])), 3))
    ceiling = int((s[:TOP] == 4).any(0).sum())
    fails = []
    if worst['share'] > WIDTH:
        fails.append('a dark band along the top edge (row %d, %d %% of the width, %d %% darker)' % (worst['row'], worst['share'] * 100, worst['drop'] * 100))
    if ceiling > RUN:
        fails.append('the ceiling shows in %d columns of the top rows' % ceiling)
    return dict(band_row=worst['row'], band_width=worst['share'], band_drop=worst['drop'], ceiling_columns=ceiling,
                wall_pixels=int(wall[:TOP].sum()), ok=not fails, fails=fails)


def gate(f, only=None, say=print):
    surf = surfaces(f)
    report, bad = {}, []
    for name, pose in poses(f):
        if only and not name.startswith(only):
            continue
        for style in f['styles']:
            r = judge(f, surf, style, pose)
            report['%s %s' % (style, name)] = r
            if not r['ok']:
                bad.append('%s %s' % (style, name))
            say('TOP %-34s %s band %3d %% of the width (row %2d), ceiling %3d columns%s' % (
                '%s %s' % (style, name), 'pass' if r['ok'] else 'FAIL', r['band_width'] * 100, r['band_row'], r['ceiling_columns'],
                '; ' + '; '.join(r['fails']) if r['fails'] else ''))
    return report, bad


def record(room, report, bad):
    return dict(room=hashlib.sha256(open(room, 'rb').read()).hexdigest(), top_rows=TOP, look=LOOK, drop=DROP, width=WIDTH, run=RUN,
                views=report, failed=bad)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('room'); ap.add_argument('--json'); ap.add_argument('--only')
    a = ap.parse_args()
    f = preview.read(a.room)
    report, bad = gate(f, a.only)
    print('TOP-EDGE', 'PASS' if not bad else 'FAIL %d' % len(bad), 'of', len(report), 'views')
    if a.json:
        json.dump(record(a.room, report, bad), open(a.json, 'w'), indent=1, sort_keys=True)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
