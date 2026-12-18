#!/usr/bin/env python3
"""Cover speed bench driver: fake servers that model the console's network, the real cover worker (bench.c).

  python3 bench.py --games 100 --profile new --scen walk
  python3 bench.py --games 100 --profile new --scen walk --again          # a second start on the same SD card, servers off

Profiles are taken from the White/Old hardware logs of 2026-11-24..26: the TLS handshake of a first request, the
transfer rate of one connection, a decode on the console CPU (the host does it in ms; bench.c waits the difference).
Prints one JSON line: the shelf's view (bench.c) and the servers' view (connections, requests, per-role)."""
import argparse, http.server, json, os, random, shutil, socket, struct, subprocess, sys, tempfile, threading, time, urllib.parse, zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
PROFILES = {   # handshake_ms: a new connection's first answer; rtt_ms: every request; kbps: one connection's bytes/s (KB); decode_ms: PNG decode on the console
    'new': dict(handshake_ms=1200, rtt_ms=80, kbps=250, decode_ms=100, sd_ms=30),
    'old': dict(handshake_ms=3000, rtt_ms=100, kbps=30, decode_ms=500, sd_ms=60),
    'fast': dict(handshake_ms=0, rtt_ms=0, kbps=100000, decode_ms=0, sd_ms=0),
}

def chunk(t, b): return struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b))
def make_png(side=320, seed=1):
    rnd = random.Random(seed)
    rows = b''.join(b'\0' + bytes(rnd.getrandbits(8) for _ in range(side * 3)) for _ in range(side))
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', side, side, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(rows, 1)) + chunk(b'IEND', b'')

class Stats:
    def __init__(self): self.lock = threading.Lock(); self.conns = {'p': 0, 's': 0}; self.reqs = {'p': 0, 's': 0}; self.log = []; self.t0 = time.time(); self.open = {'p': 0, 's': 0}; self.max_open = {'p': 0, 's': 0}

def make_handler(role, prof, stats, png, opts):
    class H(http.server.BaseHTTPRequestHandler):
        protocol_version = 'HTTP/1.1'
        def setup(self):
            super().setup()
            with stats.lock:
                stats.conns[role] += 1; stats.open[role] += 1
                stats.max_open[role] = max(stats.max_open[role], stats.open[role])
            self.first = True
            if opts.get('link'):   # little buffering on the way, so a client that stops reading stops the sender
                self.request.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 4096)
        def finish(self):
            with stats.lock: stats.open[role] -= 1
            try: super().finish()
            except Exception: pass
        def do_GET(self):
            path = urllib.parse.unquote(self.path)
            name = path.rsplit('/', 1)[-1]
            with stats.lock:
                stats.reqs[role] += 1; stats.log.append((round(time.time() - stats.t0, 3), role, name))
            if opts.get('blackhole'): time.sleep(3600); return
            if self.first:
                time.sleep(prof['handshake_ms'] / 1000); self.first = False
            time.sleep(prof['rtt_ms'] / 1000)
            miss = name.startswith('NoCover')
            dead = role == 'p' and opts.get('p404')
            if miss or dead:
                self.send_response(404)
                body = b'not found'
                self.send_header('Content-Length', str(len(body)))
                if dead: self.send_header('Connection', 'close'); self.close_connection = True   # as thumbnails.libretro.com: no reuse
                self.end_headers(); self.wfile.write(body); return
            self.send_response(200); self.send_header('Content-Length', str(len(png))); self.end_headers()
            step = 16384; delay = step / (prof['kbps'] * 1024.0)
            link = opts.get('link')
            for i in range(0, len(png), step):
                if link:   # one link for every connection (a console's Wi-Fi): a chunk is charged once the client has taken it
                    self.wfile.write(png[i:i + step]); self.wfile.flush()   # blocks while the client does not read (a held transfer)
                    with link['lock']:
                        now = time.time(); at = max(now, link['next']); link['next'] = at + step / (link['kbps'] * 1024.0)
                    time.sleep(max(0, at - now) + step / (link['kbps'] * 1024.0))
                else:
                    self.wfile.write(png[i:i + step]); self.wfile.flush(); time.sleep(delay)
        def log_message(self, *a): pass
    return H

def run(args):
    prof = dict(PROFILES[args.profile])
    for k in ('handshake_ms', 'rtt_ms', 'kbps', 'decode_ms'):
        if getattr(args, k) is not None: prof[k] = getattr(args, k)
    work = Path(args.dir).resolve() if args.dir else Path(tempfile.mkdtemp(prefix='bench-'))
    work.mkdir(parents=True, exist_ok=True)
    stats = Stats(); png = make_png(args.png_side)
    servers = []
    ports = {}
    link = dict(lock=threading.Lock(), next=0.0, kbps=args.link_kbps) if args.link_kbps else None
    for role in ('p', 's'):
        if args.no_server:
            sock = socket.socket(); sock.bind(('127.0.0.1', 0)); ports[role] = sock.getsockname()[1]; sock.close(); continue   # nothing listens: connection refused
        srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), make_handler(role, prof, stats, png, dict(p404=args.p404, blackhole=args.blackhole, link=link)))
        srv.daemon_threads = True
        ports[role] = srv.server_port; servers.append(srv); threading.Thread(target=srv.serve_forever, daemon=True).start()
    libs = subprocess.check_output(['pkg-config', '--cflags', '--libs', 'libpng', 'libcurl'], text=True).split()
    binp = work / 'bench-bin'
    extra = ['-DBENCH_HINT'] if args.hint else []
    cmd = ['cc', '-std=gnu11', '-O2', '-pthread', '-I' + str(ROOT / 'tests/app/host/skip'), '-I' + str(ROOT / 'app/ui'), '-I' + str(ROOT / 'include/breadbox'), '-I' + str(ROOT / 'platform/3ds'),
           '-Wall', '-Wno-unused-function', '-Wno-unused-variable', '-Wno-unused-but-set-variable', '-Wno-deprecated-declarations', '-Wno-format-truncation', f'-DBOXART_DIR="{work}/table"', f'-DBB_THUMB_ROOT="http://127.0.0.1:{ports["p"]}/"',
           f'-DBB_THUMB_ROOT2="http://127.0.0.1:{ports["s"]}/"', f'-DTHUMB_URL="http://127.0.0.1:{ports["p"]}/"', *extra, str(ROOT / 'tests/app/covers/bench.c'), str(ROOT / 'app/services/bb_dns.c'), str(ROOT / 'app/ui/covers_png.c'),
           str(ROOT / 'app/ui/covers_pack.c'), str(ROOT / 'app/ui/boxart.c'), str(ROOT / 'app/ui/bb_names.c'), str(ROOT / 'app/ui/safefile.c'), *args.extra_src, '-lm', '-lz',
           '-Wl,--wrap=curl_multi_poll,--wrap=covers_png_decode,--wrap=covers_pack', *libs, '-o', str(binp)]
    subprocess.run(cmd, check=True)
    (work / 'table').mkdir(exist_ok=True)
    (work / 'table/names.txt').write_text(''); (work / 'table/serials.idx').write_text('')
    if args.state_only:   # a second start after the covers were lost: only what the app remembers is left
        for item in (work / 'covers').glob('**/*'):
            if item.is_file() and item.name != 'state.txt': item.unlink()
    elif not args.again and not args.keep:
        shutil.rmtree(work / 'covers', ignore_errors=True)
    env = dict(os.environ, BENCH_GAMES=str(args.games), BENCH_SCEN=args.scen, BENCH_DECODE_MS=str(prof['decode_ms']), BENCH_SD_MS=str(prof['sd_ms']),
               BENCH_SECONDS=str(args.seconds), BENCH_NOCOVER_MOD=str(args.nocover_mod))
    if args.log: env['BENCH_LOG'] = '1'
    if args.lanes: env['BENCH_LANES'] = str(args.lanes)
    env['BENCH_NEIGHBOURS'] = '1' if args.neighbours else '0'; env['BENCH_WARM_MS'] = str(args.warm_ms)
    t0 = time.time()
    p = subprocess.run([str(binp)], cwd=work, env=env, text=True, capture_output=True, timeout=args.seconds + 120)
    wall = time.time() - t0
    for s in servers: s.shutdown()
    result = {}
    for line in p.stdout.splitlines():
        if line.startswith('RESULT '):
            for kv in line[7:].split():
                k, _, v = kv.partition('=')
                try: result[k] = int(v)
                except ValueError: result[k] = v
    out = dict(profile=args.profile, model=prof, again=args.again, p404=args.p404, nocover_mod=args.nocover_mod, wall_s=round(wall, 1), **result)
    out['conns'] = dict(stats.conns); out['reqs'] = dict(stats.reqs); out['max_open'] = dict(stats.max_open)
    if args.log:
        (work / 'worker.log').write_text(p.stderr)
        out['log'] = str(work / 'worker.log')
    if p.returncode: out['exit'] = p.returncode; out['stderr'] = p.stderr[-2000:]
    out['dir'] = str(work)
    (work / 'requests.json').write_text(json.dumps(stats.log))
    print(json.dumps(out))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--games', type=int, default=30); ap.add_argument('--profile', default='new', choices=PROFILES)
    ap.add_argument('--scen', default='walk', choices=['walk', 'room', 'idle', 'jump'])
    ap.add_argument('--again', action='store_true', help='keep the SD cache of the previous run in --dir (a second start)')
    ap.add_argument('--keep', action='store_true'); ap.add_argument('--state-only', action='store_true'); ap.add_argument('--dir'); ap.add_argument('--seconds', type=int, default=3600)
    ap.add_argument('--no-server', action='store_true'); ap.add_argument('--blackhole', action='store_true')
    ap.add_argument('--p404', dest='p404', action='store_true', default=True); ap.add_argument('--p-ok', dest='p404', action='store_false')
    ap.add_argument('--nocover-mod', type=int, default=0); ap.add_argument('--log', action='store_true'); ap.add_argument('--hint', action='store_true')
    ap.add_argument('--extra-src', nargs='*', default=[]); ap.add_argument('--lanes', type=int)
    ap.add_argument('--link-kbps', type=int, help='one shared link of this speed (KB/s) for all connections instead of one speed per connection')
    ap.add_argument('--neighbours', action='store_true', help='jump: the shelf also asks for the two boxes beside the selection (the new shelf does)')
    ap.add_argument('--warm-ms', type=int, default=20000)
    ap.add_argument('--png-side', type=int, default=320, help='side of the (incompressible) test picture: 320 = 300 KB, 450 = 600 KB')
    for k in ('handshake_ms', 'rtt_ms', 'kbps', 'decode_ms'): ap.add_argument('--' + k.replace('_', '-'), dest=k, type=int)
    run(ap.parse_args())

if __name__ == '__main__':
    main()
