/* Single serial queue for background saves, reads and retries. */
#include "bb_progress_files.h"
#include "ht_trace.h"
#include "bb_later_internal.h"
#include "breadbox_import.h"
#include "bb_writers.h"
#include "safefile.h"
#include "cold_code.h"
#include <malloc.h>
#include <string.h>
#include <time.h>
#ifdef SAVE_WRITER_TEST
#include "writer_sdk.h"
#else
#include <3ds.h>
#endif
#define LATER_MAX 32   /* a quit normally queues about six jobs, drained before launch, load and exit */
static struct {
 LightLock lock;bool init,running;Thread thread;int core,prio;
 unsigned n;struct {void (*fn)(void *);void *arg;} q[LATER_MAX];
} later={.core=1,.prio=0x30};
void bb_later_place(int core,int prio){later.core=core;later.prio=prio;}
static unsigned char later_kind[LATER_MAX] BB_LATE_BSS;   /* each queued job's kind (BB_LATER_KINDS), by its place in later.q */
static unsigned char later_now=BB_JOB_KINDS;   // the kind running now, under later.lock
bool bb_later_first_folders_only(void)
{
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 if(!later.init)return false;
 LightLock_Lock(&later.lock);
 bool only=later_now==BB_JOB_KINDS || later_now==BB_JOB_FOLDER;
 for(unsigned i=0;only && i<later.n;i++)only=later_kind[i]==BB_JOB_FOLDER;
 LightLock_Unlock(&later.lock);
 return only;
#else
 return false;
#endif
}
static BB_MENU_CODE void later_main(void *unused)
{
 (void)unused;
 for(;;){
  LightLock_Lock(&later.lock);
  later_now=BB_JOB_KINDS;
  if(!later.n){later.running=false;LightLock_Unlock(&later.lock);BB_SLOTS_DRAINED();return;}
  void (*fn)(void *)=later.q[0].fn;void *arg=later.q[0].arg;later_now=later_kind[0];
  memmove(later.q,later.q+1,--later.n*sizeof(later.q[0]));memmove(later_kind,later_kind+1,later.n);
  LightLock_Unlock(&later.lock);
  safe_track_job(SAFE_WRITER_LATER,true);
  HT("later job enter");{unsigned k=later_now;fn(arg);if(k==BB_JOB_GAME_MOVE)bb_later_continue_changed();}HT("later job leave");   /* a move done or stopped: Home and the slot lookups read again */
  safe_track_job(SAFE_WRITER_LATER,false);
 }
}
BB_FRAME_SPEED bool bb_save_writers_busy(void)
{ return !bb_save_background_idle() || breadbox_import_busy(); }
BB_FRAME_SPEED bool bb_save_background_idle(void)
{
 if(later.init) {
  LightLock_Lock(&later.lock);bool idle=!later.running;LightLock_Unlock(&later.lock);
  if(!idle)return false;
 }
 return bb_save_session_settled();
}

/* No save work queued or running on the later thread (a Continue point among it): a postcard board reads
 * the Continue card only then, so it never reads a Continue point while it is written. */
BB_FRAME_SPEED bool bb_later_idle(void)
{if(!later.init)return true;LightLock_Lock(&later.lock);bool idle=!later.running && !later.n;LightLock_Unlock(&later.lock);return idle;}
bool bb_save_settle_timeout(uint64_t timeout)
{
 if(!later.init || !later.thread)return true;
 if(threadJoin(later.thread,timeout)!=0)return false;
 threadFree(later.thread);later.thread=NULL;return true;
}
#if defined(SAVE_WRITER_TEST) && !defined(BB_SAVE_CLOSE_TEST)
void bb_save_settle(void)
{(void)bb_save_settle_timeout(U64_MAX);}
#endif
static bool later_start(void)
{
 later.thread=threadCreate(later_main,NULL,32*1024,later.prio,later.core,false);
 return later.thread!=NULL;
}
typedef enum { LATER_REFUSED, LATER_READY, LATER_INLINE } later_slot;
static BB_MENU_CODE later_slot later_lock_slot(bool inline_ok,bool wait)
{
 if(!later.init){LightLock_Init(&later.lock);later.init=true;}
 for(;;){
  LightLock_Lock(&later.lock);
  if(later.n<LATER_MAX)break;
  LightLock_Unlock(&later.lock);if(!wait)return LATER_REFUSED;bb_save_settle();
#ifndef SAVE_WRITER_TEST
  {extern void log_printf(const char *,...);log_printf("later: queue full, waited\n");}
#endif
 }
 if(later.running && (inline_ok || later.thread))return LATER_READY;
 if(later.running){LightLock_Unlock(&later.lock);return LATER_REFUSED;}
 if(wait)bb_save_settle();
 else if(!bb_save_settle_timeout(0)){LightLock_Unlock(&later.lock);return LATER_REFUSED;}
 bool started=later_start();
 if(!started && !inline_ok){LightLock_Unlock(&later.lock);return LATER_REFUSED;}
 later.running=true;
 return started?LATER_READY:LATER_INLINE;
}
/* Home's Continue boundary, every system: queuing a job that writes what it shows (end state, session end and its retry, pause point, PlayStation auto-save, TV picture) advances the epoch; it reads only while none is queued or running. */
static unsigned continue_epoch;static bool continue_kind(unsigned k){return k==BB_JOB_STATE||k==BB_JOB_SESSION_END||k==BB_JOB_PAUSE||k==BB_JOB_PS1_AUTO||k==BB_JOB_LAST_PICTURE||k==BB_JOB_GAME_MOVE;}
BB_FRAME_SPEED unsigned bb_later_epoch(void){return __atomic_load_n(&continue_epoch,__ATOMIC_ACQUIRE);}void bb_later_continue_changed(void){__atomic_add_fetch(&continue_epoch,1,__ATOMIC_RELEASE);}
/* No job of these kinds queued or running on the later thread: Continue writes (Home's boundary), settings writes. */
static bool settings_kind(unsigned k){return k==BB_JOB_SETTINGS;}   /* the app's or a game's settings file */
static BB_FRAME_SPEED bool later_idle_of(bool (*kind)(unsigned))
{if(!later.init)return true;LightLock_Lock(&later.lock);bool busy=kind(later_now);for(unsigned i=0;i<later.n&&!busy;i++)busy=kind(later_kind[i]);LightLock_Unlock(&later.lock);return !busy;}
BB_FRAME_SPEED bool bb_later_continue_idle(void){return later_idle_of(continue_kind);}
BB_FRAME_SPEED bool bb_later_settings_idle(void){return later_idle_of(settings_kind);}
static BB_MENU_CODE void later_push_locked(bb_later_kind kind,void (*fn)(void *),void *arg,bool run_here)
{
 later.q[later.n].fn=fn;later_kind[later.n]=(unsigned char)kind;later.q[later.n++].arg=arg;
 if(continue_kind(kind))__atomic_add_fetch(&continue_epoch,1,__ATOMIC_RELEASE);
 LightLock_Unlock(&later.lock);
 if(run_here)later_main(NULL);   /* no thread: here and now, as before */
}
#define BB_LATER_KIND_PROGRESS(kind,progress) progress,
BB_MENU_CONST const unsigned char bb_later_progress[BB_JOB_KINDS]={BB_LATER_KINDS(BB_LATER_KIND_PROGRESS)};
void bb_later(bb_later_kind kind,void (*fn)(void *),void *arg)
{later_slot where=later_lock_slot(true,true);later_push_locked(kind,fn,arg,where==LATER_INLINE);}
BB_MENU_CODE bool bb_later_try(bb_later_kind kind,void (*fn)(void *),void *arg)
{if(later_lock_slot(false,false)==LATER_REFUSED)return false;
 later_push_locked(kind,fn,arg,false);return true;}
/* The worker reads into the caller's buffer for the menu thread to collect.
 * bb_later_wait can reclaim and run a read that has not started. */
static bool read_whole(bb_later_file *r)
{
 HT("read whole enter");
 FILE *f=fopen(r->path,"rb");
 if(f && !r->buf){   /* its size and memory found here (16-byte aligned, freed by the caller) */
  long n=fseek(f,0,SEEK_END)?-1:ftell(f);
  r->buf=n>0 && !fseek(f,0,SEEK_SET)?memalign(16,(size_t)n):NULL;
  r->size=r->buf?(size_t)n:0;
 }
 bool ok=f && r->buf && safe_read_chunks(f,r->buf,r->size)==r->size;
 if(f)fclose(f);
 if(ok && r->after)r->after(r);
 HT("read whole leave");
 return ok;
}
static bool take(bb_later_file *r,int to)
{
 int q=BB_LATER_QUEUED;
 return __atomic_compare_exchange_n(&r->state,&q,to,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}
static void read_run(void *arg)
{
 HT("music/read enter");
 bb_later_file *r=arg;
 if(!take(r,BB_LATER_READING)){HT("music/read cancelled");return;}   /* taken back */
 __atomic_store_n(&r->state,read_whole(r)?BB_LATER_DONE:BB_LATER_FAILED,__ATOMIC_RELEASE);
 HT("music/read leave");
}
static void nap(void)
{
#ifdef SAVE_WRITER_TEST
 struct timespec t={0,1000000};nanosleep(&t,NULL);
#else
 svcSleepThread(1000000LL);
#endif
}
void bb_later_read(bb_later_kind kind,bb_later_file *r){__atomic_store_n(&r->state,BB_LATER_QUEUED,__ATOMIC_RELEASE);bb_later(kind,read_run,r);}
BB_FRAME_SPEED int bb_later_state(bb_later_file *r){return __atomic_load_n(&r->state,__ATOMIC_ACQUIRE);}
bool bb_later_wait(bb_later_file *r){if(take(r,BB_LATER_READING))__atomic_store_n(&r->state,read_whole(r)?BB_LATER_DONE:BB_LATER_FAILED,__ATOMIC_RELEASE);while(bb_later_state(r)==BB_LATER_READING)nap();return bb_later_state(r)==BB_LATER_DONE;}
static bool take_task(bb_later_task *t){int q=BB_LATER_QUEUED;return __atomic_compare_exchange_n(&t->state,&q,BB_LATER_READING,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);}
static void task_run(void *arg){bb_later_task *t=arg;if(take_task(t)){t->fn(t->arg);__atomic_store_n(&t->state,BB_LATER_DONE,__ATOMIC_RELEASE);}}
void bb_later_do(bb_later_kind kind,bb_later_task *t){__atomic_store_n(&t->state,BB_LATER_QUEUED,__ATOMIC_RELEASE);bb_later(kind,task_run,t);}
BB_FRAME_SPEED bool bb_later_done(bb_later_task *t){return __atomic_load_n(&t->state,__ATOMIC_ACQUIRE)==BB_LATER_DONE;}
void bb_later_finish(bb_later_task *t){if(take_task(t)){t->fn(t->arg);__atomic_store_n(&t->state,BB_LATER_DONE,__ATOMIC_RELEASE);}while(__atomic_load_n(&t->state,__ATOMIC_ACQUIRE)==BB_LATER_READING)nap();}
/* A job the player waits on can pass queued work except progress writes and earlier waited-on jobs. */
static BB_MENU_CODE void later_first(void (*fn)(void *),void *arg)
{
 later_slot where=later_lock_slot(true,true);unsigned i=later.n;
 for(unsigned k;i && !bb_later_progress[k=later_kind[i-1]] && k!=BB_JOB_HANDS;i--){later.q[i]=later.q[i-1];later_kind[i]=(unsigned char)k;}
 later.q[i].fn=fn;later.q[i].arg=arg;later_kind[i]=BB_JOB_HANDS;later.n++;LightLock_Unlock(&later.lock);
 if(where==LATER_INLINE)later_main(NULL);
}
BB_MENU_CODE void bb_later_read_first(bb_later_file *r){__atomic_store_n(&r->state,BB_LATER_QUEUED,__ATOMIC_RELEASE);later_first(read_run,r);}
BB_MENU_CODE void bb_later_do_first(bb_later_task *t){__atomic_store_n(&t->state,BB_LATER_QUEUED,__ATOMIC_RELEASE);later_first(task_run,t);}
void bb_later_cancel(bb_later_file *r){take(r,BB_LATER_FAILED);while(bb_later_state(r)==BB_LATER_READING)nap();}

BB_MENU_CODE bool bb_later_reserve(void)
{return later_lock_slot(false,true)!=LATER_REFUSED;}
BB_MENU_CODE void bb_later_submit(bb_later_kind kind,bb_later_task *task)
{later_push_locked(kind,task_run,task,false);}
BB_FRAME_SPEED BB_MENU_CODE bool bb_later_try_task(bb_later_kind kind,bb_later_task *task)
{return bb_later_try(kind,task_run,task);}
/* Start interactive retry on an idle queue and keep the snapshot if thread creation fails. */
bool bb_later_retry(void (*run)(void *))
{
 if(!bb_save_settle_timeout(0))return false;
 if(!later.init){LightLock_Init(&later.lock);later.init=true;}
 LightLock_Lock(&later.lock);
 later.q[0].fn=run;later.q[0].arg=NULL;later_kind[0]=BB_JOB_SESSION_END;later.n=1;later.running=true;
 __atomic_add_fetch(&continue_epoch,1,__ATOMIC_RELEASE);   /* a retry queues its own job */
 LightLock_Unlock(&later.lock);
 if(later_start())return true;
 LightLock_Lock(&later.lock);
 later.n=0;later.running=false;
 LightLock_Unlock(&later.lock);
 return false;
}

bb_save_lifecycle bb_save_resolve(bool settle,bb_save_lifecycle (*lifecycle)(void),
 int (*ask)(void *),void *ctx,bool (*retry)(void))
{
 if(settle)bb_save_settle();
 for(;;){
  bb_save_lifecycle state=lifecycle();
  if(!bb_save_final_failed())return state;
  if(state==BB_SAVE_SUSPENDED){
   bb_writer_log("suspended: unwritten progress kept for retry");
   return state;
  }
  if(state==BB_SAVE_TERMINATING){
   if(!retry())bb_writer_log("app closing: unsaved progress could not be written");
   return state;
  }
  int answer=ask(ctx);
  if(lifecycle()!=BB_SAVE_READY)continue;   /* a dialog can return because APT interrupted it */
  if(answer==BB_SAVE_LATER)return BB_SAVE_READY;
  if(answer==BB_SAVE_BACK)continue;
  if(answer==BB_SAVE_ACK)bb_save_final_acknowledge();
  else if(answer==BB_SAVE_LOSE)bb_save_final_discard();
  else retry();
 }
}
