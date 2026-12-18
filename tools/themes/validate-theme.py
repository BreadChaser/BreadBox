#!/usr/bin/env python3
"""Standalone zero-dependency validator for BreadBox SD theme folders.

Usage:
  python3 tools/themes/validate-theme.py <theme-dir> [--json] [--quiet]
"""
import json
import os
import re
import struct
import sys
from pathlib import Path

RESERVED_IDS = {'day', 'night', 'room-day', 'room-night', 'psx3d', 'simple'}
ID_RE = re.compile(r'^[a-z0-9_-]{1,32}$')
HEX_RE = re.compile(r'^#([0-9a-fA-F]{3}|[0-9a-fA-F]{6}|[0-9a-fA-F]{8})$')

VALID_BASES = {'room-day', 'day', 'room-night', 'night', 'psx3d', 'simple'}
VALID_TOP_MODES = {'room', 'psx3d_grid', 'backdrop', 'solid'}
VALID_TERMS = {'notebook', 'classic'}
VALID_FONTS = {'hand', 'clean', 'custom'}
VALID_BORDERS = {'wood', 'solid', 'double', 'image', 'none'}
VALID_PAPERS = {'ruled', 'grid', 'dots', 'plain', 'image'}
VALID_BG_MODES = {'stretch', 'tile'}
VALID_BUTTONS = {'sketch', 'clean', 'pill', 'flat'}
VALID_HIGHLIGHTS = {'marker', 'bar', 'glow', 'outline'}
VALID_RAIL_SIDES = {'left', 'right'}
VALID_BOOLS = {'true', 'false', '1', '0', 'yes', 'no', 'on', 'off'}

KNOWN_COLORS = {
    'surface', 'surface_alt', 'frame_outer', 'frame_inner', 'rule_line', 'margin_line',
    'ink', 'ink_muted', 'heading', 'heading_meta', 'value', 'danger',
    'accent', 'accent_2', 'accent_3', 'accent_4',
    'select_fill', 'select_bar', 'select_text', 'badge_bg', 'badge_text',
    'rail_bg', 'rail_divider', 'btn_fill', 'btn_fill_active', 'btn_border',
    'btn_ink', 'btn_badge_bg', 'btn_badge_ink',
    'pad_fill', 'pad_fill_active', 'pad_border', 'pad_ink', 'stick_ring', 'stick_knob',
    'slot_active', 'slot_empty', 'photo_frame', 'tape_color', 'cork_bg', 'veil',
    'top_bg', 'top_sky_top', 'top_sky_bot', 'top_grid', 'room_light', 'room_shade',
}

KNOWN_SOUNDS = ('move.wav', 'confirm.wav', 'back.wav', 'page.wav', 'launch.wav')
KNOWN_SKETCHES = ('new3ds.png', 'old3ds.png', 'old2ds.png')

INI_MAX_BYTES = 16 * 1024
BUDGET_MENU = 1024 * 1024
BUDGET_GAME = 576 * 1024
CAP_CHROME_LINEAR = 128 * 1024
CAP_ICON_LINEAR = 64 * 1024
CAP_SKETCH_LINEAR = 128 * 1024
CAP_WAV_LINEAR = 256 * 1024
CAP_WAV_FILE = 128 * 1024
CAP_FONT_FILE = 640 * 1024
CAP_ROOM_BBR_FILE = 4 * 1024 * 1024
CAP_POSTER_FILE = 64 * 1024
CAP_POSTER_W = 128
CAP_POSTER_H = 128


def next_pow2(v: int) -> int:
    p = 8
    while p < v and p < 512:
        p <<= 1
    return p


def tex_linear_bytes(w: int, h: int, bpp: int = 2) -> int:
    return next_pow2(w) * next_pow2(h) * bpp


def strip_inline_comment(val: str) -> str:
    val = val.strip()
    for i, ch in enumerate(val):
        if ch in ('#', ';') and i > 0 and val[i - 1].isspace():
            return val[:i].strip()
    return val


def probe_png(path: Path, max_bytes: int, max_w: int, max_h: int):
    size = path.stat().st_size
    if size < 33:
        return None, f'{path.name}: file too small to be a PNG ({size} bytes)'
    if size > max_bytes:
        return None, f'{path.name}: file size {size} exceeds cap {max_bytes} bytes'
    with path.open('rb') as f:
        hdr = f.read(24)
    if len(hdr) < 24 or hdr[:8] != b'\x89PNG\r\n\x1a\n' or hdr[12:16] != b'IHDR':
        return None, f'{path.name}: invalid PNG header'
    chunk_len = struct.unpack('>I', hdr[8:12])[0]
    if chunk_len < 13:
        return None, f'{path.name}: malformed IHDR chunk'
    w, h = struct.unpack('>II', hdr[16:24])
    if w == 0 or h == 0 or w > max_w or h > max_h:
        return None, f'{path.name}: dimensions {w}x{h} exceed limit {max_w}x{max_h}'
    return (w, h, size), None


def probe_wav(path: Path):
    size = path.stat().st_size
    if size < 44:
        return None, f'{path.name}: file too small to be a WAV ({size} bytes)'
    if size > CAP_WAV_FILE:
        return None, f'{path.name}: file size {size} exceeds cap {CAP_WAV_FILE} bytes'
    data = path.read_bytes()
    if data[:4] != b'RIFF' or data[8:12] != b'WAVE':
        return None, f'{path.name}: missing RIFF/WAVE header'
    pos = 12
    have_fmt = False
    data_bytes = 0
    rate = 0
    while pos + 8 <= len(data):
        cid = data[pos:pos + 4]
        csize = struct.unpack('<I', data[pos + 4:pos + 8])[0]
        pos += 8
        if pos + csize > len(data):
            return None, f'{path.name}: truncated WAV chunk {cid!r}'
        if cid == b'fmt ':
            if csize < 16:
                return None, f'{path.name}: truncated fmt chunk'
            afmt, ch, rate, _, _, bits = struct.unpack('<HHIIHH', data[pos:pos + 16])
            if afmt != 1:
                return None, f'{path.name}: must be uncompressed PCM (format 1), got {afmt}'
            if ch != 1:
                return None, f'{path.name}: must be mono (1 channel), got {ch}'
            if bits != 16:
                return None, f'{path.name}: must be 16-bit PCM, got {bits}-bit'
            if not (8000 <= rate <= 22050):
                return None, f'{path.name}: sample rate {rate} Hz outside 8000..22050 Hz'
            have_fmt = True
        elif cid == b'data':
            if csize == 0 or (csize & 1):
                return None, f'{path.name}: invalid PCM data chunk size {csize}'
            data_bytes = csize
        pos += csize + (csize & 1)
    if not have_fmt or data_bytes == 0:
        return None, f'{path.name}: missing fmt or data chunk'
    return {'rate': rate, 'data_bytes': data_bytes, 'size': size}, None


def probe_bcfnt(path: Path):
    size = path.stat().st_size
    if size < 20:
        return None, f'{path.name}: file too small to be a BCFNT font ({size} bytes)'
    if size > CAP_FONT_FILE:
        return None, f'{path.name}: file size {size} exceeds cap {CAP_FONT_FILE} bytes (640 KiB)'
    with path.open('rb') as f:
        hdr = f.read(20)
    if len(hdr) < 20 or hdr[:4] != b'CFNT' or hdr[4:6] != b'\xff\xfe':
        return None, f'{path.name}: invalid CFNT header'
    declared = struct.unpack('<I', hdr[12:16])[0]
    if declared < 20 or declared > size:
        return None, f'{path.name}: invalid CFNT declared fileSize {declared} (actual {size})'
    return {'size': size}, None


def probe_bbr(path: Path):
    size = path.stat().st_size
    if size < 32:
        return None, f'{path.name}: file too small to be a BBR room file ({size} bytes)'
    if size > CAP_ROOM_BBR_FILE:
        return None, f'{path.name}: file size {size} exceeds cap {CAP_ROOM_BBR_FILE} bytes (4 MiB)'
    with path.open('rb') as f:
        hdr = f.read(4)
    if hdr != b'BBR1':
        return None, f'{path.name}: missing BBR1 magic'
    return {'size': size}, None


def validate_theme(theme_dir: Path, allow_builtin: bool = False) -> dict:
    errors = []
    warnings = []
    budget = {
        'bottom_bg': 0, 'top_bg': 0, 'chrome': 0,
        'icons': 0, 'sketch': 0, 'sounds': 0,
    }
    if not theme_dir.is_dir():
        return {'ok': False, 'errors': [f'Not a directory: {theme_dir}'], 'warnings': [], 'budget': budget}

    root_real = theme_dir.resolve()
    folder_id = theme_dir.name
    if not ID_RE.match(folder_id):
        errors.append(f'Folder ID {folder_id!r} must match [a-z0-9_-]{{1,32}}')
    if not allow_builtin and folder_id.lower() in RESERVED_IDS:
        errors.append(f'Folder ID {folder_id!r} is reserved for a built-in theme')

    # Guard against symlinks escaping the theme directory.
    for dirpath, dirnames, filenames in os.walk(theme_dir):
        for entry in list(dirnames) + list(filenames):
            full = Path(dirpath) / entry
            if full.is_symlink():
                try:
                    target = full.resolve()
                    target.relative_to(root_real)
                except Exception:
                    errors.append(f'Symlink escapes theme folder: {full.relative_to(theme_dir)}')

    ini_path = theme_dir / 'theme.ini'
    bottom_bg_mode = 'stretch'
    if not ini_path.is_file():
        errors.append('Missing required theme.ini')
    else:
        raw = ini_path.read_bytes()
        if len(raw) == 0 or len(raw) > INI_MAX_BYTES:
            errors.append(f'theme.ini size {len(raw)} bytes must be 1..{INI_MAX_BYTES}')
        if b'\x00' in raw:
            errors.append('theme.ini contains NUL bytes')
        try:
            text = raw.decode('utf-8-sig')
        except UnicodeDecodeError as exc:
            errors.append(f'theme.ini is not valid UTF-8: {exc}')
            text = ''

        sec = ''
        seen_name = ''
        for lineno, line in enumerate(text.splitlines(), 1):
            s = line.strip()
            if not s or s[0] in ('#', ';'):
                continue
            if s.startswith('['):
                end = s.find(']')
                if end < 0:
                    errors.append(f'theme.ini:{lineno}: unclosed section header')
                else:
                    sec = s[1:end].strip().lower()
                continue
            if '=' not in s:
                warnings.append(f'theme.ini:{lineno}: ignored line without "="')
                continue
            k, v = s.split('=', 1)
            k = k.strip().lower()
            v = strip_inline_comment(v)
            if sec == 'theme':
                if k == 'format':
                    if v != '1':
                        errors.append(f'theme.ini:{lineno}: format must be 1, got {v!r}')
                elif k == 'name':
                    seen_name = v
                    if len(v.encode('utf-8')) > 31:
                        warnings.append(f'theme.ini:{lineno}: name exceeds 31 bytes and will be truncated')
                elif k == 'author' and len(v.encode('utf-8')) > 31:
                    warnings.append(f'theme.ini:{lineno}: author exceeds 31 bytes and will be truncated')
                elif k == 'version' and len(v.encode('utf-8')) > 15:
                    warnings.append(f'theme.ini:{lineno}: version exceeds 15 bytes and will be truncated')
                elif k == 'description' and len(v.encode('utf-8')) > 95:
                    warnings.append(f'theme.ini:{lineno}: description exceeds 95 bytes and will be truncated')
                elif k == 'base' and v.lower() not in VALID_BASES:
                    errors.append(f'theme.ini:{lineno}: unknown base {v!r}')
                elif k == 'top_mode' and v.lower() not in VALID_TOP_MODES:
                    errors.append(f'theme.ini:{lineno}: unknown top_mode {v!r}')
                elif k == 'terms' and v.lower() not in VALID_TERMS:
                    errors.append(f'theme.ini:{lineno}: unknown terms {v!r}')
                elif k == 'anim_scale':
                    try:
                        fv = float(v)
                        if not (0.0 <= fv <= 1.0):
                            warnings.append(f'theme.ini:{lineno}: anim_scale {v} will be clamped to 0.0..1.0')
                    except ValueError:
                        errors.append(f'theme.ini:{lineno}: invalid anim_scale {v!r}')
                elif k == 'display_font' and v.lower() not in VALID_BOOLS:
                    errors.append(f'theme.ini:{lineno}: invalid boolean display_font {v!r}')
                elif k == 'font' and v.lower() not in VALID_FONTS:
                    errors.append(f'theme.ini:{lineno}: unknown font {v!r}')
            elif sec == 'bottom':
                if k == 'border_style' and v.lower() not in VALID_BORDERS:
                    errors.append(f'theme.ini:{lineno}: unknown border_style {v!r}')
                elif k == 'paper_style' and v.lower() not in VALID_PAPERS:
                    errors.append(f'theme.ini:{lineno}: unknown paper_style {v!r}')
                elif k == 'bottom_bg_mode':
                    if v.lower() not in VALID_BG_MODES:
                        errors.append(f'theme.ini:{lineno}: unknown bottom_bg_mode {v!r}')
                    else:
                        bottom_bg_mode = v.lower()
                elif k == 'button_style' and v.lower() not in VALID_BUTTONS:
                    errors.append(f'theme.ini:{lineno}: unknown button_style {v!r}')
                elif k == 'highlight_style' and v.lower() not in VALID_HIGHLIGHTS:
                    errors.append(f'theme.ini:{lineno}: unknown highlight_style {v!r}')
                elif k == 'rail_side_default' and v.lower() not in VALID_RAIL_SIDES:
                    errors.append(f'theme.ini:{lineno}: unknown rail_side_default {v!r}')
                elif k == 'rail_labels_default' and v.lower() not in VALID_BOOLS:
                    errors.append(f'theme.ini:{lineno}: invalid boolean rail_labels_default {v!r}')
                elif k in ('border_width', 'row_height', 'rule_offset_y'):
                    try:
                        iv = int(v)
                    except ValueError:
                        errors.append(f'theme.ini:{lineno}: invalid integer for {k}: {v!r}')
                    else:
                        lo, hi = {'border_width': (0, 8), 'row_height': (20, 26), 'rule_offset_y': (30, 38)}[k]
                        if not (lo <= iv <= hi):
                            warnings.append(f'theme.ini:{lineno}: {k}={iv} will be clamped to {lo}..{hi}')
            elif sec == 'colors':
                if not HEX_RE.match(v):
                    errors.append(f'theme.ini:{lineno}: invalid hex color for {k}: {v!r}')
                elif k not in KNOWN_COLORS:
                    warnings.append(f'theme.ini:{lineno}: unknown color key {k!r} (ignored at runtime)')
        if not seen_name:
            errors.append('theme.ini: missing required [theme] name')

    # Validate optional PNG assets.
    preview = theme_dir / 'preview.png'
    if preview.is_file():
        _, err = probe_png(preview, 128 * 1024, 160, 120)
        if err:
            errors.append(err)

    assets = theme_dir / 'assets'
    if assets.is_dir():
        bg = assets / 'bottom_bg.png'
        if bg.is_file():
            mw, mh = (128, 128) if bottom_bg_mode == 'tile' else (320, 240)
            info, err = probe_png(bg, 256 * 1024, mw, mh)
            if err:
                errors.append(err)
            else:
                budget['bottom_bg'] = tex_linear_bytes(info[0], info[1], 2)

        top = assets / 'top_bg.png'
        if top.is_file():
            info, err = probe_png(top, 384 * 1024, 400, 240)
            if err:
                errors.append(err)
            else:
                budget['top_bg'] = tex_linear_bytes(info[0], info[1], 2)

        for cname in ('border.png', 'rail_bg.png', 'btn_frame.png', 'btn_frame_active.png'):
            cp = assets / cname
            if cp.is_file():
                info, err = probe_png(cp, 128 * 1024, 128, 256)
                if err:
                    errors.append(err)
                else:
                    budget['chrome'] += tex_linear_bytes(info[0], info[1], 2)
        if budget['chrome'] > CAP_CHROME_LINEAR:
            errors.append(f'Chrome textures linear RAM {budget["chrome"]} exceeds cap {CAP_CHROME_LINEAR} bytes')

        icons_dir = assets / 'icons'
        if icons_dir.is_dir():
            icon_files = sorted(p for p in icons_dir.iterdir() if p.is_file() and p.suffix.lower() == '.png')
            if len(icon_files) > 32:
                errors.append(f'assets/icons has {len(icon_files)} PNGs (max 32)')
            for ip in icon_files:
                _, err = probe_png(ip, 32 * 1024, 32, 32)
                if err:
                    errors.append(f'icons/{err}')
            if icon_files:
                budget['icons'] = CAP_ICON_LINEAR

        font_file = assets / 'font.bcfnt'
        if font_file.is_file():
            _, err = probe_bcfnt(font_file)
            if err:
                errors.append(f'assets/{err}')

        for bbr_name in ('room.bbr', 'props.bbr'):
            bp = assets / bbr_name
            if bp.is_file():
                _, err = probe_bbr(bp)
                if err:
                    errors.append(f'assets/{err}')

        poster = assets / 'poster.png'
        if poster.is_file():
            _, err = probe_png(poster, CAP_POSTER_FILE, CAP_POSTER_W, CAP_POSTER_H)
            if err:
                errors.append(f'assets/{err}')

    # Active console sketch: custom per-model override or built-in 240x190 RomFS fallback (128 KiB linear).
    sketches_dir = assets / 'sketches'
    max_sketch = 0
    for sname in KNOWN_SKETCHES:
        sp = sketches_dir / sname
        if sp.is_file():
            info, err = probe_png(sp, 192 * 1024, 240, 190)
            if err:
                errors.append(f'sketches/{err}')
                max_sketch = max(max_sketch, CAP_SKETCH_LINEAR)
            else:
                max_sketch = max(max_sketch, tex_linear_bytes(info[0], info[1], 2))
        else:
            max_sketch = max(max_sketch, CAP_SKETCH_LINEAR)
    budget['sketch'] = max_sketch
    if max_sketch > CAP_SKETCH_LINEAR:
        errors.append(f'Active console sketch linear RAM {max_sketch} exceeds cap {CAP_SKETCH_LINEAR} bytes')

    sounds_dir = theme_dir / 'sounds'
    if sounds_dir.is_dir():
        for wav in sorted(p for p in sounds_dir.iterdir() if p.is_file() and p.suffix.lower() == '.wav'):
            if wav.name not in KNOWN_SOUNDS:
                warnings.append(f'sounds/{wav.name}: unrecognized sound name (ignored at runtime)')
                continue
            info, err = probe_wav(wav)
            if err:
                errors.append(f'sounds/{err}')
            else:
                budget['sounds'] += info['data_bytes']
        if budget['sounds'] > CAP_WAV_LINEAR:
            errors.append(f'Total sound linear RAM {budget["sounds"]} exceeds cap {CAP_WAV_LINEAR} bytes')

    ingame_bytes = budget['bottom_bg'] + budget['chrome'] + budget['icons'] + budget['sketch']
    total_bytes = ingame_bytes + budget['top_bg'] + budget['sounds']
    if ingame_bytes > BUDGET_GAME:
        errors.append(f'In-game resident linear RAM {ingame_bytes} exceeds cap {BUDGET_GAME} bytes (576 KiB)')
    if total_bytes > BUDGET_MENU:
        errors.append(f'Total menu linear RAM {total_bytes} exceeds cap {BUDGET_MENU} bytes (1.0 MiB)')

    return {
        'ok': len(errors) == 0,
        'id': folder_id,
        'errors': errors,
        'warnings': warnings,
        'budget': {**budget, 'ingame_bytes': ingame_bytes, 'total_bytes': total_bytes},
    }


def main(argv) -> int:
    args = [a for a in argv if not a.startswith('-')]
    as_json = '--json' in argv
    quiet = '--quiet' in argv
    allow_builtin = '--allow-builtin' in argv
    if len(args) != 1:
        print('Usage: python3 tools/themes/validate-theme.py <theme-dir> [--json] [--quiet] [--allow-builtin]', file=sys.stderr)
        return 2
    res = validate_theme(Path(args[0]), allow_builtin=allow_builtin)
    if as_json:
        print(json.dumps(res, indent=2, sort_keys=True))
    elif not quiet:
        b = res['budget']
        status = 'PASS' if res['ok'] else 'FAIL'
        print(f'{status}: {res.get("id", args[0])} '
              f'(menu linear {b["total_bytes"] // 1024} / {BUDGET_MENU // 1024} KiB, '
              f'in-game {b["ingame_bytes"] // 1024} / {BUDGET_GAME // 1024} KiB)')
        for w in res['warnings']:
            print(f'  WARN  {w}')
        for e in res['errors']:
            print(f'  ERROR {e}')
    return 0 if res['ok'] else 1


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
