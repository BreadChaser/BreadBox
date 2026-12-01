/* GPL-2.0-or-later. Runs cpuset-cart on one engine (argv[2]: 1 dynarec, 0 interpreter) with the
 * gba_bios.bin found in folder argv[4] until its done marker, and prints the first argv[3] cases' two
 * call counts (0 and 64 units), one case per line; then, after a reset and a load of the state saved early in
 * the second half of the cases (the second WAITCNT setting), the second half's counts again. */
#include <libretro.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
time_t time(time_t *out) {time_t v=1700000000;if(out)*out=v;return v;}
static const char *drc,*system_dir;
static bool env(unsigned cmd,void *p)
{
 if(cmd==RETRO_ENVIRONMENT_SET_PIXEL_FORMAT)return *(enum retro_pixel_format *)p==RETRO_PIXEL_FORMAT_RGB565;
 if(cmd==RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY){*(const char **)p=system_dir;return true;}
 if(cmd==RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE){*(bool *)p=false;return true;}
 if(cmd==RETRO_ENVIRONMENT_GET_CAN_DUPE){*(bool *)p=true;return true;}
 if(cmd==RETRO_ENVIRONMENT_GET_VARIABLE){
  struct retro_variable *v=p;
  const char *const options[][2]={{"gpsp_drc",drc},{"gpsp_bios","official"},{"gpsp_boot_mode","game"},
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
int main(int argc,char **argv)
{
 if(argc!=5)return 2;
 system_dir=argv[4];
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
 volatile uint32_t *out=retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
 if(!out)return 2;
 unsigned n=atoi(argv[3]),half=n/2;
 size_t size=retro_serialize_size();
 void *state=malloc(size);
 bool saved=false;
 if(!state || n>64)return 2;
 for(unsigned frame=0;out[0x100]!=0x5A5A1234u;frame++){
  if(frame>900){fprintf(stderr,"no done marker\n");return 3;}
  retro_run();
  if(!saved && out[2*half+1]){if(!retro_serialize(state,size))return 2;saved=true;}  /* second WAITCNT group begun */
 }
 for(unsigned i=0;i<n;i++)printf("%u %u\n",out[2*i],out[2*i+1]);
 /* A reset (power-on wait states), then the state from inside the second group: its cases must count again
  * as before, so the load must bring the group's wait states back. */
 retro_reset();
 retro_run();
 if(!saved || !retro_unserialize(state,size))return 2;
 for(unsigned frame=0;out[0x100]!=0x5A5A1234u;frame++){
  if(frame>900){fprintf(stderr,"no done marker after the load\n");return 3;}
  retro_run();
 }
 for(unsigned i=half;i<n;i++)printf("%u %u\n",out[2*i],out[2*i+1]);
 free(state);
 return 0;
}
