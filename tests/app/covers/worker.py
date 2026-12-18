#!/usr/bin/env python3
import http.server,os,socket,subprocess,sys,tempfile,threading,time
from pathlib import Path
root=Path(__file__).resolve().parents[3]
import urllib.parse
TMP=None
NETWORK = '--network' in sys.argv
def mode(role):
 try:return Path(TMP,'mode-'+role).read_text().strip()
 except Exception:return 'ok'
def make_handler(role):
 # role p: the libretro site layout (spaces as %20, no branch); role s: GitHub raw (underscores, /master/)
 class Handler(http.server.BaseHTTPRequestHandler):
  def do_GET(self):
   path=self.path
   name=urllib.parse.unquote(path.rsplit('/',1)[-1])
   name=name[:-4] if name.endswith('.png') else name
   if 'Named_Logos' in path:
    folder=path.split('/Named_Logos')[0]
    assert ('/master' in folder and '_-_' in folder) if role=='s' else ('/master' not in folder and '%20' in folder)
    if name.startswith('Logo Missing'):
     self.send_error(404);return
    if name=='Logo Mixed':
     self.send_error(404 if role=='s' else 503);return
    if name=='Logo Cut':
     if role=='s':
      self.send_response(404);self.send_header('Content-Length','100');self.end_headers()
      self.wfile.write(b'truncated');return
     self.send_error(404);return
    if role=='p':
     self.send_error(404);return
    if name=='Logo Huge':   # a real logo the decoder refuses (wider than its 1024 px limit): counted
     n=Path(TMP,'huge-requests');n.write_text(str(int(n.read_text())+1 if n.exists() else 1))
     self.send_response(200);self.send_header('Content-Length',str(len(huge_logo)));self.end_headers()
     self.wfile.write(huge_logo);return
    links={'Logo Two Hops':b'Logo Step.png', 'Logo Step':b'Logo PNG.png',
           'Logo Too Deep':b'Logo Middle.png', 'Logo Middle':b'Logo Step.png',
           'Logo Self':b'Logo Self.png', 'Logo Cycle A':b'Logo Cycle B.png', 'Logo Cycle B':b'Logo Cycle A.png',
           'Logo Invalid':b'../../Wrong.png', 'Logo NUL':b'Hello\0Wrong.png',
           'Logo Dangling':b'Logo Missing Target.png'}
    body=links.get(name,padded_logo)
    self.send_response(200);self.send_header('Content-Length',str(len(body)));self.end_headers()
    self.wfile.write(body);return
   if 'Named_Boxarts' in path:
    folder=path.split('/Named_Boxarts')[0]
    if role=='p' and ('/master' in folder or '_-_' in folder):self.send_error(404);return
    if role=='s' and ('/master' not in folder or '%20' in folder):self.send_error(404);return
    m=mode(role)
    if m=='404':self.send_error(404);return
    if m=='503':self.send_error(503);return
   if name in('missing',) or name.startswith('Nothing') or name.startswith('SLUS'):self.send_error(404);return
   if name=='error':self.send_error(503);return
   if name=='offline':
    self.send_response(302)
    self.send_header('Location', f'http://127.0.0.1:{refused.getsockname()[1]}/')
    self.end_headers()
    return
   if name=='pause-fill' or (name=='Chrono Cross (USA)' and not Path(TMP,'retry').exists()):
    self.send_response(200)
    self.send_header('Content-Length', '65536')
    self.end_headers()
    self.wfile.write(bytes(1024))
    time.sleep(3)
    return
   if name=='Only Second' and role=='p':self.send_error(404);return
   body=png
   if name=='Html Page':body=b'<html><body>Not Found</body></html>'
   elif name=='Lfs Pointer':body=b'version https://git-lfs.github.com/spec/v1\noid sha256:00\nsize 5\n'
   elif name=='Link Source':
    if role=='p':self.send_error(404);return
    body=b'Linked Target (USA).png'
   elif name in('Loop A','Loop B','Self Link'):
    if role=='p':self.send_error(404);return
    body={'Loop A':b'Loop B.png','Loop B':b'Loop A.png','Self Link':b'Self Link.png'}[name]
   elif name=='Link Evil':body=b'../../etc/passwd.png'
   self.send_response(200);self.send_header('Content-Length','99999' if name=='slow' else str(len(body)));self.end_headers()
   if name=='slow':time.sleep(.5);return
   if name=='delayed':time.sleep(2.6)
   self.wfile.write(body)
  def log_message(self,*a):pass
 return Handler
# Small RGBA PNG generated with libpng-independent standard library.
import struct,zlib
def chunk(t,b):return struct.pack('>I',len(b))+t+b+struct.pack('>I',zlib.crc32(t+b))
png=b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',1,1,8,6,0,0,0))+chunk(b'IDAT',zlib.compress(b'\0\xff\x80\0\xff'))+chunk(b'IEND',b'')
# Four transparent sides, with two orange pixels that should fill the packed result.
padded_logo=b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',4,3,8,6,0,0,0))+chunk(b'IDAT',zlib.compress(bytes(17)+b'\0'+bytes(4)+b'\xff\x80\0\xff'*2+bytes(4)+bytes(17)))+chunk(b'IEND',b'')
def rgba_png(width, height, pixel, adam=False):
 passes = [(0,0,8,8),(4,0,8,8),(0,4,4,8),(2,0,4,4),(0,2,2,4),(1,0,2,2),(0,1,1,2)] if adam else [(0,0,1,1)]
 rows = b''.join(b'\0' + b''.join(pixel(x,y) for x in range(left,width,dx))
                 for left,top,dx,dy in passes if left < width for y in range(top,height,dy))
 header = struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, int(adam))
 return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR',header) + chunk(b'IDAT',zlib.compress(rows)) + chunk(b'IEND',b'')

huge_logo=None
def logo_pixel(x,y):
 # A four-pixel margin surrounds a 352×76 mark. Every 2×2 output
 # footprint has two ink pixels and two transparent blue pixels.
 if not (4 <= x < 356 and 4 <= y < 80) or x % 2 != int(x >= 354):
  return b'\0\0\xff\0'
 return b'\xff\0\0\xff' if y < 42 else b'\0\xff\0\xff'

with socket.socket() as refused,http.server.ThreadingHTTPServer(('127.0.0.1',0),make_handler('p')) as server,http.server.ThreadingHTTPServer(('127.0.0.1',0),make_handler('s')) as server2,tempfile.TemporaryDirectory() as tmp:
 refused.bind(('127.0.0.1', 0))   # reserved port with no listener: curl gets ECONNREFUSED
 TMP=tmp
 huge_logo=rgba_png(1100,4,lambda x,y: b'\xff\0\0\xff')
 # Exercise the production shelf drain owner with the real cover cache below.
 shelf=(root/'app/ui/shelf.c').read_text()
 start=shelf.index('static bool cover_drain_pending;')
 end=shelf.index('bool shelf_scene_launch_settled BB_LATE_BSS;',start)
 Path(tmp,'shelf-drain.inc').write_text(shelf[start:end])
 thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
 thread2=threading.Thread(target=server2.serve_forever,daemon=True);thread2.start()
 libs=subprocess.check_output(['pkg-config','--cflags','--libs','libpng','libcurl'],text=True).split()
 Path(tmp,'table').mkdir()
 Path(tmp,'table/names.txt').write_text('Serial Pic (USA)\n')
 Path(tmp,'table/serials.idx').write_text('SLUS00001 0000000\n')
 # the player's own picture: 2x2
 Path(tmp,'user.png').write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',2,2,8,6,0,0,0))+chunk(b'IDAT',zlib.compress(b'\0'+b'\xff\x00\x00\xff'*2+b'\0'+b'\x00\xff\x00\xff'*2))+chunk(b'IEND',b''))
 import shutil
 shutil.copyfile(Path(tmp,'user.png'),Path(tmp,'own.png'))
 # Build the driver; local HTTP is the only network used.
 sources = ['app/services/bb_dns.c', 'app/ui/covers_png.c', 'app/ui/covers_pack.c', 'app/ui/boxart.c', 'app/ui/bb_names.c', 'app/ui/safefile.c']
 wrappers = ['curl_multi_poll']
 sanitizer = 'address,undefined'
 flags = []
 if NETWORK:
  sources.append('tests/app/covers/network.c')
  wrappers += ['curl_easy_pause', 'fwrite']
  sanitizer = os.environ.get('COVERS_SANITIZER', sanitizer)
  flags.append('-pthread')
 else:
  Path(tmp,'damaged-logo.png').write_bytes(padded_logo[:-8])
  Path(tmp,'transparent-logo.png').write_bytes(rgba_png(2,2,lambda x,y: b'\xff\0\0\x0f'))
  Path(tmp,'large-logo.png').write_bytes(rgba_png(360,84,logo_pixel))
  Path(tmp,'adam7-logo.png').write_bytes(rgba_png(360,84,logo_pixel,adam=True))
  shutil.copyfile(root / 'assets/romfs/font/box_caps.cov', Path(tmp, 'generated-font.cov'))
  sources += ['tests/app/covers/worker.c', 'systems/gba/gba_boxart.c']
  wrappers += ['curl_easy_init', 'curl_easy_cleanup', 'curl_easy_getinfo',
               'boxart_user_get', 'boxart_misses_save', 'rename', 'bb_names_copy', 'mkdir', 'png_read_end']
 binary = Path(tmp, 'covers-check')
 cmd = ['cc', '-std=gnu11', '-I'+tmp, '-I'+str(root/'tests/app/host/skip'), '-I'+str(root/'app/ui'),
        '-I'+str(root/'include/breadbox'), '-I'+str(root/'platform/3ds'),
        '-Wall', '-Wextra', '-Wno-deprecated-declarations', '-g', '-fsanitize='+sanitizer, *(['-fsanitize-address-use-after-scope'] if 'address' in sanitizer else []), *flags,
        f'-DBOXART_DIR="{tmp}/table"', f'-DGBA_BOXART_TABLE="{tmp}/table/gba-codes.txt"', f'-DTHUMB_URL="http://127.0.0.1:{server.server_port}/"',
        f'-DBB_THUMB_ROOT="http://127.0.0.1:{server.server_port}/"',
        f'-DBB_THUMB_ROOT2="http://127.0.0.1:{server2.server_port}/"',
        *(str(root/s) for s in sources), '-lminizip', '-lz', '-lm',
        '-Wl,'+','.join('--wrap='+name for name in wrappers), *libs, '-o', str(binary)]
 subprocess.run(cmd,check=True)
 # Each run starts with a fresh miss/user state.
 shutil.rmtree(Path(tmp,'covers'),ignore_errors=True)
 shutil.copyfile(Path(tmp,'own.png'),Path(tmp,'user.png'))
 subprocess.run([binary],cwd=tmp,check=True,timeout=60)
 if not NETWORK:
  # the app started again: the refused logo's marker is on the card, so it is not asked for again
  subprocess.run([binary,'restart'],cwd=tmp,check=True,timeout=60)
  assert Path(tmp,'huge-requests').read_text()=='1', Path(tmp,'huge-requests').read_text()
  print('PASS refused logo: downloaded once, remembered as not found across passes and a restart')

 server.shutdown();thread.join();server2.shutdown();thread2.join()
