#include "ui.h"
#include "ui_pause.h"
#include "theme.h"
#include "cold_code.h"
#include "app_paths.h"
#include "platform_video.h"
#include "app_log.h"
#include "ui_terms.h"
#include "bb_save.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <zlib.h>
#ifndef __3DS__
#include <dirent.h>
#include <errno.h>
#endif
#include "components/notice_bar.inc"

extern void log_printf(const char *,...) __attribute__((weak));

// "No internet": the footer with a struck-out signal, no words. The covers say it once a session (covers_offline_frames).
BB_MENU_CODE void ui_notice_offline(int frames)
{
 if(frames<=0)return;
 notice_bar_signal_draw(frames>UI_NOTICE_FADE?UI_ALPHA_OPAQUE:frames*UI_ALPHA_OPAQUE/UI_NOTICE_FADE);
}

PSX3D_COLD void ui_notice_bar(const char *s,int frames)
{
 if(frames<=0 || !s || !*s)return;
 int alpha=frames>UI_NOTICE_FADE?UI_ALPHA_OPAQUE:frames*UI_ALPHA_OPAQUE/UI_NOTICE_FADE;
 notice_bar_draw(s,alpha);
}

// The staging name is never a published record. The two numbered names are
// rotated without changing the newest one until its replacement is published.
#define NOTICE_NAME BBP_NOTICE_NAME
enum { NOTICE_LEGACY, NOTICE_A, NOTICE_B, NOTICE_STAGE, NOTICE_FILES };
static const char logs_notice_paths[NOTICE_FILES][sizeof(BBP_NOTICE_FILE ".stage")]
 __attribute__((section(".bb_menu.text.logs_notice_paths"))) = {
 BBP_NOTICE_FILE, BBP_NOTICE_FILE ".1",
 BBP_NOTICE_FILE ".2", BBP_NOTICE_FILE ".stage"
};
static const char notice_paths[NOTICE_FILES][sizeof(BBP_LEGACY_NOTICE_FILE ".stage")] BB_MENU_TEXT_CONST = {
 BBP_LEGACY_NOTICE_FILE, BBP_LEGACY_NOTICE_FILE ".1",
 BBP_LEGACY_NOTICE_FILE ".2", BBP_LEGACY_NOTICE_FILE ".stage"
};
static const char *notice_path(int file, bool legacy)
{
 return legacy?notice_paths[file]:logs_notice_paths[file];
}
static const char postcard_failure_store_log[] BB_MENU_TEXT_CONST = "save: could not keep the postcard failure notice\n";
static const char postcard_failure_unknown[] BB_MENU_CONST = UI_PC_CHECK_SD;
enum {
 POSTCARD_FAILURE_FRAMES = 180, NOTICE_TRIES = 3,
 NOTICE_MAGIC = 0x314e4242, NOTICE_WORDING = 1, NOTICE_DISMISSED = 2,
 NOTICE_HAS_RETIREMENT = 4, NOTICE_GAME_BYTES = 488
};

// Both the 3DS and host fixtures use little endian. All bytes before crc,
// including the save namespace and the retirement watermark, are covered.
typedef struct {
 uint32_t magic, seq, retired;
 uint8_t slot, flags, reserved[2];
 char game[NOTICE_GAME_BYTES];
 uint32_t crc;
} notice_record;
_Static_assert(sizeof(notice_record)==508 && offsetof(notice_record,crc)==504,"notice record layout");

typedef struct {
 unsigned present;
 int newest;
 notice_record record;
} notice_scan;

typedef struct {
 uint32_t seq, crc;
 int source;   // zero means there is no remembered record
 uint8_t slot;
 bool live;
} notice_ref;

static notice_ref postcard_failure_kept BB_LATE_BSS;
static notice_ref postcard_failure_seen BB_LATE_BSS;
static notice_record postcard_failure_pending BB_MENU_BSS;
static bool postcard_failure_waiting BB_LATE_BSS;
static bool postcard_failure_expire BB_LATE_BSS;
static bool postcard_failure_retire BB_LATE_BSS;
static bool postcard_failure_match_retry BB_LATE_BSS;
static bool postcard_failure_cleanup BB_LATE_BSS;
static bool postcard_failure_migration_pending BB_LATE_BSS;
static time_t postcard_failure_retry_at BB_LATE_BSS;
// Negative: archive wording. Above the usual frame count: check the SD card.
static int postcard_failure_frames BB_LATE_BSS;
static bool postcard_failure_second_eye BB_LATE_BSS;
extern bool gfxIs3D(void) __attribute__((weak));

#ifdef __3DS__
static const char notice_dir[] BB_MENU_TEXT_CONST = BBP_ROOT_PATH;
static const char logs_notice_dir[] __attribute__((section(".bb_menu.text.logs_notice_dir"))) =
 BBP_ROOT_PATH BBP_LOGS_REL;

// Use the kernel directory result directly: the stdio adapter reports EOF
// as ENOENT, which is also how it translates a missing SD archive entry.
static __attribute__((noinline, optimize("Oz"), section(".bb_menu.text.sd_notice_list"))) bool notice_list(unsigned *present,bool legacy)
{
 FS_Archive archive;
 if(R_FAILED(FSUSER_OpenArchive(&archive,ARCHIVE_SDMC,fsMakePath(PATH_EMPTY,""))))return false;
 Handle dir;
 bool ok=R_SUCCEEDED(FSUSER_OpenDirectory(&dir,archive,fsMakePath(PATH_ASCII,legacy?notice_dir:logs_notice_dir)));
 if(ok){
  FS_DirectoryEntry entries[8];
  for(;;){
   u32 count;
   ok=R_SUCCEEDED(FSDIR_Read(dir,&count,8,entries));
   if(ok && count>8)ok=false;
   if(!ok || !count)break;
   for(u32 i=0;i<count;i++){
    char name[sizeof(NOTICE_NAME ".stage")];
    size_t j=0;
    for(;j<sizeof(name) && entries[i].name[j] && entries[i].name[j]<128;j++){
     u16 c=entries[i].name[j];
     name[j]=(char)(c>='A' && c<='Z'?c+('a'-'A'):c);
    }
    if(j==sizeof(name) || entries[i].name[j])continue;
    name[j]=0;
    for(int k=0;k<NOTICE_FILES;k++)
     if(!strcmp(name,notice_path(k,legacy)+(legacy?sizeof(BBP_ROOT):sizeof(BBP_LOGS_DIR))))*present|=1u<<k;
   }
  }
  ok=R_SUCCEEDED(FSDIR_Close(dir)) && ok;
 }
 return R_SUCCEEDED(FSUSER_CloseArchive(archive)) && ok;
}
#else
static __attribute__((noinline, optimize("Oz"), section(".bb_menu.text.sd_notice_list"))) bool notice_list(unsigned *present,bool legacy)
{
 DIR *dir=opendir(legacy?BBP_ROOT:BBP_LOGS_DIR);
 if(!dir)return false;
 struct dirent *entry;
 while((errno=0,(entry=readdir(dir))))
  for(int k=0;k<NOTICE_FILES;k++)
   if(!strcmp(entry->d_name,notice_path(k,legacy)+(legacy?sizeof(BBP_ROOT):sizeof(BBP_LOGS_DIR))))*present|=1u<<k;
 bool ok=errno==0;
 return closedir(dir)==0 && ok;
}
#endif

static __attribute__((noinline, optimize("Oz"), section(".bb_menu.text.sd_notice_bytes"))) bool notice_bytes(int file,unsigned char *bytes,size_t cap,size_t *len,bool legacy)
{
 for(int attempt=0;attempt<NOTICE_TRIES;attempt++){
  FILE *f=fopen(notice_path(file,legacy),"rb");
  if(!f)continue;
  *len=fread(bytes,1,cap,f);
  bool ok=!ferror(f);
  if(fclose(f)==0 && ok)return true;
 }
 return false;
}

static BB_MENU_CODE uint32_t notice_crc(const notice_record *record)
{
 return crc32(0,(const unsigned char *)record,offsetof(notice_record,crc));
}

static BB_MENU_CODE __attribute__((optimize("Oz"))) bool notice_decode(int file,notice_record *record,bool legacy)
{
 unsigned char bytes[sizeof(*record)+1];
 size_t len;
 if(!notice_bytes(file,bytes,sizeof(bytes),&len,legacy))return false;
 if(file==NOTICE_LEGACY){
  if(len>2 || (len && bytes[0]>1) || (len==2 && bytes[1]>BB_SLOT_LAST+1))return false;
  record->flags=len?bytes[0]:0;
  record->slot=len==2?bytes[1]:0;
  record->crc=crc32(0,bytes,len);
  return true;
 }
 if(len!=sizeof(*record))return false;
 memcpy(record,bytes,len);
 return record->magic==NOTICE_MAGIC && record->crc==notice_crc(record) &&
  !(record->flags&~(NOTICE_WORDING|NOTICE_DISMISSED|NOTICE_HAS_RETIREMENT)) &&
  (!(record->flags&NOTICE_DISMISSED) ||
   ((record->flags&NOTICE_HAS_RETIREMENT) && record->seq==record->retired+1)) &&
  !record->reserved[0] && !record->reserved[1] &&
  record->slot<=BB_SLOT_LAST+1 && memchr(record->game,0,sizeof(record->game));
}

// Two consecutive generations can straddle zero. Equal, different records
// and a half-range separation cannot be ordered without guessing.
static BB_MENU_CODE __attribute__((optimize("Oz"))) bool notice_read(notice_scan *scan,bool legacy)
{
 *scan=(notice_scan){.newest=-1};
 if(!notice_list(&scan->present,legacy))return false;
 bool ok=true;
 for(int file=NOTICE_LEGACY;file<NOTICE_STAGE;file++){
  if(!(scan->present&(1u<<file)))continue;
  notice_record current={0};
  if(!notice_decode(file,&current,legacy)){ok=false;continue;}
  if(scan->newest>NOTICE_LEGACY){
   uint32_t delta=current.seq-scan->record.seq;
   if(!delta){
    if(memcmp(&current,&scan->record,sizeof(current)))ok=false;
    continue;
   }
   if(delta>=UINT32_C(0x80000000)){
    if(delta==UINT32_C(0x80000000))ok=false;
    continue;
   }
  }
  scan->newest=file;
  scan->record=current;
 }
 return ok;
}

static BB_MENU_CODE notice_ref notice_reference(const notice_scan *scan)
{
 if(scan->newest<0)return (notice_ref){0};
 return (notice_ref){.seq=scan->record.seq,.crc=scan->record.crc,.source=scan->newest+1,
  .slot=scan->record.slot,.live=!(scan->record.flags&NOTICE_DISMISSED)};
}

static BB_MENU_CODE bool notice_same(const notice_ref *ref,const notice_scan *scan)
{
 return ref->source && scan->newest>=0 &&
  (ref->source==NOTICE_LEGACY+1)==(scan->newest==NOTICE_LEGACY) &&
  ref->seq==scan->record.seq && ref->crc==scan->record.crc;
}

// A verified publication can fail to read later. Do not act on a rollback
// of a generation this process already saw, even after the SD recovers.
static BB_MENU_CODE bool notice_at_least(const notice_scan *scan)
{
 const notice_ref *last=&postcard_failure_seen;
 if(!last->source || notice_same(last,scan))return true;
 if(scan->newest<=NOTICE_LEGACY)return false;
 if(last->source==NOTICE_LEGACY+1)return true;
 uint32_t delta=scan->record.seq-last->seq;
 return delta && delta<UINT32_C(0x80000000);
}

static BB_MENU_CODE __attribute__((optimize("Oz"))) bool notice_latest(notice_scan *scan)
{
 if(!notice_read(scan,false) || !notice_at_least(scan))return false;
 postcard_failure_seen=notice_reference(scan);
 return true;
}

static BB_MENU_CODE bool notice_stage_bytes(const notice_scan *scan,const void *record,size_t size)
{
 unsigned char bytes[sizeof(notice_record)+1];
 size_t len;
 if((scan->present&(1u<<NOTICE_STAGE)) && !notice_bytes(NOTICE_STAGE,bytes,sizeof(bytes),&len,false))
  return false;
 FILE *f=fopen(logs_notice_paths[NOTICE_STAGE],"w+b");
 if(!f)return false;
 bool ok=fwrite(record,1,size,f)==size && !fflush(f) && !fsync(fileno(f)) &&
  !fseek(f,0,SEEK_SET) && fread(bytes,1,sizeof(bytes),f)==size && !ferror(f) &&
  !memcmp(bytes,record,size);
 return fclose(f)==0 && ok;
}

static BB_MENU_CODE __attribute__((optimize("Oz"))) bool notice_publish(notice_scan *scan,notice_record *next)
{
 int target=scan->newest==NOTICE_A?NOTICE_B:NOTICE_A;
 next->magic=NOTICE_MAGIC;
 next->seq=scan->newest<=NOTICE_LEGACY?1:scan->record.seq+1;
 next->crc=notice_crc(next);
 if(!notice_stage_bytes(scan,next,sizeof(*next)))return false;
 // A previous cleanup error can leave a legacy file beside a numbered
 // record. Retain at most two published names, including the new one.
 if(scan->newest>NOTICE_LEGACY && (scan->present&(1u<<NOTICE_LEGACY))){
  if(remove(logs_notice_paths[NOTICE_LEGACY]))return false;
  scan->present&=~(1u<<NOTICE_LEGACY);
 }
 // The 3DS stdio rename may delete an existing destination. Prove it was
 // absent, or remove the inspected inactive name explicitly after verification.
 if((scan->present&(1u<<target)) && remove(logs_notice_paths[target]))return false;
 if(rename(logs_notice_paths[NOTICE_STAGE],logs_notice_paths[target]))return false;
 scan->present=(scan->present&~(1u<<NOTICE_STAGE))|(1u<<target);
 scan->newest=target;
 scan->record=*next;
 postcard_failure_kept=postcard_failure_seen=notice_reference(scan);
 return true;
}

static BB_MENU_CODE bool notice_retry_ready(void)
{
 struct timespec now;
 if(clock_gettime(CLOCK_MONOTONIC,&now))return false;
 if(now.tv_sec<postcard_failure_retry_at)return false;
 postcard_failure_retry_at=now.tv_sec+2;
 return true;
}

static BB_MENU_CODE void notice_clean(const notice_scan *scan)
{
 // Keep the tombstone even when there is nothing left to remove. A later
 // publication carries its watermark. A retry must read every name anew.
 unsigned older=(scan->present&((1u<<NOTICE_STAGE)-1))&~(1u<<scan->newest);
 postcard_failure_cleanup=older!=0;
 for(int file=NOTICE_LEGACY;file<NOTICE_STAGE;file++)
  if(older&(1u<<file))(void)remove(logs_notice_paths[file]);
}

static BB_MENU_CODE bool notice_dismiss(notice_scan *scan)
{
 if(!notice_same(&postcard_failure_kept,scan) || !postcard_failure_kept.live)return false;
 notice_record next=scan->record;
 next.retired=next.seq;
 next.flags|=NOTICE_DISMISSED|NOTICE_HAS_RETIREMENT;
 if(!notice_publish(scan,&next))return false;
 postcard_failure_expire=false;
 postcard_failure_retire=false;
 (void)notice_retry_ready();
 notice_clean(scan);
 return true;
}

static BB_MENU_CODE void notice_keep_pending(void)
{
 notice_scan scan;
 if(notice_latest(&scan)){
  notice_record next=postcard_failure_pending;
  if(scan.record.flags&NOTICE_HAS_RETIREMENT){
   next.retired=scan.record.retired;
   next.flags|=NOTICE_HAS_RETIREMENT;
  }
  if(notice_publish(&scan,&next)){
   postcard_failure_waiting=false;
   postcard_failure_expire=true;
   postcard_failure_retire=false;
   postcard_failure_cleanup=false;
   return;
  }
 }
 if(log_printf)log_printf(postcard_failure_store_log);
}

BB_MENU_CODE void ui_postcard_failure_sync(bool closing)
{
 int frames=__atomic_load_n(&postcard_failure_frames,__ATOMIC_RELAXED);
 if(postcard_failure_expire && !frames && !postcard_failure_retire){
  postcard_failure_retire=true;
  postcard_failure_retry_at=0;
 }
 bool keep=frames && postcard_failure_waiting;
 if(!postcard_failure_retire && !postcard_failure_cleanup && !(closing && keep))return;
 if(!closing && !notice_retry_ready())return;
 // A replacement still on screen takes precedence over retiring the older notice.
 if(keep){
  notice_keep_pending();
  return;
 }
 notice_scan scan;
 if(!notice_latest(&scan))return;
 if(!notice_same(&postcard_failure_kept,&scan)){
  postcard_failure_retire=false;
  postcard_failure_cleanup=false;
  postcard_failure_match_retry=false;
  return;
 }
 if(postcard_failure_match_retry){
  postcard_failure_match_retry=false;
  postcard_failure_retire=!strcmp(postcard_failure_pending.game,scan.record.game);
 }
 if(postcard_failure_retire){
  if(notice_dismiss(&scan) && !postcard_failure_waiting)
   __atomic_store_n(&postcard_failure_frames,0,__ATOMIC_RELAXED);
 }else if(postcard_failure_cleanup)notice_clean(&scan);
}

BB_MENU_CODE void ui_postcard_failure(unsigned slot,bool closing,bool postcard_wording)
{
 // Replacing the pending game key also cancels an unverified matching-save retry.
 if(postcard_failure_match_retry){
  postcard_failure_match_retry=false;
  postcard_failure_retire=false;
 }
 postcard_failure_pending=(notice_record){
  .slot=slot<=BB_SLOT_LAST?(uint8_t)(slot+1):0,.flags=postcard_wording?NOTICE_WORDING:0
 };
 const char *base=bb_save_last_base();
 size_t len=strlen(base);
 if(len<sizeof(postcard_failure_pending.game))
  memcpy(postcard_failure_pending.game,base,len+1);
 postcard_failure_waiting=true;
 postcard_failure_expire=false;
 __atomic_store_n(&postcard_failure_frames,postcard_wording?-POSTCARD_FAILURE_FRAMES:POSTCARD_FAILURE_FRAMES,
  __ATOMIC_RELAXED);
 if(!closing)notice_keep_pending();
}

BB_MENU_CODE void ui_postcard_saved(unsigned slot)
{
 if(slot>BB_SLOT_LAST)return;
 const char *base=bb_save_last_base();
 bool pending=postcard_failure_waiting && postcard_failure_pending.slot==slot+1 &&
  *base && !strcmp(base,postcard_failure_pending.game);
 if(pending)postcard_failure_waiting=false;
 // Old markers do not identify a game. Only display expiry can retire them.
 if(postcard_failure_kept.live && postcard_failure_kept.source!=NOTICE_LEGACY+1 &&
    postcard_failure_kept.slot==slot+1 && *base){
  notice_scan scan;
  if(!notice_latest(&scan)){
   // The pending record still carries the successful save's exact game key.
   // Retry against both that key and the original verified generation.
   if(pending && !postcard_failure_retire){
    postcard_failure_retire=true;
    postcard_failure_match_retry=true;
    (void)notice_retry_ready();
   }
   return;
  }
  if(notice_same(&postcard_failure_kept,&scan) && !strcmp(base,scan.record.game)){
   postcard_failure_retire=true;
   postcard_failure_match_retry=false;
   (void)notice_retry_ready();
   if(!notice_dismiss(&scan))return;
   if(!postcard_failure_waiting)__atomic_store_n(&postcard_failure_frames,0,__ATOMIC_RELAXED);
   return;
  }
 }
 if(pending)__atomic_store_n(&postcard_failure_frames,0,__ATOMIC_RELAXED);
}

#if defined(BB_UI_FIXTURES) && defined(__3DS__)
static const char notice_boot_log[] BB_MENU_CONST = "notice: startup scan ok=%d files=%x frames=%d us=%lu\n";
static const char notice_draw_log[] BB_MENU_CONST = "notice: drawn %s\n";
#endif

/* Preserve the old notice and its retirement watermark. Publish the verified
 * record in Logs before the normal restore, leaving the old card files intact. */
BB_MENU_CODE __attribute__((optimize("Oz"))) void ui_postcard_failure_migrate(void)
{
 struct stat st;
 if(!stat(BBP_NOTICE_MIGRATION_DIR,&st))return;
 postcard_failure_migration_pending=true;
 notice_scan now,old;
 if(!notice_read(&now,false))return;
 if(now.newest<0){
  if(!notice_read(&old,true))return;
  if(old.newest>=0){
   bool legacy=old.newest==NOTICE_LEGACY;
   size_t size=sizeof(old.record);
   unsigned char bytes[sizeof(old.record)+1];
   const void *record=&old.record;
   if(legacy){
    if(!notice_bytes(NOTICE_LEGACY,bytes,sizeof bytes,&size,true) || size>2)return;
    record=bytes;
   }
   int target=legacy?NOTICE_LEGACY:NOTICE_A;
   if(!notice_stage_bytes(&now,record,size) || rename(logs_notice_paths[NOTICE_STAGE],logs_notice_paths[target]))return;
  }
 }
 postcard_failure_migration_pending=false;
 mkdir(BBP_NOTICE_MIGRATION_DIR,0777);
}

BB_MENU_CODE __attribute__((optimize("Oz"))) void ui_postcard_failure_restore(void)
{
 postcard_failure_kept=postcard_failure_seen=(notice_ref){0};
 postcard_failure_waiting=postcard_failure_expire=postcard_failure_retire=postcard_failure_cleanup=false;
 postcard_failure_match_retry=false;
 postcard_failure_retry_at=0;
 postcard_failure_second_eye=false;
 notice_scan scan;
 int frames=0;
#if defined(BB_UI_FIXTURES) && defined(__3DS__)
 uint64_t start=svcGetSystemTick();
#endif
 bool ok=notice_latest(&scan);
 if(!ok || postcard_failure_migration_pending)frames=2*POSTCARD_FAILURE_FRAMES;
 else if(scan.newest>=0){
  postcard_failure_kept=notice_reference(&scan);
  if(postcard_failure_kept.live){
   postcard_failure_expire=true;
   frames=scan.record.flags&NOTICE_WORDING?-POSTCARD_FAILURE_FRAMES:POSTCARD_FAILURE_FRAMES;
  }else{
   postcard_failure_cleanup=(scan.present&~(1u<<scan.newest)&((1u<<NOTICE_STAGE)-1))!=0;
   if(postcard_failure_cleanup)(void)notice_retry_ready();
  }
 }
 __atomic_store_n(&postcard_failure_frames,frames,__ATOMIC_RELAXED);
#if defined(BB_UI_FIXTURES) && defined(__3DS__)
 if(log_printf)log_printf(notice_boot_log,ok,scan.present,frames,
  (unsigned long)((svcGetSystemTick()-start)/(SYSCLOCK_ARM11/1000000)));
#endif
}

/* The settings file could not be written (config.c, after its tries): the save-failed line, once per failure */
extern bool config_save_notice_take(void) __attribute__((weak));
static const char settings_failure_text[] BB_MENU_CONST = UI_NOT_SAVED;
static int settings_failure_frames BB_LATE_BSS;
static bool settings_failure_second_eye BB_LATE_BSS;
static BB_MENU_CODE bool settings_failure_draw(void)
{
 if(config_save_notice_take && config_save_notice_take()){settings_failure_frames=POSTCARD_FAILURE_FRAMES;settings_failure_second_eye=false;}
 if(!settings_failure_frames)return false;
 ui_notice_bar(settings_failure_text,settings_failure_frames);
 bool count=true;   /* a stereo present draws the top screen once per eye: count the present once */
 if(gfxIs3D && gfxIs3D()){settings_failure_second_eye=!settings_failure_second_eye;count=settings_failure_second_eye;}
 if(count)settings_failure_frames--;
 return true;
}

BB_MENU_CODE bool ui_postcard_failure_draw(void)
{
 int frames=__atomic_load_n(&postcard_failure_frames,__ATOMIC_RELAXED);
 if(!frames)return settings_failure_draw();
 bool unknown=frames>POSTCARD_FAILURE_FRAMES;
 const char *wording=unknown?postcard_failure_unknown:frames<0?UI_PC_SAVE_FAILED:ui_term(UI_TERM_SAVE_FAILED);
 ui_notice_bar(wording,unknown?frames-POSTCARD_FAILURE_FRAMES:frames<0?-frames:frames);
#if defined(BB_UI_FIXTURES) && defined(__3DS__)
 if((frames==POSTCARD_FAILURE_FRAMES || frames==-POSTCARD_FAILURE_FRAMES ||
     frames==2*POSTCARD_FAILURE_FRAMES) && log_printf)log_printf(notice_draw_log,wording);
#endif
 // A stereo present draws the top screen once per eye: count the present once.
 bool count=true;
 if(gfxIs3D && gfxIs3D()){postcard_failure_second_eye=!postcard_failure_second_eye;count=postcard_failure_second_eye;}
 if(count){
  int next=frames+(frames<0?1:-1);
  if(unknown && next==POSTCARD_FAILURE_FRAMES)next=0;
  __atomic_compare_exchange_n(&postcard_failure_frames,&frames,next,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED);
 }
 return true;
}
