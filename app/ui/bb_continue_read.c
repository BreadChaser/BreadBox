/* Read Continue points from the card without opening a save session. */
#include "bb_save.h"
#include "bb_final.h"
#include "bb_paths.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_slot_store.h"
#include <stdio.h>
#include <stdlib.h>
/* Weak here only: host suites link this reader without the folder code (then: Slot 1). The app always has it. */
extern bool bbp_slot_peek(const char *folder, bb_slot_manifest *out) __attribute__((weak));
/* The slot whose Continue point the last check read (1..3; 0: none was a folder's): Home's pills start there. */
static unsigned continue_slot_seen;
/* The Continue point that check read (its base path and checksum): its own picture is beside it (base.thm). */
static char *continue_seen_base;   /* heap, from the first check that reads one (the late zeroed area is nearly full) */
static uint32_t continue_seen_crc;
static unsigned continue_used_seen;   /* 0x80 | the occupied slots' bits when a Slots.ini was read */
unsigned bb_continue_slot_seen(bool reset)
{ unsigned n=__atomic_load_n(&continue_slot_seen,__ATOMIC_ACQUIRE); if(reset){__atomic_store_n(&continue_slot_seen,0,__ATOMIC_RELEASE);if(continue_seen_base)continue_seen_base[0]=0;continue_used_seen=0;} return n; }
unsigned bb_continue_used_seen(void){return continue_used_seen;}
void bb_continue_slot_note(unsigned slot,unsigned used){continue_used_seen=used;__atomic_store_n(&continue_slot_seen,slot,__ATOMIC_RELEASE);}   /* a system's own read (PlayStation) */
const char *bb_continue_seen_state(uint32_t *crc){*crc=continue_seen_crc;return continue_seen_base && continue_seen_base[0]?continue_seen_base:NULL;}   /* the reading thread's */
static __attribute__((noinline)) void continue_seen(const char *base,uint32_t crc)
{if(!continue_seen_base)continue_seen_base=malloc(512);if(continue_seen_base)snprintf(continue_seen_base,512,"%s",base);continue_seen_crc=crc;}
#define CONTINUE_SEEN(base,crc) continue_seen(base,crc)
#else
#define CONTINUE_SEEN(base,crc) ((void)0)
#endif
#include "bb_state_disk.h"
#include "cold_code.h"
#include "safefile.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>
#include <unistd.h>
#include <zlib.h>

#ifdef __3DS__
BB_MENU_OBJECT_TEXT_CONST;
#endif

bool bb_save_time_write(const char *path,uint32_t crc,uint32_t saved)
{
 char p[544];uint32_t stamp[2]={crc,saved};
 if(snprintf(p,sizeof(p),"%s.time",path)>=(int)sizeof(p))return false;
 return safe_write_sidecar(p,stamp,sizeof(stamp));
}
static uint32_t stamp_check(const point_times *pair)
{return crc32(0,(const Bytef *)pair,offsetof(point_times,check));}

static bb_point_stamp read_time(const char *p,bool previous)
{
 point_times pair={0};
 FILE *f=fopen(p,"rb");if(!f)return (bb_point_stamp){0};
 size_t n=fread(&pair,1,sizeof(pair),f);
 bool ok=fgetc(f)==EOF && !ferror(f);
 if(fclose(f) || !ok)return (bb_point_stamp){0};
 if(n==2*sizeof(uint32_t) && !previous)return pair.current;
 if(n!=sizeof(pair) || pair.check!=stamp_check(&pair))return (bb_point_stamp){0};
 return previous?pair.previous:pair.current;
}

bb_point_stamp bb_point_time(const char *path,bool previous)
{
 char p[544];
 if(snprintf(p,sizeof(p),"%s.time",path)>=(int)sizeof(p))return (bb_point_stamp){0};
 return read_time(p,previous);
}

/* Before the paired stamp, the previous Continue had its own rotated sidecar. */
bb_point_stamp bb_point_backup_time(const char *path)
{
 char p[544],backup[SAFE_PATH_CAP];
 if(snprintf(p,sizeof p,"%s.time",path)>=(int)sizeof p || !safe_candidate_path(backup,p,SAFE_BACKUP))
  return (bb_point_stamp){0};
 return read_time(backup,false);
}

uint32_t bb_state_read_stamp(const char *path,uint32_t crc)
{
 bb_point_stamp stamp=bb_point_time(path,false);
 return stamp.crc==crc?stamp.saved:0;
}
uint32_t bb_save_time(const char *path,const char *magic)
{
 bb_state_header h;FILE *f=fopen(path,"rb");
 bool ok=f && fread(&h,1,sizeof(h),f)==sizeof(h);if(f)fclose(f);
 return ok && !memcmp(h.magic,magic?magic:"BBSTATE1",8)?bb_state_read_stamp(path,h.crc):0;
}
#if BB_PROGRESS_PATHS
#define CONTINUE_TAIL BB_MENU_CODE
#else
#define CONTINUE_TAIL
#endif
CONTINUE_TAIL static int continue_path(char *out, size_t cap, const bb_system_t *system,
 const bb_content_id *id, const char *progress_dir)
{
 bbp_game game = {.system=system->id, .key=id->key};
#if BB_PROGRESS_PATHS
 game.progress_dir=progress_dir;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 /* Save Slots: before this run bound the game, its Continue is the one of the Active slot. */
 unsigned number=BBP_FIRST_PLAYTHROUGH;uint32_t generation;bb_slot_manifest m;
 if(progress_dir && !bbp_bound_playthrough(progress_dir,&number,&generation)){
  if(bbp_slot_peek && bbp_slot_peek(progress_dir,&m)){
   number=bb_slot_active(&m);
   const bbp_playthrough slot={&game,number,m.slot[number-1].generation};
   continue_used_seen=0x80;
   for(unsigned i=0;i<BBP_PLAYTHROUGH_COUNT;i++)if(m.slot[i].generation)continue_used_seen|=1u<<i;
   if(!slot.generation)return -1;   /* every slot deleted: no Continue, no slot */
   continue_slot_seen=number;
   return bbp_playthrough_path(out,cap,BBP_CONTINUE,&slot,0,NULL);
  }
  char ini[520];struct stat st;   /* Slots.ini there but unreadable: no Continue, no slot guessed */
  if(snprintf(ini,sizeof(ini),"%s/" BBP_SLOT_MANIFEST_NAME,progress_dir)<(int)sizeof(ini) && (!stat(ini,&st) || errno!=ENOENT))return -1;   /* or not known */
 }
 if(progress_dir)continue_used_seen=0x80 | (1u<<(number-1));
 continue_slot_seen=number;   /* reached: the slot shown (a game without Slots.ini or a folder: the implicit Slot 1) */
#endif
#else
 (void)progress_dir;
#endif
 return bbp_path(out,cap,BBP_CONTINUE,&game,0,NULL);
}

CONTINUE_TAIL static bool read_continue(const bb_system_t *system,const bb_content_id *id,const char *progress_dir,
 uint32_t *saved,bool (*cancel)(void *),void *arg)
{
 if(!system || !system->save || !id || !id->key[0])return false;
 if(cancel && cancel(arg))return false;
 char base[512];
 int n=continue_path(base,sizeof(base),system,id,progress_dir);
 if(n<0 || n>=(int)sizeof(base))return false;
 const char *magic=system->save->state_magic?system->save->state_magic:"BBSTATE1";
 unsigned char owner[BB_STATE_OWNER_BYTES];
 bool strong=system->save->state_owner!=NULL;
 if(strong && !system->save->state_owner(id->key,owner))return false;
 bool gap=false;
 for(safe_source_t step=SAFE_CURRENT;step<=SAFE_TEMP;step++){
  safe_source_t from=safe_order(step,gap);
  char path[SAFE_PATH_CAP];bb_state_header h;struct stat st;
  if((cancel && cancel(arg)) || !safe_candidate_path(path,base,from))return false;
  FILE *f=fopen(path,"rb");if(!f){if(from==SAFE_CURRENT && errno==ENOENT)gap=true;continue;}
  bool ok=!fstat(fileno(f),&st) && fread(&h,1,sizeof(h),f)==sizeof(h) &&
   bb_state_header_layout_ok(&h,(uint64_t)st.st_size,magic,strong?2u:1u) && (!id->crc || h.identity==id->crc);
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
  if(ok){if(saved)*saved=bb_save_time(path,magic);if(from==SAFE_CURRENT)CONTINUE_SEEN(base,h.crc);return true;}
 }
 return false;
}
/* Only the experimental adapters can pass a verified folder. */
#if BB_PROGRESS_PATHS
#define ROUTED_READ
#else
#define ROUTED_READ static
#endif

CONTINUE_TAIL ROUTED_READ bool bb_save_continue_read_at(const bb_system_t *system,const bb_content_id *id,const char *progress_dir,
 uint32_t *saved,bool (*cancel)(void *),void *arg)
{
 if(!bb_final_read_begin(cancel,arg))return false;
 bool ok=read_continue(system,id,progress_dir,saved,cancel,arg);
 bb_final_read_end();
 return ok;
}

CONTINUE_TAIL ROUTED_READ bool bb_save_continue_peek_at(const bb_system_t *system,const bb_content_id *id,const char *progress_dir,
 const unsigned char *owner,uint32_t content_bytes,uint32_t *saved,bool (*cancel)(void *),void *arg)
{
 char base[512];bool found=false;
 int n=continue_path(base,sizeof(base),system,id,progress_dir);
 if(n<0 || n>=(int)sizeof(base) || !bb_final_read_begin(cancel,arg))return false;
 bool gap=false;
 for(safe_source_t step=SAFE_CURRENT;step<=SAFE_TEMP;step++){
  safe_source_t from=safe_order(step,gap);
  char path[SAFE_PATH_CAP];bb_state_header h;
  unsigned char digest[BB_STATE_OWNER_BYTES + 1];
  if((cancel && cancel(arg)) || !safe_candidate_path(path,base,from))break;
  int fd=open(path,O_RDONLY);if(fd<0){if(from==SAFE_CURRENT && errno==ENOENT)gap=true;continue;}
  bool ok=read(fd,&h,sizeof(h))==sizeof(h) && !memcmp(h.magic,system->save->state_magic,8) &&
   h.version==2 && h.bytes && h.bytes<=33*1024*1024 && h.content_bytes==content_bytes && h.identity==id->crc &&
   lseek(fd,sizeof(h)+h.bytes,SEEK_SET)==(off_t)(sizeof(h)+h.bytes) &&
   read(fd,digest,sizeof(digest))==BB_STATE_OWNER_BYTES && !memcmp(digest,owner,BB_STATE_OWNER_BYTES);
  if(close(fd))ok=false;
  if(ok){if(saved)*saved=bb_state_read_stamp(path,h.crc);if(from==SAFE_CURRENT)CONTINUE_SEEN(base,h.crc);found=true;break;}
 }
 bb_final_read_end();
 return found;
}

CONTINUE_TAIL bool bb_save_continue_read(const bb_system_t *system,const bb_content_id *id,uint32_t *saved,bool (*cancel)(void *),void *arg)
{
 return bb_save_continue_read_at(system,id,NULL,saved,cancel,arg);
}
/* The Continue point once every queued save has landed (bb_save.c's writer). */
bool bb_save_continue(const bb_system_t *system,const bb_content_id *id,uint32_t *saved)
{
 bb_save_settle();
 return bb_save_continue_read(system,id,saved,NULL,NULL);
}

CONTINUE_TAIL bool bb_save_continue_peek(const bb_system_t *system,const bb_content_id *id,const unsigned char *owner,
 uint32_t content_bytes,uint32_t *saved,bool (*cancel)(void *),void *arg)
{
 return bb_save_continue_peek_at(system,id,NULL,owner,content_bytes,saved,cancel,arg);
}
