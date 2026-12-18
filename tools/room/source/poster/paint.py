"""The source of the framed painting on the room's back wall (tex.py PAINTING).

Our own picture, made here (no photo, no other picture's pixels): two front-facing farmers before a white gabled
farmhouse with a pointed window; he holds a baguette upright. Painted at 576 x 768 as lit forms (every rounded shape
is shaded as an ellipsoid under one sun from the upper left), then roughened like brushwork. It is brought down to the
picture's 24 x 32 texels through area averaging, at most 16
colours by a weighted k-means (the faces and the loaf weigh eight times a texel of sky or grass), and by hand only
what turned to mush: one dark texel per eye and the loaf's shaded edge.

    python3 tools/room/source/poster/paint.py OUTDIR

writes painting-source.png, painting.png and room_poster.png there and prints the palette and rows to paste into
tools/room/lamplight/tex.py. Needs NumPy and Pillow (the room build itself needs neither this script nor Pillow: it
reads the texels from tex.py). Pillow's filters may differ between versions by a texel; tex.py holds the picked take.
Units are the picture's texels (24 x 32); K source pixels a texel."""
import sys
import numpy as np
from PIL import Image, ImageFilter

K = 24
Wt, Ht = 24, 32
H, W = Ht * K, Wt * K
Y, X = np.mgrid[0:H, 0:W].astype(np.float64)
X = (X + .5) / K
Y = (Y + .5) / K
L = np.array([-0.52, -0.58, 0.63]); L /= np.linalg.norm(L)
rng = np.random.default_rng(7)


def noise(scale, seed):
    r = np.random.default_rng(seed)
    small = r.random((int(H / (scale * K)) + 2, int(W / (scale * K)) + 2))
    im = Image.fromarray((small * 255).astype(np.uint8)).resize((W, H), Image.BICUBIC)
    return np.asarray(im, np.float64) / 255 - .5


def col(h):
    h = h.lstrip('#')
    return np.array([int(h[i:i + 2], 16) for i in (0, 2, 4)], np.float64) / 255


def soft(d, w=0.06):
    """Coverage from a signed distance in texels (negative inside)."""
    return np.clip(.5 - d / w, 0, 1)


def over(img, c, a):
    img[:] = img * (1 - a[..., None]) + c * a[..., None]


def ell(cx, cy, rx, ry):
    u, v = (X - cx) / rx, (Y - cy) / ry
    r2 = u * u + v * v
    nz = np.sqrt(np.clip(1 - r2, 0, 1))
    n = np.stack([u, v, nz], -1)
    return soft((np.sqrt(r2) - 1) * min(rx, ry)), n


def lit(base, n, amb=0.42, warm=0.06):
    d = np.clip((n * L).sum(-1), 0, 1)
    k = amb + (1 - amb) * d
    c = base[None, None, :] * k[..., None]
    return c + warm * (d ** 6)[..., None] * np.array([1, .9, .7])


def capsule(x0, y0, x1, y1, r):
    """A lit rod from (x0, y0) to (x1, y1): coverage and normals across it."""
    px, py = X - x0, Y - y0
    dx, dy = x1 - x0, y1 - y0
    ln = np.hypot(dx, dy)
    t = np.clip((px * dx + py * dy) / ln ** 2, 0, 1)
    qx, qy = px - t * dx, py - t * dy
    dist = np.hypot(qx, qy)
    nz = np.sqrt(np.clip(1 - (dist / r) ** 2, 0, 1))
    n = np.stack([qx / r, qy / r, nz], -1)
    return soft(dist - r), n, t


def flat(base, shade_x=0.0, shade_y=0.0):
    k = 1 + shade_x * (X - 12) / 12 + shade_y * (Y - 16) / 16
    return base[None, None, :] * k[..., None]


def paint(dark=1.0):
    img = np.zeros((H, W, 3))
    # sky: a late light, warmer and paler towards the horizon, two soft clouds
    t = np.clip(Y / 16, 0, 1)[..., None]
    img[:] = col('#7fa6c4') * (1 - t) + col('#d9dcc6') * t
    for cx, cy, rx, ry in ((5, 3.2, 3.6, 1.1), (19.5, 5.2, 3.2, .9), (16, 2.0, 2.2, .6)):
        a, n = ell(cx, cy, rx, ry)
        over(img, lit(col('#f2ecd8'), n, .75), a * .8)
    # the yard: grass running back to the trees, darker near us
    g = np.clip((Y - 13.5) / 10, 0, 1)[..., None]
    over(img, (col('#8fa25a') * (1 - g) + col('#55703a') * g) * (1 + .2 * noise(.6, 3))[..., None], soft(13.6 - Y, .8))
    # trees behind the house: round crowns, lit from the upper left
    for cx, cy, r, c in ((2.2, 11.5, 3.4, '#4f7440'), (5.2, 13.2, 2.6, '#3f6236'), (21.6, 11.2, 3.2, '#4a6e3c'), (18.6, 13.5, 2.4, '#3b5c34'), (23.5, 14, 2.6, '#557a44')):
        a, n = ell(cx, cy, r, r * .95)
        over(img, lit(col(c), n, .5) * (1 + .25 * noise(.5, int(cx * 10))[..., None]), a)
    # the farmhouse: board-and-batten white, a steep gable, the pointed window under it
    gx = 11.5
    roof = (Y > 1.2 + np.abs(X - gx) * 1.05)
    wall = roof & (Y > 2.2 + np.abs(X - gx) * 1.05) & (np.abs(X - gx) < 6.4) & (Y < 18.5)
    over(img, flat(col('#6b4a3a'), -.2), soft(-(Y - (1.2 + np.abs(X - gx) * 1.05)), .1) * (np.abs(X - gx) < 7.4) * (Y < 2.4 + np.abs(X - gx) * 1.05 + .9) * (Y < 10.3))
    batten = .92 + .08 * (np.sin(X * np.pi * 2.0) > .7)
    wallc = flat(col('#efe6d2'), -.12, -.05) * batten[..., None]
    over(img, wallc, wall.astype(float))
    over(img, flat(col('#8f9694')), (wall & (Y > 9.6) & (Y < 10.3)).astype(float))            # the porch roof's shadow line
    over(img, flat(col('#b9c0bc'), -.1), (wall & (Y >= 10.3)).astype(float))                    # the porch, in half shade
    win = (np.abs(X - gx) < 1.05) & (Y < 9.0) & (Y > 3.6 + np.abs(X - gx) * 1.9)
    over(img, flat(col('#f6f0e0')), ((np.abs(X - gx) < 1.3) & (Y < 9.3) & (Y > 3.1 + np.abs(X - gx) * 1.9) & wall).astype(float))
    over(img, flat(col('#27303a')), win.astype(float))
    over(img, flat(col('#5d7078')), (win & (X < gx - .1) & (Y > 6.2)).astype(float) * .6)      # the sky in its glass
    over(img, flat(col('#f6f0e0')), (win & ((np.abs(X - gx) < .09) | (np.abs(Y - 6.2) < .09))).astype(float))
    # ---- the woman (left)
    skin, skin2 = col('#e8ae84'), col('#d99a72')
    a, n = ell(6.9, 13.0, 2.75, 3.25); over(img, lit(col('#5a3b24'), n, .5), a)                 # hair, drawn back
    a, n = ell(7.0, 13.7, 2.25, 2.9); over(img, lit(skin, n, .55), a)
    a, n = ell(6.9, 11.4, 2.4, 1.3); over(img, lit(col('#553621'), n, .5), a * (Y < 12.0))      # the parting
    over(img, flat(col('#b98568')), soft(np.hypot((X - 7.0) / .55, (Y - 15.35) / .11) - 1, .5) * .8)   # mouth
    for ex in (6.0, 7.9):
        over(img, flat(col('#2a2220')), soft(np.hypot((X - ex) / .33, (Y - 13.3) / .26) - 1, .5))
        over(img, flat(col('#5a3b24')), soft(np.hypot((X - ex) / .5, (Y - 12.75) / .1) - 1, .5) * .8)
    over(img, flat(skin2 * .86), soft(np.hypot((X - 7.25) / .16, (Y - 14.1) / .5) - 1, .5) * .35)   # nose shadow
    a, n = ell(7.0, 17.0, 1.0, 1.4); over(img, lit(skin2, n, .5) * .9, a * (Y > 16.2))           # neck
    # her dress: dark, a print apron over it, a white collar with a cameo
    body = soft(np.maximum(np.abs(X - 6.6) - (4.9 + (Y - 18) * .08), 17.6 + .25 * np.abs(X - 6.9) ** 1.5 - Y), .15) * (Y > 17)
    a, n = ell(6.6, 30, 6.2, 13); over(img, lit(col('#2e2a33'), n, .55), body)
    apron = soft(np.maximum(np.abs(X - 6.7) - (2.9 + (Y - 20) * .06), 20.2 - Y), .15)
    over(img, lit(col('#7c5638'), n, .6) * (1 + .22 * (np.sin(X * 7) * np.sin(Y * 7) > .3))[..., None], apron * body)
    over(img, flat(col('#f3ecda')), soft(np.maximum(np.abs(X - 7.0) - 1.7, np.abs(Y - 17.9) - .45 + .12 * np.abs(X - 7)), .12))
    a, n = ell(7.0, 18.2, .42, .5); over(img, lit(col('#c98a4c'), n, .6), a)
    # ---- the farmer (right)
    a, n = ell(17.4, 11.6, 2.75, 3.75); over(img, lit(skin * np.array([1.0, .97, .95]), n, .52), a)
    for sx in (-1, 1):                                                                             # grey hair at the sides
        a2, n2 = ell(17.4 + sx * 2.45, 11.9, .7, 1.7); over(img, lit(col('#9a9288'), n2, .6), a2)
    over(img, flat(col('#a87458')), soft(np.hypot((X - 17.4) / .7, (Y - 14.25) / .14) - 1, .5) * .8)  # a set mouth
    over(img, flat(skin2 * .8), soft(np.hypot((X - 17.5) / .25, (Y - 12.7) / .75) - 1, .5) * .45)
    for ex in (16.3, 18.5):                                                                        # round glasses
        ring = np.abs(np.hypot(X - ex, Y - 11.5) - .62)
        over(img, flat(col('#2a2220')), soft(np.hypot((X - ex) / .3, (Y - 11.55) / .24) - 1, .5))
        over(img, flat(col('#3a3230')), soft(ring - .09, .08) * .9)
    over(img, flat(col('#3a3230')), (np.abs(Y - 11.4) < .08) * (np.abs(X - 17.4) < .5) * .9)
    a, n = ell(17.4, 15.9, 1.05, 1.5); over(img, lit(skin2, n, .5) * .88, a * (Y > 15.0))
    body = soft(np.maximum(np.abs(X - 18.0) - (5.6 + (Y - 17) * .07), 16.6 + .22 * np.abs(X - 17.4) ** 1.5 - Y), .15) * (Y > 16)
    a, n = ell(18.0, 30, 7.0, 14); over(img, lit(col('#23232b'), n, .55), body)                    # jacket
    shirt = soft(np.maximum(np.abs(X - 17.4) - 1.5, 16.4 - Y), .12) * (Y < 20.2)
    over(img, lit(col('#ece4d0'), n, .7) * (1 - .1 * (np.sin(X * 14) > .6))[..., None], shirt * body)
    bib = soft(np.maximum(np.abs(X - 17.5) - 2.3, 19.2 - Y), .12)
    over(img, lit(col('#44567a'), n, .62), bib * body)
    for sx in (-1, 1):                                                                             # the straps
        over(img, lit(col('#3c4c6c'), n, .62), soft(np.abs(X - (17.5 + sx * 1.9)) - .35, .1) * (Y > 16.9) * (Y < 19.4) * body)
    # ---- the baguette, upright in his fist: a lit rod, pale scores across the crust
    a, n, t = capsule(13.25, 6.2, 13.75, 23.2, 1.15)
    crust = lit(col('#d29848'), n, .5, .16)
    score = (np.sin((t * 6.2 + (X - 13.5) * .09) * np.pi * 2) > .72) & (np.abs(n[..., 0]) < .75)
    crust = np.where(score[..., None], lit(col('#f0d49a'), n, .6), crust)
    crust *= (1 + .1 * noise(.35, 5))[..., None]
    over(img, crust, a)
    # his hand around it
    a, n = ell(13.7, 21.9, 1.45, 1.25); over(img, lit(skin2, n, .5), a)
    for fy in (21.2, 21.9, 22.6):
        over(img, flat(skin2 * .72), soft(np.abs(Y - fy) - .05, .08) * a * (X < 14.6) * .7)
    a, n = ell(15.6, 23.4, 2.3, 1.2); over(img, lit(col('#23232b'), n, .55), a * (X > 14.6))      # the sleeve behind it
    # brushwork: a little colour drift, the strokes dragged, the weave of the canvas
    img *= (1 + .07 * noise(1.6, 11) + .05 * noise(.5, 12))[..., None]
    img = np.clip(img * dark, 0, 1)
    im = Image.fromarray((img * 255).astype(np.uint8))
    dxy = (noise(.7, 21) * 2.2 * K * .12, noise(.7, 22) * 2.2 * K * .12)
    yy, xx = np.mgrid[0:H, 0:W]
    src = np.asarray(im)[np.clip((yy + dxy[1]).astype(int), 0, H - 1), np.clip((xx + dxy[0]).astype(int), 0, W - 1)]
    im = Image.fromarray(src).filter(ImageFilter.ModeFilter(7)).filter(ImageFilter.GaussianBlur(.8))
    return im


def reduce(a, colours, weight):
    """At most `colours` colours: weighted k-means over the picture's own texels (the best of 40 random starts). The
    faces and the loaf weigh eight times a texel of sky or grass, so the small things the picture is about keep
    palette entries of their own instead of being averaged into the background."""
    P = a.reshape(-1, 3).astype(np.float64)
    w = weight.reshape(-1).astype(np.float64)
    r = np.random.default_rng(3)
    best = None
    for _ in range(40):
        C = P[r.choice(len(P), colours, replace=False, p=w / w.sum())].copy()
        for _ in range(25):
            lab = np.argmin(((P[:, None, :] - C[None]) ** 2).sum(-1), 1)
            for k in range(colours):
                m = lab == k
                if m.any():
                    C[k] = (P[m] * w[m, None]).sum(0) / w[m].sum()
        lab = np.argmin(((P[:, None, :] - C[None]) ** 2).sum(-1), 1)
        err = (((P - C[lab]) ** 2).sum(1) * w).sum()
        if best is None or err < best[0]:
            best = (err, C[lab])
    return np.rint(best[1]).astype(np.uint8).reshape(a.shape)


def take(src, crop, colours, name, out, fixes=True):
    """Down to the poster's 24 x 32 texels: an area average (every texel is the mean of the paint under it), then at
    most `colours` colours without dither, then by hand only what turned to mush: the eyes and the loaf's dark edge."""
    x0, y0, x1, y1 = crop
    im = src.crop((int(x0 * K), int(y0 * K), int(x1 * K), int(y1 * K))).resize((Wt, Ht), Image.BOX)
    a = np.asarray(im).copy()
    if fixes:
        sx, sy = Wt / (x1 - x0), Ht / (y1 - y0)
        tx = lambda x, y: (int((x - x0) * sx), int((y - y0) * sy))
        for ex, ey in ((6.0, 13.3), (7.9, 13.3), (16.3, 11.55), (18.5, 11.55)):      # four eyes, one dark texel each
            px, py = tx(ex, ey)
            if 0 <= px < Wt and 0 <= py < Ht:
                a[py, px] = (a[py, px] * .38).astype(np.uint8)
        bx0, _ = tx(14.55, 0)                                                          # the loaf's shaded side keeps an edge
        for ty in range(*sorted((tx(0, 6.6)[1], tx(0, 20.6)[1]))):
            if 0 <= bx0 < Wt and 0 <= ty < Ht:
                a[ty, bx0] = (a[ty, bx0] * .8).astype(np.uint8)
    sx, sy = Wt / (x1 - x0), Ht / (y1 - y0)
    ty, tx_ = np.mgrid[0:Ht, 0:Wt]
    ux, uy = x0 + (tx_ + .5) / sx, y0 + (ty + .5) / sy                               # each texel's place in the painting
    wgt = np.ones((Ht, Wt))
    for cx, cy, rx, ry in ((7.0, 13.6, 2.6, 3.2), (17.4, 11.8, 2.9, 3.9), (13.5, 14.5, 1.4, 9.0), (13.7, 21.9, 1.6, 1.4)):
        wgt[((ux - cx) / rx) ** 2 + ((uy - cy) / ry) ** 2 <= 1] = 8
    q = Image.fromarray(reduce(a, colours, wgt))
    q.save(f'{out}/{name}.png')
    return q


if __name__ == '__main__':
    out = sys.argv[1] if len(sys.argv) > 1 else '.'
    src = paint()
    src.save(out + '/painting-source.png')
    art = take(src, (2.25, 6, 21.75, 32), 16, 'painting', out)      # closer on the two; the gable's top is cut by the frame
    art.resize((192, 256), Image.Resampling.NEAREST).save(out + '/room_poster.png')
    # tex.py's PAINTING_PAL and PAINTING: the colours on the atlas' RGB555 grid, darkest first, a hex digit a texel
    a = (np.asarray(art).astype(int) * 31 + 127) // 255
    cols = sorted({tuple(c) for c in a.reshape(-1, 3)}, key=lambda c: c[0] * 2 + c[1] * 5 + c[2])
    print('PAINTING_PAL =', tuple('#%02x%02x%02x' % tuple(int(round(v * 255 / 31)) for v in c) for c in cols))
    print('PAINTING = (')
    for row in a:
        print("    '%s'," % ''.join('%x' % cols.index(tuple(c)) for c in row))
    print(')')
