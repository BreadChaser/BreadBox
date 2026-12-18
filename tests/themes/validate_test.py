#!/usr/bin/env python3
"""Self-tests for tools/themes/validate-theme.py."""
import json
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
VALIDATOR = ROOT / 'tools/themes/validate-theme.py'


def write_png(path: Path, w: int, h: int, pad: int = 0):
    hdr = b'\x89PNG\r\n\x1a\n' + struct.pack('>I4sIIBBBBB', 13, b'IHDR', w, h, 8, 6, 0, 0, 0) + b'\x00\x00\x00\x00'
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(hdr + b'\x00' * pad)


def write_wav(path: Path, afmt: int, ch: int, rate: int, bits: int, data_bytes: int):
    block = ch * (bits // 8)
    hdr = b'RIFF' + struct.pack('<I', 36 + data_bytes) + b'WAVEfmt ' + struct.pack(
        '<IHHIIHH', 16, afmt, ch, rate, rate * block, block, bits
    ) + b'data' + struct.pack('<I', data_bytes)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(hdr + b'\x00' * data_bytes)


def write_cfnt(path: Path, total_size: int, magic: bytes = b'CFNT'):
    hdr = magic + b'\xff\xfe' + struct.pack('<HIII', 20, 0x03000000, total_size, 1)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(hdr + b'\x00' * max(0, total_size - len(hdr)))


def write_bbr(path: Path, total_size: int, magic: bytes = b'BBR1'):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(magic + b'\x00' * max(0, total_size - len(magic)))


def run_val(d: Path, *extra):
    r = subprocess.run([sys.executable, str(VALIDATOR), str(d), '--json', *extra], capture_output=True, text=True)
    return r.returncode, json.loads(r.stdout)


with tempfile.TemporaryDirectory(prefix='bb-theme-val-') as td:
    base = Path(td)

    # 1. Valid minimal 10-line theme
    t1 = base / 'gb-pocket'
    t1.mkdir()
    (t1 / 'theme.ini').write_text('[theme]\nname = Game Boy Pocket\nbase = simple\n[colors]\nsurface = #CADC9F\n')
    rc, res = run_val(t1)
    assert rc == 0 and res['ok'], res

    # 2. Valid full theme with assets & WAV within budget
    t2 = base / 'midnight-studio'
    t2.mkdir()
    (t2 / 'theme.ini').write_text('[theme]\nformat = 1\nname = Midnight Studio\nbase = room-night\ntop_mode = backdrop\n[colors]\nsurface = #F5E9CE\n')
    write_png(t2 / 'preview.png', 160, 120)
    write_png(t2 / 'assets/bottom_bg.png', 320, 240)
    write_png(t2 / 'assets/top_bg.png', 400, 240)
    write_png(t2 / 'assets/border.png', 32, 32)
    write_png(t2 / 'assets/icons/open.png', 32, 32)
    write_png(t2 / 'assets/sketches/new3ds.png', 240, 190)
    write_wav(t2 / 'sounds/move.wav', 1, 1, 22050, 16, 8192)
    rc, res = run_val(t2)
    assert rc == 0 and res['ok'], res

    # 3. Reserved ID rejected
    t3 = base / 'psx3d'
    t3.mkdir()
    (t3 / 'theme.ini').write_text('[theme]\nname = Hijack\n')
    rc, res = run_val(t3)
    assert rc == 1 and any('reserved' in e for e in res['errors']), res

    # 4. Bad hex, bad WAV (stereo 44.1kHz), oversized PNG rejected
    t4 = base / 'bad-assets'
    t4.mkdir()
    (t4 / 'theme.ini').write_text('[theme]\nname = Bad\n[colors]\nsurface = #ZZZZZZ\n')
    write_png(t4 / 'assets/top_bg.png', 800, 480)
    write_wav(t4 / 'sounds/confirm.wav', 1, 2, 44100, 16, 4096)
    rc, res = run_val(t4)
    assert rc == 1 and len(res['errors']) >= 3, res

    # 5. Linear RAM budget exceeded (> 1.0 MiB) rejected
    t5 = base / 'over-budget'
    t5.mkdir()
    (t5 / 'theme.ini').write_text('[theme]\nname = Heavy\n')
    write_png(t5 / 'assets/bottom_bg.png', 320, 240)       # 256 KiB
    write_png(t5 / 'assets/top_bg.png', 400, 240)          # 256 KiB
    write_png(t5 / 'assets/rail_bg.png', 128, 256)         # 64 KiB
    write_png(t5 / 'assets/btn_frame.png', 128, 256)       # 64 KiB
    write_png(t5 / 'assets/icons/play.png', 32, 32)        # 64 KiB
    write_png(t5 / 'assets/sketches/new3ds.png', 240, 190) # 128 KiB
    # Add 3x 100 KiB WAVs = 300 KiB > 256 KiB sound cap & > 1 MiB total!
    for nm in ('move.wav', 'confirm.wav', 'back.wav'):
        write_wav(t5 / 'sounds' / nm, 1, 1, 22050, 16, 100 * 1024)
    rc, res = run_val(t5)
    assert rc == 1 and any('budget' in e.lower() or 'cap' in e.lower() for e in res['errors']), res

    # 6. Regression: 960 KiB pack without custom sketches must include 128 KiB RomFS fallback (1088 > 1024 KiB)
    t5b = base / 'fallback-sketch-over'
    t5b.mkdir()
    (t5b / 'theme.ini').write_text('[theme]\nname = Fallback Sketch Over\n')
    write_png(t5b / 'assets/bottom_bg.png', 320, 240)       # 256 KiB
    write_png(t5b / 'assets/top_bg.png', 400, 240)          # 256 KiB
    write_png(t5b / 'assets/rail_bg.png', 128, 256)         # 64 KiB
    write_png(t5b / 'assets/btn_frame.png', 128, 256)       # 64 KiB
    write_png(t5b / 'assets/icons/play.png', 32, 32)        # 64 KiB
    write_wav(t5b / 'sounds/move.wav', 1, 1, 22050, 16, 100 * 1024)
    write_wav(t5b / 'sounds/confirm.wav', 1, 1, 22050, 16, 100 * 1024)
    write_wav(t5b / 'sounds/back.wav', 1, 1, 22050, 16, 56 * 1024)  # 256 KiB total sounds -> 960 KiB + 128 KiB RomFS sketch = 1088 KiB
    rc, res = run_val(t5b)
    assert rc == 1, res
    assert res['budget']['sketch'] == 128 * 1024, res
    assert res['budget']['total_bytes'] == 1088 * 1024, res
    assert any('1.0 MiB' in e or 'exceeds cap' in e for e in res['errors']), res

    # 7. Escaping symlink rejected
    t6 = base / 'sym-escape'
    t6.mkdir()
    (t6 / 'theme.ini').write_text('[theme]\nname = Escape\n')
    outside = base / 'outside.png'
    write_png(outside, 32, 32)
    os.symlink(outside, t6 / 'preview.png')
    rc, res = run_val(t6)
    assert rc == 1 and any('Symlink' in e for e in res['errors']), res

    # 8. All 4 real built-in RomFS theme manifests validate cleanly with --allow-builtin
    for bid in ('room-day', 'room-night', 'psx3d', 'simple'):
        rc, res = run_val(ROOT / 'assets/romfs/themes' / bid, '--allow-builtin')
        assert rc == 0 and res['ok'], (bid, res)

    # 9. Valid v2 assets: font = custom, font.bcfnt, room.bbr, props.bbr, poster.png
    t7 = base / 'v2-custom'
    t7.mkdir()
    (t7 / 'theme.ini').write_text('[theme]\nname = Custom V2\nbase = room-day\ntop_mode = room\nfont = custom\n')
    write_cfnt(t7 / 'assets/font.bcfnt', 4096)
    write_bbr(t7 / 'assets/room.bbr', 2048)
    write_bbr(t7 / 'assets/props.bbr', 512)
    write_png(t7 / 'assets/poster.png', 128, 128)
    rc, res = run_val(t7)
    assert rc == 0 and res['ok'], res

    # 10. Bad v2 assets: unknown font, bad CFNT magic, bad BBR magic, oversized poster
    t8 = base / 'v2-bad'
    t8.mkdir()
    (t8 / 'theme.ini').write_text('[theme]\nname = Bad V2\nfont = comic-sans\n')
    write_cfnt(t8 / 'assets/font.bcfnt', 256, magic=b'NOPE')
    write_bbr(t8 / 'assets/room.bbr', 256, magic=b'NOPE')
    write_png(t8 / 'assets/poster.png', 256, 256)
    rc, res = run_val(t8)
    assert rc == 1 and len(res['errors']) >= 4, res

print('validate-theme.py self-tests PASS')
