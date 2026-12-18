#!/usr/bin/env python3
"""Generate deterministic white-mask tintable hand-drawn UI textures for RomFS.

Outputs under assets/romfs/ui/:
  - sketch_box.png     (58x51): double-pass organic hand-inked button frame
  - marker_swipe.png   (224x24): chisel-tip highlighter swipe with end pooling

All textures use pure white RGB (255, 255, 255) with anti-aliased alpha so
citro2d C2D_ImageTint tints them cleanly to any active theme palette.
Zero external dependencies (stdlib math/struct/zlib only).
"""
from pathlib import Path
import math
import struct
import zlib

ROOT = Path(__file__).resolve().parents[2]
OUT_DIR = ROOT / "assets" / "romfs" / "ui"


def _hash(n: float) -> float:
    x = math.sin(n * 127.1 + 311.7) * 43758.5453123
    return x - math.floor(x)


def _clamp01(v: float) -> float:
    return 0.0 if v < 0.0 else 1.0 if v > 1.0 else v


def _smoothstep(edge0: float, edge1: float, x: float) -> float:
    t = _clamp01((x - edge0) / (edge1 - edge0))
    return t * t * (3.0 - 2.0 * t)


def _write_png_rgba(path: Path, w: int, h: int, alpha_grid: list[list[float]]) -> None:
    raw = bytearray()
    for y in range(h):
        raw.append(0)  # filter type 0 (None)
        row = alpha_grid[y]
        for x in range(w):
            a = int(round(_clamp01(row[x]) * 255.0))
            if a == 0:
                raw.extend((0, 0, 0, 0))
            else:
                raw.extend((255, 255, 255, a))

    def chunk(tag: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(tag + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)
    idat = zlib.compress(bytes(raw), level=9)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", idat) + chunk(b"IEND", b"")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png)


def _dist_seg(px: float, py: float, x1: float, y1: float, x2: float, y2: float) -> float:
    dx, dy = x2 - x1, y2 - y1
    l2 = dx * dx + dy * dy
    if l2 <= 1e-9:
        return math.hypot(px - x1, py - y1)
    t = _clamp01(((px - x1) * dx + (py - y1) * dy) / l2)
    return math.hypot(px - (x1 + t * dx), py - (y1 + t * dy))


def _jitter_polyline(x1: float, y1: float, x2: float, y2: float, seed: int, amp: float) -> list[tuple[float, float]]:
    dx, dy = x2 - x1, y2 - y1
    dist = math.hypot(dx, dy)
    steps = max(4, int(dist / 7.5))
    nx = -dy / (dist or 1.0)
    ny = dx / (dist or 1.0)
    pts = [(x1, y1)]
    for i in range(1, steps):
        t = i / steps
        j = (_hash(seed + i * 17.0) - 0.5) * 2.0 * amp
        pts.append((x1 + dx * t + nx * j, y1 + dy * t + ny * j))
    pts.append((x2, y2))
    return pts


def _arc_points(cx: float, cy: float, r: float, a0: float, a1: float, segs: int = 5) -> list[tuple[float, float]]:
    return [
        (cx + math.cos(a0 + (a1 - a0) * (i / segs)) * r,
         cy + math.sin(a0 + (a1 - a0) * (i / segs)) * r)
        for i in range(segs + 1)
    ]


def _stroke_polyline(grid: list[list[float]], w: int, h: int,
                     pts: list[tuple[float, float]], half_w: float,
                     peak_alpha: float, corner_boost_pts: list[tuple[float, float]] | None = None) -> None:
    ss = 4
    inv_ss = 1.0 / ss
    inv_cnt = 1.0 / (ss * ss)
    for y in range(h):
        for x in range(w):
            # Quick coarse reject
            min_d = 1e9
            for i in range(len(pts) - 1):
                d = _dist_seg(x + 0.5, y + 0.5, pts[i][0], pts[i][1], pts[i + 1][0], pts[i + 1][1])
                if d < min_d:
                    min_d = d
            if min_d > half_w + 2.0:
                continue
            hw = half_w
            if corner_boost_pts:
                cmin = min(math.hypot(x + 0.5 - cx, y + 0.5 - cy) for cx, cy in corner_boost_pts)
                if cmin < 6.0:
                    hw += 0.28 * (1.0 - cmin / 6.0)
            cov = 0.0
            for sy in range(ss):
                py = y + (sy + 0.5) * inv_ss
                for sx in range(ss):
                    px = x + (sx + 0.5) * inv_ss
                    md = 1e9
                    for i in range(len(pts) - 1):
                        d = _dist_seg(px, py, pts[i][0], pts[i][1], pts[i + 1][0], pts[i + 1][1])
                        if d < md:
                            md = d
                    if md <= hw:
                        cov += 1.0
                    elif md < hw + 0.45:
                        cov += 1.0 - (md - hw) / 0.45
            a = peak_alpha * (cov * inv_cnt)
            # Porter-Duff "over" compositing of ink passes
            grid[y][x] = grid[y][x] + a * (1.0 - grid[y][x])


def make_sketch_box() -> Path:
    w, h = 58, 51
    grid = [[0.0] * w for _ in range(h)]
    x0, y0, bw, bh, r = 1.8, 1.8, w - 3.6, h - 3.6, 3.6
    corners = [(x0 + r, y0 + r), (x0 + bw - r, y0 + r),
               (x0 + bw - r, y0 + bh - r), (x0 + r, y0 + bh - r)]

    def build_pass(seed: int, amp: float) -> list[tuple[float, float]]:
        j = lambda k: (_hash(seed + k * 23.0) - 0.5) * 1.15
        pts: list[tuple[float, float]] = []
        pts.extend(_jitter_polyline(x0 + r + j(1), y0 + j(2), x0 + bw - r + j(3), y0 + j(4), seed + 10, amp))
        pts.extend(_arc_points(x0 + bw - r, y0 + r, r, -math.pi * 0.5, 0.0)[1:])
        pts.extend(_jitter_polyline(x0 + bw + j(5), y0 + r + j(6), x0 + bw + j(7), y0 + bh - r + j(8), seed + 20, amp)[1:])
        pts.extend(_arc_points(x0 + bw - r, y0 + bh - r, r, 0.0, math.pi * 0.5)[1:])
        pts.extend(_jitter_polyline(x0 + bw - r + j(9), y0 + bh + j(10), x0 + r + j(11), y0 + bh + j(12), seed + 30, amp)[1:])
        pts.extend(_arc_points(x0 + r, y0 + bh - r, r, math.pi * 0.5, math.pi)[1:])
        pts.extend(_jitter_polyline(x0 + j(13), y0 + bh - r + j(14), x0 + j(15), y0 + r + j(16), seed + 40, amp)[1:])
        pts.extend(_arc_points(x0 + r, y0 + r, r, math.pi, math.pi * 1.5)[1:])
        return pts

    _stroke_polyline(grid, w, h, build_pass(17, 0.72), half_w=0.82, peak_alpha=0.95, corner_boost_pts=corners)
    _stroke_polyline(grid, w, h, build_pass(118, 0.90), half_w=0.48, peak_alpha=0.46, corner_boost_pts=None)
    out = OUT_DIR / "sketch_box.png"
    _write_png_rgba(out, w, h, grid)
    return out


def make_marker_swipe() -> Path:
    w, h = 224, 24
    grid = [[0.0] * w for _ in range(h)]
    ss = 4
    inv_ss = 1.0 / ss
    inv_cnt = 1.0 / (ss * ss)
    slant = 5.2

    def top_edge(x: float) -> float:
        t = x / w
        return 1.6 + 0.55 * math.sin(t * 17.0 + 0.4) + 0.35 * math.sin(t * 39.0 + 1.7)

    def bot_edge(x: float) -> float:
        t = x / w
        return (h - 1.6) + 0.55 * math.sin(t * 15.0 + 2.1) + 0.35 * math.sin(t * 33.0 + 0.9)

    for y in range(h):
        for x in range(w):
            cov = 0.0
            for sy in range(ss):
                py = y + (sy + 0.5) * inv_ss
                # Normalized vertical position 0 (top) .. 1 (bottom)
                v = _clamp01((py - 1.5) / (h - 3.0))
                lx = 1.2 + (1.0 - v) * slant
                rx = (w - 1.2) - v * slant
                for sx in range(ss):
                    px = x + (sx + 0.5) * inv_ss
                    te = top_edge(px)
                    be = bot_edge(px)
                    in_x = _smoothstep(lx - 0.65, lx + 0.65, px) * (1.0 - _smoothstep(rx - 0.65, rx + 0.65, px))
                    in_y = _smoothstep(te - 0.65, te + 0.65, py) * (1.0 - _smoothstep(be - 0.65, be + 0.65, py))
                    cov += in_x * in_y
            cov *= inv_cnt
            if cov <= 0.001:
                continue
            u = _clamp01(x / (w - 1.0))
            # Authentic chisel-tip pigment pooling at press-down and lift-off ends
            pool_l = 1.0 - _smoothstep(0.0, 0.08, u)
            pool_r = _smoothstep(0.92, 1.0, u)
            pool = max(pool_l, pool_r)
            # Subtle felt-tip streak variation along stroke
            streak = 0.03 * math.sin(y * 1.9 + u * 8.0)
            alpha = cov * _clamp01(0.66 + 0.28 * pool + streak)
            grid[y][x] = alpha

    out = OUT_DIR / "marker_swipe.png"
    _write_png_rgba(out, w, h, grid)
    return out


def main() -> None:
    paths = [make_sketch_box(), make_marker_swipe()]
    total = 0
    for p in paths:
        sz = p.stat().st_size
        total += sz
        print(f"wrote {p.relative_to(ROOT)} ({sz} bytes)")
    print(f"total RomFS UI art: {total} bytes")


if __name__ == "__main__":
    main()
