/* Main-thread launch drain. Every background owner shares the same deadline. */
#include <stdio.h>
#include <string.h>
#include "app_config.h"
#include "app_log.h"
#include "bb_index.h"
#include "shelf_workers.h"
#include "bb_platform.h"
#include "bb_registry.h"
#include "bb_save.h"
#include "covers.h"
#include "platform_video.h"
#include "r15_screens.h"
#include "ui_guard.h"
#include "bb_loading.h"
#include "cold_code.h"

void bb_launch_wait_frame(const char *what, unsigned waited_ms);

enum { LAUNCH_WAIT_FRAMES_MS = 250, LAUNCH_WAIT_FRAME_MARGIN_MS = 34 };
static char launch_error[128];
static bool prepared;
static bool card_up, touch_armed;   /* this wait has put its card, with the Cancel button, on screen */

const char *bb_launch_wait_error(void)
{
 return launch_error[0]?launch_error:NULL;
}

static BB_MENU_CODE const char *busy_description(const char *owner)
{
 if(!strcmp(owner,"save writer"))return "Still saving.";
 if(!strcmp(owner,"importer"))return "Still importing.";
 if(!strcmp(owner,"update network"))return "Still downloading the update.";
 if(!strcmp(owner,"library index"))return "Still checking the collection.";
 if(!strcmp(owner,"menu graphics"))return "Menu graphics are still busy.";
 return "Still loading covers.";
}

static bool canceled(void)
{
 /* aptMainLoop can dispatch blocking suspend hooks. Leave that to the
  * menu after this function has returned control and kept the owners alive. */
 if(aptShouldClose() || !gspHasGpuRight() || !aptIsActive() || aptShouldJumpToHome() || covers_wait_home())return true;
 hidScanInput();
 u32 keys=hidKeysDown();
 /* a tap on the card's Cancel button is B; there is no button before the card is up, and a finger already resting there when it comes up is no tap */
 if(card_up && (!bb_loading_active() || bb_loading_visible()) && ui_touch_armed(&touch_armed,(hidKeysHeld() & KEY_TOUCH)!=0))keys=r15_progress_touch(keys);
 else keys&=~KEY_TOUCH;
 return (keys & KEY_B)!=0;
}

#include "cart_identity_wait.h"

typedef struct {
 bb_cart_compute compute;
 void *data;
 bool stop,done,ok;
} cart_job;

static BB_MENU_CODE bool cart_stopped(void *arg)
{
 cart_job *job=arg;
 return __atomic_load_n(&job->stop,__ATOMIC_ACQUIRE);
}

static BB_MENU_CODE void cart_work(void *arg)
{
 cart_job *job=arg;
 job->ok=job->compute(job->data,cart_stopped,job);
 __atomic_store_n(&job->done,true,__ATOMIC_RELEASE);
}

/* Home and the index already have workers. Menu callers keep input and
 * rendering on the main thread until the reader releases their request. */
BB_MENU_CODE bool bb_cart_identity_wait(bb_cart_compute compute,void *data,bb_cart_cancel poll,void *arg)
{
 if(threadGetCurrent())return compute(data,poll,arg);
 cart_job job={.compute=compute,.data=data};
 if(!bb_later_try(BB_JOB_CART_HINT,cart_work,&job))return compute(data,poll,arg);   /* queue full: read here */
 u64 start=svcGetSystemTick();
 card_up=touch_armed=false;
 while(!__atomic_load_n(&job.done,__ATOMIC_ACQUIRE)){
  if(!cart_stopped(&job) && ((poll && poll(arg)) || canceled()))
   __atomic_store_n(&job.stop,true,__ATOMIC_RELEASE);
  unsigned ms=(unsigned)((svcGetSystemTick()-start)/(SYSCLOCK_ARM11/1000));
  if(ms>=LAUNCH_WAIT_FRAMES_MS && aptIsActive() && gspHasGpuRight() && !aptShouldClose()){
   card_up=true;
   bb_launch_wait_frame(cart_stopped(&job)?NULL:"Preparing save folder",ms);
  }else svcSleepThread(2000000LL);
 }
 return !cart_stopped(&job) && job.ok;
}

static void restore_background(bool index_stopping)
{
 covers_resume();
 if(index_stopping && !aptShouldClose())bb_index_start(g_cfg.games_dir,false);
}

static void capture_launch(const char *path)
{
 for(unsigned i=0;i<bb_system_count;i++){
  const bb_system_t *system=bb_systems[i];
  if(system->shell && system->shell->capture_launch && (!path || bb_system_extension(system,path)))
   system->shell->capture_launch(path);
 }
}

void bb_launch_cancel_prepared(void)
{
 capture_launch(NULL);
 if(!prepared)return;
 prepared=false;
 restore_background(true);
}

static BB_MENU_CODE void launch_wait_pause(const char *owner,u64 now,u64 start,u64 limit)
{
  const u64 ticks_per_ms=SYSCLOCK_ARM11/1000;
  unsigned waited=(unsigned)((now-start)/ticks_per_ms);
  if(waited>=LAUNCH_WAIT_FRAMES_MS && owner && strcmp(owner,"menu graphics") &&
     now<limit && limit-now>LAUNCH_WAIT_FRAME_MARGIN_MS*ticks_per_ms){
   if(!card_up){card_up=true;touch_armed=false;}
   bb_launch_wait_frame(busy_description(owner),waited);
   return;
  }
  if(now<limit){
   u64 ticks=limit-now;
   svcSleepThread(ticks<10*ticks_per_ms?ticks*1000000ULL/ticks_per_ms:10000000LL);
  }
}

static BB_MENU_CODE void log_drain_done(u64 start,u64 ticks_per_ms)
{
 static const char fmt[] BB_MENU_TEXT_CONST="launch: drain %u ms\n";
 log_printf(fmt,(unsigned)((svcGetSystemTick()-start)/ticks_per_ms));
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_first_folder.h"
#include "bb_move.h"
#include "bb_writers.h"

static bool folder_published BB_MENU_BSS;
static bool folder_later BB_MENU_BSS;   /* this launch's folder is still being made by the save worker */
typedef struct {
 void (*run)(void *);
 void *arg;
 bool done;
} launch_storage_job;

static BB_MENU_CODE void run_launch_storage(void *arg)
{
 launch_storage_job *job=arg;
 job->run(job->arg);
 bb_writer_end();
 __atomic_store_n(&job->done,true,__ATOMIC_RELEASE);
}

/* Keep the owner lease and request alive until the worker closes the transaction.
 * HOME and Cancel stop launch admission. A committed rename still settles. */
static BB_MENU_CODE int launch_storage_wait(void (*run)(void *),void *arg)
{
 launch_storage_job job={.run=run,.arg=arg};
 if(!bb_writer_begin())return 0;
 if(!bb_later_try(BB_JOB_FOLDER,run_launch_storage,&job)){bb_writer_end();return 0;}
 u64 start=svcGetSystemTick();
 bool declined=false;
 card_up=false;
 touch_armed=false;
 while(!__atomic_load_n(&job.done,__ATOMIC_ACQUIRE)){
  declined|=canceled();
  if(aptShouldClose() && !envIsHomebrew())bb_save_settle();   /* use the existing close watchdog */
  if(aptIsActive() && gspHasGpuRight() && !aptShouldClose()){
   card_up=true;
   unsigned elapsed=(unsigned)((svcGetSystemTick()-start)/(SYSCLOCK_ARM11/1000));
   bb_launch_wait_frame(declined ? NULL : "Preparing save folder",elapsed);
  }else svcSleepThread(10000000LL);
 }
 return declined || canceled() ? -1 : 1;
}

typedef struct {
 const bbp_folder_owner *owner;
 char *out;
 size_t cap;
 bool ok;
} fresh_folder_job;

static BB_MENU_CODE void publish_empty(void *arg)
{
 fresh_folder_job *job=arg;
 job->ok=bbp_publish_game_folder(job->out,job->cap,job->owner);
}

static BB_MENU_CODE void run_first_folder(void *job)
{
 bbp_first_folder_run(job);
 bb_writer_end();
}

/* A game with nothing earlier starts at once and the save worker makes its folder behind it (bb_first_folder.h);
 * any other first folder is made while the loading card waits. */
BB_MENU_CODE int bbm_publish_empty_wait(char *out,size_t cap,const bbp_folder_owner *owner)
{
 folder_published=folder_later=false;
 bbp_first_folder *first=bbp_first_folder_prepare(out,cap,owner);
 if(first && bb_writer_begin()){
  bb_later(BB_JOB_FOLDER,run_first_folder,first);
  folder_later=true;
  return 1;
 }
 bbp_first_folder_discard(first);
 if(cap)out[0]=0;
 fresh_folder_job job={.owner=owner,.out=out,.cap=cap};
 int result=launch_storage_wait(publish_empty,&job);
 folder_published=result>0 && job.ok;
 return result<0 ? -1 : folder_published;
}

BB_MENU_CODE int bb_launch_after_folder(void (*run)(void *),void *arg)
{
 /* the folder is still being made: no hint now (it is never the authority; the next start writes it) */
 if(folder_later){folder_later=false;return 1;}
 if(!folder_published)return 0;
 folder_published=false;
 return launch_storage_wait(run,arg)<0 ? -1 : 1;   /* a refused hint can be rebuilt on the next launch */
}

/* A moved game's comparison on its worker (bbm_resync_bounded): that wait's card and its Cancel are the drain's. */
static u64 work_start BB_MENU_BSS, work_last BB_MENU_BSS;
static BB_MENU_CODE void work_pump(void *unused)
{
 (void)unused;
 const u64 ticks_per_ms=SYSCLOCK_ARM11/1000;
 u64 now=svcGetSystemTick();
 if(now-work_last>500*ticks_per_ms){work_start=now;card_up=false;}   /* a new wait */
 work_last=now;
 launch_wait_pause("library index",now,work_start,~0ULL);
}
static BB_MENU_CODE bool work_cancel(void *unused)
{
 (void)unused;
 return canceled();
}
BB_MENU_CODE void bb_launch_pump_install(void)
{
 static const bbm_resync_policy policy={.pump=work_pump,.cancel=work_cancel};
 bbm_set_launch_resync_policy(&policy);
}
#endif

static unsigned launch_requests BB_LATE_BSS;
/* How many launches have asked the background work to stop: a move that started earlier stops when this moves. */
unsigned bb_launch_requests(void){return __atomic_load_n(&launch_requests,__ATOMIC_ACQUIRE);}
void bb_launch_note_closing(void){__atomic_add_fetch(&launch_requests,1,__ATOMIC_ACQ_REL);}

bool bb_launch_drain(const char *path)
{
 if(prepared)return true;
 __atomic_add_fetch(&launch_requests,1,__ATOMIC_ACQ_REL);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 folder_published=folder_later=false;
#endif
 card_up=false;touch_armed=false;
 config_save();   /* a settings write that failed or was refused is asked for again: the save writer below waits for it */
 if(path)capture_launch(path);
 bb_shelf_back_poll(NULL, NULL, NULL, NULL);
 bb_index_stop_request();
 const u64 ticks_per_ms=SYSCLOCK_ARM11/1000;
 u64 start=svcGetSystemTick();
 u64 limit=start+COVERS_STOP_DEADLINE_MS*ticks_per_ms;
 const char *owner="save writer";
 bool warned=false, cancel=false;
 bb_launch_save_choice save_choice={0};
 launch_error[0]=0;

 while(svcGetSystemTick()<limit){
  if((cancel=canceled()))break;
  owner=covers_stop_pending();
  if(!bb_save_settle_timeout(0) && !owner)owner="save writer";
  if(!owner){
   int saves=bb_platform_start_saves(&save_choice);
   start+=save_choice.question_ticks;
   limit+=save_choice.question_ticks;
   if(saves==BB_SAVES_BUSY){owner="save writer";break;}
   if(saves==BB_SAVES_CLOSE || saves==BB_SAVES_SUSPENDED || saves==BB_SAVES_CANCELED){cancel=true;break;}
   if(saves==BB_SAVES_WAITING)owner="save writer";
   else {
    if(!bb_save_settle_timeout(0))owner="save writer";   /* a launch question may have queued another menu read */
    else if(!bb_index_shutdown_done()){bb_index_stop_request();owner="library index";}   /* a menu poll may have started it again */
    else if(!video_gpu_poll_idle())owner="menu graphics";
    else if(svcGetSystemTick()<limit){log_drain_done(start,ticks_per_ms);prepared=true;return true;}
    else break;
   }
  }
  u64 now=svcGetSystemTick();
  if(!warned && now-start>=5000*ticks_per_ms){
   log_printf("launch: waiting over 5s for %s\n",owner);
   warned=true;
  }
  launch_wait_pause(owner,now,start,limit);
 }
 if(path)capture_launch(NULL);
 restore_background(true);
 if(!cancel)snprintf(launch_error,sizeof(launch_error),"Could not start the game\n%s Try again in a moment.",
  owner?busy_description(owner):"Still busy.");
 log_printf("launch: stopped waiting for %s after %llu ms (%s)\n",owner?owner:"lifecycle",
  (unsigned long long)((svcGetSystemTick()-start)/ticks_per_ms),cancel?"canceled":"busy");
 return false;
}


bool bb_launch_take_prepared(void)
{
 if(!prepared && !bb_launch_drain(NULL))return false;
 if(aptShouldClose() || !gspHasGpuRight() || !aptIsActive() || aptShouldJumpToHome()){
  bb_launch_cancel_prepared();
  snprintf(launch_error,sizeof(launch_error),"Could not start the game\nStart canceled. Try again when ready.");
  return false;
 }
 prepared=false;
 return true;
}
