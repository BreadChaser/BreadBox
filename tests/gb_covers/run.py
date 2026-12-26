#!/usr/bin/env python3
"""Host regression tests for Game Boy / Game Boy Color boxart matching and multi-DB fetch."""
import http.server
import os
import struct
import subprocess
import tempfile
import threading
import urllib.parse
import zlib
from pathlib import Path

root = Path(__file__).resolve().parents[2]
covers_dir = root / 'assets/romfs/covers'


def make_png():
    def chunk(t, b):
        return struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b) & 0xffffffff)
    return (
        b'\x89PNG\r\n\x1a\n'
        + chunk(b'IHDR', struct.pack('>IIBBBBB', 1, 1, 8, 6, 0, 0, 0))
        + chunk(b'IDAT', zlib.compress(b'\0\xff\x80\0\xff'))
        + chunk(b'IEND', b'')
    )


PNG = make_png()
AVAILABLE = {
    ('Nintendo - Game Boy', 'Super Mario Land (World)'),
    ('Nintendo - Game Boy', 'Wario Land - Super Mario Land 3 (World)'),
    ('Nintendo - Game Boy Color', 'Wario Land 3 (World) (En,Ja)'),
    ('Nintendo - Game Boy Color', 'Wario Land 2 (USA, Europe) (SGB Enhanced) (GB Compatible)'),
    ('Nintendo - Game Boy Color', 'Legend of Zelda, The - Oracle of Seasons (USA, Australia)'),
    ('Nintendo - Game Boy Color', 'Legend of Zelda, The - Oracle of Ages (USA, Australia)'),
    ('Nintendo - Game Boy Color', "Legend of Zelda, The - Link's Awakening DX (USA, Europe) (SGB Enhanced) (GB Compatible)"),
    ('Nintendo - Game Boy Color', 'Unlisted Color Title'),
}


def make_handler(log_path, role):
    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            parts = self.path.lstrip('/').split('/')
            if len(parts) < 3 or parts[-2] != 'Named_Boxarts':
                self.send_error(404)
                return
            db_raw = urllib.parse.unquote(parts[0])
            db = db_raw.replace('_', ' ') if role == 's' else db_raw
            name = urllib.parse.unquote(parts[-1])
            if name.endswith('.png'):
                name = name[:-4]
            if role == 'p':
                with open(log_path, 'a', encoding='utf-8') as f:
                    f.write(f'{db}|{name}\n')
            if (db, name) in AVAILABLE:
                self.send_response(200)
                self.send_header('Content-Length', str(len(PNG)))
                self.end_headers()
                self.wfile.write(PNG)
            else:
                self.send_error(404)

        def log_message(self, *args):
            pass

    return Handler


with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as td:
    td = Path(td)
    cc = os.environ.get('CC', 'cc')
    gb_defs = [
        f'-DGB_BOXART_NAMES="{covers_dir}/gb-names.txt"',
        f'-DGBC_BOXART_NAMES="{covers_dir}/gbc-names.txt"',
        f'-DNES_BOXART_NAMES="{covers_dir}/nes-names.txt"',
    ]

    # 1. Unit test gb_boxart_candidates + nes-names against the real romfs tables.
    unit_bin = td / 'gb_boxart_check'
    subprocess.run([
        cc, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
        *gb_defs, '-DBB_CART_ZIP_TEST',
        '-I', str(root / 'app/ui'), '-I', str(root / 'include/breadbox'),
        '-I', str(root / 'platform/3ds'), '-I', str(root / 'systems/gb'),
        str(root / 'tests/gb_covers/check.c'),
        str(root / 'systems/gb/gb_boxart.c'),
        str(root / 'app/ui/boxart.c'),
        str(root / 'app/ui/bb_names.c'),
        str(root / 'app/ui/safefile.c'),
        '-lminizip', '-o', str(unit_bin),
    ], check=True)
    import zipfile
    with zipfile.ZipFile(td / 'Outer Game [Rev 1].zip', 'w') as z:
        z.writestr('folder/Wario Land 3.gbc', bytes(32768))
    with zipfile.ZipFile(td / 'Console Game [USA].zip', 'w') as z:
        z.writestr('folder/Another Game [Rev 1].NES', bytes(32768))
    subprocess.run([str(unit_bin)], cwd=td, check=True)

    # 2. End-to-end multi-DB fetch_cover test with real covers_fetch.c + covers_match.c + gb_boxart.c.
    log_path = td / 'requests.log'
    log_path.write_text('')
    env = os.environ.copy()
    env['GB_REQ_LOG'] = str(log_path)

    with http.server.ThreadingHTTPServer(('127.0.0.1', 0), make_handler(log_path, 'p')) as srv1, \
         http.server.ThreadingHTTPServer(('127.0.0.1', 0), make_handler(log_path, 's')) as srv2:
        t1 = threading.Thread(target=srv1.serve_forever, daemon=True)
        t2 = threading.Thread(target=srv2.serve_forever, daemon=True)
        t1.start()
        t2.start()

        (td / 'table').mkdir()
        (td / 'table/names.txt').write_text('')
        (td / 'table/serials.idx').write_text('')
        libs = subprocess.check_output(['pkg-config', '--cflags', '--libs', 'libpng', 'libcurl'], text=True).split()
        fetch_bin = td / 'gb_fetch_check'
        subprocess.run([
            cc, '-std=gnu11', '-DBB_COVER_MULTIDB', '-Wall', '-Wextra', '-Wno-deprecated-declarations',
            '-g', '-fsanitize=address,undefined',
            *gb_defs,
            '-I', str(td), '-I', str(root / 'tests/app/host/skip'),
            '-I', str(root / 'app/ui'), '-I', str(root / 'include/breadbox'),
            '-I', str(root / 'platform/3ds'), '-I', str(root / 'systems/gb'),
            f'-DBOXART_DIR="{td}/table"',
            f'-DTHUMB_URL="http://127.0.0.1:{srv1.server_port}/"',
            f'-DBB_THUMB_ROOT="http://127.0.0.1:{srv1.server_port}/"',
            f'-DBB_THUMB_ROOT2="http://127.0.0.1:{srv2.server_port}/"',
            str(root / 'tests/gb_covers/fetch_check.c'),
            str(root / 'systems/gb/gb_boxart.c'),
            str(root / 'app/services/bb_dns.c'),
            str(root / 'app/ui/covers_png.c'),
            str(root / 'app/ui/covers_pack.c'),
            str(root / 'app/ui/boxart.c'),
            str(root / 'app/ui/bb_names.c'),
            str(root / 'app/ui/safefile.c'),
            '-lz', '-lm', *libs,
            '-Wl,--wrap=curl_multi_poll',
            '-o', str(fetch_bin),
        ], check=True)

        work = td / 'work'
        work.mkdir()
        subprocess.run([str(fetch_bin)], cwd=work, env=env, check=True)
        srv1.shutdown()
        srv2.shutdown()
