/* GPL-2.0-or-later. The first session keeps the notebook open while the
 * index worker plans and verifies the migration. The mover owns every
 * on-card decision and receipt. */
#include "bb_setup.h"
#include "bb_progress_owner.h"
#ifndef BB_RESIDENT_MODULE_BUILD   /* bb_setup.c's; host suites without Setup's screen have no menu to wait for */
void bb_menu_saves_wait(bool backoff) __attribute__((weak));
unsigned bb_menu_saves_generation(void) __attribute__((weak));
#define MENU_WAIT(backoff) do { if (bb_menu_saves_wait) bb_menu_saves_wait(backoff); } while (0)
#define MENU_GENERATION() (bb_menu_saves_generation ? bb_menu_saves_generation() : 0u)
#else
#define MENU_WAIT(backoff) bb_menu_saves_wait(backoff)
#define MENU_GENERATION() bb_menu_saves_generation()
#endif
/* In the 3DS app this job lives in the resident module's folder part; the app's copy compiles out
 * (BB_USE_FOLDERS_MODULE) and its three entry points are the bridge's trampolines. */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS && !defined(BB_USE_FOLDERS_MODULE)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "app_log.h"
#include "bb_timing.h"
#include "bb_index.h"
#include "bb_move.h"
#include "bb_paths.h"
#include "bb_save.h"
#include "bb_registry.h"
#include "bb_writers.h"
#include "cold_code.h"
#include "safefile.h"
#include "ui_fit.h"
#ifdef BB_RESIDENT_MODULE_BUILD
#pragma GCC optimize("Oz")
#include "bb_folders_shim.h"   /* the game index, writer admission, log and receipt calls: its imports */
#endif


typedef struct {
 bbm_progress_store worker;
 bbm_progress shown;
 bool done,receipt_reused,receipt_failed,scan_pending,published_catalog;
 bool interrupted;   /* stopped for a launch (the index was stopped): admitted again when the menu is back */
 unsigned menu_generation;   /* bb_menu_saves_generation when the plan was made (or last read again) */
 bool later[BB_MAX_SYSTEMS];   /* a system whose library rows are not final yet: planned by a later job */
 bool library_wait;            /* this job left such a system for later: no receipt yet */
 bool owed;                    /* a list never became final: this job ends, the next app start plans that system */
 char **rows[BB_MAX_SYSTEMS];  /* a grouped system's rows ("path\0title"), copied once on the UI thread at the start */
 unsigned nrows[BB_MAX_SYSTEMS];
 bool unsettled;               /* such a list stopped being final while this job ran (UI thread sets it): plan again */
 unsigned plan_failures, retained;
 const bb_shell_ops *plan_scope;
 unsigned family_total,family_receipted;
 bool family_ok;
 struct {
  const bb_system_t *system;
  unsigned count,sys;
 } sources[BB_MAX_SYSTEMS];
 unsigned source_count;
} setup_save_job;

static _Atomic(setup_save_job *) job BB_LATE_BSS;
static bb_work_state admission BB_LATE_BSS;
static bool settled BB_LATE_BSS;
static bool wait_for_scan BB_LATE_BSS;
static unsigned final_retained BB_LATE_BSS;
static unsigned final_done BB_LATE_BSS,final_total BB_LATE_BSS,final_failed BB_LATE_BSS,final_unchecked BB_LATE_BSS;
static bool final_total_known BB_LATE_BSS,final_receipt_failed BB_LATE_BSS;
static time_t library_wait_since BB_LATE_BSS;   /* a job left a system for its library: when the first one ended */
/* A library that is still not final this long after the other systems moved never will be this session (it failed):
 * that system is done with nothing moved this session; its games play their released files until the next start's
 * Setup moves them (a launch never moves a game). */
enum { LIBRARY_WAIT_LIMIT_S = 180 };

/* PlayStation's spine_art (with its library_rows) exists only in spine-logo builds: Setup asks the shell itself
 * (2026-12-10: without it Setup planned single disc files from the raw index). */
static bool uses_grouped_rows(const bb_system_t *system)
{
 return (system->shell && system->shell->setup_library_rows) || (system->spine_art && system->spine_art->library_rows);
}

static const bb_system_t *item_path(const setup_save_job *work,unsigned index,bb_catalog_item *item)
{
 for(unsigned i=0;i<work->source_count;i++){
  if(index>=work->sources[i].count){index-=work->sources[i].count;continue;}
  const bb_system_t *system=work->sources[i].system;
  if(uses_grouped_rows(system)){   /* the copy taken at the start: plan and copy see the same rows */
   const char *row=index<work->nrows[work->sources[i].sys]?work->rows[work->sources[i].sys][index]:NULL;
   if(!row || !*row)return NULL;
   ui_fit_copy(item->path,sizeof(item->path),row,sizeof(item->path)-1);
   ui_fit_copy(item->title,sizeof(item->title),row+strlen(row)+1,sizeof(item->title)-1);
   return system;
  }
  bb_entry entry;
  if(!bb_index_get(system,(int)index,item->path,sizeof(item->path),&entry) || !item->path[0])return NULL;
  ui_fit_copy(item->title,sizeof(item->title),entry.title,sizeof(item->title)-1);
  return system;
 }
 return NULL;
}

static void set_plan_scope(setup_save_job *work,const bb_shell_ops *scope)
{
 if(scope==work->plan_scope)return;
 if(work->plan_scope)work->plan_scope->plan_scope(false);
 work->plan_scope=scope;
 if(scope)scope->plan_scope(true);
}

static bool plan_item(unsigned index,char *title,size_t capacity,unsigned *files,unsigned *receipted,void *context)
{
 setup_save_job *work=context;
 BB_TIMING("setup plan item %u\n",index);
 while(bb_index_move_checkpoint() && !bb_index_cancelled()){}   /* planning a big library is long too: queued jobs first */
 if(!index){
  if(!work->family_ok){
   log_printf("setup: could not check the old Settings and Drawings folders\n");
   return false;
  }
  ui_fit_copy(title,capacity,"Settings and drawings",capacity-1);
  *files=work->family_total;*receipted=work->family_receipted;
  return true;
 }
 bb_catalog_item item={0};
 const bb_system_t *system=item_path(work,index-1,&item);
 bb_move_plan plan={0};
 if(!system){
  log_printf("setup: could not read the catalog item %u during save planning\n",index-1);
  return false;
 }
 const bb_shell_ops *shell=system->shell;
 set_plan_scope(work,item.path[0] && shell->plan_scope?shell:NULL);
 bool ok=shell->plan_path(item.path,&plan);
 if(!ok){
  log_printf("setup: could not plan save files for %s (%s)\n",item.title,item.path);
  return false;
 }
 const char *base=strrchr(item.path,'/');
 ui_fit_copy(title,capacity,item.title[0]?item.title:base?base+1:item.path,capacity-1);
 if(plan.retained)work->retained++;
 *files=plan.files;
 *receipted=plan.receipted>plan.pending?plan.receipted-plan.pending:0;
 if(plan.pending && *files<=*receipted)*files=*receipted+1;
 return true;
}

static bbm_one move_one(unsigned index,void *context)
{
 BB_TIMING("setup move item %u\n",index);
 set_plan_scope(context,NULL);
 while(bb_index_move_checkpoint() && !bb_index_cancelled()){}   /* queued jobs (screen reads, the importer) go first */
 if(!index)return bbp_families_move(NULL,NULL)?BBM_ONE_DEFERRED:BBM_ONE_MOVED;
 bb_catalog_item item={0};
 const bb_system_t *system=item_path(context,index-1,&item);
 if(!system)return BBM_ONE_FAILED;
 return (bbm_one)system->shell->move_path(item.path);
}

/* An item waits while a menu holds saves or a settings write is pending, and stands back again if a menu took the
 * hold between that wait and the game's lease (the route checks under it); what a menu may have changed since the
 * plan is read again. Cancel (a launch, close, shutdown) ends it without starting the item. */
static bbm_one move_item(unsigned index,void *context)
{
 setup_save_job *work=context;
 enum { STAND_BACKS=250 };   /* lease contention that does not clear (~5 s): the item waits for the next admission */
 for(unsigned stood=0;;stood++){
  MENU_WAIT(stood>0);
  if(bb_index_cancelled())return BBM_ONE_FAILED;
  unsigned generation=MENU_GENERATION();
  if(generation!=work->menu_generation){bbm_batch_cache_forget();work->menu_generation=generation;}
  bbp_route_batch_generation(generation);   /* checked again under the game's lease */
  (void)bbp_route_menu_held(true);
  bbm_one r=move_one(index,context);
  if(!bbp_route_menu_held(true))return r;
  if(stood>=STAND_BACKS)return BBM_ONE_DEFERRED;
 }
}

static bool move_cancelled(void *unused)
{
 (void)unused;
 return bb_index_cancelled();
}

#if BB_PS1_FOLDERS
#define SETUP_RECEIPT_VERSION '3'
#else
#define SETUP_RECEIPT_VERSION '2'
#endif

static bool receipt_exists(void)
{
 FILE *f=fopen(BBP_SETUP_MOVE_RECEIPT,"rb");
 if(!f)return false;
 bool ok=fgetc(f)==SETUP_RECEIPT_VERSION && fgetc(f)==EOF && !ferror(f);
 return fclose(f)==0 && ok;
}

bool bb_setup_needs_save_move(void)
{
 return !receipt_exists();
}

static bool write_receipt(void)
{
 FILE *f=safe_begin(BBP_SETUP_MOVE_RECEIPT);
 return f && safe_finish(f,BBP_SETUP_MOVE_RECEIPT,fputc(SETUP_RECEIPT_VERSION,f)!=EOF);
}

/* Wait for the shelf's grouped PlayStation rows. The raw index also contains
 * tracks and later discs, which would overcount the same save on resume. */
static bool catalog_ready(void)
{
 return bb_index_status()!=BB_INDEX_SCANNING;
}

/* A system whose games are its library's own rows (PlayStation: a game's discs, wherever they are) before that list is
 * final: its rows may still be single disc files, so its disc groups are unknown (2026-12-10: Setup planned at 17.9 s,
 * the library was final at 52.4 s, and every multi-disc game waited for its launch). Its games are planned by a later
 * job once the list is final; the other systems do not wait. UI thread (library_final). */
static bool rows_later(const bb_system_t *system)
{
 const bb_shell_ops *shell=system->shell;
 return shell && uses_grouped_rows(system) && shell->library_final && bb_index_count(system) && !shell->library_final();
}

static unsigned collect_sources(setup_save_job *work)
{
 unsigned count=1; /* Settings and drawings share the global-family adapter. */
 for(unsigned i=0;i<bb_system_count && !bb_index_cancelled();i++){
  const bb_system_t *system=bb_systems[i];
  const bb_shell_ops *shell=system->shell;
  if(!shell)continue;
  if(!shell->plan_path || !shell->move_path || work->later[i])continue;
  const bool grouped=uses_grouped_rows(system);
  unsigned games=0;
  if(grouped && !work->published_catalog){
   if(bb_index_count(system)){
    log_printf("setup: could not check old saves for %s without a settled game list\n",system->name);
    work->plan_failures++;
   }
  }else{
   games=grouped?work->nrows[i]:(unsigned)bb_index_count(system);
   if(games && shell->has_legacy && !shell->has_legacy())games=0;
  }
  if(!games)continue;
  unsigned source=work->source_count++;
  work->sources[source].system=system;
  work->sources[source].count=games;
  work->sources[source].sys=i;
  count+=games;
 }
 return count;
}

static void run_move(void *context)
{
 setup_save_job *work=context;
 if(bb_index_cancelled()){work->interrupted=true;goto finish;}
 if(receipt_exists()){work->receipt_reused=true;goto finish;}
 /* A cache can make a warm collection usable before validation replaces
  * it. Plan the move against the final inventory, never the cached subset. */
 bb_index_status_t scan=bb_index_status();
 if(!work->published_catalog && (scan==BB_INDEX_SCANNING || scan==BB_INDEX_COMPLETE)){
  work->scan_pending=true;goto finish;
 }

 unsigned drawings=0,settings=0,drawings_done=0,settings_done=0;
 log_printf("setup: save move planning\n");
 work->menu_generation=MENU_GENERATION();
 work->family_ok=bbp_families_plan(&drawings,&drawings_done,&settings,&settings_done);
 work->family_total=drawings+settings;
 work->family_receipted=drawings_done+settings_done;
 BB_TIMING("setup families planned\n");
 while(bb_index_move_checkpoint() && !bb_index_cancelled()){}   /* a launch's or a screen's queued jobs go first */
 if(bb_index_cancelled()){work->interrupted=true;goto finish;}
 unsigned count=collect_sources(work);
 BB_TIMING("setup sources collected (%u)\n",count);
 bbm_plan_batch batch={.count=count,.plan=plan_item,.move=move_item,.cancel=move_cancelled,.context=work};
 bbm_totals totals=bbm_move_all_planned(&work->worker,&batch);
 set_plan_scope(work,NULL);
 if(bb_index_cancelled()){work->interrupted=true;goto finish;}
 work->plan_failures+=totals.plan_failed;
 bbm_progress result={0};
 if(!bbm_progress_read(&work->worker,&result))goto finish;
 if(result.phase==BBM_PHASE_DONE && !work->plan_failures && !work->library_wait && !work->owed &&
    !__atomic_load_n(&work->unsettled,__ATOMIC_ACQUIRE) &&
    !bb_index_cancelled() && bb_index_status()==BB_INDEX_COMPLETE)
  work->receipt_failed=!write_receipt();
 log_printf("setup: save move %u/%u files, %u failed, %u could not be planned\n",
            result.files_done,result.files_total,result.failed_files,work->plan_failures);

finish:
 bb_writer_end();
 __atomic_store_n(&work->done,true,__ATOMIC_RELEASE);
}

/* UI thread: a grouped system's rows, copied once while the list is final; the job plans and copies only from those rows.
 * The membership resolver identifies the discs in each game. */
static void copy_rows(setup_save_job *work,unsigned i)
{
 const bb_shell_ops *shell=bb_systems[i]->shell;
 unsigned n=(unsigned)shell->count();
 if(!n)return;
 if(!(work->rows[i]=calloc(n,sizeof(char *)))){work->plan_failures++;return;}
 for(unsigned r=0;r<n;r++){
  bb_catalog_item item={0};
  if(!shell->catalog((int)r,&item))continue;
  size_t lp=strlen(item.path),lt=strlen(item.title);
  if((work->rows[i][r]=malloc(lp+lt+2))){memcpy(work->rows[i][r],item.path,lp+1);memcpy(work->rows[i][r]+lp+1,item.title,lt+1);}
 }
 work->nrows[i]=n;
}

static void job_free(setup_save_job *work)
{
 for(unsigned i=0;i<bb_system_count && i<BB_MAX_SYSTEMS;i++){
  if(!work->rows[i])continue;
  for(unsigned r=0;r<work->nrows[i];r++)free(work->rows[i][r]);
  free(work->rows[i]);
 }
 free(work);
}

/* The batch is in flight (a game's move after its session waits for it). */
bool bb_setup_saves_busy(void){return job!=NULL;}

void bb_setup_saves_start(void)
{
 if(job || settled || (admission==BB_WORK_FAILED && !final_receipt_failed))return;
 final_receipt_failed=false;
 admission=BB_WORK_WAITING;
 if(library_wait_since && time(NULL)-library_wait_since<LIBRARY_WAIT_LIMIT_S){
  bool later=false;
  for(unsigned i=0;i<bb_system_count;i++)later|=rows_later(bb_systems[i]);
  if(later)return;   /* the other systems moved; the save row reads "Looking for older saves" until the list is final */
 }
 bool ready=catalog_ready();
 if((wait_for_scan && !ready) || !bb_later_idle() || bb_save_final_failed())return;   /* a failed final write waits for its retry first: the batch never publishes behind it */
 setup_save_job *work=calloc(1,sizeof(*work));
 if(!work){admission=BB_WORK_FAILED;return;}
 bbm_progress_init(&work->worker);
 work->published_catalog=ready && bb_index_status()==BB_INDEX_COMPLETE;
 bool given_up=library_wait_since && time(NULL)-library_wait_since>=LIBRARY_WAIT_LIMIT_S;
 for(unsigned i=0;i<bb_system_count && i<BB_MAX_SYSTEMS;i++){
  work->later[i]=rows_later(bb_systems[i]);
  if(uses_grouped_rows(bb_systems[i]))
   log_printf("setup: %s's game list: %s, %d in the index\n",bb_systems[i]->name,work->later[i]?"not final yet":"final",
              bb_index_count(bb_systems[i]));
  if(work->later[i] && given_up){
   log_printf("setup: %s's game list is not ready: its games play their released files; Setup plans them at the next start\n",
              bb_systems[i]->name);
   work->owed=true;   /* no Setup receipt */
  }else work->library_wait|=work->later[i];
  if(!work->later[i] && uses_grouped_rows(bb_systems[i]) && work->published_catalog)copy_rows(work,i);
 }
 if(!bb_writer_begin()){job_free(work);return;}
 if(!bb_index_background_start() || !bb_index_defer_visible(run_move,work)){
  bb_writer_end();job_free(work);admission=BB_WORK_FAILED;return;
 }
 job=work;
}

void bb_setup_read_saves(bb_setup_save_progress *out)
{
 if(!job){*out=(bb_setup_save_progress){.state=admission,.total_known=final_total_known,.receipt_failed=final_receipt_failed,
                                       .done=final_done,.total=final_total,.failed=final_failed,.unchecked=final_unchecked,.retained=final_retained};return;}
 bool done=__atomic_load_n(&job->done,__ATOMIC_ACQUIRE);
 /* A list final when the job started can start over (a fresh import after a cached one, 2026-12-10 emulator: 0 games
  * mid-job): its rows were planned stale, so it is planned again once final (no receipt was written). */
 for(unsigned i=0;!done && i<bb_system_count && i<BB_MAX_SYSTEMS;i++)
  if(!job->later[i] && !job->unsettled && rows_later(bb_systems[i])){
   log_printf("setup: %s's game list started over: planned again once it is final\n",bb_systems[i]->name);
   __atomic_store_n(&job->unsettled,true,__ATOMIC_RELEASE);
  }
 if(done && !job->interrupted && (job->library_wait || __atomic_load_n(&job->unsettled,__ATOMIC_ACQUIRE)) &&
    !job->receipt_reused){
  /* the other systems are done; a later job plans the system whose list was not final (bb_setup_saves_start) */
  if(!library_wait_since)library_wait_since=time(NULL);
  job_free(job);job=NULL;
  *out=(bb_setup_save_progress){.state=BB_WORK_WAITING};
  return;
 }
 if(done && (job->scan_pending || job->interrupted)){
  wait_for_scan=true;
  job_free(job);job=NULL;
  *out=(bb_setup_save_progress){.state=BB_WORK_WAITING};
  return;
 }
 bbm_progress_read(&job->worker,&job->shown);
 const bbm_progress snap=job->shown;
 bb_setup_save_progress progress={
  .state=done?(job->receipt_reused?BB_WORK_IDLE:
          snap.phase!=BBM_PHASE_DONE || job->plan_failures || job->receipt_failed?BB_WORK_FAILED:BB_WORK_DONE):
         snap.phase==BBM_PHASE_PLANNING?BB_WORK_WAITING:BB_WORK_ACTIVE,
  .total_known=(!done || !job->receipt_reused) && snap.phase!=BBM_PHASE_PLANNING,
  .done=snap.files_done,.total=snap.files_total,.failed=snap.failed_files,
  .receipt_failed=done && job->receipt_failed,.unchecked=done?job->plan_failures:0,.retained=done?job->retained:0
 };
 ui_fit_copy(progress.title,sizeof(progress.title),snap.title,sizeof(progress.title)-1);
 ui_fit_copy(progress.file,sizeof(progress.file),snap.kind,sizeof(progress.file)-1);
 *out=progress;
 if(done){
  settled=!progress.receipt_failed;admission=progress.state;
  final_retained=progress.retained;
  final_receipt_failed=progress.receipt_failed;
  final_total_known=progress.total_known;
  final_done=progress.done;final_total=progress.total;final_failed=progress.failed;final_unchecked=progress.unchecked;
  job_free(job);job=NULL;
 }
}
#endif
