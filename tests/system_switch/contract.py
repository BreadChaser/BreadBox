#!/usr/bin/env python3
"""System switches release everything: the source contracts the Old 3DS
cross-system memory fix rests on (the PS1 state-load-after-GBA regression)."""
from pathlib import Path
import json,re,sys
root=Path(__file__).resolve().parents[2]
def text(p):return (root/p).read_text()
errors=[]
ps1=text('systems/ps1/sys_ps1.c')
run=re.search(r'static ADAPTER bb_run_result run\(.*?\n\}',ps1,re.S)[0]
launch=re.search(r'bool run_launch\(.*?\n\}',ps1,re.S)
if not launch or 'emu_run_game(' not in launch[0] or not re.search(r'\brun_launch\(.*?\bcards_end\(\);',run,re.S):
 errors.append('PS1 run(): cards_end() after the game, or its card shadows stay mid-heap')
gba=text('systems/gba/gba.c');tear=gba[gba.index('phase=teardown begin'):]
if not tear.index('C3D_TexDelete(&texture)')<tear.index('gpsp_retro_unload_game()'):errors.append('GBA teardown: linear textures before the cartridge cache')
main=text('app/ui/main.c')
startup=main[main.index('int main(int argc'):]
read_content=re.search(r'void startup_read_content\(.*?\n\}',main,re.S)
recovery=re.search(r'bool recover_settings_boot\(.*?\n\}',main,re.S)
content_done=re.search(r'if \(!startup_wait\(startup_read_content,&content\)\) \{\s*bb_platform_exit_terminal\(\);\s*return 1;\s*\}',startup)
if (not read_content or 'playlog_init();' not in read_content[0] or not content_done or
    not recovery or 'start_library_index();' not in recovery[0] or
    not content_done.end() < startup.find('start_library_index();') < startup.find('recover_settings_boot(')):
 errors.append('playlog tables must be made before starting the library index')
gba=text('systems/gba/gba_library.c')
ps1=text('systems/ps1/library.c')
boxart=text('modules/resident/boxart.c')
if (not re.search(r'static bb_names \*names BB_LATE_BSS;',gba)
        or not re.search(r'if\s*\(!names\)\s*names\s*=\s*calloc\(1,\s*sizeof \*names\)',gba)
        or not re.search(r'static bb_names_pair \*names BB_LATE_BSS;',ps1)
        or not re.search(r'if\s*\(!names\)\s*names\s*=\s*calloc\(1,\s*sizeof \*names\)',ps1)
        or not re.search(r'static bb_names \*miss_names,\s*\*own_names;',boxart)
        or 'bool mod_boxart_lists_boot(void)' not in boxart
        or not re.search(r'miss_names\s*=\s*boot_alloc\(sizeof \*miss_names\)',boxart)
        or not re.search(r'own_names\s*=\s*boot_alloc\(sizeof \*own_names\)',boxart)):
 errors.append('library and boxart name descriptors must be allocated on the boot heap')
budget=json.loads(text('tools/layout/gap-budget.d/boxart-strings-off-heap.json'))
if budget.get('shipping',{}).get('late_bss', 999) > 16:
 errors.append('boxart name descriptors must keep the late-BSS draw at 16 bytes or less')
mk=text('build/3ds/Makefile')
if not re.search(r'ifneq \(\$\(CORE_SYSTEMS\),\)\nLDFLAGS \+= -Wl,--wrap=retro_init,--wrap=retro_deinit\n(#.*\n)*LDFLAGS \+= -Wl,--wrap=malloc,--wrap=free,--wrap=calloc,--wrap=realloc',mk):errors.append('BreadBox link must route tiny blocks to the small pool')
plat=text('platform/3ds/bb_launch_budget.c')+text('platform/3ds/bb_platform.c')
for where in ('menu released, system starting','system ended'):
 if where not in plat:errors.append('switch memory log missing: '+where)
if errors:sys.exit('\n'.join(errors))
print('System switch contracts: PS1 cards freed at game end, GBA linear before cache, playlog at start, small pool linked, switch memory logged PASS')
