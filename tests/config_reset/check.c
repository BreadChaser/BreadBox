#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>
static int duplicate_fail=-1;
static char *fault_duplicate(const char *s){if(duplicate_fail==0){duplicate_fail=-1;return NULL;}if(duplicate_fail>0)duplicate_fail--;return strdup(s);}
#define bb_smallheap_dup fault_duplicate   /* config.c keeps its core settings through this */
/* BreadBox: resetting the PlayStation settings resets PlayStation values only.
 * Runs the real config.c / input.c / theme.c against the host harness (tests/app/host/check.c). */
#define main harness_main
#include "../app/host/check.c"
#undef main
#undef bb_smallheap_dup
#include "bb_index.h"
static void (*folder_job)(void *);
static void *folder_arg;
static bool folder_worker, folder_stopping, folder_exists;
static unsigned folder_scans;
static bool folder_refresh;
bool bb_index_background_start(void){return true;}
bool bb_index_cancelled(void){return folder_stopping;}
bool bb_index_defer_visible(void (*fn)(void *),void *arg)
{
 assert(!folder_job);
 folder_job=fn;folder_arg=arg;
 return true;
}
void bb_index_start(const char *root,bool refresh)
{
 assert(!folder_worker && !strcmp(root,"sdmc:/roms"));
 folder_scans++;folder_refresh=refresh;
}
bool bb_index_discover(const char *saved,char *out,size_t cap)
{
 assert(folder_worker && !strcmp(saved,"sdmc:/lost"));
 snprintf(out,cap,"sdmc:/roms");
 return folder_exists;
}
static void run_folder_job(void)
{
 assert(folder_job);
 folder_worker=true;folder_job(folder_arg);folder_worker=false;
 folder_job=NULL;
}
// the real discovery's normalizing rule, reduced: a folder named like a system stands for its parent
bool bb_index_root_normalize(const char *path, char *out, size_t cap)
{
 snprintf(out, cap, "%s", path);
 char *slash = strrchr(out, '/');
 if (slash && slash[1] && !strcmp(slash + 1, "gba")) *slash = 0;
 return true;
}
#include "../../app/ui/breadbox_gamesdir.c"
bool ps1_3d_available(void) { return true; }
bool bb_session_active(void) { return false; }
void sfx_play(int e) { (void)e; }
void sfx_now(int e) { (void)e; }
void sfx_default(int e) { (void)e; }
void sfx_cancel(void) {}
void sfx_flush(void) {}void sfx_new_frame(void){}void sfx_page_turn(void){}
bool sfx_close_said(void) { return false; }

static int read_fault, config_writes, config_reads, answers, tmp_fault, cut_at=-1;
static void (*during_write)(void);
static bool reset_requested, retry_requested;
FILE *__real_fopen(const char *, const char *);
static void cut_point(void);

static void write_sized(const char *path,size_t size)
{
 FILE *f=fopen(path,"wb");assert(f);
 char block[4096];memset(block,'x',sizeof(block));block[0]='#';
 while(size){size_t n=size<sizeof(block)?size:sizeof(block);assert(fwrite(block,1,n,f)==n);size-=n;}
 assert(!fclose(f));
}

static ssize_t fail_after_line(void *cookie,char *buffer,size_t size)
{
 static const char prefix[]="show_fps=2\ngames_dir=sdmc:/half\n";
 size_t *at=cookie;
 if(*at==sizeof(prefix)-1){errno=EIO;return -1;}
 if(size>sizeof(prefix)-1-*at)size=sizeof(prefix)-1-*at;
 memcpy(buffer,prefix+*at,size);*at+=size;
 return (ssize_t)size;
}
FILE *__wrap_fopen(const char *path,const char *mode)
{
 if(!strcmp(path,PSX3D_CONFIG ".tmp") && mode[0]=='w'){
  config_writes++;
  cut_point();
  if(during_write){void (*h)(void)=during_write;during_write=NULL;h();}   /* a change made while the write is in flight */
  if(tmp_fault>0){__atomic_fetch_sub(&tmp_fault,1,__ATOMIC_RELAXED);errno=EIO;return NULL;}
 }
 if(!strcmp(path,PSX3D_CONFIG) && mode[0]=='r')__atomic_fetch_add(&config_reads,1,__ATOMIC_RELAXED);
 if(read_fault && !strcmp(path,PSX3D_CONFIG) && mode[0]=='r'){
  int fault=read_fault;read_fault=0;
  if(fault==1){errno=EIO;return NULL;}
  static size_t at;at=0;
  return fopencookie(&at,"r",(cookie_io_functions_t){.read=fail_after_line});
 }
 return __real_fopen(path,mode);
}
bool bb_platform_menu_running(void){return true;}
bool aptShouldClose(void){return false;}
/* The production dialog is already included by the host harness. Wrap calls
 * from the recovery controller so the tests can exercise each answer. */
bool __wrap_ui_confirm_notice(const char *title,const char *text,const char *yes,const char *no,bool game)
{
 (void)text;(void)yes;(void)no;assert(!game);
 if(++answers==1){assert(!strcmp(title,"Settings unavailable"));return retry_requested;}
 assert(answers==2 && !strcmp(title,"Use default settings?"));
 return reset_requested;
}
bool __wrap_ui_confirm_destructive(const char *title,const char *text,const char *yes,const char *no,bool game)
{
 return __wrap_ui_confirm_notice(title,text,yes,no,game);   /* the recovery controller's destructive answer is scripted the same way */
}
/* The settings file is written by the later thread: nothing when nothing changed, the latest change when several come, atomic,
 * retried, told to the player when it still fails, and flushed by sync. A queue the test runs by hand stands in for the thread. */
static struct {void (*fn)(void *);void *arg;} later_q[8];
static int later_n;
static void later_queue(void (*fn)(void *),void *arg){assert(later_n<8);later_q[later_n].fn=fn;later_q[later_n++].arg=arg;}
static void later_run(void){for(int i=0;i<later_n;i++)later_q[i].fn(later_q[i].arg);later_n=0;}
static void set_dir(const char *dir){snprintf(g_cfg.last_dir,sizeof g_cfg.last_dir,"%s",dir);}
static void change_while_writing(void){set_dir("sdmc:/five");config_save();}
size_t __sanitizer_get_current_allocated_bytes(void);   /* ASan: the bytes the program has allocated now */
static void fresh_file(void){remove(PSX3D_CONFIG);remove(PSX3D_CONFIG ".bak");remove(PSX3D_CONFIG ".tmp");}
static bool refuse_close_queue;
static bool later_try_queue(bb_later_kind kind,void (*fn)(void *),void *arg)
{
 assert(kind==BB_JOB_SETTINGS);
 if(refuse_close_queue)return false;
 later_queue(fn,arg);
 return true;
}
static void deferred_writes(void)
{
 host_later_hook=later_queue;host_later_try_hook=later_try_queue;host_settle_hook=later_run;later_n=0;
 fresh_file();
 assert(config_load()==CONFIG_MISSING);
 config_writes=0;set_dir("sdmc:/one");
 config_save();
 assert(later_n==1 && config_writes==0 && access(PSX3D_CONFIG,F_OK));   /* queued: the menu thread did no SD work */
 later_run();
 assert(config_writes==1 && config_last_save_ok() && contains(PSX3D_CONFIG,"last_dir=sdmc:/one\n"));
 refuse_close_queue=true;set_dir("sdmc:/close");
 config_save_on_exit();
 assert(later_n==0 && config_writes==1 && !config_last_save_ok());
 assert(contains(PSX3D_CONFIG,"last_dir=sdmc:/one\n"));
 refuse_close_queue=false;
 config_save_on_exit();assert(later_n==1);
 later_run();assert(config_last_save_ok() && contains(PSX3D_CONFIG,"last_dir=sdmc:/close\n"));
 set_dir("sdmc:/one");config_save();later_run();
 config_writes=1;
 config_reads=0;config_save();config_save();
 assert(later_n==0 && config_writes==1 && config_last_save_ok() && !config_reads);   /* unchanged: no task, no SD operation, no read */
 config_reads=0;
 assert(config_load()==CONFIG_READ && !strcmp(g_cfg.last_dir,"sdmc:/one") && config_reads==1);   /* (b) the load reads the file once */
 config_reads=0;config_save();
 assert(later_n==0 && config_writes==1 && !config_reads && config_last_save_ok());   /* backing out of Settings after a load: zero SD operations */
 /* (b) not stale: a file another writer (an older build, a hand edit) left differently is written once, tidy */
 write_text(PSX3D_CONFIG,"last_dir=sdmc:/one\nunknown=1\n");
 assert(config_load()==CONFIG_READ);
 config_save();assert(later_n==1);later_run();
 assert(config_writes==2 && !contains(PSX3D_CONFIG,"unknown=") && contains(PSX3D_CONFIG,"last_dir=sdmc:/one\n"));
 config_save();assert(later_n==0);
 set_dir("sdmc:/two");config_save();set_dir("sdmc:/three");config_save();
 assert(later_n==1 && config_writes==2);   /* two changes before the write: one task */
 later_run();
 assert(config_writes==3 && contains(PSX3D_CONFIG,"last_dir=sdmc:/three\n") && !contains(PSX3D_CONFIG,"sdmc:/two"));
 set_dir("sdmc:/four");config_save();
 during_write=change_while_writing;later_run();   /* (c) another change while the write is in flight: not dropped */
 assert(later_n==0 && config_writes==5 && contains(PSX3D_CONFIG,"last_dir=sdmc:/five\n") && config_last_save_ok());
 /* 2: a write that fails is tried again by the writer; one that fails every try is told to the player and asked for again */
 (void)config_save_notice_take();
 set_dir("sdmc:/six");config_save();tmp_fault=2;config_writes=0;later_run();
 assert(config_writes==3 && config_last_save_ok() && contains(PSX3D_CONFIG,"last_dir=sdmc:/six\n") && !config_save_notice_take());
 set_dir("sdmc:/seven");config_save();tmp_fault=3;config_writes=0;later_run();
 assert(config_writes==3 && !config_last_save_ok() && contains(PSX3D_CONFIG,"last_dir=sdmc:/six\n"));   /* the last whole file stays */
 assert(ui_postcard_failure_draw() && !config_save_notice_take());   /* the save-failed notice is up, once */
 for(int i=1;i<POSTCARD_FAILURE_FRAMES;i++)assert(ui_postcard_failure_draw());
 assert(!ui_postcard_failure_draw());   /* and goes after its time */
 config_save();
 assert(later_n==1);   /* the same text again is written again, not taken for written */
 later_run();
 assert(config_last_save_ok() && contains(PSX3D_CONFIG,"last_dir=sdmc:/seven\n") && !config_save_notice_take());
 /* 3: the sync form's answer is the writer's own result, read after the writer ended */
 set_dir("sdmc:/eight");
 assert(config_save_sync() && later_n==0 && contains(PSX3D_CONFIG,"last_dir=sdmc:/eight\n"));   /* done when it returns */
 set_dir("sdmc:/nine");config_save();tmp_fault=3;   /* queued, then the card fails while the sync waits for it */
 assert(!config_save_sync() && contains(PSX3D_CONFIG,"last_dir=sdmc:/eight\n"));
 tmp_fault=3;assert(!config_save_sync());   /* unchanged but never written: tried again, false again */
 assert(config_save_sync() && contains(PSX3D_CONFIG,"last_dir=sdmc:/nine\n"));
 (void)config_save_notice_take();
 host_later_hook=NULL;host_later_try_hook=NULL;host_settle_hook=NULL;
 puts("The settings file: written later, once for several changes, never when unchanged, retried, told when it fails PASS");
}
/* 5: nothing of the settings file stays on the heap once its write is done (a game starts on a settled writer) */
static void settings_off_heap(void)
{
 host_later_hook=later_queue;host_settle_hook=later_run;later_n=0;
 fresh_file();assert(config_load()==CONFIG_MISSING);
 size_t before=__sanitizer_get_current_allocated_bytes();
 set_dir("sdmc:/ten");config_save();set_dir("sdmc:/eleven");config_save();later_run();
 set_dir("sdmc:/twelve");config_save();tmp_fault=3;later_run();(void)config_save_notice_take();
 assert(__sanitizer_get_current_allocated_bytes()==before);
 config_save();later_run();assert(__sanitizer_get_current_allocated_bytes()==before);
 host_later_hook=NULL;host_settle_hook=NULL;
 puts("Nothing of the settings file stays on the heap after its write PASS");
}
/* 1: an update asks for the settings on the menu thread; its worker only reads the result. A worker that gives up (abort,
 * its save budget) before the write finished refuses the install, and the write still lands: the next start has it. */
static void update_abort_keeps_settings(void)
{
 host_later_hook=later_queue;host_settle_hook=later_run;later_n=0;
 fresh_file();assert(config_load()==CONFIG_MISSING);
 set_dir("sdmc:/before-update");config_save();   /* the approval (bb_update_tick, menu thread) */
 assert(later_n==1 && !config_last_save_ok());   /* the worker's bounded wait ends first: no install */
 later_run();   /* the menu goes on, the writer finishes */
 assert(config_last_save_ok());
 assert(config_load()==CONFIG_READ && !strcmp(g_cfg.last_dir,"sdmc:/before-update"));
 host_later_hook=NULL;host_settle_hook=NULL;
 puts("An update that gives up before the settings write refuses the install and loses no setting PASS");
}
/* (c) the power goes at any step of a write: the next start reads the whole old file or the whole new one. The child is cut at
 * the n-th file operation of its write (before it runs), the parent loads what is left. */
#include <sys/wait.h>
int __real_rename(const char *,const char *);
int __real_remove(const char *);
static void cut_point(void){if(cut_at>=0 && cut_at--==0)_exit(0);}
int __wrap_rename(const char *a,const char *b){cut_point();return __real_rename(a,b);}
int __wrap_remove(const char *a){cut_point();return __real_remove(a);}
static void power_cuts(void)
{
 int whole_new=0,whole_old=0;
 for(int at=0;;at++){
  fresh_file();
  assert(config_load()==CONFIG_MISSING);set_dir("sdmc:/old");assert(config_save_sync());
  fflush(NULL);
  pid_t child=fork();assert(child>=0);
  if(!child){cut_at=at;set_dir("sdmc:/new");(void)config_save_sync();cut_at=-1;_exit(3);}
  int status;assert(waitpid(child,&status,0)==child && WIFEXITED(status));
  assert(config_load()==CONFIG_READ);
  bool is_new=!strcmp(g_cfg.last_dir,"sdmc:/new"),is_old=!strcmp(g_cfg.last_dir,"sdmc:/old");
  if(!is_new && !is_old)fprintf(stderr,"cut %d: read %s\n",at,g_cfg.last_dir);   /* which step broke it */
  assert(is_new || is_old);
  whole_new+=is_new;whole_old+=is_old;
  if(WEXITSTATUS(status)==3){assert(is_new);break;}   /* not cut: the write ran to its end */
  assert(at<16);
 }
 assert(whole_old>0 && whole_new>0);
 fresh_file();
 puts("A power cut at any step of a settings write leaves the whole old file or the whole new one PASS");
}
/* 4: the real hand-over between the menu thread and a writer thread (started when idle, ended when its queue is empty, joined
 * by settle, like bb_later): many changes, some while a write runs, some failing; after each settle the newest is on the card. */
#include <pthread.h>
static pthread_mutex_t lq_lock=PTHREAD_MUTEX_INITIALIZER;
static struct {void (*fn)(void *);void *arg;} lq[32];
static int lq_n;static bool lq_running,lq_started;static pthread_t lq_thread;
static void *lq_main(void *unused)
{
 (void)unused;
 for(;;){
  pthread_mutex_lock(&lq_lock);
  if(!lq_n){lq_running=false;pthread_mutex_unlock(&lq_lock);return NULL;}
  void (*fn)(void *)=lq[0].fn;void *arg=lq[0].arg;memmove(lq,lq+1,--lq_n*sizeof(lq[0]));
  pthread_mutex_unlock(&lq_lock);
  fn(arg);
 }
}
static void lq_settle(void){if(lq_started){pthread_join(lq_thread,NULL);lq_started=false;}}
static void lq_push(void (*fn)(void *),void *arg)
{
 pthread_mutex_lock(&lq_lock);
 assert(lq_n<32);lq[lq_n].fn=fn;lq[lq_n++].arg=arg;
 if(!lq_running){lq_settle();lq_running=true;lq_started=true;assert(!pthread_create(&lq_thread,NULL,lq_main,NULL));}
 pthread_mutex_unlock(&lq_lock);
}
static void threaded_handover(void)
{
 host_later_hook=lq_push;host_settle_hook=lq_settle;
 fresh_file();assert(config_load()==CONFIG_MISSING);
 char dir[32];
 for(int i=0;i<3000;i++){
  snprintf(dir,sizeof dir,"sdmc:/t%d",i);set_dir(dir);
  if(i%97==13)__atomic_store_n(&tmp_fault,1,__ATOMIC_RELAXED);
  config_save();
  if(i%7==3){struct timespec t={0,(i%5)*20000};nanosleep(&t,NULL);}
  if(i%250==249){
   lq_settle();
   assert(config_last_save_ok() && contains(PSX3D_CONFIG,dir));   /* no change stranded, none lost */
  }
 }
 __atomic_store_n(&tmp_fault,3,__ATOMIC_RELAXED);set_dir("sdmc:/failed");
 assert(!config_save_sync() && config_save_notice_take());   /* a failed write is never reported as written */
 assert(config_save_sync() && contains(PSX3D_CONFIG,"last_dir=sdmc:/failed\n"));
 lq_settle();(void)config_save_notice_take();
 host_later_hook=NULL;host_settle_hook=NULL;
 puts("Menu and writer threads hand the settings over without losing or stranding a change PASS");
}
static void settings_read_failures(void)
{
 static const char original[]="seen_version=0.1.0\nshow_fps=1\ngames_dir=sdmc:/my-roms\nmap_A=8\nhotkey_ff=off\n";
 for(int fault=1;fault<=2;fault++){
  write_text(PSX3D_CONFIG,original);
  read_fault=fault;config_writes=0;
  config_result expected=fault==1?CONFIG_UNREADABLE:CONFIG_PARTIAL;
  assert(config_load()==expected && !read_fault);
  assert(!g_cfg.games_dir[0] && !config_seen_version[0] && !config_setting_changed("show_fps"));
  bb_whatsnew_boot(true);
  assert(bb_whatsnew_take());
  bb_welcome_boot(true,0);config_migrate_touch_side();config_save();
  assert(!config_writes && !config_last_save_ok() && contains(PSX3D_CONFIG,original));
  answers=0;retry_requested=false;
  assert(config_recovery_prompt(expected)==expected && answers==2);
  config_save();assert(!config_writes && contains(PSX3D_CONFIG,original));
  answers=0;retry_requested=true;
  assert(config_recovery_prompt(expected)==CONFIG_READ && answers==1);
  assert(g_cfg.show_fps==1 && !strcmp(g_cfg.games_dir,"sdmc:/my-roms") && !strcmp(config_seen_version,"0.1.0"));
  assert(config_setting_changed("map_A") && input_hotkey_get(0)==0);
  bb_whatsnew_boot(true);
  assert(!config_writes && bb_whatsnew_due());
  assert(bb_whatsnew_take());
  assert(config_writes==1 && config_last_save_ok() && contains(PSX3D_CONFIG,"games_dir=sdmc:/my-roms\n"));
 }
 write_text(PSX3D_CONFIG,original);
 read_fault=1;assert(config_load()==CONFIG_UNREADABLE);
 answers=0;retry_requested=false;reset_requested=true;
 assert(config_recovery_prompt(CONFIG_UNREADABLE)==CONFIG_MISSING && answers==2);
 assert(contains(PSX3D_CONFIG ".bad",original));
 config_save();assert(config_last_save_ok() && !contains(PSX3D_CONFIG,"sdmc:/my-roms"));

 remove(PSX3D_CONFIG);
 write_text(PSX3D_CONFIG ".tmp","partial");
 assert(config_load()==CONFIG_PARTIAL);
 config_save();assert(!config_last_save_ok() && contains(PSX3D_CONFIG ".tmp","partial"));
 remove(PSX3D_CONFIG ".tmp");
 write_text(PSX3D_CONFIG ".bak",original);
 assert(config_load()==CONFIG_READ && contains(PSX3D_CONFIG,original));
 remove(PSX3D_CONFIG);
 assert(config_load()==CONFIG_MISSING && !g_cfg.games_dir[0]);
 config_writes=0;bb_whatsnew_boot(false);
 assert(config_writes==0 && bb_whatsnew_due());
 assert(bb_whatsnew_take());
 assert(config_writes==1 && config_last_save_ok() && contains(PSX3D_CONFIG,"seen_version="));
 remove(PSX3D_CONFIG);
 assert(config_load()==CONFIG_MISSING);
 puts("Settings open and mid-read faults block healthy writes until recovery; missing config gets defaults PASS");
}

static void large_settings(void)
{
 struct stat st;
 FILE *f=fopen(PSX3D_CONFIG,"w");assert(f);
 assert(fputs("show_fps=1\nunknown=",f)>=0);
 for(int i=0;i<4096;i++)assert(fputc('x',f)!=EOF);
 assert(fputs("show_fps=2\n",f)>=0);   /* part of the overlong line */
 for(int i=0;i<3072;i++)assert(fputs("# padding for config.ini\n",f)>=0);
 assert(fputs("games_dir=sdmc:/after-padding\n",f)>=0 && ftell(f)>70*1024 && !fclose(f));
 assert(config_load()==CONFIG_READ && g_cfg.show_fps==1 && !strcmp(g_cfg.games_dir,"sdmc:/after-padding"));
 config_save();
 assert(config_last_save_ok() && !contains(PSX3D_CONFIG,"unknown="));
 assert(config_load()==CONFIG_READ && g_cfg.show_fps==1);

 remove(PSX3D_CONFIG ".bak");remove(PSX3D_CONFIG ".bad");remove(PSX3D_CONFIG ".bad2");
 assert(!remove(PSX3D_CONFIG));
 write_sized(PSX3D_CONFIG,1024*1024);
 assert(config_load()==CONFIG_READ && !stat(PSX3D_CONFIG,&st) && st.st_size==1024*1024);
 remove(PSX3D_CONFIG ".bak");
 assert(!remove(PSX3D_CONFIG));
 write_sized(PSX3D_CONFIG,1024*1024+1);
 assert(config_load()==CONFIG_MISSING && !stat(PSX3D_CONFIG ".bad",&st) && st.st_size==1024*1024+1);
 assert(!remove(PSX3D_CONFIG ".bad"));

 /* A folder at the primary name is parked, then a complete backup is restored. */
 assert(!mkdir(PSX3D_CONFIG,0700));
 write_text(PSX3D_CONFIG ".bak","show_fps=1\ngames_dir=sdmc:/backup\n");
 assert(config_load()==CONFIG_READ && g_cfg.show_fps==1 && !strcmp(g_cfg.games_dir,"sdmc:/backup"));
 assert(!stat(PSX3D_CONFIG ".bad",&st) && S_ISDIR(st.st_mode));
 assert(!remove(PSX3D_CONFIG));
 assert(!remove(PSX3D_CONFIG ".bad"));

 /* Exercise the app's writer too. Each line fills the parser's buffer before
  * the newline, and the resulting native configuration exceeds 64 KiB. */
 char value[PATH_LEN+64-(sizeof("core.fixture_000=")-1)];
 memset(value,'v',sizeof(value)-1);
 value[sizeof(value)-1]=0;
 for(int i=0;i<124;i++){
  char key[20];snprintf(key,sizeof(key),"fixture_%03d",i);
  config_set_user_core_override(key,value);
 }
 config_save();assert(config_last_save_ok());
 assert(!stat(PSX3D_CONFIG,&st) && st.st_size>64*1024);
 assert(config_load()==CONFIG_READ);
 for(int i=0;i<124;i++){
  char key[20];snprintf(key,sizeof(key),"fixture_%03d",i);
  const char *got=config_core_override(key);assert(got && !strcmp(got,value));
 }
 assert(!remove(PSX3D_CONFIG));
 f=fopen(PSX3D_CONFIG,"w");assert(f);
 for(int i=0;i<8193;i++)assert(fputs("unknown=value\n",f)>=0);
 assert(!fclose(f));config_writes=0;
 assert(config_load()==CONFIG_PARTIAL);
 config_save();
 assert(!config_writes && !stat(PSX3D_CONFIG,&st) && st.st_size==8193*(long)(sizeof("unknown=value\n")-1));
 assert(!remove(PSX3D_CONFIG) && config_load()==CONFIG_MISSING);
 puts("Native settings skip an overlong line and accept 70 KiB input and large writer round trips PASS");
}

static int other_than(int v, int n) { return (v + 1) % n; }

/* Customize > Paper: saved by name, read back (names or 0..3), anything else is "follow the theme", kept by the
 * PlayStation reset, cleared by the Customize reset. */
static void write_config_line(const char *line){FILE *f=fopen(PSX3D_CONFIG,"w");assert(f);fputs(line,f);fclose(f);}
static void unified_side(void)
{
 for(int model=0;model<2;model++)for(int menu=-1;menu<=1;menu++)for(int play=0;play<=1;play++){
  clean_input(model);
  fresh_file();
  remove(bbp_touch_side_marker());
  char text[128];
  snprintf(text,sizeof text,"%stouch_click_left=%d\n",menu<0?"":menu?"action_rail_side=right\n":"action_rail_side=left\n",play);
  write_config_line(text);
  assert(config_load()==CONFIG_READ);
  config_migrate_touch_side();
  assert(!access(bbp_touch_side_marker(),F_OK) && !contains(PSX3D_CONFIG,"touch_click_left="));
  assert(config_load()==CONFIG_READ && config_rail_side()==menu);
  config_rail_side_set(!menu);later_run();
  config_migrate_touch_side();
  assert(config_load()==CONFIG_READ && config_rail_side()==!menu);
 }
}

static void paper_style_round_trip(void)
{
 static const char *const names[]={"paper_style=notebook\n","paper_style=blue-grid\n","paper_style=black-sketchbook\n","paper_style=green-ledger\n"};
 fresh_file();
 assert(config_load()==CONFIG_MISSING && config_paper_style()==-1);
 for(int p=0;p<4;p++){
  config_paper_style_set(p);later_run();
  assert(config_paper_style()==p && contains(PSX3D_CONFIG,names[p]));
  write_config_line(names[(p+1)%4]);                       /* the file wins on the next start */
  assert(config_load()==CONFIG_READ && config_paper_style()==(p+1)%4);
 }
 write_config_line("paper_style=2\n");assert(config_load()==CONFIG_READ && config_paper_style()==2);
 write_config_line("paper_style=7\n");assert(config_load()==CONFIG_READ && config_paper_style()==-1);
 write_config_line("paper_style=sepia\n");assert(config_load()==CONFIG_READ && config_paper_style()==-1);
 write_config_line("last_dir=sdmc:/x\n");assert(config_load()==CONFIG_READ && config_paper_style()==-1);
 config_paper_style_set(1);later_run();                        /* the PlayStation reset keeps it */
 config_reset_defaults();later_run();
 assert(config_paper_style()==1 && contains(PSX3D_CONFIG,names[1]));
 config_customize_defaults();later_run();                      /* the Customize reset clears it */
 assert(config_paper_style()==-1 && !contains(PSX3D_CONFIG,"paper_style="));
 config_paper_style_set(3);later_run();config_paper_style_set(-1);later_run();   /* X on the row */
 assert(config_paper_style()==-1 && !contains(PSX3D_CONFIG,"paper_style="));
 config_paper_style_set(99);assert(config_paper_style()==-1);
 config_save();later_run();
}
/* Customize > Font and Icons: text ids in config.ini. "" (Theme) is never written; legacy ui_font=0/1 mean hand/clean;
 * an unknown or unsafe id reads as Theme; the PlayStation reset keeps both, the Customize reset clears both. */
static void font_and_icons_round_trip(void)
{
 static const char *const fonts[]={"hand","clean","classic","mono","pixel","rounded","sd:My Font"};
 static const char *const icons[]={"hand","clean","sd:Pack-1"};
 fresh_file();
 assert(config_load()==CONFIG_MISSING && !config_ui_font_id()[0] && !config_icon_pack_id()[0]);
 for(unsigned i=0;i<sizeof(fonts)/sizeof(fonts[0]);i++){
  char line[96];
  config_ui_font_set_id(fonts[i]);later_run();
  snprintf(line,sizeof(line),"ui_font=%s\n",fonts[i]);
  assert(!strcmp(config_ui_font_id(),fonts[i]) && contains(PSX3D_CONFIG,line));
  snprintf(line,sizeof(line),"ui_font=%s\n",fonts[(i+1)%(sizeof(fonts)/sizeof(fonts[0]))]);
  write_config_line(line);                                  /* the file wins on the next start */
  assert(config_load()==CONFIG_READ && !strcmp(config_ui_font_id(),fonts[(i+1)%(sizeof(fonts)/sizeof(fonts[0]))]));
 }
 for(unsigned i=0;i<sizeof(icons)/sizeof(icons[0]);i++){
  char line[96];
  config_icon_pack_set_id(icons[i]);later_run();
  snprintf(line,sizeof(line),"icon_pack=%s\n",icons[i]);
  assert(!strcmp(config_icon_pack_id(),icons[i]) && contains(PSX3D_CONFIG,line));
  snprintf(line,sizeof(line),"icon_pack=%s\n",icons[(i+1)%(sizeof(icons)/sizeof(icons[0]))]);
  write_config_line(line);
  assert(config_load()==CONFIG_READ && !strcmp(config_icon_pack_id(),icons[(i+1)%(sizeof(icons)/sizeof(icons[0]))]));
 }
 write_config_line("ui_font=0\n");assert(config_load()==CONFIG_READ && !strcmp(config_ui_font_id(),"hand"));   /* the first versions wrote numbers */
 write_config_line("ui_font=1\n");assert(config_load()==CONFIG_READ && !strcmp(config_ui_font_id(),"clean"));
 static const char *const unknown[]={"ui_font=comic\n","ui_font=2\n","ui_font=sd:\n","ui_font=sd:../x\n","ui_font=sd:a/b\n","ui_font=sd:.hid\n","ui_font=sd:123456789012345678901234567890123\n","ui_font=Hand\n","ui_font=\n"};
 for(unsigned i=0;i<sizeof(unknown)/sizeof(unknown[0]);i++){write_config_line(unknown[i]);assert(config_load()==CONFIG_READ && !config_ui_font_id()[0]);}
 write_config_line("icon_pack=classic\n");assert(config_load()==CONFIG_READ && !config_icon_pack_id()[0]);
 write_config_line("icon_pack=sd:../x\n");assert(config_load()==CONFIG_READ && !config_icon_pack_id()[0]);
 write_config_line("last_dir=sdmc:/x\n");assert(config_load()==CONFIG_READ && !config_ui_font_id()[0] && !config_icon_pack_id()[0]);
 config_ui_font_set_id("sd:../x");assert(!config_ui_font_id()[0]);                /* an unsafe id is never stored */
 config_icon_pack_set_id("sd:a/b");assert(!config_icon_pack_id()[0]);
 config_ui_font_set_id("mono");config_icon_pack_set_id("sd:Pack-1");later_run();    /* the PlayStation reset keeps both */
 config_reset_defaults();later_run();
 assert(!strcmp(config_ui_font_id(),"mono") && !strcmp(config_icon_pack_id(),"sd:Pack-1"));
 assert(contains(PSX3D_CONFIG,"ui_font=mono\n") && contains(PSX3D_CONFIG,"icon_pack=sd:Pack-1\n"));
 config_customize_defaults();later_run();                                        /* the Customize reset clears both */
 assert(!config_ui_font_id()[0] && !config_icon_pack_id()[0] && !contains(PSX3D_CONFIG,"ui_font=") && !contains(PSX3D_CONFIG,"icon_pack="));
 config_ui_font_set_id("pixel");config_icon_pack_set_id("hand");later_run();
 config_ui_font_set_id("");config_icon_pack_set_id("");later_run();               /* X on the rows */
 assert(!config_ui_font_id()[0] && !config_icon_pack_id()[0] && !contains(PSX3D_CONFIG,"ui_font=") && !contains(PSX3D_CONFIG,"icon_pack="));
 config_save();later_run();
}
int main(void)
{
 assert(!mkdir("sdmc:",0700)); assert(!mkdir("sdmc:/3ds",0700)); assert(!mkdir(PSX3D_DIR,0700));
 settings_read_failures();
 deferred_writes();
 settings_off_heap();
 update_abort_keeps_settings();
 power_cuts();
 threaded_handover();
 large_settings();
 unified_side();
 paper_style_round_trip();
 font_and_icons_round_trip();
 clear_overrides();config_set_core_override("first","old");
 for(int cut=0;cut<2;cut++){
  duplicate_fail=cut;config_set_core_override("new","value");duplicate_fail=-1;
  assert(novr==1 && !config_core_override("new") && !strcmp(config_core_override("first"),"old"));
  config_save();assert(!contains(PSX3D_CONFIG,"core.new="));
 }
 duplicate_fail=0;config_set_core_override("first","replacement");duplicate_fail=-1;
 assert(novr==1 && !strcmp(config_core_override("first"),"old"));
 config_set_core_override("first","replacement");assert(!strcmp(config_core_override("first"),"replacement"));
 clear_overrides();
 game_presets_init(PSX3D_TEST_PRESETS, PSX3D_DIR "/presets");
 clean_input(false);
 config_reset_defaults();
 const int theme0 = g_cfg.theme, skin0 = g_cfg.hand_skin, glove0 = g_cfg.hand_glove;
 const int hot0 = input_hotkey_get(0), hot1 = input_hotkey_get(1);
 const int show_fps0 = g_cfg.show_fps, smooth0 = g_cfg.smooth, stretch0 = g_cfg.stretch, controller0 = g_cfg.controller;

 /* the player changed app values, the shared hotkeys and PlayStation values */
 g_cfg.theme = other_than(theme0, theme_count());
 g_cfg.hand_skin = other_than(skin0, HAND_SKINS);
 g_cfg.hand_glove = other_than(glove0, HAND_GLOVES);
 g_cfg.sounds = !g_cfg.sounds;
 g_cfg.music = !g_cfg.music;
 input_hotkey_set(0, 5);
 input_hotkey_set(1, 7);
 assert(input_hotkey_get(0) != hot0 && input_hotkey_get(1) != hot1);
 g_cfg.show_fps = 2;
 g_cfg.smooth = !smooth0;
 g_cfg.stretch = !stretch0;
 g_cfg.controller = !controller0;
 g_cfg.touch_stick = 3;
 input_map_set(0, INPUT_TURBO_A);
 config_set_user_core_override("pcsx_rearmed_frameskip_type", "disabled");
 snprintf(g_cfg.games_dir, sizeof g_cfg.games_dir, "sdmc:/roms");
 const psx3d_config before = g_cfg;
 const int hk0 = input_hotkey_get(0), hk1 = input_hotkey_get(1);

 config_reset_defaults();

 /* app-owned values and the shared hotkeys stay */
 assert(g_cfg.theme == before.theme && g_cfg.hand_skin == before.hand_skin && g_cfg.hand_glove == before.hand_glove);
 assert(g_cfg.sounds == before.sounds && g_cfg.music == before.music);
 assert(input_hotkey_get(0) == hk0 && input_hotkey_get(1) == hk1);
 /* the library location stays */
 assert(!strcmp(g_cfg.games_dir, "sdmc:/roms"));
 /* PlayStation values are back to the factory values */
 assert(g_cfg.show_fps == show_fps0 && g_cfg.smooth == smooth0 && g_cfg.stretch == stretch0 && g_cfg.controller == controller0);
 assert(g_cfg.touch_stick == -1 && input_map_raw(0) != INPUT_TURBO_A);
 assert(!config_core_override("pcsx_rearmed_frameskip_type"));

 /* and it is what the next start reads */
 config_save();
 g_cfg.theme = theme0; g_cfg.hand_skin = skin0; g_cfg.hand_glove = glove0;
 input_hotkey_set(0, hot0); input_hotkey_set(1, hot1);
 config_load();
 assert(g_cfg.theme == before.theme && g_cfg.hand_skin == before.hand_skin && g_cfg.hand_glove == before.hand_glove);
 assert(input_hotkey_get(0) == hk0 && input_hotkey_get(1) == hk1);
 assert(g_cfg.show_fps == show_fps0 && g_cfg.smooth == smooth0);
 {   /* the saved games folder against a fallback root: a fallback is for this session only */
  static char saved_line[PATH_LEN + 16];
  config_reset_defaults();
  snprintf(g_cfg.games_dir, sizeof g_cfg.games_dir, "sdmc:/games/custom");   // a custom folder; it cannot be read right now
  bb_games_dir_found("sdmc:/roms");                                           // the start found the common root instead
  assert(!strcmp(g_cfg.games_dir, "sdmc:/roms") && bb_games_dir_session && !strcmp(bb_unreadable_dir, "sdmc:/games/custom"));
  config_save();                                                              // anything that saves the config meanwhile
  snprintf(saved_line, sizeof saved_line, "games_dir=sdmc:/games/custom\n");
  assert(contains(PSX3D_CONFIG, saved_line) && !contains(PSX3D_CONFIG, "games_dir=sdmc:/roms\n"));
  assert(!bb_games_dir_retry());                                              // still unreadable
  assert(!mkdir("sdmc:/games", 0700) && !mkdir("sdmc:/games/custom", 0700));
  assert(bb_games_dir_retry() && !strcmp(g_cfg.games_dir, "sdmc:/games/custom") && !bb_unreadable_dir[0] && !bb_games_dir_session);
  bb_games_dir_found("sdmc:/roms");                                           // a second failure, then the player picks a folder
  bb_games_dir_chosen();
  snprintf(g_cfg.games_dir, sizeof g_cfg.games_dir, "sdmc:/chosen");
  config_save();
  assert(contains(PSX3D_CONFIG, "games_dir=sdmc:/chosen\n") && !bb_unreadable_dir[0]);
  snprintf(g_cfg.games_dir, sizeof g_cfg.games_dir, "sdmc:/roms/gba");        // a system folder: its common root is the same choice, kept
  bb_games_dir_found("sdmc:/roms");
  assert(!strcmp(g_cfg.games_dir, "sdmc:/roms") && !bb_games_dir_session && contains(PSX3D_CONFIG, "games_dir=sdmc:/roms\n"));
  g_cfg.games_dir[0] = 0;                                                     // first run: the common root becomes the choice
  bb_games_dir_found("sdmc:/roms");
  assert(!strcmp(g_cfg.games_dir, "sdmc:/roms") && !bb_games_dir_session);
  snprintf(g_cfg.games_dir, sizeof g_cfg.games_dir, "sdmc:/lost");            // nothing found at all: kept, flagged, saved as is
  bb_games_dir_unreadable();
  config_save();
  assert(bb_games_dir_gone && contains(PSX3D_CONFIG, "games_dir=sdmc:/lost\n"));
  bb_games_dir_chosen();
  assert(!bb_games_dir_gone);
  folder_exists=true;
  assert(bb_games_dir_discover_start(false));
  assert(bb_games_dir_discover_poll()==BB_GAMES_DIR_CHECKING && !folder_scans);
  assert(bb_games_dir_discover_start(true));
  run_folder_job();
  assert(bb_games_dir_discover_poll()==BB_GAMES_DIR_FOUND && folder_scans==1 && folder_refresh);
  assert(bb_games_dir_session && !strcmp(bb_unreadable_dir,"sdmc:/lost"));
  assert(bb_games_dir_discover_start(false));
  bb_games_dir_chosen();
  run_folder_job();
  assert(bb_games_dir_discover_poll()==BB_GAMES_DIR_IDLE && folder_scans==1);
  snprintf(g_cfg.games_dir,sizeof(g_cfg.games_dir),"sdmc:/lost");
  assert(bb_games_dir_discover_start(false));
  folder_stopping=true;
  bb_games_dir_discover_cancel();
  run_folder_job();
  assert(bb_games_dir_discover_poll()==BB_GAMES_DIR_IDLE && folder_scans==1);
  folder_stopping=false;
  assert(bb_games_dir_discover_start(false));
  run_folder_job();
  assert(bb_games_dir_discover_poll()==BB_GAMES_DIR_FOUND && folder_scans==2 && !folder_refresh);
 }
 {   /* Auto-dim bottom: default Auto (Off on PS1, On on GBA/GB/NES), explicit On/Off round-trip, reset back to Auto */
  static const bb_system_t ps1 = { .id = "ps1", .auto_dim_off = true };
  static const bb_system_t gba = { .id = "gba", .auto_dim_off = false };
  static const bb_system_t gb  = { .id = "gb",  .auto_dim_off = false };
  static const bb_system_t nes = { .id = "nes", .auto_dim_off = false };
  static const bb_system_t snes = { .id = "snes" },nds = { .id = "nds" };
  config_customize_defaults();
  assert(config_auto_dim() == -1);
  assert(!config_auto_dim_for(&ps1));
  assert(config_auto_dim_for(&gba) && config_auto_dim_for(&gb) && config_auto_dim_for(&nes));
  assert(config_auto_dim_for(&snes) && config_auto_dim_for(&nds));
  assert(config_auto_dim_for(NULL));
  assert(!contains(PSX3D_CONFIG, "auto_dim_bottom="));

  /* Explicit Off (0) saves, survives PlayStation reset and reload, disables everywhere. */
  config_auto_dim_set(0);
  assert(config_auto_dim() == 0);
  assert(!config_auto_dim_for(&ps1) && !config_auto_dim_for(&gba));
  assert(contains(PSX3D_CONFIG, "auto_dim_bottom=0\n"));
  config_reset_defaults();
  assert(config_auto_dim() == 0);
  config_load();
  assert(config_auto_dim() == 0 && !config_auto_dim_for(&gba));

  /* Explicit On (1) saves, reloads, enables everywhere including PS1. */
  config_auto_dim_set(1);
  assert(config_auto_dim() == 1);
  assert(config_auto_dim_for(&ps1) && config_auto_dim_for(&gba));
  assert(contains(PSX3D_CONFIG, "auto_dim_bottom=1\n"));
  config_load();
  assert(config_auto_dim() == 1 && config_auto_dim_for(&ps1));

  /* Reset Customize restores Auto (-1) and removes the key from config.ini. */
  config_customize_defaults();
  assert(config_auto_dim() == -1 && !config_auto_dim_for(&ps1) && config_auto_dim_for(&gba));
  assert(!contains(PSX3D_CONFIG, "auto_dim_bottom="));
  config_load();
  assert(config_auto_dim() == -1 && !config_auto_dim_for(&ps1) && config_auto_dim_for(&gba));
 }
 puts("PASS: PlayStation reset keeps theme, hands, sound and shared hotkeys; resets PlayStation values; saved games folder survives a fallback root");
 return 0;
}
