#!/usr/bin/env python3
"""Offline box-art presets for BreadBox's `cover-presets` data-pack section (docs/data-pack.md).

This is the production builder for the box-art heuristics the 3DS otherwise runs on every cover it
downloads. It reads a cover PNG per game (and, where available, a spine logo PNG) and reproduces the
on-device rules bit-for-bit, so an offline preset can replace them:

  * the aspect crop of the picture to its front (near-uniform border trim),
  * the spine logo's ink bounds (its cutout / border trim),
  * the spine background (average) and foreground (dominant saturated) colours,
  * the carton "paper"/edge colour,
  * whether the logo is dark ink on a light spine.

The colours follow the exact on-device pipeline (app/ui/covers_pack.c, covers_png.c,
shelf_scene_spines.c, modules/resident/spine_paper.c): the source is fitted to 256x256 in linear light,
dithered to RGB565, downsampled 4x4 to a 64 px thumbnail, then the average / 12-hue-bin accent / edge-stock
rules run over that thumbnail. The geometry rules (border trim, logo ink box) run over the source picture.

The generator emits one fixed 32-byte little-endian record per game, sorted by the FNV-1a 64 key
(covers_name_hash, app/ui/covers_match.h), and a `pack` step wraps them in a `.bbcp` file:

    header: "BBCP" (4) + format u32 + record count u32 + reserved u32, then a CRC-32 of the header and all
    record bytes, then `count` records. Sorted ascending by key, one record per game; a binary search is the
    whole lookup.

Commands:

    analyze --system ps1 [--logo-dir DIR] --out records.bin --dir DIR
    analyze --system ps1 [--logo-dir DIR] --out records.bin COVER.png "system/name" ...
    pack    --out cover-presets.bbcp records.bin
    verify  cover-presets.bbcp
    dump    cover-presets.bbcp

The same inputs give byte-identical output. `records.bin` is the raw sorted record stream; `pack` re-sorts,
rejects duplicate keys and enforces the 1 MiB cap. Run `cover_presets.py --self-test` for a fast sanity check.
"""

import argparse
import os
import struct
import sys
import zlib

# ---------------------------------------------------------------- constants

COVER_TEX = 256
COVER_THUMB = 64
COVER_BG = (20, 26, 60)                 # covers_pack.h: what transparent pixels turn into
FIVE = [0, 8, 16, 25, 33, 41, 49, 58, 66, 74, 82, 90, 99, 107, 115, 123,
        132, 140, 148, 156, 165, 173, 181, 189, 197, 206, 214, 222, 230, 239, 247, 255]
BAYER = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))

BBCP_MAGIC = b'BBCP'
BBCP_FORMAT = 1
BBCP_HEADER = 16                        # magic + format + count + reserved
BBCP_CRC = 4
BBCP_RECORD = 32
BBCP_CAP = 1 << 20                      # the "any other section" cap

PAPER_CHARCOAL = 0x292929
PAPER_IVORY = 0xf3eddf

# flags bits (the record's `flags` field)
F_HAS_CROP = 1 << 0
F_HAS_LOGO = 1 << 1
F_HAS_ACCENT = 1 << 2
F_LOGO_DARK = 1 << 3
F_RESERVED = ~(F_HAS_CROP | F_HAS_LOGO | F_HAS_ACCENT | F_LOGO_DARK) & 0xFFFF


# ---------------------------------------------------------------- PNG I/O

def _png_rgba(data):
    """Decode a PNG to (w, h, bytes RGBA). Pure stdlib (8-bit, non-interlaced)."""
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        raise ValueError('not a PNG')
    pos = 8
    w = h = None
    bit_depth = color_type = None
    idat = b''
    while pos < len(data):
        (length,) = struct.unpack('>I', data[pos:pos + 4])
        ctype = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + length]
        if ctype == b'IHDR':
            w, h, bit_depth, color_type = struct.unpack('>IIBB', chunk[:10])
        elif ctype == b'IDAT':
            idat += chunk
        elif ctype == b'IEND':
            break
        pos += 12 + length
    if w is None or bit_depth != 8:
        raise ValueError('unsupported PNG (need 8-bit)')
    raw = zlib.decompress(idat)
    ch = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[color_type]
    stride = w * ch
    out = bytearray(w * h * 4)
    prev = bytearray(stride)
    p = 0
    for y in range(h):
        filt = raw[p]
        p += 1
        line = bytearray(raw[p:p + stride])
        p += stride
        if filt == 1:
            for i in range(ch, stride):
                line[i] = (line[i] + line[i - ch]) & 255
        elif filt == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif filt == 3:
            for i in range(stride):
                a = line[i - ch] if i >= ch else 0
                line[i] = (line[i] + (a + prev[i]) // 2) & 255
        elif filt == 4:
            for i in range(stride):
                a = line[i - ch] if i >= ch else 0
                b = prev[i]
                c = prev[i - ch] if i >= ch else 0
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        for x in range(w):
            src = x * ch
            dst = (y * w + x) * 4
            if ch == 1:
                v = line[src]
                out[dst:dst + 4] = bytes((v, v, v, 255))
            elif ch == 3:
                out[dst:dst + 4] = bytes((line[src], line[src + 1], line[src + 2], 255))
            elif ch == 2:
                out[dst:dst + 4] = bytes((line[src], line[src], line[src], line[src + 1]))
            else:
                out[dst:dst + 4] = bytes((line[src], line[src + 1], line[src + 2], line[src + 3]))
        prev = line
    return w, h, bytes(out)


def load_image(path):
    """(w, h, rgba bytes) from a PNG file, via Pillow if present else stdlib."""
    with open(path, 'rb') as f:
        data = f.read()
    try:
        from PIL import Image
        import io
        im = Image.open(io.BytesIO(data)).convert('RGBA')
        return im.width, im.height, im.tobytes()
    except ImportError:
        return _png_rgba(data)


# ---------------------------------------------------------------- key

def fnv1a64(s):
    h = 1469598103934665603
    for b in s.encode('utf-8'):
        h = ((h ^ b) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


# ---------------------------------------------------------------- gamma

def _gamma_tables():
    lin = [0] * 256
    for i in range(256):
        c = i / 255.0
        l = c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4
        lin[i] = int(l * 4095.0 + 0.5)
    srgb = [0] * 4096
    for j in range(4096):
        l = j / 4095.0
        c = l * 12.92 if l <= 0.0031308 else 1.055 * (l ** (1.0 / 2.4)) - 0.055
        srgb[j] = int(c * 255.0 + 0.5)
    return lin, srgb


_LIN, _SRGB = _gamma_tables()


def covers_fit(w, h, max_):
    if w <= max_ and h <= max_:
        return w, h
    if w >= h:
        ow = max_
        oh = (h * max_ + w // 2) // w
    else:
        oh = max_
        ow = (w * max_ + h // 2) // h
    return max(ow, 1), max(oh, 1)


def _quant(v, top, dither):
    q = v * top * 16 // 255
    q = (q + dither) >> 4
    return top if q > top else q


def _to565(r, g, b):
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


# ---------------------------------------------------------------- decode -> 256 -> 64 (the on-device pipeline)

def _decode_cover(rgba, w, h, ow, oh):
    """covers_png_decode: the source, fitted to ow x oh, area-averaged in linear light with alpha flattened."""
    out = [0] * (ow * oh)
    for y in range(oh):
        y0 = y * h // oh
        y1 = (y + 1) * h // oh
        if y1 <= y0:
            y1 = y0 + 1
        sums = [[0, 0, 0] for _ in range(ow)]
        for yy in range(y0, y1):
            for x in range(ow):
                x0 = x * w // ow
                x1 = (x + 1) * w // ow
                if x1 <= x0:
                    x1 = x0 + 1
                for xx in range(x0, x1):
                    p = (yy * w + xx) * 4
                    r, g, b, a = rgba[p], rgba[p + 1], rgba[p + 2], rgba[p + 3]
                    if a != 255:
                        r = (r * a + COVER_BG[0] * (255 - a) + 127) // 255
                        g = (g * a + COVER_BG[1] * (255 - a) + 127) // 255
                        b = (b * a + COVER_BG[2] * (255 - a) + 127) // 255
                    sums[x][0] += _LIN[r]
                    sums[x][1] += _LIN[g]
                    sums[x][2] += _LIN[b]
        for x in range(ow):
            x0 = x * w // ow
            x1 = (x + 1) * w // ow
            if x1 <= x0:
                x1 = x0 + 1
            n = (x1 - x0) * (y1 - y0)
            r = (sums[x][0] + n // 2) // n
            g = (sums[x][1] + n // 2) // n
            b = (sums[x][2] + n // 2) // n
            r = 4095 if r > 4095 else r
            g = 4095 if g > 4095 else g
            b = 4095 if b > 4095 else b
            out[y * ow + x] = (_SRGB[r] << 24) | (_SRGB[g] << 16) | (_SRGB[b] << 8) | 255
    return out


def _pack_256(dec, ow, oh):
    """covers_pack: the fitted picture into a 256x256 RGB565 texture, Bayer-dithered, edges clamped."""
    out = [0] * (COVER_TEX * COVER_TEX)
    for y in range(COVER_TEX):
        cy = y if y < oh else oh - 1
        for x in range(COVER_TEX):
            cx = x if x < ow else ow - 1
            c = dec[cy * ow + cx]
            d = BAYER[y & 3][x & 3]
            r = _quant((c >> 24) & 255, 31, d)
            g = _quant((c >> 16) & 255, 63, d)
            b = _quant((c >> 8) & 255, 31, d)
            out[y * COVER_TEX + x] = (r << 11) | (g << 5) | b
    return out


def _thumb(p256):
    """covers_thumb: 4x4 texels averaged in linear light, then re-dithered to a 64x64 RGB565."""
    out = [0] * (COVER_THUMB * COVER_THUMB)
    rg = [0] * (COVER_THUMB * COVER_THUMB)
    for y in range(COVER_THUMB):
        for x in range(COVER_THUMB):
            r = g = b = 0
            for yy in range(4):
                for xx in range(4):
                    c = p256[(y * 4 + yy) * COVER_TEX + (x * 4 + xx)]
                    g6 = (c >> 5) & 63
                    r += _LIN[FIVE[c >> 11]]
                    g += _LIN[(g6 << 2) | (g6 >> 4)]
                    b += _LIN[FIVE[c & 31]]
            r //= 16
            g //= 16
            b //= 16
            rg[y * COVER_THUMB + x] = (_SRGB[r] << 24) | (_SRGB[g] << 16) | (_SRGB[b] << 8) | 255
    for y in range(COVER_THUMB):
        for x in range(COVER_THUMB):
            c = rg[y * COVER_THUMB + x]
            d = BAYER[y & 3][x & 3]
            r = _quant((c >> 24) & 255, 31, d)
            g = _quant((c >> 16) & 255, 63, d)
            b = _quant((c >> 8) & 255, 31, d)
            out[y * COVER_THUMB + x] = (r << 11) | (g << 5) | b
    return out


# ---------------------------------------------------------------- colours (shelf_scene_spines.c)

def _hue(r, g, b):
    mx = max(r, g, b)
    mn = min(r, g, b)
    d = mx - mn
    if d == 0:
        return 0.0
    if mx == r:
        return (g - b) / d + (6 if (g - b) / d < 0 else 0)
    if mx == g:
        return (b - r) / d + 2
    return (r - g) / d + 4


def _clamp_lightness(r, g, b, lo=0.18, hi=0.82):
    fr, fg, fb = r / 255.0, g / 255.0, b / 255.0
    mx = max(fr, fg, fb)
    mn = min(fr, fg, fb)
    l = (mx + mn) / 2
    if lo <= l <= hi:
        return r, g, b
    d = mx - mn
    sat = d / (1 - abs(2 * l - 1)) if d > 0 else 0.0
    h = _hue(fr * 255, fg * 255, fb * 255)
    l = min(max(l, lo), hi)
    C = (1 - abs(2 * l - 1)) * sat
    X = C * (1 - abs(h % 2 - 1))
    m = l - C / 2
    s = int(h) % 6
    if s == 0:
        o = [C, X, 0.0]
    elif s == 1:
        o = [X, C, 0.0]
    elif s == 2:
        o = [0.0, C, X]
    elif s == 3:
        o = [0.0, X, C]
    elif s == 4:
        o = [X, 0.0, C]
    else:
        o = [C, 0.0, X]
    return int((o[0] + m) * 255 + 0.5), int((o[1] + m) * 255 + 0.5), int((o[2] + m) * 255 + 0.5)


def _average_accent(thumb, tw, th):
    """b->color (average) and b->accent (dominant saturated) over every other texel of the tw x th picture."""
    r = g = bl = k = 0
    bins = [[0.0, 0.0, 0.0, 0.0] for _ in range(12)]
    total = 0.0
    for y in range(0, th, 2):
        for x in range(0, tw, 2):
            c = thumb[y * COVER_THUMB + x]
            cr = (c >> 11) & 31
            cg = (c >> 5) & 63
            cb = c & 31
            r += cr
            g += cg
            bl += cb
            k += 1
            fr, fg, fb = cr / 31.0, cg / 63.0, cb / 31.0
            mx = max(fr, fg, fb)
            mn = min(fr, fg, fb)
            d = mx - mn
            if d <= 0:
                continue
            wt = d
            hh = _hue(fr * 31, fg * 63, fb * 31)
            i = int(hh * 2) % 12
            bins[i][0] += wt
            bins[i][1] += wt * fr
            bins[i][2] += wt * fg
            bins[i][3] += wt * fb
            total += wt
    if not k:
        return 0x0001, 0x0001, False
    cr8 = min(max(r * 255 // 31 // k, 0), 255)
    cg8 = min(max(g * 255 // 63 // k, 0), 255)
    cb8 = min(max(bl * 255 // 31 // k, 0), 255)
    bg = _to565(cr8, cg8, cb8)
    top = max(range(12), key=lambda i: bins[i][0])
    if total > 0.06 * k and bins[top][0] > 0:
        acc = (int(min(max(bins[top][1] / bins[top][0] * 255, 0), 255)),
               int(min(max(bins[top][2] / bins[top][0] * 255, 0), 255)),
               int(min(max(bins[top][3] / bins[top][0] * 255, 0), 255)))
        acc = _clamp_lightness(*acc)
    else:
        acc = (cr8, cg8, cb8)
    fg = _to565(*acc)
    return bg, fg, fg != bg


def _hue_part(p, q, t):
    if t < 0:
        t += 1
    if t > 1:
        t -= 1
    if t < 1 / 6:
        return p + (q - p) * 6 * t
    if t < 0.5:
        return q
    if t < 2 / 3:
        return p + (q - p) * (2 / 3 - t) * 6
    return p


def _paper_of(r8, g8, b8):
    r, g, b = r8 / 255.0, g8 / 255.0, b8 / 255.0
    hi = max(r, g, b)
    lo = min(r, g, b)
    l = (hi + lo) / 2
    d = hi - lo
    s = 0 if d == 0 else d / (1 - (2 * l - 1 if 2 * l - 1 > 0 else 1 - 2 * l))
    h = 0
    if d > 0:
        if hi == r:
            h = (g - b) / d + (6 if g < b else 0)
        elif hi == g:
            h = (b - r) / d + 2
        else:
            h = (r - g) / d + 4
    h /= 6
    if s < 0.12 or l <= 0.07 or l >= 0.93:
        if l < 0.13:
            return PAPER_CHARCOAL
        if l > 0.81:
            return PAPER_IVORY
        s = min(s, 0.08)
        l = min(max(l, 0.28), 0.72)
    else:
        s = min(max(0.86 * s, 0.22), 0.68)
        l = min(max(0.84 * l + 0.08, 0.25), 0.65)
    q = l * (1 + s) if l < 0.5 else l + s - l * s
    p = 2 * l - q
    out_r = int(_hue_part(p, q, h + 1 / 3) * 255 + 0.5)
    out_g = int(_hue_part(p, q, h) * 255 + 0.5)
    out_b = int(_hue_part(p, q, h - 1 / 3) * 255 + 0.5)
    return out_r << 16 | out_g << 8 | out_b


def _edge_stock(thumb, tw, th):
    """spine_edge_stock: mode 3-bit bin over the edge rects, per-channel median, then paper_of."""
    rects = ((34, 5, 88, 9), (88, 18, 94, 76), (34, 84, 75, 89))
    count = [0] * 512
    samples = []
    for (x0, y0, x1, y1) in rects:
        for Y in range(y0, y1 + 1):
            for X in range(x0, x1 + 1):
                x = min(tw * X // 100, tw - 1)
                y = min(th * Y // 100, th - 1)
                c = thumb[y * COVER_THUMB + x]
                r = (c >> 11) * 255 // 31
                g = ((c >> 5) & 63) * 255 // 63
                b = (c & 31) * 255 // 31
                bin_idx = (r >> 5) << 6 | (g >> 5) << 3 | (b >> 5)
                count[bin_idx] += 1
                samples.append((bin_idx, r, g, b))
    if not samples:
        return 0x0001
    best = max(range(512), key=lambda i: count[i])
    members = [s for s in samples if s[0] == best]
    med = []
    for ch in range(3):
        vals = sorted(m[ch + 1] for m in members)
        med.append(vals[(len(vals) + 1) // 2 - 1])
    rgb = _paper_of(*med)
    return _to565((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255)


# ---------------------------------------------------------------- geometry (border trim, logo ink box)

def border_bounds(rgba, w, h, tol=18):
    """Content rect (per-mille) after trimming near-uniform margins."""
    def rgb_at(x, y):
        i = (y * w + x) * 4
        return rgba[i], rgba[i + 1], rgba[i + 2]

    top = 0
    ref = rgb_at(0, 0)
    while top < h // 2:
        if any(abs(rgb_at(x, top)[c] - ref[c]) > tol for x in range(w) for c in range(3)):
            break
        top += 1
    bottom = h
    ref = rgb_at(0, h - 1)
    while bottom > top:
        if any(abs(rgb_at(x, bottom - 1)[c] - ref[c]) > tol for x in range(w) for c in range(3)):
            break
        bottom -= 1
    left = 0
    ref = rgb_at(0, top)
    while left < w // 2:
        if any(abs(rgb_at(left, y)[c] - ref[c]) > tol for y in range(top, bottom) for c in range(3)):
            break
        left += 1
    right = w
    ref = rgb_at(w - 1, top)
    while right > left:
        if any(abs(rgb_at(right - 1, y)[c] - ref[c]) > tol for y in range(top, bottom) for c in range(3)):
            break
        right -= 1
    return (left * 1000 // w, top * 1000 // h, right * 1000 // w, bottom * 1000 // h)


def logo_bounds(rgba, w, h, alpha_threshold=16):
    """Ink bounding box (per-mille) where alpha >= threshold (spine_logo.c)."""
    left = w
    top = h
    right = 0
    bottom = 0
    for y in range(h):
        for x in range(w):
            if rgba[(y * w + x) * 4 + 3] < alpha_threshold:
                continue
            if x < left:
                left = x
            if x >= right:
                right = x + 1
            if y < top:
                top = y
            if y >= bottom:
                bottom = y + 1
    if right <= left or bottom <= top:
        return (0, 0, 0, 0)
    return (left * 1000 // w, top * 1000 // h, right * 1000 // w, bottom * 1000 // h)


def _logo_dark(rgba, w, h, alpha_threshold=16):
    """True when the logo is dark ink: its ink-weighted brightness (spine_logo.c) is below 128."""
    ink = 0
    light = 0
    for y in range(h):
        for x in range(w):
            i = (y * w + x) * 4
            a = rgba[i + 3]
            if a < alpha_threshold:
                continue
            r, g, b = rgba[i], rgba[i + 1], rgba[i + 2]
            l = (54 * r + 183 * g + 19 * b) >> 8
            ink += a
            light += l * a
    if not ink:
        return False
    return light // ink < 128


# ---------------------------------------------------------------- records

def analyze_cover(rgba, w, h, logo_rgba=None, logo_w=0, logo_h=0):
    """-> (crop, logo, bg565, fg565, edge565, flags). Geometry over the source, colours over the thumbnail."""
    crop = border_bounds(rgba, w, h)
    logo = logo_bounds(logo_rgba, logo_w, logo_h) if logo_rgba else (0, 0, 0, 0)

    ow, oh = covers_fit(w, h, COVER_TEX)
    dec = _decode_cover(rgba, w, h, ow, oh)
    p256 = _pack_256(dec, ow, oh)
    thumb = _thumb(p256)
    tw, th = (ow + 3) // 4, (oh + 3) // 4
    bg, fg, has_accent = _average_accent(thumb, tw, th)
    edge = _edge_stock(thumb, tw, th)

    flags = 0
    if crop != (0, 0, 1000, 1000):
        flags |= F_HAS_CROP
    if logo != (0, 0, 0, 0):
        flags |= F_HAS_LOGO
        if _logo_dark(logo_rgba, logo_w, logo_h):
            flags |= F_LOGO_DARK
    if has_accent:
        flags |= F_HAS_ACCENT
    return crop, logo, bg, fg, edge, flags


def make_record(system, name, rgba, w, h, logo_rgba=None, logo_w=0, logo_h=0):
    key = fnv1a64('%s/%s' % (system, name))
    crop, logo, bg, fg, edge, flags = analyze_cover(rgba, w, h, logo_rgba, logo_w, logo_h)
    if not (flags & F_HAS_CROP):
        crop = (0, 0, 0, 0)
    if not (flags & F_HAS_LOGO):
        logo = (0, 0, 0, 0)
    return struct.pack('<Q12H', key, *crop, *logo, bg, fg, edge, flags)


# ---------------------------------------------------------------- .bbcp pack / parse

def pack_records(records):
    """A sorted (by key) list of 32-byte records -> .bbcp bytes. Rejects duplicates and the cap."""
    data = b''.join(records)
    if len(data) % BBCP_RECORD:
        raise ValueError('record stream is not a whole number of 32-byte records')
    count = len(data) // BBCP_RECORD
    header = struct.pack('<4sIII', BBCP_MAGIC, BBCP_FORMAT, count, 0)
    crc = zlib.crc32(data, zlib.crc32(header)) & 0xFFFFFFFF
    body = header + struct.pack('<I', crc) + data
    if len(body) > BBCP_CAP:
        raise ValueError('cover-presets pack is %d bytes, over the 1 MiB cap' % len(body))
    prev = None
    for i in range(count):
        key = struct.unpack_from('<Q', data, i * BBCP_RECORD)[0]
        if prev is not None and key <= prev:
            raise ValueError('records are not strictly sorted by key (duplicate or out of order)')
        prev = key
    return body


def pack_stream(stream):
    """A raw record byte stream -> .bbcp bytes (sorted first, then packed)."""
    if len(stream) % BBCP_RECORD:
        raise ValueError('record stream is not a whole number of 32-byte records')
    records = [stream[i:i + BBCP_RECORD] for i in range(0, len(stream), BBCP_RECORD)]
    records.sort(key=lambda r: struct.unpack('<Q', r[:8])[0])
    return pack_records(records)


class BadPack(Exception):
    pass


def parse_bbcp(data):
    """.bbcp bytes -> list of (key, crop, logo, bg, fg, edge, flags) tuples. Raises BadPack."""
    if len(data) < BBCP_HEADER + BBCP_CRC:
        raise BadPack('shorter than its header')
    magic, ver, count, reserved = struct.unpack_from('<4sIII', data, 0)
    if magic != BBCP_MAGIC:
        raise BadPack('not a BBCP file')
    if ver != BBCP_FORMAT:
        raise BadPack('format %d is not %d' % (ver, BBCP_FORMAT))
    if reserved != 0:
        raise BadPack('reserved header field is not zero')
    body = data[BBCP_HEADER + BBCP_CRC:]
    crc = struct.unpack_from('<I', data, BBCP_HEADER)[0]
    if zlib.crc32(body, zlib.crc32(data[:BBCP_HEADER])) & 0xFFFFFFFF != crc:
        raise BadPack('checksum wrong')
    if len(body) != count * BBCP_RECORD:
        raise BadPack('header says %d records, the file has %d' % (count, len(body) // BBCP_RECORD))
    if len(data) > BBCP_CAP:
        raise BadPack('%d bytes, over the 1 MiB cap' % len(data))
    out = []
    prev = None
    for i in range(count):
        rec = struct.unpack_from('<Q12H', body, i * BBCP_RECORD)
        key = rec[0]
        if prev is not None and key <= prev:
            raise BadPack('record %d: keys are not strictly ascending' % i)
        prev = key
        out.append(rec)
    return out


def check_record(rec):
    """Validate one parsed record's fields. -> list of problem strings (empty: good)."""
    key, cl, ct, cr, cb, ll, lt, lr, lb, bg, fg, edge, flags = rec
    problems = []
    if flags & F_RESERVED:
        problems.append('reserved flag bits are set')
    for name, vals, has in (('crop', (cl, ct, cr, cb), flags & F_HAS_CROP),
                            ('logo', (ll, lt, lr, lb), flags & F_HAS_LOGO)):
        for v in vals:
            if not 0 <= v <= 1000:
                problems.append('%s coordinate %d is not in 0..1000' % (name, v))
        if has:
            if vals[0] >= vals[2] or vals[1] >= vals[3]:
                problems.append('%s rect is empty or inverted' % name)
        else:
            if any(vals):
                problems.append('%s rect is set but its flag is clear' % name)
    return problems


# ---------------------------------------------------------------- self-test

def _synth_cover(w=200, h=280):
    rgba = bytearray(w * h * 4)
    for y in range(h):
        for x in range(w):
            i = (y * w + x) * 4
            if x < 30 or x >= w - 30 or y < 30 or y >= h - 30:
                rgba[i:i + 4] = bytes((250, 250, 250, 255))
            else:
                rgba[i:i + 4] = bytes((30, 60, 200, 255))
    for y in range(90, 150):
        for x in range(70, 130):
            i = (y * w + x) * 4
            rgba[i:i + 4] = bytes((220, 30, 30, 255))
    return w, h, bytes(rgba)


def _synth_logo(w=200, h=80):
    rgba = bytearray(w * h * 4)
    for y in range(h):
        for x in range(w):
            i = (y * w + x) * 4
            if 60 <= x < 140 and 20 <= y < 60:
                rgba[i:i + 4] = bytes((20, 20, 20, 255))
            else:
                rgba[i:i + 4] = bytes((0, 0, 0, 0))
    return w, h, bytes(rgba)


def self_test():
    w, h, rgba = _synth_cover()
    crop = border_bounds(rgba, w, h)
    assert crop == (150, 107, 850, 892), crop
    lw, lh, lrgba = _synth_logo()
    logo = logo_bounds(lrgba, lw, lh)
    assert logo == (300, 250, 700, 750), logo
    assert _logo_dark(lrgba, lw, lh)
    crop, logo, bg, fg, edge, flags = analyze_cover(rgba, w, h, lrgba, lw, lh)
    assert bg != 0 and fg != 0 and edge != 0
    assert flags & F_HAS_CROP and flags & F_HAS_LOGO and flags & F_LOGO_DARK
    rec = make_record('ps1', 'Synthetic Test', rgba, w, h, lrgba, lw, lh)
    assert len(rec) == 32
    stream = rec + make_record('ps1', 'Zed', rgba, w, h)
    packed = pack_stream(stream)
    parsed = parse_bbcp(packed)
    assert len(parsed) == 2
    assert parsed[0][0] < parsed[1][0]
    assert all(check_record(r) == [] for r in parsed)
    print('self-test OK: crop=%s logo=%s bg=0x%04x fg=0x%04x edge=0x%04x' % (crop, logo, bg, fg, edge))
    return True


# ---------------------------------------------------------------- CLI

def _records_from_inputs(args):
    records = []
    system = args.system

    def add(path, name):
        w, h, rgba = load_image(path)
        logo_rgba = logo_w = logo_h = None
        if args.logo_dir:
            lp = os.path.join(args.logo_dir, os.path.splitext(os.path.basename(path))[0] + '.png')
            if os.path.isfile(lp):
                logo_w, logo_h, logo_rgba = load_image(lp)
        records.append(make_record(system, name, rgba, w, h, logo_rgba, logo_w, logo_h))

    if args.dir:
        for fn in sorted(os.listdir(args.dir)):
            if not fn.lower().endswith('.png'):
                continue
            add(os.path.join(args.dir, fn), os.path.splitext(fn)[0])
    else:
        it = iter(args.paths)
        for path in it:
            name = next(it, None)
            if name is None:
                raise SystemExit('analyze: every PNG needs a "system/name" after it')
            add(path, name)
    records.sort(key=lambda r: struct.unpack('<Q', r[:8])[0])
    return records


def _record_count(data):
    return (len(data) - BBCP_HEADER - BBCP_CRC) // BBCP_RECORD


def cmd_analyze(args):
    records = _records_from_inputs(args)
    if args.out:
        with open(args.out, 'wb') as f:
            f.write(b''.join(records))
        print('wrote %d records to %s' % (len(records), args.out))
    else:
        for r in records:
            _print_record(r)


def _print_record(rec):
    key, cl, ct, cr, cb, ll, lt, lr, lb, bg, fg, edge, flags = struct.unpack('<Q12H', rec)
    print('%016x crop=(%d,%d,%d,%d) logo=(%d,%d,%d,%d) bg=0x%04x fg=0x%04x edge=0x%04x flags=0x%04x'
          % (key, cl, ct, cr, cb, ll, lt, lr, lb, bg, fg, edge, flags))


def cmd_pack(args):
    with open(args.records, 'rb') as f:
        stream = f.read()
    data = pack_stream(stream)
    with open(args.out, 'wb') as f:
        f.write(data)
    print('wrote %d records to %s (%d bytes)' % (_record_count(data), args.out, len(data)))


def cmd_verify(args):
    with open(args.file, 'rb') as f:
        data = f.read()
    try:
        records = parse_bbcp(data)
    except BadPack as e:
        print('cover-presets: %s' % e)
        sys.exit(1)
    problems = []
    for i, rec in enumerate(records):
        for p in check_record(rec):
            problems.append('record %d: %s' % (i, p))
    if problems:
        for p in problems:
            print('cover-presets: ' + p)
        sys.exit(1)
    print('cover-presets: %s is a good pack (%d records)' % (args.file, len(records)))


def cmd_dump(args):
    with open(args.file, 'rb') as f:
        data = f.read()
    try:
        records = parse_bbcp(data)
    except BadPack as e:
        print('cover-presets: %s' % e)
        sys.exit(1)
    for rec in records:
        _print_record(struct.pack('<Q12H', *rec))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--self-test', action='store_true')
    sub = ap.add_subparsers(dest='cmd')

    p = sub.add_parser('analyze', help='analyze cover PNGs into a sorted record stream')
    p.add_argument('--system', default='ps1')
    p.add_argument('--logo-dir', help='directory of spine logos, keyed by cover stem')
    p.add_argument('--dir', help='directory of PNGs; keys are "<system>/<stem>"')
    p.add_argument('--out', help='write sorted 32-byte records here')
    p.add_argument('paths', nargs='*', help='cover.png "system/name" pairs')
    p.set_defaults(func=cmd_analyze)

    p = sub.add_parser('pack', help='wrap a record stream in a .bbcp file')
    p.add_argument('--out', required=True)
    p.add_argument('records', help='the raw sorted record stream from analyze')
    p.set_defaults(func=cmd_pack)

    p = sub.add_parser('verify', help='check a .bbcp file')
    p.add_argument('file')
    p.set_defaults(func=cmd_verify)

    p = sub.add_parser('dump', help='print a .bbcp file as text')
    p.add_argument('file')
    p.set_defaults(func=cmd_dump)

    args = ap.parse_args()
    if args.self_test:
        self_test()
        return
    if not getattr(args, 'func', None):
        ap.print_help()
        sys.exit(1)
    args.func(args)


if __name__ == '__main__':
    main()
