"""Verified NES catalogue keys for the BBCH producer and pack checker."""
import hashlib
import json
from pathlib import Path
import re
import struct
import zlib


KEY = struct.Struct(">IIIHBB")
MAX_IMAGE = 16 << 20
SUPPORTED_MAPPERS = {
    0, 1, 2, 3, 4, 5, 7, 9, 10, 11, 15, 19, 21, 22, 23, 24, 25, 26, 30, 32, 33, 34,
    60, 66, 69, 70, 71, 73, 75, 78, 79, 85, 86, 87, 88, 89, 93, 94, 97, 113, 140, 152,
    154, 156, 180, 184, 190, 193, 206, 207, 232, 240, 241, 244, 246,
}
GAME_GENIE = re.compile(r"[APZLGITYEOXUKSVN]+")
RAW = re.compile(r"[0-9A-F]{4}:[0-9A-F]{2}")


def valid_layout(prg, chr_bytes, mapper, submapper, trainer):
    return (mapper in SUPPORTED_MAPPERS and 0 <= submapper <= 15 and trainer in (0, 1)
            and prg > 0 and prg % 16384 == 0 and chr_bytes >= 0 and chr_bytes % 8192 == 0
            and 16 + 512 * trainer + prg + chr_bytes <= MAX_IMAGE)


def classify_code(code):
    if not len(code) < 1024:
        return None
    parts = re.split(r"[+;\s]+", code.strip().upper())
    if not 1 <= len(parts) <= 64:
        return None
    raw = False
    for part in parts:
        if len(part) in (6, 8) and GAME_GENIE.fullmatch(part):
            if len(part) == 8 and part[2] not in "EOXUKSVN":
                return None
        elif RAW.fullmatch(part) and int(part[:4], 16) < 0x2000:
            raw = True
        else:
            return None
    return ("r" if raw else "n"), "+".join(parts)


def rom_size(low, high, bank_bytes):
    if high == 15:
        return (1 << (low >> 2)) * (2 * (low & 3) + 1)
    return ((high << 8) | low) * bank_bytes


def image_layout(header):
    if len(header) != 16 or header[:4] != b"NES\x1a":
        raise ValueError("invalid iNES header")
    nes2 = header[7] & 12 == 8
    high = header[9] if nes2 else 0
    prg = rom_size(header[4], high & 15, 16384)
    chr_bytes = rom_size(header[5], high >> 4, 8192)
    flags7 = header[7] if nes2 or not header[15] else 0
    mapper = (header[6] >> 4) | (flags7 & 240) | ((header[8] & 15) << 8 if nes2 else 0)
    submapper = header[8] >> 4 if nes2 else 0
    trainer = int(bool(header[6] & 4))
    timing = ("ntsc", "pal", "auto", "dendy")[header[12] & 3] if nes2 else (
        "pal" if header[9] == 1 and not any(header[11:]) else "auto")
    layout = prg, chr_bytes, mapper, submapper, trainer
    if timing == "dendy" or not valid_layout(*layout):
        raise ValueError("unsupported PRG, CHR, mapper or timing")
    return layout, timing


def verified_row(folder, row):
    name = row["name"]
    path = (folder / row["image"]).resolve()
    if not path.is_relative_to(folder):
        raise ValueError("image path leaves the catalogue folder")
    with path.open("rb") as image:
        header = image.read(16)
        layout, timing = image_layout(header)
        if header.hex() != row["header"].lower() or timing != row["timing"]:
            raise ValueError(f"{name}: header or timing differs from the audited record")
        prg, chr_bytes, _, _, trainer = layout
        image.seek(512 * trainer, 1)
        payload = image.read(prg + chr_bytes + 1)
    if len(payload) != prg + chr_bytes or hashlib.sha256(payload).hexdigest() != row["payload_sha256"].lower():
        raise ValueError(f"{name}: payload does not match the audited SHA-256")
    crc = zlib.crc32(payload)
    return name, crc, hashlib.sha1(payload).hexdigest(), KEY.pack(crc, *layout), (
        name, row["payload_sha256"].lower(), header, timing)


def catalogue(path):
    """Read exact audited header and digest pairs. Conflicting aliases get no key."""
    path = Path(path).resolve()
    lookup, fingerprints, ambiguous = {}, {}, set()
    rows = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(rows, list):
        raise ValueError("expected an array of audited NES images")
    for row in rows:
        name, crc, sha1, key, fingerprint = verified_row(path.parent, row)
        lookup.setdefault((name, crc, sha1), set()).add(key)
        if key in fingerprints and fingerprints[key] != fingerprint:
            ambiguous.add(key)
        fingerprints[key] = fingerprint
    return {record: tuple(sorted(keys - ambiguous)) for record, keys in lookup.items()}
