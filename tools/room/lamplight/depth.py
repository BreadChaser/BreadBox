#!/usr/bin/env python3
"""The depth check: no two drawn surfaces so close that the 3DS's 16-bit depth buffer cannot tell them apart.

The top screen's depth buffer has 16 bits. With the room's camera (near 30 mm, far 9 m) one depth step is about
10 mm at 4.5 m, Home's distance to the back wall. Two surfaces that face the same way, overlap, and lie closer than
that show through each other in streaks that move with the camera: the bookcase's back boards did (2 mm apart), the
framed print over its frame (1 mm), the TV's glass, the scope's screen, the coffee under the mugs' lids.

What is checked: every triangle the app draws from the room file with the depth test on (all parts but the added
glows, beams, steam and motes; the bookcase's blended fringe is in), and the layers the app itself draws on the file's
anchors: the cubbies' backs (anchor `case`, 8 mm inside its depth) and what hangs on the two side walls (anchors
`poster` and `board`: the plane, then the layers' distances off it in mm, the picture, or the cards' shadow, the
cards and their pins). Pairs: normals within 3 degrees of parallel, 0.3 to 60 mm apart, sharing more than 8 x 8 mm
of their plane (the triangles are clipped against each other). The fringe and app-drawn meshes are two-sided, so
opposing normals are checked for those pairs as well. Pairs are tested from every camera stop and halfway along
the glide from Home to each: where the overlap is on screen, a ray through it must meet the two surfaces at least
MIN_UNITS depth-buffer units apart from a stop and GLIDE_UNITS along a glide, under the app's own projection
(room_bbr.c room_camera_ex).

    python3 tools/room/lamplight/depth.py room.bbr [--json OUT]

NumPy only. The room build runs it (build.py) and stops when it fails. tests/room/depth.c is the same check in C on
the shipped room, with the app's own meshes and camera (the host suite has no NumPy).
"""
import argparse
import json
import math
import sys

import numpy as np

sys.path.insert(0, __file__.rsplit('/', 1)[0])
import preview  # noqa: E402

NEAR, FAR = 30.0, 9000.0          # room_bbr.c CAM_NEAR, CAM_FAR
MIN_UNITS = 2.0                   # depth-buffer units a ray must find between two surfaces from a camera stop
GLIDE_UNITS = 1.0                 # ... and from halfway along a glide (a few frames, the surfaces at a slant)
ANGLE = math.radians(3.0)         # "the same facing"
GAP = (0.3, 60.0)                 # mm between the two planes: closer is one surface, further cannot fight
OVERLAP = 8.0                     # mm they must overlap, both ways in their plane
ADDED = ('beams', 'glow', 'steam', 'motes')   # added without a depth write: never a surface another can fight


def units(zc):
    """The 16-bit depth of a view depth in mm (near -> 65535, far -> 0)."""
    return 65535.0 * (NEAR * FAR / (FAR - NEAR) / zc - NEAR / (FAR - NEAR))


def app_layers(f):
    """The surfaces the app draws on the file's anchors: [(name, 4 corners)] in BBR mm."""
    out = []
    A = f['anchors']
    c = A.get('case')
    if c is not None:
        x0, bay, bays, top, depth, upr = c[0], c[1], c[2], c[5], c[6], c[7]
        xa, xb, z = x0 - upr / 2, x0 + bays * bay + upr / 2, depth - 8
        out.append(('app: cubby backs', [(xb, 0, z), (xa, 0, z), (xa, top, z), (xb, top, z)]))   # facing the room (-z)
    for key, names in (('poster', ('picture',)), ('board', ('card shadows', 'cards', 'pins'))):
        p = A.get(key)
        if p is None:
            continue
        x, y, z, w, h, sx = p[:6]
        for i, name in enumerate(names):
            off = p[6 + i]
            if off <= 0:
                continue
            xo = x + sx * off
            q = [(xo, y - h / 2, z - w / 2), (xo, y - h / 2, z + w / 2), (xo, y + h / 2, z + w / 2), (xo, y + h / 2, z - w / 2)]
            out.append(('app: %s %s' % (key, name), q if sx > 0 else q[::-1]))
    return out


def surfaces(f, names=None):
    """(P (n, 3, 3) triangles in mm, label per triangle): the file's depth-tested parts and the app's layers."""
    V = f['V'][:, :3].astype(np.float64)
    tris, labels = [], []
    for part, r in f['parts'].items():
        if part in ADDED or not r['count']:
            continue
        T = f['I'][r['first']:r['first'] + r['count']].reshape(-1, 3).astype(np.int64)
        tris.append(V[T])
        for k in range(len(T)):
            t = r['first'] // 3 + k
            labels.append('fringe' if part == 'fringe' else names[t] if names is not None and t < len(names) and names[t] else part)
    for name, q in app_layers(f):
        q = np.array(q, np.float64)
        tris.append(np.stack([q[[0, 1, 2]], q[[0, 2, 3]]]))
        labels += [name, name]
    return np.concatenate(tris), np.array(labels, dtype=object)


def poses(f):
    """{name: (position, look point, F)}: every camera stop, and halfway along the glide from Home to each."""
    A = f['anchors']
    out = {k[5:]: (np.array(v[0:3]), np.array(v[3:6]), v[6]) for k, v in A.items() if k.startswith('pose.')}
    home = out.get('home')
    for k, (pos, look, F) in list(out.items()):
        if home is not None and k != 'home':
            out['home > ' + k] = ((home[0] + pos) / 2, (home[1] + look) / 2, (home[2] + F) / 2)
    return out


def clip_area(a, b):
    """The area two triangles share in their plane (2D corners): b clipped against a's edges (Sutherland-Hodgman)."""
    if (a[1][0] - a[0][0]) * (a[2][1] - a[0][1]) - (a[2][0] - a[0][0]) * (a[1][1] - a[0][1]) < 0:
        a = a[::-1]
    poly = [tuple(p) for p in b]
    for k in range(3):
        p0, p1 = a[k], a[(k + 1) % 3]
        side = lambda q: (p1[0] - p0[0]) * (q[1] - p0[1]) - (p1[1] - p0[1]) * (q[0] - p0[0])
        out = []
        for i in range(len(poly)):
            c, d = poly[i], poly[(i + 1) % len(poly)]
            sc, sd = side(c), side(d)
            if sc >= 0:
                out.append(c)
            if (sc >= 0) != (sd >= 0):
                t = sc / (sc - sd)
                out.append((c[0] + (d[0] - c[0]) * t, c[1] + (d[1] - c[1]) * t))
        poly = out
        if len(poly) < 3:
            return 0.0, None
    x = np.array(poly)
    area = 0.5 * abs(np.dot(x[:, 0], np.roll(x[:, 1], -1)) - np.dot(x[:, 1], np.roll(x[:, 0], -1)))
    return area, x.mean(0)


def two_sided(name):
    return name == 'fringe' or name.startswith('app:')


def candidates(P, labels):
    """Index pairs (i, j) of triangles that face the same way, overlap and lie GAP apart, with the gap in mm."""
    N = np.cross(P[:, 1] - P[:, 0], P[:, 2] - P[:, 0])
    area = np.linalg.norm(N, axis=1)
    keep = area > 100                     # 0.5 cm2: slivers are no surface
    idx = np.flatnonzero(keep)
    N = N[keep] / area[keep][:, None]
    Pk = P[keep]
    C = Pk.mean(1)
    out = []
    cell = np.round(N * 6).astype(int)    # coarse facing cells; neighbours are compared too
    cells = {}
    for i, c in enumerate(map(tuple, cell)):
        cells.setdefault(c, []).append(i)
    seen = set()
    for c, own in cells.items():
        neighbours = [
            tuple(sign * axis + offset - 1 for axis, offset in zip(c, delta))
            for sign in (1, -1) for delta in np.ndindex(3, 3, 3)
        ]
        near = [i for cell in neighbours for i in cells.get(cell, [])]
        a, b = np.array(own), np.array(near)
        n = N[a].mean(0)
        n /= np.linalg.norm(n)
        u = np.cross(n, [0.0, 1.0, 0.0])
        u = u / np.linalg.norm(u) if np.linalg.norm(u) > 0.1 else np.array([1.0, 0.0, 0.0])
        v = np.cross(n, u)
        dots = N[a] @ N[b].T
        both = np.array([two_sided(labels[idx[i]]) for i in a])[:, None] | np.array([two_sided(labels[idx[j]]) for j in b])[None, :]
        same = np.where(both, np.abs(dots), dots) > math.cos(ANGLE)   # a layer the app draws without culling is seen from both sides
        gap = np.abs(((C[b][None, :, :] - C[a][:, None, :]) * N[a][:, None, :]).sum(-1))   # b's middle off a's plane
        A2 = np.stack([Pk[a] @ u, Pk[a] @ v], -1)
        B2 = np.stack([Pk[b] @ u, Pk[b] @ v], -1)
        lo = np.maximum(A2.min(1)[:, None, :], B2.min(1)[None, :, :])
        hi = np.minimum(A2.max(1)[:, None, :], B2.max(1)[None, :, :])
        hit = same & (gap > GAP[0]) & (gap < GAP[1]) & ((hi - lo) > OVERLAP).all(-1)
        for ia, ib in zip(*np.nonzero(hit)):
            i, j = int(a[ia]), int(b[ib])
            if (min(i, j), max(i, j)) in seen:
                continue
            seen.add((min(i, j), max(i, j)))
            shared, mid = clip_area(A2[ia], B2[ib])      # the bounds overlap: do the triangles?
            if shared < OVERLAP * OVERLAP:
                continue
            pa = C[i] + u * (mid[0] - C[i] @ u) + v * (mid[1] - C[i] @ v)   # the shared area's middle, on a's plane
            pa = pa - N[i] * ((pa - C[i]) @ N[i])
            out.append((int(idx[i]), int(idx[j]), float(gap[ia, ib]), pa, N[j], float(C[j] @ N[j]), N[i]))
    return out


def gate(f, names=None, min_units=MIN_UNITS):
    """(pairs looked at, violations): a violation is dict(a, b, gap_mm, pose, units), the worst pose per part pair."""
    P, labels = surfaces(f, names)
    return check_views(f, P, labels, min_units)


def check_views(f, P, labels, min_units):
    cand = candidates(P, labels)
    views = poses(f)
    worst = {}
    for i, j, gap, pa, nb, db, na in cand:
        for name, (pos, look, F) in views.items():
            d = look - pos
            yaw, pitch = math.atan2(d[0], d[2]), math.atan2(d[1], math.hypot(d[0], d[2]))
            cy, sy, cp, sp = math.cos(yaw), math.sin(yaw), math.cos(pitch), math.sin(pitch)
            R = np.array([cy, 0, -sy]); U = np.array([-sp * sy, cp, -sp * cy]); W = np.array([cp * sy, sp, cp * cy])
            ray = pa - pos
            za = ray @ W
            if za < NEAR or abs(F * (ray @ R) / za) > 200 or abs(F * (ray @ U) / za) > 120:
                continue                  # the overlap is not on screen from here
            # a face of the file is drawn only towards its front: both must be seen from here
            if (not two_sided(labels[i]) and na @ ray >= 0) or (not two_sided(labels[j]) and nb @ ray >= 0):
                continue
            den = nb @ ray
            if abs(den) < 1e-9:
                continue
            zb = ((db - nb @ pos) / den) * za
            if zb < NEAR:
                continue
            u = abs(units(za) - units(zb))
            key = tuple(sorted((str(labels[i]), str(labels[j]))))
            need = min_units if ' > ' not in name else min(min_units, GLIDE_UNITS)
            if u < need and (key not in worst or u < worst[key]['units']):
                worst[key] = dict(a=key[0], b=key[1], gap_mm=round(gap, 1), pose=name, units=round(u, 2))
    return len(cand), sorted(worst.values(), key=lambda r: r['units'])


def selftest(f):
    """The check must catch what it is for: a copy of the cubbies' backs 2 mm in front of them (the bookcase's bug)."""
    c = f['anchors']['case']
    x0, bay, bays, top, depth, upr = c[0], c[1], c[2], c[5], c[6], c[7]
    xa, xb, z = x0 - upr / 2, x0 + bays * bay + upr / 2, depth - 10
    P, labels = surfaces(f)
    q = np.array([(xb, 0, z), (xa, 0, z), (xa, top, z), (xb, top, z)], np.float64)
    P = np.concatenate([P, np.stack([q[[0, 1, 2]], q[[0, 2, 3]]])])
    labels = np.concatenate([labels, np.array(['selftest', 'selftest'], dtype=object)])
    _, bad = check_views(f, P, labels, MIN_UNITS)
    return any({r['a'], r['b']} == {'selftest', 'app: cubby backs'} for r in bad)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('room'); ap.add_argument('--json'); ap.add_argument('--stats', help="the build's stats.json: names the model parts")
    a = ap.parse_args()
    f = preview.read(a.room)
    names = None
    if a.stats:   # stats.json "parts": [model part, BBR part, first triangle in it, count]
        names = {}
        for name, group, t0, cnt in json.load(open(a.stats))['parts']:
            g0 = f['parts'][group]['first'] // 3
            for t in range(g0 + t0, g0 + t0 + cnt):
                names[t] = name
        names = [names.get(t) for t in range(len(f['I']) // 3)]
    n, bad = gate(f, names)
    for r in bad:
        print('DEPTH %-22s / %-22s %5.1f mm apart: %.2f depth units from %s (at least %.0f)' % (r['a'], r['b'], r['gap_mm'], r['units'], r['pose'], MIN_UNITS))
    print('DEPTH', 'PASS' if not bad else 'FAIL %d' % len(bad), 'pairs looked at', n, 'selftest', 'caught' if selftest(f) else 'MISSED')
    if a.json:
        json.dump(dict(pairs=n, violations=bad), open(a.json, 'w'), indent=1)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
