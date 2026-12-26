/* The Settings host harness supplies the real PlayStation config, HID and input callback.
 * Each invocation starts from disk. The other systems run a one-frame libretro test game. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "cd_backends.h"
#include "cd_model.h"
#include "retro_host.h"
#include "app_input.h"
#include "bb_settings.h"

const bb_system_t *bb_system_by_id(const char *id)
{
 static const bb_system_t gba={.controls=true,.control_shoulders=true,.fast_forward=true,.rewind=true,.rewind_old_off=true};
 static const bb_system_t retro={.controls=true,.fast_forward=true,.rewind=true};
 static const bb_system_t extended={0};
 if(!strcmp(id,"ps1"))return &extended;
 return !strcmp(id,"gba")?&gba:&retro;
}

static const cd_services svc={.profile_set=bb_profile_set,.profile_clear=bb_profile_clear,
 .controls_row_shown=bb_controls_row_shown,
 .controls_warning=bb_controls_warning,.speed_change=bb_controls_speed_change,
 .hotkey_get=bb_settings_hotkey_get,.hotkey_name=input_hotkey_combo_name};

static void set_pair(bb_controls *c,unsigned row,int pair,int speed)
{
 if(row<3)c->profile.value[BB_CONTROL_PAUSE+row]=pair;
 else input_hotkey_set(row-3,speed);
}

/* Exercise each ordered pair through the overlay with the real shared config.
 * L+R is profile choice 5 and speed choice 31. The next free pair is
 * Start+Select for the profile or L+ZL for the shared speed shortcuts. */
void controls_hotkeys(const char *system)
{
 bb_controls c;control_view_t v;
 uint32_t keys[BB_CONTROL_BUTTONS];
 for(unsigned i=0;i<BB_CONTROL_BUTTONS;i++)keys[i]=1u<<i;
 bool gba=!strcmp(system,"gba");
 bb_controls_open(&c,system,NULL,BB_OLD,keys,gba);
 assert(c.speed_ff_row && c.speed_rewind_row==!gba);
 bb_controls_open(&c,system,NULL,BB_NEW,keys,gba);
 bb_cd_svc=&svc;
 cd_view_retro(&v,&c);
 input_hotkey_set(0,39);input_hotkey_set(1,35);
 cv_hotkey_t rows[CV_HK_COUNT];
 v.ops->hotkeys(&v,rows);
 assert(!strcmp(rows[CV_HK_FAST_FORWARD].combo,"SELECT+R"));
 assert(!strcmp(rows[CV_HK_REWIND].combo,"SELECT+L"));
 c.profile.value[4]=21;c.profile.value[5]=22;
 uint32_t pad[16],a,b,out;
 for(int pass=0;pass<2;pass++) {
  bb_controls_map(&c,pad,&a,&b);
  for(int i=0;i<2;i++) {
   uint32_t pair=input_hotkey_mask(i);
   for(int frame=0;frame<9;frame++) {
    assert(!bb_controls_actions(&c,pair,frame?0:pair,&out));
    assert(out==pair);
   }
   assert(!bb_controls_actions(&c,0,0,&out));
  }
  c.profile.value[4]=c.profile.value[5]=15;
 }
 for(unsigned held=0;held<5;held++)for(unsigned moving=0;moving<5;moving++) {
  if(held==moving)continue;
  for(unsigned i=0;i<5;i++)set_pair(&c,i,0,0);
  set_pair(&c,held,5,31);
  set_pair(&c,moving,4,30);
  assert(v.ops->hotkey_step(&v,moving,1));
  cv_hotkey_t hk[CV_HK_COUNT];v.ops->hotkeys(&v,hk);
  for(unsigned i=0;i<5;i++)assert(hk[i].present && !hk[i].warning);
  assert(moving<3?c.profile.value[BB_CONTROL_PAUSE+moving]==6:input_hotkey_get(moving-3)==32);
  assert(held<3?c.profile.value[BB_CONTROL_PAUSE+held]==5:input_hotkey_get(held-3)==31);
 }
 for(unsigned i=0;i<3;i++)assert(bb_profile_set(&c.profile,BB_CONTROL_PAUSE+i,i==0?2:i+4));
 input_hotkey_set(0,5);input_hotkey_set(1,7);
 /* A legacy single Y counts as a physical binding. Reset restores X,
  * while the two-button Quick and speed combinations survive. */
 assert(cv_apply(&v,CV_A,RETRO_DEVICE_ID_JOYPAD_B) && v.ops->reset_all(&v));
 bb_controls_open(&c,system,NULL,BB_NEW,keys,gba);
 assert(c.profile.value[0]==1 && c.profile.value[BB_CONTROL_PAUSE]==1);
 assert(c.profile.value[BB_CONTROL_SAVE]==5 && c.profile.value[BB_CONTROL_LOAD]==6);
 assert(input_hotkey_get(0)==5 && input_hotkey_get(1)==7);
 /* Round trip the real picker through the legacy A / Turbo A disk codes. */
 for(int turbo=0;turbo<2;turbo++) {
  cd_model m;
  cd_open(&m,&v);
  cd_step(&m,&(cd_input){.kind=CD_IN_A});
  assert(m.mode==CD_PICKED && m.picker.checked==0 && m.turbo==turbo);
  cd_step(&m,&(cd_input){.kind=CD_IN_Y});
  cd_step(&m,&(cd_input){.kind=CD_IN_A});
  assert(m.mode==CD_REST && !m.notice);
  bb_controls_open(&c,system,NULL,BB_NEW,keys,gba);
  assert(c.profile.value[CV_A]==(turbo?1:11));
 }
}

static void edit(control_view_t *view,bool reset)
{
 cd_model m;
 cd_open(&m,view);
 if(reset) {
  assert(cd_step(&m,&(cd_input){.kind=CD_IN_Y})==CD_OUT_ASK_RESET);
  assert(cd_reset(&m));
 } else {
  assert(cd_step(&m,&(cd_input){.kind=CD_IN_A})==CD_OUT_REDRAW);
  assert(m.mode==CD_PICKED && m.picked==CV_A);
  assert(cd_step(&m,&(cd_input){.kind=CD_IN_DOWN})==CD_OUT_REDRAW);
  assert(cd_step(&m,&(cd_input){.kind=CD_IN_A})==CD_OUT_REDRAW);
 }
 assert(m.mode==CD_REST && !m.notice);
 assert(cd_step(&m,&(cd_input){.kind=CD_IN_B})==CD_OUT_CLOSE);
}

void controls_game_ps1(const bb_controls_diagram_request *r,bool reset)
{
 assert(r->backend==CD_BACKEND_PS1);
 bb_cd_svc=r->services;
 cd_prepare_hotkeys(r);
 control_view_t view;
 cd_view_ps1(&view,r->new_model,r->caps);
 view.ctx=r->controls;
 if(reset) {
  input_hotkey_set(0,30);input_hotkey_set(1,31);
  assert(view.ops->hotkey_step(&view,CV_HK_FAST_FORWARD,1) && input_hotkey_get(0)==32);
  assert(view.ops->hotkey_step(&view,CV_HK_REWIND,1) && input_hotkey_get(1)==33);
 }
 edit(&view,reset);
 if(!reset) {
  assert(view.ops->assign(&view,CV_Y,CV_TURBO+RETRO_DEVICE_ID_JOYPAD_X));
  assert(view.ops->assign(&view,CV_L,CV_SAVE) && view.ops->assign(&view,CV_R,CV_LOAD));
 }
 if(reset)assert(input_hotkey_get(0)==32 && input_hotkey_get(1)==33);
}

static retro_input_state_t read_pad;
static unsigned received;
static void set_input(retro_input_state_t cb){read_pad=cb;}
static void run(void){received=read_pad(0,RETRO_DEVICE_JOYPAD,0,RETRO_DEVICE_ID_JOYPAD_MASK);}
static void set_env(retro_environment_t cb){(void)cb;}
static void set_video(retro_video_refresh_t cb){(void)cb;}
static void set_sample(retro_audio_sample_t cb){(void)cb;}
static void set_batch(retro_audio_sample_batch_t cb){(void)cb;}
static void set_poll(retro_input_poll_t cb){(void)cb;}
static void nothing(void){}
static bool load(const struct retro_game_info *game){return game->path!=NULL;}
static uint64_t ticks(void){return 0;}
static void av(struct retro_system_av_info *info){info->timing=(struct retro_system_timing){60,32768};}
static bool video(const void *p,unsigned w,unsigned h,size_t pitch,enum retro_pixel_format f){return true;}

static void play(const char *system,bool mapped)
{
 static const bb_retro_core core={
  .set_environment=set_env,.set_video_refresh=set_video,.set_audio_sample=set_sample,
  .set_audio_sample_batch=set_batch,.set_input_poll=set_poll,.set_input_state=set_input,
  .init=nothing,.deinit=nothing,.load_game=load,.unload_game=nothing,.get_system_av_info=av,.run=run};
 bb_retro_host host;
 bb_retro_desc desc={.core=&core,.max_width=1,.max_height=1};
 bb_retro_services services={.ticks=ticks,.ticks_per_second=1000,.video=video};
 bb_controls controls;
 uint32_t keys[BB_CONTROL_BUTTONS],held;
 for(unsigned i=0;i<BB_CONTROL_BUTTONS;i++)keys[i]=1u<<i;
 bb_controls_open(&controls,system,"Probe",BB_NEW,keys,!strcmp(system,"gba"));
 bb_controls_map(&controls,desc.keys,&desc.turbo_a_key,&desc.turbo_b_key);
 assert(bb_retro_open(&host,&desc,&services,&(struct retro_game_info){.path="Probe"}));
 assert(!bb_controls_actions(&controls,keys[0],keys[0],&held));
 received=0;
 assert(bb_retro_step(&host,held));
 assert(received==(1u<<(mapped?RETRO_DEVICE_ID_JOYPAD_B:RETRO_DEVICE_ID_JOYPAD_A)));
 assert(bb_controls_actions(&controls,keys[2],keys[2],&held)==1 && !held);
 bb_retro_close(&host);
}

void controls_game_retro(const char *target,bool reset,bool check_only)
{
 static const char *systems[]={"gba","gb","nes"};
 for(unsigned i=0;i<3;i++) {
  bool selected=!strcmp(target,systems[i]);
  if(selected && !check_only) {
   bb_controls controls;
   uint32_t keys[BB_CONTROL_BUTTONS]={0};
   bb_controls_open(&controls,systems[i],NULL,BB_NEW,keys,i==0);
   bb_cd_svc=&svc;
   control_view_t view;
   cd_view_retro(&view,&controls);
   edit(&view,reset);
  }
  play(systems[i],selected && !reset);
 }
}
