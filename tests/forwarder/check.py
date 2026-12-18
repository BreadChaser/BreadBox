"""Generate format fixtures and independently parse and verify packed CIAs."""
import hashlib
import pathlib
import struct
import subprocess
import sys

SOURCE = 0x000400000FF40000
SAMPLE = 0x000400000FF5CD00
MARKER = b"BBFWtarget-slot\0"


def sha(data):
    return hashlib.sha256(data).digest()


def pad(data, multiple):
    return data + bytes(-len(data) % multiple)


def image_template(banner=b"CBMD" + bytes(132) + b"fixture", priority=0x30, flags=(3, 1, 0x34)):
    """Tiny synthetic sections, with no private data, compiled code or RSA keys."""
    code = bytes(range(256)) + MARKER + bytes(768)
    icon = b"SMDH" + bytes(0x36BC)
    header = bytearray(512)
    body = b""
    for idx, (name, data) in enumerate(zip((b".code", b"banner", b"icon"), (code, banner, icon))):
        struct.pack_into("<8sII", header, idx * 16, name, len(body), len(data))
        header[480 - idx * 32:512 - idx * 32] = sha(data)
        body += pad(data, 512)
    exefs = header + body
    logo = bytes(range(256)) * 32
    exhdr = bytearray(2048)
    exhdr[:8] = b"BBForwar"
    exhdr[13] = 2
    for offset in (456, 512, 1536):
        struct.pack_into("<Q", exhdr, offset, SOURCE)
    struct.pack_into("<Q", exhdr, 64, 0x0004013000001502)
    struct.pack_into("<I", exhdr, 520, 2)
    exhdr[0x20C:0x20F] = bytes(flags)
    exhdr[0x60C:0x60F] = bytes((*flags[:2], flags[2] | 1))
    exhdr[0x20F] = priority
    exhdr[0x60F] = priority // 2
    ncch = bytearray(512)
    struct.pack_into("<4sIQ2sHIQ", ncch, 256, b"NCCH",
                     (512 + len(exhdr) + len(logo) + len(exefs)) // 512, SOURCE, b"00", 2, 0, SOURCE)
    struct.pack_into("<32s16s32sI", ncch, 304, sha(logo), b"CTR-P-BBFW", sha(exhdr[:1024]), 1024)
    ncch[392:400] = bytes.fromhex("0000000001020007")
    struct.pack_into("<5I", ncch, 408, 5, 16, 21, len(exefs) // 512, 1)
    ncch[448:480] = sha(header)
    content = ncch + exhdr + logo + exefs

    certs = bytearray(2560)
    for base, sig_type, sig_block, issuer, subject in (
        (0, 0x10003, 576, b"Root", b"CA00000003"),
        (1024, 0x10004, 320, b"Root-CA00000003", b"XS0000000c"),
        (1792, 0x10004, 320, b"Root-CA00000003", b"CP0000000b"),
    ):
        struct.pack_into(">I", certs, base, sig_type)
        struct.pack_into(">64sI64s", certs, base + sig_block, issuer, 1, subject)

    ticket = bytearray(848)
    struct.pack_into(">I", ticket, 0, 0x10004)
    ticket[320:347] = b"Root-CA00000003-XS0000000c\0"
    ticket[444] = 1
    ticket[447:463] = b"placeholder key!"
    struct.pack_into(">QH", ticket, 476, SOURCE, 0)
    struct.pack_into(">H", ticket, 486, 1)
    struct.pack_into(">11I", ticket, 676, 0x10014, 172, 20, 0x10014, 0, 40, 1, 132, 132, 0x30000, 0)
    ticket[720] = 1
    assert len(ticket) == 848

    tmd = bytearray(516)
    struct.pack_into(">I", tmd, 0, 0x10004)
    tmd[320:347] = b"Root-CA00000003-CP0000000b\0"
    tmd[384] = 1
    struct.pack_into(">QI", tmd, 396, SOURCE, 64)
    struct.pack_into(">4H", tmd, 476, 1, 1, 0, 0)
    chunk = struct.pack(">IHHQ32s", 123456, 0, 0, len(content), sha(content))
    info = struct.pack(">HH32s", 0, 1, sha(chunk)) + bytes(63 * 36)
    tmd[484:516] = sha(info)
    meta = exhdr[64:448] + bytes(384) + exhdr[520:524] + bytes(252) + icon
    cia = struct.pack("<IHHIIIIQ", 8224, 0, 0, len(certs), len(ticket),
                      len(tmd) + len(info) + len(chunk), len(meta), len(content))
    cia += b"\x80" + bytes(8191)
    return pad(cia, 64) + certs + pad(ticket, 64) + pad(tmd + info + chunk, 64) + content + meta


def parse_cia(cia):
    hdr, kind, version, cert_size, tik_size, tmd_size, meta_size, content_size = struct.unpack_from(
        "<IHHIIIIQ", cia)
    assert (hdr, kind, version) == (8224, 0, 0)
    assert cia[32:hdr] == b"\x80" + bytes(8191)
    sections = []
    pos = hdr
    for length in (cert_size, tik_size, tmd_size, content_size, meta_size):
        aligned = (pos + 63) & ~63
        assert cia[pos:aligned] == bytes(aligned - pos)
        pos = aligned + length
        sections.append(cia[aligned:pos])
    assert pos == len(cia)
    return sections


def verify(cia, original, expected_version=1):
    cert, ticket, tmd, ncch, meta = parse_cia(cia)
    assert cert == parse_cia(original)[0]
    assert (len(cert), len(ticket), len(tmd), len(meta)) == (2560, 848, 2868, 15040)

    for data in (ticket, tmd):
        assert data[:4] == bytes.fromhex("00010004")
        assert data[4:260] == b"\xff" * 256
    assert struct.unpack_from(">Q", ticket, 0x1DC)[0] == SAMPLE
    assert struct.unpack_from(">Q", ticket, 0x1D0)[0] == SAMPLE
    assert ticket[0x1BF:0x1CF] == bytes(16)
    assert ticket[0x2D0:0x350] == b"\1" + bytes(127)
    assert struct.unpack_from(">QI", tmd, 0x18C) == (SAMPLE, 64)
    assert struct.unpack_from(">4H", tmd, 0x1DC) == (expected_version, 1, 0, 0)
    assert struct.unpack_from(">H", ticket, 0x1E6)[0] == expected_version
    info = tmd[0x204:0xB04]
    chunk = tmd[0xB04:]
    assert tmd[0x1E4:0x204] == sha(info)
    assert struct.unpack_from(">HH32s", info) == (0, 1, sha(chunk))
    assert not any(info[36:])
    content_id = int.from_bytes(sha(ncch)[:4], "big") ^ (expected_version - 1)
    assert struct.unpack(">IHHQ32s", chunk) == (content_id, 0, 0, len(ncch), sha(ncch))

    assert ncch[:256] == b"\xff" * 256
    assert struct.unpack_from("<4sIQ", ncch, 256) == (b"NCCH", len(ncch) // 512, SAMPLE)
    assert struct.unpack_from("<Q", ncch, 0x118)[0] == SAMPLE
    ex_size = struct.unpack_from("<I", ncch, 0x180)[0]
    assert ex_size == 1024
    exhdr = ncch[512:512 + 2 * ex_size]
    assert ncch[352:384] == sha(exhdr[:ex_size])
    assert exhdr[0x20C:0x20F] in (bytes((3, 1, 0x34)), bytes((3, 1, 4)))
    assert exhdr[0x20C:0x210] == parse_cia(original)[3][0x40C:0x410]
    assert exhdr[0x60C:0x610] == parse_cia(original)[3][0x80C:0x810]
    assert (exhdr[0x20F], exhdr[0x60F]) == (0x30, 0x18)
    assert [struct.unpack_from("<Q", exhdr, pos)[0] for pos in (456, 512, 1536)] == [SAMPLE] * 3
    assert exhdr[1024:1280] == b"\xff" * 256
    assert ncch[396:400] == b"\1\2\0\7"
    logo_at, logo_units, fs_at, fs_units, fs_hash_units, _, rom_at, rom_units = struct.unpack_from(
        "<8I", ncch, 408)
    assert rom_at == rom_units == 0
    assert ncch[304:336] == sha(ncch[512 * logo_at:512 * (logo_at + logo_units)])
    fs = ncch[512 * fs_at:512 * (fs_at + fs_units)]
    assert len(fs) == 512 * fs_units
    assert fs_hash_units == 1 and ncch[448:480] == sha(fs[:512])
    entries = {}
    for i in range(10):
        name, offset, length = struct.unpack_from("<8sII", fs, 16 * i)
        if not any(name):
            assert offset == length == 0
            continue
        data = fs[512 + offset:512 + offset + length]
        assert len(data) == length
        assert fs[480 - 32 * i:512 - 32 * i] == sha(data)
        entries[name.rstrip(b"\0")] = data
    assert set(entries) == {b".code", b"banner", b"icon"}
    assert entries[b"banner"][:4] == b"CBMD"

    arg = entries[b".code"].split(MARKER)[1][:768]
    expected = b"BBFW\1\0\0\0" + b"ps1" + bytes(13) + bytes(range(32))
    expected += "sdmc:/Games/PlayStation/Café.chd".encode()
    assert arg == expected + bytes(768 - len(expected))

    smdh = entries[b"icon"]
    assert len(smdh) == 0x36C0 and smdh[:8] == b"SMDH" + bytes(4)
    assert sha(smdh).hex() == "9a9d8e1de8f0f9d59a5171b9bfa7f3965c37e2546c148725fe196a5252fe85c5"
    assert meta == exhdr[64:448] + bytes(384) + exhdr[520:524] + bytes(252) + smdh
    for language in range(12):
        title = 8 + 512 * language
        for name, offset, size in (("Café", 0, 128), ("Café 🚀", 128, 256), ("BreadChaser", 384, 128)):
            encoded = name.encode("utf-16le")
            assert smdh[title + offset:title + offset + size] == encoded + bytes(size - len(encoded))
    assert smdh[0x1808:0x2008] == bytes(0x800)
    assert struct.unpack_from("<I", smdh, 0x2018)[0] == 0x7FFFFFFF
    assert struct.unpack_from("<I", smdh, 0x2028)[0] == 1

    def rgb(x, y):
        return x % 32, (x + y) % 64, y % 32

    for width, start in ((48, 0x24C0), (24, 0x2040)):
        for index, (pixel,) in enumerate(struct.iter_unpack("<H", smdh[start:start + width ** 2 * 2])):
            tile, local = divmod(index, 64)
            tx = tile % (width // 8) * 8
            ty = tile // (width // 8) * 8
            x = tx + (local & 1) + (local >> 1 & 2) + (local >> 2 & 4)
            y = ty + (local >> 1 & 1) + (local >> 2 & 2) + (local >> 3 & 4)
            if width == 48:
                r, g, b = rgb(x, y)
            else:
                neighborhood = [rgb(x * 2 + dx, y * 2 + dy) for dx in range(2) for dy in range(2)]
                r, g, b = [(sum(channel) + 2) // 4 for channel in zip(*neighborhood)]
            assert pixel == r * 2048 + g * 32 + b

    return entries

def reseal_code(template, slot_offset, replacement):
    cert, ticket, tmd, ncch, meta = parse_cia(template)
    ncch = bytearray(ncch)
    tmd = bytearray(tmd)
    exefs = struct.unpack_from("<I", ncch, 0x1A0)[0] * 512
    code_start = exefs + 512
    code_length = struct.unpack_from("<I", ncch, exefs + 12)[0]
    code = bytearray(ncch[code_start:code_start + code_length])
    marker = code.index(MARKER)
    if slot_offset != marker:
        code[marker:marker + len(MARKER)] = bytes(len(MARKER))
    start = slot_offset if slot_offset >= 0 else len(code) + slot_offset
    code[start:start + len(replacement)] = replacement
    ncch[code_start:code_start + code_length] = code
    ncch[exefs + 480:exefs + 512] = sha(code)
    ncch[448:480] = sha(ncch[exefs:exefs + 512])
    tmd[0xB14:0xB34] = sha(ncch)
    tmd[0x208:0x228] = sha(tmd[0xB04:])
    tmd[0x1E4:0x204] = sha(tmd[0x204:0xB04])
    return pad(template[:8224], 64) + pad(cert, 64) + pad(ticket, 64) + pad(tmd, 64) + ncch + meta


def reject_templates(work, data):
    paths = []
    # Valid hashes, but the first invalid scheduler priority and the old test template.
    for priority in (0x40, 0x50):
        path = work / f"priority-{priority}.cia"
        path.write_bytes(image_template(priority=priority))
        paths.append(path)
    # Rehash the entire fixture, including the former 28625 settings. The
    # 64 MiB fallback is valid only in a package requesting that Old mode.
    for i, flags in enumerate(((0, 0, 4), (1, 1, 0x34), (2, 1, 0x34), (3, 0, 0x34), (3, 1, 4))):
        path = work / f"mode-{i}.cia"
        path.write_bytes(image_template(flags=flags))
        paths.append(path)
    regions = [0, 4, 8, 12, 16, 20, 24, 32, 33, 8224, 8256, 10816, 10816 + 476,
               10816 + 720, 10816 + 848, 11712, 11712 + 516, 11712 + 2820, 14592 + 256,
               14592 + 264, 14592 + 384, 14592 + 392, 14592 + 416, 14592 + 512,
               14592 + 0xA00, 14592 + 0x2A00, data.index(MARKER), len(data) - 1]
    for i, loc in enumerate(regions):
        path = work / f"bad{i}.cia"
        mutated = bytearray(data)
        mutated[loc] ^= 0xFF
        path.write_bytes(mutated)
        paths.append(path)
    for size in (0, 1, 8223, 14591, len(data) - 1):
        path = work / f"short{size}.cia"
        path.write_bytes(data[:size])
        paths.append(path)
    path = work / "trailing.cia"
    path.write_bytes(data + bytes(64))
    paths.append(path)
    code_marker = 256  # Offset of the slot in the synthetic .code entry.
    bad_slots = {
        "missing": (code_marker, bytes(len(MARKER))),
        "nonzero": (code_marker, MARKER + b"\1"),
        "duplicate": (code_marker, MARKER + bytes(32) + MARKER),
        "truncated": (-len(MARKER), MARKER),
    }
    for name, (at, replacement) in bad_slots.items():
        path = work / f"{name}-slot.cia"
        path.write_bytes(reseal_code(data, at, replacement))
        paths.append(path)
    subprocess.run([work / "pack", "--reject", *paths], check=True)


def pack(work, source, output):
    subprocess.run([work / "pack", source, output], check=True)
    data = output.read_bytes()
    verify(data, source.read_bytes())
    print(f"{output.name} {len(data)} bytes SHA-256 {sha(data).hex()}", flush=True)
    return data


def main():
    work = pathlib.Path(sys.argv[1])
    source = work / "template.cia"
    template = image_template()
    source.write_bytes(template)
    subprocess.run([work / "transaction", source], check=True)
    reject_templates(work, template)
    fallback = work / "fallback.cia"
    fallback.write_bytes(image_template(flags=(3, 1, 4)))
    rewritten = work / "fallback-packed.cia"
    subprocess.run([work / "pack", fallback, rewritten, "64MB"], check=True)
    verify(rewritten.read_bytes(), fallback.read_bytes())
    packed = pack(work, source, work / "fixture.cia")
    assert sha(packed).hex() == "928ea10975128e9a4939f1091d4a7963bd9af01d5579b2bb26f4ee73d4c99454"
    # makerom randomizes the unused title key, ticket ID and TMD content ID.
    # The first two are outside the TMD hash chain. Keep that chain valid for
    # the alternate fixture so its newly randomized content ID is accepted.
    alt = bytearray(template)
    tmd_at = 0x2DC0
    alt[0x2BFF:0x2C0F] = bytes.fromhex("9e3695382cda10e8965f1e616b6c4124")
    alt[0x2C10:0x2C18] = bytes.fromhex("00049e96144cfeeb")
    alt[tmd_at + 0xB04:tmd_at + 0xB08] = bytes.fromhex("23456789")
    alt[tmd_at + 0x208:tmd_at + 0x228] = sha(alt[tmd_at + 0xB04:tmd_at + 0xB34])
    alt[tmd_at + 0x1E4:tmd_at + 0x204] = sha(alt[tmd_at + 0x204:tmd_at + 0xB04])
    source.write_bytes(alt)
    assert pack(work, source, work / "repeat.cia") == packed
    from banner import test_banners
    if len(sys.argv) == 4 and sys.argv[2] == "--banner-directory":
        test_banners(work, pathlib.Path(sys.argv[3]))
    else:
        test_banners(work)
    if len(sys.argv) == 4 and sys.argv[2] != "--banner-directory":
        pack(work, pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3]))


if __name__ == "__main__":
    main()
