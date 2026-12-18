#define _GNU_SOURCE
#include "../common/sd_mkdir.h"
#include "../common/save_name.h"
#include "../common/fat_card.h"
#include "gba_cart.h"
#include "gba_saveid.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_move.h"
#endif
#include "safefile.h"
#include "bb_state_disk.h"
#include "app_policy.h"
#include <assert.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <minizip/zip.h>
#include <zlib.h>
#define TRACE_OWNER
#include "../common/launch_trace.h"
size_t __real_fread(void *,size_t,size_t,FILE *);
size_t __wrap_fread(void *p,size_t z,size_t n,FILE *f)
{
 size_t got=__real_fread(p,z,n,f);
 trace_bytes("fread",p,z*got);
 return got;
}
#define SAVES APP_SD_ROOT "/saves/gba"
#define STATES APP_SD_ROOT "/states/gba"
static unsigned char rom[GBA_CART_MAX_BYTES];
static int answer;
static unsigned choices_seen;
static const char *peer;
static bool watch_receipt,checking;
static unsigned polls;
static unsigned receipt_reads;
static char receipt_path[512];
static bool watch_rom_opens;
static unsigned rom_opens;

/* hint_lookups: the name operations on cartridge hints (each walks cache/gba-id on the 3DS SD card), in order. */
static bool watch_hints;
static char hint_ops[32][16];
static unsigned hint_count;
static void hint_op(const char *kind,const char *path)
{
 trace_op("%s %s",kind,path);
 if(!watch_hints || (!strstr(path,".hint-v2") && !strstr(path,"/Cache")))return;
 const char *tail=strstr(path,".hint-v2");
 assert(hint_count<32);
 snprintf(hint_ops[hint_count++],sizeof(hint_ops[0]),"%s%s",kind,tail?tail+8:" dir");
}
#include <stdarg.h>
#include <errno.h>
int __real_stat(const char *,struct stat *);
int __real_remove(const char *);
int __real_rename(const char *,const char *);
int __real_open(const char *,int,...);
int __wrap_open(const char *path,int flags,...)
{
 trace_op("open %s %d",path,flags);
 assert(!checking || !(flags & (O_CREAT|O_WRONLY|O_RDWR)));
 mode_t mode=0;
 if(flags & O_CREAT){va_list ap;va_start(ap,flags);mode=(mode_t)va_arg(ap,int);va_end(ap);}
 if(watch_rom_opens && strstr(path,"roms380/")) rom_opens++;
 return (flags & O_CREAT) ? __real_open(path,flags,mode) : __real_open(path,flags);
}
static bool eio_owner_records;   /* every read of a path record fails with an I/O error */
static const char *eio_path;     /* exact path whose fopen fails with EIO */
static bool eio_hit(const char *path){ if((eio_owner_records && strstr(path,".rom-owners/")) || (eio_path && !strcmp(path,eio_path))){errno=EIO;return true;} return false; }
int __wrap_stat(const char *path,struct stat *st){assert(!checking || polls);hint_op("stat",path);if(eio_hit(path))return -1;return trace_stat(__real_stat(path,st),st);}
int __wrap_mkdir(const char *path,mode_t mode){assert(!checking);hint_op("mkdir",path);return test_sd_mkdir(path,mode);}
int __wrap_remove(const char *path){assert(!checking);hint_op("remove",path);return __real_remove(path);}
int __wrap_rename(const char *from,const char *to){assert(!checking);hint_op("rename",from);trace_op("to %s",to);return __real_rename(from,to);}
FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode)
{
 assert(!checking || mode[0]=='r');
 hint_op(mode[0]=='r'?"read":"write",path);
 if(mode[0]=='r' && eio_hit(path))return NULL;
 if(watch_rom_opens && mode[0]=='r' && strstr(path,"roms380/")) rom_opens++;
 const char *suffix = watch_receipt && mode[0] == 'r' ? strstr(path, ".rom-owner") : NULL;
 if(suffix) {
  receipt_reads++;
  if(!strcmp(suffix,".rom-owner"))
   snprintf(receipt_path,sizeof(receipt_path),"%s",path);
 }
 return __real_fopen(path,mode);
}

static bool play_without_answer = true;
static unsigned play_without_calls;
bool gba_legacy_play_without_battery(void)
{
 play_without_calls++;
 return play_without_answer;
}

int gba_legacy_choose(const char *game,const char *other,bool damaged)
{
 assert(*game && *other && !damaged);
 choices_seen++;
 return answer;
}
static char peer_list[64][160];static unsigned peer_count;   /* a larger library (hack_crowd); 0: `peer` alone */
int gba_legacy_library(const char *path,unsigned row,gba_legacy_game *game)
{
 (void)path;
 if(peer_count){
  if(row>=peer_count)return 0;
  snprintf(game->path,sizeof(game->path),"%s",peer_list[row]);
  snprintf(game->title,sizeof(game->title),"Emerald");
  memcpy(game->code,"TEST",5);
  return 1;
 }
 if(row || !peer)return 0;
 snprintf(game->path,sizeof(game->path),"%s",peer);
 snprintf(game->title,sizeof(game->title),"Another game");
 memcpy(game->code,"TEST",5);
 return 1;
}
static void write_file(const char *path, const void *bytes, size_t size)
{
 struct stat before;bool had=!stat(path,&before);
 FILE *f = fopen(path,"wb");
 assert(f && fwrite(bytes,1,size,f)==size && !fclose(f));
 if(had){   /* a rewrite inside one clock tick of the file system must not look like the file it replaced */
  struct timespec t[2];t[0].tv_sec=0;t[0].tv_nsec=UTIME_OMIT;
  t[1].tv_sec=before.st_mtime+1;t[1].tv_nsec=before.st_mtim.tv_nsec^1;
  assert(!utimensat(AT_FDCWD,path,t,0));
 }
}
/* a rewrite of the same size inside one clock tick of the file system looks unchanged to a stat-keyed cache: move the time on */
static void later(const char *path)
{
 static long ticks;struct timespec t[2];
 clock_gettime(CLOCK_REALTIME,&t[0]);t[0].tv_sec+=100+ ++ticks;t[1]=t[0];
 assert(!utimensat(AT_FDCWD,path,t,0));
}
static double now(void)
{
 struct timespec t;
 assert(!clock_gettime(CLOCK_MONOTONIC,&t));
 return t.tv_sec * 1000.0 + t.tv_nsec * 1e-6;
}
static void check_save(const char *id, const char *expected)
{
 char path[256];
 snprintf(path,sizeof(path),SAVES "/%s.sav",id);
 assert(safe_verify(path,expected,strlen(expected)));
}
static void check_import(const char *path, const char *family, int legacy, const char *bytes)
{
 char old[256],id[GBA_ID_LEN];
 snprintf(old,sizeof(old),SAVES "/%s.sav",family);
 write_file(old,bytes,strlen(bytes));
 choices_seen=0;
 (void)legacy;
 assert(gba_saveid_open(path,id));
 assert(!choices_seen);
 check_save(id,bytes);
 assert(safe_verify(old,bytes,strlen(bytes)));
 gba_saveid_close();
}
static void durable_hint(void)
{
 gba_cart_id old, hint, current;
 assert(!gba_cart_cached("small.gba",&hint));
 assert(gba_cart_identify_peer("small.gba",&old));
 assert(gba_cart_cached("small.gba",&hint) && !memcmp(&hint,&old,sizeof(old)));
 struct stat st;assert(!stat("small.gba",&st));
 FILE *f=fopen("small.gba","r+b");
 assert(f && !fseek(f,4096,SEEK_SET) && fputc(13,f)==13 && !fclose(f));
 struct timespec times[]={st.st_atim,st.st_mtim};
 assert(!utimensat(AT_FDCWD,"small.gba",times,0));
 assert(gba_cart_cached("small.gba",&hint) && !memcmp(&hint,&old,sizeof(old)));
 assert(gba_cart_identify("small.gba",&current) && memcmp(old.digest,current.digest,sizeof(old.digest)));
 gba_cart_remember("small.gba",&current);
 assert(gba_cart_cached("small.gba",&hint) && !memcmp(&hint,&current,sizeof(hint)));
 f=fopen("small.gba","r+b");
 assert(f && !fseek(f,300,SEEK_SET) && fputc(17,f)==17 && !fclose(f));
 assert(!utimensat(AT_FDCWD,"small.gba",times,0));
 assert(!gba_cart_cached("small.gba",&hint));
}

static void replacement(bool duplicate)
{
 const char *name=duplicate?"a/Kept.gba":"a/Replaced.gba";
 enum { size=1024*1024 };
 char previous[GBA_ID_LEN],active[GBA_ID_LEN],from[256],to[256];
 unsigned before=choices_seen;
 rom[4096]=duplicate?71:81;
 write_file(name,rom,size);
 if(duplicate)write_file("b/Original.gba",rom,size);
 peer=NULL;
 assert(gba_saveid_open(name,previous));
 snprintf(from,sizeof(from),SAVES "/%s.sav",previous);
 write_file(from,"the earlier progress",20);
 gba_cart_id old,cart;
 assert(gba_cart_identify(name,&old));
 if(!duplicate){ /* The loose route must ignore both old rings and both recovered basename records. */
  gba_legacy_names names={0};
  assert(gba_legacy_find_names(name,&old,names));
  assert(!mkdir(BBP_BACKUPS_DIR,0700));
  assert(!mkdir(BBP_BACKUPS_DIR "/Replaced",0700));
  snprintf(to,sizeof to,BBP_BACKUPS_DIR "/%.17s",names[GBA_LEGACY_SAMPLE]);
  assert(!mkdir(to,0700));
  write_file(SAVES "/Replaced.id.tmp",names[GBA_LEGACY_FULL],17);
  write_file(SAVES "/Replaced.id.bad",names[GBA_LEGACY_FULL],17);
 }
 struct {bb_state_header h;unsigned char data[4],digest[GBA_DIGEST_BYTES];}
 state={.h={.version=2,.bytes=4,.content_bytes=size},.data={1,2,3,4}};
 memcpy(state.h.magic,"BBGBAST1",8);
 state.h.identity=crc32(0,old.header,sizeof(old.header));
 state.h.crc=crc32(0,state.data,sizeof(state.data));
 memcpy(state.digest,old.digest,sizeof(state.digest));
 snprintf(to,sizeof(to),STATES "/%s.state10",previous);
 write_file(to,&state,sizeof(state));
 gba_saveid_close();
 rom[4096]++;
 write_file(name,rom,size);later(name);
 if(duplicate)peer="b/Original.gba";
 assert(gba_saveid_open(name,active) && strcmp(active,previous) && choices_seen==before);
 assert(safe_verify(from,"the earlier progress",20) && safe_verify(to,&state,sizeof(state)));
 if(duplicate){
  snprintf(to,sizeof(to),SAVES "/%s.sav",active);
  assert(safe_name(to,NULL)==SAFE_NAME_ABSENT);
 }else{
  check_save(active,"the earlier progress");
  assert(gba_cart_identify(name,&cart) && cart.sample==old.sample);
  snprintf(to,sizeof(to),STATES "/%s.state10",active);
  assert(safe_name(to,NULL)==SAFE_NAME_ABSENT);
 }
 gba_saveid_close();
 peer=NULL;
 rom[4096]=0;
}

/* Issue #9: a hack listed only by mGBA's rule, put at the path of a played game with the same
 * game code, never takes that game's battery, Continue or postcards (nothing copied, nothing asked); the original's
 * files stay. Then the hack's own life: save, restart, a second hack with the same header, delete one, rename the
 * other, and the original back at its path finds its own progress. */
static void hack_lifecycle(void)
{
 enum { size=1024*1024 };
 const char *name="a/Emerald.gba";
 char original[GBA_ID_LEN],hack[GBA_ID_LEN],again[GBA_ID_LEN],second[GBA_ID_LEN],path[256],cont[256];
 unsigned char kept[192];memcpy(kept,rom,192);
 unsigned asked=choices_seen;
 peer=NULL;
 rom[4096]=91;write_file(name,rom,size);
 assert(gba_saveid_open(name,original));
 snprintf(path,sizeof(path),SAVES "/%s.sav",original);write_file(path,"the original's progress",23);
 gba_cart_id old;assert(gba_cart_identify(name,&old));
 struct {bb_state_header h;unsigned char data[4],digest[GBA_DIGEST_BYTES];}
 state={.h={.version=2,.bytes=4,.content_bytes=size},.data={5,6,7,8}};
 memcpy(state.h.magic,"BBGBAST1",8);
 state.h.identity=crc32(0,old.header,sizeof(old.header));
 state.h.crc=crc32(0,state.data,sizeof(state.data));
 memcpy(state.digest,old.digest,sizeof(state.digest));
 snprintf(cont,sizeof(cont),STATES "/%s.state10",original);write_file(cont,&state,sizeof(state));
 gba_saveid_close();
 /* the hack: same code and title, its complement not fixed; the ROM's branch at 0 and the fixed byte */
 rom[0]=0x2e;rom[3]=0xea;rom[0xb2]=0x96;rom[0xbd]^=0x5a;rom[4096]=92;
 assert(gba_cart_loose_header(rom));
 write_file(name,rom,size);
 assert(gba_saveid_open(name,hack) && strcmp(hack,original) && choices_seen==asked);
 char own[256],own_state[256];
 snprintf(own,sizeof(own),SAVES "/%s.sav",hack);snprintf(own_state,sizeof(own_state),STATES "/%s.state10",hack);
 assert(safe_name(own,NULL)==SAFE_NAME_ABSENT && safe_name(own_state,NULL)==SAFE_NAME_ABSENT);
 assert(safe_verify(path,"the original's progress",23) && safe_verify(cont,&state,sizeof(state)));
 write_file(own,"the hack's progress",19);
 gba_saveid_close();
 assert(gba_saveid_open(name,again) && !strcmp(again,hack));   /* restart */
 check_save(hack,"the hack's progress");
 gba_saveid_close();
 rom[4096]=93;write_file("b/Emerald hack.gba",rom,size);   /* a second hack with the same header */
 assert(gba_saveid_open("b/Emerald hack.gba",second) && strcmp(second,hack) && strcmp(second,original));
 char other[256];snprintf(other,sizeof(other),SAVES "/%s.sav",second);
 assert(safe_name(other,NULL)==SAFE_NAME_ABSENT);
 write_file(other,"the second hack",15);
 gba_saveid_close();
 assert(!unlink(name) && !rename("b/Emerald hack.gba","b/Renamed hack.gba"));   /* delete one, rename the other */
 assert(gba_saveid_open("b/Renamed hack.gba",again) && !strcmp(again,second));
 check_save(second,"the second hack");check_save(hack,"the hack's progress");
 gba_saveid_close();
 memcpy(rom,kept,192);rom[4096]=91;write_file(name,rom,size);   /* the original back at its path */
 assert(gba_saveid_open(name,again) && !strcmp(again,original) && choices_seen==asked);
 check_save(original,"the original's progress");
 gba_saveid_close();
 rom[4096]=0;
 puts("GBA hack lifecycle: never inherits the replaced game's progress, save/restart/second hack/delete/rename PASS");
}

/* The adoption rule (gba_legacy.c adopts), one case per entry point, raw and zipped: a hack listed
 * only by mGBA's rule adopts nothing. Old files for its header or its file name (an unclaimed <ROM name>.sav, the
 * 0.9.4 full-CRC and sampled families, their Continue point and a postcard) stay where they are, Home shows no
 * old Continue for it, and the original put back at that path still adopts its own file-name save. */
static void write_rom(const char *path,bool zipped,size_t size)
{
 if(!zipped){write_file(path,rom,size);return;}
 zipFile z=zipOpen(path,APPEND_STATUS_CREATE);assert(z);
 assert(zipOpenNewFileInZip(z,"inner.gba",NULL,NULL,0,NULL,0,NULL,Z_DEFLATED,Z_DEFAULT_COMPRESSION)==ZIP_OK);
 assert(zipWriteInFileInZip(z,rom,size)==ZIP_OK && zipCloseFileInZip(z)==ZIP_OK && zipClose(z,NULL)==ZIP_OK);
}
static bool family_files(const char *dir,const char *id)
{
 DIR *d=opendir(dir);assert(d);bool any=false;
 for(struct dirent *e;(e=readdir(d));)
  if(!strncmp(e->d_name,id,strlen(id)) && e->d_name[strlen(id)]=='.' && strcmp(e->d_name+strlen(id),".owner")){
   fprintf(stderr,"adopted: %s/%s\n",dir,e->d_name);any=true;}   /* the owner record is identity, not progress */
 closedir(d);return any;
}
static void hack_adopts_nothing(bool zipped)
{
 enum { size=1024*1024 };
 const char *stem=zipped?"Ruby":"Sapphire";
 char path[64],name_sav[128],full_sav[128],sample_sav[128],name_state[128],thm[128],id[GBA_ID_LEN],legacy[GBA_ID_LEN];
 snprintf(path,sizeof(path),"a/%s.%s",stem,zipped?"zip":"gba");
 unsigned char kept[192];memcpy(kept,rom,192);
 unsigned asked=choices_seen;
 peer=NULL;
 rom[0]=0x2e;rom[3]=0xea;rom[0xb2]=0x96;rom[0xbd]^=0x5a;rom[4096]=zipped?95:94;   /* the hack, same code as the game */
 write_rom(path,zipped,size);
 gba_cart_id hack;assert(gba_cart_identify_peer(path,&hack) && gba_cart_loose_header(hack.header));
 /* entry 1, the first-launch import: every 0.9.4 family that could name it */
 snprintf(name_sav,sizeof(name_sav),SAVES "/%s.sav",stem);write_file(name_sav,"the game's own battery",22);
 gba_saveid_header(hack.header,hack.crc,legacy);snprintf(full_sav,sizeof(full_sav),SAVES "/%s.sav",legacy);
 write_file(full_sav,"a full-CRC battery",18);
 gba_saveid_header(hack.header,hack.sample,legacy);memcpy(legacy,"gbs",3);
 snprintf(sample_sav,sizeof(sample_sav),SAVES "/%s.sav",legacy);write_file(sample_sav,"a sampled battery",17);
 struct {bb_state_header h;unsigned char data[4];} cont={.h={.version=1,.bytes=4,.content_bytes=zipped?0:size},.data={9,9,9,9}};
 memcpy(cont.h.magic,"BBGBAST1",8);cont.h.identity=crc32(0,hack.header,sizeof(hack.header));
 cont.h.crc=crc32(0,cont.data,sizeof(cont.data));
 snprintf(name_state,sizeof(name_state),STATES "/%s.state10",stem);write_file(name_state,&cont,sizeof(cont));
 snprintf(thm,sizeof(thm),STATES "/%s.state3.thm",stem);write_file(thm,"a postcard picture",18);
 /* entry 3, Home's Continue preview: no old Continue for the hack */
 assert(!gba_legacy_continue_peek(path,NULL,NULL,NULL));
 assert(gba_saveid_open(path,id) && choices_seen==asked);
 assert(!family_files(SAVES,id) && !family_files(STATES,id));   /* empty: no battery, Continue or postcard */
 assert(safe_verify(name_sav,"the game's own battery",22) && safe_verify(full_sav,"a full-CRC battery",18) &&
        safe_verify(sample_sav,"a sampled battery",17) && safe_verify(name_state,&cont,sizeof(cont)) &&
        safe_verify(thm,"a postcard picture",18));
 gba_saveid_close();
 assert(gba_saveid_open(path,id) && choices_seen==asked && !family_files(SAVES,id));   /* and on every later start */
 gba_saveid_close();
 /* the original back at that path: its own file-name battery is still there for it */
 memcpy(rom,kept,192);rom[4096]=zipped?97:96;write_rom(path,zipped,size);
 char original[GBA_ID_LEN];assert(gba_saveid_open(path,original) && strcmp(original,id));
 check_save(original,"the game's own battery");
 gba_saveid_close();
 rom[4096]=0;
 printf("GBA hack adopts nothing (%s): file-name, full-CRC and sampled batteries, Continue, postcard, Home preview stay; the original adopts its own PASS\n",zipped?"zipped":"raw");
}

/* The claim question: a hack named like the original (Emerald.gba) in ANOTHER folder is never a
 * claimant of the original's unclaimed Emerald.sav. Its own launch asks nothing and marks nothing; the original's
 * launch asks nothing either and adopts its own battery. */
static void hack_never_claims(void)
{
 enum { size=1024*1024 };
 char sav[128],hack_id[GBA_ID_LEN],original[GBA_ID_LEN];
 unsigned char kept[192];memcpy(kept,rom,192);
 unsigned asked=choices_seen;
 snprintf(sav,sizeof(sav),SAVES "/Emerald.sav");write_file(sav,"Emerald's own battery",21);
 rom[0]=0x2e;rom[3]=0xea;rom[0xb2]=0x96;rom[0xbd]^=0x5a;rom[4096]=98;   /* the hack, same code */
 write_file("b/Emerald.gba",rom,size);
 memcpy(rom,kept,192);rom[4096]=99;
 write_file("c/Emerald.gba",rom,size);                                 /* the original */
 peer="c/Emerald.gba";
 assert(gba_saveid_open("b/Emerald.gba",hack_id) && choices_seen==asked);   /* the hack: nothing asked */
 gba_saveid_close();
 assert(safe_verify(sav,"Emerald's own battery",21));                  /* nothing taken, nothing marked */
 peer="b/Emerald.gba";
 assert(gba_saveid_open("c/Emerald.gba",original) && choices_seen==asked);  /* the original: no question */
 check_save(original,"Emerald's own battery");
 gba_saveid_close();
 peer=NULL;rom[4096]=0;
 puts("GBA hack named like the original in another folder: never a claimant, nothing asked or marked; the original adopts its battery PASS");
}

/* Many cold loose-header copies named like the original (Emerald.gba, each in its own folder) are
 * not peers at all: they take none of the eight-peer check budget, so with 9 or 40 of them the original's launch still
 * asks nothing and adopts its unclaimed Emerald.sav; and a real second copy of the original among them is still found
 * and asked about. */
static void hack_crowd(unsigned hacks,bool real_copy)
{
 enum { size=64*1024 };
 char sav[160],id[GBA_ID_LEN],dir[64],path[128],name[24];
 unsigned char kept[192];memcpy(kept,rom,192);
 snprintf(name,sizeof(name),"Crowd%u%d",hacks,real_copy);   /* each case its own game and battery */
 snprintf(sav,sizeof(sav),SAVES "/%s.sav",name);write_file(sav,"the original's battery",22);
 peer=NULL;peer_count=0;
 snprintf(dir,sizeof(dir),"crowd-%u-%d",hacks,real_copy);assert(!mkdir(dir,0700));
 rom[4096]=100;rom[4097]=(unsigned char)hacks;rom[4098]=real_copy;snprintf(path,sizeof(path),"%s/%s.gba",dir,name);write_file(path,rom,size);   /* the original */
 char original[128];snprintf(original,sizeof(original),"%s",path);
 rom[0]=0x2e;rom[3]=0xea;rom[0xb2]=0x96;rom[0xbd]^=0x5a;
 for(unsigned i=0;i<hacks;i++){
  snprintf(dir,sizeof(dir),"crowd-%u-%d/h%02u",hacks,real_copy,i);assert(!mkdir(dir,0700));
  snprintf(peer_list[peer_count],sizeof(peer_list[0]),"%s/%s.gba",dir,name);
  rom[4096]=(unsigned char)(101+i);write_file(peer_list[peer_count++],rom,size);   /* cold: never identified */
 }
 memcpy(rom,kept,192);
 if(real_copy){   /* another copy of the original's game, a full header, other content */
  snprintf(dir,sizeof(dir),"crowd-%u-%d/real",hacks,real_copy);assert(!mkdir(dir,0700));
  snprintf(peer_list[peer_count],sizeof(peer_list[0]),"%s/%s.gba",dir,name);
  rom[4096]=200;write_file(peer_list[peer_count++],rom,size);
 }
 unsigned asked=choices_seen;answer=1;
 assert(gba_saveid_open(original,id));
 if(real_copy) assert(choices_seen==asked+1);   /* the real claimant is still asked about */
 else {assert(choices_seen==asked);check_save(id,"the original's battery");}
 assert(safe_verify(sav,"the original's battery",22));
 gba_saveid_close();
 peer_count=0;rom[4096]=rom[4097]=rom[4098]=0;memcpy(rom,kept,192);
 fflush(stdout);printf("GBA %u cold hacks named like the original: no peer budget used, %s PASS\n",hacks,real_copy?"the real second copy still asked":"nothing asked, battery adopted");
}

static void cache_clear(void)
{
 const char *dir=BBP_CACHE_DIR "/gba-id";
 DIR *d=opendir(dir);assert(d);
 struct dirent *e;
 while((e=readdir(d)))if(strstr(e->d_name,".crc-fletcher64")){
  char file[512];snprintf(file,sizeof(file),"%s/%s",dir,e->d_name);assert(!remove(file));
 }
 closedir(d);
}
static time_t clock_offset;
time_t __real_time(time_t *);
time_t __wrap_time(time_t *t)
{
 time_t v=ops_hash?1765000000:__real_time(NULL)+clock_offset;
 if(t)*t=v;
 return v;
}
static void same_place(const char *path,const struct stat *before)
{
 struct timespec times[]={before->st_atim,before->st_mtim};
 assert(!utimensat(AT_FDCWD,path,times,0));
}
/* A same-size cartridge written over another at the same path with the same
 * file time and the same five legacy windows (ROM sets with fixed dates over a
 * small hack). Previews may still show the old card, but nothing that writes
 * progress may reuse the old identity. */
static void first_launch_receipt(void)
{
 const char *cart = "a/New receipt.gba";
 char id[GBA_ID_LEN], resumed[GBA_ID_LEN], backup[SAFE_PATH_CAP];
 write_file(cart,rom,1024*1024);
 trace_start();
 watch_receipt=true;
 assert(gba_saveid_open(cart,id));
 watch_receipt=false;
 trace_end("owner",
      "20d3ed220f4a79db42e834f4f27c269d5bddff7426f26a6e1fa074a39de9f644",
      "3ecbb10fa5887a379410b17973b39da7497be8a8e2d7734f75ae897b8ebc790c");
 assert(receipt_reads==2);   /* current miss, then read back the staged record */
 assert(receipt_path[0] && safe_candidate_path(backup,receipt_path,SAFE_TEMP));
 assert(!rename(receipt_path,backup));   /* interrupted before publishing */
 gba_saveid_close();
 assert(gba_saveid_open(cart,resumed) && !strcmp(id,resumed));
 assert(safe_name(backup,NULL)==SAFE_NAME_PRESENT && safe_name(receipt_path,NULL)==SAFE_NAME_ABSENT);
 gba_saveid_close();
 puts("GBA path owner: first launch skips repeated missing-file probes; an interrupted receipt is preserved PASS");
}

static void same_windows_replacement(void)
{
 enum { size=8*1024*1024, inside=3*1024*1024+512*1024+100, outside=5*1024*1024+9000 };
 const char *path="swap.gba",*rom_path;
 gba_cart_id first,second,third,hint,launch;
 bool hit;
 write_file(path,rom,size);
 assert(gba_cart_identify_peer(path,&first));
 /* A loose .gba launch with a fresh verified hint takes the hint's identity (as 0.9.5 did): hit is true. */
 assert(gba_cart_prepare_verified(path,&rom_path,&launch,&hit,NULL)==GBA_CART_OK && hit && !memcmp(launch.digest,first.digest,sizeof(first.digest)));
 assert(gba_cart_cached_for_launch(path,&hint) && !memcmp(hint.digest,first.digest,sizeof(hint.digest)));
 struct stat st;assert(!stat(path,&st));
 rom[inside]^=0x5a;write_file(path,rom,size);same_place(path,&st);
 assert(gba_cart_identify(path,&second) && memcmp(second.digest,first.digest,sizeof(first.digest)));
 assert(second.sample==first.sample);          /* the five windows cannot tell them apart */
 assert(gba_cart_cached(path,&hint) && !memcmp(hint.digest,first.digest,sizeof(hint.digest)));
 assert(!gba_cart_cached_for_launch(path,&hint));
 assert(gba_cart_prepare_verified(path,&rom_path,&launch,&hit,NULL)==GBA_CART_OK && !hit);
 assert(gba_cart_identify_peer(path,&launch) && !memcmp(launch.digest,second.digest,sizeof(launch.digest)));
 assert(!stat(path,&st));
 rom[outside]^=0x33;write_file(path,rom,size);same_place(path,&st);
 assert(gba_cart_identify(path,&third) && third.sample==second.sample && memcmp(third.digest,second.digest,sizeof(third.digest)));
 /* The preparation hint can miss an edit. cart_vfs.c checks that the
  * actual launch still hashes the cartridge before opening a save. */
 assert(gba_cart_prepare_verified(path,&rom_path,&launch,&hit,NULL)==GBA_CART_OK && hit && !memcmp(launch.digest,second.digest,sizeof(second.digest)));
 clock_offset=8*24*60*60;                       /* a week after the last full check */
 assert(!gba_cart_cached_for_launch(path,&hint));
 assert(gba_cart_prepare_verified(path,&rom_path,&launch,&hit,NULL)==GBA_CART_OK && !hit);   /* the weekly age forces the full hash */
 assert(gba_cart_identify_peer(path,&launch) && !memcmp(launch.digest,third.digest,sizeof(launch.digest)));
 assert(gba_cart_cached_for_launch(path,&hint) && !memcmp(hint.digest,third.digest,sizeof(hint.digest)));
 clock_offset=0;
 rom[inside]^=0x5a;rom[outside]^=0x33;
 assert(!remove(path));
 puts("PASS same-size same-time replacement: a fresh hint is taken at launch; a window per MiB and the weekly expiry refuse a stale one");
}

/* The same blind-spot replacement at the save level: each revision keeps its
 * own battery, and neither is lost when the other sits at the path. */
static void same_windows_batteries(void)
{
 enum { size=8*1024*1024, outside=5*1024*1024+9000 };
 const char *path="blindspot.gba";
 char first[GBA_ID_LEN],second[GBA_ID_LEN],again[GBA_ID_LEN],slot[256];
 peer=NULL;
 play_without_answer=true;
 write_file(path,rom,size);
 assert(gba_saveid_open(path,first));
 snprintf(slot,sizeof(slot),SAVES "/%s.sav",first);
 write_file(slot,"revision A progress",19);
 gba_saveid_close();
 struct stat st;assert(!stat(path,&st));
 rom[outside]^=0x5a;
 write_file(path,rom,size);same_place(path,&st);
 assert(gba_saveid_open(path,second) && strcmp(second,first));
 snprintf(slot,sizeof(slot),SAVES "/%s.sav",second);
 write_file(slot,"revision B progress",19);
 gba_saveid_close();
 check_save(first,"revision A progress");
 check_save(second,"revision B progress");
 rom[outside]^=0x5a;
 write_file(path,rom,size);same_place(path,&st);
 assert(gba_saveid_open(path,again) && !strcmp(again,first));
 check_save(first,"revision A progress");
 gba_saveid_close();
 assert(!remove(path));
 puts("PASS same-size same-time replacement in a dense blind spot: each revision keeps its own battery");
}

/* Carry-over failures on a revision at a played path:
 * 1) an actual copy I/O failure refuses the launch outright (no prompt);
 * 2) an unreadable peer or missing owner record asks play_without_battery so
 *    declining keeps the old record/battery untouched while accepting avoids a
 *    permanent lockout. */
static void failed_migration_refused(void)
{
 const char *path="adopt.gba";
 char first[GBA_ID_LEN],second[GBA_ID_LEN],slot[256],owner[256],record[512];
 unsigned char digest[GBA_DIGEST_BYTES];
 peer=NULL;
 write_file(path,rom,1024*1024);
 assert(gba_saveid_open(path,first));
 snprintf(slot,sizeof(slot),SAVES "/%s.sav",first);
 write_file(slot,"the earlier progress",20);
 gba_saveid_close();
 assert(gba_saveid_owner(first,digest));         /* the carry-over can be proven */
 rom[512*1024+2712]^=0x5a;                      /* dense-visible, sample-invisible: every build sees the revision */
 write_file(path,rom,1024*1024);
 /* 1) Hard copy I/O failure: refused outright without prompting. */
 play_without_calls=0;play_without_answer=true;
 eio_path=slot;
 assert(!gba_saveid_open(path,second));
 assert(play_without_calls==0);
 eio_path=NULL;
 check_save(first,"the earlier progress");
 /* 2) Unreadable library peer: asks play_without_battery; declining refuses. */
 play_without_calls=0;play_without_answer=false;
 peer="missing-peer.gba";
 assert(!gba_saveid_open(path,second) && play_without_calls==1);
 peer=NULL;
 /* 3) Unprovable previous owner: asks play_without_battery. */
 snprintf(owner,sizeof(owner),SAVES "/%s.owner",first);
 assert(!remove(owner));
 play_without_calls=0;play_without_answer=false;
 assert(!gba_saveid_open(path,second) && play_without_calls==1);
 check_save(first,"the earlier progress");      /* the old battery stays, untouched */
 gba_rom_owner_path(path,record);               /* the path record was never rewritten while refused */
 FILE *rec=fopen(record,"rb");assert(rec);
 unsigned char bytes[1024];size_t got=fread(bytes,1,sizeof(bytes),rec);assert(!fclose(rec) && got>=sizeof(digest));
 bool named=false;
 for(size_t i=0;i+sizeof(digest)<=got;i++)named|=!memcmp(bytes+i,digest,sizeof(digest));
 assert(named);
 /* Accepting the question lets the player play instead of permanently locking out. */
 play_without_calls=0;play_without_answer=true;
 assert(gba_saveid_open(path,second) && play_without_calls==1);
 gba_saveid_close();
 check_save(first,"the earlier progress");      /* old battery still untouched */
 rom[512*1024+2712]^=0x5a;
 assert(!remove(path) && !remove(slot));
 puts("PASS carry-over failure: copy error hard-refuses; unprovable owner / unreadable peer prompts instead of locking out");
}

static void cache_clear(void);
static void expect_hint_ops(const char *const *want,unsigned count)
{
 for(unsigned i=0;i<hint_count;i++)printf("hint op %u: %s\n",i+1,hint_ops[i]);
 assert(hint_count==count);
 for(unsigned i=0;i<count;i++)assert(!strcmp(hint_ops[i],want[i]));
}
/* A first launch writes the cartridge's hint: no lookup of the missing hint or its .bak, folders made only when the
 * stage cannot be created; a rewrite keeps the old hint as .bak until the new one is in place. */
static void hint_lookups(void)
{
 static const char *const no_folder[]={"read","write.tmp","mkdir dir","mkdir dir","write.tmp","read.tmp","rename.tmp"};
 static const char *const first[]={"read","write.tmp","read.tmp","rename.tmp"};
 static const char *const rewrite[]={"read","write.tmp","read.tmp","stat","remove.bak","rename","rename.tmp","remove.bak"};
 gba_cart_id id,hint;
 write_file("hint-one.gba",rom,1024*1024);
 write_file("hint-two.gba",rom,1024*1024);
 assert(gba_cart_identify("hint-one.gba",&id));
 cache_clear();assert(!rmdir(BBP_CACHE_DIR "/gba-id"));   /* the host's identity cache made the folder */
 watch_hints=true;hint_count=0;   /* no hint folder: the stage's ENOENT makes it */
 gba_cart_remember("hint-one.gba",&id);
 expect_hint_ops(no_folder,sizeof(no_folder)/sizeof(*no_folder));
 assert(gba_cart_cached("hint-one.gba",&hint) && !memcmp(&hint,&id,sizeof(id)));
 assert(gba_cart_identify("hint-two.gba",&id));
 watch_hints=true;hint_count=0;
 gba_cart_remember("hint-two.gba",&id);
 watch_hints=false;
 expect_hint_ops(first,sizeof(first)/sizeof(*first));
 assert(gba_cart_cached("hint-two.gba",&hint) && !memcmp(&hint,&id,sizeof(id)));
 /* the file changes (new SD time): the hint is rewritten, the old one kept as .bak until the rename */
 struct stat st;assert(!stat("hint-two.gba",&st));
 struct timespec times[]={st.st_atim,{.tv_sec=st.st_mtim.tv_sec+60}};
 assert(!utimensat(AT_FDCWD,"hint-two.gba",times,0));
 assert(!gba_cart_cached("hint-two.gba",&hint));
 watch_hints=true;hint_count=0;
 gba_cart_remember("hint-two.gba",&id);
 watch_hints=false;
 expect_hint_ops(rewrite,sizeof(rewrite)/sizeof(*rewrite));
 assert(gba_cart_cached("hint-two.gba",&hint) && !memcmp(&hint,&id,sizeof(id)));
}

/* A process started afresh (as after a power cut: nothing in memory) asks for the quick launch check. */
static bool cached_in_fresh_process(const char *path)
{
 pid_t pid=fork();assert(pid>=0);
 if(!pid){execl("/proc/self/exe","check","--cached",path,(char *)NULL);_exit(2);}
 int status;assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)<2);
 return WEXITSTATUS(status)==0;
}
/* The launch's hint is written after the game (gba_cart_remember_later, then gba_cart_hint_flush once the shelf is
 * back): a launch writes none; lost to a power cut, the next launch checks the whole cartridge and plays; the return
 * to the shelf writes it once; the launch after, even in a fresh process, takes the quick path from the card. */
static void hint_later(void)
{
 static const char *const once[]={"read","write.tmp","read.tmp","rename.tmp"};
 gba_cart_id id,again;
 write_file("later.gba",rom,1024*1024);
 assert(gba_cart_identify("later.gba",&id));
 pid_t pid=fork();assert(pid>=0);
 if(!pid){   /* launch 1, then the power goes: the hint was only in memory */
  watch_hints=true;hint_count=0;
  gba_cart_remember_later("later.gba",NULL,&id);
  _exit(hint_count?1:0);
 }
 int status;assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && !WEXITSTATUS(status));
 /* launch 2: no hint on the card, so the whole cartridge is checked, and it is the same game */
 assert(!cached_in_fresh_process("later.gba") && !gba_cart_cached_for_launch("later.gba",&again));
 assert(gba_cart_identify("later.gba",&again) && !memcmp(again.digest,id.digest,sizeof(id.digest)));
 watch_hints=true;hint_count=0;
 gba_cart_remember_later("later.gba",NULL,&again);
 watch_hints=false;
 assert(!hint_count && !cached_in_fresh_process("later.gba"));
 /* another cartridge's hint read meanwhile (a preview) does not take the pending one's place */
 assert(gba_cart_cached("hint-two.gba",&again));
 /* back on the shelf: written once */
 watch_hints=true;hint_count=0;
 gba_cart_hint_flush();
 gba_cart_hint_flush();
 watch_hints=false;
 expect_hint_ops(once,sizeof(once)/sizeof(*once));
 /* launch 3: the quick path, from the card */
 assert(cached_in_fresh_process("later.gba"));
 printf("PASS GBA launch hint after the game: none written by the launch, full check after a power cut, written once on the return, quick path after\n");
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "menu.inc"
static bool cancel_rom_read(void *arg)
{
 unsigned *calls=arg;
 return ++*calls==3;
}

static void new_game_route(void)
{
 menu_wait();
 gba_cart_id raw,zipped;
 const char *title="New Game.gba";
 write_rom(title,false,128*1024);
 write_rom("Renamed Game.zip",true,128*1024);
 write_rom("Canceled Raw.gba",false,1024*1024);
 write_rom("Canceled Archive.zip",true,1024*1024);
 unsigned calls=0;
 assert(!gba_cart_identify_cancel("Canceled Raw.gba",&raw,cancel_rom_read,&calls) && calls==3);
 calls=0;
 assert(!gba_cart_identify_cancel("Canceled Archive.zip",&zipped,cancel_rom_read,&calls) && calls==3);
 assert(gba_cart_identify(title,&raw) && gba_cart_identify("Renamed Game.zip",&zipped));
 assert(!memcmp(raw.digest,zipped.digest,sizeof raw.digest));
 char key[GBA_ID_LEN],folder[512],old[512],renamed[512];
 gba_saveid_key(&raw,key);
 assert(gba_legacy_route_proof(title,&raw,key)==BBP_LEGACY_CLEAR);
 const char unrelated[] = SAVES "/New Games.sav.bak";
 write_file(unrelated,"different game",14);
 assert(gba_legacy_route_proof(title,&raw,key)==BBP_LEGACY_CLEAR && !unlink(unrelated));
 /* An accented neighbour is another name on FAT (its own long name): it does not hold this game, and the proof
  * leaves it where it is. */
 const char folded[] = SAVES "/Néw Game.sav.tmp";
 write_file(folded,"ambiguous family",16);
 assert(gba_legacy_route_proof(title,&raw,key)==BBP_LEGACY_CLEAR && !access(folded,F_OK) && !unlink(folded));
 char marker[512],record[512];
 gba_rom_owner_path(title,record);
 int n=snprintf(marker,sizeof marker,"%s.bad2",record);
 assert(n>0 && (size_t)n<sizeof marker);
 write_file(marker,"legacy ROM record",17);
 assert(gba_legacy_route_proof(title,&raw,key)==BBP_LEGACY_PRESENT && !unlink(marker));
 const char claim_name[]="new game";
 snprintf(marker,sizeof marker,SAVES "/%08lx.legacy-claim.tmp",
          (unsigned long)crc32(0,(const unsigned char *)claim_name,strlen(claim_name)));
 write_file(marker,"legacy claim",12);
 assert(gba_legacy_route_proof(title,&raw,key)==BBP_LEGACY_PRESENT && !unlink(marker));
 assert(!mkdir(BBP_BACKUPS_DIR,0700));
 char fork[GBA_ID_LEN];
 assert(gba_saveid_fork(&raw,UINT32_C(0x12345678),1,fork));
 assert(!strncmp(fork,"gb4-",4) && !strncmp(key+4,fork+4,6));
 snprintf(marker,sizeof marker,SAVES "/%s.owner",fork);
 assert(!unlink(marker)); /* orphan the fork so only the ring is discoverable */
 snprintf(marker,sizeof marker,BBP_BACKUPS_DIR "/%s",fork);
 assert(!mkdir(marker,0700));
 assert(gba_legacy_route_proof(title,&raw,key)==BBP_LEGACY_PRESENT);
 assert(!rmdir(marker));
 fork[4]=fork[4]=='0'?'1':'0';
 snprintf(marker,sizeof marker,BBP_BACKUPS_DIR "/%s",fork);
 assert(!mkdir(marker,0700));
 assert(gba_legacy_route_proof(title,&raw,key)==BBP_LEGACY_CLEAR);
 assert(!rmdir(marker));
 write_file(SAVES "/New Game.sav.bak","legacy bytes",12);
 assert(gba_saveid_progress_route(title,&raw,folder,sizeof folder,true)==BBP_ROUTE_LEGACY);
 assert(!folder[0] && safe_verify(SAVES "/New Game.sav.bak","legacy bytes",12));
 assert(!unlink(SAVES "/New Game.sav.bak"));

 gba_saveid_route_scope(folder,sizeof folder);
 assert(gba_saveid_open(title,key) && gba_saveid_progress_folder(key)==folder);
 assert(gba_saveid_session_owner(key) && !memcmp(gba_saveid_session_owner(key),raw.digest,sizeof raw.digest));
 snprintf(old,sizeof old,SAVES "/%s.owner",key);
 assert(access(old,F_OK)!=0);
 const char *tag=strrchr(folder,'[');
 assert(tag);
 char tag_name[16];
 size_t tag_bytes=strlen(tag)-2;
 assert(tag_bytes<sizeof tag_name);
 memcpy(tag_name,tag+1,tag_bytes);
 tag_name[tag_bytes]=0;
 assert(bbp_game_folder_path(renamed,sizeof renamed,"Game Boy Advance","My renamed game",tag_name));
 assert(!rename(folder,renamed));
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 assert(gba_saveid_progress_route("Renamed Game.zip",&zipped,folder,sizeof folder,false)==BBP_ROUTE_NEW);
 assert(!strcmp(folder,renamed));
 write_file(SAVES "/Renamed Game.rtc.bad2","legacy clock",12);
 /* A damaged old file beside a committed folder no longer locks the player out: the old-file proof gates a MOVE, a
  * verified committed folder plays (review A2); the old file stays byte for byte where it is. */
 assert(gba_saveid_progress_route("Renamed Game.zip",&zipped,folder,sizeof folder,true)==BBP_ROUTE_NEW);
 assert(!strcmp(folder,renamed) && safe_verify(SAVES "/Renamed Game.rtc.bad2","legacy clock",12));

 /* Adapter plan_path vs move_path: zero SD mutation during plan, exact file and kind match before and after move,
  * and a game with a foreign 0.9.4 family plans as 0 files and stays on the legacy route. */
 rom[0x400]=0x71;
 write_file("b/PlanMove.gba",rom,256*1024);
 gba_cart_id plan_cart;
 char plan_key[GBA_ID_LEN],pbuf[300];
 assert(gba_cart_identify("b/PlanMove.gba",&plan_cart));
 gba_saveid_key(&plan_cart,plan_key);
 bbp_game pg={.system=GBA_SYSTEM_ID,.key=plan_key};
 bbp_path(pbuf,sizeof pbuf,BBP_BATTERY,&pg,0,NULL);write_file(pbuf,"bat-plan",8);
 bbp_path(pbuf,sizeof pbuf,BBP_RTC,&pg,0,NULL);write_file(pbuf,"rtc-plan",8);
 bbp_path(pbuf,sizeof pbuf,BBP_POSTCARD,&pg,0,"");write_file(pbuf,"con-plan",8);
 bbp_path(pbuf,sizeof pbuf,BBP_POSTCARD,&pg,0,".thm");write_file(pbuf,"thm-plan",8);
 bbp_path(pbuf,sizeof pbuf,BBP_CONFIG_GAME,&pg,0,NULL);write_file(pbuf,"screen_size=1\n",14);
 bb_move_plan before_move,after_move;
 assert(gba_saveid_plan_path("b/PlanMove.gba",&before_move));
 assert(before_move.files==5 && before_move.receipted==0);
 assert(before_move.by_kind[BB_PLAN_BATTERY]==1 && before_move.by_kind[BB_PLAN_CLOCK]==1 &&
        before_move.by_kind[BB_PLAN_STATE]==1 && before_move.by_kind[BB_PLAN_POSTCARD_PIC]==1 &&
        before_move.by_kind[BB_PLAN_SETTINGS]==1);
 /* Planning created no game folder. */
 assert(gba_saveid_progress_route("b/PlanMove.gba",&plan_cart,folder,sizeof folder,false)==BBP_ROUTE_LEGACY);
 assert(gba_saveid_move_path("b/PlanMove.gba")==0);
 assert(gba_saveid_plan_path("b/PlanMove.gba",&after_move));
 assert(after_move.files==before_move.files && after_move.receipted==before_move.files &&
        after_move.kinds_mask==before_move.kinds_mask &&
        !memcmp(after_move.by_kind,before_move.by_kind,sizeof after_move.by_kind));
 /* Foreign 0.9.4 family: plan_path reports 0 files and move_path leaves it on legacy (2). */
 rom[0x400]=0x72;
 write_file("c/Foreign.gba",rom,256*1024);
 assert(gba_cart_identify("c/Foreign.gba",&plan_cart));
 gba_saveid_key(&plan_cart,plan_key);
 pg.key=plan_key;
 bbp_path(pbuf,sizeof pbuf,BBP_BATTERY,&pg,0,NULL);write_file(pbuf,"bat-for",7);
 write_file(SAVES "/Foreign.sav.bak","094-foreign",11);
 bb_move_plan foreign_plan;
 assert(gba_saveid_plan_path("c/Foreign.gba",&foreign_plan));
 assert(foreign_plan.files==0 && foreign_plan.receipted==0 && foreign_plan.kinds_mask==0);
 assert(gba_saveid_move_path("c/Foreign.gba")==2);
 puts("GBA raw and ZIP folder owner, legacy copies, plan_path==move_path and renamed route PASS");
}

static double elapsed_ms(const struct timespec *a,const struct timespec *b)
{
 return (double)(b->tv_sec-a->tv_sec)*1000.0 + (double)(b->tv_nsec-a->tv_nsec)/1e6;
}

static void plan_380_fixture(void)
{
 enum { GAMES = 380, LEGACY = 40, ROM_BYTES = 256 * 1024 };
 assert(!mkdir("roms380",0700));
 char paths[GAMES][64];
 memcpy(rom+0xac,"P380",4);
 unsigned sum=0;for(unsigned i=0xa0;i<=0xbc;i++)sum+=rom[i];rom[0xbd]=-sum-0x19;
 for(unsigned i=0;i<GAMES;i++) {
  snprintf(paths[i],sizeof paths[i],"roms380/game-%03u.gba",i);
  rom[0x200]=(unsigned char)(i&0xff);
  rom[0x201]=(unsigned char)(i>>8);
  write_file(paths[i],rom,ROM_BYTES);
 }
 /* System config files alone must not trigger per-game legacy scanning on a clean card. */
 write_file(APP_SD_ROOT "/config/gba.ini","screen_size=1\n",14);
 write_file(APP_SD_ROOT "/config/gb-settings.ini","rewind=1\n",9);
 assert(!gba_saveid_has_legacy());

 struct timespec t0,t1;
 watch_rom_opens=true;rom_opens=0;
 clock_gettime(CLOCK_MONOTONIC,&t0);
 gba_saveid_plan_scope(true);
 unsigned total=0,receipted=0;
 for(unsigned i=0;i<GAMES;i++) {
  bb_move_plan p;
  assert(gba_saveid_plan_path(paths[i],&p));
  total+=p.files;receipted+=p.receipted;
 }
 gba_saveid_plan_scope(false);
 clock_gettime(CLOCK_MONOTONIC,&t1);
 watch_rom_opens=false;
 assert(total==0 && receipted==0 && rom_opens==0);
 double clean_ms=elapsed_ms(&t0,&t1);

 /* Plant 40 played 0.9.5 games (real .rom-owner + 1 legacy battery save each = 40 legacy files). */
 for(unsigned k=0;k<LEGACY;k++) {
  unsigned idx=k*9;
  char key[GBA_ID_LEN],sav[300];
  assert(gba_saveid_open(paths[idx],key));
  gba_saveid_close();
  bbp_game g={.system=GBA_SYSTEM_ID,.key=key};
  bbp_path(sav,sizeof sav,BBP_BATTERY,&g,0,NULL);
  write_file(sav,"battery-380",11);
 }
 assert(gba_saveid_has_legacy());

 watch_rom_opens=true;rom_opens=0;
 clock_gettime(CLOCK_MONOTONIC,&t0);
 gba_saveid_plan_scope(true);
 total=receipted=0;
 for(unsigned i=0;i<GAMES;i++) {
  bb_move_plan p;
  assert(gba_saveid_plan_path(paths[i],&p));
  total+=p.files;receipted+=p.receipted;
 }
 gba_saveid_plan_scope(false);
 clock_gettime(CLOCK_MONOTONIC,&t1);
 watch_rom_opens=false;
 assert(total==LEGACY && receipted==0 && rom_opens==LEGACY);
 double legacy_ms=elapsed_ms(&t0,&t1);

 /* Move 2 games and re-plan all 380: total stays 40, receipted becomes 2, still only 40 ROMs opened. */
 assert(gba_saveid_move_path(paths[0])==0);
 assert(gba_saveid_move_path(paths[9])==0);
 watch_rom_opens=true;rom_opens=0;
 gba_saveid_plan_scope(true);
 total=receipted=0;
 for(unsigned i=0;i<GAMES;i++) {
  bb_move_plan p;
  assert(gba_saveid_plan_path(paths[i],&p));
  total+=p.files;receipted+=p.receipted;
 }
 gba_saveid_plan_scope(false);
 watch_rom_opens=false;
 assert(total==LEGACY && receipted==2 && rom_opens==LEGACY);
 printf("GBA plan-380 PASS: clean=%.2f ms (0/%u ROM opens), 40-legacy=%.2f ms (%u/%u ROM opens, resume 2/%u)\n",
  clean_ms,GAMES,legacy_ms,LEGACY,GAMES,LEGACY);
}

/* F4: GBA ROM revision A played in 0.9.5, replaced at the same path by revision B of the same game code.
 * Must route B to BBP_ROUTE_LEGACY (never silently create an empty new folder abandoning A's save). */
/* A process cut right after a directory rename into a whole backup (R1 of a swap). */
static bool cut_after_whole,cut_after_install;   /* ... or right after a new folder is installed (next -> live) */
int __real_renameat2(int fa,const char *oldpath,int fb,const char *newpath,unsigned flags);
int __wrap_renameat2(int fa,const char *oldpath,int fb,const char *newpath,unsigned flags)
{
 int r=__real_renameat2(fa,oldpath,fb,newpath,flags);
 if(cut_after_whole && strstr(newpath,"/Whole/"))_exit(r?43:42);
 if(cut_after_install && strstr(oldpath,"-next") && !strstr(newpath,"/.gen-") && !strstr(newpath,"/Whole/"))_exit(r?43:42);
 return r;
}
/* The card's free space as the movers see it, capped (0: the real figure): a card too full for one copy only. */
static uint64_t free_cap;
uint64_t __real_bbfs_free_bytes(const char *path);
uint64_t __wrap_bbfs_free_bytes(const char *path){uint64_t f=__real_bbfs_free_bytes(path);return free_cap && f>free_cap?free_cap:f;}
static bbm_legacy_choice path_answer=BBM_CHOICE_USE_OLDER;
static unsigned path_asked;
static bbm_legacy_choice answer_path(const bbm_legacy_choice_info *info,void *ctx){(void)info;(void)ctx;path_asked++;return path_answer;}
static void set_code(const char code[4],unsigned char tweak)
{
 memcpy(rom+0xac,code,4);
 unsigned sum=0;for(unsigned i=0xa0;i<=0xbc;i++)sum+=rom[i];rom[0xbd]=-sum-0x19;
 rom[0x400]=tweak;
}
#include "flat_alias.inc"
static bool torn_first_record(const char *path)
{
 char file[512],tmp[600];
 if(!gba_rom_owner_new_path(path,file))return false;
 snprintf(tmp,sizeof tmp,"%s.tmp",file);
 if(rename(file,tmp))return false;
 return !truncate(tmp,3);          /* a first write cut short: only a short temp */
}

/* Path-owner records and revisions: (L1a) a first launch whose first record write was cut short
 * launches again with the same ROM and writes it; (L1b) a same-code replacement ROM at that path is a new game, never
 * "another revision"; (R1) revision B launched after A's Use older was cut right after R1 adopts A's progress, the
 * swap finished first. */
static int path_records_fixture(void)
{
 int failed=0;
 char key[GBA_ID_LEN],found_path[512];
 gba_cart_id found;
 set_code("TRNA",0x41);
 write_file("a/TornRec.gba",rom,256*1024);
 assert(gba_saveid_move_path("a/TornRec.gba")==0);
 bbp_session_end();
 assert(gba_saveid_path_owner("a/TornRec.gba",found_path,&found)==1);
 assert(torn_first_record("a/TornRec.gba"));
 bool l1a=gba_saveid_move_path("a/TornRec.gba")==0 && gba_saveid_path_owner("a/TornRec.gba",found_path,&found)==1;
 bbp_session_end();
 printf("%s L1a: a first path record cut short is written again on the next launch\n",l1a?"PASS":"FAIL");
 failed|=!l1a;

 set_code("TRNB",0x51);
 write_file("a/TornNew.gba",rom,256*1024);
 assert(gba_saveid_move_path("a/TornNew.gba")==0);
 bbp_session_end();
 assert(torn_first_record("a/TornNew.gba"));
 set_code("TRNB",0x52);                 /* same code, other bytes, same path */
 write_file("a/TornNew.gba",rom,256*1024);
 bool l1b=gba_saveid_move_path("a/TornNew.gba")==0;
 bbp_session_end();
 printf("%s L1b: a replacement at a path whose record was never written is a new game, not another revision\n",l1b?"PASS":"FAIL");
 failed|=!l1b;

 static bbm_cards cards;
 cards=(bbm_cards){.ask=answer_path};
 bbm_set_cards(&cards);
 set_code("REVR",0x61);
 write_file("a/CutRev.gba",rom,256*1024);
 char folder_a[512]={0},folder_b[512]={0},bat[640];
 gba_saveid_route_scope(folder_a,sizeof folder_a);
 assert(gba_saveid_open("a/CutRev.gba",key));
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 assert(folder_a[0]);
 bbp_game g={.system=GBA_SYSTEM_ID,.key=key};
 char loose[300];
 bbp_path(loose,sizeof loose,BBP_BATTERY,&g,0,NULL);
 write_file(loose,"A-older-095",11);
 pid_t pid=fork();
 assert(pid>=0);
 if(!pid){
  cut_after_whole=true;
  /* Recreate a swap already committed by an earlier build. */
  bbm_game move={.old=&g,.settings_in_config=true};
  bbm_set_legacy_choice_handler(answer_path,NULL);
  (void)bbm_resync(folder_a,&move);
  _exit(1);
 }
 int status;
 assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==42);
 path_answer=BBM_CHOICE_KEEP_CURRENT;
 set_code("REVR",0x62);                 /* revision B replaces A at the same path; A is gone from the library */
 write_file("a/CutRev.gba",rom,256*1024);
 gba_saveid_route_scope(folder_b,sizeof folder_b);
 bool opened=gba_saveid_open("a/CutRev.gba",key);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 bbt_save_path(bat, sizeof bat, folder_b);
 bool r1=opened && folder_b[0] && strcmp(folder_a,folder_b) && safe_verify(bat,"A-older-095",11);
 printf("%s RevisionAfterR1: revision B after A's Use older cut at R1 adopts A's finished progress\n",r1?"PASS":"FAIL");
 failed|=!r1;
 bbm_set_cards(NULL);
 return failed;
}

/* Revision fixes: (AdoptAfterChange) revision A's released save changed after
 * its move, A gone from the library: revision B adopts A's folder as it is instead of failing; (AdoptCutBeforeRecord)
 * B's adoption cut right after B's folder was installed, before the path record names B: B's next launch routes to
 * its folder; (BatchSeesBak) a path record whose only copy is its backup still tells a batch that another revision
 * was played here: the batch defers instead of publishing B blank. */
static int revision_fixes_fixture(void)
{
 int failed=0;
 char key[GBA_ID_LEN],fa[512]={0},fb[512]={0},bat[640],loose[300];
 static bbm_cards cards;
 cards=(bbm_cards){.ask=answer_path};
 bbm_set_cards(&cards);
 path_answer=BBM_CHOICE_KEEP_CURRENT;
 /* The folder remains the only source even after a downgrade. */
 set_code("REVC",0x71);
 write_file("a/ChangedRev.gba",rom,256*1024);
 gba_saveid_route_scope(fa,sizeof fa);
 bool ok=gba_saveid_open("a/ChangedRev.gba",key);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 bbp_game g={.system=GBA_SYSTEM_ID,.key=key};
 bbp_path(loose,sizeof loose,BBP_BATTERY,&g,0,NULL);
 bbt_save_path(bat,sizeof bat,fa);
 write_file(bat,"A-in-folder",11);
 write_file(loose,"A-loose-changed",15);           /* the released save changed after the move */
 set_code("REVC",0x72);
 write_file("a/ChangedRev.gba",rom,256*1024);
 path_answer=BBM_CHOICE_HOLD;
 path_asked=0;
 gba_saveid_route_scope(fb,sizeof fb);
 bool held=gba_saveid_open("a/ChangedRev.gba",key) && path_asked==0 && safe_verify(bat,"A-in-folder",11) &&
  safe_verify(loose,"A-loose-changed",15);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 fb[0]=0;
 path_answer=BBM_CHOICE_KEEP_CURRENT;
 path_asked=0;
 gba_saveid_route_scope(fb,sizeof fb);
 ok=ok && gba_saveid_open("a/ChangedRev.gba",key);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 bbt_save_path(bat,sizeof bat,fb);
 bool changed=ok && held && path_asked==0 && fb[0] && strcmp(fa,fb) && safe_verify(bat,"A-in-folder",11);
 printf("%s AdoptAfterChange: only the current folder plays, no downgrade question\n",changed?"PASS":"FAIL");
 failed|=!changed;
 /* A large stale flat battery cannot be selected, even when the answer would have been Use older. */
 static char big[256*1024];
 memset(big,'U',sizeof big);
 set_code("REVU",0x91);
 write_file("a/OlderRev.gba",rom,256*1024);
 fa[0]=fb[0]=0;
 gba_saveid_route_scope(fa,sizeof fa);
 ok=gba_saveid_open("a/OlderRev.gba",key);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 g=(bbp_game){.system=GBA_SYSTEM_ID,.key=key};
 bbp_path(loose,sizeof loose,BBP_BATTERY,&g,0,NULL);
 bbt_save_path(bat,sizeof bat,fa);
 write_file(bat,"U-in-folder",11);
 write_file(loose,big,sizeof big);                 /* the 0.9.5 save grew after the move */
 set_code("REVU",0x92);
 write_file("a/OlderRev.gba",rom,256*1024);
 path_answer=BBM_CHOICE_USE_OLDER;
 path_asked=0;
 free_cap=1;
 gba_saveid_route_scope(fb,sizeof fb);
 bool refused=!gba_saveid_open("a/OlderRev.gba",key) && !path_asked && safe_verify(bat,"U-in-folder",11);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 free_cap=0;
 fb[0]=0;
 path_asked=0;
 gba_saveid_route_scope(fb,sizeof fb);
 ok=ok && gba_saveid_open("a/OlderRev.gba",key);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 bbt_save_path(bat,sizeof bat,fb);
 bool older=ok && refused && !path_asked && fb[0] && strcmp(fa,fb) && safe_verify(bat,"U-in-folder",11) && safe_verify(loose,big,sizeof big);
 printf("%s AdoptAfterUseOlder: a full card refuses the copy, retry copies the folder battery\n",older?"PASS":"FAIL");
 failed|=!older;
 path_answer=BBM_CHOICE_KEEP_CURRENT;
 /* AdoptCutBeforeRecord */
 set_code("REVD",0x81);
 write_file("a/CutAdopt.gba",rom,256*1024);
 fa[0]=fb[0]=0;
 gba_saveid_route_scope(fa,sizeof fa);
 ok=gba_saveid_open("a/CutAdopt.gba",key);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 bbt_save_path(bat,sizeof bat,fa);
 write_file(bat,"D-in-folder",11);
 set_code("REVD",0x82);
 write_file("a/CutAdopt.gba",rom,256*1024);
 pid_t pid=fork();
 assert(pid>=0);
 if(!pid){
  cut_after_install=true;
  gba_saveid_route_scope(fb,sizeof fb);
  (void)gba_saveid_open("a/CutAdopt.gba",key);
  _exit(1);
 }
 int status;
 assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==42);
 gba_saveid_route_scope(fb,sizeof fb);
 ok=ok && gba_saveid_open("a/CutAdopt.gba",key);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 bbt_save_path(bat,sizeof bat,fb);
 bool cut=ok && fb[0] && strcmp(fa,fb) && safe_verify(bat,"D-in-folder",11);
 printf("%s AdoptCutBeforeRecord: an adoption cut before its path record is rewritten launches its folder next time\n",cut?"PASS":"FAIL");
 failed|=!cut;
 /* BatchSeesBak */
 set_code("REVE",0x91);
 write_file("a/BakRec.gba",rom,256*1024);
 assert(gba_saveid_move_path("a/BakRec.gba")==0);
 bbp_session_end();
 char file[512],bak[600];
 assert(gba_rom_owner_new_path("a/BakRec.gba",file));
 snprintf(bak,sizeof bak,"%s.bak",file);
 assert(!rename(file,bak));                          /* only the record's backup is left */
 set_code("REVE",0x92);
 write_file("a/BakRec.gba",rom,256*1024);
 gba_saveid_plan_scope(true);
 int rc=gba_saveid_move_path("a/BakRec.gba");
 gba_saveid_plan_scope(false);
 bbp_session_end();
 printf("%s BatchSeesBak: a batch reads a path record kept only in its backup and defers revision B (rc %d)\n",rc==2?"PASS":"FAIL",rc);
 failed|=rc!=2;
 bbm_set_cards(NULL);
 path_answer=BBM_CHOICE_USE_OLDER;
 return failed;
}

/* The path record is a hint:
 * (ZeroedRecordOwnFolder) a game whose own folder exists finds its path record only as a zeroed temp (a write torn
 * to zeros): its launch and a batch route to its folder and the record is written again; (ZeroedRecordOtherRevision)
 * revision B at a path whose record was torn by A's write, A's folder holding the battery: B starts a folder of its
 * own and never takes A's file-name save or folder. */
static bool zero_record(const char *path)
{
 char file[512],tmp[600];
 struct stat st;
 if(!gba_rom_owner_new_path(path,file) || stat(file,&st))return false;
 snprintf(tmp,sizeof tmp,"%s.tmp",file);
 if(rename(file,tmp))return false;
 char *z=calloc(1,(size_t)st.st_size);
 FILE *f=fopen(tmp,"wb");
 bool ok=z && f && fwrite(z,1,(size_t)st.st_size,f)==(size_t)st.st_size;
 if(f)fclose(f);
 free(z);
 return ok;
}
/* UnreadableRecord: a path record that cannot be READ (an I/O error) is unknown: the
 * launch is refused and nothing is published or rewritten; with the card readable again, revision B adopts A's save
 * (RevisionUnknownWaits) and a 0.9.4 name-keyed save is still adopted (NameSaveKeptOnError). */
static int count_gba_folders(void)
{
 DIR *d=opendir(BB_PROGRESS_ROOT "/Game Boy Advance");int n=0;
 for(struct dirent *e;d && (e=readdir(d));) if(e->d_name[0]!='.')n++;
 if(d)closedir(d);
 return n;
}
static int unreadable_record_fixture(void)
{
 int failed=0;
 char key[GBA_ID_LEN],fa[512]={0},fb[512]={0},bat[640],name_sav[128];
 static bbm_cards cards;
 cards=(bbm_cards){.ask=answer_path};
 bbm_set_cards(&cards);
 path_answer=BBM_CHOICE_KEEP_CURRENT;
 set_code("EIOA",0xc1);
 write_file("a/EioRev.gba",rom,256*1024);
 gba_saveid_route_scope(fa,sizeof fa);
 bool ok=gba_saveid_open("a/EioRev.gba",key);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 bbt_save_path(bat,sizeof bat,fa);
 write_file(bat,"EA-own-bytes",12);
 set_code("EIOA",0xc2);                            /* revision B at the same path; A gone from the library */
 write_file("a/EioRev.gba",rom,256*1024);
 int before=count_gba_folders();
 eio_owner_records=true;
 gba_saveid_route_scope(fb,sizeof fb);
 bool refused=!gba_saveid_open("a/EioRev.gba",key);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 eio_owner_records=false;
 refused=refused && count_gba_folders()==before;
 fb[0]=0;
 gba_saveid_route_scope(fb,sizeof fb);
 bool adopted=gba_saveid_open("a/EioRev.gba",key);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 bbt_save_path(bat,sizeof bat,fb);
 adopted=adopted && fb[0] && strcmp(fa,fb) && safe_verify(bat,"EA-own-bytes",12);
 bool rev=ok && refused && adopted;
 printf("%s RevisionUnknownWaits: an unreadable path record refuses revision B (nothing published); readable again, B adopts A\n",rev?"PASS":"FAIL");
 failed|=!rev;
 /* NameSaveKeptOnError: a 0.9.4 save found by the ROM's name, the path record unreadable */
 set_code("EIOB",0xd1);
 write_file("a/Name94.gba",rom,256*1024);
 snprintf(name_sav,sizeof name_sav,SAVES "/Name94.sav");
 write_file(name_sav,"name-keyed-094",14);
 char rec_file[512];assert(gba_rom_owner_new_path("a/Name94.gba",rec_file));
 char *dir=strdup(rec_file);*strrchr(dir,'/')=0;mkdir(dir,0700);free(dir);
 FILE *f=fopen(rec_file,"wb");assert(f);fputs("x",f);fclose(f);   /* something there to fail reading */
 before=count_gba_folders();
 eio_owner_records=true;
 char fn[512]={0};
 gba_saveid_route_scope(fn,sizeof fn);
 bool refused2=!gba_saveid_open("a/Name94.gba",key);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 eio_owner_records=false;
 refused2=refused2 && count_gba_folders()==before && safe_verify(name_sav,"name-keyed-094",14);
 fn[0]=0;
 gba_saveid_route_scope(fn,sizeof fn);
 bool later=gba_saveid_open("a/Name94.gba",key);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 bbt_save_path(bat,sizeof bat,fn);
 /* readable again: the 0.9.4 save is the game's (moved into its folder, or played where it is) */
 refused2=refused2 && later && (fn[0] ? safe_verify(bat,"name-keyed-094",14) : safe_verify(name_sav,"name-keyed-094",14));
 printf("%s NameSaveKeptOnError: an unreadable path record never launches blank over a 0.9.4 name-keyed save\n",refused2?"PASS":"FAIL");
 failed|=!refused2;
 bbm_set_cards(NULL);
 path_answer=BBM_CHOICE_USE_OLDER;
 return failed;
}

/* RecordValidation: the path-record reader never returns a record that is not
 * whole: a temp torn to zeros, an empty path, a zero digest are "not written" / unusable, never 1; a record of
 * another ROM path is never adopted from. Same layout as gba_saveid.c's played_cart. */
typedef struct { char path[512]; gba_cart_id cart; uint32_t crc; } test_record;
static bool put_record(const char *file,const char *rec_path,unsigned char digest_byte)
{
 test_record r;
 memset(&r,0,sizeof r);
 snprintf(r.path,sizeof r.path,"%s",rec_path);
 memset(r.cart.digest,digest_byte,sizeof r.cart.digest);
 r.crc=(uint32_t)crc32(0,(const unsigned char *)&r,offsetof(test_record,crc));
 FILE *f=fopen(file,"wb");
 bool ok=f && fwrite(&r,1,sizeof r,f)==sizeof r;
 if(f)fclose(f);
 return ok;
}
static int record_validation_fixture(void)
{
 int failed=0;
 char file[512],tmp[600],got_path[512],key[GBA_ID_LEN],folder[512]={0},bat[640];
 gba_cart_id got;
 const char *rom_path="a/RecVal.gba";
 assert(gba_rom_owner_new_path(rom_path,file));
 snprintf(tmp,sizeof tmp,"%s.tmp",file);
 char *dir=strdup(file);*strrchr(dir,'/')=0;mkdir(dir,0700);free(dir);
 /* a temp of zeros only */
 char zeros[sizeof(test_record)]={0};
 FILE *f=fopen(tmp,"wb");assert(f && fwrite(zeros,1,sizeof zeros,f)==sizeof zeros);fclose(f);
 bool zero_tmp=gba_saveid_path_owner(rom_path,got_path,&got)==0;
 /* the record written over it: the zeros go aside, never into its backup */
 set_code("RVAZ",0xb2);
 write_file("a/RecValZ.gba",rom,256*1024);
 char zfile[512],zbak[600],ztmp[600];
 assert(gba_rom_owner_new_path("a/RecValZ.gba",zfile));
 snprintf(ztmp,sizeof ztmp,"%s.tmp",zfile);
 snprintf(zbak,sizeof zbak,"%s.bak",zfile);
 f=fopen(ztmp,"wb");assert(f && fwrite(zeros,1,sizeof zeros,f)==sizeof zeros);fclose(f);
 char zfolder[512]={0};
 gba_saveid_route_scope(zfolder,sizeof zfolder);
 bool zopen=gba_saveid_open("a/RecValZ.gba",key);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 const unsigned char *none=NULL;(void)none;
 bool zero_bak=zopen && gba_saveid_path_owner("a/RecValZ.gba",got_path,&got)==1 && !strcmp(got_path,"a/RecValZ.gba");
 FILE *bf=fopen(zbak,"rb");
 if(bf){ char b[sizeof(test_record)];size_t n=fread(b,1,sizeof b,bf);fclose(bf);
  bool allzero=n==sizeof b;for(size_t i=0;allzero && i<n;i++)if(b[i])allzero=false;
  if(allzero)zero_bak=false; }
 zero_tmp=zero_tmp && zero_bak;
 rename(tmp,"sdmc:/recval-zero-aside");
 /* whole-looking records: empty path, zero digest */
 assert(put_record(file,"",0x5a));
 bool empty=gba_saveid_path_owner(rom_path,got_path,&got)!=1;
 assert(put_record(file,rom_path,0));
 bool zero_digest=gba_saveid_path_owner(rom_path,got_path,&got)!=1;
 /* a record of another ROM path: the launch plays its own fresh folder, nothing adopted */
 assert(put_record(file,"a/SomeOther.gba",0x5a));
 set_code("RVAL",0xb1);
 write_file(rom_path,rom,256*1024);
 gba_saveid_route_scope(folder,sizeof folder);
 bool opened=gba_saveid_open(rom_path,key);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 bbt_save_path(bat,sizeof bat,folder);
 bool other=opened && folder[0] && access(bat,F_OK)!=0 && gba_saveid_path_owner(rom_path,got_path,&got)==1 &&
  !strcmp(got_path,rom_path);
 bool ok=zero_tmp && empty && zero_digest && other;
 printf("%s RecordValidation: zeroed temp %d, empty path %d, zero digest %d, other ROM path %d (never a record to adopt from)\n",
  ok?"PASS":"FAIL",zero_tmp,empty,zero_digest,other);
 failed|=!ok;
 return failed;
}

static int hint_record_fixture(void)
{
 int failed=0;
 char key[GBA_ID_LEN],fa[512]={0},again[512]={0},fb[512]={0},bat[640],found_path[512];
 gba_cart_id found;
 static bbm_cards cards;
 cards=(bbm_cards){.ask=answer_path};
 bbm_set_cards(&cards);
 path_answer=BBM_CHOICE_KEEP_CURRENT;
 set_code("HNTA",0xa1);
 write_file("a/Hint.gba",rom,256*1024);
 gba_saveid_route_scope(fa,sizeof fa);
 bool ok=gba_saveid_open("a/Hint.gba",key);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 bbt_save_path(bat,sizeof bat,fa);
 write_file(bat,"H-own-bytes",11);
 assert(zero_record("a/Hint.gba"));
 gba_saveid_route_scope(again,sizeof again);
 ok=ok && gba_saveid_open("a/Hint.gba",key);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 bool own=ok && !strcmp(fa,again) && safe_verify(bat,"H-own-bytes",11) &&
  gba_saveid_path_owner("a/Hint.gba",found_path,&found)==1;
 assert(zero_record("a/Hint.gba"));
 gba_saveid_plan_scope(true);
 int rc=gba_saveid_move_path("a/Hint.gba");
 gba_saveid_plan_scope(false);
 bbp_session_end();
 own=own && rc==0 && safe_verify(bat,"H-own-bytes",11);
 printf("%s ZeroedRecordOwnFolder: a zeroed path record never blocks the game whose folder exists (launch and batch)\n",own?"PASS":"FAIL");
 failed|=!own;
 /* ZeroedRecordOtherRevision */
 assert(zero_record("a/Hint.gba"));
 set_code("HNTA",0xa2);
 write_file("a/Hint.gba",rom,256*1024);
 gba_saveid_route_scope(fb,sizeof fb);
 ok=gba_saveid_open("a/Hint.gba",key);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
 char bat_b[640];
 bbt_save_path(bat_b,sizeof bat_b,fb);
 bool other=ok && fb[0] && strcmp(fb,fa) && access(bat_b,F_OK)!=0 && safe_verify(bat,"H-own-bytes",11);
 printf("%s ZeroedRecordOtherRevision: a revision finding only a zeroed record starts its own folder; the other keeps its save\n",other?"PASS":"FAIL");
 failed|=!other;
 bbm_set_cards(NULL);
 path_answer=BBM_CHOICE_USE_OLDER;
 return failed;
}

static int pick_newest(const bbm_whole_backup *list,int n,bbm_pick_reason hold,void *ctx){(void)list;(void)hold;(void)ctx;return n>0?0:-1;}
static bool whole_has_preimage(const char *dir,int depth)
{
 DIR *d=opendir(dir);bool hit=false;
 for(struct dirent *e;d && !hit && (e=readdir(d));){
  if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;
  char p[900];snprintf(p,sizeof p,"%s/%s",dir,e->d_name);
  if(!strncmp(e->d_name,"moved.id.o-",11))hit=true;
  else if(depth<4 && e->d_type==DT_DIR)hit=whole_has_preimage(p,depth+1);
 }
 if(d)closedir(d);
 return hit;
}

/* HeldOptions (L2): a game held by its receipt work (a receipt pre-image, no receipt) refuses its settings route, yet
 * its Earlier saves entry puts a verified whole backup back by a normal restore, the held files kept whole in Backups,
 * and the settings route opens again. Through the GBA adapter's real routes. */
static int held_options_fixture(void)
{
 char key[GBA_ID_LEN],folder[512],loose[300],id[GBA_ID_LEN],sfolder[512],receipt[640],pre[700],bat[640];
 gba_cart_id cart;
 static bbm_cards cards;
 cards=(bbm_cards){.ask=answer_path,.pick_whole=pick_newest};
 bbm_set_cards(&cards);
 path_answer=BBM_CHOICE_USE_OLDER;
 set_code("HLDO",0x71);
 write_file("a/HeldOpt.gba",rom,256*1024);
 assert(gba_cart_identify("a/HeldOpt.gba",&cart));
 gba_saveid_key(&cart,key);
 bbp_game g={.system=GBA_SYSTEM_ID,.key=key};
 bbp_path(loose,sizeof loose,BBP_BATTERY,&g,0,NULL);
 write_file(loose,"h-first",7);
 assert(gba_saveid_move_path("a/HeldOpt.gba")==0);
 bbp_session_end();
 write_file(loose,"h-older",7);
 /* Prepare a whole backup through the old generation engine, as an earlier build could. */
 assert(gba_saveid_progress_route("a/HeldOpt.gba",&cart,folder,sizeof folder,false)==BBP_ROUTE_NEW);
 char hex[65];bbp_owner_hex(cart.digest,hex);
 bbm_game move={.old=&g,.settings_in_config=true,.dest_history_key=hex};
 bbm_set_legacy_choice_handler(answer_path,NULL);
 assert(bbm_resync(folder,&move)==BBM_SYNC_UPDATED);
 bbm_set_legacy_choice_handler(NULL,NULL);
 path_answer=BBM_CHOICE_KEEP_CURRENT;
 assert(gba_saveid_progress_route("a/HeldOpt.gba",&cart,folder,sizeof folder,false)==BBP_ROUTE_NEW);
 snprintf(receipt,sizeof receipt,"%s/moved.id",folder);
 snprintf(pre,sizeof pre,"%s/moved.id.o-0000000000000001-0000000000000000",folder);
 assert(!rename(receipt,pre));                                /* receipt work held outside the model */
 bool refused=!gba_saveid_settings_route("a/HeldOpt.gba",id,sfolder,sizeof sfolder);
 bool restored=gba_saveid_earlier_saves("a/HeldOpt.gba")==1;
 bbp_session_end();
 bbt_save_path(bat, sizeof bat, folder);
 bool reopened=gba_saveid_settings_route("a/HeldOpt.gba",id,sfolder,sizeof sfolder) && safe_verify(bat,"h-first",7);
 bool kept=whole_has_preimage(APP_SD_ROOT "/Saves/Backups",0);
 bbm_set_cards(NULL);
 bool ok=refused && restored && reopened && kept;
 if(!ok)printf("held options: refused=%d restored=%d reopened=%d kept=%d\n",refused,restored,reopened,kept);
 printf("%s HeldOptions: a receipt-held game refuses its settings, Earlier saves restores it (held files kept), settings open again\n",ok?"PASS":"FAIL");
 return !ok;
}

/* The released layout as names and bytes (saves, states, config): one checksum per tree. On a case-insensitive card
 * saves is also the folder layout's Saves: its entries there (system folders, Backups, fences) are not 0.9.5 files. */
static bool saves_is_root_of_both;
static uint32_t tree_sum(const char *dir,uint32_t sum)
{
 bool skip_new=saves_is_root_of_both && !strcmp(dir,APP_SD_ROOT "/saves");
 DIR *d=opendir(dir);
 if(!d)return crc32(sum,(const Bytef *)dir,(uInt)strlen(dir));
 char (*names)[256]=NULL;unsigned n=0;
 for(struct dirent *e;(e=readdir(d));){
  if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;
  if(skip_new && test_new_layout_entry(e->d_name))continue;
  names=realloc(names,(n+1)*sizeof *names);assert(names);
  snprintf(names[n++],256,"%s",e->d_name);
 }
 closedir(d);
 if(n>1)qsort(names,n,sizeof *names,(int(*)(const void*,const void*))strcmp);
 for(unsigned i=0;i<n;i++){
  char path[800];struct stat st;
  snprintf(path,sizeof path,"%s/%s",dir,names[i]);
  sum=crc32(sum,(const Bytef *)path,(uInt)strlen(path));
  assert(!lstat(path,&st));
  if(S_ISDIR(st.st_mode)){sum=tree_sum(path,sum);continue;}
  FILE *f=fopen(path,"rb");assert(f);
  unsigned char buf[4096];size_t got;
  while((got=fread(buf,1,sizeof buf,f))>0)sum=crc32(sum,buf,(uInt)got);
  fclose(f);
 }
 free(names);
 return sum;
}
static uint32_t released_tree(void)
{
 saves_is_root_of_both=test_one_folder(APP_SD_ROOT "/saves",APP_SD_ROOT "/Saves");
 return tree_sum(APP_SD_ROOT "/config",tree_sum(APP_SD_ROOT "/states",tree_sum(APP_SD_ROOT "/saves",0)));
}
static bbm_legacy_choice keep_answer(const bbm_legacy_choice_info *info,void *ctx){(void)info;(*(int *)ctx)++;return BBM_CHOICE_KEEP_CURRENT;}

/* Once moved, even a renamed game ignores changed flat files. */
static int keep_tree_fixture(void)
{
 rom[0x400]=0x7a;
 write_file("a/KeepTree.gba",rom,256*1024);
 gba_cart_id cart;
 char key[GBA_ID_LEN],bat[300];
 assert(gba_cart_identify("a/KeepTree.gba",&cart));
 gba_saveid_key(&cart,key);
 bbp_game g={.system=GBA_SYSTEM_ID,.key=key};
 bbp_path(bat,sizeof bat,BBP_BATTERY,&g,0,NULL);
 write_file(bat,"keep-first",10);
 assert(gba_saveid_move_path("a/KeepTree.gba")==0);
 bbp_session_end();
 assert(!rename("a/KeepTree.gba","b/KeepTree.gba"));
 write_file(bat,"keep-changed-095",16);
 int asked=0;
 static bbm_cards cards;
 cards=(bbm_cards){.ask=keep_answer,.ctx=&asked};
 bbm_set_cards(&cards);
 uint32_t before=released_tree();
 bool settled=gba_saveid_move_path("b/KeepTree.gba")==0 && !asked;
 bbp_session_end();
 char folder[512];
 bool kept=settled && gba_saveid_progress_route("b/KeepTree.gba",&cart,folder,sizeof folder,true)==BBP_ROUTE_NEW && !asked;
 bbp_session_end();
 bool same=released_tree()==before;
 bool again=gba_saveid_move_path("b/KeepTree.gba")==0 && !asked;
 bbp_session_end();
 bool still=released_tree()==before;
 bbm_set_cards(NULL);
 printf("%s GBA Keep after a ROM moved: no question, released layout unchanged after it and the next launch\n",
  kept && same && again && still?"PASS":"FAIL");
 return kept && same && again && still?0:1;
}

static int revision_f4_fixture(void)
{
 char key_a[GBA_ID_LEN],sav_a[300],folder[512];
 gba_cart_id cart_b;
 memcpy(rom+0xac,"REV4",4);
 unsigned sum=0;for(unsigned i=0xa0;i<=0xbc;i++)sum+=rom[i];rom[0xbd]=-sum-0x19;
 rom[0x400]=0x01;
 write_file("a/RevGame.gba",rom,256*1024);
 assert(gba_saveid_open("a/RevGame.gba",key_a));
 gba_saveid_close();
 bbp_game ga={.system=GBA_SYSTEM_ID,.key=key_a};
 bbp_path(sav_a,sizeof sav_a,BBP_BATTERY,&ga,0,NULL);
 write_file(sav_a,"rev-A-battery-progress",22);

 /* Replace a/RevGame.gba with revision B (same game code REV4, different bytes). */
 rom[0x400]=0x02;
 write_file("a/RevGame.gba",rom,256*1024);
 assert(gba_cart_identify("a/RevGame.gba",&cart_b));
 bbp_route_result r=gba_saveid_progress_route("a/RevGame.gba",&cart_b,folder,sizeof folder,true);
 if(r!=BBP_ROUTE_LEGACY) {
  printf("FAIL F4: GBA revision B at same path routed to %d (folder=%s), abandoning rev-A save\n",(int)r,folder);
  return 1;
 }
 /* The verified launch copies only the flat battery into a new folder. */
 char key_b[GBA_ID_LEN];
 folder[0]=0;
 gba_saveid_route_scope(folder,sizeof folder);
 answer=1;
 assert(gba_saveid_open("a/RevGame.gba",key_b));
 char carried[640];
 bbt_save_path(carried,sizeof carried,folder);
 assert(folder[0] && safe_verify(carried,"rev-A-battery-progress",22) && safe_verify(sav_a,"rev-A-battery-progress",22));
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);

 /* Planted mismatched saves/gba/<id>.owner must refuse blind adoption of <id>.sav into a new folder. */
 rom[0x400]=0x55;
 write_file("b/OwnerClash.gba",rom,256*1024);
 gba_cart_id clash;
 char clash_key[GBA_ID_LEN],clash_sav[300],clash_owner[300];
 assert(gba_cart_identify("b/OwnerClash.gba",&clash));
 gba_saveid_key(&clash,clash_key);
 bbp_game gc={.system=GBA_SYSTEM_ID,.key=clash_key};
 bbp_path(clash_sav,sizeof clash_sav,BBP_BATTERY,&gc,0,NULL);
 bbp_path(clash_owner,sizeof clash_owner,BBP_IDENTITY,&gc,0,".owner");
 write_file(clash_sav,"foreign-owner-save",18);
 unsigned char wrong[36]={0};
 for(unsigned i=0;i<32;i++)wrong[i]=(unsigned char)(0xA0+i);
 uint32_t wcrc=crc32(0,wrong,32);
 memcpy(wrong+32,&wcrc,4);
 write_file(clash_owner,wrong,sizeof wrong);
 bbp_route_result cr=gba_saveid_progress_route("b/OwnerClash.gba",&clash,folder,sizeof folder,true);
 if(cr!=BBP_ROUTE_LEGACY) {
  printf("FAIL F4: mismatched GBA .owner routed to %d instead of LEGACY\n",(int)cr);
  return 1;
 }
 puts("PASS F4: GBA revision B copies the previous flat battery into its own folder, and mismatched .owner refuses move");
 return 0;
}

/* Case D:
 * D1: Full content check before any write on behalf of a ROM — a same-size revision changing 1 byte outside
 *     the 5x4 KiB sample windows MUST NOT be moved/published as the old cartridge by gba_saveid_move_path.
 * D2: Cross-layout revision adoption — a new-only 0.9.6 playthrough (and a moved-then-updated 0.9.6 playthrough)
 *     replaced at the same path by a same-code revision carries its 0.9.6 progress into the new revision's folder,
 *     even when another copy of A is still in the library. Both owners keep independent saves. */
static int case_d_fixture(void)
{
 int failed=0;
 char key_a[GBA_ID_LEN],sav_a[300],folder_a[512],folder_b[512],file_path[640];
 gba_cart_id cart_a;

 /* D1: Same-size revision B differs ONLY at offset 0x2500 (strictly outside all 5 x 4 KiB sample windows). */
 memcpy(rom+0xac,"SMPD",4);
 unsigned sum=0;for(unsigned i=0xa0;i<=0xbc;i++)sum+=rom[i];rom[0xbd]=-sum-0x19;
 rom[0x2500]=0x11;
 write_file("a/SampleTrap.gba",rom,256*1024);
 assert(gba_cart_identify("a/SampleTrap.gba",&cart_a));
 assert(gba_saveid_open("a/SampleTrap.gba",key_a));
 gba_saveid_close();
 bbp_game ga={.system=GBA_SYSTEM_ID,.key=key_a};
 bbp_path(sav_a,sizeof sav_a,BBP_BATTERY,&ga,0,NULL);
 write_file(sav_a,"revA-sample-trap-save",21);

 /* Replace with Revision B changing only 1 byte outside the 5 sample windows. */
 rom[0x2500]=0x22;
 write_file("a/SampleTrap.gba",rom,256*1024);
 assert(gba_cart_sample_matches("a/SampleTrap.gba",&cart_a)); /* sample shortcut WOULD falsely match A */

 gba_saveid_plan_scope(true);
 bb_move_plan pl={0};
 assert(gba_saveid_plan_path("a/SampleTrap.gba",&pl));
 int mv=gba_saveid_move_path("a/SampleTrap.gba");
 gba_saveid_plan_scope(false);

 char found_a[512]={0};
 bbp_route_result chk_a=gba_saveid_progress_route("a/SampleTrap.gba",&cart_a,found_a,sizeof found_a,false);
 if(mv!=2 || chk_a==BBP_ROUTE_NEW) {
  printf("FAIL CaseD_D1: move_path=%d (want 2 LEGACY), folder_for_A_route=%d (want not NEW)\n",mv,(int)chk_a);
  failed=1;
 }
 assert(safe_verify(sav_a,"revA-sample-trap-save",21));

 /* D2a: New-only 0.9.6 playthrough of Rev A -> replaced at same path by same-code Rev B. */
 memcpy(rom+0xac,"REVD",4);
 sum=0;for(unsigned i=0xa0;i<=0xbc;i++)sum+=rom[i];rom[0xbd]=-sum-0x19;
 rom[0x400]=0x31;
 write_file("a/NewOnlyRev.gba",rom,256*1024);
 folder_a[0]=0;
 gba_saveid_route_scope(folder_a,sizeof folder_a);
 assert(gba_saveid_open("a/NewOnlyRev.gba",key_a));
 assert(folder_a[0]!=0);
 bbt_save_path(file_path, sizeof file_path, folder_a);
 write_file(file_path,"new-only-096-battery",20);
 assert(bbm_battery_seal_write(file_path));
 snprintf(file_path,sizeof file_path,"%s/Slot 1/Postcard 1.state",folder_a);
 write_file(file_path,"new-only-096-state",18);
 snprintf(file_path,sizeof file_path,"%s/Settings.ini",folder_a);
 write_file(file_path,"screen_size=2\n",14);
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);

 /* Replace with same-code Rev B at the exact same path. */
 rom[0x400]=0x32;
 write_file("a/NewOnlyRev.gba",rom,256*1024);
 char key_b[GBA_ID_LEN];
 folder_b[0]=0;
 gba_saveid_route_scope(folder_b,sizeof folder_b);
 assert(gba_saveid_open("a/NewOnlyRev.gba",key_b));
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 char bat_b[640],st_b[640],set_b[640];
 bbt_save_path(bat_b, sizeof bat_b, folder_b);
 snprintf(st_b,sizeof st_b,"%s/Slot 1/Postcard 1.state",folder_b);
 snprintf(set_b,sizeof set_b,"%s/Settings.ini",folder_b);
 if(!folder_b[0] || !strcmp(folder_a,folder_b) ||
    !safe_verify(bat_b,"new-only-096-battery",20) ||
    safe_name(st_b,NULL)!=SAFE_NAME_ABSENT || safe_name(set_b,NULL)!=SAFE_NAME_ABSENT) {
  printf("FAIL CaseD_D2a: new-only 0.9.6 revision B did not carry A's folder progress (folder_b='%s')\n",folder_b);
  failed=1;
 }

 /* D2b: 0.9.5 -> moved to 0.9.6 -> played further in 0.9.6 -> replaced by Rev B carries NEWER 0.9.6 save. */
 memcpy(rom+0xac,"REV2",4);
 sum=0;for(unsigned i=0xa0;i<=0xbc;i++)sum+=rom[i];rom[0xbd]=-sum-0x19;
 rom[0x400]=0x41;
 write_file("a/MovedRev.gba",rom,256*1024);
 assert(gba_saveid_open("a/MovedRev.gba",key_a));
 gba_saveid_close();
 ga.key=key_a;
 bbp_path(sav_a,sizeof sav_a,BBP_BATTERY,&ga,0,NULL);
 write_file(sav_a,"stale-095-save",14);
 folder_a[0]=0;
 gba_saveid_route_scope(folder_a,sizeof folder_a);
 assert(gba_saveid_open("a/MovedRev.gba",key_a));
 assert(folder_a[0]!=0);
 bbt_save_path(file_path, sizeof file_path, folder_a);
 write_file(file_path,"newer-096-save-after-move",25);
 assert(bbm_battery_seal_write(file_path));
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);

 rom[0x400]=0x42;
 write_file("a/MovedRev.gba",rom,256*1024);
 folder_b[0]=0;
 gba_saveid_route_scope(folder_b,sizeof folder_b);
 assert(gba_saveid_open("a/MovedRev.gba",key_b));
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbt_save_path(bat_b, sizeof bat_b, folder_b);
 if(!folder_b[0] || !safe_verify(bat_b,"newer-096-save-after-move",25)) {
  printf("FAIL CaseD_D2b: moved+updated 0.9.6 revision B did not carry newer 0.9.6 save (folder_b='%s')\n",folder_b);
  failed=1;
 }

 /* D2c: Another copy of A still exists. B receives a distinct copy of the battery. */
 memcpy(rom+0xac,"TEST",4);
 sum=0;for(unsigned i=0xa0;i<=0xbc;i++)sum+=rom[i];rom[0xbd]=-sum-0x19;
 rom[0x400]=0x51;
 write_file("a/StillInLib.gba",rom,256*1024);
 write_file("b/StillInLib.gba",rom,256*1024);
 folder_a[0]=0;
 gba_saveid_route_scope(folder_a,sizeof folder_a);
 assert(gba_saveid_open("a/StillInLib.gba",key_a));
 assert(folder_a[0]!=0);
 bbt_save_path(file_path, sizeof file_path, folder_a);
 write_file(file_path,"revA-kept-in-lib",16);
 assert(bbm_battery_seal_write(file_path));
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);

 rom[0x400]=0x52;
 write_file("a/StillInLib.gba",rom,256*1024);
 peer="b/StillInLib.gba";
 folder_b[0]=0;
 gba_saveid_route_scope(folder_b,sizeof folder_b);
 assert(gba_saveid_open("a/StillInLib.gba",key_b));
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 peer=NULL;
 bbt_save_path(bat_b, sizeof bat_b, folder_b);
 if(!folder_b[0] || !strcmp(folder_b,folder_a) || !safe_verify(bat_b,"revA-kept-in-lib",16) || !safe_verify(file_path,"revA-kept-in-lib",16)) {
  printf("FAIL CaseD_D2c: the two copies did not keep independent batteries (folder_b='%s')\n",folder_b);
  failed=1;
 }

 if(!failed) puts("PASS CaseD_GBA: D1 full-check-before-write + D2 cross-layout revision adoption");
 return failed;
}
#endif

int main(int argc,char **argv)
{
 if(argc==3 && !strcmp(argv[1],"--cached")) {gba_cart_id hint;return gba_cart_cached_for_launch(argv[2],&hint)?0:1;}
 assert(!__real_mkdir("sdmc:",0700));
 const char *dirs[]={"sdmc:/3ds",APP_SD_ROOT,APP_SD_ROOT "/saves",SAVES,APP_SD_ROOT "/states",STATES,APP_SD_ROOT "/config","a","b","c"};
 for(unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++)assert(!mkdir(dirs[i],0700));
 FILE *header=fopen("header","rb");assert(header && fread(rom,1,192,header)==192 && !fclose(header));
 memcpy(rom+0xac,"TEST",4);
 unsigned sum=0;for(unsigned i=0xa0;i<=0xbc;i++)sum+=rom[i];rom[0xbd]=-sum-0x19;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 if(argc==2 && !strcmp(argv[1],"--flat-alias"))return flat_alias_fixture(false);
 if(argc==2 && !strcmp(argv[1],"--flat-retry"))return flat_alias_fixture(true);
 if(argc==2 && !strcmp(argv[1],"--new-folders")){new_game_route();return 0;}
 if(argc==2 && !strcmp(argv[1],"--plan-380")){plan_380_fixture();return 0;}
 if(argc==2 && !strcmp(argv[1],"--revision-f4")){return revision_f4_fixture();}
 if(argc==2 && !strcmp(argv[1],"--case-d")){return case_d_fixture();}
 if(argc==2 && !strcmp(argv[1],"--keep-tree")){return keep_tree_fixture();}
 if(argc==2 && !strcmp(argv[1],"--path-records")){return path_records_fixture() | held_options_fixture() | revision_fixes_fixture() | hint_record_fixture() | record_validation_fixture() | unreadable_record_fixture();}
#endif
 write_file("a/Same.gba",rom,sizeof(rom));
 write_file("small.gba",rom,4*1024*1024);
 hint_lookups();
 hint_later();
 first_launch_receipt();
 durable_hint();
 same_windows_replacement();
 same_windows_batteries();
 failed_migration_refused();
 unsigned char h[192];uint32_t crc;char a[GBA_ID_LEN],b[GBA_ID_LEN],id[GBA_ID_LEN];
 double start=now();
 assert(gba_saveid_lookup("a/Same.gba",h,&crc,a));
 double cold=now()-start;
 start=now();
 for(unsigned i=0;i<100;i++)assert(gba_saveid_lookup("a/Same.gba",h,&crc,id) && !strcmp(a,id));
 printf("GBA 32 MiB identity: full %.3f ms, cached mean %.3f ms (100 runs)\n", cold,(now()-start)/100);
 gba_cart_id first,second;
 assert(gba_cart_identify("a/Same.gba",&first));
 rom[4096]=1;
 write_file("b/Same.gba",rom,sizeof(rom));
 assert(gba_saveid_lookup("b/Same.gba",h,&crc,b) && strcmp(a,b));
 assert(gba_cart_identify("b/Same.gba",&second) && first.sample==second.sample && first.crc!=second.crc);
 struct stat old;assert(!stat("a/Same.gba",&old));
 struct timespec times[]={old.st_atim,old.st_mtim};
 FILE *mut=fopen("a/Same.gba","rb+");assert(mut && !fseek(mut,4096,SEEK_SET));assert(fputc(1,mut)==1 && !fclose(mut));
 assert(!utimensat(AT_FDCWD,"a/Same.gba",times,0));
 assert(gba_saveid_lookup("a/Same.gba",h,&crc,id) && !strcmp(id,b));
 rom[4096]=0;write_file("a/Same.gba",rom,sizeof(rom));
 assert(!rename("a/Same.gba","a/Moved.gba"));
 cache_clear();
 assert(gba_saveid_lookup("a/Moved.gba",h,&crc,id) && !strcmp(id,a));
 rom[4096]=1;
 zipFile z=zipOpen("one.zip",APPEND_STATUS_CREATE);assert(z);
 assert(zipOpenNewFileInZip(z,"nested.gba",NULL,NULL,0,NULL,0,NULL,Z_DEFLATED,Z_DEFAULT_COMPRESSION)==ZIP_OK);
 assert(zipWriteInFileInZip(z,rom,sizeof(rom))==ZIP_OK && zipCloseFileInZip(z)==ZIP_OK && zipClose(z,NULL)==ZIP_OK);
 assert(gba_saveid_lookup("one.zip",h,&crc,id) && !strcmp(b,id));
 gba_cart_id zipped;
 assert(!gba_cart_cached("one.zip",&zipped));
 assert(gba_cart_identify_peer("one.zip",&zipped) && !memcmp(zipped.digest,second.digest,sizeof(zipped.digest)));
 assert(gba_cart_cached("one.zip",&zipped) && !memcmp(zipped.digest,second.digest,sizeof(zipped.digest)));
 const char *extract;
 bool zip_hit;
 assert(gba_cart_prepare_verified("one.zip",&extract,&zipped,&zip_hit,NULL)==GBA_CART_OK && !zip_hit);
 gba_cart_remember_archive("one.zip",extract,&zipped);
 assert(!gba_cart_cached(extract,&first));
 assert(gba_cart_prepare_verified("one.zip",&extract,&zipped,&zip_hit,NULL)==GBA_CART_OK && zip_hit);
 struct stat extract_stat;
 assert(!stat(extract,&extract_stat));
 const struct timespec extract_times[]={extract_stat.st_atim,extract_stat.st_mtim};
 FILE *changed=fopen(extract,"rb+");
 assert(changed && !fseek(changed,256,SEEK_SET) && fputc(1,changed)==1 && !fclose(changed));
 assert(!utimensat(AT_FDCWD,extract,extract_times,0));
 assert(gba_cart_prepare_verified("one.zip",&extract,&zipped,&zip_hit,NULL)==GBA_CART_OK && !zip_hit);
 assert(!memcmp(zipped.digest,second.digest,sizeof(zipped.digest)));
 char legacy[GBA_ID_LEN];
 gba_saveid_header(h,first.crc,legacy);
 check_import("a/Moved.gba",legacy,GBA_LEGACY_FULL,"old full-CRC progress");
 gba_saveid_header(h,second.sample,legacy);memcpy(legacy,"gbs",3);
 check_import("b/Same.gba",legacy,GBA_LEGACY_SAMPLE,"shared sample progress");
 assert(gba_saveid_lookup("a/Moved.gba",h,&crc,id) && !strcmp(id,a));
 check_save(a,"old full-CRC progress");
 rom[4096]=2;write_file("a/Name.gba",rom,sizeof(rom));
 check_import("a/Name.gba","Name",GBA_LEGACY_NAME,"old file name progress");
 /* A new claimant arrives after the sampled family was durably assigned. */
 rom[4096]=3;write_file("a/Clash.gba",rom,sizeof(rom));peer="b/Same.gba";
 assert(gba_saveid_open("a/Clash.gba",id) && !choices_seen);
 char absent[256];snprintf(absent,sizeof(absent),SAVES "/%s.sav",id);
 assert(safe_name(absent,NULL)==SAFE_NAME_ABSENT);check_save(b,"shared sample progress");
 /* Separate fixture with no prior assignment, two distinct ROMs in the library. */
 rom[8192]=1;
 rom[4000]=1;
 write_file("a/Clash.gba",rom,sizeof(rom));
 rom[8192]=2;write_file("b/Conflict.gba",rom,sizeof(rom));
 peer="b/Conflict.gba";
 assert(gba_cart_identify("a/Clash.gba",&first));
 char settings_id[GBA_ID_LEN], owner_file[256];
 assert(gba_saveid_settings_open("a/Clash.gba",settings_id));
 snprintf(owner_file,sizeof(owner_file),SAVES "/%s.owner",settings_id);
 unsigned candidates=0;
 assert(safe_candidates(owner_file,&candidates)==SAFE_NAME_ABSENT);
 write_file(owner_file,"damaged owner",13);
 assert(!gba_saveid_settings_open("a/Clash.gba",settings_id));
 assert(!remove(owner_file));
 gba_saveid_header(first.header,first.sample,legacy);memcpy(legacy,"gbs",3);
 char shared[256];snprintf(shared,sizeof(shared),SAVES "/%s.sav",legacy);
 write_file(shared,"unclaimed",9);
 assert(gba_saveid_lookup("a/Clash.gba",h,&crc,id));
 answer=-1;
 assert(!gba_saveid_open("a/Clash.gba",id));
 assert(choices_seen==1);
 unsigned char digest[BB_STATE_OWNER_BYTES];
 assert(!gba_legacy_complete(id));
 answer=0;
 assert(gba_saveid_open("a/Clash.gba",id) && gba_saveid_owner(id,digest));
 assert(safe_verify(shared,"unclaimed",9));
 assert(!gba_legacy_complete(id));
 gba_saveid_close();
 assert(gba_saveid_open("a/Clash.gba",id) && choices_seen==3);
 assert(!gba_legacy_complete(id));
 peer="a/Clash.gba";
 assert(gba_saveid_open("b/Conflict.gba",id) && choices_seen==4 && !gba_legacy_complete(id));
 assert(safe_verify(shared,"unclaimed",9));
 gba_saveid_close();
 assert(gba_saveid_open("b/Conflict.gba",id) && choices_seen==5);
 gba_saveid_close();
 answer=1;
 assert(gba_saveid_open("b/Conflict.gba",id) && choices_seen==6);
 check_save(id,"unclaimed");
 replacement(false);
 replacement(true);
 hack_lifecycle();
 hack_adopts_nothing(false);
 hack_adopts_nothing(true);
 hack_never_claims();
 hack_crowd(9,false);
 hack_crowd(40,false);
 hack_crowd(9,true);
 hack_crowd(40,true);
 puts("GBA full-content ownership, silent single claimant, later claimant isolated, simultaneous claimants asked PASS");
}
