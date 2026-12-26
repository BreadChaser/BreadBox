#!/usr/bin/env python3
"""The app's pen-drawn icon set: every icon is a few pen strokes on a 24 x 24 grid.

One stroke engine (one weight, pen-pressure swell, tapered open ends, a slight drift, the pen running a
little past where a closed shape started) draws every icon, so the set reads as one hand.
Writes assets/romfs/ui/icons/<name>.png (32 x 32, black ink, the shape in alpha; the app tints it).

  uv run -q --with pillow --with numpy python tools/art/pen_icons.py [OUT_DIR]
"""
from math import cos, hypot, pi, sin
from pathlib import Path
import sys
import zlib

import numpy as np
from PIL import Image, ImageDraw

SIZE = 24
OUT_SIZE = 32
SS = 8  # supersampling per output pixel

PEN = dict(width=1.9, wobble=0.42, wobble_len=9, overlap=1.4, pressure=0.22)


def _noise1d(n, seed, smooth):
    rng = np.random.default_rng(seed)
    v = rng.normal(0, 1, n + smooth * 2)
    k = np.hanning(smooth * 2 + 1)
    k /= k.sum()
    v = np.convolve(v, k, mode="same")[smooth:smooth + n]
    return v / (np.abs(v).max() + 1e-6)


def _resample(pts, closed, step=0.5):
    seq = list(pts) + ([pts[0]] if closed else [])
    out = [seq[0]]
    for a, b in zip(seq, seq[1:]):
        d = hypot(b[0] - a[0], b[1] - a[1])
        n = max(1, int(d / step))
        out += [(a[0] + (b[0] - a[0]) * k / n, a[1] + (b[1] - a[1]) * k / n) for k in range(1, n + 1)]
    return out


def seed_of(*parts):
    return zlib.crc32(repr(parts).encode()) % 99991


def jitter(pts, seed, amt=0.35):
    """A hand never lands exactly on the grid: nudge each vertex a little, the same way every run."""
    rng = np.random.default_rng(seed)
    return [(x + rng.uniform(-amt, amt), y + rng.uniform(-amt, amt)) for x, y in pts]


def stroke(layer, pts, closed, seed, width, scale):
    """One pen stroke onto an L layer drawn at `scale` pixels per grid unit."""
    dense = _resample(pts, closed)
    if closed:  # the pen runs a little past where it started
        a, b = dense[0], dense[min(len(dense) - 1, 6)]
        L = hypot(b[0] - a[0], b[1] - a[1]) or 1
        dense += [(a[0] + (b[0] - a[0]) / L * 0.5 * i, a[1] + (b[1] - a[1]) / L * 0.5 * i)
                  for i in range(1, int(PEN["overlap"] / 0.5))]
    nz = _noise1d(len(dense), seed, PEN["wobble_len"]) * PEN["wobble"]
    out = []
    for i, (x, y) in enumerate(dense):  # low-frequency drift along the normal, never zig-zag
        a, b = dense[max(0, i - 2)], dense[min(len(dense) - 1, i + 2)]
        tx, ty = b[0] - a[0], b[1] - a[1]
        L = hypot(tx, ty) or 1
        out.append((x - ty / L * nz[i], y + tx / L * nz[i]))
    d = ImageDraw.Draw(layer)
    n = len(out)
    pr = 1 + _noise1d(n, seed + 5, 10) * PEN["pressure"]
    for i, (x, y) in enumerate(out):
        t = min(i, n - 1 - i) / max(1, n - 1)
        end = 1 if closed else 0.62 + 0.38 * min(1, t / 0.12)
        r = width * scale / 2 * pr[i] * end
        d.ellipse((x * scale - r, y * scale - r, x * scale + r, y * scale + r), fill=255)


def arcp(cx, cy, r, a0, a1, n=24):
    return [(cx + r * cos(pi / 180 * (a0 + (a1 - a0) * i / n)), cy + r * sin(pi / 180 * (a0 + (a1 - a0) * i / n)))
            for i in range(n + 1)]


def star(cx, cy, ro, ri):
    return [(cx + (ro if i % 2 == 0 else ri) * cos(-pi / 2 + i * pi / 5),
             cy + (ro if i % 2 == 0 else ri) * sin(-pi / 2 + i * pi / 5)) for i in range(10)]


def head(tip, back, size=4.2):
    """An open arrowhead at tip, pointing away from back."""
    dx, dy = tip[0] - back[0], tip[1] - back[1]
    L = hypot(dx, dy) or 1
    ux, uy = dx / L, dy / L
    return ([(tip[0] - ux * size - uy * size * 0.85, tip[1] - uy * size + ux * size * 0.85), tip,
             (tip[0] - ux * size + uy * size * 0.85, tip[1] - uy * size - ux * size * 0.85)], False)


# (points, closed) per stroke. File names are the app's (assets/romfs/ui/icons): slots = save, fav = cheats/star,
# play = resume/continue, import = folder, share = play together.
PEN_ICONS = {
    "search": [(arcp(10, 10, 6.2, 0, 360, 40), False), ([(14.6, 14.6), (20.5, 20.5)], False)],
    "pause": [([(9, 5.5), (9.2, 18.5)], False), ([(15, 5.5), (14.8, 18.5)], False)],
    "notes": [([(15.5, 4), (20, 8.5), (10, 18.5), (5, 19.5), (6, 14)], True),
              ([(13, 6.5), (17.5, 11)], False), ([(11, 21), (19.5, 20.6)], False)],
    "ff": [([(3.5, 6), (11.5, 12), (3.5, 18)], True), ([(12, 6), (20.5, 12), (12, 18)], True)],
    "rewind": [([(20.5, 6), (12.5, 12), (20.5, 18)], True), ([(12, 6), (3.5, 12), (12, 18)], True)],
    "slots": [([(4.5, 4.5), (16, 4.5), (19.5, 8), (19.5, 19.5), (4.5, 19.5)], True),
              ([(8, 4.8), (8, 9.5), (15, 9.5), (15, 4.8)], False),
              ([(8, 19.2), (8, 14), (16, 14), (16, 19.2)], False)],
    "load": [([(4.5, 13), (4.5, 19.5), (19.5, 19.5), (19.5, 13)], False),
             ([(12, 15.5), (12, 4)], False), ([(7.5, 8.5), (12, 4), (16.5, 8.5)], False)],
    "fav": [(star(12, 12.5, 9, 3.8), True)],
    "play": [([(7, 4.5), (19.5, 12), (7, 19.5)], True)],
    # the rest of the set, in the same pen
    "back": [([(5.5, 6.5)] + arcp(13, 13, 6.5, -90, 125, 22), False), head((5, 6.5), (11, 6.5), 3.8)],
    "change": [([(4.5, 8), (19, 8)], False), head((19.5, 8), (12, 8), 3.6),
               ([(19.5, 16), (5, 16)], False), head((4.5, 16), (12, 16), 3.6)],
    "check": [([(4.5, 12.5), (9.8, 18), (19.5, 6)], False)],
    "cross": [([(6, 6), (18, 18)], False), ([(18, 6), (6, 18)], False)],
    "eraser": [([(13, 4.5), (20, 11.5), (12.5, 19), (5.5, 12)], True),
               ([(9.2, 8.3), (16.2, 15.3)], False), ([(4, 20.5), (20, 20.3)], False)],
    "import": [([(3.5, 6), (9.5, 6), (11.5, 8.5), (20.5, 8.5), (20.5, 19), (3.5, 19)], True)],
    "info": [(arcp(12, 12, 8.6, 0, 360, 48), False), ([(12, 11), (12.1, 16.5)], False), ([(12, 7.4), (12.1, 7.8)], False)],
    "open": [([(13, 4.5), (19.5, 4.5), (19.5, 19.5), (13, 19.5)], False),
             ([(3.5, 12), (14, 12)], False), head((14.5, 12), (8, 12), 3.8)],
    "quit": [([(11, 4.5), (4.5, 4.5), (4.5, 19.5), (11, 19.5)], False),
             ([(9.5, 12), (20, 12)], False), head((20.5, 12), (14, 12), 3.8)],
    "reset": [(arcp(12, 12.5, 7.5, -60, 230, 30), False), head((7.2, 6.9), (4.6, 9.6), 3.6)],
    "settings": [([(4, 7), (20, 7)], False), ([(15, 4.5), (15, 9.5)], False),
                 ([(4, 12), (20, 12)], False), ([(8.5, 9.5), (8.5, 14.5)], False),
                 ([(4, 17), (20, 17)], False), ([(13, 14.5), (13, 19.5)], False)],
    "share": [([(3.5, 3.5), (10.5, 3.5), (10.5, 13), (3.5, 13)], True),
              ([(13.5, 11), (20.5, 11), (20.5, 20.5), (13.5, 20.5)], True),
              ([(7, 13.5), (7.5, 17), (13, 17)], False)],
    "sort": [([(4, 7), (20, 7)], False), ([(4, 12), (15.5, 12)], False), ([(4, 17), (11, 17)], False)],
    "trash": [([(4, 6.5), (20, 6.5)], False), ([(9.5, 6.3), (9.8, 3.8), (14.2, 3.8), (14.5, 6.3)], False),
              ([(6, 6.8), (7.2, 20), (16.8, 20), (18, 6.8)], False),
              ([(10, 10), (10.2, 16.5)], False), ([(14, 10), (13.8, 16.5)], False)],
}


def draw_icon(name):
    """The icon as a 32 x 32 L mask sampled from the 24 x 24 logical grid."""
    hi = OUT_SIZE * SS
    scale = hi / SIZE
    layer = Image.new("L", (hi, hi), 0)
    for j, (pts, closed) in enumerate(PEN_ICONS[name]):
        sd = seed_of(name, j)
        if len(pts) < 12:
            pts = jitter(pts, sd)
        stroke(layer, pts, closed, sd, PEN["width"], scale)
    return layer.resize((OUT_SIZE, OUT_SIZE), Image.Resampling.BOX)


def main():
    if sys.argv[1:] == ["--search-mask"]:
        mask = draw_icon("search").resize((18, 18), Image.Resampling.LANCZOS)
        for y in range(18):
            line = " ".join("{%d,%d,%d}," % (x, y, mask.getpixel((x,y))) for x in range(18) if mask.getpixel((x,y)) > 12)
            if line:
                print(line)
        return
    root = Path(__file__).resolve().parents[2]
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else root / "assets/romfs/ui/icons"
    out.mkdir(parents=True, exist_ok=True)
    for name in PEN_ICONS:
        mask = draw_icon(name)
        im = Image.new("RGBA", (OUT_SIZE, OUT_SIZE), (0, 0, 0, 0))
        im.putalpha(mask)
        im.save(out / f"{name}.png", optimize=True)


if __name__ == "__main__":
    main()
