#define _GNU_SOURCE
#include "gba_cart.h"
#include "gba_saveid.h"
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
#define SAVES APP_SD_ROOT "/saves/gba"
#define STATES APP_SD_ROOT "/states/gba"
static unsigned char rom[GBA_CART_MAX_BYTES];
static int answer;
static unsigned choices_seen;
static const char *peer;
static bool watch_receipt;
static unsigned receipt_reads;
static char receipt_path[512];

/* hint_lookups: the name operations on cartridge hints (each walks cache/gba-id on the 3DS SD card), in order. */
static bool watch_hints;
static char hint_ops[32][16];
static unsigned hint_count;
static void hint_op(const char *kind,const char *path)
{
 if(!watch_hints || (!strstr(path,".hint-v2") && !strstr(path,"/cache")))return;
 const char *tail=strstr(path,".hint-v2");
 assert(hint_count<32);
 snprintf(hint_ops[hint_count++],sizeof(hint_ops[0]),"%s%s",kind,tail?tail+8:" dir");
}
int __real_stat(const char *,struct stat *);
int __real_mkdir(const char *,mode_t);
int __real_remove(const char *);
int __real_rename(const char *,const char *);
int __wrap_stat(const char *path,struct stat *st){hint_op("stat",path);return __real_stat(path,st);}
int __wrap_mkdir(const char *path,mode_t mode){hint_op("mkdir",path);return __real_mkdir(path,mode);}
int __wrap_remove(const char *path){hint_op("remove",path);return __real_remove(path);}
int __wrap_rename(const char *from,const char *to){hint_op("rename",from);return __real_rename(from,to);}
FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode)
{
 hint_op(mode[0]=='r'?"read":"write",path);
 const char *suffix = watch_receipt && mode[0] == 'r' ? strstr(path, ".rom-owner") : NULL;
 if(suffix) {
  receipt_reads++;
  if(!strcmp(suffix,".rom-owner"))
   snprintf(receipt_path,sizeof(receipt_path),"%s",path);
 }
 return __real_fopen(path,mode);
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
  assert(gba_cart_identify(name,&cart));
  memcpy(state.digest,cart.digest,sizeof(state.digest));
  snprintf(to,sizeof(to),STATES "/%s.state10",active);
  assert(safe_verify(to,&state,sizeof(state)));
 }
 gba_saveid_close();
 peer=NULL;
 rom[4096]=0;
}

/* Issue #9 (review of f4578dda): a hack listed only by mGBA's rule, put at the path of a played game with the same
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

/* The adoption rule (gba_legacy.c adopts), one case per entry point, raw and zipped (review of e2e8e441): a hack listed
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

/* The claim question (review of e1f3a661): a hack named like the original (Emerald.gba) in ANOTHER folder is never a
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

/* Review of b559e569: many cold loose-header copies named like the original (Emerald.gba, each in its own folder) are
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
 const char *dir=APP_SD_ROOT "/cache/gba-id";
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
 time_t v=__real_time(NULL)+clock_offset;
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
 watch_receipt=true;
 assert(gba_saveid_open(cart,id));
 watch_receipt=false;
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
 assert(gba_cart_prepare_verified(path,&rom_path,&launch,&hit,NULL)==GBA_CART_OK && hit);
 struct stat st;assert(!stat(path,&st));
 rom[inside]^=0x5a;write_file(path,rom,size);same_place(path,&st);
 assert(gba_cart_identify(path,&second) && memcmp(second.digest,first.digest,sizeof(first.digest)));
 assert(second.sample==first.sample);          /* the five windows cannot tell them apart */
 assert(gba_cart_cached(path,&hint) && !memcmp(hint.digest,first.digest,sizeof(hint.digest)));
 assert(gba_cart_prepare_verified(path,&rom_path,&launch,&hit,NULL)==GBA_CART_OK && !hit);
 assert(gba_cart_identify_peer(path,&launch) && !memcmp(launch.digest,second.digest,sizeof(launch.digest)));
 assert(!stat(path,&st));
 rom[outside]^=0x33;write_file(path,rom,size);same_place(path,&st);
 assert(gba_cart_identify(path,&third) && third.sample==second.sample && memcmp(third.digest,second.digest,sizeof(third.digest)));
 assert(gba_cart_cached_for_launch(path,&hint) && !memcmp(hint.digest,second.digest,sizeof(hint.digest)));
 clock_offset=8*24*60*60;                       /* a week after the last full check */
 assert(!gba_cart_cached_for_launch(path,&hint));
 assert(gba_cart_identify_peer(path,&launch) && !memcmp(launch.digest,third.digest,sizeof(launch.digest)));
 assert(gba_cart_cached_for_launch(path,&hint) && !memcmp(hint.digest,third.digest,sizeof(hint.digest)));
 clock_offset=0;
 rom[inside]^=0x5a;rom[outside]^=0x33;
 assert(!remove(path));
 puts("PASS same-size same-time replacement with equal five windows: launch re-verifies; weekly full check");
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
 cache_clear();assert(!rmdir(APP_SD_ROOT "/cache/gba-id"));   /* the host's identity cache made the folder */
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

int main(int argc,char **argv)
{
 if(argc==3 && !strcmp(argv[1],"--cached")) {gba_cart_id hint;return gba_cart_cached_for_launch(argv[2],&hint)?0:1;}
 const char *dirs[]={"sdmc:","sdmc:/3ds",APP_SD_ROOT,APP_SD_ROOT "/saves",SAVES,APP_SD_ROOT "/states",STATES,APP_SD_ROOT "/config","a","b","c"};
 for(unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++)assert(!mkdir(dirs[i],0700));
 FILE *header=fopen("header","rb");assert(header && fread(rom,1,192,header)==192 && !fclose(header));
 memcpy(rom+0xac,"TEST",4);
 unsigned sum=0;for(unsigned i=0xa0;i<=0xbc;i++)sum+=rom[i];rom[0xbd]=-sum-0x19;
 write_file("a/Same.gba",rom,sizeof(rom));
 write_file("small.gba",rom,4*1024*1024);
 hint_lookups();
 hint_later();
 first_launch_receipt();
 durable_hint();
 same_windows_replacement();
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
