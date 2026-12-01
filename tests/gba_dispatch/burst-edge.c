/* GPL-2.0-or-later. Edges of code-write bursts on the real ARM dynarec:
 *   reset, load: a storm of code writes, then a reset or a state load; the
 *     next code write takes the plain path (flush), not a burst.
 *   identical: a storm, then a frame with one code change and 16 stores of the
 *     same value (no change), then a frame with one change: that frame's
 *     change takes the plain path (the frame before it counted one change).
 *   frame-end(-arm, -thumb): a loop of code changes in ARM, then Thumb, runs in burst mode
 *     across frames, so frames end right after a change; the frames' counts
 *     add up to every change made (4 x 300000, less the two first stores that write the bytes already there).
 *   wild, wild-storm: a RAM routine changes its own translated code and then
 *     branches to 0x80000000; with or without a storm the guest stops at that
 *     PC (native dispatch's bridge), never runs bytes from outside the map. */
#include <libretro.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
time_t time(time_t *out) {time_t v=1700000000;if(out)*out=v;return v;}
#ifdef ARENA   /* the BreadBox build of the core (exit-failure.py): translation caches from one arena */
#include "gba_smc.h"
extern void *map_jit_block(unsigned bytes);
bool bb_gba_jit(void **rom,void **ram,size_t rom_bytes,size_t ram_bytes)
{*rom=map_jit_block(rom_bytes+ram_bytes);*ram=*rom?(char *)*rom+rom_bytes:NULL;return *rom!=NULL;}
#endif
extern uint32_t reg[];
extern uint32_t smc_code_change(void);
extern uint32_t gba_smc_storm[5], frame_counter;
static bool env(unsigned cmd,void *p)
{
 if(cmd==RETRO_ENVIRONMENT_SET_PIXEL_FORMAT)return *(enum retro_pixel_format *)p==RETRO_PIXEL_FORMAT_RGB565;
 if(cmd==RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE){*(bool *)p=false;return true;}
 if(cmd==RETRO_ENVIRONMENT_GET_CAN_DUPE){*(bool *)p=true;return true;}
 if(cmd==RETRO_ENVIRONMENT_GET_VARIABLE){
  struct retro_variable *v=p;
  static const char *const options[][2]={{"gpsp_drc","enabled"},{"gpsp_bios","builtin"},{"gpsp_boot_mode","game"},
   {"gpsp_sound_rate","32768"},{"gpsp_rtc_time_source","deterministic"},{"gpsp_frameskip","disabled"}};
  v->value=NULL;
  for(size_t i=0;i<sizeof(options)/sizeof(options[0]);i++)if(!strcmp(v->key,options[i][0]))v->value=options[i][1];
  return v->value!=NULL;
 }
 return false;
}
static void video(const void *p,unsigned w,unsigned h,size_t pitch){(void)p;(void)w;(void)h;(void)pitch;}
static size_t audio(const int16_t *s,size_t n){(void)s;return n;}
static void sample(int16_t l,int16_t r){(void)l;(void)r;}
static void poll(void){}
static int16_t input(unsigned port,unsigned device,unsigned index,unsigned id){(void)port;(void)device;(void)index;(void)id;return 0;}
static void storm(void)   /* RAM_BURST_STORM (12) code writes in one frame: the 12th starts a burst */
{
 for(unsigned i=1;i<=12;i++)if(smc_code_change()!=(i==12)){fprintf(stderr,"write %u of the storm\n",i);exit(3);}
}
int main(int argc,char **argv)
{
 if(argc!=3)return 2;
 FILE *f=fopen(argv[1],"rb");
 static unsigned char cart[1<<16];
 size_t length=f?fread(cart,1,sizeof(cart),f):0;
 if(!f || !length || fclose(f))return 2;
 const char *mode=argv[2];
#ifdef ARENA
 gba_smc_config(23,cart,0);
#endif
 retro_set_environment(env);retro_set_video_refresh(video);retro_set_audio_sample_batch(audio);
 retro_set_audio_sample(sample);retro_set_input_poll(poll);retro_set_input_state(input);
 retro_init();
 struct retro_game_info game={.path=argv[1],.data=cart,.size=length};
 if(!retro_load_game(&game))return 2;
 if(!strcmp(mode,"reset") || !strcmp(mode,"load")){
  size_t size=retro_serialize_size();
  void *state=malloc(size);
  if(!state || !retro_serialize(state,size))return 2;
  storm();
  if(*mode=='r')retro_reset();
  else if(!retro_unserialize(state,size))return 2;
  uint32_t burst=smc_code_change();
  printf("first code write after a %s starts a burst: %u\n",*mode=='r'?"reset":"state load",burst);
  free(state);
  return burst?1:0;
 }
 if(!strcmp(mode,"identical")){
  storm();
  for(unsigned i=0;i<5;i++)retro_run();
  const uint32_t *s=gba_smc_storm;
  printf("identical stores: last change in frame %u, its frame %u change(s), the frame before %u\n",s[1],s[2],s[3]);
  return s[1]==2 && s[2]==1 && s[3]==1?0:1;   /* 1 and 1: below 12, the plain flush path */
 }
 if(!strncmp(mode,"frame-end",9)){
  /* frame-end-arm / frame-end-thumb: the cart built with one loop only */
  const unsigned long long made=mode[9]?599999ull:1199998ull;
  static uint32_t counts[256];
  unsigned first=~0u,last=0;
  for(unsigned i=0;i<120;i++){
   retro_run();
   const uint32_t *s=gba_smc_storm;
   if(s[2] && s[1]<256){counts[s[1]]=s[2];if(s[1]<first)first=s[1];if(s[1]>last)last=s[1];}
  }
  unsigned long long total=0;
  for(unsigned f=0;f<256;f++)total+=counts[f];
  printf("%s: %llu changes counted in frames %u-%u (made: %llu; each loop's first store writes the bytes already there)\n",mode,total,first,last,made);
  return total==made && last>first+4?0:1;
 }
 if(!strcmp(mode,"wild-storm"))storm();
 else if(strcmp(mode,"wild"))return 2;
 retro_run();
 printf("%s: guest PC %08x\n",mode,reg[15]);
 return reg[15]==0x80000000u?0:1;
}
