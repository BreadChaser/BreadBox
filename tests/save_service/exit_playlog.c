#include "save_writer.h"
/* The exit's play-log retry, with the real platform save controller, later thread,
 * play log and safe files: a play-log
 * write is on the later thread when the player leaves and fails there. The exit settles first,
 * then gives that write one more try and waits for it: two attempts, the file on the card.
 * Then (P3 2) the same write fails while the menu thread queues new migration markers and the
 * list cannot grow: no marker is lost, the next job writes all 32. */
#define _GNU_SOURCE
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include "bb_save.h"
#include "bb_final.h"
#include "history.h"
bool breadbox_import_busy(void){return false;}
#include "safefile.h"
#include <sys/types.h>
#include "app_log.h"
#include "bb_platform.h"
#include "ui.h"
#include "playlog.h"
#include "postcard_fill.h"
#include "bb_paths.h"
#include "bbfs.h"
bool bb_index_defer(void (*fn)(void *),void *arg) {bb_later(BB_JOB_PLAYLOG,fn,arg);return true;}
bool bb_index_defer_low(void (*fn)(void *),void *arg){return bb_index_defer(fn,arg);}
bool bb_index_cancelled(void){return false;}
static unsigned stuck_phase, timeout_logs, timeout_limit, timeout_idle, poll_seconds;
static unsigned postcard_syncs, playlog_flushes;
static u64 fake_tick;
static bool abandoned, suspend_during_drain;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static unsigned paced_calls, paced_waiting, paced_released;
static bool writer_ready, pace_backup_read, pace_history;
static bool release_on_poll;
static void release_exit_job(void);
u64 svcGetSystemTick(void)
{
 if(release_on_poll)release_exit_job();
 if(poll_seconds)return fake_tick+=(u64)poll_seconds*SYSCLOCK_ARM11;
 struct timespec now;
 assert(!clock_gettime(CLOCK_MONOTONIC,&now));
 return (u64)now.tv_sec*SYSCLOCK_ARM11+(u64)now.tv_nsec*SYSCLOCK_ARM11/1000000000;
}
void log_begin_exit(void) {}
void log_printf(const char *fmt, ...)
{
 if(strstr(fmt,"save writer still busy")){
  va_list args;
  va_start(args,fmt);
  timeout_idle=va_arg(args,unsigned);
  timeout_limit=va_arg(args,unsigned);
  va_end(args);
  timeout_logs++;
 }
}
static bool rights=true, suspend_in_question;
bool gspHasGpuRight(void) { return rights; }
static bool system_closing, close_while_waiting;
static unsigned apt_turns;
bool aptMainLoop(void)
{
 assert(!system_closing); /* stop calling APT after it reports the close */
 apt_turns++;
 if(suspend_during_drain && apt_turns==1)fake_tick+=600*(u64)SYSCLOCK_ARM11;
 if(paced_calls && apt_turns%3==0){
  pthread_mutex_lock(&lock);
  if(paced_released<paced_calls){
   unsigned release=++paced_released;
   pthread_cond_broadcast(&cond);
   while(paced_waiting==release && release<paced_calls)
    pthread_cond_wait(&cond,&lock);
  }
  pthread_mutex_unlock(&lock);
 }
 if(close_while_waiting)system_closing=true;
 return !system_closing;
}
bool aptShouldClose(void) { return system_closing; }
void ui_postcard_failure_sync(bool closing);
void __real_playlog_flush_now(void);
void __wrap_playlog_flush_now(void){playlog_flushes++;__real_playlog_flush_now();}
bool bb_exit_abandoned(void) { return abandoned; }
void bb_exit_abandon(void) { abandoned=true; }
bool envIsHomebrew(void){return false;}
static pthread_t owner;
static unsigned refused_thread_starts;
int __real_pthread_create(pthread_t *,const pthread_attr_t *,void *(*)(void *),void *);
int __wrap_pthread_create(pthread_t *thread,const pthread_attr_t *attrs,void *(*run)(void *),void *arg)
{
 if(refused_thread_starts){refused_thread_starts--;return EAGAIN;}
 return __real_pthread_create(thread,attrs,run,arg);
}

static struct host_thread worker_marker;
Thread threadGetCurrent(void){return pthread_equal(owner,pthread_self())?NULL:&worker_marker;}
static bool expect_terminal_join;
static int entered, released, calls, fail_favs, fail_alloc;
void bb_platform_exit_terminal(void)
{
 assert(expect_terminal_join && abandoned && timeout_logs==1 && timeout_idle==20 && !apt_turns);
 pthread_mutex_lock(&lock);
 assert(entered);
 pthread_mutex_unlock(&lock);
 _exit(0);
}
void svcSleepThread(int64_t ns) { assert(ns>0 && !rights);rights=true; }
static bool dialog_test,discard_files,exit_question,close_in_question,fail_exit_write;
static unsigned failed_exit_writes;
static const char *stuck_open_path="stuck.sav.tmp";
static const char *probe_open_path;
static bool expect_worker_open;
static unsigned probed_opens;

static unsigned close_queue_jobs;
static void release_exit_job(void)
{
 pthread_mutex_lock(&lock);
 assert(entered && !released);
 released=1;
 release_on_poll=false;
 pthread_cond_broadcast(&cond);
 pthread_mutex_unlock(&lock);
}
static void hold_exit_queue(void *unused)
{
 (void)unused;
 pthread_mutex_lock(&lock);
 entered=1;
 pthread_cond_broadcast(&cond);
 while(!released)pthread_cond_wait(&cond,&lock);
 pthread_mutex_unlock(&lock);
}
static void start_held_exit_job(void)
{
 assert(bb_later_try(BB_JOB_STATE,hold_exit_queue,NULL));
 pthread_mutex_lock(&lock);
 while(!entered)pthread_cond_wait(&cond,&lock);
 pthread_mutex_unlock(&lock);
 release_on_poll=true;
}

static void stall_write(void)
{
 pthread_mutex_lock(&lock);
 entered=1;
 pthread_cond_broadcast(&cond);
 for(;;)pthread_cond_wait(&cond,&lock);
}
void ui_postcard_failure_sync(bool closing)
{
 if(closing){
  __atomic_add_fetch(&postcard_syncs,1,__ATOMIC_RELAXED);
  if(stuck_phase==4)stall_write();
 }
}
int __real_rename(const char *,const char *);
int __wrap_rename(const char *from,const char *to)
{
 if(stuck_phase==2 && !strcmp(from,"stuck.sav.tmp") && !strcmp(to,"stuck.sav"))stall_write();
 return __real_rename(from,to);
}
FILE *__real_fopen(const char *path,const char *mode);
FILE *__wrap_fopen(const char *path,const char *mode)
{
 if(probe_open_path && mode[0]=='w' && !strcmp(path,probe_open_path)){
  assert((threadGetCurrent()!=NULL)==expect_worker_open);
  probed_opens++;
 }
 if((stuck_phase==1 || stuck_phase==3) && !strcmp(path,stuck_open_path) && mode[0]=='w')stall_write();
 if(fail_exit_write && !strcmp(path,"exit-suspended.sav.tmp") && mode[0]=='w'){
  failed_exit_writes++;
  errno=EIO;
  return NULL;
 }
 return __real_fopen(path,mode);
}
static void pace_file_call(void)
{
 if(paced_calls && writer_ready){
  pthread_mutex_lock(&lock);
  if(paced_waiting<paced_calls){
   unsigned turn=++paced_waiting;
   pthread_cond_broadcast(&cond);
   while(paced_released<turn)pthread_cond_wait(&cond,&lock);
  }
  pthread_mutex_unlock(&lock);
 }
}
size_t __real_fwrite(const void *,size_t,size_t,FILE *);
size_t __wrap_fwrite(const void *bytes,size_t unit,size_t count,FILE *file)
{
 if(!pace_backup_read && !pace_history)pace_file_call();
 return __real_fwrite(bytes,unit,count,file);
}
size_t __real_fread(void *,size_t,size_t,FILE *);
size_t __wrap_fread(void *bytes,size_t unit,size_t count,FILE *file)
{
 if(pace_backup_read && unit*count>=4096)pace_file_call();
 return __real_fread(bytes,unit,count,file);
}
struct dirent *__real_readdir(DIR *);
struct dirent *__wrap_readdir(DIR *dir)
{
 if(pace_history)pace_file_call();
 return __real_readdir(dir);
}
static unsigned notices,retries;
void ui_confirm_ok(const char *title, const char *text, bool dflt)
{
 (void)dflt;assert(dialog_test && !notices);   /* one answer: no second OK tab (heavy test N1) */
 assert(!strcmp(title,"Save not made") && !strstr(text,"SD card"));notices++;
}
bool ui_confirm_choice(const char *title, const char *text, const char *yes, const char *no, bool dflt);
bool ui_confirm_notice(const char *t, const char *m, const char *a, const char *b, bool g) { if (!b) { ui_confirm_ok(t,m,g); return true; } return ui_confirm_choice(t,m,a,b,g); }
bool ui_confirm_destructive(const char *t, const char *m, const char *a, const char *b, bool g) { return ui_confirm_choice(t, m, a, b, g); }
bool ui_confirm_choice(const char *title, const char *text, const char *yes, const char *no, bool dflt)
{
 (void)dflt;(void)no;assert(rights);
 if(stuck_phase==3){
  assert(!strcmp(title,"Not saved") && ++retries==1);
  return true;
 }
 if(close_in_question){
  assert(!strcmp(title,"Not saved") && ++retries==1);
  start_held_exit_job();
  system_closing=true;
  rights=false;
  return false;
 }
 if(exit_question){
  assert(!strcmp(title,"Not saved") && !strcmp(no,"B  Quit anyway"));
  if(!retries++){rights=false;return false;}
  assert(retries==2 && apt_turns>0);
  assert(bb_final_status("exit-suspended.sav",NULL)==BB_FINAL_FAILED);
  assert(access("exit-suspended.sav",F_OK)!=0);
  assert(failed_exit_writes==1);
  fail_exit_write=false;
  return true;
 }
 if(suspend_in_question){assert(!strcmp(title,"Not saved"));suspend_in_question=false;rights=false;return false;}
 assert(dialog_test && (notices || !discard_files));
 if(!strcmp(title,"Not saved")){
  assert(strstr(text,"SD card") && strstr(yes,"Try again"));
  assert(++retries==1);return !discard_files;
 }
 assert(discard_files && !strcmp(title,"Lose the progress?"));return true;
}


void *__real_realloc(void *p, size_t n);
void *__wrap_realloc(void *p, size_t n) { return fail_alloc ? NULL : __real_realloc(p, n); }
FILE *__real_safe_begin(const char *path);
FILE *__wrap_safe_begin(const char *path)
{
	if (strstr(path, "playlog.ini") && !fail_favs) {   // the first one waits for the exit, then fails
		pthread_mutex_lock(&lock);
		int first = ++calls == 1;
		if (first) {
			entered = 1;
			pthread_cond_broadcast(&cond);
			while (!released) pthread_cond_wait(&cond, &lock);
		}
		pthread_mutex_unlock(&lock);
		if (first) return NULL;
	}
	if (fail_favs && strstr(path, "favourites.ini")) {
		/* while this job writes, the menu migrates 16 more games, and memory runs out */
		fail_favs = 0;
		for (int i = 16; i < 32; i++) {
			char key[40];
			snprintf(key, sizeof(key), "gba:OOM_%02d", i);
			playlog_adopt_key("LEGACY", key);
		}
		fail_alloc = 1;
		return NULL;
	}
	return __real_safe_begin(path);
}
static void *leave(void *unused)
{
	(void)unused;
	bb_platform_saves(BB_SAVES_EXIT);
	return NULL;
}
static bool exists(const char *p) { return !access(p, F_OK); }
static char marker[64];
static const char *marker_of(int i)
{
	snprintf(marker, sizeof(marker), "sdmc:/3ds/BreadBox/saves/gba_OOM_%02d.playlog-id", i);
	return marker;
}

static void slow_save(void *data)
{
 struct timespec delay={.tv_sec=3,.tv_nsec=250000000L};
 assert(!nanosleep(&delay,NULL));
 assert(bb_final_write(*(int *)data));
}

static void slow_exit(bool forced_close)
{
 const char *path=forced_close?"forced.sav":"slow.sav";
 pid_t pid=fork();
 assert(pid>=0);
 if(!pid){
  void *data=malloc(4);assert(data);memcpy(data,"slow",4);
  safe_format_t fmt={.size=4};
  int ticket=bb_final_take(path,&fmt,data,0,0);assert(ticket>=0);
  bb_later(BB_JOB_STATE,slow_save,&ticket);
  close_while_waiting=forced_close;
  assert(bb_platform_saves(BB_SAVES_EXIT)==BB_SAVES_CLOSE);
  assert(forced_close ? apt_turns==1 : apt_turns>10);
  _exit(0);
 }
 int status;
 assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==0);
 FILE *f=fopen(path,"rb");char got[4];
 assert(f && fread(got,1,4,f)==4 && !memcmp(got,"slow",4) && fgetc(f)==EOF);
 assert(!fclose(f));
}

static void stuck_thread(void *unused)
{
 (void)unused;
 stall_write();
}

static void stalled_join(bool queued)
{
 pid_t pid=fork();
 assert(pid>=0);
 if(!pid){
  expect_terminal_join=true;
  system_closing=true;
  poll_seconds=1;
  Thread worker=NULL;
  if(queued)bb_later(BB_JOB_STATE,stuck_thread,NULL);
  else {
   worker=threadCreate(stuck_thread,NULL,8192,0x30,0,false);
   assert(worker);
  }
  pthread_mutex_lock(&lock);
  while(!entered)pthread_cond_wait(&cond,&lock);
  pthread_mutex_unlock(&lock);
  if(queued)bb_save_settle();
  else bb_platform_join_save(worker);
  assert(!"a live worker returned to its caller");
 }
 int status;
 assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==0);
}

static void stuck_postcard(pc_fill_job *job)
{
 assert(job->card==0);
 safe_worker_note(4);
 stall_write();
}

static void stalled_postcard(void)
{
 pid_t pid=fork();
 assert(pid>=0);
 if(!pid){
  expect_terminal_join=true;
  system_closing=true;
  poll_seconds=1;
  pc_fill_job job={0};
  unsigned progress=safe_worker_progress();
  pc_fill_start(&job,0,stuck_postcard);
  pthread_mutex_lock(&lock);
  while(!entered)pthread_cond_wait(&cond,&lock);
  pthread_mutex_unlock(&lock);
  assert(safe_worker_progress()!=progress);
  pc_fill_wait(&job);
  assert(!"a postcard reader still owns the job and its pixels");
 }
 int status;
 assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==0);
}

static bool stuck_battery(const void *snapshot)
{
 (void)snapshot;
 stall_write();
 return false;
}

static void stalled_battery(void)
{
 pid_t pid=fork();
 assert(pid>=0);
 if(!pid){
  expect_terminal_join=true;
  system_closing=true;
  poll_seconds=1;
  save_writer *writer=save_writer_start(4,stuck_battery,0);
  assert(writer);
  save_writer_submit(writer,"save");
  pthread_mutex_lock(&lock);
  while(!entered)pthread_cond_wait(&cond,&lock);
  pthread_mutex_unlock(&lock);
  (void)save_writer_flush(writer);
  assert(!"a battery writer still owns a live snapshot");
 }
 int status;
 assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==0);
}

static void save_on_close_job(void *value)
{
 *(bool *)value=true;
}

static void check_inline_refusal(void *unused)
{
 (void)unused;
 bool ran=false;
 assert(!bb_later_try(BB_JOB_STATE,save_on_close_job,&ran) && !ran);
}

static void close_worker_runs_once(void)
{
 bool ran=false;
 assert(!bb_platform_try_close_save(save_on_close_job,&ran) && !ran);
 system_closing=true;
 assert(bb_platform_try_close_save(save_on_close_job,&ran) && ran);
 refused_thread_starts=1;
 bb_later(BB_JOB_STATE,check_inline_refusal,NULL);
 assert(!refused_thread_starts);
 system_closing=false;
}

static void count_close_job(void *index)
{
 assert(close_queue_jobs==(unsigned)(uintptr_t)index && threadGetCurrent());
 close_queue_jobs++;
}

static void full_queue_on_close(void)
{
 enum { queue_capacity=32 };
 start_held_exit_job();
 for(unsigned i=0;i<queue_capacity;i++)
  assert(bb_later_try(BB_JOB_STATE,count_close_job,(void *)(uintptr_t)i));
 assert(!bb_later_try(BB_JOB_STATE,count_close_job,(void *)(uintptr_t)queue_capacity));
 system_closing=true;
 assert(bb_platform_try_close_save(count_close_job,(void *)(uintptr_t)queue_capacity));
 assert(close_queue_jobs==queue_capacity+1 && !apt_turns && !abandoned);
}

static bool write_battery_now(const void *snapshot)
{
 assert(threadGetCurrent());
 safe_format_t fmt={.size=4};
 return safe_write("stuck.sav",&fmt,snapshot,true);
}

static void stalled_direct_write(bool retained)
{
 const char *path="stuck.sav";
 const safe_format_t fmt={.size=4};
 assert(safe_write(path,&fmt,"old!",true));
 pid_t pid=fork();
 assert(pid>=0);
 if(!pid){
  expect_terminal_join=true;
  system_closing=true;
  poll_seconds=1;
  stuck_phase=1;
  if(retained){
   void *data=malloc(4);assert(data);memcpy(data,"new!",4);
   int ticket=bb_final_take(path,&fmt,data,0,0);
   assert(ticket>=0);
   (void)bb_final_write(ticket);
  }else (void)save_writer_write_now(write_battery_now,"new!");
  assert(!"the direct write returned while its worker owned a live save");
 }
 int status;
 assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==0);
 void *bytes=safe_load(path,&fmt,0,NULL);
 assert(bytes && !memcmp(bytes,"old!",4));
 safe_release(bytes);
 assert(!unlink(path));
}

static void ps1_close_file(const char *path,const char *tmp)
{
 const safe_format_t fmt={.size=4};
 probe_open_path=tmp;
 assert(safe_write(path,&fmt,"old!",true) && probed_opens==1);
 pid_t pid=fork();
 assert(pid>=0);
 if(!pid){
  expect_terminal_join=true;
  system_closing=true;
  rights=false;
  poll_seconds=1;
  stuck_phase=1;
  stuck_open_path=tmp;
  expect_worker_open=true;
  (void)safe_write(path,&fmt,"new!",true);
  assert(!"the PlayStation write returned with a live worker");
 }
 int status;
 assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==0);
 void *bytes=safe_load(path,&fmt,0,NULL);
 assert(bytes && !memcmp(bytes,"old!",4));
 safe_release(bytes);
 system_closing=true;
 rights=false;
 expect_worker_open=true;
 assert(safe_write(path,&fmt,"new!",true) && probed_opens==2);
 /* The dispatch retries after checking for a full or uncollected queue. */
 refused_thread_starts=2;
 expect_worker_open=false;
 assert(safe_write(path,&fmt,"last",true) && !refused_thread_starts && probed_opens==3);
 probe_open_path=NULL;
 probed_opens=0;
 system_closing=false;
 rights=true;
}

static void ps1_close_write(void)
{
 assert(!mkdir("sdmc:",0700) || errno==EEXIST);
 assert(!mkdir("sdmc:/3ds",0700) || errno==EEXIST);
 assert(!mkdir(BBP_ROOT,0700) || errno==EEXIST);
 assert(!mkdir(BBP_STATES_DIR,0700) || errno==EEXIST);
 ps1_close_file(BBP_STATES_DIR "/Library" BBP_LOOSE_AUTO_EXT,
  BBP_STATES_DIR "/Library" BBP_LOOSE_AUTO_EXT ".tmp");
 ps1_close_file(BBP_STATES_DIR "/Library" BBP_LOOSE_AUTO_EXT ".thm",
  BBP_STATES_DIR "/Library" BBP_LOOSE_AUTO_EXT ".thm.tmp");
 puts("PS1 HOME Continue and thumbnail writes use the watched worker and retain synchronous fallback on worker refusal PASS");
}

static void write_on_later_thread(void *ticket)
{
 (void)bb_final_write(*(int *)ticket);
}

static void stalled_exit(unsigned phase,bool closing)
{
 const char *path="stuck.sav";
 const safe_format_t fmt={.size=4};
 assert(safe_write(path,&fmt,"old!",true));
 pid_t pid=fork();
 assert(pid>=0);
 if(!pid){
  stuck_phase=phase;
  poll_seconds=1;
  system_closing=closing;
  close_while_waiting=phase==2;
  void *data=malloc(4);assert(data);memcpy(data,"new!",4);
  int ticket=bb_final_take(path,&fmt,data,0,0);assert(ticket>=0);
  if(phase==3)bb_final_defer_failed(ticket);
  else if(phase==4)bb_final_drop(ticket);
  else {
   bb_later(BB_JOB_STATE,write_on_later_thread,&ticket);
   pthread_mutex_lock(&lock);
   while(!entered)pthread_cond_wait(&cond,&lock);
   pthread_mutex_unlock(&lock);
  }
  assert(bb_platform_saves(BB_SAVES_EXIT)==BB_SAVES_CLOSE);
  assert(abandoned && timeout_logs==1 && timeout_idle==20 && timeout_limit==20);
  assert(!bb_save_settle_timeout(0) && !playlog_flushes);
  assert(__atomic_load_n(&postcard_syncs,__ATOMIC_RELAXED)==(phase==4));
  assert(retries==(phase==3 && !closing));
  if(closing)assert(!apt_turns);
  else if(phase==2)assert(apt_turns==1);
  else assert(apt_turns>1);
  _exit(0);   /* terminal exit, while the real worker is still blocked */
 }
 int status;
 assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==0);
 safe_info_t info;
 void *bytes=safe_load(path,&fmt,0,&info);
 assert(bytes && !memcmp(bytes,"old!",4) && info.from==(phase==2?SAFE_BACKUP:SAFE_CURRENT));
 safe_release(bytes);
 assert(!unlink(phase==2?"stuck.sav.bak":path));
 if(phase==2)assert(!unlink("stuck.sav.tmp"));
}

static void write_large(void *ticket)
{
 writer_ready=true;
 assert(bb_final_write(*(int *)ticket));
}

static void progressing_exit(bool ceiling,bool verify_backup)
{
 const char *path="large.sav";
 const safe_format_t fmt={.size=4505600}; /* 4.4 MB Continue */
 pid_t pid=fork();
 assert(pid>=0);
 if(!pid){
  void *data=calloc(1,fmt.size);assert(data);memset(data,0x68,fmt.size);
  if(verify_backup){
   assert(safe_write(path,&fmt,data,true) && safe_write(path,&fmt,data,true));
   pace_backup_read=true;
  }
  int ticket=bb_final_take(path,&fmt,data,0,0);assert(ticket>=0);
  paced_calls=ceiling?40:8;
  poll_seconds=ceiling?5:2;
  suspend_during_drain=!ceiling;
  bb_later(BB_JOB_PS1_AUTO,write_large,&ticket);
  pthread_mutex_lock(&lock);
  while(!paced_waiting)pthread_cond_wait(&cond,&lock);
  pthread_mutex_unlock(&lock);
  assert(bb_platform_saves(BB_SAVES_EXIT)==BB_SAVES_CLOSE);
  if(ceiling){
   assert(abandoned && timeout_logs==1 && timeout_idle<20 && timeout_limit==300);
   assert(!bb_save_settle_timeout(0) && !playlog_flushes);
  }else{
   assert(!abandoned && !timeout_logs && apt_turns>=24 && playlog_flushes==1);
  }
  _exit(0);
 }
 int status;
 assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==0);
 if(ceiling){assert(access(path,F_OK)!=0);assert(!unlink("large.sav.tmp"));return;}
 safe_info_t info;
 unsigned char *bytes=safe_load(path,&fmt,0,&info);
 assert(bytes && info.from==SAFE_CURRENT && info.bytes==fmt.size);
 for(size_t i=0;i<fmt.size;i++)assert(bytes[i]==0x68);
 safe_release(bytes);
 assert(!unlink(path));
 if(verify_backup)assert(!unlink("large.sav.bak"));
}

static void scan_history(void *unused)
{
 (void)unused;
 hist_entry_t entry;
 writer_ready=true;
 assert(history_list("watchdog",false,&entry,1)==0);
}

static void progressing_history(void)
{
 pid_t pid=fork();
 assert(pid>=0);
 if(!pid){
  assert(!mkdir("history",0700) && !mkdir("history/watchdog",0700));
  history_set_root("history");
  for(unsigned i=0;i<8;i++){
   char path[64];
   snprintf(path,sizeof(path),"history/watchdog/fixture-%u",i);
   FILE *file=fopen(path,"w");assert(file && !fclose(file));
  }
  pace_history=true;
  paced_calls=8;
  poll_seconds=2;
  bb_later(BB_JOB_PS1_AUTO,scan_history,NULL);
  pthread_mutex_lock(&lock);
  while(!paced_waiting)pthread_cond_wait(&cond,&lock);
  pthread_mutex_unlock(&lock);
  assert(bb_platform_saves(BB_SAVES_EXIT)==BB_SAVES_CLOSE);
  assert(!abandoned && !timeout_logs && apt_turns>=24 && playlog_flushes==1);
  _exit(0);
 }
 int status;
 assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==0);
}

static void paced_job(void *unused)
{
 (void)unused;
 pthread_mutex_lock(&lock);
 unsigned turn=++paced_waiting;
 pthread_cond_broadcast(&cond);
 while(paced_released<turn)pthread_cond_wait(&cond,&lock);
 pthread_mutex_unlock(&lock);
}

static void progressing_jobs(void)
{
 paced_calls=8;
 poll_seconds=2;
 for(unsigned i=0;i<paced_calls;i++)bb_later(BB_JOB_ROOM_READ,paced_job,NULL);
 pthread_mutex_lock(&lock);
 while(!paced_waiting)pthread_cond_wait(&cond,&lock);
 pthread_mutex_unlock(&lock);
 assert(bb_platform_saves(BB_SAVES_EXIT)==BB_SAVES_CLOSE);
 assert(!abandoned && !timeout_logs && apt_turns>=24 && playlog_flushes==1);
}

/* A first Play's folder still made on the save worker when the app closes: one job of many slow card steps (new
 * folders, renames: bbfs). Each step tells the close watch the worker moves on; the job as a whole takes longer
 * than the 20 s the watch allows without progress, and must not be taken for a stalled one. */
static void folder_steps(void *unused)
{
 (void)unused;
 for(unsigned i=0;i<paced_calls;i++){
  paced_job(NULL);
  char dir[32];snprintf(dir,sizeof(dir),"folder-step-%u",i);
  assert(bbfs_mkdir(dir)==BBFS_OK);
 }
}
static void progressing_folder(void)
{
 paced_calls=12;
 poll_seconds=2;
 bb_later(BB_JOB_STATE,folder_steps,NULL);   /* the folder job's kind exists in game-folder builds only */
 pthread_mutex_lock(&lock);
 while(!paced_waiting)pthread_cond_wait(&cond,&lock);
 pthread_mutex_unlock(&lock);
 assert(bb_platform_saves(BB_SAVES_EXIT)==BB_SAVES_CLOSE);
 if(abandoned || timeout_logs){fprintf(stderr,"exit: a slow folder job was taken for a stalled one\n");exit(1);}
 struct stat st;assert(!stat("folder-step-11",&st));
 puts("Exit waits for a slow first-play folder: each step counts as progress PASS");
}

static void suspend_exit_question(void)
{
 const char *path="exit-suspended.sav";
 void *data=malloc(4);assert(data);memcpy(data,"kept",4);
 safe_format_t fmt={.size=4};
 int ticket=bb_final_take(path,&fmt,data,0,0);assert(ticket>=0);
 fail_exit_write=true;
 assert(!bb_final_write(ticket) && failed_exit_writes==1);
 exit_question=true;
 assert(bb_platform_saves(BB_SAVES_EXIT)==BB_SAVES_CLOSE);
 assert(rights && retries==2 && !bb_save_final_failed());
 FILE *f=fopen(path,"rb");char got[4];
 assert(f && fread(got,1,4,f)==4 && !memcmp(got,"kept",4) && !fclose(f));
 puts("HOME during the exit save question retains the failed snapshot and asks again on resume PASS");
}

/* The config fixture covers config.c serialization. Here the real settings exit
 * controller queues and waits for an atomic config write on the real save worker. */
static bool settings_written;
static void write_exit_settings(void *unused)
{
 (void)unused;
 safe_format_t fmt={.size=4};
 assert(threadGetCurrent() && !bb_save_final_failed());
 settings_written=safe_write("dialog-settings.ini",&fmt,"new!",true);
}
void config_save_on_exit(void)
{
 (void)bb_later_try(BB_JOB_SETTINGS,write_exit_settings,NULL);
}
bool config_last_save_ok(void){return settings_written;}

static void close_exit_question(void)
{
 const safe_format_t fmt={.size=4};
 const char *path="dialog-retained.sav";
 void *data=malloc(4);assert(data);memcpy(data,"kept",4);
 int ticket=bb_final_take(path,&fmt,data,0,0);assert(ticket>=0);
 bb_final_defer_failed(ticket);
 close_in_question=true;
 assert(bb_platform_saves(BB_SAVES_EXIT)==BB_SAVES_CLOSE);
 assert(system_closing && !rights && !apt_turns && retries==1);
 assert(!abandoned && !bb_save_final_failed() && postcard_syncs==1);
 assert(bb_platform_settings_exit() && config_last_save_ok());
 void *saved=safe_load(path,&fmt,0,NULL);
 assert(saved && !memcmp(saved,"kept",4));
 safe_release(saved);
 saved=safe_load("dialog-settings.ini",&fmt,0,NULL);
 assert(saved && !memcmp(saved,"new!",4));
 safe_release(saved);
 puts("HOME Close inside the exit dialog drains dialog work, retries the retained save and writes settings PASS");
}

int main(int argc, char **argv)
{
 owner=pthread_self();
	assert((argc == 2 || argc == 3) && !chdir(argv[1]));
 if(argc==3 && !strcmp(argv[2],"exit-dialog-close")){
  close_exit_question();
  return 0;
 }
 if(argc==3 && !strcmp(argv[2],"full-queue-close")){
  full_queue_on_close();
  puts("Close drains all 32 pending jobs in order before starting the required write PASS");
  return 0;
 }
 if(argc==3 && !strcmp(argv[2],"ps1-close")){
  ps1_close_write();
  return 0;
 }
 if(argc==3 && !strcmp(argv[2],"exit-suspend")){
  suspend_exit_question();
  return 0;
 }
 if(argc==3 && !strcmp(argv[2],"direct-close")){
  stalled_postcard();
  stalled_direct_write(false);
  stalled_direct_write(true);
  puts("Direct Close keeps stalled postcard and save workers alive, and the old files recover PASS");
  return 0;
 }
 if(argc==3 && !strcmp(argv[2],"stalled")){
  stalled_exit(1,false);
  stalled_exit(2,false);
  stalled_exit(1,true);
  stalled_exit(3,false);
  stalled_exit(3,true);
  stalled_exit(4,false);
  stalled_join(false);
  stalled_join(true);
  stalled_battery();
  close_worker_runs_once();
  puts("Stalled writes and retries time out, keep ownership and recover the old save PASS");
  return 0;
 }
 if(argc==3 && !strcmp(argv[2],"folder-progress")){progressing_folder();return 0;}
 if(argc==3 && !strcmp(argv[2],"progress")){
  progressing_exit(false,false);
  progressing_exit(false,true);
  progressing_exit(true,false);
  progressing_history();
  progressing_jobs();
  puts("Exit checks chunk and job progress, excludes APT suspension and caps total active waiting PASS");
  return 0;
 }
 if(argc==3 && !strcmp(argv[2],"slow")){
  slow_exit(false);
  slow_exit(true);
  puts("Exit waits for saves beyond three seconds, services APT, and preserves bytes after system Close PASS");
  return 0;
 }
 if(argc==3 && !strcmp(argv[2],"suspend")){
  void *data=malloc(4);assert(data);memcpy(data,"kept",4);
  safe_format_t fmt={.size=4};int t=bb_final_take("suspended.sav",&fmt,data,0,0);assert(t>=0);
  bb_final_defer_failed(t);
  suspend_in_question=true;
  bb_launch_save_choice choice={0};
  assert(bb_platform_start_saves(&choice)==BB_SAVES_SUSPENDED);
  assert(!rights && bb_save_final_failed() && !exists("suspended.sav"));
  assert(bb_platform_saves(BB_SAVES_MENU)==BB_SAVES_SUSPENDED);
  assert(bb_platform_menu_running() && rights);
  dialog_test=true;
  assert(bb_platform_saves(BB_SAVES_MENU)==BB_SAVES_WAITING);
  bb_save_settle();assert(!bb_save_final_failed());
  FILE *f=fopen("suspended.sav","rb");char got[4];
  assert(f && fread(got,1,4,f)==4 && !memcmp(got,"kept",4));fclose(f);
  puts("GPU rights lost inside save dialog: retained file retries after resume PASS");return 0;
 }
 if(argc==3){
  dialog_test=true;
  for(unsigned scenario=0;scenario<3;scenario++){
   notices=retries=0;discard_files=scenario==2;
   bb_final_capture_failed();
   if(scenario){
    void *data=malloc(4);assert(data);memcpy(data,"new!",4);
    safe_format_t fmt={.size=4};int t=bb_final_take("retained.sav",&fmt,data,0,0);assert(t>=0);
    bb_final_defer_failed(t);
   }
   bb_launch_save_choice choice={0};
   int outcome=bb_platform_start_saves(&choice);
   assert(outcome==(scenario==1?BB_SAVES_WAITING:BB_SAVES_GO));
   bb_save_settle();
   assert(notices==1 && retries==(scenario!=0) && !bb_save_final_failed());
   if(scenario==1){FILE *f=fopen("retained.sav","rb");char data[4];assert(f && fread(data,1,4,f)==4 && !memcmp(data,"new!",4));fclose(f);assert(!unlink("retained.sav"));}
   if(scenario==2)assert(access("retained.sav",F_OK));
  }
  puts("Capture notice: no SD/retry advice without bytes; mixed retained files require retry/discard PASS");return 0;
 }
	mkdir("sdmc:", 0700); mkdir("sdmc:/3ds", 0700); mkdir("sdmc:/3ds/BreadBox", 0700); mkdir("sdmc:/3ds/BreadBox/saves", 0700);
	playlog_begin("gba:EXIT");
	playlog_end();   // its write goes to the later thread and waits there
	pthread_mutex_lock(&lock);
	while (!entered) pthread_cond_wait(&cond, &lock);
	pthread_mutex_unlock(&lock);
	pthread_t t;
	assert(!pthread_create(&t, NULL, leave, NULL));   // the player leaves now
	usleep(20000);
	pthread_mutex_lock(&lock);
	released = 1;   // the write in flight fails
	pthread_cond_broadcast(&cond);
	pthread_mutex_unlock(&lock);
	pthread_join(t, NULL);
	assert(calls == 2 && exists("sdmc:/3ds/BreadBox/saves/playlog.ini"));
	puts("Exit: a play-log write failing on the later thread is tried once more after it settles, and waited for: PASS");

	system_closing = true;
	playlog_begin("gba:CLOSE");
	refused_thread_starts = 1;
	playlog_end();
	assert(!refused_thread_starts && calls == 2 && playlog_pending());
	assert(bb_platform_saves(BB_SAVES_EXIT) == BB_SAVES_CLOSE);
	assert(calls == 3 && !playlog_pending());
	system_closing = false;
	puts("Close: a refused play-log worker leaves the data pending and the exit flush writes it: PASS");

	/* P3 2: 16 migrations, their job fails while 16 more come and the list cannot grow */
	assert(playlog_toggle_favourite("LEGACY"));
	bb_save_settle();
	for (int i = 0; i < 16; i++) {
		char key[40];
		snprintf(key, sizeof(key), "gba:OOM_%02d", i);
		playlog_adopt_key("LEGACY", key);
	}
	fail_favs = 1;
	bb_save_settle();   // the failed job, then the one the new migrations asked for (still no memory)
	fail_alloc = 0;
	for (int i = 0; i < 32; i++) assert(exists(marker_of(i)));   // the first 16 too
	playlog_flush();
	bb_save_settle();
	assert(!playlog_toggle_favourite("gba:OOM_00"));   // unstarred now: stays so on the next adoption
	bb_save_settle();
	playlog_adopt_key("LEGACY", "gba:OOM_00");
	bb_save_settle();
	assert(!playlog_favourite("gba:OOM_00"));
	puts("Play log markers: a failed job's markers stay queued without new memory, all 32 written by the next job, unstar kept: PASS");
	return 0;
}
