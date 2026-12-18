/* The menu owns the last game's save decisions. APT owns process termination. */
#include "bb_platform.h"
#include "cold_code.h"
#include "bb_save.h"
#include "safefile.h"
#include "playlog.h"
#include "app_log.h"
#include "ui.h"

#define EXIT_SAVE_IDLE_SECONDS 20 /* Leave room for one slow card call or backup check. */
#define EXIT_SAVE_MAX_SECONDS 300
static bool save_exit_timed_out BB_LATE_BSS;
static const char save_exit_timeout[] BB_MENU_TEXT_CONST =
 "exit: save writer still busy (%u seconds without progress, limit %u seconds); leaving files for recovery\n";

static bb_save_lifecycle lifecycle(void)
{
 if(aptShouldClose())return BB_SAVE_TERMINATING;
 return gspHasGpuRight()?BB_SAVE_READY:BB_SAVE_SUSPENDED;
}

static int ask(void *ctx)
{
 if(bb_save_final_uncaptured()){
  ui_confirm_notice("Save not made","A save or Continue point could not be made. Existing saves are kept.","A  OK",NULL,false);
  return BB_SAVE_ACK;
 }
 int moment=*(int *)ctx;
 const char *back=moment==BB_SAVES_MENU?"B  Later":moment==BB_SAVES_START?"B  Start anyway":"B  Quit anyway";
 if(ui_confirm_notice("Not saved","The save or Continue point could not be written to the SD card. Check the card, then try again.",
    "A  Try again",back,false))
  return BB_SAVE_RETRY;
 if(lifecycle()!=BB_SAVE_READY || moment==BB_SAVES_MENU)return BB_SAVE_LATER;
 return ui_confirm_destructive("Lose the progress?","The new save or Continue point will be lost.","A  Lose it","B  Back",false)
  ? BB_SAVE_LOSE : BB_SAVE_BACK;
}

static bool wait_for_gpu(void)
{
 while(!aptShouldClose() && aptMainLoop()){
  if(gspHasGpuRight())return true;
  svcSleepThread(10000000LL);
 }
 return false;
}

bool bb_platform_menu_running(void)
{
 return !bb_exit_abandoned() && wait_for_gpu();
}

static BB_MENU_CODE bool wait_for_save(bb_close_wait_step step,void *arg,bool pump_apt)
{
 /* The worker retains its thread, buffers and files on timeout. The terminal
  * exit stops the process; safefile can recover the old current or backup. */
 if(save_exit_timed_out)return false;
 u64 active=0, idle=0;
 unsigned progress=safe_worker_progress();
 bool apt_running=pump_apt && !aptShouldClose();
 for(;;){
  const u64 start=svcGetSystemTick();
  if(step(arg,50000000ULL))return true;
  /* APT may suspend all app threads. Only charge time outside that pump. */
  const u64 waited=svcGetSystemTick()-start;
  active+=waited;
  const unsigned current=safe_worker_progress();
  idle=current==progress?idle+waited:0;
  progress=current;
  if(idle>=EXIT_SAVE_IDLE_SECONDS*(u64)SYSCLOCK_ARM11 ||
     active>=EXIT_SAVE_MAX_SECONDS*(u64)SYSCLOCK_ARM11){
   log_printf(save_exit_timeout,(unsigned)(idle/SYSCLOCK_ARM11),
    active>=EXIT_SAVE_MAX_SECONDS*(u64)SYSCLOCK_ARM11?EXIT_SAVE_MAX_SECONDS:EXIT_SAVE_IDLE_SECONDS);
   save_exit_timed_out=true;
   bb_exit_abandon();
   return false;
  }
  if(apt_running)apt_running=aptMainLoop();
 }
}

static BB_MENU_CODE bool settle_step(void *unused,uint64_t timeout)
{
 (void)unused;
 return bb_save_settle_timeout(timeout);
}

static BB_MENU_CODE bool join_step(void *thread,uint64_t timeout)
{
 return threadJoin(thread,timeout)==0;
}

static BB_MENU_CODE bool watching_close(void)
{
 return aptShouldClose() && !envIsHomebrew() && !threadGetCurrent();
}

BB_MENU_CODE bool bb_platform_exit_drain_saves(void)
{
 return wait_for_save(settle_step,NULL,true);
}

BB_MENU_CODE bool bb_platform_watch_close(bb_close_wait_step step,void *arg)
{
 if(!watching_close())return false;
 log_begin_exit();
 if(!wait_for_save(step,arg,false))bb_platform_exit_terminal();
 return true;
}

BB_MENU_CODE void bb_platform_join_save(void *thread)
{
 if(!bb_platform_watch_close(join_step,thread))threadJoin(thread,UINT64_MAX);
}

#if !defined(SAVE_WRITER_TEST) || defined(BB_SAVE_CLOSE_TEST)
BB_MENU_CODE void bb_save_settle(void)
{
 if(!bb_platform_watch_close(settle_step,NULL))(void)bb_save_settle_timeout(UINT64_MAX);
}
#endif

BB_MENU_CODE bool bb_platform_try_close_save(void (*run)(void *),void *arg)
{
 if(!watching_close())return false;
 log_begin_exit();
 if(!bb_later_try(BB_JOB_STATE,run,arg)){
  bb_save_settle();  /* a full queue may still contain the player's newest save */
  if(!bb_later_try(BB_JOB_STATE,run,arg))return false;
 }
 bb_save_settle();
 return true;
}

static BB_MENU_CODE bb_save_lifecycle exit_lifecycle(void)
{
 return save_exit_timed_out?BB_SAVE_TERMINATING:lifecycle();
}

static int ask_on_exit(void *ctx)
{
 int answer=ask(ctx);
 if(lifecycle()!=BB_SAVE_SUSPENDED)bb_platform_exit_drain_saves();
 return answer;
}

static BB_MENU_CODE bool retry_on_exit(void)
{
 if(!bb_platform_exit_drain_saves() || !bb_save_final_retry_async())return false;
 return bb_platform_exit_drain_saves() && !bb_save_final_failed();
}

static int interactive_saves(int moment,bb_launch_save_choice *choice)
{
 bb_save_collect();
 static bool asked;
 bb_save_lifecycle state=lifecycle();
 if(state==BB_SAVE_TERMINATING)return BB_SAVES_CLOSE;
 if(state==BB_SAVE_SUSPENDED){
  if(bb_save_final_failed() && asked)log_printf("save: suspended; pending progress kept\n");
  asked=false;
  return BB_SAVES_SUSPENDED;
 }

 if(!bb_save_final_failed()){asked=false;return BB_SAVES_GO;}
 if(moment==BB_SAVES_MENU && asked)return BB_SAVES_GO;
 if(!bb_save_settle_timeout(0))return BB_SAVES_WAITING;

 asked=true;
 for(;;){
  int answer;
  if(choice && choice->answered)answer=choice->answer;
  else {
   u64 begin=choice?svcGetSystemTick():0;
   answer=ask(&moment);
   if(choice)choice->question_ticks+=svcGetSystemTick()-begin;
  }
  state=lifecycle();
  if(state==BB_SAVE_TERMINATING)return BB_SAVES_CLOSE;
  if(state==BB_SAVE_SUSPENDED){
   log_printf("save: suspended; pending progress kept\n");
   asked=false;
   return BB_SAVES_SUSPENDED;
  }
  if(answer==BB_SAVE_BACK)return BB_SAVES_CANCELED;
  if(answer==BB_SAVE_LATER)return moment==BB_SAVES_MENU?BB_SAVES_ASKED:BB_SAVES_CANCELED;
  /* The dialog can publish work while it draws. Give the new writer the
   * rest of this launch's budget, with the player's answer remembered. */
  if(!bb_save_settle_timeout(0)){
   if(choice){choice->answer=answer;choice->answered=true;}
   else asked=false;
   return BB_SAVES_WAITING;
  }
  if(choice)choice->answered=false;
  if(answer==BB_SAVE_RETRY){
   if(!bb_save_final_retry_async())return BB_SAVES_BUSY;
   asked=false;
   return BB_SAVES_WAITING;
  }
  if(answer==BB_SAVE_ACK)bb_save_final_acknowledge();
  else bb_save_final_discard();
  if(!bb_save_final_failed())return BB_SAVES_GO;
  if(moment==BB_SAVES_MENU)return BB_SAVES_ASKED;
 }
}

static BB_MENU_CODE void save_exit_metadata(void *unused)
{
 (void)unused;
 ui_postcard_failure_sync(true);
 playlog_flush_now();
}

static BB_MENU_CODE int save_on_exit(void)
{
 int moment=BB_SAVES_EXIT;
 if(!bb_platform_exit_drain_saves())return BB_SAVES_CLOSE;
 while(bb_save_resolve(false,exit_lifecycle,ask_on_exit,&moment,retry_on_exit)==BB_SAVE_SUSPENDED)
  wait_for_gpu();
 if(save_exit_timed_out || bb_exit_abandoned())return BB_SAVES_CLOSE;
 if(!bb_later_try(BB_JOB_PLAYLOG,save_exit_metadata,NULL))return BB_SAVES_CLOSE;
 if(bb_platform_exit_drain_saves() && lifecycle()==BB_SAVE_SUSPENDED)wait_for_gpu();
 return BB_SAVES_CLOSE;
}

int bb_platform_saves(int moment)
{
 if(moment==BB_SAVES_EXIT)return save_on_exit();
 ui_postcard_failure_sync(false);
 return interactive_saves(moment,NULL);
}

int bb_platform_start_saves(bb_launch_save_choice *choice)
{
 choice->question_ticks=0;
 return interactive_saves(BB_SAVES_START,choice);
}
