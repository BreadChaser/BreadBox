"""The sun's beams through the window: thin additive sheets from the panes along the sun's direction, as light in
still, dusty air. Barely there: soft edged, a little brighter just inside the glass, uneven along their length and
gone well before they land; never brighter than the lit patch they lead to.

lights.json "room": {"beams": {"preset": NAME, ...}} with "beam_presets": {NAME: {...}}; a key given in "beams"
itself overrides the preset's. The named parameters (the room editor's sliders):
  strength     peak brightness one sheet adds, as a share of full white (three sheets overlap at most from Home)
  softness     share of a pane's width over which a sheet's edges feather out (1 = no flat core at all)
  reach        how far along its way to where the light lands a beam is still visible (it fades to nothing there)
  motes        the number of dust motes (at most 13); mote_strength their brightness (the style's glow "mote" x this)
  window_glow  the strength of the window's bloom (the style's glow "window"; absent: the window fix's)
  wash         true: one wide sheet over the whole window instead of one per pane and height (no stripes)
and the fixed layout: heights (where in the panes the sheets start, metres). The colour is the style's glow "beam".

Each sheet starts on a horizontal line across one pane, runs along the sun's `aim` and would end where that light
lands: on the desk, the table or the floor (a ray against the room's own geometry, so no beam passes through
furniture). It is a 3 x 3 grid of quads coloured per vertex (no texture: the atlas' white texel): across the pane
nothing, full, full, nothing (the feather); along the beam nothing at the glass (the window's view stays clear),
full a little way in, an uneven half further on, nothing at `reach`. Every sheet differs a little (a fixed
sequence, no randomness in the build). The app draws the part `beams` once, added, depth tested, after the room.
"""
from mathutils import Vector
from mathutils.bvhtree import BVHTree

import scene

HEIGHTS = [1.30, 1.56, 1.94]
PARAMS = ('strength', 'softness', 'reach', 'motes', 'mote_strength', 'window_glow', 'wash')


def resolve(room):
    """The beams' parameters: the preset named in room["beams"], overridden by its own keys; None = no beams."""
    b = room.get('beams')
    if b is None or b.get('preset') == 'none':
        return None
    spec = dict(heights=HEIGHTS, strength=0.15, softness=0.7, reach=0.75, motes=6, mote_strength=0.5)
    spec.update(room.get('beam_presets', {}).get(b.get('preset'), {}))
    spec.update({k: v for k, v in b.items() if k != 'preset'})
    return spec


def occluders(polys):
    vertices, faces = [], []
    for part, corners in polys:
        if part.unlit or not part.cast or part.name in ('frame', 'reveal', 'wall'):
            continue
        first = len(vertices)
        vertices.extend(c[0] for c in corners)
        faces.append(tuple(range(first, len(vertices))))
    return BVHTree.FromPolygons(vertices, faces)


def panes():
    """(x0, x1) of the two pane columns and (z0, z1) of the two rows, inside the frame and the glazing bars."""
    x0, x1, z0, z1 = scene.WIN
    xm, zm = (x0 + x1) / 2, (z0 + z1) / 2 + 0.12
    return [(x0, xm - 0.02), (xm + 0.02, x1)], [(z0, zm - 0.02), (zm + 0.02, z1)]


def h1(i, k):
    """A fixed pseudo-random number 0..1 for sheet i, purpose k."""
    x = (i * 73 + k * 151 + 17) * 2654435761 % 4294967296
    return (x >> 8) % 1000 / 999.0


def sheets(polys, aim, spec):
    """[rows]: per sheet 4 rows (along the beam) of 4 (point, brightness 0..1) across the pane."""
    d = Vector(aim).normalized()
    tree = occluders(polys)
    cols, rows = panes()
    heights = spec['heights']
    if spec.get('wash'):   # one wide, soft sheet over the whole window: light in the air without a stripe per pane
        cols = [(cols[0][0], cols[-1][1])]
        heights = [(rows[0][0] + rows[-1][1]) / 2 + 0.05]
    s = min(max(spec['softness'], 0.05), 0.98)
    across = ((0.0, 0.0), (s / 2, 1.0), (1 - s / 2, 1.0), (1.0, 0.0))
    out = []
    i = 0
    for z in heights:
        if not spec.get('wash') and not any(a < z < b for a, b in rows):
            continue
        for xa, xb in cols:
            a, b = Vector((xa, scene.RY1 - 0.06, z)), Vector((xb, scene.RY1 - 0.06, z))
            hit = tree.ray_cast((a + b) / 2, d, 12.0)
            length = (hit[3] if hit[0] is not None else z / -d.z) * spec['reach']
            level = 0.8 + 0.4 * h1(i, 0)                                     # this sheet as a whole
            along = ((0.0, 0.0), (0.10 + 0.06 * h1(i, 1), level), (0.42 + 0.2 * h1(i, 2), level * (0.3 + 0.35 * h1(i, 3))), (1.0, 0.0))
            out.append([[(a + (b - a) * u + d * (length * t), fu * ft) for u, fu in across] for t, ft in along])
            i += 1
    return out


def motes(polys, aim, spec):
    """Fixed places inside the beams' bright part (never at their edges or beyond their reach)."""
    S = sheets(polys, aim, spec)
    out = []
    for i in range(min(int(spec['motes']), 13) if S else 0):
        g = S[(i * 5 + 1) % len(S)]
        u, t = 0.3 + 0.4 * h1(i, 7), 0.15 + 0.5 * h1(i, 8)
        a, b = g[1][1][0].lerp(g[1][2][0], u), g[2][1][0].lerp(g[2][2][0], u)
        out.append(tuple(a.lerp(b, t)))
    return out
