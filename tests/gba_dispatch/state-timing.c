/* GPL-2.0-or-later. Wait states after a state load, on one engine (argv[2]: 1 dynarec, 0 interpreter).
 * Runs state-timing-cart to stage 4 from power-on, saving a state at stage 1 (WAITCNT 0x4317),
 * then loads that state (WAITCNT was set to 0x0000 since: a rewind) and runs to stage 2 again.
 * The stage-2 CpuSet must take the same cycles as in the uninterrupted run.
 * Prints: engine uninterrupted after_load at_0000 waitcnt. */
#include <libretro.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
time_t time(time_t *out) {time_t v=1700000000;if(out)*out=v;return v;}
static const char *drc;
static bool env(unsigned cmd,void *p)
{
 if(cmd==RETRO_ENVIRONMENT_SET_PIXEL_FORMAT)return *(enum retro_pixel_format *)p==RETRO_PIXEL_FORMAT_RGB565;
 if(cmd==RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE){*(bool *)p=false;return true;}
 if(cmd==RETRO_ENVIRONMENT_GET_CAN_DUPE){*(bool *)p=true;return true;}
 if(cmd==RETRO_ENVIRONMENT_GET_VARIABLE){
  struct retro_variable *v=p;
  const char *const options[][2]={{"gpsp_drc",drc},{"gpsp_bios","builtin"},{"gpsp_boot_mode","game"},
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
static volatile uint32_t *out;
static void run_to(uint32_t stage)
{
 for(unsigned frame=0;out[0]!=stage;frame++){
  if(frame>600){fprintf(stderr,"stage %u not reached (at %u)\n",stage,out[0]);exit(3);}
  retro_run();
 }
}
int main(int argc,char **argv)
{
 if(argc!=3)return 2;
 static unsigned char cart[1<<16];
 FILE *f=fopen(argv[1],"rb");
 size_t length=f?fread(cart,1,sizeof(cart),f):0;
 if(!f || !length || fclose(f))return 2;
 drc=atoi(argv[2])?"enabled":"disabled";
 retro_set_environment(env);retro_set_video_refresh(video);retro_set_audio_sample_batch(audio);
 retro_set_audio_sample(sample);retro_set_input_poll(poll);retro_set_input_state(input);
 retro_init();
 struct retro_game_info game={.path=argv[1],.data=cart,.size=length};
 if(!retro_load_game(&game))return 2;
 out=retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
 if(!out)return 2;
 size_t size=retro_serialize_size();
 void *state=malloc(size);
 run_to(1);
 if(!state || !retro_serialize(state,size))return 2;
 run_to(4);
 uint32_t uninterrupted=out[1],waitcnt=out[2],slow=out[3];
 if(!retro_unserialize(state,size))return 2;
 run_to(2);
 printf("%s %u %u %u %04x\n",argv[2][0]=='1'?"dynarec":"interpreter",uninterrupted,out[1],slow,waitcnt);
 free(state);
 return 0;
}
