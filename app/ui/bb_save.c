#include "ui_terms.h"
#include "bb_paths.h"
#include "bb_progress_files.h"
#include "ht_trace.h"
#include "bb_save.h"
#if defined(__3DS__) || defined(BB_BACKUP_RESTORE_TEST)
#include "bb_pause.h"
#include "restore_internal.h"
#endif
#if defined(__3DS__) || defined(BB_CARD_POSTCARD_TEST)
#include "bb_postcard_launch.h"
#define BB_CARD_POSTCARD_READ() bb_card_postcards_reading()
#else
#define BB_CARD_POSTCARD_READ() false
#endif
#include "bb_later_internal.h"
#include "ui_words.h"
#include "ui_format.h"
#include "bb_final.h"
#include "breadbox_import.h"
#include "bb_writers.h"
#include "app_policy.h"
#include "safefile.h"
#include "cold_code.h"
#include "bb_save_pin.h"
#include "save_writer.h"
#include "history.h"
#include "postcard_files.h"
#include "bb_point_reader.h"
#include <stdlib.h>
#include <stddef.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <errno.h>
#include <unistd.h>
#include <zlib.h>
#ifdef SAVE_WRITER_TEST
#include "writer_sdk.h"
#else
#include <3ds.h>
#endif
#ifdef SAVE_LINEAR_TEST
void *linearAlloc(size_t);
void linearFree(void *);
#endif
/* A session cannot be replaced until the worker has drained and joined. */
static bb_save_config config;
const bb_save_ops *bb_save_session_ops;   /* battery_pin.c wraps its state_load */
#define ops bb_save_session_ops
static char key[128],battery_path[512],state_base[488] __attribute__((aligned(4))),rtc_path[544];
static size_t ram_bytes,core_bytes,rtc_bytes,snapshot_bytes;
static size_t legacy_core_bytes BB_LATE_BSS;
static unsigned char *pending,*saved_rtc;
static bool durable,rtc_durable,poisoned;
static bool live;
static bool cont_fresh;   /* the Continue point: see bb_save_pause_take */
static bool pause_scope,pause_scope_point;   /* a pause between its flush's begin and finish; a HOME / sleep point it committed */
bool bb_save_continue_held __attribute__((weak));   /* PlayStation supplies the original address. */
const char bb_save_continue_failed[] BB_MENU_CONST="Could not load Continue. Your Continue point and saves are kept.";
static struct {const char *text,*brief;} state_refusal BB_LATE_BSS;
static bool stopped BB_LATE_BSS,playing BB_LATE_BSS,refuse_initial_state BB_LATE_BSS;
static void (*report_initial_failure)(unsigned) BB_LATE_BSS;
__attribute__((weak)) void playlog_drop(void);
__attribute__((weak)) bool bb_pause_active(void);
__attribute__((weak)) const char *bb_state_refusal(const bb_system_t *system,const void *core,size_t n,const char **brief);
__attribute__((weak)) void bb_state_refusal_cancel(const bb_system_t *system);
void bb_save_refuse(const char *why,const char *brief){state_refusal.text=why;state_refusal.brief=brief;}
const char *bb_save_refusal(void){return state_refusal.text;}
const char *bb_save_refusal_brief(void){return state_refusal.brief;}
bool bb_save_stopped(void){return live && stopped;}
bool bb_save_take_stopped(void){bool was=stopped;stopped=false;return was;}
static void refused(unsigned slot)
{
 if(slot!=BB_SLOT_CONTINUE || playing)return;
 stopped=bb_save_continue_held=true;if(playlog_drop)playlog_drop();
}
BB_MENU_CODE void bb_save_initial_state_policy(bool refuse,void (*report)(unsigned))
{refuse_initial_state=refuse;report_initial_failure=report;}
static bool captured;
static bool sync_ok=true;   /* no writer thread: the last synchronous write's result (end_job) */
static uint32_t durable_crc;   /* the durable battery's CRC: the writer thread stores it (one aligned word), battery_pin.c reads it (bb_save_durable_crc) */
static save_writer *writer;
typedef bb_state_header state_header;
static unsigned char state_owner[BB_STATE_OWNER_BYTES];
static const char *state_magic(void){return ops->state_magic?ops->state_magic:"BBSTATE1";}
static const char *rtc_magic(void){return ops->rtc_magic?ops->rtc_magic:"BBRTC001";}
static void notice(const char *s){if(config.notice)config.notice(s);}
BB_MENU_CODE void bb_save_notice(const char *s){notice(s);}

static bool battery(void **p)
{
 size_t n=0;*p=NULL;
 return ops && ops->battery && ops->battery(p,&n) && *p && n==ram_bytes;
}
static safe_format_t battery_format(void){return (safe_format_t){.size=ram_bytes};}
#include "battery_seal.h"   /* game-folder builds: the battery seal (battery_seal.c) */
#define ONLY_CURRENT (1u<<SAFE_BACKUP | 1u<<SAFE_TEMP)   /* safe_load skip bits */
/* RTC records sit at odd offsets in the snapshot (after RAM and a flag byte).
 * Cores store whole words (gpSP: STM, which faults unaligned on the 3DS), so
 * ops only ever see this word-aligned copy. rtc_bytes<=244 (bb_save_begin). */
typedef struct {uint32_t w[61];} rtc_words;
static bool rtc_valid(const void *p)
{
 uint32_t crc;rtc_words v;memcpy(&crc,(const char *)p+8+rtc_bytes,4);memcpy(&v,(const char *)p+8,rtc_bytes);
 return !memcmp(p,rtc_magic(),8) && crc==crc32(0,p,8+rtc_bytes) &&
  (!ops->rtc_valid || ops->rtc_valid(&v,rtc_bytes));
}
static safe_format_t rtc_format(void)
{return (safe_format_t){.size=12+rtc_bytes,.head=12+rtc_bytes,.valid=rtc_valid};}
/* Only this callback touches durable metadata while a worker exists. No core
 * pointers or descriptor calls are used on that thread (RTC already validated). */
static bool persist_body(const void *snapshot)
{
 const unsigned char *p=snapshot;
 if(rtc_bytes && p[ram_bytes] && (!rtc_durable || memcmp(saved_rtc,p+ram_bytes+1,12+rtc_bytes))){
  safe_format_t fmt=rtc_format();
  if(!safe_write(rtc_path,&fmt,p+ram_bytes+1,true))return false;
  memcpy(saved_rtc,p+ram_bytes+1,12+rtc_bytes);rtc_durable=true;
 }
 uint32_t crc=crc32(0,p,ram_bytes);
 if(!ram_bytes || (durable && crc==durable_crc))return true;
 safe_format_t fmt=battery_format();safe_info_t info;
 /* The current file (never its backup in its place) goes to history before it becomes the backup;
  * one the SD card cannot read stops the write. A damaged one is parked as .bad by safe_write. */
 void *prior=durable?safe_load(battery_path,&fmt,ONLY_CURRENT,&info):NULL;
 if(durable && !prior && info.outcome!=SAFE_ABSENT && info.outcome!=SAFE_DAMAGED)return false;
 if(prior){
  /* The later writer also uses this history group. Serialize sequence numbers
   * and retention with final-file rotation, without holding the lock on the core. */
  bb_final_read_begin(NULL,NULL);
  bool kept=history_protect_erase(key,prior,p,ram_bytes) && battery_pin_history_add(key,HIST_SAVE,".sav",prior,ram_bytes);
  bb_final_read_end();
  if(!kept){safe_release(prior);return false;}
 }
#if BB_PROGRESS_PATHS
 if(!battery_seal_write(battery_path,prior,ram_bytes,p,ram_bytes)){safe_release(prior);return false;}
#endif
 safe_release(prior);
 if(!safe_write(battery_path,&fmt,p,true))return false;
 durable_crc=crc;durable=true;return true;
}
static bool persist(const void *snapshot)
{if(!bb_writer_begin())return false;bool ok=persist_body(snapshot);bb_writer_end();return ok;}
static BB_MENU_CODE bool persist_background(const void *snapshot)
{
 safe_track_job(SAFE_WRITER_BATTERY,true);
 bool ok=persist(snapshot);
 safe_track_job(SAFE_WRITER_BATTERY,false);
 return ok;
}
void bb_save_invalidate(void){if(live)poisoned=true;}
#define BB_SAVE_FRAME __attribute__((optimize("O2")))
#ifndef SAVE_WRITER_TEST
/* APT calls the most recent hook first. Observe the event after both
 * runners have installed their handlers, before either checkpoints. */
static aptHookCookie cause_cookie BB_LATE_BSS;
static BB_MENU_CODE void checkpoint_event(APT_HookType hook,void *unused)
{
 (void)unused;
 bb_save_suspend_event(hook==APTHOOK_ONSUSPEND,hook==APTHOOK_ONSLEEP);
}
#endif
BB_SAVE_FRAME bool bb_save_runnable(void)
{
 if(!live || poisoned || stopped)return false;
#ifndef SAVE_WRITER_TEST
 if(!playing)aptHook(&cause_cookie,checkpoint_event,NULL);
#endif
 playing=true;return true;
}
static bool battery_queue(void)
{
 if(!live || poisoned || stopped)return false;
 captured=false;
 void *ram;
 if(ram_bytes && !battery(&ram))return false;
 if(ram_bytes)memcpy(pending,ram,ram_bytes);
 pending[ram_bytes]=0;
 if(rtc_bytes){
  unsigned char *r=pending+ram_bytes+1;rtc_words v;
  memset(r,0,12+rtc_bytes);
  if(!ops->rtc_get(&v,rtc_bytes))return false;
  {
   memcpy(r,rtc_magic(),8);memcpy(r+8,&v,rtc_bytes);uint32_t crc=crc32(0,r,8+rtc_bytes);memcpy(r+8+rtc_bytes,&crc,4);
   if(!rtc_valid(r))return false;
   pending[ram_bytes]=1;
  }
 }
 captured=true;
 if(writer){save_writer_submit(writer,pending);return true;}
 return sync_ok=save_writer_write_now(persist,pending);
}
/* After a deferred capture, end_job drains the battery writer and finishes the session. */
static bool ending;
/* A flush in two halves: queue the battery now, drain the writer later. bb_save_flush does both at once; the pause
 * draws its card in between while the writer is busy (bb_save_pause_flush_begin / _finish). */
enum { FLUSH_STOPPED, FLUSH_ENDING, FLUSH_QUEUED };
typedef struct { unsigned char mode; bool ok; } flush_half;
static flush_half pause_flush;
static void flush_queue(flush_half *h)
{
 if(stopped){*h=(flush_half){FLUSH_STOPPED,true};return;}   /* a refused Continue: the game never ran, nothing to write */
 h->mode=ending?FLUSH_ENDING:FLUSH_QUEUED;   /* ending: on its way, the later thread drains the writer */
 h->ok=bb_save_queue();
}
static bool flush_drain(const flush_half *h)
{
 bool ok=h->ok;
 if(h->mode!=FLUSH_QUEUED)return ok;
 if(writer)ok=save_writer_flush(writer) && ok;
 if(!ok)notice(UI_NOT_SAVED);
 return ok;
}
bool bb_save_flush(void){flush_half h;flush_queue(&h);return flush_drain(&h);}
static bool pause_flush_busy(void){return pause_flush.mode==FLUSH_QUEUED && writer && !save_writer_idle(writer);}
bool bb_save_pause_flush_begin(void)
{
 flush_queue(&pause_flush);
 pause_scope=true;pause_scope_point=false;
 return pause_flush_busy();
}
bool bb_save_pause_flush_finish(bool (*frame)(void *),void *ud,bool *left)
{
 while(!*left && frame && pause_flush_busy())
  if(!frame(ud))*left=true;
 bool ok=flush_drain(&pause_flush);   /* *left (closing, or the card never opened): synchronous, under the close watch */
 bool committed=pause_scope_point;   /* HOME / sleep in the wait committed this pause's point: no second one */
 pause_scope=pause_scope_point=false;
 return !*left && ok && !committed && bb_save_pause_take();
}
static bool header_valid(const void *p)
{
 const state_header *h=p;
 return !memcmp(h->magic,state_magic(),8) && h->version==(ops->state_owner?2u:1u) &&
  (h->bytes==core_bytes+ram_bytes || (legacy_core_bytes && h->bytes==legacy_core_bytes+ram_bytes)) &&
  h->identity==config.identity && h->content_bytes==config.content_bytes;
}
static bool __attribute__((noinline, section(".bb_menu.text.state_layout_ok"))) state_layout_ok(const state_header *h,size_t n)
{
 return bb_state_header_layout_ok(h,(uint64_t)n,ops?state_magic():NULL,ops?(ops->state_owner?2u:1u):0u);
}
static bool payload_valid(const void *p,size_t n)
{
 const state_header *h=p;
 return state_layout_ok(h,n) && crc32(0,(const Bytef *)(h+1),h->bytes)==h->crc;
}
static int stream_state(FILE *f,size_t n,bool check)
{return history_stream(f,n,ops?state_magic():NULL,ops && ops->state_owner?state_owner:NULL,check);}
static BB_MENU_CODE int payload_stream(FILE *f,size_t n){return stream_state(f,n,false);}
static BB_MENU_CODE int state_stream(FILE *f,size_t n){return stream_state(f,n,true);}
static bool state_deep(const void *p,size_t n);
static BB_MENU_CODE bool continue_payload(const void *p,size_t n){return payload_valid(p,n);}
static bool archive_previous(const char *bak);
static const safe_stream_check streamed[] BB_LATE_CONST={
 {payload_valid,payload_stream,NULL},{state_deep,state_stream,NULL},
 {continue_payload,payload_stream,archive_previous},{NULL,NULL,NULL}};
static bool state_deep(const void *p,size_t n)
{
 const state_header *h=p;
 return payload_valid(p,n) && (!ops->state_owner ||
  !memcmp((const unsigned char *)(h+1)+h->bytes,state_owner,sizeof(state_owner)));
}
static safe_format_t state_format(void)
{
 size_t extra=sizeof(state_header)+ram_bytes+(ops->state_owner?sizeof(state_owner):0);
 return (safe_format_t){.size=core_bytes+extra,.head=sizeof(state_header),.valid=header_valid,.deep=state_deep,
  .legacy_size=legacy_core_bytes?legacy_core_bytes+extra:0};
}
static void state_seal(state_header *h)
{
 memcpy(h->magic,state_magic(),8);h->version=ops->state_owner?2:1;h->bytes=core_bytes+ram_bytes;
 h->identity=config.identity;h->content_bytes=config.content_bytes;h->crc=crc32(0,(const Bytef *)(h+1),h->bytes);
 if(ops->state_owner)memcpy((unsigned char *)(h+1)+h->bytes,state_owner,sizeof(state_owner));
}
static bool slot_path(unsigned slot,char *p,size_t n)
{
#if BB_PROGRESS_PATHS
 if(!live || slot>BB_SLOT_LAST)return false;
 int length=bbp_shared_state_path(p,n,state_base,slot,"");
 return length>=0 && (size_t)length<n;
#else
 return live && slot<=BB_SLOT_LAST && snprintf(p,n,BBP_STATE_PATH_FMT,state_base,slot)<(int)n;
#endif
}
/* Incompatible postcards occupy their slots. An incomplete temporary write differs from a recovery file. */
bool bb_save_exists(unsigned slot)
{
 char path[512];
 if(!slot_path(slot,path,sizeof(path)))return false;
 if(bb_slot_card((int)slot)>=0)return postcard_present(path);
 safe_format_t fmt=state_format();
 return safe_stat(path,&fmt,NULL);
}
BB_MENU_CODE bool bb_save_continue_present(unsigned slot)
{
 if(live && slot==BB_SLOT_CONTINUE && bbp_empty_first_slot(state_base,battery_path))return ops->protect_continue && (bb_save_continue_held || history_archive_pending(key));
 return live && (ops->protect_continue ? (slot==BB_SLOT_CONTINUE && bb_save_continue_held) || !bb_save_absent(slot) || history_archive_pending(key) : bb_save_exists(slot));
}
static BB_LATE_COLD void state_buffers(bool on);
/* Known to be missing: only "no such file" proves it (safe_name). Any other stat error (an SD read
 * error) is not proof, so a postcard that may be there is never offered as free and written over. */
bool bb_save_absent(unsigned slot)
{char p[512];unsigned present;return slot_path(slot,p,sizeof(p)) && safe_candidates(p,&present)==SAFE_NAME_ABSENT;}
BB_MENU_CODE uint32_t bb_save_slots_present(void)
{return live?postcard_slots_present(state_base,bb_save_exists):0;}
/* <state>.thm stores {magic, state crc, saved, played, w, h} and RGB565 rows. The CRC must match to show it.
 * On capture failure, BB_PICTURE_LOSS_KEEP reports the loss and keeps the older file. Other builds remove it. */
typedef bb_thumb_header thumb_header;
static uint32_t played_now(void){return config.played?config.played():0;}
/* Borrow config.picture_buffer so a GBA session cannot fragment the heap PS1 needs. */
static thumb_header *thumb;
#ifdef BB_PICTURE_LOSS_KEEP
static bool picture_unsaved BB_LATE_BSS;   /* capture failed for the state just written, outside the pinned layout */
/* Report a lost picture and keep the older file only if the runner opted in before bb_save_begin. */
static bool picture_loss_next BB_LATE_BSS,picture_loss BB_LATE_BSS;
BB_MENU_CODE void bb_save_picture_loss_next(void){picture_loss_next=true;}
/* The words of Game Boy builds only, in the layout's gaps (BB_MENU_CONST): the shipping string pool stays as it is. */
BB_MENU_CONST const char bb_notice_no_picture[]="Saved without a picture.";
BB_MENU_CONST static const char log_state_no_picture[]="the picture could not be taken: saved without it";
BB_MENU_CONST static const char log_continue_no_picture[]="the picture could not be taken: Continue point saved without it";
static bool picture_loss_kept(void){return picture_loss;}
#endif
_Static_assert(sizeof(thumb_header)<=32,"BB_THUMB_BYTES header room");
static void thumb_write(const char *path,uint32_t crc,uint32_t saved)
{
 char p[544];unsigned w=0,h=0;
 if(!config.picture || snprintf(p,sizeof(p),"%s.thm",path)>=(int)sizeof(p))return;
 if(thumb && config.picture((uint16_t *)(thumb+1),&w,&h) && w && h && w<=BB_THUMB_MAX_W && h<=BB_THUMB_MAX_H){
  memcpy(thumb->magic,"BBTHUMB1",8);thumb->crc=crc;thumb->saved=saved;thumb->played=played_now();thumb->w=w;thumb->h=h;
  safe_write_sidecar(p,thumb,sizeof(*thumb)+w*h*2);   /* optional: a failed picture leaves the card blank */
#ifdef BB_PICTURE_LOSS_KEEP
 }else if(!thumb || !picture_loss_kept())safe_remove(p);   /* no pictures at all, or not a Game Boy: none may stay beside the new state */
 else{bb_writer_log(log_state_no_picture);picture_unsaved=true;}   /* the older file stays: its CRC never matches this state; bb_save_state says so after its own notice */
#else
 }else safe_remove(p);   /* never leave an older picture beside a new state */
#endif
}
/* The room reads pictures from the last session's <base>.stateN files. The base starts empty. */
const char *bb_save_last_base(void){return state_base;}
bool bb_save_picture(uint16_t *px,unsigned *w,unsigned *h)
{
 *w=*h=0;
 return ops && config.picture && config.picture(px,w,h) && *w && *h && *w<=BB_THUMB_MAX_W && *h<=BB_THUMB_MAX_H;
}
static bb_point_reader point_reader(void)
{return (bb_point_reader){state_magic(),ops->state_owner?state_owner:NULL,header_valid,bb_point_time,false};}
static BB_MENU_CODE bool slot_info_read(unsigned slot,bb_slot_info *info,uint16_t *px,bool verify)
{
 char path[512];
 if(!slot_path(slot,path,sizeof path)){memset(info,0,sizeof *info);return false;}
 bb_point_reader reader=point_reader();
 reader.resume=slot==BB_SLOT_CONTINUE;
 return history_slot(path,&reader,info,px,verify);
}
bool bb_save_slot_info(unsigned slot,bb_slot_info *info,uint16_t *px){return slot_info_read(slot,info,px,false);}
BB_MENU_CODE bool bb_save_slot_info_verified(unsigned slot,bb_slot_info *info,uint16_t *px){return slot_info_read(slot,info,px,true);}
#include "bb_save_postcards.inc"
static bool pause_busy(void);
static bool continue_now(void);
static bool archive_continue(bool keep_live,hist_kind_t kind);
void bb_writer_log(const char *what)
{
#ifndef SAVE_WRITER_TEST
 extern void log_printf(const char *,...);
 log_printf("save: %s\n",what);
#else
 (void)what;
#endif
}
#if defined(__3DS__) || defined(SAVE_LINEAR_TEST)
#ifdef __3DS__
static uintptr_t current_thread(void){return (uintptr_t)threadGetCurrent();}   /* NULL on the main thread */
#else
#include <pthread.h>
static uintptr_t current_thread(void){return (uintptr_t)pthread_self();}
#endif
enum{STATE_LINEAR_BUFFERS=4};
static void *state_linear[STATE_LINEAR_BUFFERS] BB_LATE_BSS;
static const char linear_note[] BB_LATE_CONST="state buffer in linear memory";
static uintptr_t state_op_thread BB_LATE_BSS;
static BB_MENU_CODE void *state_buffer_alloc(size_t n)
{
 void *p=malloc(n);
 if(p || current_thread()!=__atomic_load_n(&state_op_thread,__ATOMIC_ACQUIRE))return p;
 for(unsigned i=0;i<STATE_LINEAR_BUFFERS;i++)
  if(!__atomic_load_n(&state_linear[i],__ATOMIC_ACQUIRE)){
   p=linearAlloc(n);
   if(p){__atomic_store_n(&state_linear[i],p,__ATOMIC_RELEASE);bb_writer_log(linear_note);}
   break;
  }
 return p;
}
static BB_MENU_CODE void state_buffer_release(void *p)
{
 for(unsigned i=0;p && i<STATE_LINEAR_BUFFERS;i++)
  if(__atomic_load_n(&state_linear[i],__ATOMIC_ACQUIRE)==p){__atomic_store_n(&state_linear[i],NULL,__ATOMIC_RELEASE);linearFree(p);return;}
 free(p);
}
static void state_buffers(bool on)
{
 if(on)__atomic_store_n(&state_op_thread,current_thread(),__ATOMIC_RELEASE);
 safe_set_buffers(on?state_buffer_alloc:NULL,on?state_buffer_release:NULL);
}
#else
static void *state_buffer_alloc(size_t n){return malloc(n);}
static void state_buffer_release(void *p){free(p);}
static void state_buffers(bool on){(void)on;}
#endif
static BB_MENU_CODE bool load_matches_expected(const char *path,const state_header *h,const safe_info_t *info,const bb_slot_token *expected)
{
 if(!expected)return true;
 if(expected->kind==BB_SLOT_TOKEN_NONE)return false;
 if(h && !info->weak)return expected->kind==BB_SLOT_TOKEN_VALID && info->from==expected->source && h->crc==expected->crc && h->version==expected->version && h->bytes==expected->bytes;
 if(info->outcome==SAFE_UNREADABLE || info->outcome==SAFE_NO_MEMORY)return true;
 if(expected->kind!=BB_SLOT_TOKEN_RAW || info->outcome!=SAFE_DAMAGED)return false;
 unsigned present;char p[SAFE_PATH_CAP];
 if(safe_candidates(path,&present)!=SAFE_NAME_PRESENT || !present)return false;
 safe_source_t first=(safe_source_t)__builtin_ctz(present);
 return safe_candidate_path(p,path,first) && shared_token_matches(p,NULL,0,first,present,expected);
}
static BB_MENU_CODE void state_read_failed(unsigned slot,safe_outcome_t outcome)
{
 if(bb_state_refusal_cancel)bb_state_refusal_cancel(config.system);
 if(slot==BB_SLOT_CONTINUE && (outcome==SAFE_UNREADABLE || outcome==SAFE_NO_MEMORY))bb_save_continue_held=true;
 if(!refuse_initial_state || playing)return;
 if(!stopped)refused(BB_SLOT_CONTINUE);
 if(report_initial_failure)report_initial_failure(slot);
}
static BB_MENU_CODE bool restore_core(const state_header *h,unsigned slot,const void *ram_save,const void *rtc)
{
 bb_state_result result=ops->state_load(h+1,h->bytes-ram_bytes,false);
 if(result==BB_STATE_PARTLY)poisoned=true;
 if(result==BB_STATE_OTHER && state_refusal.text)refused(slot);
 if(rtc && !ops->rtc_set(rtc,rtc_bytes))poisoned=true;
 void *ram;
 if(ram_bytes){if(battery(&ram))battery_pin_image_adopt(ram,ram_save,ram_bytes);else poisoned=true;}
 return result==BB_STATE_OK && !poisoned;
}
static BB_MENU_CODE bool continue_load_result(unsigned slot,bool ok,safe_outcome_t outcome)
{
 if(slot!=BB_SLOT_CONTINUE)return ok;
 if(ops->protect_continue){
  if(ok)bb_save_continue_held=history_archive_pending(key);
  else if(!stopped)refused(BB_SLOT_CONTINUE);
 }
 if(!ok && (outcome==SAFE_UNREADABLE || outcome==SAFE_NO_MEMORY))bb_save_continue_held=true;
 return ok && (!ops->protect_continue || !bb_save_continue_held);
}
static __attribute__((noinline)) bool state_op(unsigned slot,bool save,const bb_slot_token *expected,bool *stale,bool *undo_saved,const char *older)
{
 if(stale)*stale=false;
 char path[512];if(poisoned || stopped || !slot_path(slot,path,sizeof(path)))return false;
 if(older)strcpy(path,older);
 if(save && bb_slot_card((int)slot)>=0){
  postcard_result pr=archive_slot(slot,false,expected);
  if(pr==POSTCARD_STALE){if(stale)*stale=true;return false;}
  if(pr!=POSTCARD_KEPT && pr!=POSTCARD_MISSING){notice(UI_PC_SAVE_FAILED);return false;}
 }
 if(save && slot==BB_SLOT_CONTINUE)return continue_now();   /* the one writer of Continue points */
#ifdef BB_PICTURE_LOSS_KEEP
 picture_unsaved=false;
#endif
 state_refusal.text=state_refusal.brief=NULL;
 if(!save && slot==BB_SLOT_CONTINUE && pause_busy()){bb_save_pause_put();bb_save_settle();}
 safe_format_t fmt=state_format();safe_info_t info={0};
 state_header *h=save?state_buffer_alloc(fmt.size):battery_pin_state_file(path,&fmt,older?ONLY_CURRENT:0,&info);
 if(!save && !load_matches_expected(path,h,&info,expected)){
  state_buffer_release(h);if(stale)*stale=true;return false;
 }
 bool ok=h!=NULL;
 const bool postcard_start=BB_CARD_POSTCARD_READ();
 if(save && ok){
  size_t len=0;void *ram=NULL;
  ok=ops->state_save(h+1,core_bytes,&len) && len==core_bytes && (!ram_bytes || battery(&ram));
  if(ok){
   if(ram_bytes)battery_pin_image_copy((unsigned char *)(h+1)+core_bytes,ram,ram_bytes);
   state_seal(h);
   ok=safe_write(path,&fmt,h,slot!=BB_SLOT_QUICK && slot!=BB_SLOT_UNDO);
   if(ok){
    if(slot==BB_SLOT_QUICK)history_budget_invalidate();
    if(bb_slot_card((int)slot)>=0)numbered_saved(path,slot);
    uint32_t now=(uint32_t)time(NULL);bb_save_time_write(path,h->crc,now);
    if(slot!=BB_SLOT_QUICK)thumb_write(path,h->crc,now);
   }
  }
 }else if(!save){
  /* Flush before touching the core. Read the authoritative committed battery;
   * restore it after success AND partial failure, reacquiring relocated RAM. */
  ok=ok && !info.weak && payload_valid(h,info.bytes);
  const char *brief=NULL,*why=ok && bb_state_refusal?bb_state_refusal(config.system,h+1,h->bytes-ram_bytes,&brief):NULL;
#ifdef BB_STATE_PREFLIGHT
  __attribute__((weak)) extern const char *bb_state_session_refusal(const bb_system_t *,const void *,size_t,const char **);
  if(ok && !why && bb_state_session_refusal)why=bb_state_session_refusal(config.system,h+1,h->bytes-ram_bytes,&brief);
#endif
  if(why){ok=false;bb_save_refuse(why,brief);refused(slot);}
  else {
   bb_save_pause_over();
   if(undo_saved)*undo_saved=state_op(BB_SLOT_UNDO,true,NULL,NULL,NULL,NULL);
  }
  ok=ok && (postcard_start || bb_save_flush());
  safe_format_t bf=battery_format();safe_info_t bi;
  void *ram_save=ok && ram_bytes?(postcard_start?pending:safe_load(battery_path,&bf,ONLY_CURRENT,&bi)):NULL;
  if(postcard_start && ram_save){void *ram;ok=battery(&ram);if(ok)memcpy(ram_save,ram,ram_bytes);}
  void *rtc=ok && rtc_bytes?malloc(rtc_bytes):NULL;
  if(ok && ((ram_bytes && !ram_save) || (rtc_bytes && !rtc)))ok=false;
  if(ok && rtc_bytes && !ops->rtc_get(rtc,rtc_bytes))ok=false;
  if(ok && undo_saved && *undo_saved && bb_slot_card((int)slot)>=0){
   char undo[512];
   if(pause_busy())bb_save_settle();
   if(slot_path(BB_SLOT_UNDO,undo,sizeof undo))
    history_keep_current(key,undo,".state10",bb_save_time(undo,state_magic()),NULL,HIST_LOAD);
  }
  if(ok)ok=restore_core(h,slot,ram_save,rtc);
  free(rtc);if(!postcard_start)state_buffer_release(ram_save);
  if(older){if(ok)bb_save_continue_hold(false);}
  else if(continue_load_result(slot,ok,info.outcome) && info.from!=SAFE_CURRENT && !postcard_start){
   fmt.size=info.bytes;
   safe_repair(path,&fmt,h,info.from);
  }
  if(!ok && !older)state_read_failed(slot,info.outcome);
 }
 state_buffer_release(h);
 if(postcard_start)ok=ok && archive_continue(true,HIST_START);
 if(!save && ok && config.restored){config.restored();audio_boost_sync();}
 if(postcard_start)return ok;
 int card=bb_slot_card((int)slot);char said[96];
 if(poisoned)notice("Postcard load failed. Restart the game to continue.");
 else if(!save){
  /* the pause card wraps the whole reason; the game screen has one line */
  bool one_line=state_refusal.brief && !(bb_pause_active && bb_pause_active());
  if(!ok && !stopped)notice(state_refusal.text?one_line?state_refusal.brief:state_refusal.text:ui_term(UI_TERM_LOAD_FAILED));
  else if(card>=0){snprintf(said,sizeof(said),ui_term(info.from==SAFE_CURRENT?UI_TERM_LOADED:UI_TERM_LOADED_BACKUP),bb_slot_shown(card));notice(said);}
 }
 else if(!ok)notice(ui_term(UI_TERM_SAVE_FAILED));
 else if(card>=0){snprintf(said,sizeof(said),ui_term(UI_TERM_SAVED),bb_slot_shown(card));notice(said);}
#ifdef BB_PICTURE_LOSS_KEEP
 if(save && ok && picture_unsaved)notice(BB_NOTICE_NO_PICTURE);   /* after the saved line, so it is the one left up */
#endif
 return ok;
}
BB_MENU_CODE bool bb_save_state(unsigned slot,bool save)
{
#if defined(__3DS__) || defined(BB_CARD_POSTCARD_TEST)
 bool restored;
 if(!save && !playing && slot==BB_SLOT_CONTINUE && bb_card_postcards_start(state_base,&restored)) {
  if(!restored)refused(BB_SLOT_CONTINUE);
  return restored;
 }
#endif
 return bb_save_state_expected(slot,save,NULL,NULL,NULL);
}
BB_MENU_CODE bool bb_save_state_expected(unsigned slot,bool save,const bb_slot_token *expected,bool *stale,bool *undo_saved)
{state_buffers(true);bool ok=state_op(slot,save,expected,stale,undo_saved,NULL);state_buffers(false);return ok;}
bool bb_save_session_settled(void){return !live && !ending && !bb_save_final_failed();}
/* The final ticket keeps this session reserved through retry, including
 * after ops is released. Use only the archived header and the stable key. */
static BB_MENU_CODE hist_kind_t previous_cause(const char *bak,time_t *when)
{
 bb_point_stamp stamp=history_backup_stamp(bak,bb_point_time);
 *when=stamp.saved;
 return point_cause(stamp);
}
static BB_MENU_CODE bool cartridge_probe(hist_entry_t *e,bool previous,bool verify)
{
 if(verify){
  safe_format_t fmt=state_format();
  if(previous)e->when=bb_save_time(e->path,state_magic());
  return safe_check_state_copy(e->path,&fmt)==SAFE_LOADED;
 }
 bb_point_reader reader=point_reader();
 return history_probe_cart(e,previous,&reader);
}
static BB_MENU_CODE bool load_older(const char *path)
{
 state_buffers(true);
 bool ok=state_op(BB_SLOT_CONTINUE,false,NULL,NULL,NULL,path);
 state_buffers(false);
 return ok;
}
BB_MENU_CODE bool bb_save_older(hist_picker pick)
{
 char path[512];hist_entry_t one;
 if(!live || playing || poisoned || stopped || !bb_save_continue_held ||
    !slot_path(BB_SLOT_CONTINUE,path,sizeof path))return false;
 bool ok=history_choose(key,path,".state10",cartridge_probe,pick,&one);
 if(!pick || !ok)return ok;
 return load_older(one.path);
}
#if defined(__3DS__) || defined(BB_BACKUP_RESTORE_TEST)
BB_MENU_CODE bool bb_save_restore_backup(bool game,const hist_entry_t *choice)
{
 char path[512];
 if(!live || !playing || poisoned || stopped || bb_save_continue_held ||
    !slot_path(BB_SLOT_CONTINUE,path,sizeof path))return false;
 bb_save_pause_put();bb_save_settle();
 /* The restore overlay keeps the Continue file, not the live core. */
 if(!game && bb_save_pause_outcome()!=BB_PAUSE_POINT_SAVED){notice(UI_CONTINUE_NOT_SAVED);return false;}
 backup_request request={.group=key,.current=path,.probe=cartridge_probe};
 restore_job job={.request=&request,.choice=choice,.game=game,.battery=battery_path,.size=ram_bytes};
 if(game && !battery(&job.ram))job.ram=NULL;
 if(!backup_run(&job,notice))return false;
 if(!game)return load_older(choice->path);
 memcpy(pending,job.ram,ram_bytes);
 durable_crc=crc32(0,job.ram,ram_bytes);
 bb_pause_reset();
 if(config.restored){config.restored();audio_boost_sync();}
 return true;
}
#endif
static BB_MENU_CODE bool archive_previous(const char *bak)
{return history_retire_cart(key,bak,bb_point_time);}
#include "backup_cart.inc"
#include "continue_writer.inc"
#ifdef __3DS__
static const char numbered_write_timing[] BB_MENU_TEXT_CONST="save: postcard preserve %llu ms, verified write and sidecars %llu ms\n";
static const char numbered_capture_timing[] BB_MENU_CONST="save: postcard capture and picture %llu ms\n";
#endif
static BB_MENU_CODE void numbered_write(void *data)
{
 bb_numbered_save *save=data;
 state_job *snapshot=save->snapshot;
 int ticket=snapshot->ticket;
#ifdef __3DS__
 u64 started=osGetTime();
#endif
 postcard_result pr=prepare_numbered(save->slot,snapshot->path,false,save->check_expected?&save->expected:NULL);
 if(pr==POSTCARD_STALE){save->stale=true;bb_final_drop(ticket);return;}
 if(pr!=POSTCARD_KEPT && pr!=POSTCARD_MISSING){bb_final_drop(ticket);return;}
#ifdef __3DS__
 u64 preserved=osGetTime();
#endif
 save->saved=bb_final_write(ticket);
#ifdef __3DS__
 {extern void log_printf(const char *,...);log_printf(numbered_write_timing,preserved-started,osGetTime()-preserved);}
#endif
 // The request keeps the outcome until the main thread can report it.
 if(!save->saved)bb_final_drop(ticket);
}
static BB_MENU_CODE bool numbered_start(bb_numbered_save *save,unsigned slot,uint16_t *preview,const bb_slot_token *expected,bool *stale)
{
 if(stale)*stale=false;
 if(!live || poisoned || stopped || bb_slot_card((int)slot)<0)return false;
 if(expected && expected->kind==BB_SLOT_TOKEN_NONE){if(stale)*stale=true;return false;}
#ifdef __3DS__
 u64 started=osGetTime();
#endif
 state_job *snapshot=state_take(slot,true);
 if(!snapshot)return false;
 if(!bb_later_reserve()){bb_final_drop(snapshot->ticket);return false;}
 *save=(bb_numbered_save){.task={.fn=numbered_write,.arg=save,.state=BB_LATER_QUEUED},.snapshot=snapshot,.slot=slot,.check_expected=expected!=NULL};
 if(expected)save->expected=*expected;
#ifdef BB_PICTURE_LOSS_KEEP
 save->picture_lost=PICTURE_LOST(snapshot);
#endif
 save->info.used=true;save->info.saved=snapshot->now;
 if(snapshot->thumb){
  const thumb_header *picture=snapshot->thumb;
  save->info.played=picture->played;save->info.w=picture->w;save->info.h=picture->h;
  if(preview)memcpy(preview,picture+1,(size_t)picture->w*picture->h*2);
 }
#ifdef __3DS__
 {extern void log_printf(const char *,...);log_printf(numbered_capture_timing,osGetTime()-started);}
#endif
 bb_later_submit(BB_JOB_POSTCARD,&save->task);
 return true;
}
BB_MENU_CODE bool bb_save_numbered_start(bb_numbered_save *save,unsigned slot,uint16_t *preview){return numbered_start(save,slot,preview,NULL,NULL);}
BB_MENU_CODE bool bb_save_numbered_start_expected(bb_numbered_save *save,unsigned slot,uint16_t *preview,const bb_slot_token *expected,bool *stale){return numbered_start(save,slot,preview,expected,stale);}
static BB_MENU_CODE void numbered_delete(void *data)
{
 bb_numbered_delete *del=data;char path[512];
 if(bb_slot_card((int)del->slot)<0 || !slot_path(del->slot,path,sizeof(path))){del->missing=true;return;}
 postcard_result pr=prepare_numbered(del->slot,path,true,del->check_expected?&del->expected:NULL);
 del->deleted=pr==POSTCARD_KEPT;del->stale=pr==POSTCARD_STALE;del->missing=pr==POSTCARD_MISSING;del->failed=!del->deleted && !del->stale && !del->missing;
}
BB_MENU_CODE bool bb_save_delete_start_expected(bb_numbered_delete *del,unsigned slot,const bb_slot_token *expected,bool *stale)
{
 if(stale)*stale=false;
 if(!live || poisoned || bb_slot_card((int)slot)<0)return false;
 if(expected && expected->kind==BB_SLOT_TOKEN_NONE){if(stale)*stale=true;return false;}
 if(!bb_later_reserve())return false;
 *del=(bb_numbered_delete){.task={.fn=numbered_delete,.arg=del,.state=BB_LATER_QUEUED},.slot=slot,.check_expected=expected!=NULL};
 if(expected)del->expected=*expected;
 bb_later_submit(BB_JOB_POSTCARD_DELETE,&del->task);return true;
}
/* One pause write can run and a newer point can wait. The final writer publishes in order.
 * A fresh point already covers HOME, sleep and exit. A held Continue cannot be replaced. */
static struct {bb_later_task task;state_job *job;} pause_cell[2];
static state_job *pause_taken;
static void pause_write(void *arg)
{
 state_job *j=arg;
#ifndef SAVE_WRITER_TEST
 u64 t0=osGetTime();
#endif
 bb_writer_log("Continue point from the pause: writing (the card is up)");
 bool ok=bb_final_write(j->ticket);   /* j is freed once written; a failed one is kept for the retry */
#ifndef SAVE_WRITER_TEST
 {extern void log_printf(const char *,...);log_printf("save: Continue point from the pause %s in %llu ms\n",ok?"written":"NOT written, kept to try again",osGetTime()-t0);}
#else
 (void)ok;
#endif
}
/* the waiting one (not started), claimed back and let go: a newer one replaces it */
static void pause_drop_waiting(void)
{
 for(unsigned i=0;i<2;i++){
  int q=BB_LATER_QUEUED;
  if(!__atomic_compare_exchange_n(&pause_cell[i].task.state,&q,BB_LATER_READING,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))continue;
  bb_final_drop(pause_cell[i].job->ticket);pause_cell[i].job=NULL;
  __atomic_store_n(&pause_cell[i].task.state,BB_LATER_DONE,__ATOMIC_RELEASE);
 }
}
static bool pause_busy(void)
{
 for(unsigned i=0;i<2;i++){int st=__atomic_load_n(&pause_cell[i].task.state,__ATOMIC_ACQUIRE);if(st==BB_LATER_QUEUED || st==BB_LATER_READING)return true;}
 return false;
}
#include "continue_timer.inc"
BB_SAVE_FRAME bool bb_save_failed(void)
{
 bool failed=writer && save_writer_failed(writer);
#ifndef SAVE_WRITER_TEST
 bb_save_timer_tick(osGetTime(),!input_keys_held());
#endif
 return failed;
}

bool bb_save_pause_take(void)
{
 if(!live || (poisoned | bb_save_continue_held))return false;
 bb_save_pause_put();   /* never two taken: the older goes first */
 state_job *j=state_take(BB_SLOT_CONTINUE,true);
 cont_fresh=j!=NULL;
 if(!j){bb_writer_log("Continue point from the pause: capture failed");return false;}
 point_kind[j->ticket]=POINT_PAUSE;pause_taken=j;return true;
}
static BB_MENU_CODE bb_pause_point published_pause_point(const char *path)
{
 switch(bb_final_status(path,NULL)){
 case BB_FINAL_QUEUED:return BB_PAUSE_POINT_PENDING;
 case BB_FINAL_WRITTEN:return BB_PAUSE_POINT_SAVED;
 default:return BB_PAUSE_POINT_FAILED;
 }
}
bb_pause_point bb_save_pause_outcome(void)
{
 if(bb_save_continue_held)return BB_PAUSE_POINT_NONE;
 char path[512];
 if(!cont_fresh || !slot_path(BB_SLOT_CONTINUE,path,sizeof(path)))return BB_PAUSE_POINT_FAILED;
 return published_pause_point(path);
}
void bb_save_pause_put(void)
{
 state_job *j=pause_taken;
 if(!j)return;
 pause_taken=NULL;
 pause_drop_waiting();
 /* the cell not writing now (one writes at most: one later thread; the waiting one was let go above) */
 int st=__atomic_load_n(&pause_cell[0].task.state,__ATOMIC_ACQUIRE);
 unsigned i=st==BB_LATER_QUEUED || st==BB_LATER_READING;
 bb_later_finish(&pause_cell[i].task);   /* free already: returns at once */
 pause_cell[i].job=j;pause_cell[i].task.fn=pause_write;pause_cell[i].task.arg=j;
 bb_later_do(BB_JOB_PAUSE,&pause_cell[i].task);
}
void bb_save_pause_over(void){cont_fresh=false;}
void bb_save_continue_hold(bool hold){bb_save_continue_held=hold;}
BB_MENU_CODE void bb_save_continue_answered(void)
{
 if(!ops || !ops->protect_continue)bb_save_continue_hold(false);
}
static BB_MENU_CODE bool archive_continue(bool keep_live,hist_kind_t kind)
{
 char path[512];
 bb_save_continue_held=true;
 if(!slot_path(BB_SLOT_CONTINUE,path,sizeof(path)))return false;
 safe_format_t fmt=state_format();
 bb_save_continue_held=!postcard_archive_continue(path,key,state_magic(),bb_save_time,previous_cause,kind,
                                                  keep_live?&fmt:NULL,&postcard_meta);
 if(!keep_live && kind==HIST_START)bb_writer_log(bb_save_continue_held?"Start over NOT done: the old Continue point could not be moved (kept)":
                                             "Start over: the old Continue point is in the backups");
 return !bb_save_continue_held;
}
BB_MENU_CODE bool bb_save_retire_continue(hist_kind_t kind)
{
 bb_save_settle();
 return archive_continue(false,kind);
}
bool bb_save_continue_aside(void){return bb_save_retire_continue(HIST_START);}
/* A game's end: capture now, publish a deferred Continue after the final battery write. */
BB_MENU_CODE bool bb_save_state_end(unsigned slot,bool defer)
{
 if(!live || poisoned || stopped)return false;
 if(slot==BB_SLOT_CONTINUE && (bb_save_continue_held | cont_fresh)){   /* none to make, or the pause's is the game now */
  if(cont_fresh){
   if(defer && pause_taken){pause_drop_waiting();quit_state_take(pause_taken);pause_taken=NULL;}
   if(defer)ending=true;
   bb_save_pause_put();
  }
  return true;
 }
 if(defer)ending=true;
 state_job *j=state_take(slot,false);
 if(!j){bb_final_capture_failed();return false;}   /* an older pause's waiting point still lands */
 if(slot==BB_SLOT_CONTINUE){
  pause_drop_waiting();
  if(defer){quit_state_take(j);return true;}
 }
 if(defer){bb_later(BB_JOB_STATE,state_job_run,j);return true;}
 return bb_final_write(j->ticket);   /* behind a write under way, never under a newer one */
}
static BB_MENU_CODE bool publish_continue(unsigned cause)
{
 state_job *j=state_take(BB_SLOT_CONTINUE,false);
 if(!j){bb_final_capture_failed();return false;}   /* an older pause's waiting point still lands */
 point_kind[j->ticket]=cause;
 pause_drop_waiting();   /* an older pause's, not started: this one replaces it */
 return bb_final_write(j->ticket);   /* behind a write under way; a failed one is kept for the retry */
}
static __attribute__((noinline)) bool continue_now(void) {return !bb_save_continue_held && publish_continue(POINT_EXIT);}
static BB_MENU_CODE bool checkpoint_continue(bool ok)
{
 if(bb_save_continue_held)return ok;
 if(cont_fresh){bb_save_pause_put();bb_save_settle();return ok;}
 bool made=ok && publish_continue(event_kind?event_kind:POINT_EXIT);
 if(made && pause_scope)cont_fresh=pause_scope_point=true;   /* the waiting pause's point: a second HOME and the pause write none */
 return made;
}
unsigned bbp_first_folder_pending(void) __attribute__((weak));   /* app/services/bb_first_folder.c */
/* HOME, sleep or Close while a first Play's folder is made: no checkpoint in the system's hook (it would wait there for
 * the folder); the game keeps it in memory, and the game's end writes it behind the folder (bb_save_end). */
bool bb_save_checkpoint(bool make_continue)
{if(bbp_first_folder_pending && bbp_first_folder_pending())return true;bool ok=bb_save_flush();if(make_continue)ok=checkpoint_continue(ok);event_kind=0;return ok;}
static int final_failed;   /* A failed final battery keeps its snapshot and unpublished Continue. */
static BB_MENU_CODE void quit_state_finish(bool battery_written)
{
 state_job *j=quit_state;
 quit_state=NULL;
 if(!j)return;
 if(battery_written)state_job_run(j);
 else if(captured)bb_final_defer_failed(j->ticket);
 else bb_final_drop(j->ticket);
}
static void session_free(void)
{
 free(pending);free(saved_rtc);pending=saved_rtc=NULL;thumb=NULL;ops=NULL;
 __atomic_store_n(&final_failed,0,__ATOMIC_RELEASE);
}
void bbp_session_saves_done(void) __attribute__((weak));   /* the owner-state module (game folder builds) */
static __attribute__((noinline, section(".bb_menu.text.sd_end_job"))) void end_job(void *unused)
{
 (void)unused;
 bool ok=(writer?save_writer_flush(writer):sync_ok) && captured;   /* the writer's result, or the synchronous one */
 save_writer_stop(writer);writer=NULL;
 ending=false;
 quit_state_finish(ok);
 if(ok){if(bbp_session_saves_done)bbp_session_saves_done();session_free();}   /* written: the session's reservation ends */
 else __atomic_store_n(&final_failed,1,__ATOMIC_RELEASE);   /* kept for bb_save_final_retry */
 bb_writer_log(ok?"battery written (after the game)":"battery NOT written (after the game): kept to try again");
}
bool bb_save_final_failed(void){return __atomic_load_n(&final_failed,__ATOMIC_ACQUIRE)!=0 || bb_final_failed();}
bool bb_save_final_uncaptured(void)
{return bb_final_uncaptured() || (__atomic_load_n(&final_failed,__ATOMIC_ACQUIRE) && !captured);}
void bb_save_final_acknowledge(void)
{
 bb_save_settle();
 bb_final_acknowledge();
 if(__atomic_load_n(&final_failed,__ATOMIC_ACQUIRE) && !captured)session_free();
 BB_SLOTS_DRAINED();
}
static BB_MENU_CODE bool retry_final(void)
{
 if(__atomic_load_n(&final_failed,__ATOMIC_ACQUIRE)){
  bool ok=captured && persist(pending);
  bb_writer_log(ok?"battery written on a new try":"battery still NOT written");
  if(!ok)return false;
  BB_SLOTS_SESSION_RELEASE();session_free();
 }
 bool ok=bb_final_retry();if(ok){bb_later_continue_changed();bb_after_game_reveal();}return ok;   // the retained point is written: Home asks again, and a move that waited for it is queued again
}
bool bb_save_final_retry(void){bb_save_settle();bool ok=retry_final();BB_SLOTS_DRAINED();return ok;}
static void retry_final_job(void *unused){(void)unused;retry_final();}
bool bb_save_final_retry_async(void){return bb_later_retry(retry_final_job);}
void bb_save_final_discard(void)
{
 bb_save_settle();
 if(!bb_save_final_failed())return;
 bb_final_discard();
 bb_writer_log("unwritten progress discarded at the player's request");
 BB_SLOTS_SESSION_RELEASE();session_free();bb_save_collect();
}
/* On suspend a stalled worker keeps its files and resumes with the process. */
void bb_save_barrier(void)
{
 if(!bb_save_settle_timeout(3000000000ULL))bb_writer_log("suspended: save writer still running");
}
#ifndef SAVE_WRITER_TEST
#include "bottom_dim.h"
static aptHookCookie apt_cookie;
static void apt_barrier(APT_HookType hook,void *unused)
{
 (void)unused;
 bottom_dim_resume_for(hook==APTHOOK_ONSUSPEND ? BD_SUSPEND :
                       hook==APTHOOK_ONSLEEP ? BD_SLEEP :
                       hook==APTHOOK_ONEXIT ? BD_EXIT : BD_RESUME);
 if(hook==APTHOOK_ONSUSPEND || hook==APTHOOK_ONSLEEP)bb_save_barrier();
}
void bb_save_apt_init(void){aptHook(&apt_cookie,apt_barrier,NULL);}
#endif
bool bb_save_end(bool make_continue)
{
 if(!live)return true;   /* not this game's session (its begin was refused), or ended */
#ifndef SAVE_WRITER_TEST
 if(playing)aptUnhook(&cause_cookie);
#endif
 bb_save_pause_put();   /* a pause's Continue point not handed on yet (left before the card's first frame) */
 /* A first Play's folder still being made (bb_first_folder.h): the pause's Quit waited for it behind its card; a close
  * or a stopped game waits here (the close watch), so the session never ends while its folder is made. */
 if(bbp_first_folder_pending && bbp_first_folder_pending())bb_save_settle();
 if(ending && !make_continue && !poisoned && !stopped){   /* the snapshot now, the card and the session's end after the menu is back */
  bool ok=bb_save_queue();
  live=false;thumb=NULL;
  bb_later(BB_JOB_SESSION_END,end_job,NULL);
  return ok;
 }
 if(poisoned || stopped){
  quit_state_take(NULL);   /* the restore was invalid or the launch was refused */
  save_writer_stop(writer);writer=NULL;live=ending=false;session_free();return stopped;
 }
 /* Publish Continue after the battery write. A failed battery keeps its snapshot unpaired. */
 bool ok=bb_save_queue();
 if(make_continue){
  if(writer)ok=save_writer_flush(writer) && ok;
  if(ok)ok=bb_save_state_end(BB_SLOT_CONTINUE,false);
 }
 live=false;thumb=NULL;
 if(ending){bb_later(BB_JOB_SESSION_END,end_job,NULL);return ok;}
 end_job(NULL);   /* identical retention/outcome path, including synchronous fallback */
 return ok && !bb_save_final_failed();
}
#if BB_PROGRESS_PATHS
static bool battery_backup(hist_entry_t *e,bool *unproven,uint32_t *pin)
{return battery_seal_backup(key,battery_path,ram_bytes,e,unproven,pin);}
#define BACKUP_OF(e) battery_backup(&e,&d.unproven,&pin)
#define PINNED(copy) ((uint32_t)crc32(0,copy,(uInt)ram_bytes)==pin)
#else
/* The newest backup of this game's battery (the ring keeps one before each overwrite). */
static bool battery_backup(hist_entry_t *e)
{
 enum {MAX=64};
 hist_entry_t *list=malloc(MAX*sizeof(*list));
 int n=list?history_list(key,false,list,MAX):0;bool found=false;
 for(int i=0;i<n && !found;i++)
  if(!strcmp(list[i].ext,".sav") && list[i].size==(long)ram_bytes){*e=list[i];found=true;}
 free(list);
 return found;
}
#define BACKUP_OF(e) ((void)pin,battery_backup(&e))
#define PINNED(copy) true
#endif
/* why the damaged-save question could not be carried out (empty: the player went back) */
static char damage_error[160];
/* A smaller, cartridge-native battery file may come from another emulator. The player decides. */
static bool foreign_size(size_t *n)
{
 struct stat st;
 if(!ops->battery_native || stat(battery_path,&st) || st.st_size<=0 || (unsigned long long)st.st_size>=ram_bytes ||
  !ops->battery_native((size_t)st.st_size))return false;
 *n=(size_t)st.st_size;return true;
}
/* Backups holds these n bytes exactly (read back from the SD card). */
static bool in_backups(const unsigned char *p,size_t n)
{
 enum {MAX=64};
 hist_entry_t *list=malloc(MAX*sizeof(*list));
 int count=list?history_list(key,false,list,MAX):0;bool found=false;
 for(int i=0;i<count && !found;i++){
  if(strcmp(list[i].ext,".sav") || list[i].size!=(long)n)continue;
  found=safe_verify(list[i].path,p,n);
 }
 free(list);
 return found;
}
/* "Use it" for such a file: the original goes into Backups byte for byte first; only then is the
 * copy padded with battery_fill written, read back and put in place (safe_restore; the short file
 * is set aside as .bad). A cut before the Backups copy leaves the question; after it, the
 * original is in Backups whatever happens next. */
static bool use_foreign(void *ram,size_t n)
{
 unsigned char *p=malloc(ram_bytes);
 bool ok=p && safe_read_exact(battery_path,p,n)==SAFE_NAME_PRESENT;
 ok=ok && (in_backups(p,n) || (history_add(key,HIST_SAVE,".sav",p,n) && in_backups(p,n)));
 if(ok){
  memset(p+n,ops->battery_fill,ram_bytes-n);safe_format_t fmt=battery_format();
  ok=safe_restore(battery_path,&fmt,p,NULL,NULL);
 }
 if(ok){memcpy(ram,p,ram_bytes);durable=true;}
 free(p);
 {char line[96];snprintf(line,sizeof(line),"%zu-byte battery %s",n,ok?"used, padded (original in Backups)":"NOT used");bb_writer_log(line);}
 if(!ok)snprintf(damage_error,sizeof(damage_error),"%s","The game save could not be used. Check the SD card.");
 return ok;
}
/* A damaged battery (or clock) file with no good copy: the shell asks before the game
 * runs. Put the newest backup back, or start empty; either way the damaged file is set aside
 * first. A battery file of a size another emulator writes for this cartridge adds "Use it"
 * (use_foreign); nothing is ever converted without that answer. Without a question
 * (bb_save_on_damage unset) nothing changes and the game does not start.
 * false: the player went back (damage_error empty) or it could not be done (damage_error set). */
static int (*damage_ask)(const bb_save_damage *);
void bb_save_on_damage(int (*ask)(const bb_save_damage *)){damage_ask=ask;}
static bool damaged_choice(const char *path,bool clock,void *ram)
{
 if(!damage_ask){snprintf(damage_error,sizeof(damage_error),"%s","The game save is damaged. Keep the file and check the SD card.");return false;}
 bb_save_damage d={.clock=clock};hist_entry_t e;size_t n=0;uint32_t pin=0;
 d.backup=!clock && BACKUP_OF(e);
 if(d.backup)d.when=e.when;
 d.foreign=!clock && foreign_size(&n);
 int answer=damage_ask(&d);
 if(answer==BB_DAMAGE_BACK || (answer==BB_DAMAGE_USE && !d.foreign) || (answer==BB_DAMAGE_RESTORE && !d.backup))return false;
 if(answer==BB_DAMAGE_USE){
  if(!use_foreign(ram,n))return false;
  notice("Using that save. The original is in Backups.");
  return true;
 }
 if(answer==BB_DAMAGE_RESTORE && d.backup){
  /* written and read back before the damaged file goes (safe_restore): a cut leaves the question
   * or the restored save, never a blank start; "put back" only once it is the save */
  safe_format_t fmt=battery_format();void *copy=safe_load(e.path,&fmt,0,NULL);
  bool read=copy && PINNED(copy),ok=read && safe_restore(battery_path,&fmt,copy,NULL,NULL);
#if BB_PROGRESS_PATHS
  if(ok)ok=battery_seal_write(battery_path,copy,ram_bytes,copy,ram_bytes);
#endif
  if(ok){memcpy(ram,copy,ram_bytes);durable=true;}
  safe_release(copy);
  if(!ok){snprintf(damage_error,sizeof(damage_error),"%s",read?"The backup could not be put back. Check the SD card.":"The backup could not be read. Check the SD card.");return false;}
  bb_writer_log("damaged battery: the newest backup put back");
  notice("Game save put back from Backups.");
  return true;
 }
 if(!safe_set_aside(path)){snprintf(damage_error,sizeof(damage_error),"%s","The damaged save could not be set aside. Check the SD card.");return false;}
 bb_writer_log(clock?"damaged clock: starts over":"damaged battery: started empty");
 notice(clock?"The game clock starts over.":"Started with an empty game save.");
 return true;
}
/* No copy of a battery/clock file came back (safe_load's outcome): only "no such file" starts
 * empty; a damaged one asks the player; a file the SD card could not read (or no memory) stops
 * the game before anything can be written over it. */
typedef enum {START_EMPTY,START_FAIL,START_DECLINED} start_t;
static __attribute__((section(".bb_menu.text.sd_start_without"))) start_t start_without(const char *path,bool clock,void *ram,safe_outcome_t outcome)
{
 switch(outcome){
 case SAFE_ABSENT:return START_EMPTY;
 case SAFE_DAMAGED:return damaged_choice(path,clock,ram)?START_EMPTY:damage_error[0]?START_FAIL:START_DECLINED;
 default:
  {char line[96];snprintf(line,sizeof(line),"%s could not be read: not started",clock?"clock":"battery");bb_writer_log(line);}
  return START_FAIL;
 }
}
#if BB_PROGRESS_PATHS
BB_MENU_CODE static bool session_paths(const bb_save_config *saved)
{
 if(!saved->key || !saved->battery_path || !saved->state_base)return false;const bb_shell_ops *shell=saved->system->shell;
 bbp_game game={.system=saved->system->id,.key=saved->key,.history_key=saved->history_key};
 if(shell && shell->progress_folder)game.progress_dir=shell->progress_folder(saved->key);
 bool format=game.progress_dir!=NULL;
 if(!game.progress_dir && bbp_new_state_base(saved->state_base))game.progress_dir=saved->state_base;
 char digest[BB_STATE_OWNER_BYTES*2+1];static const char hex[]="0123456789ABCDEF";
 if(game.progress_dir && saved->verified_owner){
  for(unsigned i=0;i<BB_STATE_OWNER_BYTES;i++)digest[2*i]=hex[saved->verified_owner[i]>>4],digest[2*i+1]=hex[saved->verified_owner[i]&15];
  digest[sizeof digest-1]=0;game.history_key=digest;}
 int group=bbp_backup_key(key,sizeof key,&game);if(group<0 || group>=(int)sizeof key)return false;
 if(!format)return snprintf(battery_path,sizeof battery_path,"%s",saved->battery_path)<(int)sizeof battery_path &&
   snprintf(state_base,sizeof state_base,"%s",saved->state_base)<(int)sizeof state_base;
 int battery=bbp_path(battery_path,sizeof battery_path,BBP_BATTERY,&game,0,NULL),base=bbp_path(state_base,sizeof state_base,BBP_STATE_BASE,&game,0,NULL);
 if(battery<0 || battery>=(int)sizeof battery_path || base<0 || base>=(int)sizeof state_base)return false;
 if(shell && shell->progress_folder)history_session_begin(false,NULL);
 return true;
}
#endif
static __attribute__((noipa)) BB_MENU_CODE bool save_started(int writer_core)
{
 timer=(struct continue_clock){0};
 writer=(ram_bytes || rtc_bytes)?save_writer_start(snapshot_bytes,persist_background,writer_core):NULL;
 live=true;
 bb_save_continue_held=ops->protect_continue && bb_save_continue_present(BB_SLOT_CONTINUE);
 return true;
}
bool bb_save_begin(const bb_save_config *c,char *error,size_t cap)
{
 safe_set_stream_checks(streamed);
#ifdef BB_PICTURE_LOSS_KEEP
 picture_loss=picture_loss_next;picture_loss_next=false;   /* this session's, and no later one inherits it */
#endif
 damage_error[0]=0;
 const char *unready=NULL;
 if(!bb_save_settle_timeout(0) && !(bb_later_first_folders_only && bb_later_first_folders_only()))unready="Still saving. Try again in a moment.";
 else if(bb_save_final_failed())unready="The last game's save is not on the SD card yet. Check the card.";
 if(unready && error && cap)snprintf(error,cap,"%s",unready);
 if(unready)return false;
 if(ops || !c || !c->system || !c->system->save)return false;
 config=*c;ops=c->system->save;durable=rtc_durable=poisoned=stopped=playing=bb_save_continue_held=false;state_refusal.text=state_refusal.brief=NULL;sync_ok=true;cont_fresh=false;
 if(!ops->state_size || !ops->state_save || !ops->state_load)goto fail;
 if(ops->state_owner){
  if(c->verified_owner)memcpy(state_owner,c->verified_owner,sizeof(state_owner));
  else if(!c->key || !ops->state_owner(c->key,state_owner))goto fail;
 }
#if BB_PROGRESS_PATHS
 if(!session_paths(c))goto fail;
#else
 const bbp_game game={.system=c->system->id,.key=c->key,.history_key=c->history_key};
 if(!c->key || !c->battery_path || !c->state_base ||
  bbp_backup_key(key,sizeof(key),&game)>=(int)sizeof(key) ||
  snprintf(battery_path,sizeof(battery_path),"%s",c->battery_path)>=(int)sizeof(battery_path) ||
  snprintf(state_base,sizeof(state_base),"%s",c->state_base)>=(int)sizeof(state_base))goto fail;
#endif
 core_bytes=ops->state_size();ram_bytes=0;void *ram=NULL;
 legacy_core_bytes=ops->legacy_state_size?ops->legacy_state_size():0;
 if(legacy_core_bytes>=core_bytes)legacy_core_bytes=0;
 if(ops->battery)ops->battery(&ram,&ram_bytes);
 rtc_bytes=ops->rtc_size?ops->rtc_size():0;
 if(!core_bytes || core_bytes>32*1024*1024 || ram_bytes>BB_SAVE_MAX_RAM ||
  (ram_bytes && !ram) || rtc_bytes>244 || (rtc_bytes && (!ops->rtc_get || !ops->rtc_set)))goto fail;
 snapshot_bytes=ram_bytes+1+(rtc_bytes?12+rtc_bytes:0);
 pending=calloc(1,snapshot_bytes);saved_rtc=rtc_bytes?malloc(12+rtc_bytes):NULL;
 thumb=c->picture?c->picture_buffer:NULL;   /* NULL: no pictures */
 if(!pending || (rtc_bytes && !saved_rtc))goto fail;
 bool empty=bbp_empty_first_slot(state_base,battery_path);
 if(rtc_bytes && !bbp_rtc_path(rtc_path,sizeof(rtc_path),battery_path))goto fail;
 if(rtc_bytes && !empty){
  safe_format_t fmt=rtc_format();safe_info_t info;void *p=safe_startup_load(rtc_path,&fmt,&info);
  if(p){
   rtc_words v;memcpy(&v,(char *)p+8,rtc_bytes);bool ok=ops->rtc_set(&v,rtc_bytes);
   if(ok){memcpy(saved_rtc,p,fmt.size);rtc_durable=true;if(info.from!=SAFE_CURRENT)safe_repair(rtc_path,&fmt,p,info.from);}
   safe_release(p);if(!ok)goto fail;
  }else switch(start_without(rtc_path,true,NULL,info.outcome)){case START_FAIL:goto fail;case START_DECLINED:goto declined;default:break;}
 }
 if(ram_bytes && !empty){
  safe_format_t fmt=battery_format();safe_info_t info;void *p=safe_startup_load(battery_path,&fmt,&info);
#if BB_PROGRESS_PATHS
  for(unsigned skip=0;p && !battery_seal_matches(battery_path,p,ram_bytes);){
   safe_release(p);skip|=1u<<info.from;p=safe_load(battery_path,&fmt,skip,&info);
   if(!p && info.outcome==SAFE_ABSENT)info.outcome=SAFE_DAMAGED;
  }
  if(!p && info.outcome==SAFE_ABSENT){safe_name_t sealed=battery_seal_present(battery_path);
   if(sealed==SAFE_NAME_PRESENT)info.outcome=SAFE_DAMAGED;else if(sealed!=SAFE_NAME_ABSENT)info.outcome=SAFE_UNREADABLE;}
#endif
  if(p){memcpy(ram,p,ram_bytes);durable=true;if(info.from!=SAFE_CURRENT){safe_repair(battery_path,&fmt,p,info.from);notice("Battery save restored from backup.");}safe_release(p);}
  else switch(start_without(battery_path,false,ram,info.outcome)){case START_FAIL:goto fail;case START_DECLINED:goto declined;default:break;}
  if(durable)history_card_start(key,".sav",ram,ram_bytes);
 }
 if(ram_bytes)durable_crc=battery_pin_crc(0,ram,ram_bytes);
 return save_started(c->writer_core); /* Thread/allocation failure has the proven synchronous fallback. */
fail:
 free(pending);free(saved_rtc);pending=saved_rtc=NULL;thumb=NULL;ops=NULL;
 if(error && cap)snprintf(error,cap,"%s",damage_error[0]?damage_error:"Could not read the save files. Keep them and check the SD card.");
 return false;
declined:   /* the player went back at the damaged-save question: nothing changed, no error */
 free(pending);free(saved_rtc);pending=saved_rtc=NULL;thumb=NULL;ops=NULL;
 if(error && cap)error[0]=0;
 return false;
}
BB_MENU_CODE uint32_t bb_save_durable_crc(void){return __atomic_load_n(&durable_crc,__ATOMIC_ACQUIRE);}   /* for battery_pin.c: a CRC seen here is behind its pin */
#if defined(BB_EXPERIMENTAL_NDS) && BB_EXPERIMENTAL_NDS
/* The DS learns its backup chip from the game's first SPI writes: the battery grows in place (the DS session). */
BB_MENU_CODE bool bb_save_resize_battery(void)
{
 void *ram=NULL;size_t n=0;
 if(!live || poisoned || !ops || !ops->battery)return false;
 if(!ops->battery(&ram,&n))n=0;
 if(n==ram_bytes)return true;
 size_t snap=n+1+(rtc_bytes?12+rtc_bytes:0);
 unsigned char *np=(n>BB_SAVE_MAX_RAM || (n && !ram))?NULL:calloc(1,snap);
 if(!np)return false;
 bool ok=true;if(writer){save_writer_flush(writer);save_writer_stop(writer);writer=NULL;}
 if(ram_bytes && durable){   /* the replaced file goes to the backups first */
  safe_format_t old=battery_format();safe_info_t info;void *prior=safe_load(battery_path,&old,ONLY_CURRENT,&info);
  if(prior){bb_final_read_begin(NULL,NULL);ok=battery_pin_history_add(key,HIST_SAVE,".sav",prior,ram_bytes);bb_final_read_end();safe_release(prior);}
  else ok=info.outcome==SAFE_ABSENT || info.outcome==SAFE_DAMAGED;
 }
 if(ok){free(pending);pending=np;ram_bytes=n;snapshot_bytes=snap;durable=false;durable_crc=0;}else free(np);
 writer=(ram_bytes || rtc_bytes)?save_writer_start(snapshot_bytes,persist_background,config.writer_core):NULL;
 return ok;
}
#endif
