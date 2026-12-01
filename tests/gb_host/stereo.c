#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "bb_gb_stereo.h"
#include "libretro.h"

/* Fixed clock: cartridge clocks seed their base time at load, and the
 * whole-state comparison across reloads must not see elapsed seconds. */
time_t time(time_t *out) {time_t v=1700000000;if(out)*out=v;return v;}

enum { W = BB_GB_STEREO_WIDTH, H = BB_GB_STEREO_HEIGHT, FRAMES = 32 };
static bb_gb_stereo_row row;
static bb_gb_stereo_planes planes;
static uint16_t right[H][W], left[H][W];
static uint64_t hashes[FRAMES], right_hashes[FRAMES], hash;
static unsigned strength, pairs;
static bool ready;

static bool environment(unsigned cmd, void *data)
{
 switch(cmd){
 case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
  return *(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
 case RETRO_ENVIRONMENT_GET_CAN_DUPE:
  *(bool *)data = true;
  return true;
 case BB_GB_STEREO_REQUEST:
  if(!strength)return false;
  *(bb_gb_stereo_request *)data = (bb_gb_stereo_request){.right=&right[0][0],.row=&row,.strength=strength,.planes=&planes};
  return true;
 case BB_GB_STEREO_COMPLETE:
  ready = true;
  ++pairs;
  return true;
 default:
  return false;
 }
}

static void video(const void *data,unsigned w,unsigned h,size_t pitch)
{
 if(!data)return;
 assert(w==W && h==H && pitch>=W*sizeof(uint16_t));
 for(unsigned y=0;y<H;++y)
  memcpy(left[y],(const char *)data+y*pitch,sizeof(left[y]));
 hash=UINT64_C(14695981039346656037);
 for(unsigned y=0;y<H;++y)
  for(unsigned x=0;x<W;++x)
   hash=(hash^left[y][x])*UINT64_C(1099511628211);
}

static size_t audio(const int16_t *data,size_t n){(void)data;return n;}
static void poll(void){}
static int16_t input(unsigned a,unsigned b,unsigned c,unsigned d)
{(void)a;(void)b;(void)c;(void)d;return 0;}

static void check_flat(void)
{
 for(unsigned y=0;y<H;++y)
  for(unsigned x=8;x<W;++x)
   assert(right[y][x]==left[y][x-8]);
}

/* Model the fixed-function texture gates and stencil modes separately from
 * the PPU's software oracle. Both consume data captured from the real PPU. */
static void check_gpu_planes(void)
{
 int background=(BB_GB_STEREO_EDGE*strength+128)/256;
 int object=(2*strength+128)/256;
 for(int y=0;y<H;++y)
  for(int x=0;x<W;++x){
   int bx=(x-background+BB_GB_STEREO_TEXTURE)%BB_GB_STEREO_TEXTURE;
   int base=(planes.flags[y][x] | planes.flags[y][bx]) & 0xf000 ? x : bx;
   uint16_t mask=planes.flags[y][base]&0x0f00;
   uint16_t expected=planes.base[y][base];
   if(!mask && x>=object && (planes.flags[y][x-object]&0xf0))
    expected=planes.object[y][x-object];
   if(mask!=0x0a00 && x+object<W && (planes.flags[y][x+object]&0x0f))
    expected=planes.object[y][x+object];
   assert(right[y][x]==expected);
  }
}

static void check_layers(const char *name)
{
 bool master = !strcmp(name,"master.gbc");
 bool color = strcmp(name,"layers.gb") != 0;
 /* The window stays on the screen plane, including the last column. */
 assert(right[32][80]==left[32][80]);
 assert(right[32][159]==left[32][159]);
 /* Behind-background sprite stays hidden at a nonzero index and shows at
  * color zero. CGB with master priority off does not hide it. */
 if(!master){
  assert(left[32][24]==left[32][16]);
  assert(right[32][26]==left[32][18]);
 }
 assert(right[32][master?26:30]==left[32][28]);
 /* This actor is in front over a color-zero BG pixel. */
 assert(right[32][42]==left[32][44]);
 /* The lower half of the 8x16 actor uses the next tile. */
 assert(right[40][42]==left[40][44] && left[40][44]!=left[32][44]);
 if(color){
  /* The priority tile hides the actor at x42 unless master priority is off. */
  assert((left[32][42]==left[32][58])==!master);
 }
}

static void run_frame(void){ready=false;hash=0;retro_run();}

static uint64_t right_hash(void)
{
 uint64_t v=UINT64_C(14695981039346656037);
 for(unsigned y=0;y<H;++y)
  for(unsigned x=0;x<W;++x)
   v=(v^right[y][x])*UINT64_C(1099511628211);
 return v;
}

int main(int argc,char **argv)
{
 assert(argc==3 || argc==4);
 FILE *f=fopen(argv[1],"rb");
 assert(f && !fseek(f,0,SEEK_END));
 long size=ftell(f);
 assert(size>0 && !fseek(f,0,SEEK_SET));
 void *rom=malloc((size_t)size);
 assert(rom && fread(rom,1,size,f)==(size_t)size && !fclose(f));
 struct retro_game_info game={.path=argv[1],.data=rom,.size=(size_t)size};
 retro_set_environment(environment);
 retro_set_video_refresh(video);
 retro_set_audio_sample_batch(audio);
 retro_set_input_poll(poll);
 retro_set_input_state(input);
 retro_init();
 if(argc==4){
  /* Hash every mono picture for A/B comparisons and instruction counts. */
  strength=(unsigned)strtoul(argv[2],NULL,10);
  assert(retro_load_game(&game));
  unsigned frames=(unsigned)strtoul(argv[3],NULL,10);
  for(unsigned i=0;i<frames;++i){run_frame();printf("%016llx\n",(unsigned long long)hash);}
  fprintf(stderr,"Stereo pairs: %u/%u\n",pairs,frames);
 }else{
  const char *name=argv[2];
  bool lcd_off=!strcmp(name,"off.gb");
  bool named_case=!strcmp(name,"flat.gb") || !strcmp(name,"raster.gb") ||
    !strcmp(name,"layers.gb") || !strcmp(name,"priority.gbc") || !strcmp(name,"master.gbc");
  bool check_state = !strcmp(name,"raster.gb") || !strcmp(name,"palette.gbc");
  void *mono_state = NULL;
  size_t mono_bytes = 0;
  /* Pass 3 asks for more than full depth: the core clamps it, the right eye is the full-depth one exactly. */
  for(unsigned pass=0;pass<4;++pass){
   strength=pass==0 ? 0 : pass==1 ? 15 : pass==2 ? 256 : 4096;
   assert(retro_load_game(&game));
   bool tested=false;
   for(unsigned i=0;i<FRAMES;++i){
    run_frame();
    if(!pass)hashes[i]=hash;
    else assert(hash==hashes[i]);
    if(!pass || lcd_off)assert(!ready);
    if(ready && pass==3){
     assert(right_hash()==right_hashes[i]);
     tested=true;
    } else if(ready && i>4){
     check_gpu_planes();
     if(pass==1)assert(!memcmp(left,right,sizeof(left)));
     else if(!strcmp(name,"edge.gb")){
      check_flat();
      for(unsigned x=0;x<BB_GB_STEREO_EDGE;++x)
       assert(right[32][x]==left[32][8+x] && right[32][x]!=left[32][0]);
     } else if(!strcmp(name,"hud.gb")){
      for(unsigned x=152;x<W;++x)
       assert(right[32][x]==left[32][x] && (planes.flags[32][x]&0xf000));
     } else if(named_case){
      if(!strcmp(name,"flat.gb") || !strcmp(name,"raster.gb"))check_flat();
      else check_layers(name);
     }
     tested=true;
    }
    if(ready && pass==2)right_hashes[i]=right_hash();
   }
   assert(tested==(pass && !lcd_off));
   if(pass || check_state){
    size_t bytes=retro_serialize_size();
    void *state=calloc(1,bytes);
    assert(state && retro_serialize(state,bytes));
    if(check_state && !pass){
     mono_state=state;
     mono_bytes=bytes;
     retro_unload_game();
     continue;
    }
    if(check_state)assert(bytes==mono_bytes && !memcmp(state,mono_state,bytes));
    run_frame();
    uint64_t first=hash;
    assert(retro_unserialize(state,bytes));
    run_frame();
    assert(first==hash);
    free(state);
   }
   retro_unload_game();
  }
  free(mono_state);
  printf("PASS: %s stereo and mono pictures, depth clamped, state restore%s\n",
         name,check_state?", identical serialized bytes across slider positions":"");
 }
 retro_deinit();
 free(rom);
 return 0;
}
