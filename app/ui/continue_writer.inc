/* Immutable state tickets and their pictures, owned by bb_save.c. */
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
enum { POINT_OTHER, POINT_EXIT, POINT_TIMER, POINT_PAUSE, POINT_HOME, POINT_SLEEP, POINT_NUMBERED };
static unsigned char event_kind BB_LATE_BSS;
void bb_save_suspend_event(bool home,bool sleep)
{event_kind=home?POINT_HOME:sleep?POINT_SLEEP:POINT_EXIT;}
static unsigned char point_kind[BB_FINAL_SLOTS] BB_LATE_BSS;
#if defined(__3DS__) && BB_DEV_REMOTE
static u64 picture_ms BB_LATE_BSS;
#endif
static state_job *quit_state BB_LATE_BSS;   /* unpublished until the final battery is durable */
static void quit_state_take(state_job *j)
{if(quit_state)bb_final_drop(quit_state->ticket);quit_state=j;}
#ifdef BB_PICTURE_LOSS_KEEP
/* Per-job picture loss flags stay outside the pinned job array. The older picture stays with its own state. */
static bool job_picture_lost[BB_FINAL_SLOTS] BB_LATE_BSS;
#define PICTURE_LOST(j) job_picture_lost[(j)-jobs]
#endif
static void state_job_done(void *arg,bool ok)
{
 state_job *j=arg;
 if(ok){
#if defined(__3DS__) && (!defined(BB_DEV_REMOTE) || BB_DEV_REMOTE)
  u64 t0=osGetTime();
#endif
  unsigned kind=point_kind[j->ticket];
  if(kind>=POINT_NUMBERED){numbered_saved(j->path,kind-POINT_NUMBERED);kind=POINT_OTHER;}
  if(kind)history_publish_stamp(j->path,(bb_point_stamp){j->crc,j->now,kind-POINT_EXIT},bb_point_time);
  else bb_save_time_write(j->path,j->crc,j->now);
#if defined(__3DS__) && (!defined(BB_DEV_REMOTE) || BB_DEV_REMOTE)
  u64 t1=osGetTime();
#endif
  char p[544];
  if(snprintf(p,sizeof(p),"%s.thm",j->path)<(int)sizeof(p)){
   if(j->thumb)safe_write_sidecar(p,j->thumb,j->thumb_size);
#ifdef BB_PICTURE_LOSS_KEEP
   else if(!PICTURE_LOST(j))safe_remove(p);
#else
   else safe_remove(p);
#endif
  }
#if defined(__3DS__) && (!defined(BB_DEV_REMOTE) || BB_DEV_REMOTE)
  {extern void log_printf(const char *,...);log_printf("save: sidecars time=%llu ms thumb=%llu ms\n",t1-t0,osGetTime()-t1);}
#endif
 }
 free(j->thumb);j->thumb=NULL;
}
static void state_job_run(void *arg)
{state_job *j=arg;(void)bb_final_write(j->ticket);}
#if defined(__3DS__) || defined(SAVE_LINEAR_TEST)
/* The final writer marks the emergency snapshot released. Only the main thread uses the linear allocator. */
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
/* Game Boy postcard pictures use layout gaps. A failed capture keeps the older picture file. */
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
   PICTURE_LOST(j)=true;bb_writer_log(log_continue_no_picture);
   if(!numbered)notice(BB_NOTICE_NO_PICTURE);   /* numbered postcards report after the write */
  }
 }
}
#endif
/* Capture a final-file job with an optional picture. Return NULL on failure, with no notice if quiet. */
static state_job *state_take(unsigned slot,bool quiet)
{
 safe_format_t fmt=state_format();char path[512];
 if(!slot_path(slot,path,sizeof(path))){
  bb_writer_log("could not capture state: no slot path");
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
 if(!h){bb_writer_log("could not capture state: no snapshot memory");return NULL;}
 if(release!=free)bb_writer_log("capturing state in linear memory");
 size_t len=0;void *ram=NULL;
 bool serialized=ops->state_save(h+1,core_bytes,&len) && len==core_bytes;
 if(!serialized || (ram_bytes && !battery(&ram))){
  bb_writer_log(serialized?"could not capture state: no battery memory":"could not capture state: serialization failed");
  release(h);if(!quiet)notice("Could not make the Continue point.");return NULL;
 }
 if(ram_bytes)battery_pin_image_copy((unsigned char *)(h+1)+core_bytes,ram,ram_bytes);
 state_seal(h);
 uint32_t now=(uint32_t)time(NULL);
 /* Use the stable identity so a valid older Continue can be backed up even when its payload CRC differs. */
 safe_format_t owned_fmt={.size=fmt.size,.head=offsetof(state_header,crc),.valid=job_header_valid,
  .deep=slot==BB_SLOT_CONTINUE?continue_payload:payload_valid,.legacy_size=fmt.legacy_size};
 bool numbered=bb_slot_card((int)slot)>=0;
 int ticket=bb_final_take_with_release(path,numbered?&fmt:&owned_fmt,h,now,numbered?0:offsetof(state_header,crc),release);
 if(ticket<0){
  bb_writer_log("could not capture state: final-write queue is full");
  release(h);if(!quiet)notice("Could not make the Continue point.");return NULL;
 }
 state_job *j=&jobs[ticket];   /* free: its ticket's last owner was told (written or let go) */
 point_kind[ticket]=numbered?POINT_NUMBERED+slot:slot==BB_SLOT_CONTINUE?POINT_EXIT:POINT_OTHER;
 memset(j,0,sizeof(*j));
 strcpy(j->path,path);j->h=h;j->size=fmt.size;j->crc=h->crc;j->now=now;j->ticket=ticket;
#if defined(__3DS__) && BB_DEV_REMOTE
 u64 started=osGetTime();
#endif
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
#if defined(__3DS__) && BB_DEV_REMOTE
 picture_ms=osGetTime()-started;
#endif
 bb_final_after(j->ticket,state_job_done,j);
 return j;
}
