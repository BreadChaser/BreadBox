/* Run the production pause/drain, menu release and session entry with a clock port. */
#define COVERS_FAKE_TIME
#define COVERS_LOG_CAPTURE
#include "sdk.h"
#include "video_close.h"
#include "bb_registry.h"
#include "gba_saveid.h"
#include "../../../systems/ps1/ps1_launch_routes.h"
static u64 now, settle_at, event_at, index_until, gpu_until, clock_limit;
static int held, event, releases, core_entries, game_frames, identifications;
static bool identify_ok=true;
static bool index_complete=true;
extern void gba_capture_launch(const char *);
static char wait_log[4096];
void log_printf(const char *fmt,...)
{va_list ap;va_start(ap,fmt);vsnprintf(wait_log+strlen(wait_log),sizeof(wait_log)-strlen(wait_log),fmt,ap);va_end(ap);}
static bool import_live, update_live, index_stopping, writer_blocked;
static unsigned index_restarts, import_resumes, index_stop_while_busy;
u64 osGetTime(void) {return now;}
#include "implementation.h"
#include <pthread.h>
#include <sched.h>
#undef BB_VERSION
#undef PSX3D_DIR
#include "../../../include/breadbox/app_config.h"
#include "bb_save.h"
#include "bb_final.h"
psx3d_config g_cfg;
bool breadbox_import_pause(void){return !import_live;}
void breadbox_import_resume(void){import_resumes++;}
bool breadbox_import_busy(void){return import_live;}
bool bb_update_installing(void){return false;}
bool bb_update_committed(void){return false;}
bool bb_update_net_busy(void){return update_live;}
bool bb_update_net_stop(void){return !update_live;}
static void svcSleepThread(long long ns)
{
 now+=ns/1000000;
 assert(!clock_limit || now<=clock_limit);
 if(settle_at && now>=settle_at){import_live=update_live=false;covers_busy_workers=0;}
 if(event_at && now>=event_at){
  event_at=0;
  switch(event){
  case 1:keys_down=KEY_B;break;
  case 2:closing=true;break;
  case 3:gpu_right=false;break;
  case 4:home_rejected=true;break;
  case 5:gpu_right=false;break;
  case 6:case 7:keys_down=keys_held=KEY_TOUCH;break;   /* a tap, wherever Cancel is */
  case 8:keys_down=KEY_TOUCH;hold_on=true;break;   /* a finger that lands as the card comes up and stays */
  }
 }
}
static bool cart_cover(int index,bb_cover_item *out){(void)index;(void)out;return false;}
static bool hold_library;   /* the PS1 library's mid-scan cover hold, dropped by its release_menu */
static void shell_release(void){assert(!held || settle_at);releases++;if(hold_library)covers_library_end_launch();}
static bb_run_result run_core(const bb_launch *l,char *error,size_t cap)
{
 (void)error;(void)cap;
 assert(index_stopping);
 gba_legacy_game game;
 if(index_complete){
  assert(gba_legacy_library(l->path,0,&game)==1 && !strcmp(game.path,"test.gba"));
  assert(gba_legacy_library(l->path,1,&game)==0);
 } else assert(gba_legacy_library(l->path,0,&game)==-1);
 if(hold_library)assert(covers_paused && !import_resumes && !library_changes);   /* covers stay asleep in the game */
 game_frames++;
 return BB_RUN_QUIT;
}
static bool identify(const char *path,const bb_entry *e,bb_content_id *id,char *error,size_t cap)
{
 (void)path;(void)e;(void)id;
 assert(!writer_blocked && index_stopping);
 identifications++;
 if(!identify_ok)snprintf(error,cap,"Game unreadable.");
 return identify_ok;
}
static const char *const extensions[]={"gba",NULL};
/* a row's file that is gone, or one that exists and no system recognises ("bad"), is refused by the probe as a real one is */
static bb_probe_result probe_name(const bb_probe_input *in,bb_entry *out){(void)out;return strstr(in->path,"gone")||strstr(in->path,"bad")?BB_PROBE_NO:BB_PROBE_YES;}
static const bb_shell_ops shell={.release_menu=shell_release,.capture_launch=gba_capture_launch};
const bb_system_t bb_system_gba={.abi=BB_SYSTEM_ABI,.id="gba",.extensions=extensions,.models=BB_MODEL_ALL,.probe=probe_name,.identify=identify,.run=run_core,.shell=&shell,.cover_item=cart_cover,.logo_url="https://example.invalid/logo.png"};
const bb_system_t *const bb_systems[]={&bb_system_gba};
const unsigned bb_system_count=1;
const bb_system_t *bb_system_by_id(const char *id){(void)id;return &bb_system_gba;}
bool bb_index_complete(void){return !index_stopping && index_complete;}
bb_index_status_t bb_index_status(void){return bb_index_complete()?BB_INDEX_COMPLETE:BB_INDEX_IDLE;}
unsigned bb_index_generation(void){return 1;}
int bb_index_count(const bb_system_t *s){return s==&bb_system_gba && bb_index_complete();}
bool bb_index_get(const bb_system_t *s,int i,char *p,size_t cap,bb_entry *e)
{
 if(!bb_index_count(s) || i!=0)return false;
 assert(snprintf(p,cap,"test.gba")<(int)cap);
 if(e){strcpy(e->title,"Test");strcpy(e->key,"gba-TEST-00000000");}
 return true;
}
int bb_platform_count(const bb_system_t *s){(void)s;return 0;}
bool bb_platform_budget(const bb_system_t *s){(void)s;return true;}
bool bb_platform_claim(const bb_system_t *s){(void)s;core_entries++;return true;}
void bb_platform_drop(void){}
void bb_platform_restore_menu(void){index_stopping=false;}
#define RELEASE(name) void name(void){releases++;}
RELEASE(bb_last_picture_release)
bool bb_shelf_back_poll(const char *game,uint8_t **pixels,int *w,int *h)
{assert(!game && !pixels && !w && !h);return false;}
void bb_index_stop_request(void)
{
 if(import_live || update_live || covers_busy_workers || writer_blocked)index_stop_while_busy++;
 index_stopping=true;
}
bool bb_index_shutdown_done(void){assert(index_stopping);return now>=index_until;}
static unsigned rescans;static char rescan_root[64];
void bb_index_start(const char *root,bool refresh)
{
 if(!index_stopping){assert(refresh);rescans++;snprintf(rescan_root,sizeof rescan_root,"%s",root);return;}   /* a re-scan asked for by start_game */
 (void)root;(void)refresh;index_restarts++;index_stopping=false;
}
bool video_gpu_poll_idle(void){assert(gpu_right);return now>=gpu_until;}
RELEASE(music_unload)
RELEASE(icons_release)
static int menu_fonts,menu_notes;
void libui_release_menu(void){menu_fonts++;releases++;}
void bb_whatsnew_exit(void){menu_notes++;releases++;}
RELEASE(shelf_release)
void shelf_kept_colors_seat(void){}
RELEASE(shelf_scene_grain_release)
RELEASE(statsview_release)
RELEASE(ui_mark_release)
RELEASE(room_scene_release)
RELEASE(room_hands_release)
RELEASE(room_scene_tv_maps_release)
void bb_home_image_release(void){bb_whatsnew_exit();releases++;}
RELEASE(bb_ingame_image_release)
bool home_release_cache(void){releases++;return true;}
void bb_mem_probe(const char *s,const bb_system_t *sys){(void)s;(void)sys;}
void room_pace_return_start(void){}
/* Actual menu, prepared core and adapter entries are compiled from their translation units. */
#define APP_NAME "BreadBox"
#include "../../../include/breadbox/bb_platform.h"
int bb_remote_slot,bb_remote_stereo;
static unsigned save_questions;
static bool discard_save,queue_during_question;
static void queue_dialog_writer(void);
static u64 answer_delay;
void playlog_flush_now(void){assert(0);}
bool envIsHomebrew(void){return false;}
static Thread threadGetCurrent(void){return NULL;}
void log_begin_exit(void){}
void bb_platform_exit_terminal(void){assert(0);}
static unsigned config_saves;
void config_save(void){config_saves++;}   /* the launch asks for any unwritten settings first */
void ui_confirm_ok(const char *title,const char *body,bool game)
{(void)title;(void)body;(void)game;assert(0);}
bool ui_confirm_choice(const char *title,const char *body,const char *yes,const char *no,bool game);
bool ui_confirm_destructive(const char *t,const char *m,const char *a,const char *b,bool g){return ui_confirm_choice(t,m,a,b,g);}
bool ui_confirm_choice(const char *title,const char *body,const char *yes,const char *no,bool game)
{
 (void)body;
 assert(gpu_right && !game);
 if(++save_questions==1){
  assert(!strcmp(title,"Not saved") && !strcmp(yes,"A  Try again") && !strcmp(no,"B  Start anyway"));
  now+=answer_delay;
  return false;
 }
 assert(save_questions==2 && !strcmp(title,"Lose the progress?"));
 if(queue_during_question)queue_dialog_writer();
 return discard_save;
}
bool ui_confirm_notice(const char *title,const char *body,const char *yes,const char *no,bool game)
{assert(no);return ui_confirm_choice(title,body,yes,no,game);}
void ui_postcard_failure_sync(bool closing){(void)closing;}
#include "../../../platform/3ds/bb_platform_saves.c"
static bool aptIsActive(void){return gpu_right;}
static bool jump_home;static bool aptShouldJumpToHome(void){return jump_home;}
static unsigned wait_frames;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
static unsigned folder_frames;
static bool folder_cancel_on_draw;
#endif
/* The shared mapping (r15_progress_touch) puts a tap on the Cancel button at B; the host has no screen to tap. */
u32 r15_progress_touch(u32 keys){return keys&KEY_TOUCH?(keys&~KEY_TOUCH)|KEY_B:keys;}
void bb_launch_wait_frame(const char *what, unsigned waited_ms)
{
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 if(!what || !strcmp(what,"Preparing save folder")){
  __atomic_add_fetch(&folder_frames,1,__ATOMIC_RELEASE);
  if(folder_cancel_on_draw)keys_down=KEY_B;
  sched_yield();
  return;
 }
#endif
 assert(what && waited_ms>=250);
 wait_frames++;
 svcSleepThread(10000000);
}
static bool queue_full;
static bool try_later(bb_later_kind kind,void (*fn)(void *),void *arg){return !queue_full && bb_later_try(kind,fn,arg);}
#define BB_CART_WAIT_TEST
#define bb_later_try try_later
#define launch_error wait_error
#include "../../../platform/3ds/bb_launch_wait.c"
#undef launch_error
#undef bb_later_try
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
static const bbm_resync_policy *installed_policy;
void bbm_set_launch_resync_policy(const bbm_resync_policy *policy){installed_policy=policy;}
/* The first-play fast path (app/services/bb_first_folder.c) has its own suite (tests/first_start): here every first
 * folder takes the wait. */
bbp_first_folder *bbp_first_folder_prepare(char *out,size_t cap,const bbp_folder_owner *owner){(void)out;(void)cap;(void)owner;return NULL;}
void bbp_first_folder_discard(bbp_first_folder *job){assert(!job);}
void bbp_first_folder_run(void *job){(void)job;abort();}
bool bbp_publish_game_folder(char *out,size_t cap,const bbp_folder_owner *owner)
{
 assert(owner && bb_writers_busy());
 while(__atomic_load_n(&folder_frames,__ATOMIC_ACQUIRE)<3)sched_yield();
 return snprintf(out,cap,"published")<(int)cap;
}
static void note_launch_folder(void *out){*(bool *)out=true;}
static bool slow_identity(void *arg,bb_cart_cancel cancel,void *ctx)
{
 assert(!pthread_equal(pthread_self(),*(pthread_t *)arg));
 while(!cancel(ctx))sched_yield();
 return false;
}

static bool same_thread_identity(void *arg,bb_cart_cancel cancel,void *ctx)
{
 (void)cancel;(void)ctx;
 return pthread_equal(pthread_self(),*(pthread_t *)arg);
}

static void cancel_identity(void)
{
 pthread_t menu=pthread_self();
 folder_cancel_on_draw=true;
 __atomic_store_n(&folder_frames,0,__ATOMIC_RELEASE);
 assert(!bb_cart_identity_wait(slow_identity,&menu,NULL,NULL));
 queue_full=true;
 assert(bb_cart_identity_wait(same_thread_identity,&menu,NULL,NULL));
 queue_full=false;
 assert(__atomic_load_n(&folder_frames,__ATOMIC_ACQUIRE)>0);
 bb_save_settle();
 folder_cancel_on_draw=false;
 keys_down=0;
 __atomic_store_n(&folder_frames,0,__ATOMIC_RELEASE);
 puts("launch: a cold cartridge identity runs on the worker and Back stops its read");
}

static void empty_folder_wait(void)
{
 bbp_folder_owner owner={0};
 char path[32];
 bool recorded=false;
 assert(bb_launch_after_folder(note_launch_folder,&recorded)==0 && !recorded);
 assert(bbm_publish_empty_wait(path,sizeof path,&owner)==1 && !strcmp(path,"published"));
 assert(__atomic_load_n(&folder_frames,__ATOMIC_ACQUIRE)>=3);
 bb_save_settle();
 assert(bb_launch_after_folder(note_launch_folder,&recorded)==1 && recorded);
 assert(bb_launch_after_folder(note_launch_folder,&recorded)==0);
 bb_save_settle();
 __atomic_store_n(&folder_frames,0,__ATOMIC_RELEASE);
 folder_cancel_on_draw=true;
 assert(bbm_publish_empty_wait(path,sizeof path,&owner)==-1 && !strcmp(path,"published"));
 assert(bb_launch_after_folder(note_launch_folder,&recorded)==0);
 bb_save_settle();
 folder_cancel_on_draw=false;
 keys_down=0;
 puts("launch: empty folder keeps drawing, commits before returning, and Cancel stops the launch");
}
/* A moved game's comparison (a worker) waits under the drain's own Cancel: B, HOME, closing, the GPU or focus lost. */
static void first_move_wait_cancel(void)
{
 bb_launch_pump_install();
 assert(installed_policy && installed_policy->pump && installed_policy->cancel);
 closing=false;gpu_right=true;jump_home=false;keys_down=0;
 assert(!installed_policy->cancel(installed_policy->ctx));
 keys_down=KEY_B;assert(installed_policy->cancel(installed_policy->ctx));
 jump_home=true;assert(installed_policy->cancel(installed_policy->ctx));jump_home=false;
 gpu_right=false;assert(installed_policy->cancel(installed_policy->ctx));gpu_right=true;
 closing=true;assert(installed_policy->cancel(installed_policy->ctx));closing=false;
 assert(!installed_policy->cancel(installed_policy->ctx));
 puts("launch: a comparison worker's wait is canceled by B, HOME, closing and a lost GPU, as the drain is");
 cancel_identity();
 empty_folder_wait();
}
#endif

bool __real_bb_save_settle_timeout(uint64_t timeout);
bool __wrap_bb_save_settle_timeout(uint64_t timeout)
{
 assert(!writer_blocked || timeout==0);
 return __real_bb_save_settle_timeout(timeout);
}
bool dev_remote_game(void){return false;}
void dev_game_ended(bool ok){(void)ok;}
#if BB_PS1_FOLDERS
/* the folder build's end of a PlayStation start (ps1_launch_route.c, resident module): no session here */
__attribute__((weak)) void ps1_launch_ended(bool ok){(void)ok;}
#endif
/* saveid.c: the owner decision before the core opens (readable here) */
void dev_game_refused(const char *why){(void)why;}
static const char saveid_refusal_title[]="Could not start the game",saveid_refusal_text[]="(the refusal)";
static bool saveid_preflight(const char *p,const char *b){(void)p;(void)b;return true;}
static int plays;static bool went_back=true;
static void breadbox_played_system(const bb_system_t *sys,const char *path){(void)sys;(void)path;plays++;}
static bool bb_continue_went_back_take(void){return went_back;}
static void bb_pause_quit_clear(void){}   /* the shortcut session's Quit mark (bb_pause.c) */
static bool bb_pause_last_picture(const char *path){(void)path;return false;}
static void bb_last_picture_from_screen(const char *path){(void)path;}
static void room_walls_game_ended(const bb_system_t *sys,const char *p,const char *t){(void)sys;(void)p;(void)t;}

static char launch_error[384];
static int sw_state;
static bool bios_launch_prepared;
static bool emu_continue_now,emu_launch_home_continue;
static int emu_launch_postcard,clip_requested=-1;
const bb_system_t *bb_session_system(void);
static bool bb_exec_held(void){return true;}
static bool bb_ps1_exec_held(void){return true;}   /* its own test: tests/arena/sdk.c */
static void ps1_bios_launch_scope(bool entering){assert(bios_launch_prepared != entering);bios_launch_prepared=entering;}
static bool run_game(const char *path,const char *save,const char *title)
{(void)path;(void)save;(void)title;assert(bios_launch_prepared);game_frames++;return true;}
static const char *emu_load_error(void){return "test disc failure";}
static bool emu_launch_failed(void){return false;}
static void cards_end(void){}
#define ADAPTER
#define bb_session_system() (&bb_system_gba)
#include "page_turn.h"
#include "ui_words.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* The folder build ends the game's reservation after a launch (bb_progress_owner.c): none is taken here. */
void bbp_session_end(void) {}
/* Save Slots: the launch's one look at the slots (bb_slot_overlay.c) has no slot folder here: the launch goes on. */
#include "bb_gen.h"
int bb_save_slots_prelaunch(const bb_system_t *system, const char *path, unsigned slot)
{ (void)system; (void)path; (void)slot; return 0; }
const char *bb_slot_ui_failure(int result) { (void)result; return ""; }
#endif
#include "bb_postcard_launch.h"
const bb_postcard_launch *bb_card_postcards_request(const char *path) { (void)path; return NULL; }
void bb_card_postcards_scope(const bb_postcard_launch *postcard) { (void)postcard; }
void bb_card_postcards_clear(void) {}
static bool foreground;
bool bb_loading_active(void){return foreground;}
bool bb_loading_visible(void){return foreground;}
void bb_loading_begin(const char *title,const char *path){(void)title;assert(path && !foreground);foreground=true;}
void bb_loading_tick(bool cancel){assert(foreground && !cancel);}
void bb_loading_report(unsigned at,unsigned limit,unsigned ms,bool cancel){assert(at<limit && ms && !cancel);}
void bb_loading_end(void){assert(foreground);foreground=false;}
#include "launch-entry.inc"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#define start_game(path, save_name, title, resume) start_game(path, save_name, title, resume, 0)   /* the Active slot */
#endif
#undef bb_session_system
static void ps1_adapter_attempt(void)
{
 bb_launch l={.path="test.cue",.slot=-1};
 char error[384];
 assert(run(&l,error,sizeof(error))==BB_RUN_QUIT);
 assert(!bios_launch_prepared);
}

static pthread_mutex_t writer_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t writer_changed=PTHREAD_COND_INITIALIZER;
static bool writer_entered;
static void stalled_save(void *arg)
{
 pthread_mutex_lock(&writer_lock);
 writer_entered=true;
 pthread_cond_signal(&writer_changed);
 while(writer_blocked)pthread_cond_wait(&writer_changed,&writer_lock);
 pthread_mutex_unlock(&writer_lock);
 assert(bb_final_write(*(int *)arg));
}
static int dialog_ticket;
static void queue_dialog_writer(void)
{
 char *data=malloc(4);assert(data);memcpy(data,"late",4);
 safe_format_t format={.size=4};
 dialog_ticket=bb_final_take("dialog-writer.sav",&format,data,0,0);
 assert(dialog_ticket>=0);
 writer_blocked=true;
 bb_later(BB_JOB_STATE,stalled_save,&dialog_ticket);
}

static void finish_test_writer(void)
{
 pthread_mutex_lock(&writer_lock);
 writer_blocked=false;
 pthread_cond_signal(&writer_changed);
 pthread_mutex_unlock(&writer_lock);
 bb_save_settle();
}

/* show_error ignores an empty message. Back keeps the menu, its selection
 * and the outstanding work alive, including an actual blocked save below. */
static void back_to_menu(void)
{
 now=releases=core_entries=0;
 event=1;event_at=30;
 assert(!start_game("test.gba",NULL,NULL,false));
 assert(now==30 && !launch_error[0] && !bb_launch_wait_error());
 assert(!releases && !core_entries && !bb_session_active() && !index_stopping && !covers_paused);
 event=0;
}

static void writer_deadline(void)
{
 char *data=malloc(5);assert(data);memcpy(data,"owned",5);
 safe_format_t format={.size=5};
 int ticket=bb_final_take("pending.sav",&format,data,0,0);
 assert(ticket>=0);
 writer_blocked=true;
 bb_later(BB_JOB_STATE,stalled_save,&ticket);
 pthread_mutex_lock(&writer_lock);
 while(!writer_entered)pthread_cond_wait(&writer_changed,&writer_lock);
 pthread_mutex_unlock(&writer_lock);

 back_to_menu();
 assert(bb_final_status("pending.sav",NULL)==BB_FINAL_QUEUED);
 /* Covers consume most of the same launch deadline. The real writer stays
  * blocked until the controller returns, keeping both its thread and bytes. */
 wait_frames=0;
 now=0;settle_at=60000;covers_busy_workers=1;
 releases=core_entries=game_frames=identifications=0;
 unsigned early_stops=index_stop_while_busy, prev_restarts=index_restarts;
 assert(!start_game("test.gba",NULL,NULL,false));
 assert(index_stop_while_busy==early_stops+1 && index_restarts==prev_restarts+1);
 assert(now==COVERS_STOP_DEADLINE_MS && !releases && !core_entries && !game_frames && !identifications);
 assert(wait_frames>0);
 assert(!bb_session_active() && bb_final_status("pending.sav",NULL)==BB_FINAL_QUEUED);
 assert(strstr(launch_error,"Still saving") && strstr(launch_error,"Try again in a moment."));
 assert(access("pending.sav",F_OK)!=0);

 finish_test_writer();
 FILE *f=fopen("pending.sav","rb");char bytes[5];
 assert(f && fread(bytes,1,5,f)==5 && !memcmp(bytes,"owned",5));
 fclose(f);
 now=settle_at=0;
 assert(start_game("test.gba",NULL,NULL,false));
 assert(plays==0);   /* Back at the Continue question, and every failed start before it: no play recorded */
 went_back=false;
 assert(now==0 && core_entries==1 && game_frames==1 && identifications==1 && releases>0);
}

static void launch_save_answers(void)
{
 int initial_plays=plays;
 const char *path="failed-launch.sav";
 char *data=malloc(4);assert(data);memcpy(data,"kept",4);
 safe_format_t format={.size=4};
 int ticket=bb_final_take(path,&format,data,0,0);assert(ticket>=0);
 bb_final_defer_failed(ticket);

 now=settle_at=0;
 save_questions=0;discard_save=false;answer_delay=0;
 releases=core_entries=game_frames=0;
 assert(!start_game("test.gba",NULL,NULL,false));
 assert(plays==initial_plays);
 assert(save_questions==2 && now==0 && !launch_error[0]);
 assert(!releases && !core_entries && bb_final_status(path,NULL)==BB_FINAL_FAILED);

 /* Background work still shares its budget. Only time on the questions is
  * excluded, so more than 65 seconds reading the first one cannot time out. */
 save_questions=0;discard_save=true;answer_delay=70000;
 settle_at=60000;covers_busy_workers=1;
 index_until=133000;
 assert(start_game("test.gba",NULL,NULL,false));
 assert(plays==initial_plays+1);went_back=true;   /* a game that ran is recorded once */
 assert(now==133000 && save_questions==2 && releases && core_entries==1 && game_frames==1);
 assert(!bb_save_final_failed() && access(path,F_OK)!=0);
 index_until=0;
 /* A frame of the question can also enqueue new work. An explicit discard
  * must wait for that owner up to the existing deadline, with no second ask. */
 data=malloc(4);assert(data);memcpy(data,"kept",4);
 ticket=bb_final_take(path,&format,data,0,0);assert(ticket>=0);
 bb_final_defer_failed(ticket);
 now=settle_at=answer_delay=0;
 queue_during_question=true;save_questions=0;
 releases=core_entries=game_frames=0;
 assert(!start_game("test.gba",NULL,NULL,false));
 assert(save_questions==2 && now==COVERS_STOP_DEADLINE_MS && !releases && !core_entries);
 assert(bb_final_status(path,NULL)==BB_FINAL_FAILED);
 assert(bb_final_status("dialog-writer.sav",NULL)==BB_FINAL_QUEUED);
 finish_test_writer();
 assert(bb_final_status("dialog-writer.sav",NULL)==BB_FINAL_WRITTEN);
 bb_save_final_discard();
 puts("Start anyway asks once, Back keeps the save, and slow answers do not consume the launch deadline PASS");
}

/* A logo decode in flight is busy work: the launch drain must not call it drained, and the result is published
 * before the drain can finish (covers_release_logos then frees it; nothing decoded rides through the game). */
uint32_t *__real_covers_mark_decode(const char *file, int max, int *ow, int *oh);
static int logo_decodes;
static bool logo_before_thumbs;
uint32_t *__wrap_covers_mark_decode(const char *file, int max, int *ow, int *oh)
{
 (void)file;(void)max;
 logo_decodes++;
 if(logo_before_thumbs) {   /* after a game the logo on the card comes before the second-long small covers read */
  assert(!covers_thumbs_loaded && !covers_thumbs_loading && covers_busy_workers==1);
  __atomic_store_n(&covers_lanes[0].stop,true,__ATOMIC_RELEASE);
  *ow=*oh=4;return calloc(16,4);
 }
 assert(covers_busy_workers==1 && covers_stop_pending() && covers_paused);   /* a launch now waits for it */
 __atomic_store_n(&covers_lanes[0].stop,true,__ATOMIC_RELEASE);
 *ow=*oh=4;return calloc(16,4);
}
static void logo_work_is_busy(void)
{
 covers_paused=true;covers_busy_workers=0;import_live=update_live=false;
 covers_logos[0]=(covers_logo_state){.have=true,.checked=true,.wanted=true};
 cover_lane *lane=&covers_lanes[0];
 lane_work work;
 covers_lock();
 lane_claim(lane,&work);
 LightLock_Unlock(&covers_list_lock);
 assert(work.logo<0 && !logo_decodes && !covers_busy_workers);

 bool thumbs_loaded=covers_thumbs_loaded, own_pngs_ok=covers_own_pngs_ok;
 covers_thumbs_loaded=covers_own_pngs_ok=true;
 covers_paused=false;
 covers_worker_main(NULL);
 __atomic_store_n(&lane->stop,false,__ATOMIC_RELEASE);
 covers_thumbs_loaded=thumbs_loaded;
 covers_own_pngs_ok=own_pngs_ok;
 assert(logo_decodes==1 && covers_logos[0].px && covers_busy_workers==0 && !covers_logos[0].loading);
 assert(!covers_stop_pending());   /* drained only after the logo was published */
 assert(!covers_logo_due(&bb_system_gba));   /* decoded: nothing to wait for */
 covers_release_logos();   /* the request stays: after the game the logo is read before the small covers */
 assert(!covers_logos[0].px && covers_logos[0].wanted && covers_logos[0].have && covers_logos[0].checked);
 covers_thumbs_loaded=false;
 logo_decodes=0;logo_before_thumbs=true;
 bool own=covers_own_pngs_ok;covers_own_pngs_ok=true;covers_paused=false;
 covers_worker_main(NULL);
 __atomic_store_n(&lane->stop,false,__ATOMIC_RELEASE);
 covers_own_pngs_ok=own;logo_before_thumbs=false;
 assert(logo_decodes==1 && covers_logos[0].px && !covers_thumbs_loaded && !covers_busy_workers);
 covers_thumbs_loaded=thumbs_loaded;
 covers_release_logos();
 assert(covers_logo_due(&bb_system_gba));   /* freed by the launch, its file still on the card: a return waits */
 covers_logos[0].have=false;
 assert(!covers_logo_due(&bb_system_gba));   /* no file: only a download could bring it, a return never waits */
 covers_logos[0].checked=false;
 assert(covers_logo_due(&bb_system_gba));   /* not looked for yet */
 covers_logos[0]=(covers_logo_state){0};
}

/* The PS1 library's release_menu ends its mid-scan cover hold at a launch: the cover workers and the importer
 * stay paused through the game (covers_library_end would resume them, which the Old 3DS caught as a 1.6 MiB
 * thumbnail load and the 4.25 MiB importer running during play). */
static void launch_drops_library_hold(void)
{
 covers_resume();
 assert(!covers_paused && covers_library_try_begin() && library_changes==1);
 now=settle_at=0;covers_busy_workers=0;import_live=update_live=false;import_resumes=0;hold_library=true;
 assert(start_game("test.gba",NULL,NULL,false));
 hold_library=false;
 assert(!library_changes && covers_paused && !import_resumes);
 covers_resume();   /* the menu's return resumes them as usual */
 assert(!covers_paused && import_resumes==1);
}

int main(void)
{
 covers_init();
 for(held=1;held<=5;held++){
  now=0;releases=core_entries=game_frames=0;wait_log[0]=0;
  import_live=held==1;update_live=held==2;covers_busy_workers=held==3;
  if(held==4)LightLock_Lock(&covers_list_lock);
  if(held==5)LightLock_Lock(&covers_lanes[0].lock);
  covers_slots[0].pixels=malloc(4);u8 *pixels=covers_slots[0].pixels;
  assert(!start_game("test.gba",NULL,NULL,false));
  assert(now==COVERS_STOP_DEADLINE_MS && !releases && !core_entries);
  assert(!bb_session_active() && covers_slots[0].pixels==pixels && bb_launch_wait_error() && !game_frames);
  static const char *const named[]={"", "importer", "update network", "cover loader", "cover list", "cover network"};
  assert(strstr(wait_log,named[held]) && strstr(launch_error,"Try again"));
  assert(!covers_library_begin() && !library_changes && covers_slots[0].pixels==pixels);
  if(held==4)LightLock_Unlock(&covers_list_lock);
  if(held==5)LightLock_Unlock(&covers_lanes[0].lock);
  free(pixels);covers_slots[0].pixels=NULL;
 }
 held=0;
 for(event=1;event<=5;event++){
  now=0;releases=core_entries=0;import_live=false;update_live=false;covers_busy_workers=1;
  event_at=30;closing=false;gpu_right=true;settle_at=event>=4?100:0;
  assert(!start_game("test.gba",NULL,NULL,false));
  assert(!releases && !core_entries && now<COVERS_STOP_DEADLINE_MS);
  if(event==4){assert(home_pending);covers_busy_workers=0;assert(covers_home_frame() && home_jumps>0);}
  closing=false;gpu_right=true;home_pending=false;
 }
 covers_busy_workers=0;gpu_right=false;closing=true;now=0;
 assert(covers_stop_wait_apt() && now==0); /* APT already owns the GPU. */
 /* A forced suspend or sleep waits past its deadline for all cover work, even with another blocker. */
 for (int blocker = 0; blocker < 3; blocker++) {
  covers_busy_workers=1;settle_at=COVERS_STOP_DEADLINE_MS+5000;now=0;gpu_right=true;closing=false;
  import_live=blocker==1;update_live=blocker==2;
  on_apt(blocker==2 ? APTHOOK_ONSLEEP : APTHOOK_ONSUSPEND,NULL);
  assert(now==settle_at && !covers_busy_workers && covers_paused);
  on_apt(blocker==2 ? APTHOOK_ONWAKEUP : APTHOOK_ONRESTORE,NULL);
 }
 /* The importer on its own still has the deadline. */
 import_live=true;settle_at=COVERS_STOP_DEADLINE_MS+5000;now=0;
 assert(!covers_stop_wait_apt() && now==COVERS_STOP_DEADLINE_MS);
 import_live=false;settle_at=0;covers_busy_workers=0;covers_paused=false;now=0;

 /* Exit is bounded without APT/GPU ownership and must leave a stalled worker paused.
  * The clock limit fails immediately if a regression keeps polling past the deadline. */
 covers_busy_workers=1;
 clock_limit=COVERS_STOP_DEADLINE_MS;
 gpu_right=false;closing=true;
 assert(!covers_stop_wait_exit() && now==clock_limit && covers_busy_workers==1 && covers_paused);
 covers_busy_workers=0;now=clock_limit=0;
 gpu_right=true;closing=false;
 covers_resume();

 /* Launch can release the menu while a publication has a held pause. Ending it keeps
  * both the cover lane and the importer paused until the menu explicitly resumes. */
 assert(covers_library_try_begin());
 unsigned resumes=import_resumes;
 covers_release_gpu();
 covers_library_end();
 assert(covers_paused && import_resumes==resumes);
 covers_resume();
 assert(!covers_paused && import_resumes==resumes+1);

 gpu_right=false;closing=true;
 gpu_right=true;closing=false;
 for(held=1;held<=3;held++){
  event=0;settle_at=12000;now=0;core_entries=releases=0;wait_log[0]=0;
  import_live=held==1;update_live=held==2;covers_busy_workers=held==3;
  game_frames=0;
  assert(start_game("test.gba",NULL,NULL,false));
  assert(now==12000 && core_entries==1 && game_frames==1 && releases>0 && !bb_launch_wait_error());
  assert(strstr(wait_log,"launch: drain 12000 ms\n"));
 }
 assert(menu_fonts==3 && menu_notes==3 && config_saves>=3);   /* every launch first asks for unwritten settings */
 /* A tap on the wait card's Cancel button is B once the card is up (it appears after 250 ms); a tap before that
  * is no answer: the wait goes on and the game starts. */
 for(event=6;event<=8;event++){
  now=0;releases=core_entries=game_frames=0;import_live=update_live=false;covers_busy_workers=1;
  event_at=event==6?400:event==7?30:260;settle_at=event==6?0:900;hold_on=false;closing=false;gpu_right=true;
  bool started=start_game("test.gba",NULL,NULL,false);
  if(event==6)assert(!started && !releases && !core_entries && now<COVERS_STOP_DEADLINE_MS && !bb_launch_wait_error() && !launch_error[0]);
  else assert(started && core_entries==1 && !bb_launch_wait_error() && now>=900);   /* 7: a tap before the card; 8: a finger already down when it appeared */
 }
 hold_on=false;
 event=0;event_at=0;settle_at=0;covers_busy_workers=0;
 /* A row whose file was removed after the index was built: not a damaged game. The notice is the shortcut's own, the stale
  * row goes with a re-scan of the games folder, and nothing starts. An existing file nothing recognises keeps its sentence. */
 snprintf(g_cfg.games_dir,sizeof g_cfg.games_dir,"SD/games");
 held=0;now=0;settle_at=0;import_live=update_live=false;covers_busy_workers=0;core_entries=0;rescans=0;
 assert(!start_game("gone.gba",NULL,NULL,false));
 assert(!strcmp(launch_error,"Game not found\nCheck that the game is in your BreadBox library."));
 assert(rescans==1 && !strcmp(rescan_root,"SD/games") && !core_entries && !bb_session_active());
 {FILE *bad=fopen("bad.gba","wb");assert(bad);fputs("not a game",bad);fclose(bad);}
 assert(!start_game("bad.gba",NULL,NULL,false));
 assert(strstr(launch_error,"can't tell which system this file is for") && !strstr(launch_error,"not found") && rescans==1 && !core_entries);
 covers_busy_workers=1;back_to_menu();covers_busy_workers=0;
 index_until=100;back_to_menu();index_until=0;
 gpu_until=100;back_to_menu();gpu_until=0;
 index_restarts=0;   /* each refused launch gave the menu its index back: what follows counts its own */
 /* The index can run a deferred job after covers have retired. It must
  * stop within the same deadline, or leave the menu reachable and retryable. */
 held=0;now=0;index_until=66000;settle_at=60000;covers_busy_workers=1;
 releases=core_entries=0;
 assert(!start_game("test.gba",NULL,NULL,false));
 assert(now==COVERS_STOP_DEADLINE_MS && index_restarts==1 && !releases && !core_entries);
 assert(strstr(launch_error,"collection"));
 index_until=0;now=0;settle_at=0;gpu_until=COVERS_STOP_DEADLINE_MS+10;
 assert(!start_game("test.gba",NULL,NULL,false));
 assert(now==COVERS_STOP_DEADLINE_MS && index_restarts==2 && !releases && !core_entries);
 assert(strstr(launch_error,"graphics"));
 gpu_until=0;
 writer_deadline();
 identify_ok=false;now=releases=core_entries=0;
 assert(!start_game("test.gba",NULL,NULL,false));
 assert(!releases && !core_entries && index_restarts==5 && !covers_paused);
 gba_legacy_game game;
 assert(gba_legacy_library("test.gba",0,&game)==1 && !strcmp(game.path,"test.gba"));
 identify_ok=true;
 /* emu_run_game still makes its pinned call, but the adapter marks it
  * prepared, so it cannot take another wait budget or dispatch APT. */
 now=0;covers_busy_workers=1;settle_at=0;
 ps1_adapter_attempt();
 assert(now==0 && game_frames==2);
 covers_busy_workers=0;
 index_complete=false;
 assert(start_game("test.gba",NULL,NULL,false));
 index_complete=true;
 launch_save_answers();
 logo_work_is_busy();
 launch_drops_library_hold();
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 first_move_wait_cancel();
#endif
 puts("Launch uses one deadline for covers, a stalled real save writer and index; retries keep ownership; logo work is busy work; a library hold ends paused PASS");
}
