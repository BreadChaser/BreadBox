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
static uint16_t right[H][W], left[H][W], core[H][W], flat[FRAMES][H][W];   /* core: the picture the core hands the host (what postcards store); flat: the mono one of the same frame */
static uint64_t hashes[FRAMES], right_hashes[FRAMES], left_hashes[FRAMES], hash;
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
  *(bb_gb_stereo_request *)data = (bb_gb_stereo_request){.left=&left[0][0],.right=&right[0][0],.row=&row,.strength=strength};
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
  memcpy(core[y],(const char *)data+y*pitch,sizeof(core[y]));
 hash=UINT64_C(14695981039346656037);
 for(unsigned y=0;y<H;++y)
  for(unsigned x=0;x<W;++x)
   hash=(hash^core[y][x])*UINT64_C(1099511628211);
}

static size_t audio(const int16_t *data,size_t n){(void)data;return n;}
static void poll(void){}
static int16_t input(unsigned a,unsigned b,unsigned c,unsigned d)
{(void)a;(void)b;(void)c;(void)d;return 0;}

/* Full strength, no layers: the background moves 2 px right in the right eye and 2 px left in the left eye. */
static void check_flat(unsigned i)
{
 for(unsigned y=0;y<H;++y)
  for(unsigned x=0;x<W;++x){
   if(x>=2)assert(right[y][x]==flat[i][y][x-2]);
   if(x+2<W)assert(left[y][x]==flat[i][y][x+2]);
  }
}

static void check_layers(const char *name,unsigned i)
{
 bool master = !strcmp(name,"master.gbc");
 bool color = strcmp(name,"layers.gb") != 0;
 const uint16_t (*f)[W] = flat[i];
 /* The window stays on the screen plane in both eyes, including the last column. */
 assert(right[32][80]==f[32][80] && left[32][80]==f[32][80]);
 assert(right[32][159]==f[32][159] && left[32][159]==f[32][159]);
 /* The first sprite (screen x 24..31) is behind the background. In the flat picture it shows at x28..31 only; it
  * stays hidden under background pixels and shows where the shifted background is color zero. CGB with master
  * priority off does not hide it: it is then a near sprite. The background repeats opaque x%8 in 0..3 and color
  * zero in 4..7, shifted +2 right / -2 left: right eye exposes x25 and x30..32 (hiding x26..29), left eye exposes
  * x26..29 (hiding x23..25 and x30). */
 if(!master){
  assert(f[32][24]==f[32][16] && f[32][28]!=f[32][24]);
  assert(right[32][25]==f[32][28] && right[32][30]==f[32][28] && left[32][26]==f[32][28]);   /* far sprite: 1 px right in the right eye, 1 left in the left */
  assert(right[32][26]==f[32][24] && right[32][26]!=f[32][28]);  /* hidden under an opaque background pixel */
  assert(left[32][25]==f[32][27] && left[32][25]!=f[32][28]);
 } else {
  assert(right[32][23]==f[32][28] && right[32][30]==f[32][28]);  /* near sprite: 1 px left / 1 px right */
  assert(left[32][25]==f[32][28] && left[32][32]==f[32][28]);
 }
 /* The second sprite (x 42..49) is in front over color zero: 1 px left in the right eye, 1 px right in the left. */
 assert(right[32][41]==f[32][44] && right[32][48]==f[32][44] && right[32][49]!=f[32][44]);
 assert(left[32][43]==f[32][44] && left[32][50]==f[32][44] && left[32][42]!=f[32][44]);
 /* The lower half of the 8x16 sprite uses the next tile. */
 assert(right[40][41]==f[40][44] && left[40][50]==f[40][44] && f[40][44]!=f[32][44]);
 if(color){
  /* The priority tile hides the actor at x42 unless master priority is off. */
  assert((f[32][42]==f[32][58])==!master);
 }
}

static void run_frame(void){ready=false;hash=0;retro_run();}

static uint64_t eye_hash(uint16_t (*eye)[W])
{
 uint64_t v=UINT64_C(14695981039346656037);
 for(unsigned y=0;y<H;++y)
  for(unsigned x=0;x<W;++x)
   v=(v^eye[y][x])*UINT64_C(1099511628211);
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
    if(!pass){hashes[i]=hash;memcpy(flat[i],core,sizeof(core));}
    /* What a postcard, the Continue picture, rewind and the pause card store is the core's own picture: the flat one
     * at every slider position, finished pair or not (the eyes are composed elsewhere). */
    else assert(hash==hashes[i] && !memcmp(core,flat[i],sizeof(core)));
    if(!pass || lcd_off)assert(!ready);
    if(ready && pass==3){
     assert(eye_hash(right)==right_hashes[i] && eye_hash(left)==left_hashes[i]);
     tested=true;
    } else if(ready && i>4){
     if(pass==1)assert(!memcmp(left,right,sizeof(left)) && !memcmp(left,flat[i],sizeof(left)));
     else if(!strcmp(name,"edge.gb")){
      check_flat(i);
      /* Tile 1 sits at columns 8..15 and -8..-1 (period 16): the right eye's first 2 columns come from the strip
       * left of the picture, the left eye's last 2 from the strip right of it (tile 0, as at the left end). */
      for(unsigned x=0;x<2;++x){
       assert(right[32][x]==flat[i][32][x+14] && right[32][x]!=flat[i][32][0]);
       assert(left[32][W-2+x]==flat[i][32][x]);
      }
     } else if(!strcmp(name,"hud.gb")){
      for(unsigned x=152;x<W;++x)
       assert(right[32][x]==flat[i][32][x] && left[32][x]==flat[i][32][x]);
     } else if(named_case){
      if(!strcmp(name,"flat.gb") || !strcmp(name,"raster.gb"))check_flat(i);
      else check_layers(name,i);
     }
     tested=true;
    }
    if(ready && pass==2){right_hashes[i]=eye_hash(right);left_hashes[i]=eye_hash(left);}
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
