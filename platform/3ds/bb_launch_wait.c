/* Main-thread launch drain. Every background owner shares the same deadline. */
#include <stdio.h>
#include <string.h>
#include "app_config.h"
#include "app_log.h"
#include "bb_index.h"
#include "bb_platform.h"
#include "bb_registry.h"
#include "bb_save.h"
#include "covers.h"
#include "platform_video.h"

static char launch_error[128];
static bool prepared;

const char *bb_launch_wait_error(void)
{
 return launch_error[0]?launch_error:NULL;
}

static const char *busy_description(const char *owner)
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
 return (hidKeysDown() & KEY_B)!=0;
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

bool bb_launch_drain(const char *path)
{
 if(prepared)return true;
 config_save();   /* a settings write that failed or was refused is asked for again: the save writer below waits for it */
 const u64 ticks_per_ms=SYSCLOCK_ARM11/1000;
 u64 start=svcGetSystemTick();
 u64 limit=start+COVERS_STOP_DEADLINE_MS*ticks_per_ms;
 const char *owner="save writer";
 bool index_stopping=false, warned=false, cancel=false;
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
    if(!index_stopping){
     if(path)capture_launch(path);
     bb_index_stop_request();
     index_stopping=true;
    }
    if(!bb_save_settle_timeout(0))owner="save writer";   /* a launch question may have queued another menu read */
    else if(!bb_index_shutdown_done())owner="library index";
    else if(!video_gpu_poll_idle())owner="menu graphics";
    else if(svcGetSystemTick()<limit){prepared=true;return true;}
    else break;
   }
  }
  u64 now=svcGetSystemTick();
  if(!warned && now-start>=5000*ticks_per_ms){
   log_printf("launch: waiting over 5s for %s\n",owner);
   warned=true;
  }
  if(now<limit){
   u64 ticks=limit-now;
   svcSleepThread(ticks<10*ticks_per_ms?ticks*1000000ULL/ticks_per_ms:10000000LL);
  }
 }
 if(index_stopping && path)capture_launch(NULL);
 restore_background(index_stopping);
 if(cancel)snprintf(launch_error,sizeof(launch_error),"Could not start the game\nStart canceled. Try again when ready.");
 else snprintf(launch_error,sizeof(launch_error),"Could not start the game\n%s Try again in a moment.",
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
