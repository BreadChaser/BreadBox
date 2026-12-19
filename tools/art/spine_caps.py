#!/usr/bin/env python3
"""Write app/ui/spine_caps_font.h and assets/romfs/font/spine_caps.cov: the capitals a PlayStation spine prints its
title in, as 4-bit coverage bitmaps.

North American PlayStation spines set the title in condensed gothic capitals (Franklin Gothic style). The glyphs
are rasterized from Libre Franklin (SIL OFL 1.1, tools/art/LibreFranklin-OFL.txt), condensed, at exactly the sizes
the spine uses, so the shelf draws them one texel per pixel. Each glyph is hinted to the texel grid: FreeType's light
hinting puts the cap line, the base line and horizontal bars on whole rows (the size is chosen so the hinted capitals
are exactly the asked height), and the glyph is shifted sideways by the sub-texel amount that leaves the least grey
(its stems land on whole columns); only curves and diagonals keep grey edges. Coverage is kept as 4 bits (16 levels)
in the RomFS binary file and unpacked once when the shelf builds its texture; the header holds the metrics and cell
layout. Raster glyphs only; no font file ships.

usage: spine_caps.py LibreFranklin[wght].ttf OUT.h OUT.cov [--weight 500] [--condense .7] [--caps 10,9,8,7] [--preview P.png]
The font: https://github.com/google/fonts/raw/main/ofl/librefranklin/LibreFranklin%5Bwght%5D.ttf
(sha256 2329f394b10ed1c71107df20fddc11e2bb1b68c1ecbb385f975b36fd64a971f8). Needs freetype-py and Pillow.
"""
import argparse
import hashlib
import freetype
from PIL import Image

SHA256 = "2329f394b10ed1c71107df20fddc11e2bb1b68c1ecbb385f975b36fd64a971f8"
ABOVE, BELOW = 2, 3           # rows above the capitals (accent) and below the base line (comma, Q, brackets)
CHARS = "!\"#%&'()+,-./0123456789:;?ABCDEFGHIJKLMNOPQRSTUVWXYZÉ"
TEX_W = 256
S = 8                         # sideways shifts tried per texel
# a trace of ink beside a stem goes, a nearly full texel fills: stems solid, no faint double columns
STEM_MIN = .9                 # texels
CLEAN = [0, 0, 0] + list(range(3, 13)) + [15, 15, 15]


def stem(path, cap, weight, condense):
    """The vertical stem of I, in texels, at this size, weight and condensing (unhinted)."""
    f = freetype.Face(path)
    f.set_var_design_coords((weight,))
    f.set_char_size(100 * 64, 0, 72, 72)
    f.load_char("H", freetype.FT_LOAD_NO_HINTING)
    scale = cap / (f.glyph.metrics.height / 64)
    f.load_char("I", freetype.FT_LOAD_NO_HINTING)
    return f.glyph.metrics.width / 64 * scale * condense


def weight_for(path, cap, weight, condense):
    """The asked weight, or the lightest heavier one whose stems are at least STEM_MIN texels: thinner stems raster
    grey or vanish at this size (type designers make small sizes heavier for the same reason)."""
    while weight < 900 and stem(path, cap, weight, condense) < STEM_MIN:
        weight += 10
    return weight


def font_for(path, cap, weight):
    """The face at the size whose hinted capitals are `cap` px tall (light hinting: the cap line and base line land on
    texel edges, horizontal bars snap to whole rows)."""
    f = freetype.Face(path)
    f.set_var_design_coords((weight,))
    f.set_char_size(100 * 64, 0, 72, 72)
    f.load_char("H", freetype.FT_LOAD_NO_HINTING)
    ratio = f.glyph.metrics.height / 64 / 100                      # cap height per pixel of em
    ppem = cap / ratio
    for _ in range(20):                                             # nudge until the hinted H is exactly cap rows
        f.set_char_size(round(ppem * 64), 0, 72, 72)
        f.load_char("H", freetype.FT_LOAD_RENDER | freetype.FT_LOAD_TARGET_LIGHT)
        got = f.glyph.bitmap.rows
        if got == cap:
            break
        ppem *= cap / got if got else 1.05
    return f


def coverage(f, ch, cap, condense, shift):
    """Coverage 0..15 per texel, ABOVE + cap + BELOW rows, the glyph `shift` / S texels right of the grid."""
    m = freetype.Matrix(int(condense * 0x10000), 0, 0, 0x10000)
    f.set_transform(m, freetype.Vector(shift * 64 // S, 0))
    f.load_char(ch, freetype.FT_LOAD_RENDER | freetype.FT_LOAD_TARGET_LIGHT)
    g = f.glyph
    b = g.bitmap
    h, left = ABOVE + cap + BELOW, 4                              # columns of room left of the origin (J, comma)
    w = left + max(0, g.bitmap_left) + b.width + 1
    out = [[0] * w for _ in range(h)]
    for r in range(b.rows):
        y = ABOVE + cap - g.bitmap_top + r
        if not 0 <= y < h:
            continue
        for c in range(b.width):
            x = left + g.bitmap_left + c
            if 0 <= x < w:
                out[y][x] = max(out[y][x], CLEAN[(b.buffer[r * b.pitch + c] * 15 + 127) // 255])
    return out, g.linearHoriAdvance / 65536 * condense, left


def grey(cov):
    return sum(v * (15 - v) for row in cov[0] for v in row)


def glyph(f, ch, cap, condense):
    """The hinted glyph: the shift with the least grey, cropped to its inked columns."""
    best = min((coverage(f, ch, cap, condense, s)[0] for s in range(S)), key=lambda c: grey((c,)))
    cols = [x for x in range(len(best[0])) if any(row[x] for row in best)]
    return [row[cols[0]:cols[-1] + 1] for row in best]


# Texels between two letters' ink: one, for every pair. The real spines' letter gaps are 0.09-0.13 of the capital
# height (1 texel at these sizes); the font's own bearings, condensed and rounded per pair, also come to 1 for nearly
# every pair here.
LETTER_GAP = 1


def word_gap(cap):
    """Texels between two words' ink: half the capital height (the real spines: 0.44-0.49), at least 4, so the words
    stay apart after the shelf's slight stretch of the spine on screen."""
    return max(4, int(cap * .5 + .5))


def set_line(text, space, entries):
    """Where each letter's ink starts: the same rule as app/ui/spine_caps_layout.h."""
    pen, prev, gap_word, cells = 0, None, False, []
    for ch in text:
        if ch == " ":
            gap_word = prev is not None
            continue
        e = entries[CHARS.index(ch)]
        if prev is not None:
            pen += space if gap_word else LETTER_GAP
        cells.append((pen, e))
        pen += e[2]
        prev, gap_word = e, False
    return cells, pen


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ttf")
    ap.add_argument("out")
    ap.add_argument("bin_out", help="write packed 4-bit coverage bytes to this RomFS file")
    ap.add_argument("--weight", type=float, default=500)
    ap.add_argument("--condense", type=float, default=.7)
    ap.add_argument("--caps", default="10,9,8,7", help="capital heights in px, largest first")
    ap.add_argument("--packed-front", action="store_true",
                    help="write width-only metrics for the sequential box-front bitmap")
    ap.add_argument("--preview", help="write a specimen (every glyph and two titles per size, 4x) to this PNG")
    ap.add_argument("--report", help="write the gap after every letter of three titles, per size, to this file")
    a = ap.parse_args()
    with open(a.ttf, "rb") as fh:
        if hashlib.sha256(fh.read()).hexdigest() != SHA256:
            raise SystemExit("not the Libre Franklin file this table was made from (sha256)")
    caps = [int(c) for c in a.caps.split(",")]
    sizes, x, y, prev_h = [], 0, 0, 0
    weights = []
    for cap in caps:
        weights.append(weight_for(a.ttf, cap, a.weight, a.condense))
        f = font_for(a.ttf, cap, weights[-1])
        h = ABOVE + cap + BELOW
        if x:
            x, y = 0, y + prev_h + 1
        entries = []
        for ch in CHARS:
            g = glyph(f, ch, cap, a.condense)
            gw = len(g[0])
            if x + gw > TEX_W:
                x, y = 0, y + h + 1
            entries.append((x, y, gw, g))
            x += gw + 1
        sizes.append((cap, h, word_gap(cap), entries))
        prev_h = h
    rows = y + prev_h
    tex_h = 16
    while tex_h < rows:
        tex_h *= 2
    # every glyph in table order: its rows top first, each row left to right, 4 bits a texel, low nibble first
    data, nib = bytearray(), []
    for cap, h, space, entries in sizes:
        for gx, gy, gw, g in entries:
            for row in g:
                nib.extend(row)
    if len(nib) % 2:
        nib.append(0)
    for i in range(0, len(nib), 2):
        data.append(nib[i] | nib[i + 1] << 4)
    if a.preview:   # each size: every glyph, then two titles, set as the shelf sets them; 4x
        lines = [CHARS, "CTR - CRASH TEAM RACING", "HARVEST MOON - BACK TO NATURE"]
        rows_out = []
        for cap, h, space, entries in sizes:
            for text in lines:
                cells, pen = set_line(text, space, entries)
                line = Image.new("L", (pen + 2, h), 0)
                for px, e in cells:
                    for yy, row in enumerate(e[3]):
                        for xx, v in enumerate(row):
                            line.putpixel((px + xx, yy), v * 17)
                rows_out.append(line)
        sheet = Image.new("L", (max(r.width for r in rows_out), sum(r.height + 2 for r in rows_out)), 0)
        y0 = 0
        for r in rows_out:
            sheet.paste(r, (0, y0))
            y0 += r.height + 2
        sheet.resize((sheet.width * 4, sheet.height * 4), Image.NEAREST).save(a.preview)
    out = []
    out.append("/* Generated by tools/art/spine_caps.py (weight %g, condensed %g, capitals %s px; weights used %s): do not edit.\n"
               % (a.weight, a.condense, a.caps, ",".join("%g" % w for w in weights)))
    out.append(" * Glyphs rasterized from Libre Franklin, Copyright 2020 The Libre Franklin Project Authors\n")
    out.append(" * (https://github.com/googlefonts/Libre-Franklin), SIL Open Font License 1.1: tools/art/LibreFranklin-OFL.txt.\n")
    asset = "box_caps.cov" if a.packed_front else "spine_caps.cov"
    out.append(" * Packed 4-bit coverage bytes (%d bytes) live in assets/romfs/font/%s. */\n" % (len(data), asset))
    out.append("#define SPINE_CAPS_SIZES %d\n#define SPINE_CAPS_TEX_W %d\n#define SPINE_CAPS_TEX_H %d\n" % (len(sizes), TEX_W, tex_h))
    out.append("#define SPINE_CAPS_ABOVE %d\n#define SPINE_CAPS_CHARS %d\n#define SPINE_CAPS_LETTER_GAP %d\n" % (ABOVE, len(CHARS), LETTER_GAP))
    out.append("#define SPINE_CAPS_COVER_LEN %d\n" % len(data))
    if a.packed_front:
        out.append("typedef struct { unsigned char w; } spine_caps_cell;   /* ink width in the sequential bitmap */\n")
    else:
        out.append("typedef struct { unsigned char x, y, w; } spine_caps_cell;   /* where a glyph sits in the texture, its ink width */\n")
    out.append("/* capital height, rows, texels between words */\n")
    out.append("typedef struct { unsigned char cap, h, space; spine_caps_cell cell[SPINE_CAPS_CHARS]; } spine_caps_size;\n")
    out.append("static const char spine_caps_chars[] BB_MENU_TEXT_CONST = \"%s\";   /* the last is \\u00c9 */\n"
               % CHARS[:-1].replace("\\", "\\\\").replace("\"", "\\\""))
    out.append("static const spine_caps_size spine_caps_size_table[SPINE_CAPS_SIZES] BB_MENU_TEXT_CONST = {\n")
    for cap, h, space, entries in sizes:
        cells = (", ".join("{ %d }" % e[2] for e in entries) if a.packed_front
                 else ", ".join("{ %d, %d, %d }" % e[:3] for e in entries))
        out.append("\t{ %d, %d, %d, { %s } },\n" % (cap, h, space, cells))
    out.append("};\n")
    with open(a.out, "w") as fh:
        header = "".join(out)
        fh.write(header.replace("BB_MENU_TEXT_CONST", "BB_MENU_CONST") if a.packed_front else header)
    with open(a.bin_out, "wb") as fh:
        fh.write(data)
    if a.report:   # the gap after every letter of the three titles, per size
        with open(a.report, "w") as fh:
            for cap, h, space, entries in sizes:
                for text in ("ATLAS", "CTR - CRASH TEAM RACING", "HARVEST MOON - BACK TO NATURE"):
                    cells, _ = set_line(text, space, entries)
                    gaps = []
                    letters = [ch for ch in text if ch != " "]
                    for i in range(1, len(cells)):
                        gaps.append("%s%s %d" % (letters[i - 1], letters[i], cells[i][0] - cells[i - 1][0] - cells[i - 1][1][2]))
                    fh.write("%d px  %s: %s\n" % (cap, text, ", ".join(gaps)))


if __name__ == "__main__":
    main()
