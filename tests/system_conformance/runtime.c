#include <sys/stat.h>
/* Real core + production host/save services. GPL-2.0-or-later. */
#define _GNU_SOURCE
#include <assert.h>
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "retro_host.h"
#ifdef BB_GB_TEST
#include "gb_retro.h"
#include "gb_cart.h"
#include "core/libgambatte/include/bb_gb_state_format.h"
#include "bb_state_disk.h"
#include <zlib.h>
#endif
#include "bb_save.h"
#include "bb_registry.h"
#include "bb_arena.h"
#include "history.h"
#include "app_policy.h"
static bb_retro_host host;
static bb_retro_core core;
static uint64_t tick;
static uint32_t pixels,pcm;
static unsigned pictures,nonzero;
static uint64_t audio_nonzero;
static bb_system_t test_system;
const bb_system_t *const bb_systems[]={&test_system};
const unsigned bb_system_count=1;
static void *loan;
static bb_arena_t arena;
bool bb_exec_held(void){return loan!=NULL;}
bool bb_platform_budget(const bb_system_t *s){return s==&test_system;}
bool bb_platform_claim(const bb_system_t *s){assert(s==&test_system && !loan);loan=malloc(4096);return loan && bb_arena_claim(&arena,(uintptr_t)loan,4096,(uintptr_t)loan);}
void bb_platform_drop(void){assert(loan);bb_arena_drop(&arena);free(loan);loan=NULL;}
bool bb_platform_release_menu(void){return true;}
void bb_platform_restore_menu(void){}
int bb_platform_count(const bb_system_t *s){(void)s;return 0;}
static void session_begin(void){bb_launch l={0};assert(bb_session_begin(&test_system,&l));assert(bb_session_system()==&test_system && bb_exec_held());}
static void session_end(void){bb_session_end();assert(!bb_session_active() && !bb_exec_held() && !arena.held);}

bool breadbox_import_busy(void){return false;}
void log_printf(const char *fmt,...){(void)fmt;}
static uint64_t ticks(void){return tick;}
static bool picture(const void *p,unsigned w,unsigned h,size_t pitch,enum retro_pixel_format fmt){
 assert(p && w && h && pitch>=w*2);pictures++;
 unsigned bytes=fmt==RETRO_PIXEL_FORMAT_XRGB8888?4:2;
 for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w*bytes;x++){
  unsigned v=((const unsigned char *)p)[y*pitch+x];pixels=(pixels^v)*16777619u;nonzero+=v!=0;
 }return true;
}
static void audio(const int16_t *p,size_t n){for(size_t i=0;i<n*2;i++){pcm=(pcm^(uint16_t)p[i])*16777619u;audio_nonzero+=p[i]!=0;}}
static void frames(unsigned n){for(unsigned i=0;i<n;i++){tick=host.clock.next;assert(bb_retro_step(&host,0));bb_retro_pace(&host);}}
static void hashes(void){pixels=pcm=2166136261u;pictures=nonzero=0;audio_nonzero=0;}
static size_t state_size(void){return core.serialize_size();}
static size_t legacy_state_size(void){return bb_retro_legacy_state_size(&host);}
static bool state_save(void *p,size_t n,size_t *len){return bb_retro_state_save(&host,p,n,len);}
static bb_state_result state_load(const void *p,size_t n,bool keep){return bb_retro_state_load(&host,p,n,keep);}
static bool battery(void **p,size_t *n){return bb_retro_battery(&host,p,n);}
static size_t rtc_size(void){return bb_retro_rtc_size(&host);}
static bool rtc_get(void *p,size_t n){return bb_retro_rtc_get(&host,p,n);}
static bool rtc_set(const void *p,size_t n){return bb_retro_rtc_set(&host,p,n);}
static const bb_save_ops saves={.state_size=state_size,.state_save=state_save,.state_load=state_load,
 .battery=battery,.rtc_size=rtc_size,.rtc_get=rtc_get,.rtc_set=rtc_set,.legacy_state_size=legacy_state_size};
#define BIND(n) do{*(void **)(&core.n)=dlsym(lib,"retro_" #n);assert(core.n);}while(0)
#ifdef BB_GB_TEST
static bool gb_mixer_field(const char *label)
{
 return !strcmp(label,"psgrsum") ||
  (strlen(label)==7 && !strncmp(label,"out",3) && label[3]>='1' && label[3]<='4' &&
   (!strcmp(label+4,"prv") || !strcmp(label+4,"res") || !strcmp(label+4,"bas")));
}
static void gb_check_state(void *original,const void *restored,size_t size,bool color,unsigned char *legacy)
{
 unsigned char *before=original;
 const unsigned char *after=restored;
 /* Two version bytes and an empty three-byte snapshot. */
 assert(size>=5+BB_GB_STATE_TAIL_BYTES && !memcmp(before,"\0\1\0\0\0",5));
 size-=BB_GB_STATE_TAIL_BYTES;
 memcpy(legacy,before,5);
 size_t legacy_at=5;
 unsigned unused=0,mixer=0;
 for(size_t at=5;at<size;){
  const unsigned char *nul=memchr(before+at,0,size-at);
  assert(nul && (size_t)(before+size-nul)>=4);
  size_t len=((size_t)nul[1]<<16)|((size_t)nul[2]<<8)|nul[3];
  size_t data=(size_t)(nul-before)+4;
  assert(len<=size-data);
  const char *label=(const char *)before+at;
  if(!strcmp(label,"huc3ram") || !strcmp(label,"schnlct") || !strcmp(label,"schnomk") ||
     !strcmp(label,color?"rambmod":"dmgpal")){
   for(size_t i=0;i<len;i++)assert(before[data+i]==0);
   unused++;
  }
  /* During VBlank the next scanline will recalculate this endpoint.
   * Restoring the fixture clamps the inactive value to 168. */
  if(!strcmp(label,"endx") && before[data]!=after[data]){
   assert(len==1 && after[data]==168);
   before[data]=after[data];
  }
  if(gb_mixer_field(label)){
   assert(len==4);
   mixer++;
  }else{
   size_t bytes=data+len-at;
   assert(legacy_at+bytes<=legacy_state_size());
   memcpy(legacy+legacy_at,before+at,bytes);
   legacy_at+=bytes;
  }
  at=data+len;
 }
 assert(unused==4 && mixer==13 && legacy_at==legacy_state_size());
}

/* A previous Continue point is exactly the labeled core state without the
 * mixer additions, followed by the battery snapshot. Recover it from .tmp,
 * load it through the real service, then keep it as a byte-exact backup. */
static void gb_check_legacy_continue(const bb_save_config *cfg,const void *state,size_t core_bytes)
{
 char path[600],temp[604],backup[604];
 snprintf(path,sizeof(path),"%s.state%u",cfg->state_base,BB_SLOT_CONTINUE);
 snprintf(temp,sizeof(temp),"%s.tmp",path);
 snprintf(backup,sizeof(backup),"%s.bak",path);
 void *ram;size_t ram_bytes;
 assert(battery(&ram,&ram_bytes));
 size_t body=core_bytes+ram_bytes,total=sizeof(bb_state_header)+body;
 bb_state_header *old=malloc(total),*readback=malloc(total);
 assert(old && readback);
 *old=(bb_state_header){.magic="BBSTATE1",.version=1,.bytes=body,
  .identity=cfg->identity,.content_bytes=cfg->content_bytes};
 memcpy(old+1,state,core_bytes);
 memset((unsigned char *)(old+1)+core_bytes,0x99,ram_bytes);
 old->crc=crc32(0,(const unsigned char *)(old+1),body);
 assert(!unlink(path));
 assert(!unlink(backup) || errno==ENOENT);
 FILE *f=fopen(temp,"wb");
 assert(f && fwrite(old,1,total,f)==total && !fclose(f));
 assert(bb_save_exists(BB_SLOT_CONTINUE));
 unsigned char current=((unsigned char *)ram)[0];
 assert(bb_save_state(BB_SLOT_CONTINUE,false));
 assert(battery(&ram,&ram_bytes) && ((unsigned char *)ram)[0]==current);
 assert(bb_save_checkpoint(true));
 f=fopen(backup,"rb");
 assert(f && fread(readback,1,total,f)==total && fgetc(f)==EOF && !fclose(f));
 assert(!memcmp(readback,old,total));
 free(readback);
 free(old);
 fprintf(stderr,"gb previous Continue point: load, preserve live battery, recover and rotate PASS\n");
}
#endif
int main(int argc,char **argv){
 assert(argc==5);void *lib=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);if(!lib){fprintf(stderr,"%s\n",dlerror());abort();}
 BIND(set_environment);BIND(set_video_refresh);BIND(set_audio_sample);BIND(set_audio_sample_batch);BIND(set_input_poll);BIND(set_input_state);
 BIND(init);BIND(deinit);BIND(run);BIND(reset);BIND(unload_game);BIND(load_game);BIND(get_system_info);BIND(get_system_av_info);
 BIND(get_memory_data);BIND(get_memory_size);BIND(serialize_size);BIND(serialize);BIND(unserialize);
 FILE *f=fopen(argv[2],"rb");assert(f);fseek(f,0,SEEK_END);long len=ftell(f);rewind(f);void *rom=malloc(len);assert(rom && fread(rom,1,len,f)==(size_t)len);fclose(f);
 test_system=(bb_system_t){.abi=BB_SYSTEM_ABI,.models=BB_MODEL_ALL,.id=argv[3],.save=&saves};
 const struct retro_variable vars[]={{"gpsp_bios","builtin"},{"gpsp_boot_mode","game"},{NULL,NULL}};
 bb_retro_desc d={.system=&test_system,.core=&core,.variables=vars,.system_dir=".",.max_width=256,.max_height=240};
#ifdef BB_GB_TEST
 bb_gb_retro_config(&d,&core);
#endif
 bool clock_cart=!strcmp(argv[3],"gb") && !strcmp(strrchr(argv[2],'.'),".gbc");
 /* The whole clock, not only its base: halted with the day carry set, latched registers nonzero. */
 typedef struct {uint64_t base,halt;unsigned char dh,dl,h,m,s,latch,pad[2];} rtc_block;
 rtc_block saved_rtc={.base=1234567890,.halt=1234567000,.dh=0xC0,.dl=7,.h=3,.m=2,.s=1,.latch=1}, rtc={0};
 bb_retro_services s={.ticks=ticks,.ticks_per_second=1000000,.video=picture,.audio=audio};
 struct retro_game_info g={.path=argv[2],.data=rom,.size=len};
 assert(!chdir(argv[4]));history_set_root("history");
 char state_base[512];snprintf(state_base,sizeof(state_base),APP_SD_ROOT "/states/%s/cc0",argv[3]);
 bb_save_config cfg={.system=&test_system,.key="cc0",.history_key="cc0",.battery_path="battery.sav",.state_base=state_base,.identity=123,.content_bytes=len,.writer_core=1};
 if(strstr(argv[2],"huc3")){
  /* A HuC3 cartridge's clock block goes to disk with its battery, comes back on a cold start, and survives a
   * state load (the newer clock wins over the one in the state). */
  typedef struct {uint64_t base,halt;unsigned char data[4],halted,pad[3];} huc3_block;
  huc3_block saved={.base=777000,.halt=777000+5000,.data={0x34,0x12,0,0},.halted=1},got;
  char error[192];void *ram;size_t n;
  session_begin();history_session_begin(true,cfg.history_key);assert(bb_retro_open(&host,&d,&s,&g));assert(bb_save_begin(&cfg,error,sizeof(error)));
  assert(rtc_size()==sizeof(saved) && rtc_set(&saved,sizeof(saved)));
  assert(battery(&ram,&n) && n);memset(ram,0x59,n);assert(bb_save_flush());
  assert(bb_save_end(false));bb_retro_close(&host);session_end();
  session_begin();history_session_begin(true,cfg.history_key);assert(bb_retro_open(&host,&d,&s,&g));assert(bb_save_begin(&cfg,error,sizeof(error)));
  assert(rtc_get(&got,sizeof(got)) && !memcmp(&got,&saved,sizeof(got)));   /* cold start: the clock from disk */
  assert(bb_save_state(0,true));
  saved.base++;saved.halt++;saved.data[0]++;assert(rtc_set(&saved,sizeof(saved)));
  assert(bb_save_state(0,false));
  assert(rtc_get(&got,sizeof(got)) && !memcmp(&got,&saved,sizeof(got)));   /* state load: the newer clock stays */
  assert(bb_save_end(false));bb_retro_close(&host);session_end();
  fprintf(stderr,"gb huc3 clock on disk PASS\n");
#ifdef BB_GB_TEST
  {
   /* Home's Continue round trip with the keys production uses: the launch identity is the library's sampled key, the
    * runner's prepare settles the save family (a digest of the whole file), a quit leaves a Continue point under it,
    * and Home finds it again from the file alone (the sampled key does not name it). */
   bb_launch launch={0};bb_content_id listed={0};char lerr[96];
   assert(bb_gb_identify(argv[2],NULL,&listed,lerr,sizeof(lerr)));
   memcpy(launch.id.key,listed.key,sizeof(listed.key));bb_gb_retro_session(&launch);
   session_begin();assert(bb_retro_open(&host,&d,&s,&g));   /* prepare runs here */
   bb_gb_retro_session(NULL);
   assert(!strncmp(launch.id.key,"GB3-",4) && launch.id.crc);
   char base[512];snprintf(base,sizeof(base),APP_SD_ROOT "/states/gb/%s",launch.id.key);
   bb_save_config home={.system=&test_system,.key=launch.id.key,.history_key=launch.id.key,.battery_path="home.sav",.state_base=base,
    .identity=launch.id.crc,.content_bytes=len,.writer_core=1};
   history_session_begin(true,home.history_key);assert(bb_save_begin(&home,error,sizeof(error)));
   frames(30);assert(bb_save_checkpoint(true));assert(bb_save_end(false));bb_retro_close(&host);session_end();
   uint32_t when=0;char family[BB_KEY_LEN];uint32_t crc=0;
   assert(bb_gb_storage_key_path(argv[2],family,&crc,NULL,NULL) && !strcmp(family,launch.id.key) && crc==launch.id.crc);
   bb_content_id found={.crc=crc};snprintf(found.key,sizeof(found.key),"%s",family);
   assert(bb_save_continue(&test_system,&found,&when) && when);                   /* Home finds the Continue point */
   bb_content_id sampled={0};snprintf(sampled.key,sizeof(sampled.key),"%s",listed.key);
   assert(!bb_save_continue(&test_system,&sampled,&when));                         /* the listing key would miss it */
   fprintf(stderr,"gb Home Continue round trip PASS\n");
   /* Home offered A's Continue for a file that is now B (same size, same time, edited between the fingerprint windows:
    * the tile is only a hint). The player picks it: the launch hashes B's bytes, opens B's own family, loads nothing
    * of A's, and B's first save leaves A's battery, Continue point and picture untouched. */
   unsigned char *edit=malloc(len);assert(edit);memcpy(edit,rom,len);size_t at=0;
   for(size_t i=0x200;i<(size_t)len && !at;i++){
    char k[BB_KEY_LEN];edit[i]^=1;
    if(bb_gb_key_from_bytes(edit,len,k) && !strcmp(k,listed.key))at=i;else edit[i]^=1;
   }
   assert(at);
   char a_state[600],a_thm[608];snprintf(a_state,sizeof(a_state),"%s.state10",base);snprintf(a_thm,sizeof(a_thm),"%s.thm",a_state);
   unsigned char *a_files[3];long a_sizes[3];const char *a_paths[3]={"home.sav",a_state,a_thm};
   for(int i=0;i<3;i++){FILE *fa=fopen(a_paths[i],"rb");a_sizes[i]=-1;a_files[i]=NULL;if(!fa)continue;fseek(fa,0,SEEK_END);a_sizes[i]=ftell(fa);rewind(fa);a_files[i]=malloc((size_t)a_sizes[i]);assert(a_files[i] && fread(a_files[i],1,(size_t)a_sizes[i],fa)==(size_t)a_sizes[i]);fclose(fa);}
   assert(a_sizes[1]>0);   /* A's Continue point exists (the battery and picture may not) */
   bb_launch other={0};memcpy(other.id.key,listed.key,sizeof(listed.key));bb_gb_retro_session(&other);
   struct retro_game_info gb2={.path=argv[2],.data=edit,.size=len};
   session_begin();assert(bb_retro_open(&host,&d,&s,&gb2));bb_gb_retro_session(NULL);   /* prepare hashes B */
   assert(!strncmp(other.id.key,"GB3-",4) && strcmp(other.id.key,launch.id.key));
   char base_b[512],battery_b[600];snprintf(base_b,sizeof(base_b),APP_SD_ROOT "/states/gb/%s",other.id.key);snprintf(battery_b,sizeof(battery_b),"home-%s.sav",other.id.key);
   bb_save_config homeb={.system=&test_system,.key=other.id.key,.history_key=other.id.key,.battery_path=battery_b,.state_base=base_b,
    .identity=other.id.crc,.content_bytes=len,.writer_core=1};
   history_session_begin(true,homeb.history_key);assert(bb_save_begin(&homeb,error,sizeof(error)));
   assert(!bb_save_exists(BB_SLOT_CONTINUE) && !bb_save_state(BB_SLOT_CONTINUE,false));   /* nothing of A's is offered or loaded */
   frames(10);assert(battery(&ram,&n) && n);memset(ram,0x77,n);assert(bb_save_flush());
   assert(bb_save_checkpoint(true));assert(bb_save_end(false));bb_retro_close(&host);session_end();
   for(int i=0;i<3;i++){
    FILE *fa=fopen(a_paths[i],"rb");
    if(a_sizes[i]<0){assert(!fa);continue;}   /* never there for A: B did not make it either */
    assert(fa);unsigned char *now=malloc((size_t)a_sizes[i]);
    assert(now && fread(now,1,(size_t)a_sizes[i],fa)==(size_t)a_sizes[i] && fgetc(fa)==EOF && !memcmp(now,a_files[i],(size_t)a_sizes[i]));fclose(fa);free(now);free(a_files[i]);
   }
   bb_content_id of_b={.crc=other.id.crc};snprintf(of_b.key,sizeof(of_b.key),"%s",other.id.key);
   assert(bb_save_continue(&test_system,&of_b,&when) && bb_save_continue(&test_system,&found,&when));   /* two families, both Continue points */
   free(edit);
   fprintf(stderr,"gb swapped file keeps its own family PASS\n");
  }
#endif
  free(rom);
  return 0;
 }
 uint32_t cold_pixels=0,cold_pcm=0;
 for(unsigned run=0;run<2;run++){
  tick=0;session_begin();assert(bb_retro_open(&host,&d,&s,&g));hashes();frames(120);
  fprintf(stderr,"boot %s pictures=%u nonzero=%u audio=%llu nonzero=%llu\n",argv[3],pictures,nonzero,(unsigned long long)host.audio_frames,(unsigned long long)audio_nonzero);
  assert(pictures>100 && nonzero>0 && host.audio_frames>0 && audio_nonzero>0);
  if(run){assert(pixels==cold_pixels && pcm==cold_pcm);}else{cold_pixels=pixels;cold_pcm=pcm;}
  bb_retro_close(&host);assert(!host.loaded && !host.initialized);void *p;size_t n;assert(!battery(&p,&n));session_end();
 }
 /* First save of a never-played game: the backups root exists (other games have backups) but this
  * game's folder does not, with the game session's backup cache as the GBA frontend opens it: the
  * battery's first write, a second write that backs up the first, and the pause's Continue point. */
 { struct stat st; assert(!mkdir("history",0777) && stat("history/cc0",&st)); }
 session_begin();history_session_begin(true,cfg.history_key);assert(bb_retro_open(&host,&d,&s,&g));frames(120);char error[192];assert(bb_save_begin(&cfg,error,sizeof(error)));
 void *ram;size_t n;assert(battery(&ram,&n) && n);unsigned char *saved=malloc(n);assert(saved);
 assert(rtc_size()==(clock_cart?sizeof(rtc):0));
 if(clock_cart)assert(rtc_set(&saved_rtc,sizeof(saved_rtc)));
 memset(ram,0x59,n);assert(bb_save_flush());
 memset(ram,0x5a,n);assert(bb_save_flush());assert(bb_save_pause_take());assert(bb_save_pause_outcome()!=BB_PAUSE_POINT_FAILED);
 bb_save_pause_put();bb_save_pause_over();{ hist_entry_t first[4];assert(history_list(cfg.history_key,false,first,4)==1); }
 memset(ram,0x59,n);assert(bb_save_flush());memcpy(saved,ram,n);
 /* Verify canonical raw state bytes as well as observable replay. */
 size_t sn=state_size(),written=0;void *sa=malloc(sn),*sb=malloc(sn);assert(sa && sb);
 assert(state_save(sa,sn,&written) && written==sn);frames(3);
 assert(state_load(sa,sn,false)==BB_STATE_OK);
 assert(state_save(sb,sn,&written) && written==sn);
 unsigned char *legacy=NULL;
#ifdef BB_GB_TEST
 size_t previous_size=legacy_state_size();
 assert(previous_size && sn-previous_size==BB_GB_STATE_GROWTH);
 legacy=malloc(previous_size);
 assert(legacy);
 gb_check_state(sa,sb,sn,clock_cart,legacy);
#endif
 assert(!memcmp(sa,sb,sn));free(sa);free(sb);
 assert(bb_save_state(0,true));
 if(clock_cart){saved_rtc.base++;saved_rtc.halt++;assert(rtc_set(&saved_rtc,sizeof(saved_rtc)));}
 assert(bb_save_state(0,false));
 if(clock_cart)assert(rtc_get(&rtc,sizeof(rtc)) && !memcmp(&rtc,&saved_rtc,sizeof(rtc)));
 hashes();frames(30);uint32_t want_pixels=pixels,want_pcm=pcm;assert(battery(&ram,&n) && ((unsigned char *)ram)[0]!=saved[0]);
 assert(bb_save_state(0,false));hashes();frames(30);fprintf(stderr,"replay pixels %08x/%08x PCM %08x/%08x\n",pixels,want_pixels,pcm,want_pcm);assert(pixels==want_pixels && pcm==want_pcm);
 assert(battery(&ram,&n));memcpy(saved,ram,n);assert(bb_save_checkpoint(true));assert(bb_save_state(BB_SLOT_CONTINUE,false));hashes();frames(30);want_pixels=pixels;want_pcm=pcm;
 assert(battery(&ram,&n));memcpy(saved,ram,n);assert(bb_save_end(false));bb_retro_close(&host);session_end(); /* simulated HOME-close: drain before core unload */
 session_begin();assert(bb_retro_open(&host,&d,&s,&g));assert(bb_save_begin(&cfg,error,sizeof(error)));
 if(clock_cart)assert(rtc_get(&rtc,sizeof(rtc)) && !memcmp(&rtc,&saved_rtc,sizeof(rtc)));
 assert(battery(&ram,&n)); /* battery was advanced by the test ROM before checkpoint */
 FILE *bf=fopen("battery.sav","rb");assert(bf);unsigned char *disk=malloc(n);assert(disk);assert(fread(disk,1,n,bf)==n);assert(fgetc(bf)==EOF);fclose(bf);assert(!memcmp(disk,saved,n) && !memcmp(ram,saved,n));free(disk);
 bb_content_id id={.key="cc0",.crc=123};uint32_t saved_time=0;assert(bb_save_continue(&test_system,&id,&saved_time) && saved_time);
 assert(bb_save_exists(BB_SLOT_CONTINUE));assert(bb_save_state(BB_SLOT_CONTINUE,false));
 hashes();frames(30);fprintf(stderr,"replay pixels %08x/%08x PCM %08x/%08x\n",pixels,want_pixels,pcm,want_pcm);assert(pixels==want_pixels && pcm==want_pcm);
#ifdef BB_GB_TEST
 gb_check_legacy_continue(&cfg,legacy,previous_size);
#endif
 free(legacy);
 assert(bb_save_end(false));bb_retro_close(&host);assert(!host.loaded && !host.initialized && !bb_save_queue());session_end();
 if(strcmp(argv[3],"gba")){
  session_begin();struct retro_game_info bad={.data="invalid",.size=7};
  assert(!bb_retro_open(&host,&d,&s,&bad));assert(!host.loaded && !host.initialized);session_end();
 }
 free(saved);free(rom);assert(!dlclose(lib));
 printf("%s behavioral PASS: two cold boots x120, nonempty pixels/non-silent PCM, replay x30, disk battery, Continue/reopen x30, teardown\n",argv[3]);
}
