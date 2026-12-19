/* GPL-2.0-or-later. GBA states across BIOSes on real games (opt-in, routes.sh: games, key tapes and the retail BIOS
 * file are the user's own and never part of the repository; the gate runs check.c's carts instead).
 * routes ROM KEYS FRAMES STEP RUN BIOSDIR (BIOSDIR/gba_bios.bin = the retail BIOS, BIOSDIR/empty = no file)
 * Plays the route FRAMES frames under the retail BIOS and under the built-in one, keeps a stamped state every STEP
 * frames, and loads each into a session of the other BIOS as the app does (gba_state_bios_prepare, load,
 * gba_state_bios_switch), as is (what 0.9.4 did) and into the same BIOS (control); each then runs RUN frames against
 * the original's own continuation (picture hash per frame). A load that never finishes is a freeze (the recompiler can
 * spin without reaching the frame guard), so each load runs in a child process with a time limit (LOAD_S). */
#include <libretro.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "gba_state_bios.h"
time_t time(time_t *out) {time_t v=1700000000;if(out)*out=v;return v;}
extern void retro_set_run_guard(bool (*guard)(void));
static const char *system_dir,*bios_opt;
static bool env(unsigned cmd,void *p)
{
 if(cmd==RETRO_ENVIRONMENT_SET_PIXEL_FORMAT)return *(enum retro_pixel_format *)p==RETRO_PIXEL_FORMAT_RGB565;
 if(cmd==RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY){*(const char **)p=system_dir;return true;}
 if(cmd==RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE){*(bool *)p=false;return true;}
 if(cmd==RETRO_ENVIRONMENT_GET_CAN_DUPE){*(bool *)p=true;return true;}
 if(cmd==RETRO_ENVIRONMENT_GET_VARIABLE){
  struct retro_variable *v=p;
  const char *const o[][2]={{"gpsp_drc",getenv("JIT")&&!atoi(getenv("JIT"))?"disabled":"enabled"},{"gpsp_bios",bios_opt},
   {"gpsp_boot_mode","game"},{"gpsp_sound_rate","32768"},{"gpsp_rtc_time_source","deterministic"},{"gpsp_frameskip","disabled"}};
  v->value=NULL;for(size_t i=0;i<sizeof(o)/sizeof(o[0]);i++)if(!strcmp(v->key,o[i][0]))v->value=o[i][1];
  return v->value!=NULL;
 }
 return false;
}
static uint32_t vhash;
static void video(const void *p,unsigned w,unsigned h,size_t pitch)
{
 if(!p)return;
 vhash=2166136261u;
 for(unsigned y=0;y<h;y++){const uint16_t *r=(const uint16_t *)((const char *)p+y*pitch);for(unsigned x=0;x<w;x++)vhash=(vhash^r[x])*16777619u;}
}
static size_t audio(const int16_t *s,size_t n){(void)s;return n;}
static void sample(int16_t l,int16_t r){(void)l;(void)r;}
static void poll(void){}
static unsigned keys[40000],frame;
static int16_t input(unsigned port,unsigned d,unsigned i,unsigned id)
{(void)port;(void)d;(void)i;unsigned k=frame<40000?keys[frame]:0;return id==256?k:((k>>id)&1);}
static double frame_start;static bool tripped;
static double now(void){struct timespec ts;clock_gettime(CLOCK_MONOTONIC,&ts);return ts.tv_sec+ts.tv_nsec*1e-9;}
static bool guard(void){if(now()-frame_start>20.0)tripped=true;return tripped;}
static unsigned char *rom;static size_t rom_len;static const char *rom_path;
static void start(bool retail,const char *dir)
{
 bios_opt=retail?"official":"builtin";system_dir=dir;gba_state_bios_folder(dir);gba_state_bios_session();
 retro_set_environment(env);retro_set_video_refresh(video);retro_set_audio_sample_batch(audio);
 retro_set_audio_sample(sample);retro_set_input_poll(poll);retro_set_input_state(input);
 retro_init();
 struct retro_game_info g={.path=rom_path,.data=rom,.size=rom_len};
 if(!retro_load_game(&g)){fprintf(stderr,"load_game\n");exit(2);}
 retro_set_run_guard(guard);
}
static bool run_frame(void){tripped=false;frame_start=now();retro_run();frame++;return !tripped;}
typedef struct {void *state;unsigned at;} kept_t;
int main(int argc,char **argv)
{
 if(argc!=7)return 2;
 setvbuf(stdout,NULL,_IOLBF,0);
 rom_path=argv[1];FILE *f=fopen(argv[1],"rb");if(!f)return 2;
 fseek(f,0,SEEK_END);rom_len=ftell(f);fseek(f,0,SEEK_SET);rom=malloc(rom_len);
 if(!rom||fread(rom,1,rom_len,f)!=rom_len)return 2;
 fclose(f);
 FILE *script=fopen(argv[2],"r");
 if(script){unsigned a,b,k;while(fscanf(script,"%u %u %x",&a,&b,&k)==3)for(unsigned j=a;j<b&&j<40000;j++)keys[j]=k;fclose(script);}
 unsigned frames=atoi(argv[3]),step=atoi(argv[4]),run=atoi(argv[5]);
 static char file[512],none[512];snprintf(file,sizeof(file),"%s",argv[6]);snprintf(none,sizeof(none),"%s/empty",argv[6]);
 uint32_t *vh[2];kept_t *kept[2];unsigned nkept[2]={0,0};size_t size=0;
 for(int ai=0;ai<2;ai++){
  bool retail=ai==0;
  vh[ai]=calloc(frames+1,4);kept[ai]=calloc(frames/step+2,sizeof(kept_t));
  start(retail,retail?file:none);size=retro_serialize_size();frame=0;
  for(unsigned i=0;i<frames;i++){
   if(!run_frame()){printf("RUN %s froze at %u\n",retail?"retail":"builtin",i);break;}
   vh[ai][frame]=vhash;
   if(frame%step==0 && frame+run<=frames){
    kept_t *s=&kept[ai][nkept[ai]++];s->state=malloc(size);s->at=frame;
    if(!s->state||!retro_serialize(s->state,size))return 3;
    gba_state_bios_stamp(s->state,size);
   }
  }
  retro_unload_game();retro_deinit();
 }
 static const char *how[3]={"same","raw","app"};
 for(int ai=0;ai<2;ai++)for(unsigned s=0;s<nkept[ai];s++)for(int h=0;h<3;h++){
  bool a_retail=ai==0,b_retail=h==0?a_retail:!a_retail;
  kept_t *k=&kept[ai][s];
  fflush(stdout);
  pid_t pid=fork();
  if(pid>0){
   int st=0;double t0=now();bool done=false;
   while(now()-t0<(getenv("LOAD_S")?atof(getenv("LOAD_S")):90.0)){if(waitpid(pid,&st,WNOHANG)==pid){done=true;break;}usleep(50000);}
   if(!done){kill(pid,SIGKILL);waitpid(pid,&st,0);
    printf("LOAD %s->%s %s at=%u verdict=- froze=1 pictures_equal=0/%u first_diff=0 (hung)\n",a_retail?"retail":"builtin",
     b_retail?"retail":"builtin",how[h],k->at,run);}
   continue;
  }
  start(b_retail,b_retail?file:none);frame=0;run_frame();
  int verdict=-1;bool ok=true;const char *why=NULL;
  if(h==2){
   gba_state_bios_verdict v=gba_state_bios_prepare(k->state,size,&why);verdict=v;
   ok=v!=GBA_STATE_BIOS_REFUSE && retro_unserialize(k->state,size) &&
      gba_state_bios_switch(gba_state_bios_check(k->state,size,&why));
  } else ok=retro_unserialize(k->state,size);
  frame=k->at;unsigned same=0,first_diff=run;bool froze=false;
  if(ok)for(unsigned i=0;i<run;i++){
   if(!run_frame()){froze=true;break;}
   if(vhash==vh[ai][frame])same++;else if(first_diff==run)first_diff=i;
  }
  printf("LOAD %s->%s %s at=%u verdict=%d loaded=%d froze=%d pictures_equal=%u/%u first_diff=%u%s%s\n",a_retail?"retail":"builtin",
   b_retail?"retail":"builtin",how[h],k->at,verdict,ok,froze,same,run,first_diff,why?" refused: ":"",why?why:"");
  fflush(stdout);_exit(0);
 }
 return 0;
}
