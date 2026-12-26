#include "bb_text.h"
#include "page_turn.h"
#include "look_theme.h"
/* Player updater. Main owns policy/presentation; low lane owns network/staging.
 * A dedicated worker owns verification/AM, with a between-frame commit barrier.
 * A handoff flag publishes the worker's complete result with release/acquire. */
#include <string.h>
#include "app_policy.h"
#include "cold_code.h"
#include "safefile.h"
#include "app_log.h"
#include "app_config.h"
#include "platform_video.h"
#include "dev_switches.h"
#include "app_input.h"
#include "ui_list.h"
#include "ui_card_scroll.h"
#include "ui_pause.h"
#include "ui.h"
#ifdef __3DS__
#include "bottom_dim.h"
#include "r15_screens.h"
#endif
#include "ui_fixture.h"
#include "whatsnew.h"
#include "app_version.h"
#include "covers.h"
#include "uisound.h"
#include "playlog.h"
#include "app_main.h"
#include "bb_update.h"
#include "bb_update_phase.h"
#include "bb_index.h"
#include "bb_save.h"
#include "bb_writers.h"
#include "bb_registry.h"
#include "safefile.h"
#include "devtools.h"
#include <curl/curl.h>
#include "bb_dns.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "bb_paths.h"
#define UPDATE_ROOT BBP_UPDATES_DIR
#define STAGE BBP_UPDATE_STAGE_FILE
#define PREF BBP_UPDATES_PREF_FILE
#define RECEIPT BBP_UPDATE_RECEIPT_FILE
#define STATUS BBP_UPDATE_STATUS_FILE
#define ACCEPTED BBP_UPDATE_ACCEPTED_FILE
#if (defined(BB_UPDATE_TEST_REMOTE) || defined(BB_UPDATE_TEST_FREE_BYTES)) && !defined(BB_UPDATE_DEV_URL)
#error Update fixtures require a development URL
#endif
#ifdef BB_UPDATE_DEV_URL
static const char update_dev_url_marker[]="BB_UPDATE_DEV_URL=" BB_UPDATE_DEV_URL;
#endif
#ifndef BB_UPDATE_DEV_URL
#define RELEASE_API "https://github.com/BreadChaser/BreadBox/releases/latest/download/update.json"
#endif
/* Bounds for waits on the install path. None of them kills a thread. Before the
 * commit no handle is abandoned: a timeout before AM_StartCiaInstall abandons the
 * install and one before AM_FinishCiaInstall cancels the AM import. After the commit
 * AM is done, but a timeout there selects the HOME return and lets the process exit
 * with the installer's FS/AM tail still in flight (installer join) or a live SOC
 * session (developer network join, the covers.c pm-crash precedent; developer builds
 * only). AM_FinishCiaInstall itself cannot be bounded or cancelled. */
#define UPDATE_NS(ms) ((u64)(ms)*1000000ULL)
#define UPDATE_PREP_MS 5000    /* cancellable consumer quiescence */
#define UPDATE_CANCEL_MS 30000 /* terminal process exit if an SDK call never returns */
#define UPDATE_SAVE_MS 15000   /* background save/history writer */
#define UPDATE_LOG_MS 5000     /* log writer */
#define UPDATE_ACK_MAIN_MS 4000 /* main: GPU drained since the last progress frame */
#define UPDATE_ACK_WORKER_MS 10000 /* worker: waits for main's acknowledgment */
#define UPDATE_SETTLE_MS 2000  /* after AM commit, before asking APT to relaunch */
/* How a committed install ends: 0 HOME, 1 relaunch self (soft reset), 2 launch the
 * installed title by ID. Hardware-selectable at build time; see docs/auto-update.md. */
#ifndef BB_UPDATE_HANDOFF
#define BB_UPDATE_HANDOFF 1
#endif
static bb_update_machine update_machine;
static Thread update_thread;
static u64 update_commit_time,update_ack_since;
static unsigned update_phase_seen;
static u64 update_now(void);
/* Journal write (updates/phase.txt). On the normal path the install steps hand over
 * to each other through acquire/release flags, but a timeout lets two writers meet
 * (the worker's own ack timeout against main's ack, or main's installer-join record
 * against the installer's handles-closed record). The journal's sequence and
 * seek-plus-write are not synchronized, so appends take a try-lock: a writer that
 * finds it busy drops its record and never waits. A flag, not a LightLock: a zeroed
 * LightLock is not unlocked, and no single-threaded point precedes the first record. */
static unsigned update_journal_busy,update_journal_skipped;
void bb_update_record(unsigned phase,uint32_t result)
{
 if(__atomic_exchange_n(&update_journal_busy,1,__ATOMIC_ACQUIRE)){__atomic_fetch_add(&update_journal_skipped,1,__ATOMIC_RELAXED);return;}
 (void)bb_update_phase_write(BB_UPDATE_PHASE_PATH,phase,result,(uint32_t)update_now(),phase==BB_UP_FLUSH);
 __atomic_store_n(&update_phase_seen,phase,__ATOMIC_RELEASE);
 __atomic_store_n(&update_journal_busy,0,__ATOMIC_RELEASE);
}
unsigned bb_update_phase_last(void){return __atomic_load_n(&update_phase_seen,__ATOMIC_ACQUIRE);}
static unsigned update_install_busy,update_commit,update_progress,update_wake,update_finish_ready,update_finish_allowed,update_install_abort;
static u64 update_last_check,update_idle_since,update_countdown_since,update_retry_after;
static unsigned update_transport_deferred;
static bool update_postponed,update_crypto_disabled;
static char update_failure_reason[96],update_restart_root[1024];
static u64 update_power_checked;static bool update_power_cached,update_space_cached;
static unsigned update_check_failures,update_space_status;
static _Atomic bool update_identity_unavailable;
static bool update_pending_saved;
static _Atomic unsigned update_space_mb;
static bool update_pending_store(void);
static void update_pending_resume(void);
static aptHookCookie update_apt_cookie;
static CURLM *update_multi;
static char update_asset_url[2048],update_asset_source[512];
static _Atomic unsigned update_status;
/* What the Updates card says: plain words that fit its one foot line, no codes. The technical
 * reason of a failed install stays in status.txt and the log. */
static const char *const update_status_text[]={"Not checked yet","Checking for updates...","Update found","No connection. Check Wi-Fi",
 "Bad update info. Try later","Bad download. Will retry","Install failed. Reopen app","BreadBox is up to date",
 "Try the update tomorrow","Check the SD card. Retry","Plug in","Restart or install by hand",
 "Unfinished update removed","Restart or install by hand","Check the date and time","Reopen to retry update",
 "Try again later","Free %u MB on SD card","Needs the installed app"};   /* 16: the server answered, without the update file (404, 503 ...): not Wi-Fi */
/* Results that are good news are written in ink, not red. */
static bool update_status_good(unsigned status){return status==0 || status==1 || status==2 || status==7 || status==12;}
#define BACKOFF BBP_UPDATE_BACKOFF_FILE
static char update_failed_sha[65];
static unsigned update_failed_count;
static u64 update_failed_time;
static void update_network_close(void)
{if(update_multi){curl_multi_cleanup(update_multi);update_multi=NULL;}update_asset_url[0]=0;}
static bb_update_manifest update_manifest;
static int update_preference=1; /* 0 Automatic, 1 Ask first (the default), 2 Off */
static bool update_initialized,update_checked,update_install_attempted;
static bool update_settings_asked;   /* this attempt asked for the settings write (menu thread, bb_update_tick) */
static _Atomic bool update_check_now,update_explicit_check,update_approved;
static unsigned update_job_busy,update_net_busy,update_net_abort,update_prefs_loaded;
bool bb_update_net_busy(void){return (__atomic_load_n(&update_net_busy,__ATOMIC_ACQUIRE)&1)!=0;}
bool bb_update_net_stop(void){unsigned old=__atomic_fetch_or(&update_net_busy,2,__ATOMIC_ACQ_REL);__atomic_store_n(&update_net_abort,1,__ATOMIC_RELEASE);if(!(old&1))update_network_close();return !(old&1);}
static unsigned update_installed_version;
static char update_notice[64];
static u64 update_notice_until;
BB_COLD_SIZE static bool PSX3D_COLD update_require_space(uint64_t bytes)
{
 FS_ArchiveResource r;
 if(R_FAILED(FSUSER_GetSdmcArchiveResource(&r))){update_status=9;return false;}
 uint64_t free=(uint64_t)r.clusterSize*r.freeClusters;
#ifdef BB_UPDATE_TEST_FREE_BYTES
 if(free>BB_UPDATE_TEST_FREE_BYTES)free=BB_UPDATE_TEST_FREE_BYTES;
#endif
 if(free>bytes)return true;
 update_space_mb=(unsigned)(bytes/1000000)+1;update_status=17;
 log_printf("update: need %u MB free on SD\n",(unsigned)update_space_mb);return false;
}
static bool update_cancelled(void)
{return (__atomic_load_n(&update_net_busy,__ATOMIC_ACQUIRE)&2) || __atomic_load_n(&update_net_abort,__ATOMIC_ACQUIRE) || bb_index_cancelled() || aptShouldClose() || !gspHasGpuRight();}
typedef struct {char *data;FILE *file;size_t used,limit,space_checked,base;long response,connect_s,timeout_s;bool ranged;} sink;
static size_t update_dl_bytes; /* the staged file's bytes so far: "Downloading update NN%" */
BB_COLD_SIZE static size_t update_header(char *p,size_t a,size_t b,void *ud)
{
 if(a && b>SIZE_MAX/a)return 0;size_t n=a*b;sink *s=ud;
 if(n>=12 && !memcmp(p,"HTTP/",5)){
  char *at=memchr(p,' ',n);
  if(at && p+n-at>=4 && at[1]>='0' && at[1]<='9' && at[2]>='0' && at[2]<='9' && at[3]>='0' && at[3]<='9')
   s->response=(at[1]-'0')*100+(at[2]-'0')*10+at[3]-'0';
 }
 return n;
}
BB_COLD_SIZE static size_t update_receive(char *p,size_t a,size_t b,void *ud)
{
 sink *s=ud;if(a && b>SIZE_MAX/a)return 0;size_t n=a*b;
 if(update_cancelled())return 0;
 /* Ignore redirect/error bodies, and a full response to a resumed Range. */
 if(s->file && s->ranged && s->response==200)return 0; /* stop ignored Range immediately */
 if(s->response>=300)return n;
 if(n>s->limit-s->used)return 0;
 if(s->file && (!s->space_checked || s->used+1-s->space_checked>=1048576)){if(!update_require_space(2097152))return 0;s->space_checked=s->used+1;}
 if(s->file){if(fwrite(p,1,n,s->file)!=n){update_status=9;return 0;}}else memcpy(s->data+s->used,p,n);
 s->used+=n;if(s->file)__atomic_store_n(&update_dl_bytes,s->base+s->used,__ATOMIC_RELAXED);return n;
}
/* Inspect the literal authority, without accepting userinfo, ports, suffixes or
 * subdomains. CDN query strings are opaque signed GitHub release links. */
BB_COLD_SIZE static bool update_transport_url(const char *url)
{
#ifdef BB_UPDATE_DEV_URL
 (void)url;return true; /* Explicit private fixtures retain local HTTP transport. */
#else
 static const char *const origins[]={"https://github.com/","https://objects.githubusercontent.com/","https://release-assets.githubusercontent.com/"};
 if(!url)return false;
 for(unsigned i=0;i<sizeof(origins)/sizeof(*origins);i++)if(!strncmp(url,origins[i],strlen(origins[i])))return true;
 return false;
#endif
}
/* Name lookups never run inside curl or through the system's resolver (bb_dns.h): on a dead or captive network a
 * lookup held the worker, and a launch, HOME, sleep or exit waited for it (up to the 65 s stop deadline). */
static BB_MENU_CODE int update_progress_stop(void *unused,curl_off_t a,curl_off_t b,curl_off_t c,curl_off_t d)
{(void)unused;(void)a;(void)b;(void)c;(void)d;return update_cancelled();}
static BB_MENU_CODE bool update_fetch_stop(void *unused){(void)unused;return update_cancelled();}
static BB_MENU_CODE void update_fetch_checkpoint(void){bb_index_visible_checkpoint();}
#ifndef BB_UPDATE_DEV_URL
/* Hosts a release redirect may lead to (looked up with the request's own; private fixtures redirect nowhere else). */
BB_MENU_CONST static const char *const update_redirect_hosts[]={"release-assets.githubusercontent.com","github.com","objects.githubusercontent.com"};
#define UPDATE_REDIRECTS update_redirect_hosts,sizeof(update_redirect_hosts)/sizeof(*update_redirect_hosts)
#else
#define UPDATE_REDIRECTS NULL,0
#endif
BB_COLD_SIZE static BB_MENU_CODE bool update_fetch(const char *url,sink *s,const char *range,long *status)
{
 if(update_cancelled() || sw_nonet || sw_nocovers)return false;
 unsigned expected=0;
 if(!__atomic_compare_exchange_n(&update_net_busy,&expected,1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return false;
 bool resolved=s->file && update_asset_url[0] && !strcmp(url,update_asset_source);
 const char *request=resolved?update_asset_url:url;
 if(!update_transport_url(request)){update_asset_url[0]=0;__atomic_fetch_and(&update_net_busy,~1u,__ATOMIC_RELEASE);return false;}
 CURL *c=curl_easy_init();if(!update_multi)update_multi=curl_multi_init();CURLM *multi=update_multi;
 if(!c || !multi){if(c)curl_easy_cleanup(c);__atomic_fetch_and(&update_net_busy,~1u,__ATOMIC_RELEASE);return false;}
 /* Fail closed: without an address for every name the transfer may meet, it is not performed (tried again later). */
 struct curl_slist *addresses=NULL;bb_dns_result found;
 if(!bb_dns_curl(c,request,UPDATE_REDIRECTS,update_fetch_stop,NULL,&addresses,&found)){
  log_printf("update: no address for %s (%d)\n",request,(int)found);
  curl_easy_cleanup(c);__atomic_fetch_and(&update_net_busy,~1u,__ATOMIC_RELEASE);return false;}
 curl_easy_setopt(c,CURLOPT_URL,request);
 curl_easy_setopt(c,CURLOPT_XFERINFOFUNCTION,update_progress_stop);   /* a stop is seen inside long transfers too */
 curl_easy_setopt(c,CURLOPT_NOPROGRESS,0L);
 s->ranged=range!=NULL;
 curl_easy_setopt(c,CURLOPT_HEADERFUNCTION,update_header);
 curl_easy_setopt(c,CURLOPT_HEADERDATA,s);
 curl_easy_setopt(c,CURLOPT_SSL_VERIFYPEER,1L);
 curl_easy_setopt(c,CURLOPT_SSL_VERIFYHOST,2L);
 curl_easy_setopt(c,CURLOPT_CAINFO,"romfs:/certs.pem");
 curl_easy_setopt(c,CURLOPT_USERAGENT,"BreadBox updater/1 BreadBox/" BB_VERSION);
 curl_easy_setopt(c,CURLOPT_FOLLOWLOCATION,1L);
 curl_easy_setopt(c,CURLOPT_MAXREDIRS,5L);
#ifndef BB_UPDATE_DEV_URL
 curl_easy_setopt(c,CURLOPT_PROTOCOLS_STR,"https");
 curl_easy_setopt(c,CURLOPT_REDIR_PROTOCOLS_STR,"https");
#endif
 curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT,s->connect_s?s->connect_s:10L);
 curl_easy_setopt(c,CURLOPT_TIMEOUT,s->timeout_s?s->timeout_s:(s->file && !range ? 600L : 45L));
 curl_easy_setopt(c,CURLOPT_NOSIGNAL,1L);
 curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,update_receive);
 curl_easy_setopt(c,CURLOPT_WRITEDATA,s);
 if(range)curl_easy_setopt(c,CURLOPT_RANGE,range);
 else if(s->file){curl_easy_setopt(c,CURLOPT_LOW_SPEED_LIMIT,1024L);curl_easy_setopt(c,CURLOPT_LOW_SPEED_TIME,60L);}
 CURLcode error=bb_fetch_run(multi,c,update_fetch_stop,NULL,update_fetch_checkpoint);
 bool ok=error==CURLE_OK;
 if(error==CURLE_PEER_FAILED_VERIFICATION)update_status=14;
 curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,status);
 char *final=NULL;
 if(curl_easy_getinfo(c,CURLINFO_EFFECTIVE_URL,&final)!=CURLE_OK || !update_transport_url(final)){ok=false;update_asset_url[0]=0;}
 if(ok && s->file && (*status==200 || *status==206) && final && strlen(final)<sizeof(update_asset_url) && strlen(url)<sizeof(update_asset_source)){strcpy(update_asset_url,final);strcpy(update_asset_source,url);}
 if(*status==403 || *status==410)update_asset_url[0]=0;
 bb_dns_curl_done(c,addresses,error);curl_easy_cleanup(c);
 __atomic_fetch_and(&update_net_busy,~1u,__ATOMIC_RELEASE);
#ifdef BB_UPDATE_DEV_URL
 log_printf("update: fixture transport code=%d (%s) cancel=%d\n",(int)error,curl_easy_strerror(error),update_cancelled());
#endif
 log_printf("update: GET %s HTTP %ld curl_ok=%d bytes=%lu\n",url,*status,ok,(unsigned long)s->used);
 if(resolved && (*status==403 || *status==410)){s->response=0;return update_fetch(url,s,range,status);}
 return ok;
}
BB_COLD_SIZE static bool update_memory_fetch(const char *url,void *data,size_t cap,size_t *size,long *code)
{
 sink s={.data=data,.limit=cap};*code=0;
 bool ok=update_fetch(url,&s,NULL,code) && *code==200;*size=s.used;return ok;
}
BB_COLD_SIZE static bool update_title_version(void)
{
 u64 self=0;AM_TitleInfo installed;FS_ProgramInfo launch;u32 process;
 update_identity_unavailable=true;
 if(envIsHomebrew()){update_status=18;log_printf("update: installed CIA required\n");return false;}
 Result rc=APT_GetProgramID(&self);
 if(R_SUCCEEDED(rc) && self==BB_UPDATE_TITLE)rc=svcGetProcessId(&process,CUR_PROCESS_HANDLE);
 if(R_SUCCEEDED(rc) && self==BB_UPDATE_TITLE)rc=FSUSER_GetProgramLaunchInfo(&launch,process);
 if(R_FAILED(rc) || self!=BB_UPDATE_TITLE || launch.programId!=self || launch.mediaType!=MEDIATYPE_SD){
  update_status=18;log_printf("update: installed SD program required rc=%08lx\n",(unsigned long)rc);return false;
 }
 update_identity_unavailable=false;
 if(R_FAILED(rc=amInit())){update_status=6;log_printf("update: AM unavailable rc=%08lx\n",(unsigned long)rc);return false;}
 rc=AM_GetTitleInfo(MEDIATYPE_SD,1,&self,&installed);amExit();
 if(R_FAILED(rc)){update_identity_unavailable=true;update_status=18;log_printf("update: installed version unavailable rc=%08lx\n",(unsigned long)rc);return false;}
 update_installed_version=installed.version;return true;
}
/* Require a confirmed charger or adequate battery before starting AM. */
static bool update_power_ready(void)
{
 bool adapter=false;u8 level=0,percent=0;
 Result init=ptmuInit(),power=init,battery=init;
 if(R_SUCCEEDED(init)){power=PTMU_GetAdapterState(&adapter);battery=PTMU_GetBatteryLevel(&level);ptmuExit();}
 if(R_SUCCEEDED(power) && adapter){log_printf("update: power charger=1 rc=%08lx ready=1\n",(unsigned long)power);return true;}
 Result rc=mcuHwcInit();
 if(R_SUCCEEDED(rc)){rc=MCUHWC_GetBatteryLevel(&percent);mcuHwcExit();}
 bool percentage=R_SUCCEEDED(rc) && percent<=100;
 bool ready=percentage?percent>=10:R_SUCCEEDED(battery) && level>=2 && level<=5;
 if(percentage)log_printf("update: power charger-rc=%08lx battery=%u ready=%d\n",(unsigned long)power,percent,ready);
 else log_printf("update: power charger-rc=%08lx level=%u rc=%08lx level-rc=%08lx ready=%d\n",(unsigned long)power,level,(unsigned long)rc,(unsigned long)battery,ready);
 if(!ready)update_status=10;
 return ready;
}
BB_COLD_SIZE static bool update_recover_pending(void)
{
 if(envIsHomebrew())return true;
 u64 self=0;if(R_FAILED(APT_GetProgramID(&self)) || self!=BB_UPDATE_TITLE)return false;
 if(R_FAILED(amInit()))return false;
 u32 count=0,got=0;u64 *ids=NULL;bool ok=false;
 if(R_FAILED(AM_GetNumPendingTitles(&count,MEDIATYPE_SD)) || count>4096)goto done;
 if(!count){ok=true;goto done;}
 ids=malloc(count*sizeof(*ids));if(!ids)goto done;
 if(R_FAILED(AM_GetPendingTitleList(&got,ids,count,MEDIATYPE_SD)) || got>count)goto done;
 ok=true;
 for(u32 i=0;i<got;i++)if(ids[i]==BB_UPDATE_TITLE){
  Result rc=AM_DeletePendingTitle(MEDIATYPE_SD,BB_UPDATE_TITLE);
  log_printf("update: pending import cleanup rc=%08lx\n",(unsigned long)rc);
  ok=R_SUCCEEDED(rc);update_status=ok?12:13;break;
 }
 done:log_printf("update: pending titles count=%lu enumerated=%lu ready=%d\n",(unsigned long)count,(unsigned long)got,ok);free(ids);amExit();return ok;
}
BB_COLD_SIZE static void update_save_status(void)
{
 if(update_failure_reason[0])log_printf("update: status %u: %s\n",(unsigned)update_status,update_failure_reason);
 FILE *f=safe_begin(STATUS);if(f){bool ok=fprintf(f,"%u %s\n",(unsigned)update_status,update_failure_reason)>0;safe_finish(f,STATUS,ok);}
}
/* RTC subtraction never wraps. Backwards jumps restart the minimum interval. */
static u64 update_elapsed(u64 now,u64 *since)
{if(now<*since)*since=now;return now-*since;}
BB_COLD_SIZE static void update_initialize_job(void *unused)
{
 (void)unused;
 bool adapter;
 Result power=ptmuInit();
 if(R_SUCCEEDED(power)){power=PTMU_GetAdapterState(&adapter);ptmuExit();}
 if(R_FAILED(power))log_printf("update: startup charger state unavailable (ptm:u, rc=%08lx)\n",(unsigned long)power);
 update_crypto_disabled=!bb_update_known_answer();
 log_printf("update: SHA-256/manifest known-answer %s\n",update_crypto_disabled?"FAIL":"PASS");
 mkdir(UPDATE_ROOT,0777);
 safe_recover(STATUS);FILE *status_file=fopen(STATUS,"r");unsigned prior_status;
 if(status_file){if(fscanf(status_file,"%u",&prior_status)==1 && prior_status<sizeof(update_status_text)/sizeof(*update_status_text))update_status=prior_status;fgets(update_failure_reason,sizeof(update_failure_reason),status_file);update_failure_reason[strcspn(update_failure_reason,"\r\n")]=0;fclose(status_file);}
 bool identity=update_title_version();
 if(identity && !update_recover_pending()){update_crypto_disabled=true;update_status=13;}
 if(update_crypto_disabled && update_status!=13)update_status=11;

 safe_recover(PREF);FILE *f=fopen(PREF,"r");int p;
 if(f){if(fscanf(f,"%d",&p)==1 && p>=0 && p<=2)__atomic_store_n(&update_preference,p,__ATOMIC_RELEASE);fclose(f);}
 safe_recover(BACKOFF);f=fopen(BACKOFF,"r");if(f){unsigned long long t;if(fscanf(f,"%64s %u %llu",update_failed_sha,&update_failed_count,&t)==3)update_failed_time=t;fclose(f);}
 safe_recover(RECEIPT);f=fopen(RECEIPT,"r");
 if(f){unsigned ver;char display[32];
  if(fscanf(f,"%u %31s",&ver,display)==2 && update_title_version() && ver==update_installed_version)
   {snprintf(update_notice,sizeof(update_notice),"Updated to %s",display);update_status=7;}
  fclose(f);remove(RECEIPT);if(update_notice[0]){remove(STAGE);remove(STAGE ".sha");safe_remove(ACCEPTED);remove(STATUS);update_failure_reason[0]=0;}
 }
 /* The previous install's journal locates any stop exactly (the log is closed before AM).
  * Acknowledge the boot once, so a journal that ends at a chainload or HOME request is
  * distinguishable from one that never got that far. Also readable from the remote:
  * get sdmc:/3ds/BreadBox/updates/phase.txt */
 bb_update_phase_record journal[BB_UPDATE_PHASE_MAX];unsigned records=bb_update_phase_load(BB_UPDATE_PHASE_PATH,journal,BB_UPDATE_PHASE_MAX);
 if(records){
  char text[BB_UPDATE_PHASE_MAX*24];bb_update_phase_text(journal,records,text,sizeof(text));
  unsigned last=journal[records-1].phase;
  if(last!=BB_UP_NEXT_BOOT){ /* logged once; a journal with next-boot stays on the card for the remote */
   log_printf("update: previous install journal (%u records): %s\n",records,text);
   log_printf("update: previous install ended after %s\n",bb_update_phase_name(last));
   bb_update_record(BB_UP_NEXT_BOOT,last);
  }
 }
 if(!update_crypto_disabled && !update_identity_unavailable)update_pending_resume();
 __atomic_store_n(&update_prefs_loaded,1,__ATOMIC_RELEASE);
 __atomic_store_n(&update_job_busy,0,__ATOMIC_RELEASE);
}
BB_COLD_SIZE static bool update_hash_backoff(void)
{
 if(strcmp(update_failed_sha,update_manifest.sha256) || update_failed_count<2)return false;
 u64 now=osGetTime();if(now<update_failed_time){update_failed_time=now;
  FILE *f=safe_begin(BACKOFF);if(f){bool ok=fprintf(f,"%s %u %llu\n",update_failed_sha,update_failed_count,(unsigned long long)now)>0;safe_finish(f,BACKOFF,ok);}}
 return now-update_failed_time<86400000;
}
static u64 update_now(void){return svcGetSystemTick()/(SYSCLOCK_ARM11/1000);} /* monotonic ms */
typedef struct {
 unsigned count;
 char lines[BB_UPDATE_NOTE_MAX][BB_UPDATE_NOTE_LINE_LEN];
} update_notes_buf_t;
typedef struct {
 const update_notes_buf_t *notes;
 flist_t list;
 ui_card_scroll_t scroll;
 char header[48];
 char top_title[48];
} update_notes_view_t;
static update_notes_buf_t *update_notes BB_MENU_BSS;
static const char update_notes_hdr_fmt[] BB_MENU_TEXT_CONST = "Update to %s";
static const char update_notes_top_fmt[] BB_MENU_TEXT_CONST = "What's new in %s";
static const char update_notes_later_lbl[] BB_MENU_TEXT_CONST = "Later";
static const char update_notes_ok_lbl[] BB_MENU_TEXT_CONST = "Update";
static const char update_notes_saves_lbl[] BB_MENU_TEXT_CONST = "Saves kept";
static const char update_notes_eyebrow_lbl[] BB_MENU_TEXT_CONST = "UPDATE AVAILABLE";
static const ui_button_t update_notes_bar[UI_LOOK_TWO] BB_MENU_CONST = {
 {KEY_B,update_notes_later_lbl,UI_ICON_BACK,R15_BAR_ANSWERS},
 {KEY_A,update_notes_ok_lbl,UI_ICON_CHECK,false}
};
static void update_notes_bottom(void *ud);
static void update_notes_top(void *ud);
BB_COLD_SIZE static BB_MENU_CODE void update_notes_clear(void)
{
 free(update_notes);
 update_notes=NULL;
}
BB_COLD_SIZE static BB_MENU_CODE void update_notes_fetch(void)
{
 update_notes_clear();
 if(update_cancelled())return;
 char notes_url[sizeof(update_manifest.url)];
 if(!bb_update_notes_url(update_manifest.url,notes_url,sizeof(notes_url)))return;
 char *raw=malloc(BB_UPDATE_NOTES_BYTES_MAX);
 if(!raw)return;
 unsigned saved_status=update_status;
 sink s={.data=raw,.limit=BB_UPDATE_NOTES_BYTES_MAX,.connect_s=5,.timeout_s=8};
 long code=0;
 bool ok=update_fetch(notes_url,&s,NULL,&code) && code==200 && s.used>0;
 update_status=saved_status;
 if(ok){
  update_notes_buf_t *buf=calloc(1,sizeof(*buf));
  if(buf){
   buf->count=bb_update_notes_parse(raw,s.used,buf->lines,BB_UPDATE_NOTE_MAX);
   if(buf->count)update_notes=buf;else free(buf);
  }
 }
 free(raw);
}
BB_COLD_SIZE static void update_discover_job(void *unused)
{
 (void)unused;update_status=3;__atomic_store_n(&update_dl_bytes,0,__ATOMIC_RELAXED);
 update_notes_clear();
 if(update_cancelled() || !update_title_version())goto done;
 update_status=3;
 char url[600];size_t n;
#ifdef BB_UPDATE_DEV_URL
 log_printf("update: emulator fixture %s\n",update_dev_url_marker);
 snprintf(url,sizeof(url),"%supdate.json",BB_UPDATE_DEV_URL);
#else
 snprintf(url,sizeof(url),"%s",RELEASE_API);
#endif
 char data[2048];
 long code;
 if(!update_memory_fetch(url,data,sizeof(data),&n,&code)){if(code>0 && code!=200 && update_status==3)update_status=16;goto done;}
 update_status=4;
 if(!bb_update_manifest_parse(data,n,&update_manifest)){log_printf("update: manifest rejected\n");goto done;}
 update_status=7;if(!bb_update_newer(BB_UPDATE_TITLE,update_manifest.version,update_installed_version)){log_printf("update: up to date (manifest=%u installed=%u)\n",update_manifest.version,update_installed_version);remove(STAGE);remove(STAGE ".sha");goto done;}
 if(update_hash_backoff()){update_status=8;log_printf("update: hash retry backoff\n");goto done;}
 update_status=3;
 /* A partial file is keyed by its manifest SHA, not by a changing 'latest' URL. */
 char prior[65]="";FILE *f=fopen(STAGE ".sha","r");if(f){fscanf(f,"%64s",prior);fclose(f);}
 if(strcmp(prior,update_manifest.sha256)){remove(STAGE);f=fopen(STAGE ".sha","w");if(!f){update_status=9;goto done;}
  bool wrote=fprintf(f,"%s",update_manifest.sha256)==64;if(fclose(f) || !wrote){update_status=9;goto done;}}
 struct stat staged;uint64_t have=!stat(STAGE,&staged) && staged.st_size>=0 && (uint64_t)staged.st_size<=update_manifest.size?(uint64_t)staged.st_size:0;
 if(!update_require_space((uint64_t)update_manifest.size*3+4u*1024u*1024u-have)){log_printf("update: not enough free space for %lu bytes\n",(unsigned long)update_manifest.size);goto done;}
 log_printf("update: manifest version=%u size=%lu installed=%u\n",update_manifest.version,(unsigned long)update_manifest.size,update_installed_version);
 update_status=2;update_machine.state=BB_UPDATE_DOWNLOAD;
 update_notes_fetch();
 done:if(update_machine.state!=BB_UPDATE_DOWNLOAD && update_cancelled())__atomic_store_n(&update_transport_deferred,1,__ATOMIC_RELEASE);
 else if(update_status==2 || update_status==7)update_check_failures=0;else if(update_check_failures<3)update_check_failures++;
 __atomic_store_n(&update_job_busy,0,__ATOMIC_RELEASE);
}
BB_COLD_SIZE static bool update_download(void *unused)
{
 (void)unused;struct stat st;size_t offset=stat(STAGE,&st)?0:(size_t)st.st_size;
 if(offset>update_manifest.size){remove(STAGE);offset=0;}
 if(offset==update_manifest.size)return true;
 /* One bounded range per queue turn; let scans and visible reads run between chunks. */
 size_t n=update_manifest.size-offset;if(n>262144)n=262144;
 char range[64];snprintf(range,sizeof(range),"%lu-%lu",(unsigned long)offset,(unsigned long)(offset+n-1));
 update_status=3;
 FILE *f=fopen(STAGE,offset?"ab":"wb");if(!f){update_status=9;return false;}
 __atomic_store_n(&update_dl_bytes,offset,__ATOMIC_RELAXED);
 sink s={.file=f,.limit=n,.base=offset};long code=0;
 bool ok=update_fetch(update_manifest.url,&s,range,&code);int close=fclose(f);if(close)update_status=9;
 if(code>=400 && update_status==3)update_status=16;
 /* If Range was ignored, discard; never append an entire response to a prefix. */
 if(code!=206){
  if(code==416){struct stat complete;return !stat(STAGE,&complete) && (size_t)complete.st_size==update_manifest.size;}
  if(code!=200)return false;
  remove(STAGE);
  /* Static hosts can ignore Range. Start a fresh bounded full GET; its manifest
   * size/hash still gate AM. Servers with Range retain chunked resume. */
  f=fopen(STAGE,"wb");if(!f){update_status=9;return false;}
  __atomic_store_n(&update_dl_bytes,0,__ATOMIC_RELAXED);
  s=(sink){.file=f,.limit=update_manifest.size};code=0;
  ok=update_fetch(update_manifest.url,&s,NULL,&code);close=fclose(f);if(close)update_status=9;
  if(code>=400 && update_status==3)update_status=16;
  return ok && code==200 && !close && s.used==update_manifest.size;
 }
 if(!ok || close || s.used!=n)return false;
 return true;
}
static bool update_hash_cancelled(void *unused)
{if(unused && bb_update_installing()){size_t *hashed=unused;__atomic_store_n(&update_progress,(unsigned)((uint64_t)*hashed*9/update_manifest.size),__ATOMIC_RELEASE);if(*hashed<update_manifest.size)*hashed+=16384;}return bb_update_installing()?(__atomic_load_n(&update_install_abort,__ATOMIC_ACQUIRE) || aptShouldClose() || !gspHasGpuRight()):update_cancelled();}
BB_COLD_SIZE static bool update_verify(void *unused)
{(void)unused;size_t hashed=0;bb_update_hash_result result=bb_update_hash_check_cancel(STAGE,&update_manifest,update_hash_cancelled,&hashed);
 if(result==BB_UPDATE_HASH_IO){update_status=9;return false;}
 bool ok=result==BB_UPDATE_HASH_OK;if(!ok){
 remove(STAGE);update_status=5;
 if(strcmp(update_failed_sha,update_manifest.sha256)){strcpy(update_failed_sha,update_manifest.sha256);update_failed_count=0;}
 update_failed_count++;update_failed_time=osGetTime();
 FILE *f=safe_begin(BACKOFF);if(f){bool wrote=fprintf(f,"%s %u %llu\n",update_failed_sha,update_failed_count,(unsigned long long)update_failed_time)>0;safe_finish(f,BACKOFF,wrote);}
 log_printf("update: hash failed count=%u\n",update_failed_count);
 }return ok;}
#include "update_pending.inc"

BB_COLD_SIZE static bool update_flush(void *unused)
{
 (void)unused;if(bb_session_active() || aptShouldClose() || !gspHasGpuRight())return false;
 if(!covers_stop())return false;
 playlog_flush();
 /* A save writer that does not finish keeps its file ownership: abandon the install. */
 u64 start=update_now();
 while(!bb_save_settle_timeout(UPDATE_NS(50))){
  if(__atomic_load_n(&update_install_abort,__ATOMIC_ACQUIRE) || update_now()-start>=UPDATE_SAVE_MS){log_printf("update: save writer did not finish\n");return false;}
  svcSleepThread(1000000);
 }
 /* The settings were asked for on the menu thread before this worker started (bb_update_tick); the bounded wait above
  * covered their write. Only the result is read here. */
 return !bb_save_final_failed() && !playlog_pending() && config_last_save_ok();
}
BB_COLD_SIZE static bool update_install(void *unused)
{
 (void)unused;bool ok=false,started=false;Handle source=0,dest=0;
 strcpy(update_failure_reason,"Install preflight or second SHA failed");
 if(bb_session_active() || aptShouldClose() || !gspHasGpuRight() || !update_power_ready())return false;
 bool verified=update_verify(NULL);bb_update_record(BB_UP_SECOND_SHA,verified);
 if(!verified || !update_title_version() ||
 !bb_update_newer(BB_UPDATE_TITLE,update_manifest.version,update_installed_version) || !update_require_space((uint64_t)update_manifest.size*2+2097152) || R_FAILED(amInit()))return false;
 unsigned char *buf=malloc(16384);AM_TitleInfo info;
 if(!buf){strcpy(update_failure_reason,"Not enough memory");goto done;}
 strcpy(update_failure_reason,"CIA identity or SD read failed");
 if(R_FAILED(FSUSER_OpenFileDirectly(&source,ARCHIVE_SDMC,fsMakePath(PATH_EMPTY,""),fsMakePath(PATH_ASCII,BBP_NO_SDMC(BBP_UPDATE_STAGE_FILE)),FS_OPEN_READ,0)) ||
 R_FAILED(AM_GetCiaFileInfo(MEDIATYPE_SD,&info,source)) || info.titleID!=BB_UPDATE_TITLE || info.version!=update_manifest.version ||
 !bb_update_newer(info.titleID,info.version,update_installed_version))goto done;
 if(!update_recover_pending())goto done;
 strcpy(update_failure_reason,"Could not persist update receipt");
 /* Write receipt before mutation; only the new installed version displays it. */
 FILE *f=safe_begin(RECEIPT);if(!f)goto done;
 bool wrote=fprintf(f,"%u %s\n",update_manifest.version,update_manifest.display)>0;
 bool receipt=safe_finish(f,RECEIPT,wrote);bb_update_record(BB_UP_RECEIPT,receipt);
 if(!receipt)goto done;
 if(!update_power_ready())goto done;
 strcpy(update_failure_reason,"AM start failed");
 Result rc=AM_StartCiaInstall(MEDIATYPE_SD,&dest);
 bb_update_record(BB_UP_AM_START,(uint32_t)rc);
 if(R_FAILED(rc))goto done;
 started=true;strcpy(update_failure_reason,"AM write or SD read failed");
 u32 offset=0;
 for(;offset<update_manifest.size;){u32 n=update_manifest.size-offset,read=0,written=0;if(n>16384)n=16384;
  if(update_hash_cancelled(NULL) || R_FAILED(FSFILE_Read(source,&read,offset,buf,n)) || read!=n ||
  R_FAILED(FSFILE_Write(dest,&written,offset,buf,n,0)) || written!=n)goto done;
  offset+=n;__atomic_store_n(&update_progress,10u+(unsigned)((uint64_t)offset*89/update_manifest.size),__ATOMIC_RELEASE);
  svcSleepThread(1000000);
 }
 /* Journal first (main may not draw or acknowledge until this is on the card), then
  * ask main to drain the GPU. Main answers between frames; both sides are bounded. */
 bb_update_record(BB_UP_WRITES_DONE,offset);
 __atomic_store_n(&update_finish_ready,1,__ATOMIC_RELEASE);
 u64 waited=update_now();
 while(!__atomic_load_n(&update_finish_allowed,__ATOMIC_ACQUIRE)){
  if(update_hash_cancelled(NULL))goto done;
  /* Abort first, so main stops acknowledging (and journaling) an install that is being cancelled. */
  if(update_now()-waited>UPDATE_ACK_WORKER_MS){__atomic_store_n(&update_install_abort,1,__ATOMIC_RELEASE);strcpy(update_failure_reason,"GPU handoff timed out");goto done;}
  svcSleepThread(1000000);
 }
 strcpy(update_failure_reason,"AM commit failed");
 if(update_hash_cancelled(NULL))goto done;
 rc=AM_FinishCiaInstall(dest);
 update_commit_time=update_now();
 bb_update_record(BB_UP_FINISH,(uint32_t)rc);
 if(R_FAILED(rc))goto done;
 started=false;ok=true;__atomic_store_n(&update_commit,1,__ATOMIC_RELEASE);
 done:if(started)AM_CancelCIAInstall(dest);if(source)FSFILE_Close(source);amExit();free(buf);
 bb_update_record(BB_UP_HANDLES_CLOSED,ok);
 if(!ok){log_printf("update: install version=%u failed\n",update_manifest.version);remove(RECEIPT);}return ok;
}
static const bb_update_ops update_ops={update_download,update_verify,update_flush,update_install,NULL};
BB_COLD_SIZE static void update_stage_job(void *unused)
{
 (void)unused;
 /* Only the staging phases: a job queued from a stale phase read must never flush or install. */
 bb_update_state phase=update_machine.state;
 if(phase!=BB_UPDATE_DOWNLOAD && phase!=BB_UPDATE_VERIFY){log_printf("update: staging refused in phase %d\n",(int)phase);__atomic_store_n(&update_job_busy,0,__ATOMIC_RELEASE);return;}
 if(update_approved && !update_pending_store()){update_status=9;update_machine.state=BB_UPDATE_FAILED;goto done;}
 if(phase==BB_UPDATE_DOWNLOAD){
  if(!update_download(NULL)){if(update_cancelled()){__atomic_store_n(&update_transport_deferred,2,__ATOMIC_RELEASE);update_machine.state=BB_UPDATE_DOWNLOAD;}else{update_machine.state=BB_UPDATE_FAILED;}}
  else {struct stat st;if(!stat(STAGE,&st) && (size_t)st.st_size==update_manifest.size)update_machine.state=BB_UPDATE_VERIFY;}
 }else {bb_update_step(&update_machine,&update_ops,!update_cancelled());
  if(update_machine.state==BB_UPDATE_READY){update_status=2;log_printf("update: verified and staged version=%u accepted=%d\n",update_manifest.version,update_approved);}
  if(update_machine.state==BB_UPDATE_FAILED && update_cancelled()){update_machine.state=BB_UPDATE_VERIFY;__atomic_store_n(&update_transport_deferred,2,__ATOMIC_RELEASE);}}
 if(update_machine.state==BB_UPDATE_FAILED && update_status==5){if(update_hash_backoff())update_status=8;else update_machine.state=BB_UPDATE_DOWNLOAD;}
 done:__atomic_store_n(&update_job_busy,0,__ATOMIC_RELEASE);
}
static bool update_enqueue(void (*fn)(void *))
{
 __atomic_fetch_and(&update_net_busy,1,__ATOMIC_ACQ_REL);
 __atomic_store_n(&update_net_abort,0,__ATOMIC_RELEASE);
 __atomic_store_n(&update_job_busy,1,__ATOMIC_RELEASE);
 if(bb_index_background_start() && bb_index_defer_low(fn,NULL))return true;
 __atomic_store_n(&update_job_busy,0,__ATOMIC_RELEASE);return false;
}
/* Before AM, cancellation/deadline may stop waiting but cannot free a live
 * consumer. An unresponsive consumer selects the shell's process-only exit. */
BB_COLD_SIZE static bool update_prepare(void)
{
 u64 start=update_now();bool covers=false;
 for(;;){
  if(update_now()-start>=UPDATE_PREP_MS){
   if(!covers || !bb_index_shutdown_done())bb_exit_abandon();
   strcpy(update_failure_reason,"Update preparation interrupted");return false;
  }
  if(!covers){
   covers=covers_stop();
   if(covers)bb_index_shutdown();
  }
  if(covers && bb_index_shutdown_done()){
   if(__atomic_load_n(&update_install_abort,__ATOMIC_ACQUIRE)){
    strcpy(update_failure_reason,"Update preparation interrupted");return false;
   }
   return true;
  }
  svcSleepThread(1000000);
 }
}
BB_COLD_SIZE static void update_install_job(void *unused)
{
 (void)unused;bool exclusive=false;char previous_reason[sizeof(update_failure_reason)];strcpy(previous_reason,update_failure_reason);
 /* Import retirement needs the index worker until all handles are closed. */
 update_status=6;
 bool ok=update_pending_store();if(!ok)update_status=9;
 if(ok)ok=update_prepare();
 if(ok)update_network_close();
 if(ok && !__atomic_load_n(&update_install_abort,__ATOMIC_ACQUIRE))ok=update_flush(NULL);
 else ok=false;
 bb_update_record(BB_UP_FLUSH,ok);
 strcpy(update_failure_reason,"Save or configuration flush failed");
 if(ok && !__atomic_load_n(&update_install_abort,__ATOMIC_ACQUIRE)){
  /* A writer thread that will not stop leaves the log (and the install) as they were. */
  u64 start=update_now();bool closed=false;
  while(!(closed=log_close_timeout(UPDATE_NS(50)))){
   if(__atomic_load_n(&update_install_abort,__ATOMIC_ACQUIRE) || update_now()-start>=UPDATE_LOG_MS)break;
   svcSleepThread(1000000);
  }
  bb_update_record(BB_UP_LOG_CLOSE,closed);
  if(!closed){ok=false;strcpy(update_failure_reason,"Log writer did not stop");}
  else if(!bb_writers_try_exclusive()){strcpy(update_failure_reason,previous_reason);update_install_attempted=false;update_settings_asked=false;update_machine.state=BB_UPDATE_READY;__atomic_store_n(&update_install_busy,0,__ATOMIC_RELEASE);return;}
  else exclusive=true;
 }
 if(__atomic_load_n(&update_install_abort,__ATOMIC_ACQUIRE))ok=false;
 if(ok)ok=update_install(NULL);
 if(!ok && exclusive)bb_writers_release_exclusive();
 if(!ok){
  if(__atomic_load_n(&update_install_abort,__ATOMIC_ACQUIRE))update_status=15;
  if(update_status==15)strcpy(update_failure_reason,"Update interrupted; retry next start");
  bb_update_record(BB_UP_FAILURE,update_status);update_save_status();
  /* Power/space checks run before AM starts; keep those gates live in the room. */
  bool blocked=update_status==10 || update_status==17;
  if(blocked){update_install_attempted=false;update_settings_asked=false;update_power_checked=0;}
  update_machine.state=blocked?BB_UPDATE_READY:BB_UPDATE_FAILED;
 }
 else update_machine.state=BB_UPDATE_RELAUNCH;
 __atomic_store_n(&update_install_busy,0,__ATOMIC_RELEASE);
}
bool bb_update_installing(void){return __atomic_load_n(&update_install_busy,__ATOMIC_ACQUIRE)!=0;}
bool bb_update_committed(void){return __atomic_load_n(&update_commit,__ATOMIC_ACQUIRE)!=0;}
bool bb_update_shutdown_timeout(u64 timeout)
{
 if(update_thread){if(threadJoin(update_thread,timeout)!=0)return false;threadFree(update_thread);update_thread=NULL;}
 bb_update_net_stop();
 if(!__atomic_load_n(&update_job_busy,__ATOMIC_ACQUIRE))update_notes_clear();
 return true;
}
void bb_update_shutdown(void)
{(void)bb_update_shutdown_timeout(U64_MAX);}
/* Successful install, main thread, after every service and worker is down. Journals
 * the choice (the jump itself happens in aptExit, after main returns), waits out the
 * settle time since AM's commit, and requests the relaunch only when all of this
 * holds: every teardown step finished in time, the system is not closing us, and we
 * still own the GPU. Otherwise clear the chainloader and let APT return to HOME. */
bool bb_update_handoff(bool clean)
{
 bool relaunch=BB_UPDATE_HANDOFF && clean && !aptShouldClose() && gspHasGpuRight();
 while(relaunch && update_now()-update_commit_time<UPDATE_SETTLE_MS){
  svcSleepThread(10000000);
  relaunch=!aptShouldClose() && gspHasGpuRight(); /* only a system close order or a lost GPU ends the wait: HOME is not polled here */
 }
 if(relaunch){
  bb_update_record(BB_UP_CHAINLOAD,BB_UPDATE_HANDOFF);
#if BB_UPDATE_HANDOFF==2
  aptSetChainloader(BB_UPDATE_TITLE,MEDIATYPE_SD);
#else
  aptSetChainloaderToSelf(); /* consumed by aptExit */
#endif
 }else{
  bb_update_record(BB_UP_HOME_RETURN,clean);
  aptClearChainloader();
 }
 return relaunch;
}
static void update_apt(APT_HookType type,void *unused)
{
 (void)unused;
 if(type==APTHOOK_ONWAKEUP || type==APTHOOK_ONRESTORE)__atomic_store_n(&update_wake,1,__ATOMIC_RELEASE);
 if(type==APTHOOK_ONSUSPEND || type==APTHOOK_ONSLEEP || type==APTHOOK_ONEXIT){
  /* After the commit there is nothing left to cancel. Main has already joined the
   * installer or given up on it (bounded), and its tail may be stuck with busy still
   * set: waiting for it here would be the unbounded wait the join timeout removed. */
  __atomic_store_n(&update_net_abort,1,__ATOMIC_RELEASE);
  if(type==APTHOOK_ONEXIT && bb_update_committed())return;
  __atomic_store_n(&update_install_abort,1,__ATOMIC_RELEASE);
  /* Worker cancellation closes the staging/AM handles before APT hands off SD. */
  u64 start=update_now();
  while(bb_update_installing()){
   if(update_now()-start>=UPDATE_CANCEL_MS){bb_exit_abandon();break;}
   svcSleepThread(1000000);
  }
 }
}
const char *bb_update_preference(void){return (const char *const[]){"Automatic","Ask first","Off"}[__atomic_load_n(&update_preference,__ATOMIC_ACQUIRE)];}
/* An explicit Check now: the room's notice and the Updates card say what happens.
 * Checking, then the confirm dialog as soon as an update is found (before any download),
 * then "Downloading update NN%", or "BreadBox is up to date" / the failure. */
static bool update_explicit_pending;
static bool update_developer_busy(void)
{
 /* Explicit private hardware fixture: permit diagnostics, never benchmarks.
  * Packaging rejects this build outside cia-development via the dev URL. */
#ifdef BB_UPDATE_TEST_REMOTE
 return dev_bench;
#else
 return dev_enabled();
#endif
}
static bool update_prefs_ready(void){return __atomic_load_n(&update_prefs_loaded,__ATOMIC_ACQUIRE)!=0;}
/* Why the updater cannot run right now, in plain words; NULL when it can. Settings > Updates always opens and
 * shows this on the card, and Check now answers with it. Each line fits the card's one foot line (tests/ui_fit). */
static const char *update_unavailable(void)
{
 if(update_developer_busy())return "Off while remote is on";
 if(envIsHomebrew() || update_identity_unavailable)return "Needs the installed app";
 if(!update_prefs_ready())return "Starting...";
 return NULL;
}
/* The UI's own copy of the worker's results. The worker writes the phase and the manifest while a job runs;
 * the UI reads them only after an acquire load of update_job_busy has seen the worker idle (update_poll),
 * and drawing reads only this copy (and the atomic byte counter). */
typedef struct {bb_update_state state;size_t size;bool staging;char display[sizeof(update_manifest.display)];} update_view_t;
static update_view_t update_view;
static void update_view_refresh(void)
{
 update_view.state=update_machine.state;update_view.size=update_manifest.size;
 snprintf(update_view.display,sizeof(update_view.display),"%s",update_manifest.display);
}
/* Check now stays the player's check until a discovery really finishes: it waits for the
 * library scan, and a discovery the scan cancels is retried as the same explicit check, so its
 * result is always asked about, never turned into an automatic download. */
static bool update_explicit_retry;
static bool update_check_start(void)
{
 bool explicit=update_check_now || update_explicit_retry;
 if(sw_nonet || sw_nocovers){if(explicit){update_check_now=update_explicit_retry=update_explicit_pending=false;}return false;}
 if(!bb_index_complete() && bb_index_busy())return false;
 update_notes_clear();
 update_explicit_check=explicit;update_approved=false;update_machine.state=BB_UPDATE_IDLE;update_view.staging=false;
 if(!update_enqueue(update_discover_job))return false;
 update_status=1;update_last_check=update_now();update_checked=true;update_explicit_pending=explicit;update_check_now=update_explicit_retry=false;return true;
}
static bool update_waits_for_save(void);
static void update_say(const char *text,unsigned ms){snprintf(update_notice,sizeof(update_notice),"%s",text);update_notice_until=osGetTime()+ms;}
static const char *update_settings_status(void);
/* Pre-update papery notebook screen: shown before Update / Later when whatsnew.txt parsed cleanly. */
BB_COLD_SIZE static BB_MENU_CODE bool update_notes_prompt(void)
{
 if(!update_notes || !update_notes->count)return false;
 update_notes_view_t v={.notes=update_notes};
 const char *ver=update_view.display[0]?update_view.display:update_manifest.display;
 snprintf(v.header,sizeof(v.header),update_notes_hdr_fmt,ver);
 snprintf(v.top_title,sizeof(v.top_title),update_notes_top_fmt,ver);
 sfx_play(SFX_DIALOG);
 ui_page_navigate(PAGE_NOTES_OPEN);
#ifdef __3DS__
 bottom_dim_resume_for(BD_NOTICE);
#endif
 ui_swap_enter();
 bool presented=false,released=false,answer=false;
 while(aptMainLoop() && gspHasGpuRight()){
  if(dev_tick(false) || dev_ui_pending())break;
  input_poll();
  u32 held=input_keys_held();
#ifdef __3DS__
  u32 raw=r15_bar_card_touch(update_notes_bar,UI_LOOK_TWO,false,0,NULL,input_keys_down());
#else
  u32 raw=ui_bar_input(update_notes_bar,UI_LOOK_TWO,input_keys_down());
#endif
  u32 k=ui_swap_keys(raw,UI_SWAP_MENU);
  if(presented && released && (k&KEY_B)){sfx_play(SFX_DENY);answer=false;break;}
  if(presented && released && (k&KEY_A)){sfx_play(SFX_CONFIRM);answer=true;break;}
  ui_card_scroll_input(&v.scroll,&v.list,(int)v.notes->count,k,input_contact());
  if(!(held&(KEY_A|KEY_B|KEY_TOUCH)))released=true;
  music_update();
  ui_begin();
  ui_page_present(false,update_notes_top,update_notes_bottom,&v);
  presented=true;
 }
 if(aptMainLoop())ui_page_navigate(PAGE_NOTES_BACK);
 ui_swap_enter();
 return answer;
}
/* After an explicit check's discovery (worker idle, acquired): ask now, or say the result. False: Later. */
static bool update_explicit_result(void)
{
 if(!update_explicit_pending)return true;
 update_explicit_pending=false;
 if(update_view.state==BB_UPDATE_DOWNLOAD){
  char text[160];snprintf(text,sizeof(text),"BreadBox %s is ready to download and install. Your saved games will be kept.",update_view.display);
  bool accepted=(update_notes && update_notes->count)?update_notes_prompt():ui_confirm_notice("Update available",text,"A  Update","B  Later",false);
  update_notes_clear();
  if(!accepted){update_machine.state=BB_UPDATE_IDLE;update_view.state=BB_UPDATE_IDLE;update_explicit_check=false;return false;}
  update_approved=true;update_postponed=false;update_countdown_since=0;update_install_attempted=false;update_settings_asked=false;update_pending_saved=false;log_printf("update: explicit acceptance version=%u\n",update_manifest.version);return true;
 }
 update_say(update_status==7?"BreadBox is up to date":update_settings_status(),4000);return true;
}
static unsigned update_download_percent(void)
{
 size_t size=update_view.size,done=__atomic_load_n(&update_dl_bytes,__ATOMIC_RELAXED);
 return size?(unsigned)((uint64_t)(done<size?done:size)*100/size):0;
}
/* A download the player has agreed to (explicit: accepted the dialog) or that Automatic / Ask first makes. */
static bool update_download_wanted(void)
{return update_explicit_check?update_approved:__atomic_load_n(&update_preference,__ATOMIC_ACQUIRE)!=2;}
enum {UPDATE_POLL_WAIT,UPDATE_POLL_READY};
/* One pre-install policy for the room's tick and the Updates card: worker completion first (acquire), then
 * its phase; transport deferral and retry delay; discovery; the explicit answer; staging. READY is returned
 * to the room only: installing never starts from Settings. */
static int update_poll(bool room)
{
 if(bb_session_active() || update_developer_busy() || __atomic_load_n(&update_job_busy,__ATOMIC_ACQUIRE))return UPDATE_POLL_WAIT;
 update_view_refresh();
 if(!update_initialized || update_crypto_disabled || update_identity_unavailable)return UPDATE_POLL_WAIT;
 u64 now=update_now(),elapsed=update_elapsed(now,&update_last_check);
 unsigned deferred=__atomic_exchange_n(&update_transport_deferred,0,__ATOMIC_ACQ_REL);
 if(deferred){update_retry_after=now+5000;if(deferred==1){update_checked=false;if(update_explicit_pending)update_explicit_retry=true;}}
 if(now<update_retry_after && !update_check_now)return UPDATE_POLL_WAIT;
 if(room){
  bool wake=__atomic_exchange_n(&update_wake,0,__ATOMIC_ACQ_REL);
  if(wake){update_idle_since=now;update_countdown_since=0;}
  u64 minimum=update_check_failures>=3?86400000:update_check_failures==2?21600000:3600000;
  if((wake && elapsed>=minimum) || (update_last_check && elapsed>=86400000))update_checked=false;
  if(input_keys_held()){update_idle_since=now;if(update_countdown_since && !update_approved){update_postponed=true;update_countdown_since=0;log_printf("update: automatic update postponed\n");}}
  if(!update_idle_since)update_idle_since=now;
 }
 if((!update_approved && !update_checked && __atomic_load_n(&update_preference,__ATOMIC_ACQUIRE)!=2) || update_check_now || update_explicit_retry){update_check_start();return UPDATE_POLL_WAIT;}
 u64 retry_time=osGetTime();
 if(update_approved && update_status==8 && (retry_time<update_failed_time || retry_time-update_failed_time>=86400000)){
  (void)update_enqueue(update_pending_retry_job);return UPDATE_POLL_WAIT;
 }
 if(!update_explicit_result())return UPDATE_POLL_WAIT;
 if(update_view.state==BB_UPDATE_DOWNLOAD || update_view.state==BB_UPDATE_VERIFY){
  if(update_download_wanted() && update_enqueue(update_stage_job))update_view.staging=true;
  return UPDATE_POLL_WAIT;
 }
 return room && update_view.state==BB_UPDATE_READY?UPDATE_POLL_READY:UPDATE_POLL_WAIT;
}
void PSX3D_COLD bb_update_menu_tick(void)
{
 if(!update_initialized || update_crypto_disabled || update_explicit_pending || !aptMainLoop() || !gspHasGpuRight() ||
    bb_update_installing() || bb_update_committed() ||
    __atomic_load_n(&update_job_busy,__ATOMIC_ACQUIRE))return;
 if(update_machine.state==BB_UPDATE_DOWNLOAD || update_machine.state==BB_UPDATE_VERIFY)(void)update_poll(false);
}
static void update_begin(void)
{if(!update_initialized && update_enqueue(update_initialize_job)){update_initialized=true;aptHook(&update_apt_cookie,update_apt,NULL);}}
bool bb_update_tick(void)
{
 if(bb_exit_abandoned())return true;
 if(bb_update_committed())return true;
 if(bb_update_installing())return false;
 /* A release of busy may race the first commit check. Recheck before any IO. */
 if(bb_update_committed())return true;
 if(update_thread){bb_update_shutdown();bb_index_background_start();if(update_restart_root[0])bb_index_start(update_restart_root,false);log_resume();log_writer_start(g_new3ds?2:0);covers_resume();music_play(true);}
 if(bb_session_active() || update_developer_busy() || dev_covers_blocked() || !aptMainLoop() || !gspHasGpuRight() || __atomic_load_n(&update_job_busy,__ATOMIC_ACQUIRE))return false;
 if(!update_initialized){update_begin();return false;}
 if(update_crypto_disabled)return false;
 if(update_notice[0] && !update_notice_until)update_notice_until=osGetTime()+5000;
 if(update_poll(true)==UPDATE_POLL_READY){
  u64 now=update_now();
  if(update_install_attempted || update_postponed || bb_save_final_failed())return false;
  if(!update_power_checked || update_elapsed(now,&update_power_checked)>=5000){
   update_power_cached=update_power_ready();
   update_space_cached=update_require_space((uint64_t)update_manifest.size*2+2097152);update_space_status=update_status;update_power_checked=now;
  }
  if(!update_power_cached){update_status=10;return false;}
  if(!update_space_cached){update_status=update_space_status;return false;}
  if(update_status==10 || update_status==17)update_status=2;
  if(update_preference==2 && !update_explicit_check)return false;
  if(!update_approved && (update_preference==1 || update_explicit_check)){
   bool accepted=(update_notes && update_notes->count)?update_notes_prompt():ui_confirm_notice("Update available","BreadBox can update now. Your saved games will be kept.","A  Update","B  Later",false);
   update_notes_clear();
   if(!accepted){update_machine.state=BB_UPDATE_IDLE;return false;}
  }
  if(!update_approved && update_preference==0 && !update_explicit_check){
   if(update_elapsed(now,&update_idle_since)<5000)return false;
   if(!update_countdown_since){update_countdown_since=now;log_printf("update: automatic countdown started\n");}
   u64 countdown=update_elapsed(now,&update_countdown_since);
   if(countdown<3000){snprintf(update_notice,sizeof(update_notice),"Updating in %us. Any key: later",3-(unsigned)(countdown/1000));update_notice_until=osGetTime()+100;return false;}
  }
  /* The settings go to the card first, on this (the menu) thread: their writer holds a reservation, so the checks below
   * wait for it frame by frame; the worker then only reads the result (update_flush). */
  if(!update_settings_asked){config_save();update_settings_asked=true;}
  update_approved=true;
  /* covers_stop cancels LOW import work. Let a reserved writer finish before
   * pausing consumers; retain the second check for a writer starting meanwhile. */
  if(bb_writers_busy())return false;
  if(!covers_stop() || bb_writers_busy() || bb_save_final_failed())return false;
  snprintf(update_restart_root,sizeof(update_restart_root),"%s",bb_index_root());
  update_notes_clear();
  /* Worker drains consumers while main displays the progress card. */
  music_play(false);
  __atomic_store_n(&update_progress,0,__ATOMIC_RELEASE);
  __atomic_store_n(&update_install_busy,1,__ATOMIC_RELEASE);
  __atomic_store_n(&update_install_abort,0,__ATOMIC_RELEASE);
  __atomic_store_n(&update_finish_ready,0,__ATOMIC_RELEASE);
  __atomic_store_n(&update_finish_allowed,0,__ATOMIC_RELEASE);
  update_ack_since=0;
  update_machine.state=BB_UPDATE_INSTALL;
  update_install_attempted=true;update_settings_asked=false;   /* a later attempt asks again */
  update_thread=threadCreate(update_install_job,NULL,96*1024,0x31,g_new3ds?2:0,false);
  if(!update_thread){__atomic_store_n(&update_install_busy,0,__ATOMIC_RELEASE);update_status=6;strcpy(update_failure_reason,"Could not start update worker");update_save_status();update_machine.state=BB_UPDATE_FAILED;}
 }
 if(!__atomic_load_n(&update_job_busy,__ATOMIC_ACQUIRE) && update_machine.state==BB_UPDATE_FAILED){covers_resume();music_play(true);update_machine.state=BB_UPDATE_IDLE;update_view.state=BB_UPDATE_IDLE;update_view.staging=false;}
 return bb_update_committed();
}
/* Progress text from the UI's copy only: a staging attempt the player wanted, never before the explicit OK. */
static bool update_progress_text(char *text,size_t cap)
{
 if(!update_view.staging || !update_download_wanted())return false;
 if(update_view.state==BB_UPDATE_VERIFY)snprintf(text,cap,"Checking the update");
 else if(update_view.state==BB_UPDATE_DOWNLOAD)snprintf(text,cap,"Downloading update %u%%",update_download_percent());
 else return false;
 return true;
}
void bb_update_draw_notice(void)
{
 const char *fixture=ui_fixture_notice();if(fixture){ui_notice(fixture,60);return;}

 if(bb_update_installing() || bb_update_committed())return;
 char text[48];
 if(update_approved && (update_waits_for_save() ||
    (update_view.state!=BB_UPDATE_DOWNLOAD && update_view.state!=BB_UPDATE_VERIFY && update_status>=3 && !update_status_good(update_status)))){
  ui_notice(update_settings_status(),60);return;
 }
 if(update_notice_until && osGetTime()<update_notice_until){ui_notice(update_notice,60);return;}
 if(update_explicit_pending){ui_notice("Checking for updates",60);return;}
 if(update_progress_text(text,sizeof(text))){ui_notice(text,60);return;}

}
/* A retained final save can outlive the player's Later choice. Keep consent/staging,
 * disclose the blocker, and let the next eligible room tick retry after retry/discard. */
static bool update_waits_for_save(void)
{return update_view.state==BB_UPDATE_READY && bb_save_final_failed();}
static char update_card_line[64];
static bool update_line_bad;   /* the line update_settings_status returned last is a problem (red) */
static const char *update_settings_status(void)
{
 update_line_bad=false;
 const char *why=update_unavailable();if(why)return why;
 if(update_explicit_pending)return "Checking for updates..."; /* only a check really queued (a disabled one says why) */
 if(update_explicit_check && update_progress_text(update_card_line,sizeof(update_card_line)))return update_card_line;
 if(update_waits_for_save()){update_line_bad=true;return "Retry the save first";}
 if(update_status==5 && update_install_attempted){update_line_bad=true;return "Reopen to retry update";}
 if(update_view.state==BB_UPDATE_READY && update_approved && (update_status==2 || update_status==7 || update_status==18))return "Ready. Reopen to install";
 if(update_status==17){update_line_bad=true;snprintf(update_card_line,sizeof(update_card_line),update_status_text[17],update_space_mb?update_space_mb:207);return update_card_line;}
 unsigned status=update_status;
 /* Keep the last install phase visible across subsequent background checks.
  * Current power, integrity, TLS and disabled states take priority. */
 if(update_failure_reason[0] && (status<=3 || status==6 || status==7 || status==16)){update_line_bad=true;return "Reopen to retry update";}
 update_line_bad=!update_status_good(status);
 return update_status_text[status];
}
/* The room's Settings card (place_cards.h): the updater's state in two words, NULL when nothing is known yet.
 * UI thread; reads the UI's copy and, with the worker idle, the status. A background re-check keeps the last
 * answer (no line that comes and goes); a check that failed says nothing here (Settings > Updates says why). */
static const char *update_glance_last;
const char *bb_update_glance(void)
{
 if(__atomic_load_n(&update_preference,__ATOMIC_ACQUIRE)==2)return "Updates off";
 if(update_crypto_disabled)return NULL;
 if(__atomic_load_n(&update_job_busy,__ATOMIC_ACQUIRE) || update_status==1)return update_glance_last;
 update_glance_last=update_view.state==BB_UPDATE_READY?"Update ready":
  update_view.state==BB_UPDATE_DOWNLOAD || update_view.state==BB_UPDATE_VERIFY?"Update found":update_status==7?"Up to date":NULL;
 return update_glance_last;
}
static flist_t update_list;static int update_selected;
static void update_row(int i,void *unused,ui_card_row_t *r)
{(void)unused;*r=(ui_card_row_t){.label=i==BB_UPDATE_NOTES_ROW?bb_whatsnew_label():i?"Check now":"Install",.value=i?">":update_prefs_ready()?bb_update_preference():"-",.arrows=!i && update_prefs_ready()};}   /* not "Updates" again under the title */
/* The card's foot line: what this visit's check is doing or found; no standing "Last check" status */
static const char *update_card_notice(void)
{const char *fixture=ui_fixture_notice();if(fixture){update_line_bad=ui_fixture_problem();return fixture;}
 return update_unavailable() || update_crypto_disabled || update_waits_for_save() || update_explicit_pending || update_explicit_check || update_view.staging || update_status>=3?update_settings_status():"";}
/* The card's footer: drawn and touched from the same list (a tap on Back or Check works like B or A). */
static int update_bar(ui_button_t *bar)
{bar[0]=(ui_button_t){KEY_B,"Back",UI_ICON_BACK,false};bar[1]=(ui_button_t){KEY_A,update_selected==BB_UPDATE_NOTES_ROW?"Open":update_selected?"Check":"Change",update_selected==BB_UPDATE_NOTES_ROW?UI_ICON_OPEN:UI_ICON_CHANGE,false};return 2;}
static void update_bottom(void *unused);
/* The focused row's description on the top screen, as on the other Settings pages. */
BB_MENU_CODE static void update_box(void *unused)
{
 (void)unused;
 ui_desc_t desc={.text=update_selected==BB_UPDATE_NOTES_ROW?bb_text("app.update_notes"):update_selected?bb_text("app.update_check"):bb_text_value("app.update_install",bb_update_preference()),.lines=UI_DESC_LINES-1};
 ui_desc_box(&desc);
}
BB_LATE_COLD static void update_top(void *unused)
{
 static const ui_destination scene={.draw_top=ui_menu_top};
 (void)unused;
 ui_destination_draw_top(&scene,update_box,NULL);
}

void bb_update_settings(void)
{
 /* Called only from the app Settings update_row, never while a game is active. */
 if(bb_session_active())return;
 update_selected=0;update_list=(flist_t){0};ui_page_navigate(PAGE_UPDATES_OPEN);ui_swap_enter();
 bool back=false;
 while(aptMainLoop()){
  if(dev_tick(false) || dev_ui_pending())break;
  if(!update_initialized && !update_developer_busy() && !__atomic_load_n(&update_job_busy,__ATOMIC_ACQUIRE))update_begin();   /* the room's tick has not started the updater yet */
  ui_button_t bar[2];int nbar=update_bar(bar);
  input_poll();
#ifdef __3DS__
  u32 k=ui_card_input(&update_list,BB_UPDATE_ROWS,&update_selected,r15_bar_card_touch(bar,nbar,update_card_notice()[0]!='\0',BB_UPDATE_ROWS,&update_selected,input_keys_down()));
#else
  u32 k=ui_card_input(&update_list,BB_UPDATE_ROWS,&update_selected,ui_bar_input(bar,nbar,input_keys_down()));
#endif
  k=ui_swap_keys(k,UI_SWAP_MENU);
  if(k&KEY_B){back=true;break;}
  if(!update_selected && (k&(KEY_A|KEY_LEFT|KEY_RIGHT)) && !update_prefs_ready())sfx_play(SFX_ERROR);   /* a preference that was not loaded is never written */
  else if(!update_selected && (k&(KEY_A|KEY_LEFT|KEY_RIGHT))){int next=(update_preference+((k&KEY_LEFT)?2:1))%3;
   FILE *f=safe_begin(PREF);if(f){bool wrote=fprintf(f,"%d\n",next)>0;if(safe_finish(f,PREF,wrote)){__atomic_store_n(&update_preference,next,__ATOMIC_RELEASE);if(next==2)bb_update_net_stop();sfx_play(SFX_VALUE);}}
   if(__atomic_load_n(&update_preference,__ATOMIC_ACQUIRE)!=next)sfx_play(SFX_ERROR);   /* could not be written: it stays as it was */
  }else if(update_selected==BB_UPDATE_NOTES_ROW && (k&KEY_A)){bb_whatsnew_open();ui_swap_enter();}
  else if(update_selected && (k&KEY_A) && (update_unavailable() || update_crypto_disabled))sfx_play(SFX_ERROR);   /* the card's line says why (the updater never starts a check: self-test or cleanup failed) */
  else if(update_selected && (k&KEY_A) && !update_explicit_pending){update_check_now=update_explicit_pending=true;}
  else if(k&KEY_A)sfx_cancel();   /* a check is already running: nothing new */   /* "Checking..." at once, even while the library scans */
  /* the room's tick is not running: the same policy runs here, never past READY */
  update_poll(false);
  ui_card_update(&update_list,update_selected,BB_UPDATE_ROWS);music_update();ui_begin();ui_page_present(false,update_top,update_bottom,NULL);
 }
 if(back && aptMainLoop())ui_page_navigate(PAGE_UPDATES_BACK);
 ui_swap_enter();
}

static void update_progress_bottom(void *unused);
static void update_progress_top(void *unused);
void bb_update_install_frame(void)
{
 /* Main acknowledges only between completed frames. From this point even the
  * progress font must stay untouched until AM has failed or we chainload. */
 if(__atomic_load_n(&update_finish_ready,__ATOMIC_ACQUIRE)){
  if(!__atomic_load_n(&update_finish_allowed,__ATOMIC_ACQUIRE) && !__atomic_load_n(&update_install_abort,__ATOMIC_ACQUIRE)){
   if(!gspHasGpuRight()){__atomic_store_n(&update_install_abort,1,__ATOMIC_RELEASE);return;}
   /* The last progress frame must have left the GPU before the title is replaced.
    * Poll the existing queue (no empty frames, no unbounded wait); if it never
    * drains, abort before AM_FinishCiaInstall and cancel the import. */
   u64 now=update_now();if(!update_ack_since)update_ack_since=now;
   if(!video_gpu_poll_idle()){
    if(now-update_ack_since>UPDATE_ACK_MAIN_MS){bb_update_record(BB_UP_GPU_ACK,0);__atomic_store_n(&update_install_abort,1,__ATOMIC_RELEASE);}
    svcSleepThread(1000000);return;
   }
   bb_update_record(BB_UP_GPU_ACK,1);
   __atomic_store_n(&update_finish_allowed,1,__ATOMIC_RELEASE);
  }
  svcSleepThread(1000000);return;
 }
 if(!gspHasGpuRight()){svcSleepThread(1000000);return;}
 input_poll();ui_begin();video_present_vsync(false,update_progress_top,update_progress_bottom,NULL);
}

#include "components/update.inc"
