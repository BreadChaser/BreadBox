#!/usr/bin/env python3
"""Enforce the controller/component/style boundary in both application builds."""
from pathlib import Path
import re,sys,json,hashlib
root=Path(__file__).resolve().parents[2];src=root/'app/ui'
# Shell sources plus every system's own folder: moving a file does not leave the guard.
shell=[root/d for d in ('app/ui','app/settings','app/services','platform/3ds','include/breadbox')]
sources=lambda ext:sorted(p for d in shell for p in d.glob('*'+ext))+sorted((root/'systems').glob('*/*'+ext))
# Rendering a game frame/backdrop/asset is distinct from drawing frontend UI.
# Hashes make these exceptions closed to new drawing without explicit review.
exceptions={'card_notice.c','video.c','scene.c','list_scene.c','icons.c','ui_mark.c','statsview.c','stereo.c','shelf_scene.c','shelf_scene_draw.c','shelf_scene_spines.c','shelf_scene_title.c','room_scene.c'}
shared_surfaces={src/'ui.c',src/'ui_dialog.c',src/'ui_card.c',src/'desc_note.c',src/'ui_prose.c',src/'controls_diagram_port.c'}   # the overlay screens' drawing: shapes, symbols and text through the shared theme
lex=re.compile(r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|//[^\n]*|/\*[\s\S]*?\*/')
def clean(s):return lex.sub(lambda m:' ' if m[0][0]=='"' or m[0][0]=="'" else '\n'*m[0].count('\n'),s)
primitive=re.compile(r'\b(?:C2D_Draw\w+|ui_text(?:_ex|_wrap|_pixels)?|ui_rect|ui_help_panel|icons_draw|ui_star|ui_menu_header|ui_bar_draw|flist_draw(?:_sections)?)\s*\(')
errors=[];reviewed={};literals={}
for p in sources('.c'):
 if p in shared_surfaces:continue
 s=clean(p.read_text())
 if p.name in exceptions:
  reviewed[p.name]=hashlib.sha256(s.encode()).hexdigest();continue
 # The GBA adapter, the shared runner and the Nintendo DS session own only the game frame (the DS has one
 # function per screen), not a frontend surface.
 if p.name in ('gba.c','retro_ctr.c','nds_run.c'):
  frame=r'static void (?:draw_top|draw_bottom|draw)\(void \*unused\)\s*\{.*?\n\}'
  matches=[m[0] for m in re.finditer(frame,s,flags=re.S)]
  if matches:reviewed[p.name+':draw_top']=hashlib.sha256(''.join(matches).encode()).hexdigest()
  s,n=re.subn(frame, '',s,flags=re.S)
  if n!=(2 if p.name=='nds_run.c' else 1):errors.append(p.name+': game-frame exception no longer matches')
 if primitive.search(s):errors.append(p.name+': screen/controller must use a shared component')
component_paths=sorted((src/'components').glob('*.inc'))+sorted((root/'systems').glob('*/components/*.inc'))
for p in [*sorted(shared_surfaces),*component_paths]:
 s=clean(p.read_text())
 if p.name!='ui.c':reviewed[str(p.relative_to(src) if p.is_relative_to(src) else p.relative_to(root))]=hashlib.sha256(s.encode()).hexdigest()
 s=re.sub(r'^\s*#.*','',s,flags=re.M)
 n=len(re.findall(r'(?<![\w.])(?:0x[\da-fA-F]+|\d+(?:\.\d*)?|\.\d+)[fFuUlL]*(?![\w.])',s))
 if n:literals[str(p.relative_to(root))]=n
 # Raw RGB color constructors cannot replace theme roles.
 if p.name!='stereo.inc' and re.search(r'\bC2D_Color32\(\s*[\d.]',s):errors.append(p.name+': use a theme role')
# Controllers cannot create a local palette or local UI metric macro.
for p in sources('.c'):
 if p in shared_surfaces or p.name in exceptions|{'theme.c'}:continue
 if re.search(r'^\s*#define\s+\w*(?:FONT_SIZE|ROW_HEIGHT|HEADER_HEIGHT|BAR_HEIGHT|UI_COLOR)\w*\s+[.\d]',p.read_text(),re.M):errors.append(p.name+': controller-owned style token')
for p in sources('.h'):
 if p.name!='ui_style.h' and primitive.search(clean(p.read_text())):
  reviewed[p.name]=hashlib.sha256(clean(p.read_text()).encode()).hexdigest()
# Numeric literals in screens are counted per file and may only go down: a new number needs a token
# in ui_style.h (or replaces one that went away). literals.json holds the counts; --record lowers them.
lit_file=Path(__file__).with_name('literals.json')
stored=json.loads(lit_file.read_text()) if lit_file.exists() else None
if '--record' in sys.argv:
 lit_file.write_text(json.dumps(literals if stored is None else {k:min(v,stored.get(k,v)) for k,v in literals.items()},indent=2,sort_keys=True)+'\n')
 stored=json.loads(lit_file.read_text())
for k,v in sorted(literals.items()):
 if v>stored.get(k,0):errors.append(k+': %d numeric literals, %d allowed; add a style token in ui_style.h'%(v,stored.get(k,0)))
manifest=Path(__file__).with_name('surfaces.json')
if '--record' in sys.argv:manifest.write_text(json.dumps(reviewed,indent=2,sort_keys=True)+'\n')
if reviewed!=json.loads(manifest.read_text()):errors.append('Reviewed game/backdrop exceptions changed; inspect and record intentional artwork changes')
contracts={'gba_settings_ui':'ui_list_draw','settings_ui':'r15_draw_settings_screen','browser':'r15_bar_card_draw_cb','savestates':'ui_list_draw','bb_pause':'ui_dialog_draw','emu':'bb_pause_present_card'}   # PS1 draws its pause card through the shared one
for module,call in contracts.items():
 p=next(c for c in component_paths if c.stem==module)
 if call+'(' not in p.read_text():errors.append(module+': missing '+call)
settings=(root/'app/settings/settings_ui.c').read_text()
for fn in ('system_rows','descriptor_rows'):
 body=re.search(r'static void '+fn+r'\([^)]*\)\s*\{(.*?)\n\}',settings,re.S)
 if not body or 'section_row(s,' not in body[1]:errors.append(fn+': use the shared settings sections')
# Descriptor systems expose the same two Options actions. The settings
# model test also exercises visibility and confirmation in each scope.
def options_contract(code):
 rows=re.findall(r'\{\s*\.key\s*=\s*"([^"]+)"([^{}]*)\}',code)
 for key,label,cat in [('buttons','Button mappings','CONTROLS'),('cheats','Cheats','CHEATS')]:
  if not any(k==key and '"'+label+'"' in row and 'BB_SET_ACTION' in row and
             'BB_CAT_'+cat in row for k,row in rows):return False
 return ('bb_menu_cheats_ui(' in code and 'bb_options_action(' in code and
         re.search(r'if\s*\(\w+\s*==\s*SETTING_BUTTONS\)\s*\{?\s*bb_options_action\([^;]*,true\)',code))
for sid in ('gb','nes'):
 code=(root/'systems'/sid/('sys_'+sid+'.c')).read_text()
 if re.search(r'\.(?:key|label)\s*=\s*"audio"',code,re.I):errors.append(sid+': game sound uses the volume slider')
 if not options_contract(code):errors.append(sid+': missing shared Options actions or mappings reset')
 for token in ('"Cheats"','"Button mappings"','bb_menu_cheats_ui(', 'NULL,true);'):
  if options_contract(code.replace(token,'')):errors.append(sid+': Options guard missed removal of '+token)
for need in ('s->ops_system->setting_clear','category!=BB_CAT_CHEATS','sys->setting_clear(i)',
             'ui_confirm_destructive_action(name,text,"A  Reset"','const bool running=state_ptr && state_ptr->context.running','bb_controls_ui(bindings,running)'):
 if need not in settings:errors.append('shared Options and Reset missing '+need)
# GBA's pinned draw_prepare still calls the public adapter. Check the complete
# path, including the adapter body, independently of the recorded surfaces.
def progress_calls(code,name):
 body=re.search(r'\bvoid\s+'+name+r'\s*\([^)]*\)\s*\{([^{}]*)\}',code)
 return re.findall(r'\b(\w+)\s*\(',body[1]) if body else []
# Only two system-owned callbacks still have permission to call the old
# adapter. The PS library scan is outside Play. GBA's pinned fallback is
# reachable only when there is no active foreground launch.
# Exact existing screens only, including the one legacy GBA fallback.
present_sites={
 'gba/gba.c':['video_present_vsync(false,draw_settings_help,draw_gba_settings,NULL)',
              'video_present_vsync(false,ui_menu_top,draw_prepare,NULL)'],
 'ps1/emu.c':['ui_page_present(false,menu_draw_top,menu_draw_bottom,m)'],
 'ps1/library.c':['ui_page_present(false,NULL,draw_index_progress,NULL)']*2,
 'ps1/older_picker.inc':['ui_page_present(true,draw_top,draw_bottom,b)'],
 'ps1/savestates.c':['ui_page_present(false,draw_top,draw_bottom,&b)',
                     'ui_page_present(false,resume_top,resume_bottom,&r)'],
}
def check_launch(path,code):
 if not path.is_relative_to(root/'systems'):return
 allowed=present_sites.get(str(path.relative_to(root/'systems')),[]).copy()
 for site in re.findall(r'\b(?:video_present_vsync|ui_page_present)\s*\([^;]*?\)',code):
  call=re.sub(r'\s+','',site)
  if call not in allowed:return 'system-owned presentation during launch: '+call
  allowed.remove(call)
 if path==root/'systems/ps1/components/library.inc':
  code=re.sub(r'\bvoid\s+draw_index_progress\s*\([^)]*\)\s*\{[\s\S]*?\n\}', '',code)
 if path==root/'systems/gba/components/gba.inc':
  code=re.sub(r'\bvoid\s+draw_prepare\s*\([^)]*\)\s*\{[^{}]*\}', '',code)
 if path==root/'systems/gba/gba_launch_progress.c':
  if not re.search(r'if\s*\(bb_loading_active\(\)\)\s*\{[^{}]*bb_loading_report\([^;]+;\s*return true;\s*\}\s*#endif\s*return to\(',code):
   return 'GBA must report before its pinned fallback'
 if re.search(r'\b(?:ui_progress_draw|r15_draw_progress_screen|ui_menu_read_frame|bb_launch_wait_frame|ui_progress_card_draw)\s*\(',code):
  return 'launch waits belong to bb_loading_report or bb_loading_tick'

def check_progress(path,code):
 launch_error=check_launch(path,code)
 if launch_error:return launch_error
 if path==root/'systems/gba/components/gba.inc':
  draws=[c for c in progress_calls(code,'draw_prepare') if c not in ('ui_begin','snprintf','sizeof')]
  if draws not in (['ui_progress_draw'],['r15_draw_progress_screen']):
   return 'GBA preparation must use the shared progress screen'
 if path==src/'ui.c':
  if progress_calls(code,'ui_progress_draw')!=['r15_draw_progress_screen']:
   return 'bottom progress must delegate to the shared card'
  code=re.sub(r'static\s+void\s+ui_progress_body\s*\(', '',code)
 # The upper screens keep their own companion. Never exempt their bottom siblings.
 top={src/'ui.c':'ui_progress_card_draw',src/'launch_wait_ui.c':'wait_top',
      src/'components/update.inc':'update_progress_top'}.get(path)
 if top:
  code=re.sub(r'\bvoid\s+'+top+r'\s*\([^)]*\)\s*\{[^{}]*\}', '',code)
 if re.search(r'\b(?:ui_progress_body|ui_room_card_progress|ui_progress_card_draw)\s*\(',code):
  return 'legacy progress drawing outside a top-screen callback'
progress_sources=set(sources('.c')+component_paths+sources('.inc'))
for folder in ('overlays','modules/resident','app','platform/3ds'):
 progress_sources.update(p for p in (root/folder).rglob('*') if p.suffix in ('.c','.inc'))
for p in sorted(progress_sources):
 reason=check_progress(p,clean(p.read_text()))
 if reason:errors.append(str(p.relative_to(root))+': '+reason)
# Both cartridge cores use this same start sequence in both profiles.
retro=(root/'systems/common/retro_ctr.c').read_text().split(' MEMORY_BEGIN();')[-1]
for step in ('bb_loading_tick(false)','load_content(', 'prepare_progress(',
             'bb_loading_report(340,','bb_retro_open(','bb_loading_report(610,','settle_progress(',
             'bb_loading_tick(false)','save_begin(','bb_pause_prompt(','bb_loading_report(920,',
             'bb_save_state(','dev_game_started('):
 if step not in retro:
  errors.append('shared Game Boy and NES start missing or reordered '+step)
  break
 retro=retro.split(step,1)[1]
for route in ('gba/gba.c','ps1/emu.c','common/retro_ctr.c','gb/gb_blob.c','nes/nes_blob.c'):
 p=root/'systems'/route
 for api in ('video_present_vsync','ui_page_present'):
  if not check_launch(p,clean(p.read_text())+api+'(false,ui_menu_top,my_draw,NULL);'):
   errors.append(route+': private wait mutation escaped the guard')
# Controls and in-game Settings draw the framed Pause scene in top() (bb_pause_scene_top).
# Passing show_game=true makes video_present_screens draw the full-size PlayStation frame at
# z=0.5f before ui_pause_scene (wall/bezel/glass at z=0.1..0.4f), leaving an oversized second
# copy behind the CRT.
cdp_clean=clean((src/'controls_diagram_port.c').read_text())
cdp_presents=[re.sub(r'\s+','',m) for m in re.findall(r'\bui_page_present\s*\([^;]*?\)',cdp_clean)]
if cdp_presents!=['ui_page_present(false,top,bottom,&f)']:
 errors.append('controls_diagram_port.c: must call ui_page_present(false,top,bottom,&f), got '+str(cdp_presents))
set_clean=clean((root/'app/settings/settings_ui.c').read_text())
set_presents=[re.sub(r'\s+','',m) for m in re.findall(r'\bui_page_present\s*\([^;]*?\)',set_clean)]
if set_presents!=['ui_page_present(false,draw_top,draw_bottom,s)','ui_page_present(false,draw_top,draw_bottom,s)']:
 errors.append('settings_ui.c: all ui_page_present calls must pass show_game=false, got '+str(set_presents))
q_clean=clean((src/'ui_questions.c').read_text())
q_presents=[re.sub(r'\s+','',m) for m in re.findall(r'\bui_page_present\s*\([^;]*?\)',q_clean)]
if q_presents!=['ui_page_present(false,ui_menu_top,pick_draw,&p)','ui_page_present(false,show_game?confirm_top:ui_menu_top,confirm_draw,&c)','ui_page_present(false,ui_menu_top,pick_n_draw,&p)']:
 errors.append('ui_questions.c: all ui_page_present calls must pass show_game=false and route show_game through confirm_top, got '+str(q_presents))
if not re.search(r'static\s+void\s+confirm_top\s*\(\s*void\s*\*[^)]*\)\s*\{[^{}]*if\s*\(\s*!\s*bb_pause_scene_top\s*\(\s*NULL\s*\)\s*\)\s*ui_menu_top\s*\(\s*NULL\s*\)\s*;',q_clean):
 errors.append('ui_questions.c: confirm_top must call bb_pause_scene_top(NULL) and fall back to ui_menu_top(NULL)')
# A first Play makes its save folder behind the shared loading card on every cartridge system (the launch wait).
for route in ('gba/gba_saveid_folders.inc','nes/nes_progress.c','gb/sys_gb.c'):
 code=re.sub(r'\s+','',clean((root/'systems'/route).read_text()))
 if not re.search(r'(?:if\(create&&!batch\))?\w+\.spec\.launch_publish=bbm_publish_empty_wait;',code):
  errors.append(route+': a first Play must make its save folder through bbm_publish_empty_wait')
# One name per thing (owner 2026-12-19): a postcard place is "postcard N" in every look, "slot" only names a Save Slot.
# The check reads the real sources: the Pause row, the board questions, the Room wall card, the notices and the Setup label.
def postcard_words(r):
 bad=[]
 pause=(r/'app/ui/bb_pause.c').read_text()
 for m in re.finditer(r'snprintf\(save_text,sizeof\(save_text\),"([^"]*)"',pause):
  if re.search(r'(?i)\bslot\b|\bstate\b|%s',m[1]):bad.append('bb_pause.c: the postcard row says '+repr(m[1]))
 board=(r/'app/ui/components/postcards.inc').read_text()
 for m in re.finditer(r'"((?:Toss|Save over) [^"]*)"',board):
  if not re.match(r'(?:Toss|Save over) postcard %d\?',m[1]):bad.append('postcards.inc: question says '+repr(m[1]))
 walls=re.findall(r'snprintf\(what, sizeof\(what\), "([^"]*)"',(r/'app/ui/room_board.c').read_text())
 if len(walls)<2:bad.append('room_board.c: the wall card labels were not read')
 for w in walls:
  if re.search(r'(?i)slot|state',w):bad.append('room_board.c: the wall card label says '+repr(w))
 terms=(r/'include/breadbox/ui_terms.h').read_text()
 body=terms[terms.index('ui_terms[UI_TERM_COUNT][2]'):terms.index('static PSX3D_COLD')]
 cells=re.findall(r'\{([^{},]+),([^{},]+)\}',body)
 if len(cells)<8:bad.append('ui_terms.h: the term table was not read')
 for left,right in cells:
  if left.strip()!=right.strip():bad.append('ui_terms.h: the two columns differ: '+left.strip()+' | '+right.strip())
 move=(r/'app/services/bb_move.c').read_text()
 lab=re.search(r'labels\[BB_PLAN_KIND_COUNT\]\s*=\s*\{(.*?)\};',move,re.S)
 if not lab or '"state"' in lab[1]:bad.append('bb_move.c: a Setup label still says "state"')
 return bad
errors+=postcard_words(root)
if errors:sys.exit('\n'.join(errors))
print('UI boundary PASS: controllers contain no raw drawing; components add no numeric literals; reviewed game/backdrop exceptions unchanged')
