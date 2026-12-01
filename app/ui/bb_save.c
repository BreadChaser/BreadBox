#include "ui_terms.h"
#include "ht_trace.h"
#include "bb_save.h"
#include "ui_words.h"
#include "ui_format.h"
#include "bb_final.h"
#include "breadbox_import.h"
#include "bb_writers.h"
#include "app_policy.h"
#include "safefile.h"
#include "cold_code.h"
#include "save_writer.h"
#include "history.h"
#include "postcard_files.h"
#include "bb_state_disk.h"
#include <stdlib.h>
#include <stddef.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <zlib.h>
#ifdef SAVE_WRITER_TEST
#include "writer_sdk.h"
#else
#include <3ds.h>
#endif
#ifndef BB_LATE_COLD
#define BB_LATE_COLD __attribute__((noinline))
#endif
#ifndef BB_LATE_BSS
#define BB_LATE_BSS
#define BB_LATE_CONST
#endif
#ifdef SAVE_LINEAR_TEST
void *linearAlloc(size_t);
void linearFree(void *);
#endif
/* A session cannot be replaced until the worker has drained and joined. */
static bb_save_config config;
static const bb_save_ops *ops;
static char key[128],battery_path[512],state_base[488],rtc_path[544];
static size_t ram_bytes,core_bytes,rtc_bytes,snapshot_bytes;
static size_t legacy_core_bytes BB_LATE_BSS;
static unsigned char *pending,*saved_rtc;
static bool durable,rtc_durable,poisoned;
/* live: a session this game began (bb_save_begin succeeded) and has not ended. Everything a
 * game calls acts only on its own live session: a game whose begin was refused (a failed
 * final write of the last game is kept) never touches the other game's kept data. */
static bool live;
static bool cont_fresh,cont_hold;   /* the Continue point: see bb_save_pause_take */
/* A load the system refused before touching the game (bb_save_refuse, e.g. a GBA state made with a BIOS this session
 * does not have): why, for the notice, and a one-line form for the game screen. A Continue refused at launch (before
 * the run loop first asked bb_save_runnable) stops the launch: nothing runs and nothing is written. Refused during
 * play, any load only says why and the game goes on. */
static const char *refusal BB_LATE_BSS,*refusal_brief BB_LATE_BSS;
static bool stopped BB_LATE_BSS,playing BB_LATE_BSS;
__attribute__((weak)) void playlog_drop(void);
__attribute__((weak)) bool bb_pause_active(void);
__attribute__((weak)) const char *bb_state_refusal(const bb_system_t *system,const void *core,size_t n,const char **brief);
void bb_save_refuse(const char *why,const char *brief){refusal=why;refusal_brief=brief;}
const char *bb_save_refusal(void){return refusal;}
const char *bb_save_refusal_brief(void){return refusal_brief;}
bool bb_save_stopped(void){return live && stopped;}
bool bb_save_take_stopped(void){bool was=stopped;stopped=false;return was;}
static void refused(unsigned slot)
{
 if(slot!=BB_SLOT_CONTINUE || playing)return;
 stopped=cont_hold=true;if(playlog_drop)playlog_drop();
}
static bool captured;
static bool sync_ok=true;   /* no writer thread: the last synchronous write's result (end_job) */
static uint32_t durable_crc;
static save_writer *writer;
typedef bb_state_header state_header;
static unsigned char state_owner[BB_STATE_OWNER_BYTES];
static const char *state_magic(void){return ops->state_magic?ops->state_magic:"BBSTATE1";}
static const char *rtc_magic(void){return ops->rtc_magic?ops->rtc_magic:"BBRTC001";}
static void notice(const char *s){if(config.notice)config.notice(s);}
static void save_log(const char *what);
static bool battery(void **p)
{
 size_t n=0;*p=NULL;
 return ops && ops->battery && ops->battery(p,&n) && *p && n==ram_bytes;
}
static safe_format_t battery_format(void){return (safe_format_t){.size=ram_bytes};}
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
 if(prior && !history_add_quiet(key,HIST_SAVE,".sav",prior,ram_bytes)){safe_release(prior);return false;}
 safe_release(prior);
 if(!safe_write(battery_path,&fmt,p,true))return false;
 durable_crc=crc;durable=true;return true;
}
static bool persist(const void *snapshot)
{if(!bb_writer_begin())return false;bool ok=persist_body(snapshot);bb_writer_end();return ok;}
void bb_save_invalidate(void){if(live)poisoned=true;}
/* The run loops ask before every frame: after the first yes the game is playing (see refused) */
bool bb_save_runnable(void){bool r=live && !poisoned && !stopped;if(r)playing=true;return r;}
bool bb_save_queue(void)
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
 return sync_ok=persist(pending);
}
/* The game is ending (bb_save_state_end with defer): from then on nothing waits for the card;
 * the battery writer is drained and stopped by the later thread (end_job), which also ends the
 * session. bb_save_settle (any game start, state read, exit) waits for it. */
static bool ending;
bool bb_save_flush(void)
{
 if(stopped)return true;   /* a refused Continue: the game never ran, nothing to write */
 if(ending)return bb_save_queue();   /* on its way: the later thread drains the writer */
 bool ok=bb_save_queue();
 if(writer)ok=save_writer_flush(writer) && ok;
 if(!ok)notice("Not saved. Check the SD card.");
 return ok;
}
bool bb_save_failed(void){return writer && save_writer_failed(writer);}
static bool header_valid(const void *p)
{
 const state_header *h=p;
 return !memcmp(h->magic,state_magic(),8) && h->version==(ops->state_owner?2u:1u) &&
  (h->bytes==core_bytes+ram_bytes || (legacy_core_bytes && h->bytes==legacy_core_bytes+ram_bytes)) &&
  h->identity==config.identity && h->content_bytes==config.content_bytes;
}
static bool payload_valid(const void *p,size_t n)
{
 const state_header *h=p;
 size_t trailer=h->version==2?BB_STATE_OWNER_BYTES:0;
 return n==sizeof(*h)+h->bytes+trailer && crc32(0,(const Bytef *)(h+1),h->bytes)==h->crc;
}
/* payload_valid (and state_deep: with the owner) on the open file, 32 KiB at a
 * time (1 KiB stack fallback), for safe_set_stream_checks and stale refreshes.
 * Every read is checked: 1 the bytes pass, 0 they do not, -1 read error. */
static BB_MENU_CODE int stream_state(FILE *f,size_t n,bool with_owner)
{
 state_header h;unsigned char small[1024];
 if(fseek(f,0,SEEK_SET)!=0 || fread(&h,sizeof(h),1,f)!=1)return -1;
 size_t trailer=h.version==2?BB_STATE_OWNER_BYTES:0;
 if(n!=sizeof(h)+h.bytes+trailer)return 0;
 size_t cap=h.bytes>sizeof(small)?32768:sizeof(small);
 unsigned char *chunk=cap>sizeof(small)?malloc(cap):NULL;
 if(!chunk){chunk=small;cap=sizeof(small);}
 uLong crc=crc32(0,NULL,0);int res=1;
 for(size_t left=h.bytes;left;){
  size_t k=left<cap?left:cap;
  if(fread(chunk,1,k,f)!=k){res=-1;break;}
  crc=crc32(crc,chunk,(uInt)k);left-=k;
 }
 if(res==1 && crc!=h.crc)res=0;
 if(res==1 && with_owner && ops->state_owner)
  res=fread(small,1,sizeof(state_owner),f)!=sizeof(state_owner)?-1:!memcmp(small,state_owner,sizeof(state_owner));
 if(chunk!=small)free(chunk);
 return res;
}
static BB_LATE_COLD int payload_stream(FILE *f,size_t n){return stream_state(f,n,false);}
static BB_LATE_COLD int state_stream(FILE *f,size_t n){return stream_state(f,n,true);}
static bool state_deep(const void *p,size_t n);
/* The streamed checks (safe_set_stream_checks), after every trunk object. */
static const safe_stream_check streamed[] BB_LATE_CONST={{payload_valid,payload_stream},{state_deep,state_stream},{NULL,NULL}};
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
{return live && slot<=BB_SLOT_LAST && snprintf(p,n,"%s.state%u",state_base,slot)<(int)n;}
/* An incompatible manual postcard still occupies its slot. For Continue and
 * quick save, distinguish an incomplete temporary write from a recovery file. */
bool bb_save_exists(unsigned slot)
{
 char path[512];
 if(!slot_path(slot,path,sizeof(path)))return false;
 if(bb_slot_card((int)slot)>=0)return postcard_present(path);
 safe_format_t fmt=state_format();
 return safe_stat(path,&fmt,NULL);
}
static __attribute__((noinline)) bool can_load_op(unsigned slot,uint32_t *saved)
{
 char base[512],path[SAFE_PATH_CAP];
 if(!slot_path(slot,base,sizeof(base)))return false;
 safe_format_t fmt=state_format();safe_info_t info;
 void *data=safe_startup_load(base,&fmt,&info);
 bool ok=data && !info.weak;
 if(!ok && slot==BB_SLOT_CONTINUE && (info.outcome==SAFE_UNREADABLE || info.outcome==SAFE_NO_MEMORY))cont_hold=true;
 if(ok && saved && safe_candidate_path(path,base,info.from))*saved=bb_save_time(path,state_magic());
 safe_release(data);
 return ok;
}
static BB_LATE_COLD void state_buffers(bool on);
/* The launch's "Continue?" check reads the whole point: it takes the same
 * buffers as the load it offers (a failed check would also hold Continue). */
BB_LATE_COLD bool bb_save_can_load(unsigned slot,uint32_t *saved)
{state_buffers(true);bool ok=can_load_op(slot,saved);state_buffers(false);return ok;}
/* Known to be missing: only "no such file" proves it (safe_name). Any other stat error (an SD read
 * error) is not proof, so a postcard that may be there is never offered as free and written over. */
bool bb_save_absent(unsigned slot)
{char p[512];unsigned present;return slot_path(slot,p,sizeof(p)) && safe_candidates(p,&present)==SAFE_NAME_ABSENT;}
uint32_t bb_save_slots_present(void)
{
 if(!live)return 0;
 uint32_t present,recovery;
 if(!postcard_scan_shared_slots(state_base,&present,&recovery)){
  present=0;
  recovery=(1u<<(BB_SLOT_LAST+1))-1u;
 }
 for(unsigned slot=0;slot<=BB_SLOT_LAST;slot++)
  if((recovery & ~present & (1u<<slot)) && bb_save_exists(slot))present|=1u<<slot;
 return present;
}
bool bb_save_time_write(const char *path,uint32_t crc,uint32_t saved)
{
 char p[544];uint32_t stamp[2]={crc,saved};
 if(snprintf(p,sizeof(p),"%s.time",path)>=(int)sizeof(p))return false;
 safe_format_t fmt={.size=sizeof(stamp)};return safe_write(p,&fmt,stamp,true);
}
static uint32_t state_stamp(const char *path,uint32_t crc)
{
 uint32_t stamp[2];char p[544];
 if(snprintf(p,sizeof(p),"%s.time",path)>=(int)sizeof(p))return 0;
 FILE *f=fopen(p,"rb");bool ok=f && fread(stamp,1,sizeof(stamp),f)==sizeof(stamp);
 if(f && fclose(f))ok=false;
 return ok && stamp[0]==crc?stamp[1]:0;
}
uint32_t bb_save_time(const char *path,const char *magic)
{
 state_header h;FILE *f=fopen(path,"rb");
 bool ok=f && fread(&h,1,sizeof(h),f)==sizeof(h);if(f)fclose(f);
 return ok && !memcmp(h.magic,magic?magic:"BBSTATE1",8)?state_stamp(path,h.crc):0;
}
/* BB_PICTURE_LOSS_KEEP (Game Boy builds): a picture that cannot be taken is reported and the older picture file stays;
 * without it the older file is removed, as in every release. */
/* Postcard picture beside a state: <state>.thm, {magic, state crc, saved,
 * played, w, h} + RGB565 rows. Optional like .time: a picture that does not
 * match its state's CRC is never shown. */
typedef struct {char magic[8];uint32_t crc,saved,played;uint16_t w,h;} thumb_header;
static uint32_t played_now(void){return config.played?config.played():0;}
/* The caller's buffer (config.picture_buffer): no block of ours on the game's
 * heap in the middle of play; a fragmented heap starves PS1 after a GBA session. */
static thumb_header *thumb;
#ifdef BB_PICTURE_LOSS_KEEP
/* Game Boy builds only: after everything pinned (BB_LATE_BSS), so they keep the shipping layout. */
static bool picture_unsaved BB_LATE_BSS;   /* the state just written could not get its picture (bb_save_state) */
/* Only a session that asked for it (bb_save_picture_loss_next, before bb_save_begin: the Game Boy runner) reports a
 * lost picture and keeps the older picture file; every other session behaves as before until its warning is approved. */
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
  safe_format_t fmt={.size=sizeof(*thumb)+w*h*2};
  safe_write(p,&fmt,thumb,false);   /* optional: a failed picture leaves the card blank */
#ifdef BB_PICTURE_LOSS_KEEP
 }else if(!thumb || !picture_loss_kept())safe_remove(p);   /* no pictures at all, or not a Game Boy: none may stay beside the new state */
 else{save_log(log_state_no_picture);picture_unsaved=true;}   /* the older file stays: its CRC never matches this state; bb_save_state says so after its own notice */
#else
 }else safe_remove(p);   /* never leave an older picture beside a new state */
#endif
}
/* The last session's state files' base (<base>.stateN), kept after it ended: the room's corkboard
 * reads the new pictures from there after the game (room_walls.c). "" before any session. */
const char *bb_save_last_base(void){return state_base;}
bool bb_save_picture(uint16_t *px,unsigned *w,unsigned *h)
{
 *w=*h=0;
 return ops && config.picture && config.picture(px,w,h) && *w && *h && *w<=BB_THUMB_MAX_W && *h<=BB_THUMB_MAX_H;
}
static BB_MENU_CODE bool raw_file_crc(const char *path,uint32_t *crc_out,uint32_t *bytes_out)
{
 FILE *f=fopen(path,"rb");if(!f)return false;
 unsigned char small[2048],*buf=malloc(32768);size_t cap=buf?32768:sizeof(small);if(!buf)buf=small;
 uLong crc=crc32(0,NULL,0);size_t total=0,n;
 while((n=fread(buf,1,cap,f))>0){crc=crc32(crc,buf,(uInt)n);total+=n;if(n<cap)break;}
 bool ok=!ferror(f);if(fclose(f))ok=false;if(buf!=small)free(buf);
 if(ok){*crc_out=(uint32_t)crc;*bytes_out=(uint32_t)total;}
 return ok;
}
BB_MENU_CODE bool bb_slot_token_equal(const bb_slot_token *a,const bb_slot_token *b)
{
 return a && b && a->kind!=BB_SLOT_TOKEN_NONE && a->kind==b->kind && (a->kind==BB_SLOT_TOKEN_EMPTY ||
  (a->source==b->source && a->present==b->present && a->crc==b->crc && a->version==b->version && a->bytes==b->bytes));
}
static BB_MENU_CODE int slot_peek_copy(FILE *f,size_t n,const state_header *h)
{
 if(n!=sizeof(*h)+h->bytes+(h->version==2?BB_STATE_OWNER_BYTES:0))return 0;
 if(!ops->state_owner)return 1;
 unsigned char owner[BB_STATE_OWNER_BYTES];
 if(fseek(f,(long)(sizeof(*h)+h->bytes),SEEK_SET)!=0 || fread(owner,1,sizeof(owner),f)!=sizeof(owner))return -1;
 return !memcmp(owner,state_owner,sizeof(owner));
}
static BB_MENU_CODE bool slot_info_read(unsigned slot,bb_slot_info *info,uint16_t *px,bool verify_payload)
{
 char path[512],p[544];state_header h,best_h={0};thumb_header t;unsigned present;
 memset(info,0,sizeof(*info));
 if(!slot_path(slot,path,sizeof(path)))return false;
 safe_name_t names=safe_candidates(path,&present);
 info->used=names!=SAFE_NAME_ABSENT;
 if(names==SAFE_NAME_ABSENT){info->token.kind=BB_SLOT_TOKEN_EMPTY;return true;}
 if(!present)return true;
 bool have_h=false,read_err=false;
 for(safe_source_t from=SAFE_CURRENT;from<=SAFE_TEMP;from++){
  if(!(present & (1u<<from)) || !safe_candidate_path(p,path,from))continue;
  FILE *f=fopen(p,"rb");struct stat st;
  if(!f || fstat(fileno(f),&st)){if(f)fclose(f);read_err=true;continue;}
  bool got_h=fread(&h,1,sizeof(h),f)==sizeof(h);
  int v=!got_h?(ferror(f)?-1:0):!header_valid(&h)?0:(verify_payload || from==SAFE_TEMP)?stream_state(f,(size_t)st.st_size,true):slot_peek_copy(f,(size_t)st.st_size,&h);
  if(fclose(f))v=-1;
  if(v==1){best_h=h;have_h=true;if(names==SAFE_NAME_PRESENT)info->token=(bb_slot_token){.kind=BB_SLOT_TOKEN_VALID,.source=(uint8_t)from,.present=(uint8_t)present,.crc=h.crc,.version=h.version,.bytes=h.bytes};break;}
  if(v<0)read_err=true;
  if(got_h && !have_h && !memcmp(h.magic,state_magic(),8)){best_h=h;have_h=true;}
 }
 if(info->token.kind==BB_SLOT_TOKEN_NONE && names==SAFE_NAME_PRESENT && !read_err){
  safe_source_t first=(safe_source_t)__builtin_ctz(present);uint32_t rcrc=0,rbytes=0;
  if(safe_candidate_path(p,path,first) && raw_file_crc(p,&rcrc,&rbytes))info->token=(bb_slot_token){.kind=BB_SLOT_TOKEN_RAW,.source=(uint8_t)first,.present=(uint8_t)present,.crc=rcrc,.bytes=rbytes};
 }
 if(!have_h)return true;
 info->saved=state_stamp(path,best_h.crc);
 if(snprintf(p,sizeof(p),"%s.thm",path)>=(int)sizeof(p))return true;
 FILE *f=fopen(p,"rb");
 bool ok=f && fread(&t,1,sizeof(t),f)==sizeof(t) && !memcmp(t.magic,"BBTHUMB1",8) && t.crc==best_h.crc &&
  t.w && t.h && t.w<=BB_THUMB_MAX_W && t.h<=BB_THUMB_MAX_H && (!px || fread(px,2,(size_t)t.w*t.h,f)==(size_t)t.w*t.h);
 if(f)fclose(f);
 if(ok){info->w=t.w;info->h=t.h;info->played=t.played;if(!info->saved)info->saved=t.saved;}
 return true;
}
bool bb_save_slot_info(unsigned slot,bb_slot_info *info,uint16_t *px){return slot_info_read(slot,info,px,false);}
BB_MENU_CODE bool bb_save_slot_info_verified(unsigned slot,bb_slot_info *info,uint16_t *px){return slot_info_read(slot,info,px,true);}
static safe_name_t postcard_sidecar(const void *state, const char *suffix, FILE *f, time_t *saved)
{
 const state_header *h=state;
 if(!strcmp(suffix,".time")){
  uint32_t stamp[2];
  if(fread(stamp,1,sizeof(stamp),f)==sizeof(stamp)){if(stamp[0]!=h->crc)return SAFE_NAME_ABSENT;*saved=stamp[1];return SAFE_NAME_PRESENT;}
 }else{
  thumb_header t;
  if(fread(&t,1,sizeof(t),f)==sizeof(t)){
   if(memcmp(t.magic,"BBTHUMB1",8) || t.crc!=h->crc || !t.w || !t.h || t.w>BB_THUMB_MAX_W || t.h>BB_THUMB_MAX_H)return SAFE_NAME_ABSENT;
   *saved=t.saved;return SAFE_NAME_PRESENT;
  }
 }
 return feof(f) && !ferror(f)?SAFE_NAME_ABSENT:SAFE_NAME_UNREADABLE;
}
static BB_MENU_CODE bool shared_token_matches(const char *source_path,const void *data,size_t size,safe_source_t selected,unsigned present,const void *exp_ptr)
{
 const bb_slot_token *exp=exp_ptr;
 if(!exp || exp->kind==BB_SLOT_TOKEN_NONE)return false;
 if(!source_path)return exp->kind==BB_SLOT_TOKEN_EMPTY;
 if(exp->source!=selected || exp->present!=present)return false;
 if(size>0){
  if(exp->kind!=BB_SLOT_TOKEN_VALID)return false;
  state_header h;
  if(data)memcpy(&h,data,sizeof(h));
  else{FILE *f=fopen(source_path,"rb");bool ok=f && fread(&h,1,sizeof(h),f)==sizeof(h);if(f && fclose(f))ok=false;if(!ok || !header_valid(&h))return false;}
  return h.crc==exp->crc && h.version==exp->version && h.bytes==exp->bytes;
 }
 uint32_t rcrc=0,rbytes=0;return exp->kind==BB_SLOT_TOKEN_RAW && raw_file_crc(source_path,&rcrc,&rbytes) && rcrc==exp->crc && rbytes==exp->bytes;
}
static const postcard_metadata postcard_meta={.sidecar_matches=postcard_sidecar,.matches=shared_token_matches};
static BB_MENU_CODE postcard_result preserve_numbered(unsigned slot,const char *path,const safe_format_t *fmt,const bb_slot_token *expected)
{char ext[16];snprintf(ext,sizeof(ext),".state%u",slot);return expected?postcard_preserve_expected(path,fmt,key,ext,&postcard_meta,expected):postcard_preserve_unverified(path,fmt,key,ext)?POSTCARD_KEPT:POSTCARD_ARCHIVE_FAILED;}
static postcard_result archive_slot(unsigned slot,bool remove_slot,const bb_slot_token *expected)
{
 char path[512],ext[16];
 if(bb_slot_card((int)slot)<0 || !slot_path(slot,path,sizeof(path)))return POSTCARD_MISSING;
 if(writer && !save_writer_flush(writer))return POSTCARD_ARCHIVE_FAILED;
 bb_save_settle();
 safe_format_t fmt=state_format();
 if(!remove_slot)return preserve_numbered(slot,path,&fmt,expected);
 snprintf(ext,sizeof(ext),".state%u",slot);
 return postcard_archive_expected(path,&fmt,key,ext,HIST_DELETE,&postcard_meta,true,expected).result;
}
static __attribute__((noinline)) bool delete_op(unsigned slot,const bb_slot_token *expected,bool *stale)
{if(stale)*stale=false;postcard_result r=archive_slot(slot,true,expected);if(r==POSTCARD_KEPT)return true;if(r==POSTCARD_STALE){if(stale)*stale=true;return false;}if(r!=POSTCARD_MISSING)notice(UI_PC_DELETE_FAILED);return false;}
static BB_LATE_COLD void state_buffers(bool on);
BB_LATE_COLD bool bb_save_delete(unsigned slot){state_buffers(true);bool ok=delete_op(slot,NULL,NULL);state_buffers(false);return ok;}
BB_MENU_CODE bool bb_save_delete_expected(unsigned slot,const bb_slot_token *expected,bool *stale){state_buffers(true);bool ok=delete_op(slot,expected,stale);state_buffers(false);return ok;}
bool bb_save_deleted(bool restore)
{
 hist_entry_t entry;unsigned slot;char path[512];
 if(!live || !postcard_last_deleted(key,state_base,".state",&entry,&slot) ||
   bb_slot_card((int)slot)<0 || !slot_path(slot,path,sizeof(path)))return false;
 if(!restore)return true;
 postcard_result result=postcard_restore(path,&entry);
 if(result==POSTCARD_KEPT)return true;
 if(result!=POSTCARD_OCCUPIED && result!=POSTCARD_MISSING)notice(UI_PC_RESTORE_FAILED);
 return false;
}
static bool pause_busy(void);
static bool continue_now(void);
static void save_log(const char *what)
{
#ifndef SAVE_WRITER_TEST
 extern void log_printf(const char *,...);
 log_printf("save: %s\n",what);
#else
 (void)what;
#endif
}
/* Whole-state buffers for the main thread's saves, loads and postcard archive.
 * During a game the heap can be too fragmented for one block of a state (Old
 * 3DS, Mario Golf: largest 543,408 of 557,116 bytes) while linear memory has
 * megabytes free. While a state operation runs, the safe files' buffers come
 * from here: the heap first, linear memory for the operation's own thread only
 * (only the main thread may use libctru's linear allocator). Any thread may
 * give a buffer back. */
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
static BB_LATE_COLD void *state_buffer_alloc(size_t n)
{
 void *p=malloc(n);
 if(p || current_thread()!=__atomic_load_n(&state_op_thread,__ATOMIC_ACQUIRE))return p;
 for(unsigned i=0;i<STATE_LINEAR_BUFFERS;i++)
  if(!__atomic_load_n(&state_linear[i],__ATOMIC_ACQUIRE)){
   p=linearAlloc(n);
   if(p){__atomic_store_n(&state_linear[i],p,__ATOMIC_RELEASE);save_log(linear_note);}
   break;
  }
 return p;
}
static BB_LATE_COLD void state_buffer_release(void *p)
{
 for(unsigned i=0;p && i<STATE_LINEAR_BUFFERS;i++)
  if(__atomic_load_n(&state_linear[i],__ATOMIC_ACQUIRE)==p){__atomic_store_n(&state_linear[i],NULL,__ATOMIC_RELEASE);linearFree(p);return;}
 free(p);
}
static BB_LATE_COLD void state_buffers(bool on)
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
static __attribute__((noinline)) bool state_op(unsigned slot,bool save,const bb_slot_token *expected,bool *stale,bool *undo_saved)
{
 if(stale)*stale=false;
 char path[512];if(poisoned || stopped || !slot_path(slot,path,sizeof(path)))return false;
 if(save && bb_slot_card((int)slot)>=0){
  postcard_result pr=archive_slot(slot,false,expected);
  if(pr==POSTCARD_STALE){if(stale)*stale=true;return false;}
  if(pr!=POSTCARD_KEPT && pr!=POSTCARD_MISSING){notice(UI_PC_SAVE_FAILED);return false;}
 }
 if(save && slot==BB_SLOT_CONTINUE)return continue_now();   /* the one writer of Continue points */
#ifdef BB_PICTURE_LOSS_KEEP
 picture_unsaved=false;
#endif
 refusal=refusal_brief=NULL;
 if(!save && slot==BB_SLOT_CONTINUE && pause_busy()){bb_save_pause_put();bb_save_settle();}
 safe_format_t fmt=state_format();safe_info_t info={0};
 state_header *h=save?state_buffer_alloc(fmt.size):safe_load(path,&fmt,0,&info);
 if(!save && !load_matches_expected(path,h,&info,expected)){
  state_buffer_release(h);if(stale)*stale=true;return false;
 }
 bool ok=h!=NULL;
 if(save && ok){
  size_t len=0;void *ram=NULL;
  ok=ops->state_save(h+1,core_bytes,&len) && len==core_bytes && (!ram_bytes || battery(&ram));
  if(ok){
   if(ram_bytes)memcpy((unsigned char *)(h+1)+core_bytes,ram,ram_bytes);
   state_seal(h);
   ok=safe_write(path,&fmt,h,true);
   if(ok){uint32_t now=(uint32_t)time(NULL);bb_save_time_write(path,h->crc,now);if(slot<=BB_SLOT_CONTINUE || slot>=BB_SLOT_FIRST_NEW)thumb_write(path,h->crc,now);}
  }
 }else if(!save){
  /* Flush before touching the core. Read the authoritative committed battery;
   * restore it after success AND partial failure, reacquiring relocated RAM. */
  ok=ok && !info.weak && payload_valid(h,info.bytes);
  /* the system may refuse the state before anything is flushed or touched (bb_state_refusal) */
  const char *brief=NULL,*why=ok && bb_state_refusal?bb_state_refusal(config.system,h+1,h->bytes-ram_bytes,&brief):NULL;
  if(why){ok=false;bb_save_refuse(why,brief);refused(slot);}
  else {
   bb_save_pause_over();
   if(undo_saved)*undo_saved=state_op(BB_SLOT_UNDO,true,NULL,NULL,NULL);
  }
  ok=ok && bb_save_flush();
  safe_format_t bf=battery_format();safe_info_t bi;
  void *ram_save=ok && ram_bytes?safe_load(battery_path,&bf,ONLY_CURRENT,&bi):NULL;   /* just flushed: never an older copy */
  void *rtc=ok && rtc_bytes?malloc(rtc_bytes):NULL;
  if(ok && ((ram_bytes && !ram_save) || (rtc_bytes && !rtc)))ok=false;
  bool has_rtc=ok && rtc_bytes && ops->rtc_get(rtc,rtc_bytes);
  if(ok && rtc_bytes && !has_rtc)ok=false;
  if(ok){
   bb_state_result result=ops->state_load(h+1,h->bytes-ram_bytes,false);
   ok=result==BB_STATE_OK;
   if(result==BB_STATE_PARTLY)poisoned=true;
   /* refused before anything changed: a Continue at launch stops it (the Continue, the save and the play log stay) */
   if(result==BB_STATE_OTHER && refusal)refused(slot);
   if(has_rtc && !ops->rtc_set(rtc,rtc_bytes)){ok=false;poisoned=true;}
   void *ram;
   if(ram_bytes){if(battery(&ram))memcpy(ram,ram_save,ram_bytes);else {ok=false;poisoned=true;}}
  }
  free(rtc);state_buffer_release(ram_save);
  if(ok && info.from!=SAFE_CURRENT){
   fmt.size=info.bytes;
   safe_repair(path,&fmt,h,info.from);
  }
  /* a Continue the SD card could not read stays: nothing makes a new one over it this session */
  if(!ok && slot==BB_SLOT_CONTINUE && (info.outcome==SAFE_UNREADABLE || info.outcome==SAFE_NO_MEMORY))cont_hold=true;
 }
 state_buffer_release(h);
 if(!save && ok && config.restored)config.restored();
 /* one word for a saved moment: the postcard (ui_format.h); Continue, Undo and quick saves say nothing here */
 int card=bb_slot_card((int)slot);char said[96];
 if(poisoned)notice("Postcard load failed. Restart the game to continue.");
 else if(!save){
  /* the pause card wraps the whole reason; the game screen has one line */
  bool one_line=refusal_brief && !(bb_pause_active && bb_pause_active());
  if(!ok && !stopped)notice(refusal?one_line?refusal_brief:refusal:ui_term(UI_TERM_LOAD_FAILED));
  else if(card>=0){snprintf(said,sizeof(said),ui_term(info.from==SAFE_CURRENT?UI_TERM_LOADED:UI_TERM_LOADED_BACKUP),bb_slot_shown(card));notice(said);}
 }
 else if(!ok)notice(ui_term(UI_TERM_SAVE_FAILED));
 else if(card>=0){snprintf(said,sizeof(said),ui_term(UI_TERM_SAVED),bb_slot_shown(card));notice(said);}
#ifdef BB_PICTURE_LOSS_KEEP
 if(save && ok && picture_unsaved)notice(BB_NOTICE_NO_PICTURE);   /* after the saved line, so it is the one left up */
#endif
 return ok;
}
BB_LATE_COLD bool bb_save_state(unsigned slot,bool save)
{state_buffers(true);bool ok=state_op(slot,save,NULL,NULL,NULL);state_buffers(false);return ok;}
BB_MENU_CODE bool bb_save_state_expected(unsigned slot,bool save,const bb_slot_token *expected,bool *stale,bool *undo_saved)
{state_buffers(true);bool ok=state_op(slot,save,expected,stale,undo_saved);state_buffers(false);return ok;}
/* Files written after the menu is back (bb_later): a game's Continue state at its end
 * (its atomic write reads the last one back: 1.3 s on the New 3DS, 2.3 s on the Old,
 * the game's picture frozen all that time) and the TV's last picture. One thread works
 * through them in order; bb_save_settle() waits for it, before any game starts, before
 * a state is read and at exit. */
#define LATER_MAX 32   /* a quit queues ~6 (state, battery, picture, play log, music, hands): never full in practice */
static struct {
 LightLock lock;bool init,running;Thread thread;int core,prio;
 unsigned n;struct {void (*fn)(void *);void *arg;} q[LATER_MAX];
} later={.core=1,.prio=0x30};
/* Where the later thread runs (main.c at start). Old 3DS: core 0 below the menu thread: on the
 * system core every bit of its work (the saves after a game, the music and hands reads) held up
 * the GPU's and the screen's events there and the menu missed whole frames (100-360 ms after a
 * quit on 2490); on core 0 it runs in the menu's idle time between frames, mostly waiting on the
 * SD card anyway. New 3DS: core 2. */
void bb_later_place(int core,int prio){later.core=core;later.prio=prio;}
static void later_main(void *unused)
{
 (void)unused;
 for(;;){
  LightLock_Lock(&later.lock);
  if(!later.n){later.running=false;LightLock_Unlock(&later.lock);return;}
  void (*fn)(void *)=later.q[0].fn;void *arg=later.q[0].arg;
  memmove(later.q,later.q+1,--later.n*sizeof(later.q[0]));
  LightLock_Unlock(&later.lock);
  HT("later job enter");fn(arg);HT("later job leave");
 }
}
bool bb_save_writers_busy(void)
{ return !bb_save_background_idle() || breadbox_import_busy(); }
bool bb_save_background_idle(void)
{
 if(later.init) {
  LightLock_Lock(&later.lock);bool idle=!later.running;LightLock_Unlock(&later.lock);
  if(!idle)return false;
 }
 return !live && !ending && !bb_save_final_failed();
}
/* No save work queued or running on the later thread (a Continue point among it): a postcard board reads
 * the Continue card only then, so it never reads a Continue point while it is written. */
bool bb_later_idle(void)
{
 if(!later.init)return true;
 LightLock_Lock(&later.lock);bool idle=!later.running && !later.n;LightLock_Unlock(&later.lock);
 return idle;
}
bool bb_save_settle_timeout(uint64_t timeout)
{
 if(!later.init || !later.thread)return true;
 if(threadJoin(later.thread,timeout)!=0)return false;
 threadFree(later.thread);later.thread=NULL;return true;
}
void bb_save_settle(void)
{(void)bb_save_settle_timeout(U64_MAX);}
static bool later_start(void)
{
 later.thread=threadCreate(later_main,NULL,32*1024,later.prio,later.core,false);
 return later.thread!=NULL;
}
typedef enum { LATER_REFUSED, LATER_READY, LATER_INLINE } later_slot;
/* Reserve a slot before capture, so a numbered save can use the regular
 * synchronous path when the thread cannot start. Success leaves the lock held. */
static BB_MENU_CODE __attribute__((optimize("Os"))) later_slot later_lock_slot(bool inline_ok)
{
 if(!later.init){LightLock_Init(&later.lock);later.init=true;}
 for(;;){
  LightLock_Lock(&later.lock);
  if(later.n<LATER_MAX)break;
  LightLock_Unlock(&later.lock);bb_save_settle();   /* full: the menu waits (it never should) */
#ifndef SAVE_WRITER_TEST
  {extern void log_printf(const char *,...);log_printf("later: queue full, waited\n");}
#endif
 }
 if(later.running)return LATER_READY;
 bb_save_settle();   /* the last batch released the lock and is returning */
 bool started=later_start();
 if(!started && !inline_ok){LightLock_Unlock(&later.lock);return LATER_REFUSED;}
 later.running=true;
 return started?LATER_READY:LATER_INLINE;
}
static BB_MENU_CODE void later_push_locked(void (*fn)(void *),void *arg,bool run_here)
{
 later.q[later.n].fn=fn;later.q[later.n++].arg=arg;
 LightLock_Unlock(&later.lock);
 if(run_here)later_main(NULL);   /* no thread: here and now, as before */
}
void bb_later(void (*fn)(void *),void *arg)
{
 later_slot where=later_lock_slot(true);
 later_push_locked(fn,arg,where==LATER_INLINE);
}
/* A file read in by the later thread into the caller's buffer (the hands, the music after
 * a game): the menu thread only picks it up. bb_later_wait takes a read back that has not
 * started and does it itself (a take-out right after a game). */
static bool read_whole(bb_later_file *r)
{
 HT("read whole enter");
 FILE *f=fopen(r->path,"rb");
 if(f && !r->buf){   /* its size and memory found here (16-byte aligned, freed by the caller) */
  long n=fseek(f,0,SEEK_END)?-1:ftell(f);
  r->buf=n>0 && !fseek(f,0,SEEK_SET)?memalign(16,(size_t)n):NULL;
  r->size=r->buf?(size_t)n:0;
 }
 /* 64 KB a request: the SD card is shared, one long request kept everyone else waiting */
 bool ok=f && r->buf;
 for(size_t at=0;ok && at<r->size;at+=64*1024){
  size_t n=r->size-at<64*1024?r->size-at:64*1024;
  ok=fread((char *)r->buf+at,1,n,f)==n;
 }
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
void bb_later_read(bb_later_file *r){__atomic_store_n(&r->state,BB_LATER_QUEUED,__ATOMIC_RELEASE);bb_later(read_run,r);}
int bb_later_state(bb_later_file *r){return __atomic_load_n(&r->state,__ATOMIC_ACQUIRE);}
bool bb_later_wait(bb_later_file *r)
{
 if(take(r,BB_LATER_READING))__atomic_store_n(&r->state,read_whole(r)?BB_LATER_DONE:BB_LATER_FAILED,__ATOMIC_RELEASE);
 while(bb_later_state(r)==BB_LATER_READING)nap();
 return bb_later_state(r)==BB_LATER_DONE;
}
/* Work for that thread (no files): done there, or here if it has not started when needed */
static bool take_task(bb_later_task *t)
{
 int q=BB_LATER_QUEUED;
 return __atomic_compare_exchange_n(&t->state,&q,BB_LATER_READING,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}
static void task_run(void *arg)
{
 bb_later_task *t=arg;
 if(!take_task(t))return;
 t->fn(t->arg);
 __atomic_store_n(&t->state,BB_LATER_DONE,__ATOMIC_RELEASE);
}
void bb_later_do(bb_later_task *t){__atomic_store_n(&t->state,BB_LATER_QUEUED,__ATOMIC_RELEASE);bb_later(task_run,t);}
bool bb_later_done(bb_later_task *t){return __atomic_load_n(&t->state,__ATOMIC_ACQUIRE)==BB_LATER_DONE;}
void bb_later_finish(bb_later_task *t)
{
 if(take_task(t)){t->fn(t->arg);__atomic_store_n(&t->state,BB_LATER_DONE,__ATOMIC_RELEASE);}
 while(__atomic_load_n(&t->state,__ATOMIC_ACQUIRE)==BB_LATER_READING)nap();
}
void bb_later_cancel(bb_later_file *r)
{
 take(r,BB_LATER_FAILED);
 while(bb_later_state(r)==BB_LATER_READING)nap();
}
typedef struct {
 char path[512];state_header *h;size_t size;uint32_t crc,now;
 thumb_header *thumb;size_t thumb_size;int ticket;
} state_job;
bool bb_save_writing(const char *path,uint32_t *saved)
{return bb_final_status(path,saved)==BB_FINAL_QUEUED;}
static bool job_header_valid(const void *p)
{
 const state_header *h=p;
 return (h->version==1 || h->version==2) && h->bytes>0 && h->bytes<=33*1024*1024;
}
/* One per final-file ticket (bb_final.h): taking a point needs no memory for its metadata. */
static state_job jobs[BB_FINAL_SLOTS];
#ifdef BB_PICTURE_LOSS_KEEP
/* Per job: the picture could not be taken, so the previous one stays beside the old state, never shown for this one.
 * Beside the jobs rather than in them, after everything pinned: the job array keeps its shipping size. */
static bool job_picture_lost[BB_FINAL_SLOTS] BB_LATE_BSS;
#define PICTURE_LOST(j) job_picture_lost[(j)-jobs]
#endif
static void state_job_done(void *arg,bool ok)
{
 state_job *j=arg;
 if(ok){
  bb_save_time_write(j->path,j->crc,j->now);
  char p[544];
  if(snprintf(p,sizeof(p),"%s.thm",j->path)<(int)sizeof(p)){
   if(j->thumb){safe_format_t tf={.size=j->thumb_size};safe_write(p,&tf,j->thumb,false);}
#ifdef BB_PICTURE_LOSS_KEEP
   else if(!PICTURE_LOST(j))safe_remove(p);   /* no pictures at all: none may stay beside the new state */
#else
   else safe_remove(p);
#endif
  }
 }
 free(j->thumb);j->thumb=NULL;
}
static void state_job_run(void *arg)
{state_job *j=arg;(void)bb_final_write(j->ticket);}
#if defined(__3DS__) || defined(SAVE_LINEAR_TEST)
/* One emergency snapshot. The final writer only marks it released; only the
 * main thread may touch libctru's linear allocator. */
static void *linear_snapshot;
static int linear_snapshot_released;
static void release_linear_snapshot(void *data)
{
 (void)data;
 __atomic_store_n(&linear_snapshot_released,1,__ATOMIC_RELEASE);
}
#endif
void bb_save_collect(void)
{
#if defined(__3DS__) || defined(SAVE_LINEAR_TEST)
 if(__atomic_exchange_n(&linear_snapshot_released,0,__ATOMIC_ACQUIRE)){
  linearFree(linear_snapshot);
  linear_snapshot=NULL;
 }
#endif
}
#ifdef BB_PICTURE_LOSS_KEEP
/* The job's postcard picture (Game Boy builds: in the layout's gaps). One that cannot be taken is said and the older
 * picture file stays: the state and battery are kept, only the picture is missing. */
/* Its own copy of the magic: a literal here could come first in this file's string pool and reorder the shipping pool. */
BB_MENU_CONST static const char thumb_magic[]="BBTHUMB1";
BB_MENU_CODE static void state_take_picture(state_job *j,unsigned slot,bool numbered)
{
 unsigned w=0,ph=0;
 PICTURE_LOST(j)=false;
 if((slot<=BB_SLOT_CONTINUE || slot>=BB_SLOT_FIRST_NEW) && thumb && config.picture){
  if(config.picture((uint16_t *)(thumb+1),&w,&ph) && w && ph && w<=BB_THUMB_MAX_W && ph<=BB_THUMB_MAX_H && (j->thumb=malloc(sizeof(*thumb)+w*ph*2))){
   memcpy(j->thumb->magic,thumb_magic,8);j->thumb->crc=j->crc;j->thumb->saved=j->now;j->thumb->played=played_now();
   j->thumb->w=w;j->thumb->h=ph;memcpy(j->thumb+1,thumb+1,w*ph*2);j->thumb_size=sizeof(*thumb)+w*ph*2;
  }else if(picture_loss_kept()){
   PICTURE_LOST(j)=true;save_log(log_continue_no_picture);
   if(!numbered)notice(BB_NOTICE_NO_PICTURE);   /* numbered postcards report after the write */
  }
 }
}
#endif
/* The state now, owned by the final files (bb_final_take), with its postcard (optional): its job,
 * or NULL when it could not be made (quiet: nothing said). Nothing is written here. */
static state_job *state_take(unsigned slot,bool quiet)
{
 safe_format_t fmt=state_format();char path[512];
 if(!slot_path(slot,path,sizeof(path))){
  save_log("could not capture state: no slot path");
  return NULL;
 }
 void (*release)(void *)=free;
 state_header *h=malloc(fmt.size);
#if defined(__3DS__) || defined(SAVE_LINEAR_TEST)
 /* A live cartridge can leave plenty of free heap in small fragments. */
 if(!h){
  bb_save_collect();
  if(!linear_snapshot){
   h=linear_snapshot=linearAlloc(fmt.size);
   release=release_linear_snapshot;
  }
 }
#endif
 if(!h){save_log("could not capture state: no snapshot memory");return NULL;}
 if(release!=free)save_log("capturing state in linear memory");
 size_t len=0;void *ram=NULL;
 bool serialized=ops->state_save(h+1,core_bytes,&len) && len==core_bytes;
 if(!serialized || (ram_bytes && !battery(&ram))){
  save_log(serialized?"could not capture state: no battery memory":"could not capture state: serialization failed");
  release(h);if(!quiet)notice("Could not make the Continue point.");return NULL;
 }
 if(ram_bytes)memcpy((unsigned char *)(h+1)+core_bytes,ram,ram_bytes);
 state_seal(h);
 uint32_t now=(uint32_t)time(NULL);
 /* Identity is fixed across points; the payload CRC changes and belongs to
  * deep validation, so a valid older Continue can still become the backup. */
 safe_format_t owned_fmt={.size=fmt.size,.head=offsetof(state_header,crc),.valid=job_header_valid,
  .deep=payload_valid,.legacy_size=fmt.legacy_size};
 bool numbered=bb_slot_card((int)slot)>=0;
 int ticket=bb_final_take_with_release(path,numbered?&fmt:&owned_fmt,h,now,numbered?0:offsetof(state_header,crc),release);
 if(ticket<0){
  save_log("could not capture state: final-write queue is full");
  release(h);if(!quiet)notice("Could not make the Continue point.");return NULL;
 }
 state_job *j=&jobs[ticket];   /* free: its ticket's last owner was told (written or let go) */
 memset(j,0,sizeof(*j));
 strcpy(j->path,path);j->h=h;j->size=fmt.size;j->crc=h->crc;j->now=now;j->ticket=ticket;
#ifdef BB_PICTURE_LOSS_KEEP
 state_take_picture(j,slot,numbered);
#else
 unsigned w=0,ph=0;
 if((slot<=BB_SLOT_CONTINUE || slot>=BB_SLOT_FIRST_NEW) && thumb && config.picture && config.picture((uint16_t *)(thumb+1),&w,&ph) && w && ph &&
    w<=BB_THUMB_MAX_W && ph<=BB_THUMB_MAX_H && (j->thumb=malloc(sizeof(*thumb)+w*ph*2))){
  memcpy(j->thumb->magic,"BBTHUMB1",8);j->thumb->crc=h->crc;j->thumb->saved=j->now;j->thumb->played=played_now();
  j->thumb->w=w;j->thumb->h=ph;memcpy(j->thumb+1,thumb+1,w*ph*2);j->thumb_size=sizeof(*thumb)+w*ph*2;
 }
#endif
 bb_final_after(j->ticket,state_job_done,j);
 return j;
}
#ifdef __3DS__
static const char numbered_write_timing[] BB_MENU_CONST="save: postcard preserve %llu ms, verified write and sidecars %llu ms\n";
static const char numbered_capture_timing[] BB_MENU_CONST="save: postcard capture and picture %llu ms\n";
#endif
static BB_MENU_CODE __attribute__((optimize("Os"))) void numbered_write(void *data)
{
 bb_numbered_save *save=data;
 state_job *snapshot=save->snapshot;
 int ticket=snapshot->ticket;
 safe_format_t fmt=state_format();
#ifdef __3DS__
 u64 started=osGetTime();
#endif
 if(writer && !save_writer_flush(writer)){bb_final_drop(ticket);return;}
 postcard_result pr=preserve_numbered(save->slot,snapshot->path,&fmt,save->check_expected?&save->expected:NULL);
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
static BB_MENU_CODE __attribute__((optimize("Os"))) bool numbered_start(bb_numbered_save *save,unsigned slot,uint16_t *preview,const bb_slot_token *expected,bool *stale)
{
 if(stale)*stale=false;
 if(!live || poisoned || stopped || bb_slot_card((int)slot)<0)return false;
 if(expected && expected->kind==BB_SLOT_TOKEN_NONE){if(stale)*stale=true;return false;}
#ifdef __3DS__
 u64 started=osGetTime();
#endif
 state_job *snapshot=state_take(slot,true);
 if(!snapshot)return false;
 if(later_lock_slot(false)==LATER_REFUSED){bb_final_drop(snapshot->ticket);return false;}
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
 later_push_locked(task_run,&save->task,false);
 return true;
}
BB_MENU_CODE __attribute__((optimize("Os"))) bool bb_save_numbered_start(bb_numbered_save *save,unsigned slot,uint16_t *preview){return numbered_start(save,slot,preview,NULL,NULL);}
BB_MENU_CODE __attribute__((optimize("Os"))) bool bb_save_numbered_start_expected(bb_numbered_save *save,unsigned slot,uint16_t *preview,const bb_slot_token *expected,bool *stale){return numbered_start(save,slot,preview,expected,stale);}
static BB_MENU_CODE __attribute__((optimize("Os"))) void numbered_delete(void *data)
{
 bb_numbered_delete *del=data;char path[512],ext[16];
 if(bb_slot_card((int)del->slot)<0 || !slot_path(del->slot,path,sizeof(path))){del->missing=true;return;}
 if(writer && !save_writer_flush(writer)){del->failed=true;return;}
 safe_format_t fmt=state_format();snprintf(ext,sizeof(ext),".state%u",del->slot);
 postcard_result pr=postcard_archive_expected(path,&fmt,key,ext,HIST_DELETE,&postcard_meta,true,del->check_expected?&del->expected:NULL).result;
 del->deleted=pr==POSTCARD_KEPT;del->stale=pr==POSTCARD_STALE;del->missing=pr==POSTCARD_MISSING;del->failed=!del->deleted && !del->stale && !del->missing;
}
BB_MENU_CODE __attribute__((optimize("Os"))) bool bb_save_delete_start_expected(bb_numbered_delete *del,unsigned slot,const bb_slot_token *expected,bool *stale)
{
 if(stale)*stale=false;
 if(!live || poisoned || bb_slot_card((int)slot)<0)return false;
 if(expected && expected->kind==BB_SLOT_TOKEN_NONE){if(stale)*stale=true;return false;}
 if(later_lock_slot(false)==LATER_REFUSED)return false;
 *del=(bb_numbered_delete){.task={.fn=numbered_delete,.arg=del,.state=BB_LATER_QUEUED},.slot=slot,.check_expected=expected!=NULL};
 if(expected)del->expected=*expected;
 later_push_locked(task_run,&del->task,false);return true;
}
/* The Continue point of a pause (bb_save_pause_*). Every Continue write goes through the final files'
 * one writer (bb_final_write), newest wins. A pause's is written by the later thread; one more may wait, and
 * a newer pause's replaces the waiting one (claimed back before it starts, then let go), so pausing again and
 * again holds two snapshots at most and never fills the final files. fresh: the Continue point taken or
 * written is the game as it is now (paused since): the end and HOME/sleep make no second one.
 * hold: the Continue question is unanswered, or the player went back from it: nothing makes one. */
static struct {bb_later_task task;state_job *job;} pause_cell[2];
static state_job *pause_taken;
static void pause_write(void *arg)
{
 state_job *j=arg;
#ifndef SAVE_WRITER_TEST
 u64 t0=osGetTime();
#endif
 save_log("Continue point from the pause: writing (the card is up)");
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
bool bb_save_pause_take(void)
{
 if(!live || poisoned || cont_hold)return false;
 bb_save_pause_put();   /* never two taken: the older goes first */
 state_job *j=state_take(BB_SLOT_CONTINUE,true);
 cont_fresh=j!=NULL;
 if(!j){save_log("Continue point from the pause: capture failed");return false;}
 pause_taken=j;return true;
}

bb_pause_point bb_save_pause_outcome(void)
{
 if(cont_hold)return BB_PAUSE_POINT_NONE;
 char path[512];
 if(!cont_fresh || !slot_path(BB_SLOT_CONTINUE,path,sizeof(path)))return BB_PAUSE_POINT_FAILED;
 switch(bb_final_status(path,NULL)){
 case BB_FINAL_QUEUED:return BB_PAUSE_POINT_PENDING;
 case BB_FINAL_WRITTEN:return BB_PAUSE_POINT_SAVED;
 default:return BB_PAUSE_POINT_FAILED;
 }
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
 bb_later_do(&pause_cell[i].task);
}
void bb_save_pause_over(void){cont_fresh=false;}
void bb_save_continue_hold(bool hold){cont_hold=hold;}
/* Start over: the old Continue point and its backup go to the backups (history), never written over;
 * false: one could not be moved, or the SD card could not say whether it is there (only "not there" is
 * absent): it stays, and nothing makes a Continue point this session (hold). The caller does not start over. */
static bool aside(const char *file,hist_kind_t kind,const char *thm)
{
 safe_name_t at=safe_name(file,NULL);
 if(at!=SAFE_NAME_PRESENT)return at==SAFE_NAME_ABSENT;
 return history_adopt(key,kind,".state10",file,thm,bb_save_time(file,state_magic()),NULL);
}
bool bb_save_continue_aside(void)
{
 char path[512],bak[520],thm[544],stamp[544];
 bb_save_settle();   /* never beside a write of that file: the move would meet it half done, or it would land after the move */
 if(!live || !slot_path(BB_SLOT_CONTINUE,path,sizeof(path))){cont_hold=true;return false;}
 snprintf(bak,sizeof(bak),"%s.bak",path);snprintf(thm,sizeof(thm),"%s.thm",path);snprintf(stamp,sizeof(stamp),"%s.time",path);
 bool ok=aside(bak,HIST_EXIT,NULL) && aside(path,HIST_START,thm);   /* older first */
 if(ok)safe_remove(stamp);
 cont_hold=!ok;
 save_log(ok?"Start over: the old Continue point is in the backups":"Start over NOT done: the old Continue point could not be moved (kept)");
 return ok;
}
/* A game's end: the state made now; defer: its files written after the menu is back
 * (else now, as bb_save_state). False if it could not be made. */
bool bb_save_state_end(unsigned slot,bool defer)
{
 if(!live || poisoned || stopped)return false;
 if(slot==BB_SLOT_CONTINUE && (cont_hold || cont_fresh)){   /* none to make, or the pause's is the game now */
  if(cont_fresh){bb_save_pause_put();if(defer)ending=true;}
  return true;
 }
 if(defer)ending=true;
 state_job *j=state_take(slot,false);
 if(!j){bb_final_capture_failed();return false;}   /* an older pause's waiting point still lands */
 if(slot==BB_SLOT_CONTINUE)pause_drop_waiting();   /* an older pause's, not started: this one replaces it */
 if(defer){bb_later(state_job_run,j);return true;}
 return bb_final_write(j->ticket);   /* behind a write under way, never under a newer one */
}
static bool continue_now(void)
{
 state_job *j=state_take(BB_SLOT_CONTINUE,false);
 if(!j){bb_final_capture_failed();return false;}   /* an older pause's waiting point still lands */
 pause_drop_waiting();   /* an older pause's, not started: this one replaces it */
 return bb_final_write(j->ticket);   /* behind a write under way; a failed one is kept for the retry */
}
bool bb_save_checkpoint(bool make_continue)
{
 bool ok=bb_save_flush();
 if(make_continue && cont_hold)return ok;   /* the Continue question is unanswered: the old one stays */
 /* the pause's Continue point is the game now: on the SD card before HOME or sleep, not made twice */
 if(make_continue && cont_fresh){bb_save_pause_put();bb_save_settle();return ok;}
 /* Continue never supersedes the latest durable battery on failure. */
 if(make_continue && ok)ok=continue_now();
 return ok;
}
/* A final battery write that failed keeps its snapshot (pending) and the session's paths
 * until the menu thread retries it or the player lets it go (bb_save_final_*): sticky, so a
 * game start or the exit can never pass over it unseen. */
static int final_failed;
static void session_free(void)
{
 free(pending);free(saved_rtc);pending=saved_rtc=NULL;thumb=NULL;ops=NULL;
 __atomic_store_n(&final_failed,0,__ATOMIC_RELEASE);
}
static void end_job(void *unused)
{
 (void)unused;
 bool ok=(writer?save_writer_flush(writer):sync_ok) && captured;   /* the writer's result, or the synchronous one */
 save_writer_stop(writer);writer=NULL;
 ending=false;
 if(ok)session_free();
 else __atomic_store_n(&final_failed,1,__ATOMIC_RELEASE);   /* kept for bb_save_final_retry */
 save_log(ok?"battery written (after the game)":"battery NOT written (after the game): kept to try again");
}
bool bb_save_final_failed(void){return __atomic_load_n(&final_failed,__ATOMIC_ACQUIRE)!=0 || bb_final_failed();}
bool bb_save_final_uncaptured(void)
{return bb_final_uncaptured() || (__atomic_load_n(&final_failed,__ATOMIC_ACQUIRE) && !captured);}
void bb_save_final_acknowledge(void)
{
 bb_save_settle();
 bb_final_acknowledge();
 if(__atomic_load_n(&final_failed,__ATOMIC_ACQUIRE) && !captured)session_free();
}
static bool retry_final(void)
{
 if(!bb_save_final_failed())return true;
 bool files_ok=bb_final_retry();
 if(!__atomic_load_n(&final_failed,__ATOMIC_ACQUIRE))return files_ok;
 bool ok=captured && persist(pending);   /* the menu thread now: no worker left */
 save_log(ok?"battery written on a new try":"battery still NOT written");
 if(ok)session_free();
 return ok && files_ok;
}
bool bb_save_final_retry(void){bb_save_settle();return retry_final();}
static void retry_final_job(void *unused){(void)unused;retry_final();}
/* Interactive retry must still be interruptible while the card is busy.
 * Only start from an idle queue, and keep the snapshot if thread creation fails. */
bool bb_save_final_retry_async(void)
{
 if(!bb_save_settle_timeout(0))return false;
 if(!later.init){LightLock_Init(&later.lock);later.init=true;}
 LightLock_Lock(&later.lock);
 later.q[0].fn=retry_final_job;later.q[0].arg=NULL;later.n=1;later.running=true;
 LightLock_Unlock(&later.lock);
 if(later_start())return true;
 LightLock_Lock(&later.lock);
 later.n=0;later.running=false;
 LightLock_Unlock(&later.lock);
 return false;
}

void bb_save_final_discard(void)
{
 bb_save_settle();
 if(!bb_save_final_failed())return;
 bb_final_discard();
 save_log("unwritten progress discarded at the player's request");
 session_free();
}
bb_save_lifecycle bb_save_resolve(bool settle,bb_save_lifecycle (*lifecycle)(void),
 int (*ask)(void *),void *ctx,bool (*retry)(void))
{
 if(settle)bb_save_settle();
 for(;;){
  bb_save_lifecycle state=lifecycle();
  if(!bb_save_final_failed())return state;
  if(state==BB_SAVE_SUSPENDED){
   save_log("suspended: unwritten progress kept for retry");
   return state;
  }
  if(state==BB_SAVE_TERMINATING){
   if(!retry())save_log("app closing: unsaved progress could not be written");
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

/* Let queued saves finish before the lifecycle handoff when the card responds.
 * A stalled writer still owns its files and resumes with the process. */
void bb_save_barrier(void)
{
 if(!bb_save_settle_timeout(3000000000ULL))save_log("suspended: save writer still running");
}
#ifndef SAVE_WRITER_TEST
static aptHookCookie apt_cookie;
static void apt_barrier(APT_HookType hook,void *unused)
{
 (void)unused;
 if(hook==APTHOOK_ONSUSPEND || hook==APTHOOK_ONSLEEP)bb_save_barrier();
}
void bb_save_apt_init(void){aptHook(&apt_cookie,apt_barrier,NULL);}
#endif
bool bb_save_end(bool make_continue)
{
 if(!live)return true;   /* not this game's session (its begin was refused), or ended */
 bb_save_pause_put();   /* a pause's Continue point not handed on yet (left before the card's first frame) */
 if(ending && !make_continue && !poisoned && !stopped){   /* the snapshot now, the card and the session's end after the menu is back */
  bool ok=bb_save_queue();
  live=false;thumb=NULL;
  bb_later(end_job,NULL);
  return ok;
 }
 if(poisoned || stopped){
  /* The flush before restore completed. No snapshot from the invalid machine (or the launch was refused). */
  save_writer_stop(writer);writer=NULL;live=ending=false;session_free();return stopped;
 }
 bool ok=bb_save_queue();
 /* Shared libretro ends (NES): publish Continue only after the battery result.
  * A failed battery keeps its snapshot; it must not acquire a newer Continue. */
 if(make_continue){
  if(writer)ok=save_writer_flush(writer) && ok;
  if(ok)ok=bb_save_state_end(BB_SLOT_CONTINUE,false);
 }
 live=false;thumb=NULL;
 if(ending){bb_later(end_job,NULL);return ok;}
 end_job(NULL);   /* identical retention/outcome path, including synchronous fallback */
 return ok && !bb_save_final_failed();
}
static bool read_continue(const bb_system_t *system,const bb_content_id *id,uint32_t *saved,bool (*cancel)(void *),void *arg)
{
 if(!system || !system->save || !id || !id->key[0])return false;
 if(cancel && cancel(arg))return false;
 char base[512];
 if(snprintf(base,sizeof(base),APP_SD_ROOT "/states/%s/%s.state10",system->id,id->key)>=(int)sizeof(base))return false;
 const char *magic=system->save->state_magic?system->save->state_magic:"BBSTATE1";
 unsigned char owner[BB_STATE_OWNER_BYTES];
 bool strong=system->save->state_owner!=NULL;
 if(strong && !system->save->state_owner(id->key,owner))return false;
 for(safe_source_t from=SAFE_CURRENT;from<=SAFE_TEMP;from++){
  char path[SAFE_PATH_CAP];state_header h;struct stat st;
  if((cancel && cancel(arg)) || !safe_candidate_path(path,base,from))return false;
  FILE *f=fopen(path,"rb");if(!f)continue;
  bool ok=!fstat(fileno(f),&st) && fread(&h,1,sizeof(h),f)==sizeof(h) && !memcmp(h.magic,magic,8) &&
   h.version==(strong?2u:1u) && h.bytes>0 && h.bytes<=33*1024*1024 &&
   st.st_size==(long long)(sizeof(h)+h.bytes+(strong?sizeof(owner):0)) && (!id->crc || h.identity==id->crc);
  /* Amortize SD requests while still yielding the index lane between chunks. */
  unsigned char small[4096];
  size_t chunk=64*1024;
  unsigned char *buf=ok && h.bytes>sizeof(small)?malloc(chunk):NULL;
  bool allocated=buf!=NULL;
  if(!buf){buf=small;chunk=sizeof(small);}
  uint32_t crc=0;
  for(size_t left=ok?h.bytes:0;left && ok;){
   size_t n=left<chunk?left:chunk;
   ok=!(cancel && cancel(arg)) && fread(buf,1,n,f)==n;
   if(ok)crc=crc32(crc,buf,n);
   left-=n;
  }
  ok=ok && crc==h.crc && (!strong || (fread(buf,1,sizeof(owner),f)==sizeof(owner) && !memcmp(buf,owner,sizeof(owner))));
  if(allocated)free(buf);
  if(fclose(f))ok=false;
  if(ok){if(saved)*saved=bb_save_time(path,magic);return true;}
 }
 return false;
}
bool bb_save_continue_read(const bb_system_t *system,const bb_content_id *id,uint32_t *saved,bool (*cancel)(void *),void *arg)
{
 if(!bb_final_read_begin(cancel,arg))return false;
 bool ok=read_continue(system,id,saved,cancel,arg);
 bb_final_read_end();
 return ok;
}
bool bb_save_continue_peek(const bb_system_t *system,const bb_content_id *id,const unsigned char *owner,
 uint32_t content_bytes,uint32_t *saved,bool (*cancel)(void *),void *arg)
{
 char base[512];bool found=false;
 if(snprintf(base,sizeof(base),APP_SD_ROOT "/states/%s/%s.state10",system->id,id->key)>=(int)sizeof(base) ||
    !bb_final_read_begin(cancel,arg))return false;
 for(safe_source_t from=SAFE_CURRENT;from<=SAFE_TEMP;from++){
  char path[SAFE_PATH_CAP];state_header h;
  unsigned char digest[BB_STATE_OWNER_BYTES + 1];
  if((cancel && cancel(arg)) || !safe_candidate_path(path,base,from))break;
  int fd=open(path,O_RDONLY);if(fd<0)continue;
  bool ok=read(fd,&h,sizeof(h))==sizeof(h) && !memcmp(h.magic,system->save->state_magic,8) &&
   h.version==2 && h.bytes && h.bytes<=33*1024*1024 && h.content_bytes==content_bytes && h.identity==id->crc &&
   lseek(fd,sizeof(h)+h.bytes,SEEK_SET)==(off_t)(sizeof(h)+h.bytes) &&
   read(fd,digest,sizeof(digest))==BB_STATE_OWNER_BYTES && !memcmp(digest,owner,BB_STATE_OWNER_BYTES);
  if(close(fd))ok=false;
  if(ok){if(saved)*saved=state_stamp(path,h.crc);found=true;break;}
 }
 bb_final_read_end();
 return found;
}
bool bb_save_continue(const bb_system_t *system,const bb_content_id *id,uint32_t *saved)
{
 bb_save_settle();
 return bb_save_continue_read(system,id,saved,NULL,NULL);
}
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
/* why the damaged-save question could not be carried out (empty: the player went back) */
static char damage_error[160];
/* A battery file the cartridge's chip could have written in another emulator (bb_save_ops.
 * battery_native: its size, smaller than the core's). Only the player decides it is one. */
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
 hist_entry_t *list=malloc(MAX*sizeof(*list));unsigned char *b=malloc(n+1);
 int count=list && b?history_list(key,false,list,MAX):0;bool found=false;
 for(int i=0;i<count && !found;i++){
  if(strcmp(list[i].ext,".sav") || list[i].size!=(long)n)continue;
  FILE *f=fopen(list[i].path,"rb");
  found=f && fread(b,1,n+1,f)==n && !memcmp(b,p,n);
  if(f)fclose(f);
 }
 free(list);free(b);
 return found;
}
/* "Use it" for such a file: the original goes into Backups byte for byte first; only then is the
 * copy padded with battery_fill written, read back and put in place (safe_restore; the short file
 * is set aside as .bad). A cut before the Backups copy leaves the question; after it, the
 * original is in Backups whatever happens next. */
static bool use_foreign(void *ram,size_t n)
{
 unsigned char *p=malloc(ram_bytes);FILE *f=p?fopen(battery_path,"rb"):NULL;
 bool ok=f && fread(p,1,n,f)==n && fgetc(f)==EOF;
 if(f)fclose(f);
 ok=ok && (in_backups(p,n) || (history_add(key,HIST_SAVE,".sav",p,n) && in_backups(p,n)));
 if(ok){
  memset(p+n,ops->battery_fill,ram_bytes-n);safe_format_t fmt=battery_format();
  ok=safe_restore(battery_path,&fmt,p,NULL,NULL);
 }
 if(ok){memcpy(ram,p,ram_bytes);durable=true;}
 free(p);
 {char line[96];snprintf(line,sizeof(line),"%zu-byte battery %s",n,ok?"used, padded (original in Backups)":"NOT used");save_log(line);}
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
 bb_save_damage d={.clock=clock};hist_entry_t e;size_t n=0;
 d.backup=!clock && battery_backup(&e);
 if(d.backup)d.when=e.when;
 d.foreign=!clock && foreign_size(&n);
 int answer=damage_ask(&d);
 if(answer==BB_DAMAGE_BACK || (answer==BB_DAMAGE_USE && !d.foreign))return false;
 if(answer==BB_DAMAGE_USE){
  if(!use_foreign(ram,n))return false;
  notice("Using that save. The original is in Backups.");
  return true;
 }
 if(answer==BB_DAMAGE_RESTORE && d.backup){
  /* written and read back before the damaged file goes (safe_restore): a cut leaves the question
   * or the restored save, never a blank start; "put back" only once it is the save */
  safe_format_t fmt=battery_format();void *copy=safe_load(e.path,&fmt,0,NULL);
  bool read=copy!=NULL,ok=read && safe_restore(battery_path,&fmt,copy,NULL,NULL);
  if(ok){memcpy(ram,copy,ram_bytes);durable=true;}
  safe_release(copy);
  if(!ok){snprintf(damage_error,sizeof(damage_error),"%s",read?"The backup could not be put back. Check the SD card.":"The backup could not be read. Check the SD card.");return false;}
  save_log("damaged battery: the newest backup put back");
  notice("Game save put back from Backups.");
  return true;
 }
 if(!safe_set_aside(path)){snprintf(damage_error,sizeof(damage_error),"%s","The damaged save could not be set aside. Check the SD card.");return false;}
 save_log(clock?"damaged clock: starts over":"damaged battery: started empty");
 notice(clock?"The game clock starts over.":"Started with an empty game save.");
 return true;
}
/* No copy of a battery/clock file came back (safe_load's outcome): only "no such file" starts
 * empty; a damaged one asks the player; a file the SD card could not read (or no memory) stops
 * the game before anything can be written over it. */
typedef enum {START_EMPTY,START_FAIL,START_DECLINED} start_t;
static start_t start_without(const char *path,bool clock,void *ram,safe_outcome_t outcome)
{
 switch(outcome){
 case SAFE_ABSENT:return START_EMPTY;
 case SAFE_DAMAGED:return damaged_choice(path,clock,ram)?START_EMPTY:damage_error[0]?START_FAIL:START_DECLINED;
 default:
  {char line[96];snprintf(line,sizeof(line),"%s could not be read: not started",clock?"clock":"battery");save_log(line);}
  return START_FAIL;
 }
}
bool bb_save_begin(const bb_save_config *c,char *error,size_t cap)
{
 safe_set_stream_checks(streamed);
#ifdef BB_PICTURE_LOSS_KEEP
 picture_loss=picture_loss_next;picture_loss_next=false;   /* this session's, and no later one inherits it */
#endif
 damage_error[0]=0;
 if(!bb_save_settle_timeout(0)){
  if(error && cap)snprintf(error,cap,"Still saving. Try again in a moment.");
  return false;
 }
 if(bb_save_final_failed()){   /* the shell asks the player first (bb_platform_final_save) */
  if(error && cap)snprintf(error,cap,"The last game's save is not on the SD card yet. Check the card.");
  return false;
 }
 if(ops || !c || !c->system || !c->system->save)return false;
 config=*c;ops=c->system->save;durable=rtc_durable=poisoned=stopped=playing=false;refusal=refusal_brief=NULL;sync_ok=true;cont_fresh=cont_hold=false;
 if(!ops->state_size || !ops->state_save || !ops->state_load)goto fail;
 if(ops->state_owner){
  if(c->verified_owner)memcpy(state_owner,c->verified_owner,sizeof(state_owner));
  else if(!c->key || !ops->state_owner(c->key,state_owner))goto fail;
 }
 if(!c->key || !c->battery_path || !c->state_base ||
  (c->history_key?snprintf(key,sizeof(key),"%s",c->history_key):
   snprintf(key,sizeof(key),"%s-%s",c->system->id,c->key))>=(int)sizeof(key) ||
  snprintf(battery_path,sizeof(battery_path),"%s",c->battery_path)>=(int)sizeof(battery_path) ||
  snprintf(state_base,sizeof(state_base),"%s",c->state_base)>=(int)sizeof(state_base))goto fail;
 core_bytes=ops->state_size();ram_bytes=0;void *ram=NULL;
 legacy_core_bytes=ops->legacy_state_size?ops->legacy_state_size():0;
 if(legacy_core_bytes>=core_bytes)legacy_core_bytes=0;
 if(ops->battery)ops->battery(&ram,&ram_bytes);
 rtc_bytes=ops->rtc_size?ops->rtc_size():0;
 if(!core_bytes || core_bytes>32*1024*1024 || ram_bytes>1024*1024 ||
  (ram_bytes && !ram) || rtc_bytes>244 || (rtc_bytes && (!ops->rtc_get || !ops->rtc_set)))goto fail;
 snapshot_bytes=ram_bytes+1+(rtc_bytes?12+rtc_bytes:0);
 pending=calloc(1,snapshot_bytes);saved_rtc=rtc_bytes?malloc(12+rtc_bytes):NULL;
 thumb=c->picture?c->picture_buffer:NULL;   /* NULL: no pictures */
 if(!pending || (rtc_bytes && !saved_rtc))goto fail;
 if(rtc_bytes){
  /* Battery path ends .sav; keep legacy .rtc beside it. */
  size_t n=strlen(battery_path);if(n<4 || strcmp(battery_path+n-4,".sav"))goto fail;
  snprintf(rtc_path,sizeof(rtc_path),"%.*s.rtc",(int)n-4,battery_path);
  safe_format_t fmt=rtc_format();safe_info_t info;void *p=safe_startup_load(rtc_path,&fmt,&info);
  if(p){
   rtc_words v;memcpy(&v,(char *)p+8,rtc_bytes);bool ok=ops->rtc_set(&v,rtc_bytes);
   if(ok){memcpy(saved_rtc,p,fmt.size);rtc_durable=true;if(info.from!=SAFE_CURRENT)safe_repair(rtc_path,&fmt,p,info.from);}
   safe_release(p);if(!ok)goto fail;
  }else switch(start_without(rtc_path,true,NULL,info.outcome)){case START_FAIL:goto fail;case START_DECLINED:goto declined;default:break;}
 }
 if(ram_bytes){
  safe_format_t fmt=battery_format();safe_info_t info;void *p=safe_startup_load(battery_path,&fmt,&info);
  if(p){memcpy(ram,p,ram_bytes);durable=true;if(info.from!=SAFE_CURRENT){safe_repair(battery_path,&fmt,p,info.from);notice("Battery save restored from backup.");}safe_release(p);}
  else switch(start_without(battery_path,false,ram,info.outcome)){case START_FAIL:goto fail;case START_DECLINED:goto declined;default:break;}
  durable_crc=crc32(0,ram,ram_bytes);
 }
 writer=(ram_bytes || rtc_bytes)?save_writer_start(snapshot_bytes,persist,c->writer_core):NULL;
 live=true;
 return true; /* Thread/allocation failure has the proven synchronous fallback. */
fail:
 free(pending);free(saved_rtc);pending=saved_rtc=NULL;thumb=NULL;ops=NULL;
 if(error && cap)snprintf(error,cap,"%s",damage_error[0]?damage_error:"Could not read the save files. Keep them and check the SD card.");
 return false;
declined:   /* the player went back at the damaged-save question: nothing changed, no error */
 free(pending);free(saved_rtc);pending=saved_rtc=NULL;thumb=NULL;ops=NULL;
 if(error && cap)error[0]=0;
 return false;
}
