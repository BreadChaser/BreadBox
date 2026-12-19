"""Build five literal-LZ11 retail-case banners from the pinned bannertool scene.

The seed supplies the HOME material, skinned mesh descriptors and COMMON model
bindings. Build new geometry, atlas and one skeletal CANM in those sections.
"""
import argparse
import hashlib
import math
from pathlib import Path
import re
import struct

ROOT = Path(__file__).resolve().parents[2]
LAYOUT = (ROOT / "overlays/forwarder/banner_layout.h").read_text()
CONSTANTS = {key: int(value, 0) for key, value in
             re.findall(r"^#define BB_BANNER_(\w+) (0x[0-9a-f]+|\d+)$", LAYOUT, re.M)}
CASES = {}
for row in re.findall(r"^\s+X\(([^)]+)\)", LAYOUT, re.M):
    system, w, h, depth, x, y, tw, th, tint = row.split(", ")
    CASES[system] = (float(w), float(h), float(depth), tuple(map(int, (x, y, tw, th))), int(tint, 0))

SEED_IMAGE = 0x14F8
SEED_TEXTURE = 0x1580
SEED_SIZE = SEED_TEXTURE + 65536


def u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def put(data, offset, fmt, *values):
    struct.pack_into("<" + fmt, data, offset, *values)


def add(data, fmt, *values):
    offset = len(data)
    data.extend(struct.pack("<" + fmt, *values))
    return offset


def rel(data, offset, target):
    put(data, offset, "i", target - offset)


def pad(data, alignment):
    data.extend(bytes(-len(data) % alignment))


def decode_lz11(data):
    size = u32(data, 0) >> 8
    if data[0] != 0x11 or not 0 < size <= 0x80000:
        raise ValueError("invalid banner LZ11 header")
    out = bytearray()
    pos = 4
    while len(out) < size:
        flags = data[pos]
        pos += 1
        for bit in range(7, -1, -1):
            if len(out) == size:
                break
            first = data[pos]
            pos += 1
            if not flags & (1 << bit):
                out.append(first)
                continue
            length = first >> 4
            if length <= 1:
                form = length
                length = (first & 15) << 4 | data[pos] >> 4
                first = data[pos]
                pos += 1
                if form:
                    length = length << 8 | (first & 15) << 4 | data[pos] >> 4
                    first = data[pos]
                    pos += 1
                length += 0x111 if form else 0x11
            else:
                length += 1
            distance = ((first & 15) << 8 | data[pos]) + 1
            pos += 1
            if distance > len(out) or length > size - len(out):
                raise ValueError("invalid banner LZ11 backreference")
            for _ in range(length):
                out.append(out[-distance])
    return out


def single_dict(data, name, obj, reference_bit):
    offset = add(data, "4sII", b"DICT", 44, 1)
    add(data, "IHHII", 0xFFFFFFFF, 1, 0, 0, 0)
    node = add(data, "IHHII", reference_bit, 0, 1, 0, 0)
    rel(data, node + 8, name)
    rel(data, node + 12, obj)
    return offset


# HOME plays skeletal clips at 30 frames/s. Every channel is a sum of sines
# with whole cycles per loop, sampled every half second with its exact slope, so
# position and velocity close at the seam and nothing has a corner.
FRAMES = 270
KEY_STEP = 15
KEYS = FRAMES // KEY_STEP + 1
HERO_YAW_DEG = 30.0


def sines(p, terms):
    return (sum(a * math.sin(k * p + o) for a, k, o in terms),
            sum(a * k * math.cos(k * p + o) for a, k, o in terms))


# Channel index (bone transform slot) -> function of the loop phase giving the
# value and its slope per radian of phase. Offsets in model units. Rotation
# channels 3, 4, 5 stay constant 0 because BillboardMode = 5 overwrites bone
# rotation every frame; the fixed hero angle is baked into the mesh instead.
CHANNELS = {
    7: (lambda p: sines(p, [(.15, 1, 2.5)]), 0, 1),                   # sideways drift
    8: (lambda p: sines(p, [(.30, 2, .9), (.07, 3, 2.1)]), 0, 1),     # bob
}


def curve(data, channel):
    function, base, unit = CHANNELS[channel]
    values, slopes = [], []
    for key in range(KEYS):
        phase = math.tau * key * KEY_STEP / FRAMES
        value, slope = function(phase)
        values.append((base + value) * unit)
        slopes.append(slope * unit * math.tau / FRAMES)
    offset = add(data, "ffBBHIIi", 0, FRAMES, 1, 1, 0, 4, 1, 4)
    add(data, "ffIIf", 0, FRAMES, 8, KEYS, 1 / FRAMES)
    for key, (value, slope) in enumerate(zip(values, slopes)):
        add(data, "ffff", key * KEY_STEP, value, slope, slope)
    return offset


def animation(data):
    # 3DS HOME Menu spins non-billboard 3D models 360 degrees on its own.
    # Keep the seed's BillboardMode = 5 (0x1000) and Bone.Flags bit 2 (0x0F30)
    # so HOME cancels its own spin while translation (bob & drift) still plays.
    channels = {index: curve(data, index) for index in CHANNELS}
    name = len(data)
    data.extend(b"COMMON\0")
    pad(data, 4)
    constants = sum(1 << (6 + i) for i in range(10) if i != 6 and i not in channels)
    transform = add(data, "IIIII", constants | 1 << 22, 0, 0, 0, 5)
    rel(data, transform + 4, 0x10B9)
    rel(data, transform + 8, 0x10B9)
    values = add(data, "10f", 1, 1, 1, 0, 0, 0, 0, 0, 0, 0)
    for index, address in channels.items():
        rel(data, values + 4 * index, address)
    elements = single_dict(data, 0x10B9, transform, 46)
    anim = add(data, "4sIIIIfIIII", b"CANM", 0x05000000, 0, 0, 1, FRAMES, 1, 0, 0, 0)
    rel(data, anim + 8, name)
    rel(data, anim + 12, 0x1077)
    rel(data, anim + 28, elements)
    put(data, 0x64, "I", 1)  # DATA skeletal animation dictionary
    rel(data, 0x68, single_dict(data, name, anim, 46))


def case_scale(w, h):
    # Square cartons (GBA/GB, 125 mm) share the jewel case's 142 mm scale so
    # they match PS1's height (14.52) instead of filling HOME edge-to-edge.
    return 16.5 / max(w, h, *CASES["ps1"][:2])


def rotate_y(points, degrees):
    angle = math.radians(degrees)
    c, s = math.cos(angle), math.sin(angle)
    return [(vx * c + vz * s, vy, -vx * s + vz * c) for vx, vy, vz in points]


def geometry(data, w, h, thickness, front_uv):
    scale = case_scale(w, h)
    x, y, z = (scale * value / 2 for value in (w, h, thickness))
    # Bake the hero +30 deg yaw into the mesh so the front and left spine face
    # the camera at (0, 1, +44.786) under BillboardMode = 5.
    front = rotate_y([(-x, -y, z), (x, -y, z), (-x, y, z), (x, y, z)], HERO_YAW_DEG)
    back = rotate_y([(-x, -y, -z), (x, -y, -z), (-x, y, -z), (x, y, -z)], HERO_YAW_DEG)
    a, b, c, d = front
    e, f, g, j = back
    left = CONSTANTS["SPINE_LEFT"]
    spine = (left, 0, left + CONSTANTS["SPINE_WIDTH"], CONSTANTS["SPINE_HEIGHT"])
    faces = [
        (front, front_uv), ((f, e, j, g), (224, 128, 240, 256)),
        ((e, a, g, c), spine), ((b, f, d, j), (240, 128, 248, 256)),
        ((c, d, g, j), (248, 128, 252, 256)), ((e, f, a, b), (252, 128, 256, 256)),
    ]
    image = add(data, "4sI", b"IMAG", 0)
    pad(data, 8)
    indices = len(data)
    for vertex in range(0, 24, 4):
        data.extend(vertex + offset for offset in (0, 1, 2, 1, 3, 2))
    pad(data, 8)
    vertices = len(data)
    assert vertices == CONSTANTS["VERTICES"]  # compact cover UV patch
    for points, (left, top, right, bottom) in faces:
        u0, u1 = (left + 0.5) / 256, (right - 0.5) / 256
        v0, v1 = (256 - bottom + 0.5) / 256, (256 - top - 0.5) / 256
        for (vx, vy, vz), (u, v) in zip(points, ((u0, v0), (u1, v0), (u0, v1), (u1, v1))):
            add(data, "5f", vx, vy, vz, u, v)
    corners = front + back
    hx, hy, hz = (max(abs(v[i]) for v in corners) for i in range(3))
    put(data, 0xE10, "I", 36)
    rel(data, 0xE14, indices)
    put(data, 0xE48, "I", 24 * 20)
    rel(data, 0xE4C, vertices)
    put(data, 0xDDC, "I", 1)  # Rigid skinning to the existing bone index zero
    put(data, 0xD9C, "f", 0)
    # Seed OBB size at 0xDC8 stores full extents (max - min), matching banner.bnr.
    put(data, 0xDC8, "3f", 2 * hx, 2 * hy, 2 * hz)
    return image


def stock(x, y, tint, jewel):
    # Fixed ink outside the two rectangles the console paints. Keep highlights
    # on the plastic rim and the folds, clear of the printed illustration.
    if x < 128:
        if jewel and 7 <= y <= 120:
            if y in (7, 120) or x in (0, 127):
                return 0x778F if y == 7 or x == 0 else 0x112F
            if x < 9:
                return (0x334F, 0x112F, 0x223F, 0x445F)[x % 4]
            if x == 126:
                return 0x99AF
        return 0x223F
    if x < 160:
        return tint
    if x < 224:
        # Plain rear insert. Horizontal coordinates run right to left on the case.
        if jewel:
            if x in (160, 223) or y in (0, 127):
                return 0x667F
            if x in (161, 219) or y in (1, 126):
                return 0x112F
            if x >= 220:
                return 0x445F if y % 3 == 0 else 0x223F
            return 0x334F if y in (3, 124) else tint
        if x in (160, 223) or y in (0, 6, 121, 127):
            return 0x978F
        if y in (7, 122):
            return 0xEDEF
        return 0xBA9F
    if x < 240:
        if jewel:
            return (0x445F, 0x889F, 0x334F, 0x112F)[(x - 224) // 4]
        return 0x978F if x in (224, 239) else 0xA98F
    if jewel:
        return 0x556F if y % 6 else 0x889F
    return 0xDDCF if x < 248 else 0x989F


def atlas(tint, jewel):
    image = bytearray(256 * 256 * 2)
    # Morton order inside each 8x8 tile, row-major between tiles.
    for y in range(256):
        for x in range(256):
            index = (y // 8 * 32 + x // 8) * 64
            for bit in range(3):
                index += (((x >> bit) & 1) + 2 * ((y >> bit) & 1)) << (2 * bit)
            # Preserve the original stock design. The narrow faces occupy
            # the column below the label, leaving a 224-square front.
            if x < 224:
                sx, sy = x * 128 // 224, min(127, y * 128 // 224)
            elif y < 128:
                sx, sy = 128, y
            else:
                sx = 160 + (x - 224) * 4 if x < 240 else 224 + (x - 240) * 2
                sy = y - 128
            put(image, 2 * index, "H", stock(sx, sy, tint, jewel))
    return image


def generate(seed, default_sound, system):
    w, h, thickness, (left, top, tw, th), tint = CASES[system]
    front_uv = (0, 12, 224, 212) if system == "ps1" else (left, top, left + tw, top + th)
    data = bytearray(seed[:SEED_IMAGE])
    animation(data)
    # Keep IMAG (8 B header + 36 B indices + 4 B align) placed so vertices stay
    # locked at BB_BANNER_VERTICES (0x1CB8) for the compact UV patcher.
    image_at = CONSTANTS["VERTICES"] - 48
    assert len(data) <= image_at
    data.extend(bytes(image_at - len(data)))
    image = geometry(data, w, h, thickness, front_uv)
    texture = CONSTANTS["TEXTURE"]
    assert len(data) <= texture
    data.extend(bytes(texture - len(data)))
    data.extend(atlas(tint, system == "ps1"))
    assert len(data) == CONSTANTS["CGFX_SIZE"]
    put(data, 12, "I", len(data))
    put(data, 0x18, "I", image - 0x14)
    put(data, image + 4, "I", len(data) - image)
    # The pinned TXOB and its image descriptor both carry dimensions.
    put(data, 0x1024, "II", 256, 256)
    put(data, 0x1048, "III", 256, 256, len(data) - texture)
    rel(data, 0x1054, texture)

    common = CONSTANTS["COMMON"]
    banner = bytearray(common)
    put(banner, 0, "4sII", b"CBMD", 0, common)
    add(banner, "I", len(data) << 8 | 0x11)
    for i in range(0, len(data), 8):
        banner.append(0)
        banner.extend(data[i:i + 8])
    pad(banner, 32)
    put(banner, 0x84, "I", len(banner))
    slot = CONSTANTS["AUDIO_SLOT"]
    assert 0 < len(default_sound) <= slot
    banner.extend(default_sound)
    banner.extend(bytes(slot - len(default_sound)))
    return bytes(banner)


def stereo_default(sound):
    # Pinned bannertool encodes the existing half-second jingle as mono PCM16.
    # Preserve its samples and rate, but give HOME a two-channel banner clip.
    rate, start, frames = struct.unpack_from("<III", sound, 0x4C)
    assert sound[0x48:0x4C] == b"\1\0\0\0"
    assert start == 0 and 0 < frames <= 3 * rate and u32(sound, 0x5C) == 1
    data = u32(sound, 0x24)
    assert sound[data:data + 4] == b"DATA"
    samples_at = data + 8 + u32(sound, 0x6C)
    samples = sound[samples_at:]
    assert len(samples) == frames * 2

    stride = (len(samples) + 31) & ~31
    pad_bytes = bytes(stride - len(samples))
    stereo = bytearray(CONSTANTS["AUDIO_HEADER"])
    data_size = 32 + 2 * stride
    put(stereo, 0, "4s10I", b"CWAV", 0x0040FEFF, 0x02010000,
        0xA0 + data_size, 2, 0x7000, 0x40, 0x60, 0x7001, 0xA0, data_size)
    put(stereo, 0x40, "4s11I", b"INFO", 0x60, 1, rate, 0, frames, 0, 2, 0x7100, 20, 0x7100, 40)
    put(stereo, 0x70, "10I", 0x1F00, 24, 0, 0xFFFFFFFF, 0,
        0x1F00, 24 + stride, 0, 0xFFFFFFFF, 0)
    put(stereo, 0xA0, "4sI", b"DATA", data_size)
    return stereo + samples + pad_bytes + samples + pad_bytes


def load_seed(path):
    banner = path.read_bytes()
    assert banner[:4] == b"CBMD" and u32(banner, 8) == CONSTANTS["COMMON"]
    assert not any(banner[12:0x84])
    sound_offset = u32(banner, 0x84)
    seed = decode_lz11(banner[CONSTANTS["COMMON"]:sound_offset])
    assert len(seed) == SEED_SIZE and seed[0x1010:0x1014] == b"TXOB"
    # Pin the structural seed, excluding the existing banner's image pixels.
    assert hashlib.sha256(seed[:SEED_TEXTURE]).hexdigest() == "9db98cc31f8fe7451be66bbb88f50b011e517c284113185295e3b414d1911d0e"
    sound = banner[sound_offset:]
    assert sound[:4] == b"CWAV" and u32(sound, 12) == len(sound)
    return seed, stereo_default(sound)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("seed", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    seed, sound = load_seed(args.seed)
    args.directory.mkdir(parents=True, exist_ok=True)
    for system in CASES:
        (args.directory / f"{system}.bnr").write_bytes(generate(seed, sound, system))


if __name__ == "__main__":
    main()
