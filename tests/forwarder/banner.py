"""Independently read the case meshes, animation, atlas and CWAV in packed CIAs."""
import importlib.util
import math
from pathlib import Path
import struct
import subprocess

from check import image_template, parse_cia, verify

SCRIPT = Path(__file__).resolve().parents[2] / "tools/build/forwarder-cgfx.py"
SPEC = importlib.util.spec_from_file_location("forwarder_cgfx", SCRIPT)
CGFX = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(CGFX)


def get(data, fmt, at):
    return struct.unpack_from("<" + fmt, data, at)


def word(data, at):
    return get(data, "I", at)[0]


def pointer(data, at, lo, hi, span=1):
    target = at + get(data, "i", at)[0]
    assert lo <= target <= hi - span
    return target


def read_dict(gfx, at, end):
    assert gfx[at:at + 4] == b"DICT"
    assert get(gfx, "II", at + 4) == (44, 1)
    assert get(gfx, "IHH", at + 12) == (0xFFFFFFFF, 1, 0)
    assert get(gfx, "HH", at + 32) == (0, 1)
    return pointer(gfx, at + 36, 0x94, end), pointer(gfx, at + 40, 0x94, end, 8)


def check_animation(gfx, end, seed):
    assert word(gfx, 0x64) == 1
    name, anim = read_dict(gfx, pointer(gfx, 0x68, 0x94, end, 44), end)
    assert gfx[name:name + 7] == b"COMMON\0"
    assert get(gfx, "4sI", anim) == (b"CANM", 0x05000000)
    assert pointer(gfx, anim + 8, 0x94, end) == name
    group = pointer(gfx, anim + 12, 0x94, end, 18)
    assert not seed or gfx[group:group + 18] == b"SkeletalAnimation\0"
    # One 9 second loop at HOME's 30 frames per second.
    frames, count = CGFX.FRAMES, CGFX.KEYS
    assert (frames, count) == (270, 19)
    assert get(gfx, "IfI", anim + 16) == (1, frames, 1)
    assert get(gfx, "II", anim + 32) == (0, 0)
    bone, track = read_dict(gfx, pointer(gfx, anim + 28, 0x94, end, 44), end)
    assert not seed or gfx[bone:bone + 7] == b"banner\0"
    assert not seed or pointer(gfx, 0xF2C, 0x94, end) == bone
    assert not seed or word(gfx, 0x1000) == 5
    assert not seed or bool(word(gfx, 0x0F30) & 4)
    assert pointer(gfx, track + 4, 0x94, end) == bone
    assert word(gfx, track + 16) == 5
    lanes = (7, 8)  # sideways drift, bob; rotation channels 3, 4, 5 stay constant 0
    assert word(gfx, track) == 1 << 22 | sum(
        1 << (6 + i) for i in range(10) if i != 6 and i not in lanes)
    assert get(gfx, "3f", track + 20) == (1, 1, 1)
    assert all(word(gfx, track + 20 + i * 4) == 0 for i in (3, 4, 5, 6, 9))
    curves = {}
    for lane in lanes:
        curve = pointer(gfx, track + 20 + lane * 4, 0x14F8, end, 44 + count * 16)
        assert get(gfx, "ffBBHIIi", curve) == (0, frames, 1, 1, 0, 4, 1, 4)
        assert get(gfx, "ffII", curve + 24) == (0, frames, 8, count)
        keys = [get(gfx, "4f", curve + 44 + 16 * i) for i in range(count)]
        assert [key[0] for key in keys] == list(range(0, frames + 1, frames // (count - 1)))
        assert all(k[2] == k[3] for k in keys)
        # The loop closes in position and in velocity, so the seam has no corner.
        assert abs(keys[0][1] - keys[-1][1]) < 1e-6 and abs(keys[0][2] - keys[-1][2]) < 1e-7
        # Every key is the generator's exact function and slope, with no larger step.
        function, base, unit = CGFX.CHANNELS[lane]
        for i, (_, value, slope, _) in enumerate(keys):
            want, rate = function(math.tau * i / (count - 1))
            assert abs(value - (base + want) * unit) < 1e-5
            assert abs(slope - rate * unit * math.tau / frames) < 1e-6
        curves[lane] = [key[1] for key in keys]
    assert .3 < max(abs(v) for v in curves[8]) < .4                                     # bob, model units
    assert 0 < max(abs(v) for v in curves[7]) < .2                                      # sideways drift


def check_face(vertices, face, rect):
    x, y, r, b = rect
    actual = [(u * 256, (1 - v) * 256) for *_, u, v in vertices[4*face:4*face+4]]
    assert actual == [(x + .5, b - .5), (r - .5, b - .5), (x + .5, y + .5), (r - .5, y + .5)]


def check_mesh(gfx, system, seed=True):
    assert not seed or get(gfx, "4sHHIII", 0) == (b"CGFX", 0xFEFF, 20, 0x05000000, len(gfx), 2)
    assert not seed or gfx[20:24] == b"DATA"
    image = 20 + word(gfx, 24)
    assert 0x14F8 < image < 0x2000
    assert get(gfx, "4sI", image) == (b"IMAG", len(gfx) - image)
    if seed:
        _, model = read_dict(gfx, pointer(gfx, 0x20, 0x94, image, 44), image)
        assert gfx[model + 4:model + 8] == b"CMDL"
        _, txob = read_dict(gfx, pointer(gfx, 0x28, 0x94, image, 44), image)
        assert gfx[txob + 4:txob + 8] == b"TXOB"
        assert get(gfx, "II", txob + 0x18) == (256, 256)
        assert word(gfx, txob + 0x34) == 4
        assert get(gfx, "III", txob + 0x3C) == (256, 256, 131072)
        assert pointer(gfx, txob + 0x48, image, len(gfx), 131072) == 0x2000
    face_indices = pointer(gfx, 0xE14, image, 0x2000, 36)
    assert word(gfx, 0xE10) == 36
    assert word(gfx, 0xDDC) == 1 and word(gfx, 0xDE8) == 0
    vertex_data = pointer(gfx, 0xE4C, image, 0x2000, 480)
    assert word(gfx, 0xE48) == 480
    assert face_indices % 8 == 0 and vertex_data % 8 == 0
    assert face_indices + 36 <= vertex_data
    vertices = list(struct.iter_unpack("<5f", gfx[vertex_data:vertex_data + 480]))
    assert len({v[:3] for v in vertices}) == 8
    assert all(0 < u < 1 and 0 < v < 1 for _, _, _, u, v in vertices)
    for face in range(6):
        assert set(gfx[face_indices + face * 6:face_indices + face * 6 + 6]) == set(range(face * 4, face * 4 + 4))
    w, h, d = CGFX.CASES[system][:3]
    denom = 142.0 if system in ("gba", "gb") else max(w, h)
    hx, hy, hz = (16.5 * mm / denom / 2 for mm in (w, h, d))
    angle = math.radians(CGFX.HERO_YAW_DEG)
    c, s = math.cos(angle), math.sin(angle)
    assert CGFX.HERO_YAW_DEG == 30.0
    front_pts = [(-hx, -hy, hz), (hx, -hy, hz), (-hx, hy, hz), (hx, hy, hz)]
    back_pts = [(a, b, -z) for a, b, z in front_pts]
    a, b, cc, dd = [(vx * c + vz * s, vy, -vx * s + vz * c) for vx, vy, vz in front_pts]
    e, f, g, j = [(vx * c + vz * s, vy, -vx * s + vz * c) for vx, vy, vz in back_pts]
    expected_faces = [(a, b, cc, dd), (f, e, j, g), (e, a, g, cc), (b, f, dd, j), (cc, dd, g, j), (e, f, a, b)]
    for face, expected_pts in enumerate(expected_faces):
        for actual_v, want_p in zip(vertices[4 * face:4 * face + 4], expected_pts):
            for coord, want in zip(actual_v[:3], want_p):
                assert abs(coord - want) < 1e-5
    # Verify front faces front-right and left spine faces front-left (toward +Z camera).
    def face_normal(p0, p1, p2):
        ux, uy, uz = (p1[i] - p0[i] for i in range(3))
        vx, vy, vz = (p2[i] - p0[i] for i in range(3))
        return (uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx)
    fn = face_normal(*[v[:3] for v in vertices[0:3]])
    sn = face_normal(*[v[:3] for v in vertices[8:11]])
    assert fn[0] > 0 and fn[2] > 0 and sn[0] < 0 and sn[2] > 0
    if system in ("gba", "gb"):
        ps1_h = 16.5 * CGFX.CASES["ps1"][1] / CGFX.CASES["ps1"][0]
        assert abs(2 * hy - ps1_h) < 0.00001
        assert 2 * hx < 16.5 and 2 * hy < 16.5
    dimensions = [max(v[i] for v in vertices) - min(v[i] for v in vertices) for i in range(3)]
    expected_box = (2 * (hx * c + hz * s), 2 * hy, 2 * (hx * s + hz * c))
    for got, want, span in zip(get(gfx, "3f", 0xDC8), expected_box, dimensions):
        assert abs(got - want) < 1e-5 and abs(got - span) < 1e-5
    x, y, w, h = CGFX.CASES[system][3]
    front = (0, 12, 224, 212) if system == "ps1" else (x, y, x + w, y + h)
    assert front[0] <= x < x + w <= front[2] and front[1] <= y < y + h <= front[3]
    if system == "ps1":
        assert (x, y, w, h) == (16, 14, 204, 196)
        assert len({texel(gfx, u, 100) for u in range(16)}) >= 4
    check_face(vertices, 0, front)
    check_face(vertices, 2, (224, 0, 256, 128))
    # Back, opening edge, top and bottom partition the rest of the column.
    edges = (224, 240, 248, 252, 256)
    for face, left, right in zip((1, 3, 4, 5), edges, edges[1:]):
        check_face(vertices, face, (left, 128, right, 256))
    assert vertices[8][2] < vertices[9][2] and vertices[8][1] < vertices[10][1]
    check_animation(gfx, image, seed)


def split_banner(banner, silent=False):
    assert get(banner, "4sII", 0) == (b"CBMD", 0, 0x88)
    assert not any(banner[12:0x84])
    sound = word(banner, 0x84)
    assert sound == (0 if silent else 156832)
    assert word(banner, 0x88) == (0x22000 << 8 | 0x11)
    end = 0x8C + 0x22000 // 8 * 9
    packed = banner[0x8C:end]
    assert not any(packed[::9])
    raw = b"".join(packed[i + 1:i + 9] for i in range(0, len(packed), 9))
    assert len(raw) == 0x22000 and len(raw) < 0x80000
    assert raw == CGFX.decode_lz11(banner[0x88:end])
    assert not any(banner[end:156832])
    if silent:
        assert not any(banner[156832:])
    return raw, banner[sound:] if sound else b""


def check_cwav(sound, custom):
    assert get(sound, "4sHHI", 0) == (b"CWAV", 0xFEFF, 0x40, 0x02010000)
    size = word(sound, 12)
    assert 0 < size <= len(sound) and not any(sound[size:])
    assert get(sound, "H", 16)[0] == 2
    tag, info, info_size, data_tag, data, data_size = get(sound, "6I", 20)
    assert (tag, info, info_size, data_tag, data) == (0x7000, 0x40, 0x60, 0x7001, 0xA0)
    assert data + data_size == size
    assert get(sound, "4sI", info) == (b"INFO", info_size)
    assert get(sound, "4sI", data) == (b"DATA", data_size)
    rate, start, frames = get(sound, "3I", info + 12)
    assert sound[info + 8] == 1 and not sound[info + 9]
    assert start == 0 and 0 < frames <= 3 * rate
    assert word(sound, info + 28) == 2
    stride = (2 * frames + 31) & ~31
    assert data_size == 32 + 2 * stride
    channels = []
    for ch in range(2):
        tag, offset = get(sound, "II", info + 32 + 8 * ch)
        assert tag == 0x7100 and offset == 20 + 20 * ch
        sample_tag, sample_offset, codec, null = get(sound, "4I", info + 28 + offset)
        assert (sample_tag, sample_offset, codec, null) == (0x1F00, 24 + stride * ch, 0, 0xFFFFFFFF)
        pos = data + 8 + sample_offset
        assert pos % 32 == 0
        channels.append(sound[pos:pos + 2 * frames])
        assert len(channels[-1]) == 2 * frames
        assert not any(sound[pos + 2 * frames:pos + stride])
    assert channels[0] == channels[1]
    if custom == "pcm":
        assert (rate, frames) == (22050, 66150)
        assert channels[0] == b"\0\x80" + bytes(2 * (frames - 2)) + b"\xff\x7f"
    elif custom == "odd":
        assert (rate, frames) == (16000, 1)
        assert channels[0] == b"\0\x80"


def texel(gfx, x, y):
    index = (y // 8 * 32 + x // 8) * 64
    for bit in range(3):
        index += (x >> bit & 1) << (2 * bit)
        index += (y >> bit & 1) << (2 * bit + 1)
    return get(gfx, "H", 0x2000 + 2 * index)[0]


def banner_entry(cia):
    ncch = parse_cia(cia)[3]
    exefs = word(ncch, 0x1A0) * 512
    assert ncch[exefs + 16:exefs + 24] == b"banner\0\0"
    at, size = get(ncch, "II", exefs + 24)
    return ncch[exefs + 512 + at:exefs + 512 + at + size]


def check_shelf(work, system, original, raw):
    # The Add callback reads a 173x255 portrait whose colour encodes its coordinates.
    source = work / "shelf.bnr"
    source.write_bytes(original)
    for failures in (0, 1, 2):
        data = subprocess.check_output([work / "spine", system, source, str(failures)])
        gfx, _ = split_banner(data)
        assert len(data) == len(original)
        if failures != 1:
            assert gfx[:0x2000] == raw[:0x2000]
            x, y, w, h = CGFX.CASES[system][3]
            if system == "ps1" and not failures:
                assert texel(gfx, x, y + h // 2) == CGFX.CASES[system][4]
                assert texel(gfx, x + w // 2, y + h // 2) != CGFX.CASES[system][4]
            continue

        # Independent 28799 rectangles and both old centre samples.
        x, y, w, h = {"ps1": (9, 8, 117, 112), "nes": (19, 1, 90, 126),
                      "snes": (1, 19, 126, 90)}.get(system, (1, 1, 126, 126))
        at = pointer(gfx, 0xE4C, 0x14F8, 0x2000, 480)
        vertices = list(struct.iter_unpack("<5f", gfx[at:at + 480]))
        check_face(vertices, 0, (0, 7, 128, 121) if system == "ps1" else (x, y, x+w, y+h))
        assert gfx[at+80:0x2000] == raw[at+80:0x2000]
        if system == "ps1":
            for u in range(9):
                assert texel(gfx, u, 60) == CGFX.stock(u, 60, 0x223f, True)
            width = (87 * h + 127) // 128
            for j in range(h):
                sy = (2 * j + 1) * 128 // (2 * h)
                for i in range(width):
                    sx = (2 * i + 1) * 87 // (2 * width)
                    rgb = ((2 * sx + 1) * 173 // 174 << 8) | ((2 * sy + 1) * 255 // 256)
                    want = (rgb & 0xf000) | (rgb & 0x780) << 1 | (rgb & 30) << 3 | 15
                    assert texel(gfx, x + (w - width) // 2 + i, y + j) == want
        else:
            src_w, src_h = 87, 128
            if src_w * h > src_h * w:
                src_w = (src_h * w + h - 1) // h
            else:
                src_h = (src_w * h + w - 1) // w
            ox, oy = (87 - src_w) // 2, (128 - src_h) // 2
            for j in range(h):
                sy = oy + (2 * j + 1) * src_h // (2 * h)
                for i in range(w):
                    sx = ox + (2 * i + 1) * src_w // (2 * w)
                    rgb = ((2 * sx + 1) * 173 // 174 << 8) | ((2 * sy + 1) * 255 // 256)
                    want = (rgb & 0xf000) | (rgb & 0x780) << 1 | (rgb & 30) << 3 | 15
                    assert texel(gfx, x + i, y + j) == want


def test_banners(work, directory=None):
    # The ordinary host suite exercises patching and the CIA chain without SDK
    # assets. The build lane also parses the real seed and all five real CIAs.
    if directory:
        seed, sound = CGFX.load_seed(directory / "banner.bnr")
    else:
        seed = bytes(CGFX.SEED_SIZE)
        sound = b"CWAV"
    capacity = int(subprocess.check_output([work / "pack", "--capacity"]))
    for system, (_, _, _, (x, y, w, h), tint) in CGFX.CASES.items():
        original = CGFX.generate(seed, sound, system)
        raw, default = split_banner(original)
        assert 0 <= x < x + w <= 224 and 0 <= y < y + h <= 224
        check_mesh(raw, system, bool(directory))
        if directory:
            source = directory / f"{system}.cia"
            assert original == (directory / f"{system}.bnr").read_bytes() == banner_entry(source.read_bytes())
            check_cwav(default, custom=False)
        else:
            source = work / f"{system}.cia"
            source.write_bytes(image_template(original))
        assert source.stat().st_size <= capacity, f"{system} exceeds shortcut package cap"
        check_shelf(work, system, original, raw)
        for mode in ("pcm", "odd", "silent", "crop", "full"):
            output = work / f"{system}-{mode}.cia"
            subprocess.run([work / "pack", source, output, system, mode], check=True)
            packed = output.read_bytes()
            assert len(packed) == source.stat().st_size <= capacity
            entries = verify(packed, source.read_bytes(), expected_version=2)
            patched, clip = split_banner(entries[b"banner"], silent=mode == "silent")
            assert patched[:0x2000] == raw[:0x2000]
            if mode in ("crop", "full"):
                assert texel(patched, x + w // 2, y + h // 2) != tint
                if mode == "crop":
                    assert texel(patched, x, y) != tint
                check_cwav(clip, custom="pcm")
                continue
            assert texel(patched, x, y) == tint
            assert texel(patched, x, y + h // 2) == 0xF00F
            assert texel(patched, x + w - 1, y + h // 2) == 0x0F0F
            # A two-pixel red/green source should blend at the centre.
            middle = texel(patched, x + w // 2, y + h // 2)
            assert 6 <= middle >> 12 <= 9 and 6 <= (middle >> 8 & 15) <= 9
            assert all(texel(patched, u, v) == 0x00FF for u in (224, 255) for v in (0, 127))
            assert all(texel(patched, u, v) == texel(raw, u, v)
                       for u in (223, 224, 255) for v in range(128, 256))
            if mode != "silent":
                check_cwav(clip, custom=mode)
    print("Five case banners, fixed atlas, PCM16/silence and package hashes verified")
