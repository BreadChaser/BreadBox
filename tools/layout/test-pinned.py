#!/usr/bin/env python3
"""Negative controls for the BreadBox frame gates (check-pinned.py, check-system-pinned.py):
instruction and size mutations, a pinned name missing from the image, a stale
pinned-missing.json entry, a baseline function deleted from NEW (image and object), and
same-size instruction flips in a GBA core function and a GBA frame function.
test-pinned.py BASE.elf NEW.elf BUILD_DIR      (BASE may be NEW itself)
Release-relative (BASE = the release ELF): a mutated function with a reviewed accepted-changes
entry must be rejected by that entry ("candidate differs from the accepted change"); trial
manifests sit on top of the active one."""
from pathlib import Path
import hashlib,json,os,struct,subprocess,sys,tempfile
def hashlib_sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
import compare
base,new,build=sys.argv[1:4];gate=Path(__file__).with_name('check-pinned.py')
subprocess.run([sys.executable,str(Path(__file__).with_name('test-recording-metadata.py')),base,new],check=True)
elf=compare.load(new);address=elf['syms']['video_present_screens'][0]
def run(path,env=None):
 e=dict(os.environ);e.update(env or {})
 return subprocess.run([sys.executable,str(gate),base,str(path),build],capture_output=True,text=True,env=e)
with tempfile.TemporaryDirectory() as td:
 # Negative controls normally compare NEW with itself. Release-relative entries
 # must not become stale allowances in this different comparison; require identity.
 if hashlib_sha(base)==hashlib_sha(new):
  candidate_manifest=Path(td)/'candidate-acceptance.json'
  candidate_manifest.write_text(json.dumps({'functions':{}}))
  os.environ['ACCEPTED_CHANGES']=str(candidate_manifest)
 clean=run(new);assert clean.returncode==0,clean.stdout
 # Release-relative (BASE is the release): a reviewed accepted-changes entry for the mutated
 # function rejects any other body first, with its own diagnostic. Require that exact
 # rejection there, and the plain size/code failure when the function has no entry.
 import accepted,re
 def rejected(result,fn,plain,gate='frontend'):
  if fn in accepted.load(gate,[]):
   return result.returncode!=0 and re.search(rf'^FAIL accepted change (\S+\.o )?{re.escape(fn)} {re.escape(fn)}: candidate differs from the accepted change',result.stdout,re.M) is not None
  return result.returncode!=0 and plain in result.stdout
 p=Path(td)/'BreadBox.elf';raw=bytearray(Path(new).read_bytes())
 for va,off,size,_ in elf['secs']:
  if va<=address<va+size:
   pos=off+address-va;raw[pos]^=1;break
 p.write_bytes(raw)
 result=run(p)
 assert rejected(result,'video_present_screens','FAIL code video_present_screens'),result.stdout
 raw=bytearray(Path(new).read_bytes());shoff=struct.unpack_from('<I',raw,32)[0];ents,n=struct.unpack_from('<HH',raw,46)
 sections=[struct.unpack_from('<10I',raw,shoff+i*ents) for i in range(n)]
 for sec in sections:
  if sec[1]!=2:continue
  strings=sections[sec[6]];pool=raw[strings[4]:strings[4]+strings[5]]
  for pos in range(sec[4],sec[4]+sec[5],sec[9]):
   name=struct.unpack_from('<I',raw,pos)[0]
   if pool[name:].split(b'\0',1)[0]==b'video_present_screens':
    struct.pack_into('<I',raw,pos+8,struct.unpack_from('<I',raw,pos+8)[0]+4)
 p.write_bytes(raw)
 result=run(p)
 assert rejected(result,'video_present_screens','FAIL size video_present_screens'),result.stdout
 listed=json.loads((Path(__file__).with_name('pinned-missing.json')).read_text())
 empty=Path(td)/'empty.json';empty.write_text(json.dumps({'names':{}}))
 result=run(new,{'PINNED_MISSING':str(empty)})
 assert result.returncode and 'not listed in pinned-missing.json' in result.stdout,result.stdout
 stale=Path(td)/'stale.json';listed['names']['video_present_screens']='present in both images';stale.write_text(json.dumps(listed))
 result=run(new,{'PINNED_MISSING':str(stale)})
 assert result.returncode and 'delete the entry' in result.stdout,result.stdout

 # A second local parse() must not supply the size of pinned statsview parse().
 raw=bytearray(Path(new).read_bytes());seen=0
 for sec in sections:
  if sec[1]!=2:continue
  strings=sections[sec[6]];pool=raw[strings[4]:strings[4]+strings[5]]
  for pos in range(sec[4],sec[4]+sec[5],sec[9]):
   name=struct.unpack_from('<I',raw,pos)[0]
   if pool[name:].split(b'\0',1)[0]==b'parse':
    seen+=1
    if struct.unpack_from('<I',raw,pos+4)[0]!=elf['syms']['parse'][0]:
     struct.pack_into('<I',raw,pos+8,struct.unpack_from('<I',raw,pos+8)[0]+4)
 assert seen>1,'fixture needs duplicate local names'
 p.write_bytes(raw);result=run(p)
 assert 'FAIL size parse' not in result.stdout,result.stdout
 assert 'code parse 160 bytes' in result.stdout or 'accepted change parse' in result.stdout,result.stdout

 # A baseline function that is gone from NEW (renamed in the image, no longer defined by
 # the object) must fail even though no NEW object names it any more.
 import shutil
 objdump=Path(compare.TOOLS+'objcopy')
 tb=Path(td)/'build';tb.mkdir()
 for o in Path(build).glob('*.o'):shutil.copy(o,tb/o.name)
 shutil.copy(Path(build).parent/'core-first.ld',Path(td)/'core-first.ld')
 subprocess.run([str(objdump),'--redefine-sym','video_present_screens=video_present_screenz',str(tb/'video.o')],check=True)
 # A linker may suffix-merge the original name into __wrap_video_present_screens.
 # Rename only the definition, leaving the wrapper and its string table entry intact.
 subprocess.run([str(objdump),'--redefine-sym','video_present_screens=video_present_screenz',new,str(p)],check=True)
 renamed=compare.load(p)['syms']
 assert 'video_present_screens' not in renamed and 'video_present_screenz' in renamed
 e=dict(os.environ)
 result=subprocess.run([sys.executable,str(gate),base,str(p),str(tb)],capture_output=True,text=True,env=e)
 assert result.returncode and 'gone from NEW' in result.stdout and 'video_present_screens' in result.stdout,result.stdout
 # the same without the frozen list would have passed: prove the list is what catches it
 nofreeze=Path(td)/'nofreeze.json';nofreeze.write_text(json.dumps({'objects':{'video':[]}}))
 e['PINNED_NAMES']=str(nofreeze)
 # ... and with no accepted changes: a release-relative entry also names the function
 noaccept=Path(td)/'noaccept.json';noaccept.write_text(json.dumps({'functions':{}}));e['ACCEPTED_CHANGES']=str(noaccept)
 result=subprocess.run([sys.executable,str(gate),base,str(p),str(tb)],capture_output=True,text=True,env=e)
 assert not re.search(r'\bvideo_present_screens\b',result.stdout),'control is not exercising the frozen list'
 # New contact code must fail even though build 2650 has no matching body.
 address=elf['syms']['ui_play_poll'][0];raw=bytearray(Path(new).read_bytes())
 for va,off,size,_ in elf['secs']:
  if va<=address<va+size:raw[off+address-va+8]^=1;break
 p.write_bytes(raw);result=run(p)
 assert result.returncode and 'FAIL frozen play control ui_play_poll' in result.stdout,result.stdout
 # GBA: same size, same address, one instruction word differs
 sysgate=Path(__file__).with_name('check-system-pinned.py')
 for fn in ('arm_block_ram','draw_gba_settings'):
  address=elf['syms'][fn][0]
  raw=bytearray(Path(new).read_bytes())
  for va,off,size,_ in elf['secs']:
   if va<=address<va+size:
    raw[off+address-va+8]^=4;break
  p.write_bytes(raw)
  result=subprocess.run([sys.executable,str(sysgate),base,str(p),build],capture_output=True,text=True)
  assert rejected(result,fn,'CHANGED','system') and fn in result.stdout,(fn,result.stdout[-600:])
 # a system function deleted from NEW (image symbol renamed) must fail
 raw=bytearray(bytes(Path(new).read_bytes()).replace(b'\0draw_gba_settings\0',b'\0draw_gba_settingz\0'));p.write_bytes(raw)
 result=subprocess.run([sys.executable,str(sysgate),base,str(p),build],capture_output=True,text=True)
 gone='FAIL accepted change draw_gba_settings has no matching definition in NEW' if 'draw_gba_settings' in accepted.load('system',[]) else 'MOVED/MISSING'
 assert result.returncode and gone in result.stdout and 'draw_gba_settings' in result.stdout,result.stdout[-600:]
 clean=subprocess.run([sys.executable,str(sysgate),base,str(new),build],capture_output=True,text=True)
 assert clean.returncode==0,clean.stdout[-600:]
 # ---- reviewed changes (accepted-changes.json): exactly one before/after, nothing else
 import hotcode
 def flip(fn,delta,out):
  address=elf['syms'][fn][0];r=bytearray(Path(new).read_bytes())
  for va,off,size,_ in elf['secs']:
   if va<=address<va+size:r[off+address-va+delta]^=1;break
  out.write_bytes(r)
 def entry(gate,fn,image,reason='trial',evidence='trial'):
  img=hotcode.Images(base,str(image));(ba,bs),(na,ns)=hotcode.defs(base)[fn][0],hotcode.defs(str(image))[fn][0]
  return {'gate':gate,'reason':reason,'evidence':evidence,'base':{'size':bs,'fingerprint':img.fingerprint('base',ba,bs)},'new':{'size':ns,'fingerprint':img.fingerprint('new',na,ns)}}
 def manifest(name,entries):
  # The trial entries on top of the active manifest (empty for BASE=NEW; release-relative,
  # every other reviewed change stays accepted). Any entry for the same symbol is replaced.
  names={e.get('symbol',k) for k,e in entries.items()}|set(entries)
  active=json.loads(accepted.manifest_path().read_text())['functions']
  merged={k:e for k,e in active.items() if e.get('symbol',k.split(':')[-1]) not in names}
  merged.update(entries)
  f=Path(td)/name;f.write_text(json.dumps({'functions':merged}));return {'ACCEPTED_CHANGES':str(f)}
 q1=Path(td)/'q1.elf';q2=Path(td)/'q2.elf'
 flip('video_present_screens',8,q1);flip('video_present_screens',12,q2)   # an accepted flip, and a second one on top
 flip('draw_gba_settings',8,Path(td)/'g1.elf')
 def fe(path,env=None):
  e=dict(os.environ);e.update(env or {})
  return subprocess.run([sys.executable,str(gate),base,str(path),build],capture_output=True,text=True,env=e)
 def sy(path,env=None,args=()):
  e=dict(os.environ);e.update(env or {})
  return subprocess.run([sys.executable,str(sysgate),base,str(path),build,*args],capture_output=True,text=True,env=e)
 assert fe(q1).returncode,'unlisted frontend change must fail'
 okm=manifest('ok.json',{'video_present_screens':entry('frontend','video_present_screens',q1)})
 r=fe(q1,okm);assert r.returncode==0 and 'accepted change video_present_screens' in r.stdout,r.stdout[-500:]
 r=fe(q2,okm);assert r.returncode and 'candidate differs from the accepted change' in r.stdout,r.stdout[-500:]     # drift
 r=fe(new,okm);assert r.returncode and 'FAIL accepted change' in r.stdout,r.stdout[-500:]                          # stale: the function no longer changes
 r=fe(q1,manifest('noreason.json',{'video_present_screens':entry('frontend','video_present_screens',q1,reason=' ')}));assert r.returncode and 'non-empty "reason"' in r.stdout,r.stdout[-500:]
 r=fe(q1,manifest('placeholder.json',{'video_present_screens':entry('frontend','video_present_screens',q1,reason='see {proof_name}')}));assert r.returncode and 'unresolved placeholder' in r.stdout,r.stdout[-500:]
 r=fe(q1,manifest('wrongbase.json',{'video_present_screens':{**entry('frontend','video_present_screens',q1),'base':{'size':1,'fingerprint':'0'*64}}}));assert r.returncode and 'not the recorded "base"' in r.stdout,r.stdout[-500:]
 r=fe(new,manifest('gone.json',{'no_such_function':entry('frontend','video_present_screens',q1)}));assert r.returncode and 'delete the entry' in r.stdout,r.stdout[-500:]
 g1=Path(td)/'g1.elf'
 assert sy(g1).returncode,'unlisted system change must fail'
 r=sy(g1,manifest('sysok.json',{'draw_gba_settings':entry('system','draw_gba_settings',g1)}));assert r.returncode==0 and 'accepted change' in r.stdout,r.stdout[-500:]
 r=sy(new,manifest('sysstale.json',{'draw_gba_settings':entry('system','draw_gba_settings',g1)}));assert r.returncode and 'FAIL accepted change' in r.stdout,r.stdout[-500:]
 r=sy(g1,manifest('wronggate.json',{'draw_gba_settings':entry('frontend','draw_gba_settings',g1)}));assert r.returncode,'a frontend entry must not accept a system change'
 # ---- reviewed string slots, through the real gate: a string pointer that only moved passes with its slots listed and fails without them
 rimg=hotcode.Images(base,new);rna,rns=hotcode.defs(new)['run_game'][0]
 slots={str(o):t.decode() for o,t in rimg.unnamed_strings('new',rna,rns).items()}
 assert len(slots)>10,'run_game must have unnamed string slots to exercise'
 first=min((int(o) for o,t in slots.items() if len(t)>=2),key=int);text=slots[str(first)].encode()+b'\0'
 name,_,_,sstart,ssize=rimg._literal_section(rimg.b,rna+first)
 raw=bytearray(Path(new).read_bytes());fileoff=next(off-va for va,off,size,n in rimg.B['secs'] if n==name and va==sstart)
 spot=next(a for a in range(sstart,sstart+ssize-len(text)) if rimg.b.locate(a) is None and rimg.b.locate(a+len(text)-1) is None
           and not any(raw[fileoff+a:fileoff+a+len(text)]))    # zero padding no symbol covers
 raw[fileoff+spot:fileoff+spot+len(text)]=text
 for va,off,size,_ in rimg.B['secs']:
  if va<=rna+first<va+size:struct.pack_into('<I',raw,off+rna+first-va,spot);break
 moved=Path(td)/'moved-string.elf';moved.write_bytes(raw)
 def slot_entry(strings,image=None):
  e=entry('frontend','run_game',new)   # release-relative digests of the untouched candidate
  if strings:
   im=hotcode.Images(base,str(image or new));ia,iz=hotcode.defs(str(image or new))['run_game'][0];kinds=im.kind_names('new',ia,iz)
   e.update(new_literal_strings=strings,new_hash='release-relative')
   if kinds:e['new_kind_names']=kinds
   e['new']['fingerprint']=im.fingerprint('new',ia,iz,im.string_slots('new',ia,iz,strings),qualify=frozenset(kinds))
  return e
 r=fe(moved,manifest('slots-ok.json',{'run_game':slot_entry(slots,moved)}));assert r.returncode==0 and 'accepted change run_game' in r.stdout and 'FAIL' not in r.stdout,r.stdout[-700:]
 r=fe(moved,manifest('slots-dropped.json',{'run_game':slot_entry(None)}));assert r.returncode and 'candidate differs from the accepted change' in r.stdout and 'unlisted pointers to unnamed strings' in r.stdout,r.stdout[-700:]
 r=fe(moved,manifest('slots-changed.json',{'run_game':{**slot_entry(slots,moved),'new_literal_strings':{**slots,str(first):slots[str(first)]+'x'}}}));assert r.returncode and 'must point at the reviewed string' in r.stdout,r.stdout[-700:]
 # ---- the kind qualifier, on a controlled pair of definitions made in the ELF itself: a bss variable renamed (same length, whole string in the
 # symbol table) to the name of a function run_game calls, so no real name needs to be ambiguous in the image
 calls={};
 for at in range(rna,rna+rns,4):
  w=compare.word(rimg.B,at)
  if (w>>25)&7==5:
   t=rimg.b.locate(rimg.branch_target(w,at))
   if t and t[1]==0 and t[0] not in rimg.b.mixed and rimg.b.letter_at.get((rimg.branch_target(w,at),t[0])) in ('t','T'):calls.setdefault(t[0],[]).append(at)
 plain=Path(new).read_bytes();bss=sorted(n for (st,n),l in rimg.b.letter_at.items() if l in 'bB' and n.isidentifier())
 def unique(n):return plain.count(b'\0'+n.encode()+b'\0')==1   # its whole name is one string of the symbol table
 def renamed(old,newname,out):
  assert len(old)==len(newname);raw=bytearray(plain);i=raw.index(b'\0'+old.encode()+b'\0');raw[i+1:i+1+len(old)]=newname.encode();out.write_bytes(raw);return out
 pair=next(((c,v) for c in sorted(calls,key=lambda c:-len(calls[c])) for v in bss if len(v)==len(c) and v!=c and unique(v)),None)
 assert pair,'run_game must call a function whose name length a bss variable shares'
 name,victim=pair
 m1=renamed(victim,name,Path(td)/'pair.elf')
 i1=hotcode.Images(new,str(m1));assert name in i1.b.mixed,'the controlled pair must be ambiguous'
 e1=slot_entry(slots,m1);assert name in e1['new_kind_names'],e1
 r=fe(m1,manifest('kind-ok.json',{'run_game':e1}));assert r.returncode==0 and 'FAIL' not in r.stdout,r.stdout[-700:]
 r=fe(m1,manifest('kind-unlisted.json',{'run_game':{k:v for k,v in e1.items() if k!='new_kind_names'}}));assert r.returncode and 'new_kind_names' in r.stdout,r.stdout[-700:]   # ambiguous here, not listed: a failure, not a pass
 r=fe(Path(new),manifest('kind-left.json',{'run_game':e1}));assert r.returncode==0 and 'FAIL' not in r.stdout,r.stdout[-700:]           # the other definition left: the listed name is qualified all the same
 # an unrelated name that gains a second definition changes nothing for run_game
 unrelated=next(((c,v) for c in sorted(hotcode.defs(new)) if c not in calls and c not in rimg.b.mixed for v in bss if len(v)==len(c) and v!=c and v!=victim and unique(v)),None)
 assert unrelated,'an unrelated function name with a bss variable of the same length'
 m2=renamed(unrelated[1],unrelated[0],Path(td)/'unrelated.elf')
 r=fe(m2,manifest('kind-unrelated.json',{'run_game':slot_entry(slots,new)}));assert r.returncode==0 and 'FAIL' not in r.stdout,r.stdout[-700:]
 # the swap: a call to that function retargeted to the variable of the same name must fail even though both are "name + 0"
 at=calls[name][0];w=compare.word(rimg.B,at)
 var=next(st for (st,n),l in i1.b.letter_at.items() if n==name and l in 'bB')
 raw=bytearray(m1.read_bytes())
 for va,off,size,_ in i1.B['secs']:
  if va<=at<va+size:struct.pack_into('<I',raw,off+at-va,(w&0xff000000)|(((var-(at+8))>>2)&0xffffff));break
 swapped=Path(td)/'swapped-definition.elf';swapped.write_bytes(raw)
 r=fe(swapped,manifest('kind-swap.json',{'run_game':e1}));assert r.returncode and 'candidate differs from the accepted change' in r.stdout,r.stdout[-700:]
 # ---- a changed instruction cannot hide as a relocation next to a data symbol that moved
 img=hotcode.Images(new,new);img.b.elf['data']=bytearray(img.b.elf['data'])
 d=hotcode.defs(new)['draw_gba_settings'][0];at=d[0]+0x24
 for va,off,size,_ in img.b.elf['secs']:
  if va<=at<va+size:img.b.elf['data'][off+at-va]^=4;break
 refs,changed=img.words(d[0],d[0],d[1]);assert changed,'flip must be seen'
 last=max(range(len(img.b.rows)),key=lambda i:img.b.rows[i][0]);s0,z0,n0=img.b.rows[last]
 img.b.rows[last]=(s0+4,z0,n0);img.b.starts[last]=s0+4
 refs,changed=img.words(d[0],d[0],d[1]);assert changed,'a moved data symbol must not turn the flipped instruction into a pointer'
 # ---- frozen contracts distinguish opcode integers from literal-pool pointers.
 # This ADD instruction happens to be an integer inside the large invalid_code
 # BSS extent. Moving that data symbol must not change an unchanged opcode hash;
 # changing the instruction itself must still fail the frozen contract.
 fi=hotcode.Images(new,new)
 fa,fz=hotcode.defs(new)['play_render_touch_rect_draw'][0]
 at=fa+0xb0;word=compare.word(fi.B,at)
 assert fi.b.locate(word) is not None
 before=fi.frozen_fingerprint('new',fa,fz)
 index=max(i for i,row in enumerate(fi.b.rows) if row[0]<=word)
 start,length,name=fi.b.rows[index]
 fi.b.rows[index]=(start+4,length,name);fi.b.starts[index]=start+4
 assert fi.frozen_fingerprint('new',fa,fz)==before,'unchanged opcode must not normalize as a BSS pointer'
 fi.B['data']=bytearray(fi.B['data'])
 for va,off,size,_ in fi.B['secs']:
  if va<=at<va+size:fi.B['data'][off+at-va]^=4;break
 assert fi.frozen_fingerprint('new',fa,fz)!=before,'real opcode flip must change the frozen hash'
 # A declared empty-label operand is stable when string pooling moves, but a
 # different string pointer or an opcode mutation must still fail the contract.
 fi=hotcode.Images(new,new);fa,fz=hotcode.defs(new)['gba_touch_begin'][0]
 strings={'748':''};before=fi.frozen_fingerprint('new',fa,fz,strings)
 need=json.loads(Path(__file__).with_name('play-controls-required.json').read_text())['functions']['gba_touch_begin']
 assert before==need['fingerprint'] and strings==need['literal_strings']
 fi.B['data']=bytearray(fi.B['data'])
 for va,off,size,_ in fi.B['secs']:
  if va<=fa+748<va+size:
   pos=off+fa+748-va
   struct.pack_into('<I',fi.B['data'],pos,compare.word(fi.B,fa+744));break
 assert fi.frozen_fingerprint('new',fa,fz,strings)!=before,'nonempty pointer must fail empty-label contract'
 # ---- dropping a frame-pins.txt row cannot hide the change (the required objects are frozen)
 lr=Path(td)/'layout-root';(lr/'build').mkdir(parents=True)
 os.symlink(Path(__file__).resolve().parents[2]/'build/systems',lr/'build/systems')
 for pins in (Path(__file__).resolve().parents[2]/'systems').glob('*/frame-pins.txt'):
  dst=lr/'systems'/pins.parent.name;dst.mkdir(parents=True)
  (dst/'frame-pins.txt').write_text(''.join(l for l in pins.read_text().splitlines(True) if l.strip()!='gba'))
 r=sy(g1,{'LAYOUT_ROOT':str(lr)});assert rejected(r,'draw_gba_settings','CHANGED','system') and 'gba.o' in r.stdout and 'no longer listed' in r.stdout,r.stdout[-700:]
 # ---- the frozen lists are recorded only from the accepted baseline ELF
 r=subprocess.run([sys.executable,str(gate),str(new),str(new),build,'--record'],capture_output=True,text=True)
 if hashlib_sha(new)!=json.loads(Path(__file__).with_name('baseline.json').read_text())['sha256']:
  assert r.returncode and 'not the accepted baseline' in (r.stdout+r.stderr),r.stdout+r.stderr
print('frame gates reject instruction, size, missing-name, deleted-baseline-function, dropped-pin-row, pointer-lookalike, literal-aware frozen hashes, stale/drifted accepted changes and candidate re-records PASS')
