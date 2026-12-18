#!/usr/bin/env python3
"""The Room's named fixes are data, each switchable alone, and nothing else of the light moved.

lights.json "fixes" lists what the shipped room applies (build.py --fixes overrides it for a comparison build):
`fixture` leaves the picture light's boxes off the bookcase, `frame` keeps the window's frame from going black
against the view, `wall` filters the bake's noise on the walls, floor and
ceiling (in their lightmap charts), `window` rolls the light off on the window's frame and the desk and
weakens the window's bloom. The room's own parameters (lights.json "room") are checked too. Held here: the three are on, their settings are present and stay local (the wall filter
names only wall surfaces and keeps the sun's shafts: a narrow light range; the roll-off names only the window's and
the desk's parts and starts above neutral light), and the shipped room has the bookcase without the boxes.
"""
import json
import pathlib
import struct

root = pathlib.Path(__file__).resolve().parents[2]
rig = json.loads((root / 'tools/room/lamplight/lights.json').read_text())
assert rig['fixes'] == ['fixture', 'wall', 'window', 'frame'], rig['fixes']
for sid, st in rig['styles'].items():
    fix = st['gi']['fix']
    assert set(fix['denoise']) <= {'wall', 'ceiling', 'wainscot', 'floor', 'rug', 'trim'}, sid
    for part, (radius, light_range) in fix['denoise'].items():
        assert 0 < radius <= 0.6 and 0 < light_range <= 0.2, (sid, part, 'the filter would smear the sun\'s shafts')
    if 'knee' in fix:
        assert set(fix['knee']['parts']) <= {'frame', 'reveal', 'desk', 'drawers', 'pulls'}, sid
        assert 1.0 < fix['knee']['knee'] < fix['knee']['top'] <= st['gi']['range'], sid
        assert 0 < fix['window_glow'] < st['glow']['window'][1], sid
    if 'lift' in fix:   # only the window's own frame, and never above neutral light: a floor, not a glow
        assert fix['lift']['parts'] == ['frame'] and 0 < fix['lift']['floor'] <= 1.0, sid
d = (root / 'assets/romfs/room/room.bbr').read_bytes()
nv, ni = struct.unpack_from('<II', d, 16)
# the room's own parameters and what they add: the sun's beams as a part of their own, a handful of dust motes
room = rig['room']
# the beams' named parameters and presets (tools/room/lamplight/beams.py): the shipped room has none, or barely any
presets = room['beam_presets']
shipped = room['beams']['preset']
assert set(room['beams']) == {'preset'} and set(presets) == {'none', 'wash', 'faint', 'subtle', 'medium', 'strong'}, room['beams']
for name, q in presets.items():
    assert set(q) - {'wash'} == {'strength', 'softness', 'reach', 'motes', 'mote_strength', 'window_glow'}, (name, sorted(q))
    assert 0 <= q['strength'] <= 0.5 and 0 < q['softness'] <= 1 and 0 <= q['reach'] <= 1 and 0 <= q['motes'] <= 13, (name, q)
assert presets['faint']['strength'] < presets['subtle']['strength'] < presets['medium']['strength'] < presets['strong']['strength']
assert presets[shipped]['strength'] <= 0.15 and presets[shipped]['motes'] <= 6, 'the shipped beams are barely there'
assert presets[shipped]['window_glow'] <= rig['styles']['day']['gi']['fix']['window_glow'], 'the window stays readable'
assert room['seats'] in ('round', 'square') and 0.5 <= room['bookcase'] <= 1.0, room
assert len(room['plant']) == 2 and abs(room['plant'][0]) < 2.4 and -3.6 < room['plant'][1] < 2.0, room
assert 'beam' in rig['styles']['day']['glow'] and 'beam' not in rig['styles']['night']['glow'], 'the sun\'s beams are Day\'s only'
ntex, npart = struct.unpack_from('<HH', d, 8)
names = [d[32 + ntex * 24 + 48 * i:][:12].rstrip(b'\0').decode() for i in range(npart)]
counts = {n: struct.unpack_from('<I', d, 32 + ntex * 24 + 48 * i + 32)[0] for i, n in enumerate(names)}
if shipped == 'none':
    assert 'beams' not in names and counts.get('motes', 0) == 0, names
else:
    assert 'beams' in names and 'motes' in names and names.index('beams') > names.index('a_card'), names
    assert 0 < counts['beams'] <= 6 * 54 and counts['motes'] == 6 * presets[shipped]['motes'], counts   # six sheets of 18 triangles
if room.get('edge_aa'):   # the bookcase's soft edges: blended quads on its long front edges, drawn after the room's own parts
    assert 0 < room['edge_aa']['width'] <= 0.03 and 0 < room['edge_aa']['alpha'] <= 255, room['edge_aa']
    assert 'fringe' in names and names.index('fringe') > names.index('a_card') and counts['fringe'] % 6 == 0 and counts['fringe'] >= 56 * 6, (names, counts)

# ---- what the named choices did to the shipped room itself (its geometry and its light), not to the settings
nstyle, nanc = struct.unpack_from('<H', d, 6)[0], struct.unpack_from('<H', d, 12)[0]
part_at = 32 + ntex * 24
vert_at = part_at + 48 * npart + 56 * nanc + 24 * nstyle
idx_at = vert_at + 16 * nv
luv_at = idx_at + (ni * 2 + 3) // 4 * 4
pos = [struct.unpack_from('<3h', d, vert_at + 16 * i) for i in range(nv)]
part_range = {n: struct.unpack_from('<II', d, part_at + 48 * i + 28) for i, n in enumerate(names)}


def part_vertices(name):
    first, count = part_range[name]
    return sorted({struct.unpack_from('<H', d, idx_at + 2 * i)[0] for i in range(first, first + count)})


# the seats: seen from above, a round pouf's rim is the same distance from its middle all the way round; a square
# cushion's corners are 1.4 times further than its sides
import math
seats = [pos[i] for i in part_vertices('p_tog') if pos[i][1] < 400]
mid = sorted(p[0] for p in seats)[len(seats) // 2]
for one in ([p for p in seats if p[0] < mid], [p for p in seats if p[0] >= mid]):
    cx = (max(p[0] for p in one) + min(p[0] for p in one)) / 2
    cz = (max(p[2] for p in one) + min(p[2] for p in one)) / 2
    rim = {}
    for x, _y, z in one:
        k = int((math.atan2(z - cz, x - cx) + math.pi) / (2 * math.pi) * 16) % 16
        rim[k] = max(rim.get(k, 0), math.hypot(x - cx, z - cz))
    ratio = max(rim.values()) / min(rim.values())
    assert (ratio < 1.15) == (room['seats'] == 'round'), 'the seats are %s in lights.json, their rim varies by %.2f in the room file' % (room['seats'], ratio)

# the frame fix: the window's glazing bars are lit wood, not a silhouette against the view. Their faces towards the
# room carry their light in the day's lightmap: at every corner of the bars it is at least the fix's floor.
if 'frame' in rig['fixes']:
    styles = [struct.unpack_from('<8sIIHHHH', d, part_at + 48 * npart + 56 * nanc + 24 * i) for i in range(nstyle)]
    tex = [struct.unpack_from('<8sHHHHII', d, 32 + 24 * i) for i in range(ntex)]
    _n, w, h, _f, _p, off, _s = tex[styles[0][6]]
    lrange = styles[0][5] or 2
    floor = rig['styles']['day']['gi']['fix']['lift']['floor']
    tint = [int(rig['styles']['day']['tint']['frame'][k:k + 2], 16) / 255 for k in (1, 3, 5)]
    luma = lambda r, g, b: .299 * r + .587 * g + .114 * b

    def light(i):
        """A vertex' display light (1.0 = neutral): the lightmap's texel at its lightmap uv, or, for a face too small
        for the map (its uv on the white block), its own colour without the part's tint."""
        u, v = struct.unpack_from('<2h', d, luv_at + 4 * i)
        if u < 64 and v < 64:
            r, g, b = d[styles[0][1] + 4 * i:styles[0][1] + 4 * i + 3]
            return luma(r, g, b) / (255 / lrange) / luma(*tint)
        x, y = min(u // 16, w - 1), min(v // 16, h - 1)
        t = (((y >> 3) * (w >> 3) + (x >> 3)) << 6) | (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3)
        return luma(d[off + 3 * t + 2], d[off + 3 * t + 1], d[off + 3 * t]) / 255 * lrange

    # BBR mm: the vertical bar at x 1500, the cross bar at y 1720, both 420 to 450 mm behind the bookcase's front plane
    bars = [i for i in part_vertices('static') if 418 <= pos[i][2] <= 452 and ((1478 <= pos[i][0] <= 1522 and 1040 <= pos[i][1] <= 2160) or (990 <= pos[i][0] <= 2010 and 1698 <= pos[i][1] <= 1742))]
    lit = [light(i) for i in bars]
    assert len(lit) >= 16, 'the glazing bars were not found (%d corners)' % len(lit)
    assert min(lit) >= floor * 0.85, 'a glazing bar is dark against the view: light %.2f at a corner, the floor is %.2f' % (min(lit), floor)
assert nv < 6500 and ni // 3 < 3800, 'the room grew: %d vertices, %d triangles' % (nv, ni // 3)
print('room fixes: fixture, wall, window, frame on; local settings; %s seats, lit glazing bars; %d vertices, %d triangles PASS' % (room['seats'], nv, ni // 3))
