#!/usr/bin/env python3
"""Bind BreadBox's executable storage and cold PS1 request to the shell pool."""
from pathlib import Path
import os,subprocess
root=Path(__file__).resolve().parents[2]
src=root/'core/pcsx_rearmed_libretro_ctr.a'
out=root/'build/systems/ps1/pcsx_rearmed_libretro_ctr.a';out.parent.mkdir(parents=True,exist_ok=True)
arena_ld=root/'build/systems/arena-size.ld'
arena_h=root/'build/systems/arena-size.h'
src_mtime=max(src.stat().st_mtime_ns,Path(__file__).stat().st_mtime_ns)
if (out.exists() and arena_ld.exists() and arena_h.exists()
    and min(out.stat().st_mtime_ns,arena_ld.stat().st_mtime_ns,arena_h.stat().st_mtime_ns)>=src_mtime):
 raise SystemExit(0)
# Fail if a future core introduces another memory-SVC site: the private
# binding is authorized only for new_dynarec_init's single cold PROT call.
objdump=os.environ.get('DEVKITARM','/opt/devkitpro/devkitARM')+'/bin/arm-none-eabi-objdump'
relocs=subprocess.check_output([objdump,'-r',str(src)],text=True)
section=''
sites=[]
for line in relocs.splitlines():
 if line.startswith('RELOCATION RECORDS FOR '):section=line
 if line.split() and line.split()[-1]=='svcControlProcessMemory':sites.append((section,line))
if len(sites)!=1 or sites[0][0]!='RELOCATION RECORDS FOR [.text.new_dynarec_init]:' or 'R_ARM_CALL' not in sites[0][1]:
 raise SystemExit('expected exactly one PS1 process-memory call relocation')
if not out.exists() or src_mtime>out.stat().st_mtime_ns:
 subprocess.run([os.environ.get('DEVKITARM','/opt/devkitpro/devkitARM')+'/bin/arm-none-eabi-objcopy',
                 '--globalize-symbol=ndrc_bss','--globalize-symbol=reset_pending',
                 '--redefine-sym=svcControlProcessMemory=bb_ps1_exec_request',str(src),str(out)],check=True)

# The reservation follows the actual core type, not a copied struct size.
nm=os.environ.get('DEVKITARM','/opt/devkitpro/devkitARM')+'/bin/arm-none-eabi-nm'
rows=subprocess.check_output([nm,'-S',str(out)],text=True).splitlines()
latch=[p for line in rows if len(p:=line.split())==4 and p[-1]=='reset_pending']
if len(latch)!=1 or latch[0][2]!='B' or int(latch[0][1],16)!=1:
 raise SystemExit('expected one exposed one-byte PS1 reset latch')
sizes=[int(p[1],16) for row in rows if len(p:=row.split())==4 and p[-1]=='ndrc_bss']
if len(sizes)!=1: raise SystemExit('expected one sized ndrc_bss')
size=sizes[0]
for path,text in ((arena_ld,'__bb_exec_size = %d;\n'%size),
                  (arena_h,'#define BB_EXEC_BYTES %du\n'%size)):
 if not path.exists() or path.read_text()!=text:
  path.write_text(text)
