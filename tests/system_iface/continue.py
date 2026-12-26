#!/usr/bin/env python3
"""Real Continue handoff: entry/reveal never perform filesystem/GPU work."""
from pathlib import Path
import re,subprocess,tempfile
root=Path(__file__).resolve().parents[2]
home=(root/'app/ui/home.c').read_text()
entry=home[home.index('int home_run('):home.index('layout();',home.index('int home_run('))]
assert 'cont_request_refresh();' in entry
assert 'Continue after reveal' not in home
assert 'continue_pending &&' not in home
assert home.count('cont_probe();')==0 # BreadBox never probes on the menu thread
assert 'bb_last_picture_load(' not in home
assert 'bb_last_picture_read(' not in home
assert 'cont_poll()' in home
pub=home[home.index('static PSX3D_COLD void home_publications('):]
pub=pub[:pub.index('\n}\n')]
assert 'bb_system_for_path(' not in pub and 'bb_system_probe_path(' not in pub, 'the Continue stamp probes the game file on the menu thread'
job=(root/'app/ui/home_continue_worker.h').read_text()
worker=(root/'app/ui/home_continue_worker.c').read_text()
source=(root/'app/ui/home_continue.inc').read_text()
source=source.replace('#include "home_continue_worker.h"', job[job.index('typedef struct {'):])
refresh=re.search(r'^(?:static )?(?:__attribute__[^\n]*\n)?void cont_request_refresh\(void\)',source,re.M)
assert refresh, 'Continue refresh entry is missing'
where=refresh.start()
# UI capture/publication has no hidden read or inline fallback.
ui=source[where:]
source=source[:where]+worker[worker.index('static bool continue_cancel('):]+ui
for name in ['library_missing_file','library_launch_path','states_auto_read','bb_last_picture_load','bb_save_continue','identify(']:
 assert name not in ui,name
assert 'bb_home_continue_defer(j)' in ui and 'bb_index_defer_low(cont_probe, j)' in worker   # the queueing moved to the worker file (home image split)
prefix=r'''
#include <assert.h>
#include "bb_paths.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
typedef uint32_t u32;typedef uint16_t u16;typedef uint64_t u64;
#define PATH_LEN 512
#define BB_PICTURE_W 256
#define BB_PICTURE_H 192
#define BB_MENU_CODE
#define BB_LATE_BSS
#define SYSCLOCK_ARM11 1000000
static struct {char last_game_path[512],last_game_state[512],last_game[512],last_game_save[512];} g_cfg;
typedef struct {char *title,*cover_key;int ndiscs;char *discs[8];int disc_no[8];} game_t;
typedef struct {int unused;} bb_content_id;
typedef struct {void *data;bool (*resolve)(void *,char *,size_t);void (*release)(void *);} bb_path_snapshot;
typedef struct {
 bool (*read)(const char *,u32 *,u16 *,bool *,bool (*)(void *),void *);
} bb_legacy_continue_ops;
typedef struct {
 const bb_legacy_continue_ops *legacy_continue;
 bool (*continue_capture)(const char *,const char *,bb_path_snapshot *);
 bool (*continue_path)(const char *,u32 *,bool (*)(void *),void *);
 bool (*library_final)(void);
} bb_shell_ops;
typedef struct {bb_shell_ops *shell;void *save;bool (*identify)(const char *,void *,bb_content_id *,void *,int);bool (*continue_available)(bb_content_id *,u32 *);} bb_system_t;
static bool worker,cancelled,unavailable,missing,stop_missing,unique;static int reads,uploads,deletes,launches,probes,missing_checks;
static char continue_save[512],continue_title[512];
static bool cont_ok,cont_tex_ok;static u32 cont_saved;static char cont_path[512];static int cont_tex;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS   /* Save Slots: Home's slot state (home.c) and its pills (r15_screens.c) */
static int home_slot=1;static bool home_slot_chosen;static unsigned home_cont_slot,slots_epoch,occupied_seen;
void r15_continue_occupied(unsigned used){occupied_seen=used;}
unsigned bb_save_slots_epoch(void){return slots_epoch;}
static unsigned slot_noted,used_noted;static int slot_pictures;   /* bb_continue_read.c's state, as there */
unsigned bb_continue_slot_seen(bool reset){unsigned n=slot_noted;if(reset)slot_noted=used_noted=0;return n;}
unsigned bb_continue_used_seen(void){return used_noted;}
static void bb_continue_slot_note(unsigned slot,unsigned used){used_noted=used;slot_noted=slot;}
bool bb_slot_picture(u16 *px){(void)px;slot_pictures++;return false;}   /* bb_slot_look.c: no generic slot picture */
static bool continue_toss_on;static int continue_toss_armed_count;
void bbp_continue_toss_recover(bool on){continue_toss_on=on;if(on)continue_toss_armed_count++;}
#endif
static void (*queued)(void *);static void *queued_arg;
typedef struct deferred_job {struct deferred_job *next;void (*fn)(void *);void *arg;} deferred_job;
static deferred_job *jobs,*low_jobs,*visible_jobs,**visible_tail=&visible_jobs;
static unsigned njobs,visible_runs,forbidden_runs;
#define LOCK() assert(worker)
#define UNLOCK() assert(worker)
#define ht_mark(...) ((void)0)
static bool bb_index_visible_checkpoint(void);
static void nested_visible(void *arg){(void)arg;visible_runs++;assert(bb_index_visible_checkpoint());}
static void visible_read(void *arg){(void)arg;visible_runs++;}
static void forbidden_job(void *arg){(void)arg;forbidden_runs++;}

static bool later_idle=true;static unsigned save_epoch;   /* the real queue's epoch and idle answers are checked with the real queue: tests/save_service/continue_epoch.c */
static bool moving_saves;
bool bb_setup_moving_saves(void){return moving_saves;}
static bool bb_later_continue_idle(void){return later_idle;}
static unsigned bb_later_epoch(void){return save_epoch;}
static unsigned bb_home_continue_key(void){unsigned h=2166136261u;for(const char *c=g_cfg.last_game_path;*c;c++)h=(h^(unsigned char)*c)*16777619u;for(const char *c=g_cfg.last_game_save;*c;c++)h=(h^(unsigned char)*c)*16777619u;return h;}   /* app/ui/home_gate.c */
static bool bb_index_cancelled(void){return cancelled;}
static u64 svcGetSystemTick(void){return 0;}
static void log_printf(const char *fmt,...){(void)fmt;}
static bool card_tex_ok,ui_wants_3d;static int card_tex,room_tv_cover;
static char room_tv_key[300];
static void aptSetHomeAllowed(bool on){(void)on;}
static void music_play(bool on){(void)on;}
static void shelf_preload_end(bool menu){assert(!menu);}
static void room_pace_priority(bool on){(void)on;}
#define ui_page_turn_release() ((void)0)   /* the page turn (page_turn.c) is not part of this harness */
#define doodle_release() ((void)0)         /* player drawings (doodle.c) are not part of this harness */
static bool welcome_live;   /* home_welcome.inc: the room is up for bb_welcome_open */
enum {DEV_UI_NONE};static bool notes_present=true;
static void bb_whatsnew_room(int screen,bool ready,void (*present)(void (*)(void *)))
{assert(screen==DEV_UI_NONE && !ready && !present);notes_present=false;}
typedef struct {int w,h;float a,b,c,d;} Tex3DS_SubTexture;
static const void *covers_asked;
static int cover_of(const char *p,const bb_system_t *sys){(void)p;assert(!worker);covers_asked=sys;return -1;}
static void room_scene_tv_upload(const u16 *p,bool snow){assert(p && !snow);}
static void room_scene_tv_tex(const int *t,const Tex3DS_SubTexture *s){(void)t;(void)s;assert(0);}
static void room_scene_tv(const u16 *p){assert(!p && !worker);} // snow while the cover loads
static void video_gpu_idle(void){assert(!worker);}
static bool gspHasGpuRight(void){return true;}
static void C3D_TexDelete(int *t){(void)t;assert(!worker);deletes++;}
static bool bb_index_defer_low(void (*fn)(void *),void *arg){assert(!worker);if(unavailable)return false;assert(!queued);queued=fn;queued_arg=arg;return true;}
static bool library_missing_file_cancel(const char *p,char *m,size_t n,bool (*cancel)(void *),void *arg){(void)p;(void)m;(void)n;assert(worker);reads++;missing_checks++;if(stop_missing)cancelled=true;return cancel(arg)||missing;}
static bool resolve(void *g,char *p,size_t n){(void)g;assert(worker);launches++;snprintf(p,n,"new.cue");missing=false;return true;}
static bool ready, match_key;
static bool catalog_final(void){assert(!worker);return ready;}
static bool capture(const char *title,const char *key,bb_path_snapshot *out){
 assert(!worker && !strcmp(title,"Moved"));
 assert(match_key ? (key && !strcmp(key,"Moved (Disc 1)")) : !key);
 *out=(bb_path_snapshot){.resolve=resolve};return true;
}
static bool states_auto_read(const char *,u32 *,u16 *,bool *,bool (*)(void *),void *);
static const bb_legacy_continue_ops legacy_ops={.read=states_auto_read};
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS   /* sys_ps1.c's read: Slot 2 Active, Slots 1 and 2 in use */
static bool ps1_slot_read(const char *p,u32 *saved,u16 *px,bool *thumb,bool (*cancel)(void *),void *arg)
{bb_continue_slot_note(2,0x83);return states_auto_read(p,saved,px,thumb,cancel,arg);}
static const bb_legacy_continue_ops ps1_slot_ops={.read=ps1_slot_read};
#endif
static bb_shell_ops shell={.legacy_continue=&legacy_ops,.continue_capture=capture,.library_final=catalog_final};static bb_system_t adapter={.shell=&shell};
static const bb_system_t *bb_system_for_path(const char *p){(void)p;assert(worker);probes++;return &adapter;} // may open the game file: worker only
static const bb_system_t *bb_system_by_extension(const char *p){(void)p;return &adapter;} // names no file: the menu thread may ask
static const bb_system_t *bb_system_continue_adapter(const char *p){(void)p;return unique?&adapter:NULL;}
static bool states_auto_read(const char *p,u32 *saved,u16 *px,bool *thumb,bool (*cancel)(void *),void *arg){assert(worker && !cancel(arg));assert(!strcmp(p,"sdmc:/3ds/BreadBox/states/key"));reads++;*saved=42;*thumb=px!=NULL;if(px)*px=123;return true;}
static bool continue_by_path(const char *p,u32 *saved,bool (*cancel)(void *),void *arg){assert(worker && !cancel(arg) && !strcmp(p,"old.cue"));reads++;*saved=43;return true;}
static bool room_scene_picture_upload(int *t,const u16 *px){(void)t;assert(!worker && *px==123);uploads++;return true;}
static bool bb_save_continue_read(const bb_system_t *s,const bb_content_id *id,u32 *saved,bool (*cancel)(void *),void *arg){(void)cancel;(void)arg;(void)s;(void)id;(void)saved;assert(worker);return false;}
static bool bb_last_picture_read(const char *p,u16 *px,bool (*cancel)(void *),void *arg){assert(!cancel(arg));(void)p;assert(worker);reads++;if(px)*px=123;return true;}
static bool room_scene_tv_bake(const u16 *p,u16 *t,u16 *c){assert(worker && p && t && c);t[0]=321;c[0]=123;return true;}
static void run(void){assert(queued);void (*fn)(void *)=queued;queued=NULL;worker=true;fn(queued_arg);worker=false;}
'''
main=r'''
/* room_home_stub.c's boot buffer, as it behaves there: the one kept Continue picture, low in the heap, handed to Home as fixed. */
void home_continue_init(void){if(!continue_pixels)continue_pixels_fixed=(continue_pixels=malloc(BB_PICTURE_W*BB_PICTURE_H*2))!=NULL;}
int main(void){
 (void)home_press_snap;   /* Home's press snapshot: home.c reads it */
 strcpy(g_cfg.last_game_path,"old.cue");strcpy(g_cfg.last_game_state,"key");strcpy(g_cfg.last_game,"Moved");
 // The game that just ended is still writing its Continue point: Home asks nothing until the writer has settled
 // (the first-boot benchmark: the worker ran 5 s before the point was written and Continue stayed grey).
 assert(!continue_answered);save_epoch=1;later_idle=false;cont_request_refresh();for(int i=0;i<120;i++)assert(!cont_poll() && !queued && !reads);
 later_idle=true;
 unavailable=true;cont_request_refresh();for(int i=0;i<120;i++)assert(!cont_poll());assert(!reads && !uploads && !queued);
 unavailable=false;assert(!cont_poll() && queued);for(int i=0;i<120;i++)assert(!cont_poll());assert(!reads); // entry and whole reveal
 // cont_probe's real cancellation checkpoint may nest a visible TV/kept read,
 // but queued regular and low metadata work must remain untouched.
 jobs=calloc(1,sizeof(*jobs));low_jobs=calloc(1,sizeof(*low_jobs));
 jobs->fn=low_jobs->fn=forbidden_job;
 visible_jobs=calloc(1,sizeof(*visible_jobs));visible_jobs->next=calloc(1,sizeof(*visible_jobs));
 visible_jobs->fn=nested_visible;visible_jobs->next->fn=visible_read;
 visible_tail=&visible_jobs->next->next;njobs=4;
 missing=true;run();assert(visible_runs==2 && !forbidden_runs && njobs==2 && jobs && low_jobs && !visible_jobs);
assert(!cont_ok && !uploads && launches==1);assert(cont_poll());assert(continue_answered && cont_ok && cont_tex_ok && cont_saved==42 && !strcmp(cont_path,"new.cue"));assert(uploads==1);assert(continue_system==&adapter); // the stamp's system comes with the snapshot
 u16 *cached_card=continue_card,*cached_tv=continue_tv;int old_reads=reads;
 leave();assert(continue_card==cached_card && continue_tv==cached_tv && !cont_tex_ok && !notes_present);
 room_tv();assert(card_tex_ok && reads==old_reads); // first reentry picture, no worker result
 cont_request_refresh();cont_poll();cont_request_refresh();run();assert(!cont_poll() && queued && cont_ok && uploads==2); // obsolete snapshot discarded
 run();assert(cont_poll() && uploads==3 && deletes==1);
 cont_request_refresh();cont_poll();int before=reads;cancelled=true;run();assert(!cont_poll() && reads==before && cont_ok); // shutdown, no SD
 cancelled=false;cont_request_refresh();cont_poll();stop_missing=true;before=launches;run();assert(!cont_poll() && launches==before && cont_ok); // cancellation between operations
 cancelled=stop_missing=false;shell.legacy_continue=NULL;shell.continue_path=continue_by_path;
 cont_request_refresh();assert(!cont_poll());run();assert(cont_poll() && cont_saved==43);
 shell.continue_capture=NULL;unique=true;
 int before_probes=probes,before_missing_checks=missing_checks;
 cont_request_refresh();assert(!cont_poll());run();assert(cont_poll() && cont_saved==43);
 assert(probes==before_probes && missing_checks==before_missing_checks);
 u16 *last_picture=continue_pixels;
 assert(home_release_cache() && continue_pixels==last_picture && continue_picture && !continue_tv && !continue_card && !continue_work);
 assert(continue_pixels[0]==123);free(continue_pixels);continue_pixels=NULL;free(jobs);free(low_jobs);
 { // no picture: the TV asks for the cover of the worker's system, and nothing probes the game file here
  bool picture=continue_picture,tex=cont_tex_ok;assert(cont_ok);int before=probes;
  continue_picture=false;cont_tex_ok=false;room_tv_key[0]=0;room_tv();
  assert(covers_asked==(const void *)continue_system && continue_system && probes==before);
  continue_picture=picture;cont_tex_ok=tex;room_tv_key[0]=0;
 }
 { // the permanent picture buffer (boot): every publish copies into it, so the picture kept across games
   // never moves to a fresh heap address after a game
  free(continue_pixels);continue_pixels=NULL;home_continue_init();u16 *fixed=continue_pixels;assert(fixed && continue_pixels_fixed);
  cont_request_refresh();assert(!cont_poll());run();assert(cont_poll() && continue_pixels==fixed);
  assert(home_release_cache() && continue_pixels==fixed);
  cont_request_refresh();assert(!cont_poll());run();assert(cont_poll() && continue_pixels==fixed);
 }
 static const char *const playlists[]={BBP_CACHE_DIR "/m3u/Moved.m3u", BBP_LEGACY_PLAYLIST_DIR "/Moved.m3u"};
 for(unsigned i=0;i<sizeof(playlists)/sizeof(*playlists);i++) { // Old and new generated playlists can be rebuilt.
  strcpy(g_cfg.last_game_path,playlists[i]);
  strcpy(g_cfg.last_game_save,"Moved (Disc 1)");
  shell.legacy_continue=&legacy_ops;shell.continue_capture=capture;unique=false;
  missing=true;ready=false;match_key=true;
  int before=launches;
  cont_request_refresh();(void)cont_poll();assert(queued);run();   /* (another game is asked for: the old tile stops being a target at once) */
  assert(!cont_poll() && !queued && cont_ok && continue_wait_catalog && !home_continue_ready() && launches==before);
  assert(!cont_poll() && !queued && launches==before);
  ready=true;assert(!cont_poll() && queued);run();
  assert(cont_poll() && cont_ok && cont_saved==42 && launches==before+1);
  assert(!continue_wait_catalog && !queued && !strcmp(cont_path,"new.cue"));
 }
 // Any other entry to Home (no game ended since the last read) asks at once, whatever else the writer's thread does
 // (the menu music read after a start must not hold the Continue tile); a game that ended since waits for the writer.
 later_idle=false;cont_request_refresh();assert(!cont_poll() && queued);run();assert(cont_poll());
 save_epoch++;cont_request_refresh();assert(!cont_poll() && !queued);later_idle=true;assert(!cont_poll() && queued);run();assert(cont_poll());
 // A write queued while Home is already up (a PlayStation auto-save, a retry that succeeded) asks again once it is done,
 // with no new request from Home; a read that began before it is dropped, not shown
 later_idle=false;save_epoch++;assert(!cont_poll() && !queued);later_idle=true;assert(!cont_poll() && queued);
 save_epoch++;run();assert(!cont_poll() && queued);   /* read began before the last write was queued: dropped, asked again */
 run();assert(cont_poll() && cont_ok);
 // Continue for game A is on screen; game B is started and its write is slow: the tile is no launch target (it would
 // start A) until B's own read is in
 {char a_path[512],a_title[512];strcpy(a_path,g_cfg.last_game_path);strcpy(a_title,g_cfg.last_game);match_key=false;
  strcpy(g_cfg.last_game_path,"b.cue");save_epoch++;later_idle=false;cont_request_refresh();
  assert(!cont_poll() && cont_ok && !home_continue_ready() && !queued);
  for(int i=0;i<60;i++)assert(!cont_poll() && cont_ok && !home_continue_ready() && !queued);
  later_idle=true;assert(!cont_poll() && queued);
  strcpy(g_cfg.last_game_path,a_path);cont_request_refresh();match_key=true;   /* back to A before B's read ends: B's result is dropped */
  run();assert(!cont_poll() && cont_ok && !home_continue_ready() && queued);run();assert(cont_poll() && cont_ok);}   /* the cancelled read is dropped; A's own read publishes */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 // A moved PlayStation game: Home shows the Active slot its own read named (Slot 2, pills of Slots 1 and 2) with the
 // picture read beside that slot's Continue point, not the generic slot picture; its launch carries Slot 2 as shown
 shell.legacy_continue=&ps1_slot_ops;slot_pictures=0;continue_toss_armed_count=0;
 cont_request_refresh();assert(!cont_poll() && queued);run();assert(cont_poll() && cont_ok);
 assert(continue_toss_armed_count==1 && !continue_toss_on);
 assert(home_cont_slot==2 && occupied_seen==0x83 && home_slot==2 && continue_picture && continue_pixels[0]==123 && !slot_pictures);
 // a 0.9.5 game (no folder: the read names no slot): no slot shown, nothing kept from the last read; its own picture
 shell.legacy_continue=&legacy_ops;
 cont_request_refresh();assert(!cont_poll() && queued);run();assert(cont_poll() && cont_ok);
 assert(home_cont_slot==0 && occupied_seen==0 && continue_picture && continue_pixels[0]==123 && !slot_pictures);
 puts("Continue: a PlayStation slot's own read names the slot Home shows and keeps that slot's picture; a 0.9.5 read names none PASS");
#endif
 shell.continue_capture=NULL;g_cfg.last_game_path[0]=0;
 moving_saves=true;cont_request_refresh();assert(!cont_poll() && cont_ok && queued);
 run();assert(!cont_poll() && cont_ok && !queued && !home_continue_ready());
 moving_saves=false;assert(!cont_poll() && cont_ok && queued);
 moving_saves=true;cont_request_refresh();run();assert(!cont_poll() && cont_ok && queued);
 moving_saves=false;run();assert(!cont_poll() && cont_ok && queued); // even if the move ends before the overlapping read is published
 run();assert(cont_poll() && continue_answered && !cont_ok && !home_continue_ready());
 assert(home_release_cache());
 free(continue_pixels);continue_pixels=NULL;
 puts("Continue: async entry/reveal, last snapshot retained through gameplay, moved path, stale result, unavailable worker, cancellation, permanent picture buffer PASS");
}
'''
with tempfile.TemporaryDirectory() as td:
 index=(root/'app/ui/bb_index.c').read_text()
 a=index.index('bool bb_index_visible_checkpoint(void)');b=index.index('/* At most one job',a)
 checkpoint=index[a:b]
 helper=home[home.index('static void cont_capture_prefix('):home.index('#include "home_continue.inc"')]
 p=Path(td);(p/'test.c').write_text(prefix+checkpoint+helper+source+home[home.index("void leave(void)"):home.index("static void launch_leave(void)")]+home[home.index("static void room_tv(void)"):home.index("static void room_tv_poll(")]+main)
 subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-Wno-format-truncation','-fsanitize=address,undefined','-I'+str(root/'include/breadbox'),str(p/'test.c'),str(root/'app/services/bb_paths.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)

# home_note_game after a launch the save service stopped (a refused Continue): config.ini and the Room's last game
# stay byte for byte; an ordinary launch still notes the game.
gate=(root/'app/ui/home_gate.c').read_text()
note_start=gate.index('void home_note_game(')
note=gate[note_start:gate.index('\n}\n',note_start)+3]
note_test=r"""
#include "ui_format.h"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
static struct {char last_game_path[512],last_game_state[512],last_game[512],last_game_save[512];} g_cfg;
static bool stopped;static int saves,refreshes;
static bool bb_save_stopped(void){return stopped;}
static void home_clean_title(const char *s,char *out,size_t n){snprintf(out,n,"%s",s);}
static void config_save(void){saves++;FILE *f=fopen("config.ini","w");assert(f);fprintf(f,"last_game_path=%s\n",g_cfg.last_game_path);fclose(f);}
static void cont_request_refresh(void){refreshes++;}
"""+note+r"""
static long bytes(char *out,long cap){FILE *f=fopen("config.ini","rb");assert(f);long n=(long)fread(out,1,(size_t)cap,f);fclose(f);return n;}
int main(void)
{
 home_note_game("sdmc:/roms/a.gba","a","Game A","gba-continue");assert(saves==1);
 char was[256],now[256];long n=bytes(was,256);
 stopped=true;home_note_game("sdmc:/roms/b.gba","b","Game B","gba-continue");
 assert(saves==1 && refreshes==1 && bytes(now,256)==n && !memcmp(was,now,(size_t)n) && !strcmp(g_cfg.last_game_path,"sdmc:/roms/a.gba"));
 stopped=false;home_note_game("sdmc:/roms/b.gba","b","Game B","gba-continue");assert(saves==2 && !strcmp(g_cfg.last_game,"Game B"));
 puts("Room's last game: a launch stopped at a refused Continue leaves config.ini byte for byte; an ordinary one notes the game PASS");
}
"""
with tempfile.TemporaryDirectory() as td:
 p=Path(td);(p/'note.c').write_text(note_test)
 subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(root/'include/breadbox'),str(p/'note.c'),'-o',str(p/'note')],check=True)
 subprocess.run([str(p/'note')],check=True,cwd=td)
