#!/usr/bin/env python3
"""Compile real adapter schema and shared pause labels, then validate their data.
Platform hooks are not called here; real core/service lifecycle is runtime.py.
"""
from pathlib import Path
import subprocess, sys, tempfile, re
r=Path(__file__).resolve().parents[2]
sid=sys.argv[1];src=(r/f'systems/{sid}/sys_{sid}.c').read_text()
# Compile the actual declarations, not a second hand-maintained descriptor.
# Compile each whole real adapter separately; schema executable uses only its
# immutable declarations so unavailable device hooks cannot be called by accident.
parts=['#include <assert.h>\n#include <string.h>\n#include <stdio.h>\n#include <zlib.h>\n#include "bb_system.h"\n#include "ui_words.h"\n']
if sid=='gba':
 parts.append('#include "gba_color.h"\n')
 a=src.index('static const char *const filters[]');b=src.index('static const char *solar_value',a)
 parts.append(src[a:b])
if sid=='nes':
 parts.append('#include "cold_code.h"\n#include "bb_profile.h"\n')
 a=src.index('static const char *const sizes[]');b=src.index('static bb_profile profile',a)
 parts.append(src[a:b])
if sid=='gb':
 parts.append('#include "gb_cart.h"\n#include "gb_retro.h"\n#include "bb_profile.h"\n')
 a=src.index('static const char *const sizes[]');b=src.index('#define SETTING_COUNT',a)
 parts.append(src[a:b])
pause=(r/'app/ui/bb_pause.c').read_text()
parts.append(re.search(r'static const char \*const kind_name\[\]=\{.*?\};',pause)[0])
budget=re.search(r'\.budget\s*=\s*(\{\{.*?\}\})',src,re.S)
assert budget, sid+': missing memory budget'
if sid in ('gb','nes'):
 parts[0]+='#include "loadable.h"\n'
parts.append('static const bb_budget budgets[]='+budget[1]+';\n')
parts.append('int main(void){\nfor(unsigned m=0;m<BB_MODELS;m++){assert(budgets[m].heap_kib>0 && budgets[m].exec_kib>0 && budgets[m].keep_kib==0); }\n')
if sid in ('gba','nes','gb'):
 # The last stored Game Boy and NES row is private to the shared Settings screen (BB_PROFILE_DIM_ROW): saved, not listed.
 private=1 if sid in ('gb','nes') else 0
 parts.append('enum {SHOWN=sizeof(settings)/sizeof(*settings)-%d};\n' % private)
 if private:
  assert re.search(r'\.nsettings\s*=\s*SETTING_COUNT-1\b',src), sid+': the private row must not be listed'
  parts.append('assert(!strcmp(settings[SHOWN].key,"auto_dim_bottom") && settings[SHOWN].kind==BB_SET_CHOICE && settings[SHOWN].nvalues==3 && !settings[SHOWN].values);')
 parts.append('assert(SHOWN==%d);' % {'gba':6,'gb':7,'nes':7}[sid])
 if sid=='nes':
  parts.append('assert(!strcmp(settings[4].key,"show_fps") && settings[4].kind==BB_SET_TOGGLE && (settings[4].flags&BB_SET_LIVE));')
 if sid in ('gb','nes'):   # their sound follows the volume slider: no Audio row
  parts.append('for(unsigned i=0;i<SHOWN;i++)assert(strcmp(settings[i].key,"audio"));')
 parts.append('''
 for(unsigned i=0;i<SHOWN;i++){
  const bb_setting_desc *s=&settings[i];assert(s->key && *s->key && s->label && *s->label);
  assert(!(s->flags&~(BB_SET_LIVE|BB_SET_GAME_ONLY)));
  assert(s->kind<=BB_SET_ACTION && s->category<=BB_CAT_ADVANCED && s->models && !(s->models&~BB_MODEL_ALL));
  for(unsigned j=0;j<i;j++)assert(strcmp(s->key,settings[j].key));
  if(s->kind==BB_SET_CHOICE){assert(s->values && s->nvalues);for(unsigned j=0;j<s->nvalues;j++)assert(s->values[j] && *s->values[j]);}
  for(unsigned m=0;m<BB_MODELS;m++){
   if(s->kind==BB_SET_CHOICE)assert(s->def[m]>=0 && s->def[m]<s->nvalues);
   if(s->kind==BB_SET_SLIDER)assert(s->def[m]>=0);
   if(s->kind==BB_SET_TOGGLE)assert(s->def[m]==0 || s->def[m]==1);
  }
 }
''')
if sid=='gb':
 parts.append('''
 bb_content_id id={0};char error[128];
 assert(bb_gb_identify("fixture.gb",NULL,&id,error,sizeof(error)) && id.key[0] && !id.crc);   /* the runner takes the full CRC */
 unsigned char header[BB_GB_HEADER_SIZE];
 FILE *f=fopen("fixture.gb","rb");assert(f && fread(header,1,sizeof(header),f)==sizeof(header));fclose(f);
 bb_probe_input in={.path="fixture.gb",.head=header,.head_len=sizeof(header),.size=32768,.name="fixture.gb"};
 bb_entry entry;
 assert(bb_gb_probe(&in,&entry)==BB_PROBE_YES && !strcmp(entry.title,"fixture"));
 assert(!strcmp(entry.key,id.key));
 f=fopen("fixture.gb","r+b");assert(f && !fseek(f,-1,SEEK_END) && fputc(1,f)==1 && !fclose(f));
 assert(bb_gb_probe(&in,&entry)==BB_PROBE_YES && strcmp(entry.key,id.key));
 in.path=NULL;   /* without a path only the registry's header and size decide */
 in.size--;assert(bb_gb_probe(&in,&entry)==BB_PROBE_NO);in.size++;
 in.head_len--;assert(bb_gb_probe(&in,&entry)==BB_PROBE_NO);in.head_len++;
 header[0x14d]^=1;assert(bb_gb_probe(&in,&entry)==BB_PROBE_NO);
 ''')
# The box on the shelf: the adapter's own row declaration, compiled from the shared table, and wired into its descriptor.
package=re.search(r'static const bb_package package\s*=\s*(BB_PACKAGE_\w+)\s*;',src)
assert package, sid+': no box row from bb_packages.h'
assert re.search(r'\.package\s*=\s*&package\b',src), sid+': the descriptor does not point at its box row'
parts[0]+='#include "bb_packages.h"\n'
parts.append(' { static const bb_package package='+package[1]+';\n'
 '  assert(package.width>20 && package.height>20 && package.depth>3);\n'
 +('  assert(package.width==125 && package.height==125 && package.depth==24 && package.style==BB_PACKAGE_CARTON && !package.band_label);\n' if sid=='gb' else '')
 +('  assert(package.width==125 && package.height==125 && package.style==BB_PACKAGE_CARTON && package.band_label);\n' if sid=='gba' else '')
 +('  assert(package.style==BB_PACKAGE_CASE && package.height==125);\n' if sid=='ps1' else '')
 +' }\n')
parts.append('''
 const char *expected[]={"Resume","Undo","Save postcard","Load postcard","Settings","Controls","Cheats","","Restart game","Quit game"};
 assert(sizeof(kind_name)==sizeof(expected));
 for(unsigned i=0;i<10;i++)assert(!strcmp(kind_name[i],expected[i]));
 return 0;}
''')
with tempfile.TemporaryDirectory(prefix='bb-conformance-schema-') as td:
 p=Path(td)
 # Loadable adapters include a generated loadable.h: write the same header (coremk, from
 # core.mk alone) into this temporary tree and let -I<tmp>/inc/sys resolve that path, so no build has to run first.
 gen=[]
 if sid in ('gb','nes'):
  sys.path.insert(0,str(r/'tools/build'))
  from coremk import loadable_header
  folder=p/'build/systems'/sid
  folder.mkdir(parents=True);(p/'inc/sys').mkdir(parents=True)
  (folder/'loadable.h').write_text(loadable_header(sid))
  gen=['-iquote',str(p/'inc/sys'),'-I'+str(folder)]
 flags=['-DBB_RETRO_SPEED'] if sid in ('gb','nes') else []
 if sid=='nes':flags.extend(('-DBB_RETRO_CONTENT_BUFFER','-DBB_STATE_PREFLIGHT','-DBB_CHEAT_EXTENDED_KEY'))
 subprocess.run(['cc','-std=gnu11','-fsyntax-only',*gen,*flags,'-include','stddef.h','-include','string.h','-include','stdlib.h','-DlinearAlloc=malloc','-DlinearFree=free','-Itests/app/host','-Iapp/ui','-Iinclude/breadbox','-Iplatform/3ds','-Isystems/gba','-Isystems/common','-Icore/deps/libretro-common/include',str(r/f'systems/{sid}/sys_{sid}.c')],cwd=r,check=True)
 (p/'check.c').write_text(''.join(parts))
 if sid=='gb':subprocess.run([sys.executable,str(r/'systems/gb/tests/make-rom.py'),str(p/'fixture.gb')],check=True)
 extra={'gba':['systems/gba/gba_color.c','-lm'], 'gb':['-Isystems/gb','systems/gb/gb_cart.c']}.get(sid,[])
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Wno-unused-function','-Wno-misleading-indentation','-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-fsanitize=address,undefined','-fno-sanitize-recover=all',*gen,'-Itests/app/host','-Iapp/ui','-Iinclude/breadbox','-Iplatform/3ds','-Isystems/gba','-Isystems/common','-Icore/deps/libretro-common/include',str(p/'check.c'),*extra,'-lz','-o',str(p/'check')],cwd=r,check=True)
 subprocess.run([str(p/'check')],cwd=p,check=True)
print(sid+': compiled production settings schema + seven shared pause rows PASS')
