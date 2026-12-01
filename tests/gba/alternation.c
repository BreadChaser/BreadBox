/* GPL-2.0-or-later. Exercise the production GBA alternation policy. */
#include <assert.h>
#include <stdio.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "../../systems/gba/gba_alternation.h"
#include "../../systems/gba/gba_phase_host.h"
#include "../../systems/gba/gba_picture_host.h"
#include "../../systems/gba/gba_settings.h"
#include "../../systems/common/stereo_cadence.h"
typedef uint16_t u16;
unsigned video_gba_frames, video_gba_lock_hold, video_gba_probe_count;
unsigned video_gba_stereo_mode, video_gba_stereo_phase;
bool video_gba_probe_frame, video_gba_phase_lock, video_gba_skip_video;
bool video_gba_stereo_force, ui_wants_3d;
#define frames video_gba_frames
#define lock_hold video_gba_lock_hold
#define probe_count video_gba_probe_count
#define stereo_mode video_gba_stereo_mode
#define stereo_phase video_gba_stereo_phase
#define probe_frame video_gba_probe_frame
#define phase_lock video_gba_phase_lock
#define skip_video video_gba_skip_video
#define force_stereo video_gba_stereo_force

GbaSettings gba_settings;
static bool ff,blend,paired;
static bool texture_ready=true;

bool gba_speed_ff(void) { return ff; }

void bb_retro_run_frame(bb_retro_host *host, uint32_t held, bool skip)
{
    (void)host;
    (void)held;
    assert(skip==skip_video);
}
static unsigned last[20],before[20],last_frame,before_frame,checks;
static uint8_t streak[20];

static void gba_track_alternation(const void *data, size_t pitch)
{
 GBA_PHASE_TRACK(data,pitch,frames,last,before,streak,last_frame,before_frame,checks,lock_hold);
}

const gba_picture_host gba_picture_bridge={
    .texture_ready=&texture_ready,
    .track=gba_track_alternation,
};

void gba_picture_video(const void *data,unsigned width,unsigned height,size_t pitch)
{
    assert(width==240 && height==160);
    if(!ui_wants_3d && data)gba_track_alternation(data,pitch);
}

static void prepare(void)
{
    ui_wants_3d=stereo_mode!=0;
    gba_settings.core_frame_blend=gba_settings.frame_blend=blend;
    paired=gba_stereo_draw(stereo_mode,&stereo_phase,false,force_stereo,&skip_video);
    phase_lock=!ui_wants_3d && gba_phase_locked(lock_hold,blend,ff,force_stereo);
    skip_video=gba_phase_skip(phase_lock,frames,skip_video,&probe_count,&probe_frame);
    gba_phase_run(NULL,0,skip_video);
}

static _Alignas(uint32_t) u16 pic[160*240];
static void make(unsigned scroll,unsigned phase){
 /* Rows 0-39 are a still HUD; the playfield below scrolls. */
 for(unsigned y=0;y<160;y++)for(unsigned x=0;x<240;x++)pic[y*240+x]=(u16)((x+(y<40?0:scroll))*3+y*7);
 /* Classic NES style: every third row comes from another source line. */
 if(phase)for(unsigned y=1;y<160;y+=3)for(unsigned x=0;x<240;x++)pic[y*240+x]^=0x1234;
}
/* One emulated frame: the main-loop decision, then the video callback. */
static unsigned shown,rendered,shown_phase[2];
static void frame(unsigned scroll,int alternating,bool late){
 skip_video=late;
prepare();
 bool video=!skip_video || probe_frame;
 if(video){make(scroll,alternating?frames&1:0);gba_phase_video(pic,240,160,480);rendered++;
  if(!probe_frame){shown++;shown_phase[frames&1]++;}}
 frames++;
}
/* An optional private fixture supplies aligned raw RGB565 windows from gpSP
 * and mGBA. Require every pixel to match, then check the actual scene locks
 * and presents one phase in 60-picture stereo. */
static int replay(const char *cart, const char *reference)
{
    FILE *gpsp=fopen(cart,"rb"), *mgba=fopen(reference,"rb");
    if(!gpsp || !mgba) {
        if(gpsp)fclose(gpsp);
        if(mgba)fclose(mgba);
        fprintf(stderr,"Could not open both RGB565 captures\n");
        return 1;
    }
    u16 expected[240*160];
    int result=1;
    stereo_mode=60;
    for(;;frames++) {
        size_t a=fread(pic,1,sizeof(pic),gpsp), b=fread(expected,1,sizeof(expected),mgba);
        if(!a && !b && feof(gpsp) && feof(mgba)) {
            result=frames>=32?0:1;
            break;
        }
        if(a!=sizeof(pic) || b!=sizeof(expected) || memcmp(pic,expected,sizeof(pic))) {
            fprintf(stderr,"RGB565 frame %u differs from mGBA\n",frames);
            break;
        }
        skip_video=false;
        prepare();
        if(!skip_video || probe_frame)gba_phase_video(pic,240,160,480);
        if(frames>=28 && (!phase_lock || skip_video!=(bool)(frames&1))) {
            fprintf(stderr,"Stereo displays the wrong phase at frame %u\n",frames);
            break;
        }
    }
    fclose(gpsp);
    fclose(mgba);
    if(!result)printf("%u pictures match mGBA exactly and settle on one stereo phase\n",frames);
    return result;
}

int main(int argc,char **argv){
 if(argc==3)return replay(argv[1],argv[2]);
 if(argc!=1)return 2;
 /* Static and scrolling pictures without alternation never lock. */
 for(unsigned f=0;f<200;f++)frame(0,0,false);
 for(unsigned f=0;f<200;f++)frame(f,0,false);
 assert(!lock_hold && shown==400);
 /* Alternation locks after four alternating checks (six frames). */
 unsigned start=frames;
 while(!lock_hold)frame(0,1,false);
 assert(frames-start==6);
 /* Locked: only one parity is shown, the other runs without video except
    a probe every 16 frames; late frames (skips) never show the other phase. */
 shown=rendered=shown_phase[0]=shown_phase[1]=0;
 for(unsigned f=0;f<320;f++)frame(0,1,f%7==3);
 assert(shown_phase[1]==0 && shown_phase[0]>130 && rendered-shown>=25 && rendered-shown<=40 && lock_hold==20);
 /* A still HUD over a scrolling playfield keeps the lock. */
 for(unsigned f=0;f<400;f++){frame(f,1,false);}
 assert(lock_hold==20);
 /* Alternation stops: unlock about 20 probes later, then every frame shows. */
 unsigned stop=frames;
 while(lock_hold)frame(0,0,false);
 assert(frames-stop>250 && frames-stop<700);
 /* Locked, then a non-alternating picture whose HUD changes every 10 frames
    (shown frames vs a stale probe would look alternating): still unlocks. */
 while(!lock_hold)frame(0,1,false);
 stop=frames;
 while(lock_hold){make(0,0);for(unsigned x=0;x<240;x++)pic[4*240+x]=(u16)(frames/10);
  skip_video=false;prepare();
  if(!skip_video||probe_frame){gba_phase_video(pic,240,160,480);}
  frames++;assert(frames-stop<700);}
 shown=0;for(unsigned f=0;f<60;f++)frame(0,0,false);
 assert(shown==60);
 /* Heavy game with frameskip (about half the frames drawn) and a row that
    changes every 8 frames (blinking light): never locks. */
 lock_hold=0;
 for(unsigned f=0;f<2000;f++){
  skip_video=(f*7919u>>3)%9<4;
prepare();
  if(!skip_video){make(0,0);for(unsigned x=0;x<240;x++)pic[12*240+x]=(u16)(frames/8);gba_phase_video(pic,240,160,480);}
  frames++;assert(!lock_hold);}
 /* Locked, then a 16-frame palette cycle without alternation: unlocks. */
 while(!lock_hold)frame(0,1,false);
 stop=frames;
 while(lock_hold){skip_video=false;
prepare();
  if(!skip_video||probe_frame){make(0,0);for(unsigned x=0;x<240;x++)pic[12*240+x]=(u16)((frames/8)&1);gba_phase_video(pic,240,160,480);}
  frames++;assert(frames-stop<700);}
 /* Classic NES Excitebike's race (Old 3DS, 2D flicker): the whole
    picture scrolls, and the only steadily alternating row is the status row,
    which also holds the race timer that changes every frame. Whole-row hashes
    never matched two frames back there, so the race never locked. */
 lock_hold=0;stereo_mode=0;blend=false;
 for(unsigned f=0;f<60;f++)frame(f*2,0,false);
 assert(!lock_hold);
 for(unsigned f=0;f<900;f++){
  if(f==20)shown_phase[0]=shown_phase[1]=0;
  skip_video=f%7==3;
prepare();
  if(!skip_video||probe_frame){
   for(unsigned y=0;y<160;y++)for(unsigned x=0;x<240;x++)pic[y*240+x]=(u16)((x+frames*2)*3+y*7);
   for(unsigned y=136;y<160;y++)for(unsigned x=0;x<240;x++){
    pic[y*240+x]=(u16)(x*5+y*11);
    if(y==148&&(frames&1))pic[y*240+x]^=0x0421;              /* the alternating status row */
    if(x>=208)pic[y*240+x]=(u16)(frames*13+x);}              /* the timer, new every frame */
   gba_phase_video(pic,240,160,480);
   if(!probe_frame)shown_phase[frames&1]++;}
  frames++;
  if(f>=20)assert(lock_hold);}
 /* Locked: only one phase reaches the screen for the whole race. */
 assert(shown_phase[1]==0 && shown_phase[0]>350);
 /* Kirby & The Amazing Mirror's animated game-select menu: one small piece of
    a row matches two frames back three checks in a row, then moves on. That
    is chance, not alternation: it must not lock (it did with pieces and the
    three-check entry). */
 lock_hold=0;
 for(unsigned f=0;f<1200;f++){
  skip_video=false;
prepare();
  if(!skip_video||probe_frame){
   unsigned run=f/6,k=f%6;                                   /* A B A B A, then new art */
   for(unsigned y=0;y<160;y++)for(unsigned x=0;x<240;x++)pic[y*240+x]=(u16)(x*3+y*7);
   for(unsigned x=60;x<120;x++)pic[76*240+x]=(u16)(run*977+(k==5?k*31:(k&1)?13:0)+x);
   gba_phase_video(pic,240,160,480);}
  frames++;
  assert(!lock_hold);}
 /* Fast stereo locks too, and renders both eyes in unshown probes. */
 stereo_mode=60;
 while(!lock_hold)frame(0,1,false);
 shown_phase[0]=shown_phase[1]=0;
 unsigned stereo_probes=0;
 for(unsigned f=0;f<320;f++){
  frame(0,1,false);
  if(probe_frame){assert(paired && skip_video);stereo_probes++;}
 }
 assert(lock_hold==20 && stereo_probes==40);
 assert(shown_phase[0]==160 && shown_phase[1]==0);

 /* A 60-to-30 demotion must preserve the already visible phase. */
 stereo_mode=30;
 shown_phase[0]=shown_phase[1]=0;
 for(unsigned f=0;f<60;f++){
  frame(0,1,false);
  assert(!probe_frame && paired==!skip_video);
 }
 assert(shown_phase[0]==30 && shown_phase[1]==0);

 /* Mixing, fast-forward and forced stereo bypass the phase filter. */
 stereo_mode=60;
 blend=true;shown=0;for(unsigned f=0;f<20;f++)frame(0,0,false);assert(shown==20);
 blend=false;ff=true;shown=0;for(unsigned f=0;f<20;f++)frame(0,0,false);assert(shown==20);
 ff=false;force_stereo=true;shown=0;for(unsigned f=0;f<20;f++)frame(0,0,false);assert(shown==20);
 puts("GBA phase lock preserves the same displayed phase in mono and stereo");
 return 0;
}
