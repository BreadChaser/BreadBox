"""The Room's baked light as a texture: charts, the bake's sample points, the lightmap image.

One light path for the whole room: light = lightmap texel x vertex colour x the style's range.
- A *charted* surface (a part's polygons in one plane: walls, wainscot, floor, rug, ceiling, furniture faces) has
  light / range in the lightmap and its flat tint in the vertex colour.
- A *vertex-lit* prop (curved or smooth-shaded, or a face under MIN_AREA: cushions, the lamp, pots, leaves, mugs)
  has its lightmap uv on the white texel and light x tint / range in the vertex colour.

Charts are planes, so there is no unwrap: a chart is its face group's bounding rectangle in the plane, at the part's
density (texels a metre), with texel centres exactly on the rectangle's edges: a face's uv runs 0.5 .. n - 0.5 of its
own chart and never samples a neighbour's texels. Charts are sorted by (height, width, name) and shelf-packed with a
gutter: the same geometry gives the same layout in every build. A texel is *open* when its centre lies on one of the
group's polygons and nothing stands within COVER in front of it; the bake samples only open texels (one key each),
and every other texel takes its nearest open neighbour's light (dilation), so neither the bake's dark behind a
picture nor an unbaked texel ever bleeds into the light that is seen: no dark seam at a chart's or a frame's edge.

The bake itself is the per-vertex Cycles bake (gi.py) on a bake-only mesh: a small triangle at every open texel,
2 mm off its surface and invisible to rays, three corners with the texel's key. Tone, falloff, gains, the fixes and
wall_hold then work on texel keys exactly as they did on vertex keys.
"""
import math

import numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree

W, H = 512, 256                # the lightmap (texels): one RGB8 texture a style
WHITE = (2.0, 2.0)             # the vertex-lit props' texel: the middle of a 4 x 4 white block at the map's top left
MIN_AREA, MIN_SIDE = 0.02, 0.04   # a face group smaller than this stays vertex-lit (m2, m)
TOUCH = 0.01                   # polygons of a plane this close are one island, one chart (m)
COVER = 0.06                   # a texel with something this close in front of it is never seen (m)
GUTTER = 1                     # texels of dilation round every chart
# texels a metre, before the packer's common factor: the back wall and the rug (where Home looks and the sun lands)
# at the albedo's 32, the side walls and the floor a little under, what no view lingers on low
DENSITY = {'wall': 32, 'wainscot': 32, 'floor': 24, 'rug': 32, 'trim': 16, 'ceiling': 6, 'beam': 6}
SIDE = 0.75                    # the side walls' share of their part's density (seen at a slant, half out of view)
DEFAULT_DENSITY = 16           # furniture and frames
ROOM_GROUPS = ('static', 'p_tv', 'p_lib', 'p_set', 'p_tog', 'p_share')   # a_card moves (its pivot): vertex-lit


class Sampler:
    """A bake-only stand-in for a charted part: its texels' sample triangles (gi.scene makes one object of it)."""

    def __init__(self, part):
        self.name, self.link = 'lm:' + part.name, part.name
        self.mat, self.tint, self.group = part.mat, part.tint, part.group
        self.smooth, self.unlit, self.dim, self.emit, self.cast, self.vcol = False, False, part.dim, 0.0, False, None


def basis(n):
    """Two in-plane axes for a plane's normal: e2 up where the plane is upright."""
    n = Vector(n).normalized()
    if abs(n.z) > 0.9:
        e1 = Vector((1, 0, 0))
    else:
        e1 = Vector((0, 0, 1)).cross(n).normalized()
    return e1, n.cross(e1).normalized()


def chartable(part):
    return not part.smooth and not part.unlit and part.vcol is None and part.cast and part.group in ROOM_GROUPS


def find(pieces, keys, scale=1.0):
    """The charts of a mesh: [dict(part, n, o, e1, e2, w, h, nx, ny, polys, kids)] in a fixed order; scale: a factor
    on every density (the packer lowers it until the charts fit)."""
    groups = {}
    for pi, (part, corners) in enumerate(pieces):
        if not chartable(part):
            continue
        n = Vector(corners[0][1]).normalized()
        if any((Vector(c[1]).normalized() - n).length > 1e-3 for c in corners):
            continue
        g = groups.setdefault((part.name, tuple(round(x, 3) for x in n), round(n.dot(corners[0][0]), 3)), dict(part=part, n=n, polys=[], idx=[]))
        g['polys'].append([c[0] for c in corners])
        g['idx'].append(pi)
    out = []
    for key in sorted(groups):
        g = groups[key]
        e1, e2 = basis(g['n'])
        flat = [[(p.dot(e1), p.dot(e2)) for p in poly] for poly in g['polys']]
        box = [(min(q[0] for q in f), max(q[0] for q in f), min(q[1] for q in f), max(q[1] for q in f)) for f in flat]
        # islands: polygons of the plane that touch (the three rails' tops are one plane and three islands; a chart
        # over all of them would be the whole room, empty)
        island = list(range(len(flat)))

        def root(i):
            while island[i] != i:
                island[i] = island[island[i]]
                i = island[i]
            return i
        for i in range(len(flat)):
            for j in range(i):
                if box[i][0] <= box[j][1] + TOUCH and box[j][0] <= box[i][1] + TOUCH and box[i][2] <= box[j][3] + TOUCH and box[j][2] <= box[i][3] + TOUCH:
                    island[root(i)] = root(j)
        area_of = lambda q: abs(sum(q[k][0] * q[(k + 1) % len(q)][1] - q[(k + 1) % len(q)][0] * q[k][1] for k in range(len(q)))) / 2
        islands = []
        for r in sorted({root(i) for i in range(len(flat))}, key=lambda r: (box[r][0], box[r][2])):
            ids = [i for i in range(len(flat)) if root(i) == r]
            rect = (max(box[i][1] for i in ids) - min(box[i][0] for i in ids)) * (max(box[i][3] for i in ids) - min(box[i][2] for i in ids))
            # an island that fills under 40 % of its rectangle (the rails' tops round the room: a U) is charted polygon by polygon
            islands += [ids] if sum(area_of(flat[i]) for i in ids) >= 0.4 * rect else [[i] for i in ids]
        for ids in islands:
            a0, a1 = min(box[i][0] for i in ids), max(box[i][1] for i in ids)
            b0, b1 = min(box[i][2] for i in ids), max(box[i][3] for i in ids)
            w, h = a1 - a0, b1 - b0
            area = sum(area_of(flat[i]) for i in ids)
            if area < MIN_AREA or min(w, h) < MIN_SIDE:
                continue
            d = DENSITY.get(g['part'].name, DEFAULT_DENSITY) * scale * (SIDE if g['part'].name in ('wall', 'wainscot') and abs(g['n'].x) > 0.5 else 1.0)
            polys = [g['polys'][i] for i in ids]
            out.append(dict(part=g['part'], n=g['n'], polys=polys, idx=[g['idx'][i] for i in ids], key=key + (round(a0, 3), round(b0, 3)), e1=e1, e2=e2,
                            a0=a0, b0=b0, w=w, h=h, o=g['n'] * key[2],
                            nx=max(2, int(math.ceil(w * d)) + 1), ny=max(2, int(math.ceil(h * d)) + 1)))
    return out


def pack(charts):
    """Shelf packing, tallest first, each chart with its gutter; False when they do not fit."""
    x = y = shelf = 0
    y = 4 + GUTTER                                   # under the white block's row
    order = sorted(charts, key=lambda c: (-c['ny'], -c['nx'], c['key']))
    for c in order:
        cw, ch = c['nx'] + 2 * GUTTER, c['ny'] + 2 * GUTTER
        if x + cw > W:
            x, y, shelf = 0, y + shelf, 0
        if y + ch > H:
            return False
        c['x'], c['y'] = x + GUTTER, y + GUTTER
        x += cw
        shelf = max(shelf, ch)
    return True


def layout(pieces, keys):
    """Charts that fit the map: the densities are lowered a tenth at a time until they do."""
    scale = 1.0                                      # never over the listed densities: the albedo's own on the back wall
    while True:
        charts = find(pieces, keys, scale)
        if pack(charts):
            return charts, scale
        scale *= 0.95
        assert scale > 0.3, 'the room does not fit its lightmap'


def texel_point(c, i, j):
    a = c['a0'] + c['w'] * i / (c['nx'] - 1)
    b = c['b0'] + c['h'] * j / (c['ny'] - 1)
    return c['e1'] * a + c['e2'] * b + c['n'] * c['n'].dot(c['o'])


def inside(poly2, a, b, tol):
    """Is (a, b) inside the convex polygon (either winding), within tol?"""
    sign = 0
    for i in range(len(poly2)):
        (x0, y0), (x1, y1) = poly2[i], poly2[(i + 1) % len(poly2)]
        L = math.hypot(x1 - x0, y1 - y0)
        if L < 1e-9:
            continue
        d = ((x1 - x0) * (b - y0) - (y1 - y0) * (a - x0)) / L
        if abs(d) <= tol:
            continue
        s = 1 if d > 0 else -1
        if sign and s != sign:
            return False
        sign = s
    return True


def occluders(polys):
    vertices, faces = [], []
    for part, corners in polys:
        if part.unlit or not part.cast:
            continue
        first = len(vertices)
        vertices.extend(c[0] for c in corners)
        faces.append(tuple(range(first, len(vertices))))
    return BVHTree.FromPolygons(vertices, faces)


def build(pieces, keys, polys):
    """Lay the charts out and add their open texels to `keys`. Returns dict(charts, scale, chart_of {piece index:
    its chart}, pieces (the bake's sample triangles), texels used); uv(chart, point) is a point's place in the map.
    The uv belongs to a polygon's corner, not to a light key: two faces of one plane can be two charts.
    Each chart gets `kid` (ny, nx): its texels' keys, -1 where a texel is not open."""
    charts, scale = layout(pieces, keys)
    tree = occluders(polys)
    chart_of, samples = {}, []
    stand = {}
    used = 0
    for c in charts:
        part, n, e1, e2 = c['part'], c['n'], c['e1'], c['e2']
        for pi in c['idx']:
            chart_of[pi] = c
        polys2 = [[(p.dot(e1), p.dot(e2)) for p in poly] for poly in c['polys']]
        boxes = [(min(q[0] for q in p2), max(q[0] for q in p2), min(q[1] for q in p2), max(q[1] for q in p2)) for p2 in polys2]
        tol = 0.5 * max(c['w'] / (c['nx'] - 1), c['h'] / (c['ny'] - 1)) + 1e-4
        kidmap = np.full((c['ny'], c['nx']), -1, np.int64)
        sp = stand.setdefault(part.name, Sampler(part))
        for j in range(c['ny']):
            b = c['b0'] + c['h'] * j / (c['ny'] - 1)
            for i in range(c['nx']):
                a = c['a0'] + c['w'] * i / (c['nx'] - 1)
                if not any(x0 - tol <= a <= x1 + tol and y0 - tol <= b <= y1 + tol and inside(p2, a, b, tol) for p2, (x0, x1, y0, y1) in zip(polys2, boxes)):
                    continue
                p = texel_point(c, i, j)
                if tree.ray_cast(p + n * 0.003, n, COVER)[0] is not None:
                    continue
                kidmap[j, i] = len(keys)
                # the sample point: a little inside the chart (on its edge a corner of the triangle would be behind the next wall)
                qa = min(max(a, c['a0'] + min(0.006, c['w'] / 4)), c['a0'] + c['w'] - min(0.006, c['w'] / 4))
                qb = min(max(b, c['b0'] + min(0.006, c['h'] / 4)), c['b0'] + c['h'] - min(0.006, c['h'] / 4))
                q = e1 * qa + e2 * qb + n * (n.dot(c['o']) + 0.002)
                tri = [(q + e1 * 0.003, n, len(keys)), (q - e1 * 0.0015 + e2 * 0.0026, n, len(keys)), (q - e1 * 0.0015 - e2 * 0.0026, n, len(keys))]
                samples.append((sp, tri))
                keys.append((part, p, n))
        c['kid'] = kidmap
        used += (c['nx'] + 2 * GUTTER) * (c['ny'] + 2 * GUTTER)
    return dict(charts=charts, scale=scale, chart_of=chart_of, pieces=samples, used=used)


def uv(c, p):
    """A point of a charted face in lightmap texels (texel centres at .5)."""
    return (c['x'] + 0.5 + (p.dot(c['e1']) - c['a0']) / c['w'] * (c['nx'] - 1), c['y'] + 0.5 + (p.dot(c['e2']) - c['b0']) / c['h'] * (c['ny'] - 1))


def fill(img, open_):
    """Every texel that is not open takes its nearest open neighbour's value (within the chart's own rectangle)."""
    if open_.all() or not open_.any():
        return img
    img, open_ = img.copy(), open_.copy()
    while not open_.all():
        acc = np.zeros_like(img)
        cnt = np.zeros(open_.shape)
        for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0)):
            src = np.roll(open_, (dy, dx), (0, 1))
            val = np.roll(img, (dy, dx), (0, 1))
            if dy == 1: src[0] = False
            if dy == -1: src[-1] = False
            if dx == 1: src[:, 0] = False
            if dx == -1: src[:, -1] = False
            acc += val * src[..., None]
            cnt += src
        new = ~open_ & (cnt > 0)
        img[new] = acc[new] / cnt[new][:, None]
        open_ |= new
    return img


def chart_image(c, values):
    """A chart's (ny, nx, 3) picture of per-key values, open texels only filled in, the rest dilated."""
    k = c['kid']
    img = np.zeros(k.shape + (3,))
    img[k >= 0] = values[k[k >= 0]]
    return fill(img, k >= 0)


def shifts(a, r=1):
    """The (2r + 1) squared neighbours of every texel (edge texels repeat), stacked."""
    p = np.pad(a, ((r, r), (r, r)) + ((0, 0),) * (a.ndim - 2), mode='edge')
    return np.stack([p[r + dy:r + dy + a.shape[0], r + dx:r + dx + a.shape[1]] for dy in range(-r, r + 1) for dx in range(-r, r + 1)])


def denoise(E, LM, spec):
    """The bake's sampling noise off the charts. Every chart: a 3 x 3 median (a texel far from its neighbours is a
    stray sample: the speckles of a dim, indirectly lit wall). The named parts' charts ({part: [radius m, range]})
    then a bilateral filter in the chart's own picture: Gaussian over the radius, weighted down where the light
    differs (log ratio, sigma = range) as judged on the 3 x 3 mean, not on the noisy texel itself, so the sun's
    shafts and shadow edges stay and the grain between them goes. Writes the open texels' keys back."""
    E = E.copy()
    for c in LM['charts']:
        k = c['kid']
        if min(k.shape) < 3:
            continue
        img = np.median(shifts(chart_image(c, E)), axis=0)
        s = spec.get(c['part'].name)
        if s:
            radius, rng = s
            step = max(c['w'] / (c['nx'] - 1), c['h'] / (c['ny'] - 1))
            r = max(1, int(round(radius / step)))
            L = np.log(np.maximum(shifts(img.mean(-1)).mean(0), 1e-6))
            acc = np.zeros_like(img)
            wsum = np.zeros(L.shape)
            pad = np.pad(img, ((r, r), (r, r), (0, 0)), mode='edge')
            padL = np.pad(L, r, mode='edge')
            for dy in range(-r, r + 1):
                for dx in range(-r, r + 1):
                    d2 = (dx * dx + dy * dy) * step * step
                    if d2 > radius * radius:
                        continue
                    v = pad[r + dy:r + dy + L.shape[0], r + dx:r + dx + L.shape[1]]
                    l = padL[r + dy:r + dy + L.shape[0], r + dx:r + dx + L.shape[1]]
                    w = math.exp(-d2 / (2 * (radius / 2) ** 2)) * np.exp(-(l - L) ** 2 / (2 * rng * rng))
                    acc += v * w[..., None]
                    wsum += w
            img = acc / wsum[..., None]
        E[k[k >= 0]] = img[k >= 0]
    return E


BAYER8 = np.array([[0, 32, 8, 40, 2, 34, 10, 42], [48, 16, 56, 24, 50, 18, 58, 26], [12, 44, 4, 36, 14, 46, 6, 38],
                   [60, 28, 52, 20, 62, 30, 54, 22], [3, 35, 11, 43, 1, 33, 9, 41], [51, 19, 59, 27, 49, 17, 57, 25],
                   [15, 47, 7, 39, 13, 45, 5, 37], [63, 31, 55, 23, 61, 29, 53, 21]]) / 64.0


def image(LM, light, lrange):
    """The style's lightmap (H, W, 3) uint8: light x the part's dim / range, ordered-dithered to 8 bits; every chart
    with its gutter dilated; the white block for the vertex-lit props; unused texels black."""
    img = np.zeros((H, W, 3))
    img[0:4, 0:4] = 1.0
    for c in LM['charts']:
        pic = np.clip(chart_image(c, light) * c['part'].dim / lrange, 0, 1)
        pic = np.pad(pic, ((GUTTER, GUTTER), (GUTTER, GUTTER), (0, 0)), mode='edge')
        img[c['y'] - GUTTER:c['y'] + c['ny'] + GUTTER, c['x'] - GUTTER:c['x'] + c['nx'] + GUTTER] = pic
    yy, xx = np.mgrid[0:H, 0:W]
    out = np.clip(np.floor(img * 255 + BAYER8[yy % 8, xx % 8][..., None]), 0, 255).astype(np.uint8)
    for c in LM['charts']:   # the gutter is its edge texel's copy after the dither too
        x, y, nx, ny = c['x'], c['y'], c['nx'], c['ny']
        out[y - GUTTER:y + ny + GUTTER, x - GUTTER:x + nx + GUTTER] = np.pad(out[y:y + ny, x:x + nx], ((GUTTER, GUTTER), (GUTTER, GUTTER), (0, 0)), mode='edge')
    return out


def tiled(img):
    """RGB8 rows top first -> the PICA's layout: 8 x 8 tiles in Morton order, bytes B, G, R (as room_scene.c's tile16
    orders its 16-bit texels: the first row in memory is the top)."""
    h, w = img.shape[:2]
    yy, xx = np.mgrid[0:h, 0:w]
    i = (((yy >> 3) * (w >> 3) + (xx >> 3)) << 6) | (xx & 1) | ((yy & 1) << 1) | ((xx & 2) << 1) | ((yy & 2) << 2) | ((xx & 4) << 2) | ((yy & 4) << 3)
    out = np.zeros((h * w, 3), np.uint8)
    out[i.reshape(-1)] = img.reshape(-1, 3)[:, ::-1]
    return out.tobytes()


def seams(LM, img):
    """The seam check on a finished map: [(chart, worst step)] where a gutter texel differs from the chart's edge
    texel next to it (it must be its copy: 0), or an open edge texel is darker than its inward open neighbour by
    more than the texels one step further in differ (a dark rim the bake did not put there)."""
    out = []
    f = img.astype(float).mean(-1)
    for c in LM['charts']:
        x, y, nx, ny = c['x'], c['y'], c['nx'], c['ny']
        g = max(abs(f[y - 1, x:x + nx] - f[y, x:x + nx]).max(), abs(f[y + ny, x:x + nx] - f[y + ny - 1, x:x + nx]).max(),
                abs(f[y:y + ny, x - 1] - f[y:y + ny, x]).max(), abs(f[y:y + ny, x + nx] - f[y:y + ny, x + nx - 1]).max())
        out.append((c['key'], float(g)))
    return out


def banding(LM, img, part='wall'):
    """How smooth the light is on the back wall's chart: over every pair of neighbouring texels a view can see (both
    open), the step in levels of 255 at the median and at the 95th percentile (the sun's own edges are the few
    above it). The per-vertex bake stepped at every 30 cm cell; noise shows as a high median."""
    f = img.astype(float).mean(-1)
    steps = []
    for c in LM['charts']:
        if c['part'].name != part or abs(c['n'].y) < 0.9:
            continue
        k = c['kid'] >= 0
        a = f[c['y']:c['y'] + c['ny'], c['x']:c['x'] + c['nx']]
        steps += list(np.abs(a[:, 1:] - a[:, :-1])[k[:, 1:] & k[:, :-1]]) + list(np.abs(a[1:] - a[:-1])[k[1:] & k[:-1]])
    steps = np.sort(np.array(steps))
    return dict(pairs=len(steps), median=round(float(steps[len(steps) // 2]), 2), p95=round(float(steps[len(steps) * 95 // 100]), 2))


def inputs_digest(here):
    """SHA-256 over the files a bake and its gates depend on, named in bake-inputs.txt (names and bytes, in that
    order; this file and the list itself are in it): the build writes it into lightmap.json, tests/room/lightmap.py
    compares it with the tree. A light, geometry or gate edit without a new bake of the shipped room.bbr then fails
    the host suite instead of shipping a stale or unchecked room."""
    import hashlib
    import os
    h = hashlib.sha256()
    for name in open(os.path.join(here, 'bake-inputs.txt')).read().split():
        h.update(name.encode() + b'\0' + open(os.path.join(here, name), 'rb').read() + b'\0')
    return h.hexdigest()
