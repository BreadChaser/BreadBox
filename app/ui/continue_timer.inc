/* Both runners poll the save service once between frames, after APT and
 * before the next input sample. Keep the clock on the core thread. */
static struct continue_clock {
 uint64_t last,still;
 bool started,waiting_battery,battery_queued;
} timer BB_LATE_BSS;

/* The runners already submit one battery snapshot every 180 frames.
 * A timed point can use that write, including the writer's identical-data
 * fast path. Submitting another snapshot here would race the same cadence. */
bool bb_save_queue(void)
{
 bool ok=battery_queue();
 timer.battery_queued=ok;
 return ok;
}

#if defined(__3DS__) && BB_DEV_REMOTE
static u64 snapshot_ms BB_LATE_BSS,thumb_ms BB_LATE_BSS;
static const char timer_line[] BB_MENU_TEXT_CONST=
 "periodic auto-save (timer): snapshot %llu ms (thumbnail %llu ms), write %llu ms%s\n";
#endif

static BB_MENU_CODE void timer_write(void *arg)
{
#if defined(__3DS__) && BB_DEV_REMOTE
 extern void log_printf(const char *,...);
 u64 start=osGetTime();
 bool ok=bb_final_write(((state_job *)arg)->ticket);
 log_printf(timer_line,snapshot_ms,thumb_ms,osGetTime()-start,ok?"":" failed");
#else
 state_job_run(arg);
#endif
}

#ifndef SAVE_WRITER_TEST
#include "app_input.h"
static
#endif
BB_MENU_CODE bool bb_save_timer_tick(uint64_t now,bool quiet)
{
 bool battery_queued=timer.battery_queued;
 timer.battery_queued=false;
 if(!live || !playing || stopped || poisoned || ending || bb_save_continue_held ||
    pause_scope || pause_taken || cont_fresh || (bb_pause_active && bb_pause_active())){
  timer.waiting_battery=false;
  return false;
 }
 if(!timer.started || now<timer.last){
  timer=(struct continue_clock){.last=now,.still=now,.started=true};
  return false;
 }
 if(!quiet)timer.still=now;
 uint64_t elapsed=now-timer.last;
 if(!timer.waiting_battery){
  if(elapsed<210000 || (elapsed<300000 && (now<timer.still || now-timer.still<500)))return false;
  if(ram_bytes && !battery_queued)return false;
  if(ram_bytes && writer){
   timer.last=now;
   timer.waiting_battery=true;
  }
 }else if(elapsed>=5000){
  timer.waiting_battery=false;
  return false;
 }
 if(writer && !save_writer_idle(writer))return false;
 if(!bb_later_idle())return false;
 timer.waiting_battery=false;
 if((writer && save_writer_failed(writer)) || bb_save_final_failed())return false;
 /* No synchronous fallback and no repeated allocations every frame on failure. */
 timer.last=now;
 state_job *j=state_take(BB_SLOT_CONTINUE,true);
 if(!j)return false;
 point_kind[j->ticket]=POINT_TIMER;
#if defined(__3DS__) && BB_DEV_REMOTE
 snapshot_ms=osGetTime()-now;thumb_ms=picture_ms;
#endif
 /* Share the pause queue's cancellation and drain rules for Load, HOME and Quit. */
 bb_later_task *task=&pause_cell[0].task;
 pause_cell[0].job=j;task->fn=timer_write;task->arg=j;
 __atomic_store_n(&task->state,BB_LATER_QUEUED,__ATOMIC_RELEASE);
 if(bb_later_try_task(BB_JOB_PAUSE,task))return true;
 pause_drop_waiting();
 return false;
}
