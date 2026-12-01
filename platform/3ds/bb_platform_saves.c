/* The menu owns the last game's save decisions. APT owns process termination. */
#include "bb_platform.h"
#include "bb_save.h"
#include "playlog.h"
#include "app_log.h"
#include "ui.h"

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

static void settle_on_exit(void)
{
 /* APT may force the process out. Until then the writer owns its thread and
  * files, including during an ordinary quit from the menu. */
 bool apt_running=!aptShouldClose();
 while(!bb_save_settle_timeout(50000000ULL)){
  if(apt_running)apt_running=aptMainLoop();
 }
}

static int ask_on_exit(void *ctx)
{
 int answer=ask(ctx);
 if(lifecycle()==BB_SAVE_READY)settle_on_exit();
 return answer;
}

static bool retry_on_exit(void)
{
 if(!bb_save_final_retry_async())return bb_save_final_retry();
 settle_on_exit();
 return !bb_save_final_failed();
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

int bb_platform_saves(int moment)
{
 ui_postcard_failure_sync(moment==BB_SAVES_EXIT);
 if(moment!=BB_SAVES_EXIT)return interactive_saves(moment,NULL);
 settle_on_exit();
 while(bb_save_resolve(false,lifecycle,ask_on_exit,&moment,retry_on_exit)==BB_SAVE_SUSPENDED)
  wait_for_gpu();
 playlog_flush();
 settle_on_exit();
 if(lifecycle()==BB_SAVE_SUSPENDED)wait_for_gpu();
 return BB_SAVES_CLOSE;
}

int bb_platform_start_saves(bb_launch_save_choice *choice)
{
 choice->question_ticks=0;
 return interactive_saves(BB_SAVES_START,choice);
}
