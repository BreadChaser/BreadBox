#!/usr/bin/env python3
"""The shipped room's lightmaps: no seam at a chart's edge, no band on the back wall, one light path.

Plain Python on assets/romfs/room/room.bbr (BBR v4, tools/room/source/SPEC.md):
- Format: every style has its own 512 x 256 RGB8 lightmap; every vertex a lightmap uv inside the map.
- One light path: a vertex whose uv is on the white block is vertex-lit; every other is charted and carries a flat
  tint (one colour at all its corners: its light is in the map, not in the vertices).
- Seams: along every edge of a charted face that is a chart's border (no other face on its far side) the lightmap
  is sampled on the edge and half a texel outside it: the outside (the chart's dilated gutter) may not be darker
  than the edge by more than SEAM levels of 255. A dark gutter or an undilated chart edge is the dark line the
  linear filter would pull into the picture.
- Fresh: the build's record carries a digest of the bake's inputs (the lamplight sources and lights.json); a source
  edit without a new bake of the shipped room fails here.
- Banding and grain: the build's record (tools/room/lamplight/lightmap.json, this room's by its SHA-256) of the
  back wall's chart: between neighbouring texels a view can see, the light steps by at most MEDIAN levels of 255
  at the median (the 8-bit dither's own step is 1) and P95 at the 95th percentile (a lamp's pool, the sun's edge).
  The per-vertex bake stepped at every 30 cm cell, and an unfiltered bake is grain (median over 2).
"""
import pathlib
import struct

root = pathlib.Path(__file__).resolve().parents[2]
d = (root / 'assets/romfs/room/room.bbr').read_bytes()
SEAM, MEDIAN, P95 = 8, 1.5, 16   # a face next to a hole in its chart (the window) meets filled-in texels: a few levels; a black gutter is tens
magic, ver, nstyle, ntex, npart, nanc, stride, nv, ni, _style = struct.unpack_from('<4sHHHHHHII8s', d, 0)
assert magic == b'BBR1' and ver == 4 and stride == 16, (magic, ver, stride)
o = 32
tex = [struct.unpack_from('<8sHHHHII', d, o + 24 * i) for i in range(ntex)]
o += 24 * ntex
parts = {}
for i in range(npart):
    p = struct.unpack_from('<12sBBBB12sII3f', d, o + 48 * i)
    parts[p[0].rstrip(b'\0').decode()] = (p[6], p[7])
o += 48 * npart
walls = {}
for i in range(nanc):
    name, *values = struct.unpack_from('<16s10f', d, o + 56 * i)
    name = name.rstrip(b'\0')
    if name in (b'poster', b'board'):
        x, y, z, width, height, toward = values[:6]
        walls[name] = (x, toward, ((y - height / 2, y + height / 2), (z - width / 2, z + width / 2)))
o += 56 * nanc
styles = [struct.unpack_from('<8sIIHHHH', d, o + 24 * i) for i in range(nstyle)]
o += 24 * nstyle
vert_at, idx_at = o, o + 16 * nv
luv_at = idx_at + (ni * 2 + 3) // 4 * 4
luv = [struct.unpack_from('<2h', d, luv_at + 4 * i) for i in range(nv)]
pos = [struct.unpack_from('<3h', d, vert_at + 16 * i) for i in range(nv)]


def untile(off, w, h):
    """The map as rows of luma (0..255), top first."""
    out = [[0.0] * w for _ in range(h)]
    for y in range(h):
        row = out[y]
        for x in range(w):
            i = (((y >> 3) * (w >> 3) + (x >> 3)) << 6) | (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3)
            b, g, r = d[off + 3 * i], d[off + 3 * i + 1], d[off + 3 * i + 2]
            row[x] = .299 * r + .587 * g + .114 * b
    return out


def bilinear(m, u, v):
    u, v = u - .5, v - .5
    x0, y0 = int(u // 1), int(v // 1)
    fx, fy = u - x0, v - y0
    g = lambda y, x: m[min(max(y, 0), len(m) - 1)][min(max(x, 0), len(m[0]) - 1)]
    return (g(y0, x0) * (1 - fx) + g(y0, x0 + 1) * fx) * (1 - fy) + (g(y0 + 1, x0) * (1 - fx) + g(y0 + 1, x0 + 1) * fx) * fy


first, last = parts['static'], parts['a_card']
room = range(first[0], last[0] + last[1], 3)
index = lambda i: struct.unpack_from('<H', d, idx_at + 2 * i)[0]
tris = [(index(t), index(t + 1), index(t + 2)) for t in room]
white = lambda i: luv[i][0] < 4 * 16 and luv[i][1] < 4 * 16
charted = [t for t in tris if not any(white(i) for i in t)]
assert all(white(i) == white(t[0]) for t in tris for i in t), 'a triangle is half charted'
assert len(charted) > 200, len(charted)
cols = [d[s[1]:s[1] + 4 * nv] for s in styles]
for t in charted:   # a charted face's colour is its part's flat tint: one colour at all three corners, in every style
    for c in cols:
        assert len({c[4 * i:4 * i + 3] for i in t}) == 1, 'a charted face carries light in its vertices (its corners differ)'
# which texels a charted face covers (its texel centres, half a texel of slack): a point beyond them is a chart's border
cover = [bytearray(512) for _ in range(256)]
for t in charted:
    P = [(luv[i][0] / 16, luv[i][1] / 16) for i in t]
    area = (P[1][0] - P[0][0]) * (P[2][1] - P[0][1]) - (P[2][0] - P[0][0]) * (P[1][1] - P[0][1])
    if abs(area) < 1e-6:
        continue
    for y in range(max(0, int(min(p[1] for p in P) - 1)), min(256, int(max(p[1] for p in P) + 2))):
        for x in range(max(0, int(min(p[0] for p in P) - 1)), min(512, int(max(p[0] for p in P) + 2))):
            ok = True
            for k in range(3):
                (ax, ay), (bx, by) = P[k], P[(k + 1) % 3]
                L = ((bx - ax) ** 2 + (by - ay) ** 2) ** .5 or 1
                if ((bx - ax) * (y + .5 - ay) - (by - ay) * (x + .5 - ax)) / L * (1 if area > 0 else -1) < -0.5:
                    ok = False
                    break
            if ok:
                cover[y][x] = 1
def covered_wall_cutout(a, b, inside, fraction):
    """The wall continues behind the frame's recess here, covered by the frame and backing.

    These chart interiors can have a shadow gradient. The exterior chart gutter is still
    checked by the bake and every exposed edge below uses the original seam limit.
    """
    if a[0] != b[0] or a[0] != inside[0]:
        return False
    for x, toward, bounds in walls.values():
        if not 0 < (x - a[0]) * toward <= 12:
            continue
        for cross, along in ((1, 2), (2, 1)):
            if a[cross] != b[cross] or a[along] == b[along]:
                continue
            lo, hi = bounds[cross - 1]
            start, end = bounds[along - 1]
            point = a[along] + (b[along] - a[along]) * fraction
            if not start <= point <= end:
                continue
            if abs(a[cross] - lo) <= 1 and inside[cross] < lo:
                return True
            if abs(a[cross] - hi) <= 1 and inside[cross] > hi:
                return True
    return False


report = []
for s in styles:
    name, w, h, fmt, _p, off, size = tex[s[6]]
    assert (w, h, fmt, size) == (512, 256, 4, 512 * 256 * 3), (name, w, h, fmt, size)
    m = untile(off, w, h)
    assert all(m[y][x] == 255 for y in range(4) for x in range(4)), 'the white block'
    worst = 0.0
    for t in charted:
        P = [(luv[i][0] / 16, luv[i][1] / 16) for i in t]
        cx, cy = sum(p[0] for p in P) / 3, sum(p[1] for p in P) / 3
        for k in range(3):
            (ax, ay), (bx, by) = P[k], P[(k + 1) % 3]
            ex, ey = bx - ax, by - ay
            L = (ex * ex + ey * ey) ** .5
            if L < 1:
                continue
            nx, ny = ey / L, -ex / L
            if max(abs(nx), abs(ny)) < 0.999:
                continue                                # a diagonal inside a face: charts are rectangles, their borders run along the texels
            if (cx - ax) * nx + (cy - ay) * ny > 0:
                nx, ny = -nx, -ny                       # outward
            for q in range(1, int(L)):
                x, y = ax + ex * q / L, ay + ey * q / L
                ox, oy = x + nx * 1.0, y + ny * 1.0
                if 0 <= int(oy) < 256 and 0 <= int(ox) < 512 and cover[int(oy)][int(ox)]:
                    continue                            # another face of the chart lies there: not a border
                if covered_wall_cutout(pos[t[k]], pos[t[(k + 1) % 3]], pos[t[(k + 2) % 3]], q / L):
                    continue
                worst = max(worst, bilinear(m, x, y) - bilinear(m, x + nx * .5, y + ny * .5))
    assert worst <= SEAM, '%s: the lightmap is %.1f levels darker just outside a chart\'s border than on it (a seam)' % (s[0].rstrip(b'\0').decode(), worst)
    report.append('%s seam %.1f' % (s[0].rstrip(b'\0').decode(), worst))
import hashlib
import json
rec = json.loads((root / 'tools/room/lamplight/lightmap.json').read_text())
assert rec['room'] == hashlib.sha256(d).hexdigest(), 'lightmap.json is not the shipped room\'s: copy it from the build that made room.bbr'
# the shipped room was baked from these sources and checked by these gates: the digest lightmap.inputs_digest wrote,
# over the files named in bake-inputs.txt (names and bytes, in that order)
h = hashlib.sha256()
for name in (root / 'tools/room/lamplight/bake-inputs.txt').read_text().split():
    h.update(name.encode() + b'\0' + (root / 'tools/room/lamplight' / name).read_bytes() + b'\0')
assert rec.get('inputs') == h.hexdigest(), 'the room\'s sources or gates changed since room.bbr was baked: run tools/room/build.sh and install its room.bbr and lightmap.json'
assert rec['depth']['violations'] == 0 and rec['depth']['pairs'] > 100 and rec['depth']['min_units'] >= 2, rec['depth']
assert rec['size'] == [512, 256] and rec['used'] <= 512 * 256 and rec['density'] >= 0.9, rec
for style, b in rec['back_wall'].items():
    assert b['pairs'] > 5000 and b['median'] <= MEDIAN and b['p95'] <= P95, (style, b)
    report.append('%s wall step median %.1f p95 %.1f' % (style, b['median'], b['p95']))
print('room lightmap: %d of %d room triangles charted, %s; one light path PASS' % (len(charted), len(tris), '; '.join(report)))
