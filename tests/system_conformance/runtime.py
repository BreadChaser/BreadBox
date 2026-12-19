#!/usr/bin/env python3
"""Offline real-core conformance; builds in private, automatically removed trees."""
from pathlib import Path
import os, subprocess, sys, tempfile, resource
from contextlib import nullcontext
r=Path(__file__).resolve().parents[2]
def run(args, **kw): subprocess.run(list(map(str,args)),check=True,**kw)
resource.setrlimit(resource.RLIMIT_CORE,(0,0))
jobs=os.environ.get('BB_BUILD_JOBS','3')
assert jobs.isdecimal() and int(jobs)>0
sid=sys.argv[1]
if sid=='snes':
 with tempfile.TemporaryDirectory(prefix='bb-conformance-snes-') as snes_build:
  run(['bash',r/'tests/snes_host/run.sh'], env=dict(os.environ,SNES_HOST_OUT=snes_build))
 sys.exit(0)
if sid not in ('gba','nes','gb'): raise SystemExit('No host runtime driver for '+sid)
build=os.environ.get('BB_CONFORMANCE_BUILD')
if build: Path(build).mkdir(parents=True,exist_ok=True)
with (nullcontext(build) if build else tempfile.TemporaryDirectory(prefix='bb-conformance-'+sid+'-')) as td:
 p=Path(td)
 import shutil
 for work in ('run','color'):
  shutil.rmtree(p/work,ignore_errors=True)
 (p/'run'/('sdmc:/3ds/BreadBox/states/'+sid)).mkdir(parents=True)
 san='-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer'
 if sid=='gba':
  run(['make','-s','-C',p,'-f',r/'gba-core/Makefile','CORE_DIR='+str(r/'gba-core'),'platform=unix','HAVE_DYNAREC=0','CPU_ARCH=',
       'OPTIMIZE=-O1 -g','EXTRA_CFLAGS='+san,'LDFLAGS='+san,'SHARED=-shared','-j'+jobs])
  lib=p/'gpsp_libretro.so';rom=p/'fixture.gba'
  run([sys.executable,r/'tests/system_conformance/make-gba.py',rom])
 elif sid=='nes':
  run([sys.executable,r/'tests/system_conformance/dialect.py',p])
  run(['make','-s','-C',p,'-f',r/'systems/nes/core/Makefile','CORE_DIR='+str(r/'systems/nes/core'),'CXX=c++','AR=ar',
       'FLAGS=-std=gnu++20 -O1 -g -DNDEBUG -fPIC -DNO_UNALIGNED_ACCESS -D__LIBRETRO__ -fno-rtti -fno-exceptions -fno-use-cxa-atexit -DGIT_VERSION=\\"26bb785\\" '+san,'-j'+jobs])
  lib=p/'quicknes.so';rom=p/'fixture.nes'
  run(['c++','-shared',*san.split(),'-Wl,--whole-archive',p/'quicknes_libretro_ctr.a','-Wl,--no-whole-archive','-o',lib])
  run([sys.executable,r/'systems/nes/tests/make-rom.py',rom])
 else:
  run(['make','-s','-C',p,'-f',r/'systems/gb/core/Makefile','CORE_DIR='+str(r/'systems/gb/core'),
       'FLAGS=-O1 -g -DNDEBUG '+san,'-j'+jobs])
  lib=p/'gambatte.so';rom=p/'fixture.gb'
  run(['c++','-shared',*san.split(),'-Wl,--whole-archive',p/'gambatte_libretro.a','-Wl,--no-whole-archive','-o',lib])
  for suffix in ('.gb','.gbc'):
   run([sys.executable,r/'systems/gb/tests/make-rom.py',rom.with_suffix(suffix)])
 extra=['-DBB_GB_TEST','-Isystems/gb','systems/gb/gb_retro.c','systems/gb/gb_cart.c','systems/common/gb_mem.c'] if sid=='gb' else []
 run(['cc','-std=gnu11','-O1','-g',*san.split(),'-DSAVE_WRITER_TEST','-pthread',
      '-Isystems/common','-Iapp/ui','-Iinclude/breadbox','-Iplatform/3ds','-Itests/gba_saves','-Icore/deps/libretro-common/include',
      'tests/system_conformance/runtime.c','systems/common/retro_host.c','app/ui/bb_save.c', 'app/ui/bb_later.c', 'app/ui/older_points.c', 'app/ui/battery_seal.c', 'app/ui/bb_continue_read.c', 'app/services/bb_paths.c', 'app/ui/postcard_files.c','app/ui/bb_final.c','app/ui/bb_session.c','app/ui/bb_order.c',
      'app/ui/save_writer.c','app/ui/safefile.c','app/ui/history.c',*extra,'-rdynamic','-lz','-lm','-ldl','-o',p/'check'],cwd=r)
 env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1:halt_on_error=1',UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1')
 run([p/'check',lib,rom,sid,p/'run'],env=env,timeout=120)
 if sid=='nes':
  run([sys.executable,r/'tests/core_blob/nes_play.py',p,p/'quicknes_libretro_ctr.a',rom],
      env=dict(env,BB_NES_CONFORMANCE_SAN=san),timeout=120)
 if sid=='gb':
  color=p/'color'
  (color/'sdmc:/3ds/BreadBox/states/gb').mkdir(parents=True,exist_ok=True)
  run([p/'check',lib,rom.with_suffix('.gbc'),sid,color],env=env,timeout=120)
  # A HuC3 cartridge's clock through the save service: disk, cold start, state load.
  huc3=p/'huc3.gbc'; run([sys.executable,r/'systems/gb/tests/make-rom.py',huc3,'--huc3'])
  (p/'huc3run'/('sdmc:/3ds/BreadBox/states/gb')).mkdir(parents=True,exist_ok=True)
  run([p/'check',lib,huc3,sid,p/'huc3run'],env=env,timeout=120)
  # Run both compact palette fast paths and save-state equivalence with capture active.
  stereo=p/'stereo'
  run(['cc','-std=gnu11','-O1','-g',*san.split(),
       '-I'+str(r/'systems/gb/core/libgambatte/include'),'-I'+str(r/'core/deps/libretro-common/include'),
       r/'tests/gb_host/stereo.c',lib,'-Wl,--export-dynamic-symbol=time','-lm','-o',stereo])
  for name in ('raster.gb','palette.gbc'):
   run([sys.executable,r/'tests/gb_host/stereo_rom.py',p/name])
   run([stereo,p/name,name],env=env,timeout=120)
  from gb_arena import repeat
  repeat(r,p,san,rom,env)
