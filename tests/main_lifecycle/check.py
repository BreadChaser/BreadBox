#!/usr/bin/env python3
"""Execute the production main menu loop with nested picker/scan close returns.
The actual loop is extracted so missing outer guards cannot be hidden by a fake driver.
GPU setup is represented by Home/library entry counters, not actual GPU submission.
"""
from pathlib import Path
import os, subprocess, tempfile
root=Path(__file__).resolve().parents[2]
s=(root/'app/ui/main.c').read_text()
a=s.index('#define MAIN_STOP()'); b=s.index('\n    if(bb_update_committed())',a)
loop=s[a:b]
open_at=s.index('static BB_MENU_CODE bool open_collection(void)')
open_collection=s[open_at:s.index('\n}',open_at)+2].replace('BB_MENU_CODE ', '')+'\n'
launch_at=s.index('static void start_card_game(')
launch=s[launch_at:s.index('\n}',launch_at)+2]+'\n'
run_at=s.index('static bool start_game(')
run_game=s[run_at:s.index('\n}',run_at)+2].replace('static bool start_game(', 'static bool production_start_game(')+'\n'
prefix=r'''
#undef BB_NEW_GAME_FOLDERS
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#define PATH_LEN 512
#define APP_NAME "BreadBox"
enum { HOME_QUIT, HOME_AGAIN, HOME_FOLDERS, HOME_LIBRARY, HOME_PLAY };
typedef struct { char title[64],cover_key[64]; } game_t;
typedef struct { bool resume; char save[512],title[512]; } home_launch_t;
static struct {char games_dir[512],last_title[64];} g_cfg;
static char sw_game[64],launch_error[384];
static int wakes;
#define bottom_dim_resume_for(reason) (wakes++)
static int scenario, entries, reloads, browsers, scans, launches, errors;
static bool closed, gpu, new_catalog;
static const char new_root[] = "sdmc:/new-games";
static const char new_game[] = "sdmc:/new-games/game.gba";
static int startup_mode;
static bool startup_menu_running(void){return !closed && gpu;}
static bool bb_setup_tick(void){assert(!closed&&gpu);return scenario==17 || (scenario==18 && !entries);}
static bool aptShouldClose(void){return closed;}
static void dev_tick(bool b){(void)b;}
static bool dev_exiting(void){return false;}
static bool dev_next_game(char *p,char *s,char *t){(void)p;(void)s;(void)t;return false;}
static void dev_local_game(void){}
static bool dev_remote_game(void){return false;}
static bool dev_transition(void){return false;}
/* The main loop enters the real launch controller. These devices report
 * the destination, including whether the ordinary Continue prompt opens. */
typedef struct { int card; char path[PATH_LEN]; } bb_postcard_launch;
typedef struct { int unused; } bb_entry;
typedef struct { const char *path,*save_name,*title; int slot,stereo,id; bool remote,resume;
 const bb_postcard_launch *postcard; } bb_launch;
typedef enum { BB_RUN_QUIT, BB_RUN_FAILED } bb_run_result;
typedef struct {
 bool (*identify)(const char *,bb_entry *,int *,char *,size_t);
 bb_run_result (*run)(const bb_launch *,char *,size_t);
 int models;
 const void *save;
} bb_system_t;
enum { BB_SLOT_NONE=-1, BB_MODEL_NEW=1, BB_MODEL_OLD=2, PAGE_REVEAL_COLLECTION };
#define UI_NEW_3DS_REQUIRED "New 3DS required"
static const char forwarder_missing[]="File missing";
static const char picked_game[]="sdmc:/games/first.chd", other_ps1[]="sdmc:/games/second.chd", other_gba[]="sdmc:/games/other.gba";
static bool g_new3ds=true;
static int bb_remote_slot,bb_remote_stereo,ordinary_continue;
static bb_postcard_launch *pick;
static const bb_postcard_launch *scoped;
static void bb_card_postcards_clear(void){scoped=NULL;free(pick);pick=NULL;}
static void bb_card_postcards_scope(const bb_postcard_launch *p){scoped=p;}
static const bb_postcard_launch *bb_card_postcards_request(const char *path)
{return pick && !strcmp(path,pick->path)?pick:NULL;}
static bb_run_result runner(const bb_launch *l,char *error,size_t cap)
{
 if(!launches){assert(l->postcard && l->postcard==scoped && l->postcard->card==1 && !strcmp(l->path,picked_game));}
 else {assert(!l->postcard && !scoped && !l->resume);ordinary_continue++;}
 ++launches;
 if(scenario==22 && launches==1){snprintf(error,cap,"postcard refused");return BB_RUN_FAILED;}
 return BB_RUN_QUIT;
}
static const bb_system_t ps1={.run=runner,.models=3},gba={.run=runner,.models=3};
static const bb_system_t *bb_system_probe_path(const char *path,bb_entry *e){(void)e;return strstr(path,".gba")?&gba:&ps1;}
static void bb_loading_begin(const char *t,const char *p){(void)t;(void)p;}
static void bb_loading_tick(bool cancel){assert(!cancel);}
static void bb_loading_end(void){}
static bool bb_launch_drain(const char *p){return p!=NULL;}
static const char *bb_launch_wait_error(void){return NULL;}
static void bb_launch_cancel_prepared(void){}
static void dev_game_ended(bool ok){assert(!ok);}
static void bb_index_start(const char *p,bool force){(void)p;(void)force;assert(0);}
static bool bb_session_begin(const bb_system_t *system,const bb_launch *l){assert(system && l);return true;}
static void bb_system_resume(const char *p,bool yes){(void)p;(void)yes;assert(0);}
static void bb_pause_quit_clear(void){}
static bool bb_continue_went_back_take(void){return false;}
static void breadbox_played_system(const bb_system_t *s,const char *p){assert(s && p);}
static bool bb_exit_abandoned(void){return false;}
static bool video_gpu_accepting(void){return true;}
static bool bb_pause_last_picture(const char *p){(void)p;return false;}
static void bb_last_picture_from_screen(const char *p){(void)p;assert(0);}
static void bb_session_end(void){}
static void ui_page_navigate(int p){assert(p==PAGE_REVEAL_COLLECTION);}
static void room_walls_game_ended(const bb_system_t *s,const char *p,const char *t){assert(s && p);(void)t;}
static bool production_start_game(const char *,const char *,const char *,bool);
static bool start_game(const char *p,const char *s,const char *t,bool r){(void)r;
 if(scenario>=19)return production_start_game(p,s,t,r);
 assert(!closed&&gpu && scenario>=10 && !s && !t);
 assert(!strcmp(p,scenario>=13?new_game:"sdmc:/games/folder/corrupt.chd"));
 launches++;
 return scenario>=13;   /* the game ran and the player quit back to BreadBox */
}
static void show_error(const char *s){(void)s;assert(!closed&&gpu);errors++;}
static int library_count(void){return 0;}
static const game_t *library_get(int i){(void)i;return NULL;}
static bool library_launch_path(const game_t *g,char *p,size_t n){(void)g;(void)p;(void)n;return false;}
#define log_printf(...) ((void)0)
#define strcasestr(a,b) strstr(a,b)
static void bb_index_poll(bool r){(void)r;assert(!closed&&gpu);}
static int bb_system_total(void){return scenario==16?637:scenario==18?1:new_catalog || (scenario==14 && !launches);}
static const char *bb_index_collection_root(const char *fallback)
{return scenario==16?"sdmc:/active-games":fallback;}
static bool bb_index_busy(void){return scenario==16 && startup_mode==1;}
static bool bb_index_complete(void){return scenario==16 && startup_mode!=1;}
static void ui_swap_enter(void){assert(scenario==16);}
static bool bb_games_dir_gone;
static void end_nested(void){if(scenario>=8)gpu=false;else closed=true;}
static bool library_load(const char *r,bool b){
 assert(!closed&&gpu);reloads++;
 if(scenario>=13){
  assert(launches==1 && !b && !strcmp(r,new_root));
  new_catalog=true;bb_games_dir_gone=false;
  return true;
 }
 end_nested();return scenario%2==0;
}
static int home_run(bool l,char *p,size_t n,home_launch_t *h){memset(h,0,sizeof(*h));assert(!closed&&gpu);assert(++entries<3);if(scenario==17){assert(!l);closed=true;return HOME_QUIT;}
 if(scenario==18){assert(!l);snprintf(p,n,"%s",new_game);return 9;}
 if(scenario>=19){
  assert(l && !launches && !pick);
  pick=malloc(sizeof(*pick));assert(pick);
  *pick=(bb_postcard_launch){.card=1};
  strcpy(pick->path,picked_game);snprintf(p,n,"%s",picked_game);
  return HOME_PLAY;  /* Home's Collection just accepted Postcard 2. */
 }
 return scenario==0||scenario==1||scenario==8||scenario==10||scenario==13?HOME_FOLDERS:HOME_LIBRARY;}
static bool browser_run(char *p,size_t n){(void)p;(void)n;assert(!closed&&gpu);browsers++;
 if(scenario<10){end_nested();return scenario%2==0;}
 if(scenario>=13){
  assert(browsers==1);
  strcpy(g_cfg.games_dir,new_root);
  snprintf(p,n,"%s",new_game);
  return true;
 }
 if(browsers==1){snprintf(p,n,"sdmc:/games/folder/corrupt.chd");return true;}
 assert(browsers==2 && launches==1 && errors==1 && !reloads);
 assert(!strcmp(p,"sdmc:/games/folder/corrupt.chd"));
 end_nested();return false;}
/* main.c's launch macros without per-game folders (no Save Slots: no slot travels with a launch) */
#define START_GAME_SLOT(path,save_name,title,resume,slot) start_game(path,save_name,title,resume)
static const unsigned card_slot=0;
#define SYSTEMS_RUN(path,cap) breadbox_systems_run(path,cap)
static int breadbox_systems_run(char *p,size_t n){
 (void)p;(void)n;assert(!closed&&gpu);scans++;
 if(scenario==16){assert(!reloads && bb_system_total()==637);closed=true;return 0;}
 if(scenario==18){assert(launches==1);closed=true;return 0;}
 if(scenario>=19){
  assert(!pick && !scoped);
  if(launches==2){closed=true;return 0;}
  assert(launches==1);
  snprintf(p,n,"%s",scenario==20?other_ps1:scenario==21?other_gba:picked_game);
  return 1;  /* The newly pulled card chose ordinary Continue. */
 }
 if(scenario>=13){
  if(scenario==14 && !launches)return 2;
  assert(launches==1 && reloads==1 && new_catalog);
  closed=true;return 0;
 }
 if(scenario==2||scenario==3||scenario==9||scenario==11)return 2;
 end_nested();return 4;
}
static int home_empty_library_run(void){assert(!closed&&gpu && (scenario<13 || !launches));scans++;if(scenario<10)end_nested();return scenario<10 && scenario%2==0?3:2;}
static bool bb_update_committed(void){return false;}
'''
main_setup='static void run(void){char path[PATH_LEN]; const char *autostart=scenario==17?new_game:NULL; bool use_library=scenario>=19||scenario<4||scenario==8||scenario==9||scenario==11||scenario==14;\n'
suffix=r'''
}
int main(int argc,char **argv){assert(argc==2);startup_mode=atoi(argv[1]);for(scenario=0;scenario<23;scenario++){
 ordinary_continue=0;closed=false;gpu=true;new_catalog=false;bb_games_dir_gone=scenario==13||scenario==15;entries=reloads=browsers=scans=launches=errors=0;
 // Enter either Home, the populated library, or first-run empty UI directly.
 strcpy(g_cfg.games_dir,scenario==4||scenario==5||scenario==6||scenario==7||scenario==12||scenario==13||scenario==15?"":"sdmc:/games");
 wakes=0;run();assert(wakes==1 && (closed||!gpu));
 if(scenario>=19)assert(entries==1 && scans==2 && launches==2 && ordinary_continue==1 && errors==(scenario==22));
 else if(scenario==17)assert(entries==1 && !scans && !launches && !browsers);
 else if(scenario==16)assert(entries==1 && scans==1 && !reloads);
 else if(scenario==18)assert(entries==1 && launches==1 && scans==1 && !reloads);
 else if(scenario>=13)assert(browsers==1 && !errors && launches==1 && reloads==1 && new_catalog);
 else if(scenario>=10)assert(browsers==2 && errors==1);
 }puts("main picker/scan close chain: PASS");}
'''
# Starting at Home is production's default. For remaining cases enter the library/empty branch.
loop=loop.replace('bool at_home = true;', 'bool at_home = scenario==0||scenario==1||scenario==8||scenario==10||scenario==13||scenario==16||scenario>=19;')
# Automatic migration lifecycle and worker ownership execute in tests/psx3d_import/ui.c.
startup=(root/'app/ui/main.c').read_text()
assert startup.count('breadbox_import_init();')==1
assert startup.index('breadbox_import_init();')<startup.index('playlog_init();')
assert startup.index('breadbox_import_init();')<startup.index('covers_init();')
assert startup.count('ui_postcard_failure_restore();')==1
assert startup.index('ui_postcard_failure_restore();')<startup.index('startup_picture();')
with tempfile.TemporaryDirectory(prefix='main-lifecycle-') as d:
 p=Path(d);(p/'check.c').write_text(prefix+run_game+open_collection+launch+main_setup+loop+suffix)
 subprocess.run([os.environ.get('CC','cc'),'-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-g',str(p/'check.c'),'-o',str(p/'check')],check=True)
 for mode in ('0','1','2'):subprocess.run([str(p/'check'),mode],check=True)

# Execute the actual successful-update exit branch, with an ordered allowlist of
# services. An added asset/font/config call has no fake and fails compilation.
# Each step is bounded and journaled; at the first one that times out no further step runs
# (nothing the leftover thread can reach is freed: a live reader keeps ROMFS mounted), the
# handoff is unclean and the process ends through bb_platform_exit_terminal.
a=s.index('    if(bb_update_committed()) {')
# Find the block's matching brace; every following statement belongs to normal exit.
b=s.index('{',a)+1;depth=1
while depth:
 if s[b]=='{':depth+=1
 elif s[b]=='}':depth-=1
 b+=1
committed_end=b
branch=s[a:b]
import itertools
# Every step can time out (0) or finish (1); (installer, covers, network, reads, audio, gpu).
cases=[(1,1,1,1,1,1)]+[tuple(int(i!=k) for i in range(6)) for k in range(6)]
with tempfile.TemporaryDirectory(prefix='update-shutdown-') as d:
 p=Path(d)
 (p/'check.c').write_text(r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
typedef uint64_t u64;
#define BB_UPDATE_JOIN_NS 5000000000ULL
enum {BB_UP_INSTALLER_JOIN=10,BB_UP_COVERS_EXIT,BB_UP_DEVNET_EXIT,BB_UP_ROMFS_EXIT,BB_UP_CHAINLOAD,BB_UP_HOME_RETURN,BB_UP_AUDIO_EXIT=18,BB_UP_GPU_EXIT};
static int ok[6],may_relaunch;static char calls[512];
static void call(const char *s){strcat(calls,s);strcat(calls," ");}
static void bb_platform_exit_terminal(void){call("terminal");}
static bool bb_update_committed(void){return true;}
static bool bb_update_shutdown_timeout(uint64_t t){assert(t==BB_UPDATE_JOIN_NS);call("installer");return ok[0];}
static bool covers_network_exit(u64 t){assert(t==BB_UPDATE_JOIN_NS);call("covers");return ok[1];}
static bool dev_shutdown_timeout(uint64_t t){assert(t==BB_UPDATE_JOIN_NS);call("devnet");return ok[2];}
static bool uisound_stop_reads(u64 t){assert(t==BB_UPDATE_JOIN_NS);call("reads");return ok[3];}
static void uisound_exit(void){}
static void gfxExit(void){}
typedef struct { void (*fn)(void); } exit_step_t;
static const exit_step_t exit_audio={uisound_exit},exit_gpu={gfxExit};
static bool exit_step(const exit_step_t *step,u64 t){assert(t==BB_UPDATE_JOIN_NS);
 if(step==&exit_audio){call("sound");return ok[4];}
 assert(step==&exit_gpu);call("gfx");return ok[5];}
static void romfsExit(void){call("romfs");}
static void aptClearChainloader(void){call("clear");}
static void bb_update_record(unsigned p,uint32_t r){char s[32];sprintf(s,"%u=%u",p,(unsigned)r);call(s);}
static bool bb_update_handoff(bool clean){call(clean?"handoff-clean":"handoff-unclean");return clean && may_relaunch;}
static int shutdown_path(void){
"""+branch+r"""
return 1;
}
int main(int argc,char **argv){
 assert(argc==9);for(int i=0;i<6;i++)ok[i]=atoi(argv[i+1]);may_relaunch=atoi(argv[7]);
 assert(shutdown_path()==0);
 if(strcmp(calls,argv[8])){fprintf(stderr,"got  %s\nwant %s\n",calls,argv[8]);return 1;}
 return 0;}
""")
 subprocess.run([os.environ.get('CC','cc'),'-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-g',str(p/'check.c'),'-o',str(p/'check')],check=True)
 for (inst,cov,net,reads,audio,gpu),may in itertools.product(cases,(1,0)):
  want=f"installer 10={inst} ";clean=inst
  if clean:want+=f"covers 11={cov} ";clean=cov
  if clean:want+=f"devnet 12={net} ";clean=net
  if clean:
   want+="reads "+("sound " if reads else "");clean=int(bool(reads and audio));want+=f"18={clean} "
  if clean:want+="romfs 13=1 "
  want+=f"handoff-{'clean' if clean else 'unclean'} "
  relaunch=clean and may
  if clean:
   want+=f"gfx 19={gpu} "
   if relaunch and not gpu:want+="clear 15=0 "
   clean=gpu
  if not clean:want+="terminal "
  subprocess.run([str(p/'check'),*map(str,(inst,cov,net,reads,audio,gpu,may)),want],check=True)
print('update exit: first timed-out step stops the teardown, HOME, bb_platform_exit_terminal (14 combinations) PASS')

def extract(path,start,end):
    t=(root/path).read_text();a=t.index(start);return t[a:t.index(end,a)]

# S2: the real exit_step / exit_step_main under a scheduling fake. The audio helper's entry is
# delayed past its join timeout, the GPU helper then runs, then the first one is let in. Each
# helper must run the step it was given (a shared pointer gave audio=0, gfx=2).
step_src=extract('app/ui/main.c','typedef struct { void (*fn)(void); } exit_step_t;','static void start_library_index(void)')
assert 'exit_step_fn' not in s
with tempfile.TemporaryDirectory(prefix='exit-step-') as d:
 p=Path(d)
 (p/'step.c').write_text(r'''
#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
typedef uint64_t u64;typedef int32_t s32;
#define PSX3D_COLD
#define BB_MENU_CODE
#define BB_MENU_CONST
#define CUR_THREAD_HANDLE 0
struct Thread_tag{pthread_t t;void (*fn)(void *);void *arg;bool delayed;volatile int done;};
typedef struct Thread_tag *Thread;
static volatile int audio,gfx,delay_next,gate;static Thread created[4];static int created_n;
static void uisound_exit(void){__atomic_add_fetch(&audio,1,__ATOMIC_SEQ_CST);}
static void gfxExit(void){__atomic_add_fetch(&gfx,1,__ATOMIC_SEQ_CST);}
static int romfsExit(void){return 0;}
static void dev_shutdown(void){}
static void log_close(void){}
static void svcGetThreadPriority(s32 *p,int h){(void)h;*p=0x30;}
static void *entry(void *v){Thread t=v;if(t->delayed)while(!__atomic_load_n(&gate,__ATOMIC_ACQUIRE))usleep(1000);
 t->fn(t->arg);__atomic_store_n(&t->done,1,__ATOMIC_RELEASE);return NULL;}
static Thread threadCreate(void (*fn)(void *),void *arg,size_t stack,int prio,int core,bool detached)
{(void)stack;(void)prio;(void)core;assert(!detached);Thread t=calloc(1,sizeof(*t));t->fn=fn;t->arg=arg;t->delayed=delay_next;delay_next=0;created[created_n++]=t;
 assert(!pthread_create(&t->t,NULL,entry,t));return t;}
static int threadJoin(Thread t,u64 timeout){assert(timeout==5000000000ULL);
 for(int i=0;i<200;i++){if(__atomic_load_n(&t->done,__ATOMIC_ACQUIRE))return 0;usleep(1000);}return 0x09401BFE;} /* timeout: not R_FAILED */
static void threadFree(Thread t){pthread_join(t->t,NULL);free(t);}
'''+step_src+r'''
int main(void){
 delay_next=1;
 assert(!exit_step(&exit_audio,5000000000ULL));   /* the helper has not even started */
 assert(exit_step(&exit_gpu,5000000000ULL));
 assert(audio==0 && gfx==1);
 __atomic_store_n(&gate,1,__ATOMIC_RELEASE);
 for(int i=0;i<2000 && !audio;i++)usleep(1000);
 printf("audio=%d gfx=%d\n",audio,gfx);
 assert(audio==1 && gfx==1);
 threadFree(created[0]);   /* production keeps a timed-out helper for the kernel to end */
 return 0;}
''')
 subprocess.run([os.environ.get('CC','cc'),'-std=gnu11','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-variable','-fsanitize=address,undefined','-g',str(p/'step.c'),'-o',str(p/'step'),'-pthread'],check=True)
 subprocess.run([str(p/'step')],check=True)
print('S2: each exit helper runs its own step after a delayed entry (audio=1, gfx=1) PASS')

# The real bb_platform_exit_terminal: CIA ends the process the way libctru 2.7.0's exit ends last
# (APT_PrepareToCloseApplication, APT_CloseApplication, svcExitProcess) with nothing in
# between after asking the listener to retire. An active socket call can outlive the request.
# A 3dsx returns to its loader.
term_src=extract('app/ui/main.c','BB_MENU_CODE void bb_platform_exit_terminal(void)','// A teardown that libctru cannot bound')
body=term_src.replace('svcExitProcess()','')
for banned in ('free(','Exit()','romfs','gfx','ndsp','threadJoin','__ctru_heap','aptExit','aptClearChainloader','aptSetChainloader'):
 assert banned not in body,banned
with tempfile.TemporaryDirectory(prefix='exit-terminal-') as d:
 p=Path(d)
 (p/'term.c').write_text(r'''
#include <assert.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#define BB_MENU_CODE
typedef uint32_t Handle;
static char calls[256];static jmp_buf ended;static bool homebrew,exit_log_retiring;
static void call(const char *s){strcat(calls,s);strcat(calls," ");}
// A normal HOME close also takes this path. It cannot diagnose a worker timeout.
static void log_printf(const char *line){
 assert(!strstr(line,"thread did not stop"));
 call("log");
}
static void log_begin_exit(void){call("log-begin");}
static void __attribute__((unused)) bb_launch_note_closing(void){}
static void log_soon(void){call("soon");}
static void svcSleepThread(long long ns){assert(ns>0 && ns<=100000000LL);call("sleep");}
static bool envIsHomebrew(void){return homebrew;}
static bool accept_held=true, fetch_held=true;
#define socExit() assert(!accept_held && !fetch_held)
static void devnet_retire_listener(void){call("stop-listener");}
static int APT_PrepareToCloseApplication(bool cancel){assert(cancel);call("prepare-close");return 0;}
static int APT_CloseApplication(const void *p,size_t n,Handle h){assert(!p && !n && !h);call("close");return 0;}
static void svcExitProcess(void){call("exit-process");longjmp(ended,1);}
'''+term_src+r'''
int main(void){
 if(!setjmp(ended)){bb_platform_exit_terminal();assert(!"returned on a CIA");}
 assert(!strcmp(calls,"log-begin log soon sleep stop-listener prepare-close close exit-process "));
 calls[0]=0;homebrew=true;
 if(!setjmp(ended)){bb_platform_exit_terminal();assert(!strcmp(calls,"log-begin log soon sleep "));}
 else assert(!"3dsx must return to its loader");
 calls[0]=0;homebrew=false;exit_log_retiring=true;
 if(!setjmp(ended)){bb_platform_exit_terminal();assert(!"returned on a CIA");}
 assert(!strcmp(calls,"stop-listener prepare-close close exit-process "));
 assert(accept_held && fetch_held);
 return 0;}
''')
 subprocess.run([os.environ.get('CC','cc'),'-std=gnu11','-Wall','-Wextra','-Werror','-g',str(p/'term.c'),'-o',str(p/'term')],check=True)
 subprocess.run([str(p/'term')],check=True)
print('Terminal exit retires the listener and leaves shared SOC live while another thread may be in a socket call PASS')

# The real normal quit / HOME Close teardown, run against fakes that model what a thread
# left running still uses. Scenarios: clean; the index worker never stops; a PS1 game closed
# from the HOME Menu (its core still runs); a cover worker does not stop; an importer cleanup
# stranded on a stopped index worker (retry_cleanup restarts the worker: it must be drained
# before the final index shutdown, and no worker may start after it).
normal=s[committed_end:s.index('\n}\n\n#include "components/main.inc"')]
assert 'exit_keep_heap' not in s and 'exit_heap_decide' not in s
with tempfile.TemporaryDirectory(prefix='normal-exit-') as d:
 p=Path(d)
 (p/'normal.c').write_text(r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
typedef uint64_t u64;
enum {BB_SAVES_EXIT=2};
static char calls[1024];static int scenario;static bool gpu=true,closing,abandoned,index_closed,index_worker,index_started_late;
static bool retained;static int index_shutdowns,stranded;static u64 clock_ms;static bool sw_nocovers,sw_noirrst;
static void call(const char *s){strcat(calls,s);strcat(calls," ");}
/* What a thread left running still uses: freeing it under that thread is the bug. */
static void touch_check(const char *what){if(abandoned){fprintf(stderr,"%s freed under a live thread\n",what);abort();}}
#define log_printf(...) ((void)0)
#define BB_UPDATE_JOIN_NS 5000000000ULL
static void bb_games_dir_discover_cancel(void){}
static void log_begin_exit(void){}
static void __attribute__((unused)) bb_launch_note_closing(void){}
static bool bb_update_shutdown_timeout(u64 ns){assert(scenario!=5 && ns==BB_UPDATE_JOIN_NS);call("update");return scenario!=12;}
static bool gspHasGpuRight(void){return gpu;}
static bool aptShouldClose(void){return closing;}
static bool video_gpu_accepting(void){return gspHasGpuRight() && !aptShouldClose();}
static bool video_gpu_retire(void){return scenario!=10;}
static void log_resume(void){call("log-resume");}
static void breadbox_import_shutdown(void){call("import");}
static bool bb_index_background_start(void){if(index_closed)return false;index_worker=true;if(index_shutdowns)index_started_late=true;return true;}
static bool covers_stop_wait_exit(void){call("covers-stop");if(stranded){stranded=0;assert(bb_index_background_start());}return scenario!=11;}
static void bb_index_shutdown(void){call("index-stop");index_shutdowns++;if(scenario!=1)index_worker=false;}
static void bb_index_close(void){call("index-close");index_closed=true;}
static bool bb_index_shutdown_done(void){return !index_worker;}
static u64 osGetTime(void){return clock_ms;}
static void svcSleepThread(long long ns){clock_ms+=(u64)(ns/1000000);}
static void bb_exit_abandon(void){call("abandon");abandoned=true;}
static bool bb_exit_abandoned(void){return abandoned;}
static int bb_platform_saves(int m){assert(m==BB_SAVES_EXIT);call("saves");if(retained){call("retry");retained=false;}return 0;}
static void config_save(void){assert(!retained);call("config");}
static bool bb_platform_settings_exit(void){
 if(!abandoned)config_save();
 if(scenario==13){bb_exit_abandon();return false;}
 return true;
}
static void bb_platform_exit_terminal(void){call("terminal");}
static bool dev_enabled(void){return scenario!=20;}
static void dev_shutdown(void){touch_check("devnet");call("devnet");}
static void uisound_exit(void){touch_check("sound");call("sound");}
static bool covers_exit(void){call("covers-exit");if(scenario==3){abandoned=true;return false;}if(scenario==8)closing=true;return true;}
static bool gpu_drained;
static void video_gpu_idle(void){assert(gpu);gpu_drained=true;call("drain");}   /* the GPU finishes its last frame */
static void exit_themes(void){assert(gpu&&gpu_drained);touch_check("themes");call("themes");}
static void room_scene_exit(void){assert(gpu&&gpu_drained);touch_check("room");call("room");}   /* frees what that frame reads: only after the drain */
static void libui_exit(void){touch_check("library");call("libui");}
static void romfsExit(void){touch_check("romfs");call("romfs");}
static void bb_system_deinit(void){touch_check("systems");call("systems");}
static void ui_exit(void){touch_check("ui");call("ui");if(scenario==9)closing=true;}
static void bb_whatsnew_exit(void){touch_check("notes");call("notes");}
static void video_exit(void){touch_check("video");call("video");}
static void irrstExit(void){call("irrst");}
static void cfguExit(void){call("cfgu");}
typedef struct {const char *name;int times_out;} exit_step_t;
static exit_step_t exit_audio={"sound",15},exit_dev={"devnet",14},
                   exit_log={"log-close",17},exit_romfs={"romfs",18};
static bool exit_log_retiring;
static bool uisound_stop_reads(u64 ns){assert(ns==BB_UPDATE_JOIN_NS);return scenario!=19;}
static bool exit_step(const exit_step_t *step,u64 ns){
 assert(ns==BB_UPDATE_JOIN_NS);
 touch_check(step->name);call(step->name);
 if(step==&exit_log)assert(exit_log_retiring);
 return step->times_out!=scenario;
}
static int normal_exit(void){
'''+normal+r'''
}
int main(int argc,char **argv){
 assert(argc==3);scenario=atoi(argv[1]);
 index_worker=true;
 if(scenario==2){gpu=false;closing=true;abandoned=true;}   /* PS1 HOME > Close: sys_ps1's run() abandoned the core */
 if(scenario==4){index_worker=false;stranded=1;}          /* a cleanup waits for a stopped worker */
 if(scenario==5){abandoned=true;retained=true;} /* updater deadline with a failed final save */
 if(scenario==6){gpu=false;closing=true;retained=true;} /* menu Close with retained work, no GPU teardown */
 if(scenario==7)closing=true;                        /* confirmed close with GSP still held */
 if(scenario==11)retained=true;   /* cover drain times out with an unsaved final save */
 if(scenario==21){gpu=false;closing=true;abandoned=true;retained=true;}  /* Share returned after its server timed out. */
 assert(normal_exit()==0);
 if(strcmp(calls,argv[2])){fprintf(stderr,"got  %s\nwant %s\n",calls,argv[2]);return 1;}
 assert((index_closed || abandoned) && !index_started_late);
 if(scenario==1)assert(clock_ms>3000);
 return 0;}
''')
 subprocess.run([os.environ.get('CC','cc'),'-std=gnu11','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-variable','-fsanitize=address,undefined','-g',str(p/'normal.c'),'-o',str(p/'normal')],check=True)
 clean="update import covers-stop index-stop index-close saves config devnet sound covers-exit drain themes room libui romfs systems notes ui video irrst cfgu log-close "
 for sc,want in ((0,clean),
                 (1,"update import covers-stop index-stop index-close abandon saves terminal "),   # abandoned: no settings write is started
                 (2,"log-resume saves terminal "),
                 (3,"update import covers-stop index-stop index-close saves config devnet sound covers-exit terminal "),
                 (4,clean),
                 (5,"saves retry terminal "),
                 (6,"update log-resume import covers-stop index-stop index-close saves retry config terminal "),
                 (7,"update import covers-stop index-stop index-close saves config terminal "),
                 (8,"update import covers-stop index-stop index-close saves config devnet sound covers-exit terminal "),
                 (9,"update import covers-stop index-stop index-close saves config devnet sound covers-exit drain themes room libui romfs systems notes ui terminal "),
                 (10,"update import covers-stop index-stop index-close saves config terminal "),
                 (11,"update import covers-stop abandon saves retry terminal "),
                 (12,"update abandon saves terminal "),
                 (13,"update import covers-stop index-stop index-close saves config abandon terminal "),
                 (14,"update import covers-stop index-stop index-close saves config devnet terminal "),
                 (15,"update import covers-stop index-stop index-close saves config devnet sound terminal "),
                 (17,clean+"terminal "),
                 (18,clean.split("systems ")[0]+"terminal "),
                 (19,"update import covers-stop index-stop index-close saves config devnet terminal "),
                 (20,clean.replace(" devnet "," ")),
                 (21,"log-resume saves retry terminal ")):
  subprocess.run([str(p/'normal'),str(sc),want],check=True)
print('normal quit / HOME Close: index/cover/PS1-core leftovers free nothing and end in bb_platform_exit_terminal; no index worker after the final shutdown PASS')
startup_fail=extract('app/ui/main.c','\tif (!startup_storage_with_picture()) {','\tbb_save_apt_init();')
assert 'bb_platform_exit_terminal();' in startup_fail and 'return 1;' in startup_fail

# Covers: the real covers_exit / covers_network_exit. A worker that does not stop keeps
# everything it can reach (pixels, thumbnails, logos, curl, the sockets); a later call that
# joins it frees all of it once.
cx=extract('app/ui/covers.c','bool covers_network_exit(u64 timeout)','// The small copy of a game')
with tempfile.TemporaryDirectory(prefix='covers-exit-') as d:
 p=Path(d)
 (p/'covers.c').write_text(r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#define WORKERS 2
#define COVER_LANES 2
#define SLOTS 3
#define TSLOTS 2
#define BB_MAX_SYSTEMS 2
typedef uint64_t u64;typedef struct Thread_tag *Thread;typedef struct {int id;} C3D_Tex;
static struct Thread_tag {int id;} w[WORKERS];
static Thread workers[WORKERS];static void *video_pre_draw=(void*)1;static int apt_cookie,covers_wake;
static bool covers_quit,initialized=true,soc_started=true;static int join_ok[WORKERS];
static struct {void *pixels;bool tex_ok;C3D_Tex tex;} slots_buf[SLOTS], *covers_slots;
static struct {bool tex_ok;C3D_Tex tex;} tslots_buf[TSLOTS], *covers_tslots;
static struct {void *px;int n;} covers_logos[BB_MAX_SYSTEMS];
static struct {void *slot_lane, *pool_used;} core_buf, *covers_core;
static void *covers_own_pngs,*covers_thumb_tried,*covers_curl_share;static int dummy,fills,covers_list_lock;static struct {void *easy;} covers_lanes[COVER_LANES];
static void covers_lock(void){}static void LightLock_Unlock(int *l){(void)l;}static void covers_fill_free(void){fills++;}
static int donors,released,texes,covers_thumbs,nets,flushes,misses,curls,socs,unhooks,thread_frees;
#define free(p) do{if(p)released++;}while(0)
#define log_printf(...) ((void)0)
static void aptUnhook(int *c){(void)c;unhooks++;}
static void LightEvent_Signal(int *e){(void)e;}
static int threadJoin(Thread t,u64 ns){(void)ns;return join_ok[t->id]?0:0x09401BFE;}
static void threadFree(Thread t){(void)t;thread_frees++;}
static void C3D_TexDelete(C3D_Tex *t){(void)t;texes++;}
static void covers_spine_clear(void){}
static void covers_spine_kept_free(void){}
static void own_png_dirs_clear_locked(void){}
static void covers_release_donors(void){donors++;}
static void covers_thumbs_free(void){covers_thumbs++;}static void covers_buf_free(unsigned char *p){free(p);}static void covers_pool_trim(void){}
static void covers_net_close(void){nets++;}
static void covers_state_flush(void){flushes++;}
static void boxart_misses_free(void){misses++;}
static bool cache_worker_refused, cache_worker_stuck, gpu_right;
static void (*cache_write)(void *);
#define BB_JOB_COVER_CACHE 1
static bool bb_later_try(int kind,void (*run)(void *),void *arg){
 assert(kind==BB_JOB_COVER_CACHE && !arg && !cache_write);
 if(cache_worker_refused)return false;
 cache_write=run;
 return true;
}
static bool bb_platform_exit_drain_saves(void){
 assert(cache_write && !misses && !released);
 if(cache_worker_stuck)return false;
 cache_write(NULL);
 cache_write=NULL;
 return true;
}
static bool video_gpu_accepting(void){return gpu_right;}
static void curl_easy_cleanup(void *c){(void)c;curls++;}
static void curl_share_cleanup(void *c){(void)c;curls++;}
static void curl_global_cleanup(void){curls++;}
static void socExit(void){socs++;}
static void arm(void){
 for(int i=0;i<WORKERS;i++){w[i].id=i;workers[i]=&w[i];join_ok[i]=1;}
 covers_slots=slots_buf;covers_tslots=tslots_buf;covers_core=&core_buf;
 core_buf.slot_lane=&dummy;core_buf.pool_used=&dummy;
 for(int i=0;i<SLOTS;i++){covers_slots[i].pixels=&dummy;covers_slots[i].tex_ok=true;}
 for(int i=0;i<TSLOTS;i++)covers_tslots[i].tex_ok=true;
 for(int i=0;i<BB_MAX_SYSTEMS;i++)covers_logos[i].px=&dummy;
 covers_own_pngs=covers_thumb_tried=covers_curl_share=&dummy;for(int i=0;i<COVER_LANES;i++)covers_lanes[i].easy=&dummy;soc_started=true;
 cache_write=NULL;cache_worker_refused=cache_worker_stuck=false;
 gpu_right=true;
 fills=donors=0;released=texes=covers_thumbs=nets=flushes=misses=curls=socs=thread_frees=0;}
#define UNTOUCHED (!donors && !released && !texes && !covers_thumbs && !nets && !flushes && !misses && !curls && !socs && covers_lanes[0].easy && covers_curl_share && soc_started && covers_own_pngs && covers_slots && covers_tslots && covers_core)
#define __3DS__
#define BB_MENU_CODE
'''+cx+r'''
int main(void){
 arm();join_ok[1]=0;
 assert(!covers_exit() && covers_quit && UNTOUCHED && workers[1] && !workers[0] && thread_frees==1);
 join_ok[1]=1;
 assert(covers_exit() && !workers[1] && thread_frees==2);
 assert(released==SLOTS+BB_MAX_SYSTEMS+3 && !covers_slots && !covers_tslots && !covers_core && texes==SLOTS+TSLOTS && covers_thumbs==1 && nets==1 && flushes==1 && fills==1 && donors==1 && curls==COVER_LANES+2 && socs==1 && !soc_started);
 arm();cache_worker_stuck=true;
 assert(!covers_exit() && cache_write && UNTOUCHED && thread_frees==2);
 arm();gpu_right=false;
 assert(!covers_exit() && !cache_write && flushes==1 && !texes && !misses && !donors);
 arm();cache_worker_refused=true;
 assert(covers_exit() && !cache_write && !flushes && misses==1 && donors==1);
 arm();join_ok[0]=0;covers_quit=false;
 assert(!covers_network_exit(5000000000ULL) && covers_quit && UNTOUCHED && workers[0]);
 join_ok[0]=1;
 assert(covers_network_exit(5000000000ULL) && !workers[0] && nets==1 && curls==COVER_LANES+2 && socs==1 && !released);
 return 0;}
''')
 subprocess.run([os.environ.get('CC','cc'),'-std=gnu11','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-variable','-Wno-misleading-indentation','-fsanitize=address,undefined','-g',str(p/'covers.c'),'-o',str(p/'covers')],check=True)
 subprocess.run([str(p/'covers')],check=True)
worker=(root/'app/services/covers_fetch.c').read_text()
worker=worker[worker.index('void covers_worker_main(void *arg)'):]
assert 'while (covers_paused && !covers_quit && !__atomic_load_n(&lane->stop, __ATOMIC_ACQUIRE))\n\t\t\t\tsvcSleepThread(100000000LL);\n\t\t\tif (covers_quit || __atomic_load_n(&lane->stop, __ATOMIC_ACQUIRE) || lane->index >= covers_lane_count)\n\t\t\t\tbreak;' in worker
print('covers exits: stalled workers keep their resources; the cache write is skipped when no worker can start PASS')

# PS1 HOME > Close: the real adapter run() and the real session end. run_game returns true
# without the GPU right and with its core, CD/dynarec/GPU/SPU and rewind threads still running;
# nothing they use (the cards' copies, the system's memory loan) may be released after it.
ps1_bios=extract('systems/ps1/sys_ps1.c','static BB_MENU_CODE bool run_launch(','static ADAPTER bb_run_result run(')
ps1_run=extract('systems/ps1/sys_ps1.c','static ADAPTER bb_run_result run(','static ADAPTER bool state(')
exec_src=(root/'systems/ps1/exec.c').read_text();exec_helper=exec_src[exec_src.index('static const char exec_refusal_text'):]   # the real helper, text and all
sess=extract('app/ui/bb_session.c','static bool abandoned;','void bb_session_set_stereo')
with tempfile.TemporaryDirectory(prefix='ps1-home-close-') as d:
 p=Path(d)
 (p/'ps1.c').write_text(r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#define ADAPTER
#define BB_MENU_CODE
#define BB_COLD_SIZE
#define UI_PC_START_FAILED "Could not start the game\nCould not load the postcard."
typedef enum { BB_RUN_QUIT, BB_RUN_FAILED } bb_run_result;
typedef struct {int card;} bb_postcard_launch;
typedef struct {const char *path,*save_name,*title;int slot;const bb_postcard_launch *postcard;} bb_launch;
typedef struct {int id;} bb_system_t;
static const bb_system_t ps1={1};static const bb_system_t *active=&ps1;static bool bb_session_stereo=true;
static void stale_undo(void){assert(0);}
static void (*bb_session_undo)(void)=stale_undo;
static bool gpu,core_threads,ended_ok=true;static int sw_state,cards_ends,drops,restores;
static bool span_ready=true,held_now=true;static int exec_checks;
int __ctr_svchax=1;static unsigned char ndrc_bss[0x20000] __attribute__((aligned(4096)));
#define BB_MENU_CODE
#define BB_MENU_CONST
static bool bb_exec_held(void){return held_now;}
static size_t bb_exec_capacity(void){return sizeof ndrc_bss;}
static bool bb_exec_ready(uintptr_t b,size_t n){(void)b;(void)n;exec_checks++;return span_ready;}
static void log_printf(const char *f,...){(void)f;}
static const bb_system_t *bb_session_system(void){return active;}
static const bb_system_t *bb_system_by_id(const char *id){assert(!strcmp(id,"ps1"));return &ps1;}
static bool gspHasGpuRight(void){return gpu;}
static bool continue_refused;
static void ps1_bios_launch_scope(bool entering){(void)entering;}
static bool emu_launch_failed(void){assert(gpu);return continue_refused;}
static const char *emu_load_error(void){return "Could not load Continue. Your Continue point and saves are kept.";}
/* emu.c's run_game: without the GPU right it skips rewind_stop/retro_deinit (core threads live). */
static int ended_failed,refusals_told,runs,state_seen;static bool owner_unreadable;
static void dev_game_ended(bool ok){ended_failed+=!ok;}
static void dev_game_refused(const char *why){(void)why;refusals_told++;}
/* saveid.c: the owner decision before the core or a card opens (an unreadable record refuses the start) */
static const char saveid_refusal_title[]="Could not start the game",saveid_refusal_text[]="(the refusal)";
static unsigned phase;
static void bb_loading_report(unsigned at,unsigned limit,unsigned ms,bool cancel)
{
 assert(!cancel && ms && at<limit);
 if(at==280)assert(phase==170 && !owner_unreadable);
 else assert(at==170);
 phase=at;
}
static int preflights;
static bool saveid_preflight(const char *p,const char *b){(void)p;(void)b;assert(phase==170);preflights++;return !owner_unreadable;}
static void covers_launch_prepared(void){}
static bool emu_continue_now,emu_launch_home_continue;
static int emu_launch_postcard,clip_requested=-1;
static bool emu_run_game(const char *p,const char *s,const char *t){(void)p;(void)s;(void)t;runs++;state_seen=emu_launch_postcard;core_threads=!gpu;return ended_ok;}
static bool dev_remote_game(void){return false;}
static void cards_end(void){assert(!core_threads);cards_ends++;}
static void bb_platform_drop(void){assert(!core_threads);drops++;}
static void bb_platform_restore_menu(void){assert(!core_threads);restores++;}
'''+exec_helper+sess+ps1_bios+ps1_run+r'''
int main(int argc,char **argv){
 assert(argc==2);gpu=atoi(argv[1]);
 char error[64];bb_launch l={.path="sdmc:/roms/game.cue",.title="Game",.slot=-1};
 /* an owner record that cannot be read: refused before the core runs, the load told why, nothing torn down */
 owner_unreadable=true;
 assert(run(&l,error,sizeof(error))==BB_RUN_FAILED && phase==170 && !runs && refusals_told==1 && ended_failed==1 &&
  !strncmp(error,"Could not start the game\n",25) && !cards_ends);
 owner_unreadable=false;
 if(gpu){
  continue_refused=true;
  assert(run(&l,error,sizeof(error))==BB_RUN_FAILED && strstr(error,"Continue point and saves are kept") && cards_ends==1);
  continue_refused=false;
  runs=cards_ends=0;
 }
 /* The real refusal helper must reject an unready range or released execution memory before preflight or guest work. */
 {int r0=runs,p0=preflights,c0=cards_ends,t0=refusals_told,e0=ended_failed;
  span_ready=false;error[0]=0;
  assert(run(&l,error,sizeof(error))==BB_RUN_FAILED && !strcmp(error,exec_refusal_text));
  assert(runs==r0 && preflights==p0 && cards_ends==c0 && !core_threads && refusals_told==t0+1 && ended_failed==e0+1);
  span_ready=true;held_now=false;error[0]=0;
  assert(run(&l,error,sizeof(error))==BB_RUN_FAILED && !strcmp(error,exec_refusal_text) && runs==r0 && preflights==p0);
  held_now=true;}
 const bb_postcard_launch postcard={.card=1};
 l.postcard=&postcard;
 sw_state=-1;
 assert(run(&l,error,sizeof(error))==BB_RUN_QUIT && runs==1 && state_seen==1 && sw_state==-1);
 bb_session_end();
 assert(!active && !bb_session_stereo && !bb_session_undo);
 if(gpu)assert(!bb_exit_abandoned() && cards_ends==1 && drops==1 && restores==1);
 else assert(bb_exit_abandoned() && !cards_ends && !drops && !restores);
 return 0;}
''')
 subprocess.run([os.environ.get('CC','cc'),'-std=gnu11','-Wall','-Wextra','-Werror','-Wno-unused-function','-fsanitize=address,undefined','-g',str(p/'ps1.c'),'-o',str(p/'ps1')],check=True)
 for g in ('1','0'):subprocess.run([str(p/'ps1'),g],check=True)
emu=(root/'systems/ps1/emu.c').read_text()
close=emu[emu.index('\tif (!gspHasGpuRight()) {\n\t\tlog_resume();\n\t\taudio_exit();'):emu.index('\thome_save_drop();\n\tautosave_wait();\n\tlog_printf("game: leaving\\n");')]
assert 'core_initialized = false;' in close and 'return true;' in close
for torn in ('rewind_stop','retro_deinit','retro_unload_game','video_game_end'):assert torn not in close   # no renderer/core teardown without the GPU
print('PS1 HOME Close: core left running -> abandoned, no card/loan release, bb_platform_exit_terminal at exit PASS')
home=(root/'app/ui/home.c').read_text()
assert 'if(bb_update_tick())return HOME_QUIT;' in home
assert 'if(bb_update_committed())return HOME_QUIT;' in home
assert home.count('if(bb_update_installing() || bb_update_committed()){bb_update_install_frame();continue;}')==2
update=(root/'app/services/update.c').read_text()
tick=update[update.index('bool bb_update_tick(void)'):update.index('void bb_update_draw_notice')]
assert tick.index('if(bb_update_committed())return true;',tick.index('if(bb_update_installing())return false;'))<tick.index('if(update_thread)')
print('update minimal shutdown: bounded journaled teardown (covers, devnet, sound), the handoff decision, then the GPU; a timeout ends in bb_platform_exit_terminal (HOME), no title assets PASS')

# Bounded joins on the install/teardown path: run the real functions against fakes. A join
# that times out must leave the thread, the log file, the socket and every buffer alone
# (nothing is freed or closed under a running thread), and a later call must finish the job.
log_fn=extract('app/ui/log.c','bool log_close_timeout(uint64_t timeout)','void log_close(void)')
net_fn=extract('platform/3ds/devnet.c','bool devnet_exit_timeout(uint64_t timeout)','void devnet_exit(void)')
with tempfile.TemporaryDirectory(prefix='bounded-join-') as d:
 p=Path(d)
 (p/'log.c').write_text(r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
typedef int Thread;
static Thread writer_thread=7,*writer=&writer_thread;
static bool writer_stop;static int ring_wake,signals,joins,frees,logs_now,closes,socks;
static unsigned log_quiesced;static FILE *log_fp;static int link_fd=-1;
static unsigned join_result=1;
static int threadJoin(Thread *t,uint64_t timeout){(void)t;assert(timeout==1234);joins++;return join_result;}
static void threadFree(Thread *t){(void)t;frees++;}
static void LightEvent_Signal(int *e){(void)e;signals++;}
static void log_now(void){logs_now++;}
static int closesocket(int fd){(void)fd;closes++;return 0;}
static void socExit(void){socks++;}
'''+log_fn+r'''
int main(void){
 log_fp=tmpfile();assert(log_fp);link_fd=5;
 assert(!log_close_timeout(1234));
 assert(writer && !writer_stop && !log_quiesced && log_fp && !frees && !closes && !socks && link_fd==5); /* untouched, running */
 join_result=0;
 assert(log_close_timeout(1234));
 assert(!writer && frees==1 && logs_now==1 && !log_fp && link_fd==-1 && closes==1 && socks==1 && log_quiesced==1 && joins==2);
 assert(log_close_timeout(1234) && joins==2); /* nothing left to join: idempotent */
 return 0;}
''')
 subprocess.run([os.environ.get('CC','cc'),'-std=gnu11','-Wall','-Wextra','-Werror',str(p/'log.c'),'-o',str(p/'log')],check=True)
 subprocess.run([str(p/'log')],check=True)
 (p/'net.c').write_text(r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
typedef int Thread;
typedef int LightLock;
static Thread worker_thread=3,*worker=&worker_thread;
static int server=9,mailbox=0,lock,joins,frees,closes,socks,sleeps;static bool stopping,soc_owned=true;
static void *soc_buffer,*reply,*shot_pixels,*history;
static unsigned join_result=1;
static void LightLock_Lock(LightLock *l){(void)l;}static void LightLock_Unlock(LightLock *l){(void)l;}
static void svcSleepThread(long long n){(void)n;sleeps++;}
static int threadJoin(Thread *t,uint64_t timeout){
 (void)t;assert(timeout==99);joins++;
 if(!join_result){assert(stopping && server==9);server=-1;closes++;}
 return join_result;
}
static void threadFree(Thread *t){(void)t;frees++;}
static void socExit(void){assert(server==-1 && !worker);socks++;}
static int released;
#define free(p) do{if(p)released++;}while(0)
'''+net_fn+r'''
int main(void){
 soc_buffer=&lock;reply=&lock;shot_pixels=&lock;history=&lock;
 assert(!devnet_exit_timeout(99));
 assert(stopping && worker && !closes && !socks && !released && server==9 && soc_owned && soc_buffer && history); /* nothing freed under a live worker */
 join_result=0;
 assert(devnet_exit_timeout(99));
 assert(!worker && frees==1 && closes==1 && socks==1 && released==4 && server==-1 && !soc_owned && !soc_buffer && !reply && !shot_pixels && !history);
 assert(devnet_exit_timeout(99) && closes==1 && socks==1 && released==4); /* no double close or free */
 return 0;}
''')
 subprocess.run([os.environ.get('CC','cc'),'-std=gnu11','-Wall','-Wextra','-Werror','-Wno-unused-function',str(p/'net.c'),'-o',str(p/'net')],check=True)
 subprocess.run([str(p/'net')],check=True)
print('bounded log and developer-network joins: timeout leaves everything intact, retry finishes PASS')

# RC5c F3: the real ui_begin must not publish the library index while the updater installs or
# has committed (the index worker is shut down there), and must keep publishing otherwise.
ui_begin_fn=extract('app/ui/ui.c','void ui_begin(void)','void ui_text(')
with tempfile.TemporaryDirectory(prefix='ui-begin-') as d:
 p=Path(d)
 (p/'ui.c').write_text(r'''
#include <assert.h>
#include <stdbool.h>
static int cleared,imports,publishes;static void *textbuf;static bool session,installing,committed;
static void C2D_TextBufClear(void *b){(void)b;cleared++;}
static void breadbox_import_poll(void){imports++;}
static bool bb_session_system(void){return session;}
static bool bb_update_installing(void){return installing;}
static bool bb_update_committed(void){return committed;}
static void bb_index_publish(void){publishes++;}
'''+ui_begin_fn+r'''
int main(void){
 ui_begin();assert(cleared==1 && imports==1 && publishes==1);
 session=true;ui_begin();assert(publishes==1 && imports==2);session=false;
 installing=true;ui_begin();assert(publishes==1 && imports==3);installing=false;
 committed=true;ui_begin();assert(publishes==1 && imports==4);committed=false;
 ui_begin();assert(publishes==2);
 return 0;}
''')
 subprocess.run([os.environ.get('CC','cc'),'-std=gnu11','-Wall','-Wextra','-Werror',str(p/'ui.c'),'-o',str(p/'ui')],check=True)
 subprocess.run([str(p/'ui')],check=True)
print('RC5c F3: ui_begin publishes only outside install/commit and sessions PASS')

# Execute the shortcut's production startup path before the normal Setup tick.
at=s.index('static BB_MENU_CODE bool run_forwarder(void)')
shortcut=s[at:s.index('\n}',at)+2].replace('BB_MENU_CODE ', '')
at=s.index('static BB_MENU_CODE const char *startup_autostart(void)')
shortcut+='\n'+s[at:s.index('\n}',at)+2].replace('BB_MENU_CODE ', '')
with tempfile.TemporaryDirectory(prefix='forwarder-startup-') as d:
 p=Path(d)
 (p/'check.c').write_text(r'''
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#define PATH_LEN 512
enum { BB_FW_BOOT_NORMAL, BB_FW_BOOT_READY, BB_FW_BOOT_BAD };
enum { BB_GAMES_DIR_CHECKING, BB_GAMES_DIR_FOUND };
typedef enum { BB_FW_RESOLVE_OK, BB_FW_RESOLVE_MISSING, BB_FW_RESOLVE_CANCELED,
 BB_FW_RESOLVE_UNLISTED, BB_FW_RESOLVE_UNWRITTEN } bb_forwarder_resolution;
/* modes: 0 the player chose Quit on the pause card, 1 B or Cancel while folders are found, 2 the system closes,
 * 3 a game that returned quit without that mark (a question before play backed out of), 4 the search was
 * cancelled inside resolve, 5 the library could not be listed */
static int mode, polls, sleeps, resolves, launches, errors, waits, black_presents;
static bool indexed, waiting, boot_forwarder_finished;
static bool g_new3ds=true;
static unsigned old_mib=80, logged;
static unsigned bb_forwarder_package_old_mib(void){return old_mib;}
struct limits {unsigned region_kib;};
static struct limits limits={126976};
static struct limits *bb_memory_limits(void){return &limits;}
static void log_kept(const char *fmt,unsigned actual,unsigned expected){
 assert(fmt && actual==limits.region_kib && expected==(g_new3ds?124:old_mib)*1024);
 ++logged;
}
static const char forwarder_memory[]="memory";
static int boot_shortcut=BB_FW_BOOT_READY, *boot_forwarder;
static const char forwarder_invalid[]="i", forwarder_missing[]="m", forwarder_unlisted[]="u", forwarder_discs[]="d", launch_error[]="";
static bool aptShouldClose(void){return mode==2 && sleeps;}
static void bb_loading_end(void){}
static void bb_forwarder_wait_begin(const int *l){waiting=l!=NULL;waits+=l!=NULL;}
static bool bb_forwarder_wait_canceled(void){assert(waiting);return (mode==1 || mode==2) && sleeps;}
static void svcSleepThread(int ns){assert(ns==1000000);++sleeps;}
static int bb_games_dir_discover_poll(void){
 if(++polls<3 || mode==1 || mode==2)return BB_GAMES_DIR_CHECKING;
 indexed=true;
 return BB_GAMES_DIR_FOUND;
}
static bb_forwarder_resolution bb_forwarder_resolve(const int *arg,char *path,size_t cap){
 assert(arg==boot_forwarder && waiting && indexed && polls==3 && sleeps==2 && cap==PATH_LEN);
 path[0]=0;
 ++resolves;
 return mode==4 ? BB_FW_RESOLVE_CANCELED : mode==5 ? BB_FW_RESOLVE_UNLISTED : BB_FW_RESOLVE_OK;
}
static void show_error(const char *s){assert(mode==6?s==forwarder_memory:*s=='u');++errors;}
static void dev_local_game(void){}
static bool dev_remote_game(void){return false;}
static bool start_game(const char *p,const char *save,const char *title,bool resume){
 assert(!*p && !save && !title && !resume && !boot_forwarder && !waiting);
 ++launches;
 return true;
}
static bool bb_pause_quit_chosen(void){return mode==0;}
static bool first_scan;
static void home_startup_picture(bool setup){assert(!setup && !aptShouldClose());++black_presents;}
static const char *bb_system_autostart(void){abort();}
'''+shortcut+r'''
int main(void){
 for(mode=0;mode<6;++mode){
  indexed=boot_forwarder_finished=false;
  polls=sleeps=resolves=launches=errors=waits=black_presents=0;
  boot_forwarder=malloc(sizeof(*boot_forwarder));
  assert(boot_forwarder);
  assert(!startup_autostart());
  assert(!boot_forwarder && !waiting && waits==1);
  assert(boot_forwarder_finished==(mode==0));       /* only Quit on the pause card ends at the console's HOME Menu */
  assert(black_presents==(mode!=0 && mode!=2));               /* every other ending draws BreadBox's Home; a close draws nothing */
  assert(resolves==(mode==0 || mode>=3) && launches==(mode==0 || mode==3));
  assert(errors==(mode==5));                        /* the plain message, then Home */
 }
 assert(logged==6);
 /* The same 64 MiB grant is wrong on New and on default Old, correct on fallback Old. */
 const unsigned cases[][4]={{1,80,65536,0},{1,64,126976,1},{0,80,65536,0},{0,80,81920,1},
                            {0,64,65536,1},{0,64,81920,0},{0,0,0,0},{1,80,0,0}};
 for(unsigned i=0;i<sizeof(cases)/sizeof(*cases);++i){
  g_new3ds=cases[i][0];old_mib=cases[i][1];limits.region_kib=cases[i][2];
  int allowed=cases[i][3];
  mode=allowed?0:6;
  indexed=boot_forwarder_finished=false;
  logged=polls=sleeps=resolves=launches=errors=waits=black_presents=0;
  boot_forwarder=malloc(sizeof(*boot_forwarder));
  assert(boot_forwarder && !startup_autostart());
  assert(logged==1 && !boot_forwarder && boot_forwarder_finished && !black_presents);
  assert(waits==allowed && resolves==allowed && launches==allowed && errors==!allowed);
 }
}
''')
 subprocess.run([os.environ.get('CC','cc'),'-std=c11','-Wall','-Wextra','-Werror',
                 '-fsanitize=address,undefined','-g',str(p/'check.c'),'-o',str(p/'check')],check=True)
 subprocess.run([str(p/'check')],check=True)
print('Forwarder startup: memory mismatch exits before lookup, Quit exits, other endings draw Home unless closed PASS')
