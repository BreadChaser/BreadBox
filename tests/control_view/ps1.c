/* The PlayStation backend of the Controls view, over stand-ins for the PS1 input and config calls: which saved key
 * each button writes, what the picker offers, the Old-model rows, Inherit only in a game. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "cd_backends.h"
#include "cd_picture_tap.h"
#include "controls_diagram_overlay.h"
#include "ui_style.h"
#include "cd_mini.inc"
#include "app_input.h"
#include <libretro.h>

static bool g_new3ds;
static bool in_game,caps_ff=true,caps_rw=true;
static int stick;
int input_stick_binding(void){return stick;}
static int maps[INPUT_REMAP_N]={RETRO_DEVICE_ID_JOYPAD_A,RETRO_DEVICE_ID_JOYPAD_B,RETRO_DEVICE_ID_JOYPAD_X,RETRO_DEVICE_ID_JOYPAD_Y,
 RETRO_DEVICE_ID_JOYPAD_L,RETRO_DEVICE_ID_JOYPAD_R,RETRO_DEVICE_ID_JOYPAD_L2,RETRO_DEVICE_ID_JOYPAD_R2,RETRO_DEVICE_ID_JOYPAD_START,
 RETRO_DEVICE_ID_JOYPAD_SELECT,INPUT_BIND_PRESET,INPUT_BIND_PRESET,INPUT_BIND_PRESET,INPUT_BIND_PRESET,INPUT_BIND_PRESET,INPUT_BIND_PRESET};
static const char *const names[INPUT_REMAP_N]={"A","B","X","Y","L","R","ZL","ZR","START","SELECT","TOUCH_L2","TOUCH_R2","TOUCH_L3","TOUCH_R3","TOUCH_X1","TOUCH_X2"};
static char changed[32];static int saves,clears,resets;
int input_map_get(int i){return maps[i]==INPUT_BIND_PRESET?RETRO_DEVICE_ID_JOYPAD_L2:maps[i];}
void config_user_changed(const char *key){snprintf(changed,sizeof(changed),"%s",key);}
bool config_in_game(void){return in_game;}
void ps1_settings_controls_reset(void){resets++;}
static int shared[2]={39,35};
static int hk_get(int s){return shared[s];}
static void hk_cycle(int s,int d){shared[s]+=d;}
static const char *hk_name(int c){return c?"Select+R":"off";}
static const char *warning(const bb_controls *c,unsigned row){(void)c;(void)row;return NULL;}
static bool step(bb_controls *c,unsigned row,int dir){(void)c;if(row>=BB_CONTROL_ROWS)hk_cycle(row-BB_CONTROL_ROWS,dir);return true;}
static bool save_row(bb_profile *p,unsigned row,int value){p->value[row]=value;return true;}
static bool deny;
static bool commit(unsigned slots,const int *actions,unsigned singles,control_transaction stage)
{
 (void)stage;(void)singles;
 if(deny)return false;
 for(unsigned i=0;i<CONTROL_SINGLES;i++)if(slots&(1u<<i)) {
  int id=actions[i];
  if(id==CV_DEFAULT){clears++;id=i==CONTROL_STICK?0:INPUT_BIND_PRESET;}
  if(i==CONTROL_STICK){stick=id;config_user_changed("touch_stick");}
  else {maps[i]=id;if(!in_game)snprintf(changed,sizeof changed,"map_%s",names[i]);}
 }
 if(slots==(1u<<CONTROL_SINGLES)-1)resets++;
 saves++;
 return true;
}
static const cd_services svc={.map_commit=commit,.profile_set=save_row,.speed_change=step,.controls_warning=warning,.hotkey_get=hk_get,.hotkey_name=hk_name,
 .map_get=input_map_get,
  .stick_binding=input_stick_binding,.in_game=config_in_game};
static control_view_t v;
static bb_controls profile;
static void reopen(void){profile.speed_ff_row=caps_ff;profile.speed_rewind_row=g_new3ds && caps_rw;cd_view_ps1(&v,g_new3ds,(caps_ff?CD_CAP_FAST_FORWARD:0)|(caps_rw?CD_CAP_REWIND:0));v.ctx=&profile;}

/* A 0.9.5 touch slot stores code 19. Route a tap through the actual LCD
 * geometry and picker, then turn Turbo off without moving the cursor. */
static void legacy_touch_picker(void)
{
 maps[12]=INPUT_TURBO_A;
 cd_model m;
 cd_open(&m,&v);
 miniature mini;
 mini_build(&mini,&m,cd_picture(&v),(cd_panel_style){.panel=r15_play_panel_layout});
 unsigned i=0;
 while(i<m.layout->n && m.layout->t[i].id!=CV_TOUCH2)i++;
 assert(i<m.layout->n);
 const cd_target_t *slot=&m.layout->t[i];
 assert(cd_step(&m,&(cd_input){CD_IN_TAP,slot->x,slot->y})==CD_OUT_REDRAW);
 assert(m.mode==CD_PICKED && m.picked==CV_TOUCH2 && m.turbo);
 cv_action_t choice;
 assert(m.picker.checked==m.picker.focus && cv_at(&v,CV_TOUCH2,m.picker.checked,&choice));
 assert(choice.id==RETRO_DEVICE_ID_JOYPAD_A && !strcmp(choice.label,"Circle"));
 assert(cd_step(&m,&(cd_input){.kind=CD_IN_Y})==CD_OUT_REDRAW && !m.turbo);
 assert(maps[12]==INPUT_TURBO_A);
 assert(cd_step(&m,&(cd_input){.kind=CD_IN_A})==CD_OUT_REDRAW && m.mode==CD_REST);
 assert(maps[12]==RETRO_DEVICE_ID_JOYPAD_A);
}

int main(void)
{
 cv_action_t a;bb_cd_svc=&svc;
 for(int i=BB_CONTROL_PAUSE;i<BB_CONTROL_TOUCH;i++)profile.schema[i].nvalues=7;
 for(int model=0;model<2;model++) {
  g_new3ds=model;reopen();
  uint32_t m=v.ops->buttons(&v);
  assert(!!(m&1u<<CV_ZL)==model && !!(m&1u<<CV_ZR)==model && !!(m&1u<<CV_CSTICK)==model && m&1u<<CV_L);
  assert(v.ops->fixed(&v,CV_DPAD)==CV_FIXED_DIRECTIONS && v.ops->fixed(&v,CV_CPAD)==CV_FIXED_LEFT_STICK);
  assert(v.ops->fixed(&v,CV_CSTICK)==CV_FIXED_RIGHT_STICK && v.ops->fixed(&v,CV_A)==CV_FIXED_NONE);
  assert(!(m&1u<<CV_UP));                                                   /* the D-pad is fixed: no directions sheet */
 }
 g_new3ds=true;reopen();
 assert(v.ops->assigned(&v,CV_A,&a) && a.sym==CV_SYM_CIRCLE && !strcmp(a.label,"Circle"));
 assert(v.ops->assigned(&v,CV_B,&a) && a.sym==CV_SYM_CROSS);
 assert(v.ops->assigned(&v,CV_X,&a) && a.sym==CV_SYM_TRIANGLE && v.ops->assigned(&v,CV_Y,&a) && a.sym==CV_SYM_SQUARE);
 assert(v.ops->assigned(&v,CV_L,&a) && a.sym==CV_SYM_WORD && !strcmp(a.label,"L1"));
 assert(v.ops->assigned(&v,CV_START,&a) && a.sym==CV_SYM_START);
 assert(!strcmp(v.ops->scope(&v),"All games"));

 for(int b=CV_A;b<=CV_SELECT;b++) {
  assert(cv_count(&v,b)==24);
  bool seen[84]={0};
  for(unsigned j=0;j<24;j++){
   assert(cv_at(&v,b,j,&a));
   if(j>=22){assert(a.id==(j==22?CV_NONE:CV_DEFAULT));continue;}
   assert((unsigned)a.id<84 && !seen[a.id]);seen[a.id]=true;
  }
  for(int id=0;id<16;id++)assert(seen[id] && !seen[CV_TURBO+id]);
 }
 cv_swap_t swap;
 assert(cv_preview(&v,CV_X,3,&swap) && swap.other==CV_START && swap.receives.id==9);
 g_new3ds=false;reopen();assert(cv_count(&v,CV_A)==23 && !cv_count(&v,CV_ZL));
 g_new3ds=true;caps_ff=false;reopen();assert(cv_count(&v,CV_A)==22);caps_ff=true;reopen();
 assert(!cv_count(&v,CV_DPAD));

 /* a remap writes the saved key the list wrote (map_<name>), marks it user-changed outside a game, and saves */
 assert(v.ops->assign(&v,CV_X,RETRO_DEVICE_ID_JOYPAD_B) && maps[2]==RETRO_DEVICE_ID_JOYPAD_B);
 assert(saves==1 && maps[1]==RETRO_DEVICE_ID_JOYPAD_X);
 deny=true;
 assert(!cv_apply(&v,CV_X,3) && maps[2]==0 && maps[8]==3);
 deny=false;
 changed[0]=0;in_game=true;assert(v.ops->assign(&v,CV_Y,RETRO_DEVICE_ID_JOYPAD_A) && !changed[0] && saves==2);
 assert(!strcmp(v.ops->scope(&v),"This game"));
 assert(v.ops->assign(&v,CV_Y,-1) && !v.ops->assigned(&v,CV_Y,&a));         /* -1 does nothing: shown unassigned */
 assert(!v.ops->assign(&v,CV_DPAD,1) && !v.ops->assign(&v,CV_CSTICK,1));

 /* Inherit: a game's choice only, as the list; reset is the one PlayStation reset */
 assert(cv_apply(&v,CV_X,CV_DEFAULT) && clears==1);
 in_game=false;assert(!v.ops->can_inherit(&v) && clears==1);
 assert(v.ops->reset_all(&v) && resets==1);

 /* hotkeys: the same five rows; rewind needs the New model */
 cv_hotkey_t hk[CV_HK_COUNT];
 v.ops->hotkeys(&v,hk);
 assert(hk[CV_HK_PAUSE].present && hk[CV_HK_QUICK_SAVE].present && hk[CV_HK_QUICK_LOAD].present && hk[CV_HK_FAST_FORWARD].present && hk[CV_HK_REWIND].present);
 assert(!strcmp(hk[CV_HK_FAST_FORWARD].combo,"Select+R"));
 g_new3ds=false;reopen();v.ops->hotkeys(&v,hk);assert(!hk[CV_HK_REWIND].present);
 assert(v.ops->hotkey_step(&v,CV_HK_FAST_FORWARD,1) && shared[0]==40 && v.ops->hotkey_step(&v,CV_HK_PAUSE,1));
 /* touch slots: the New has the last four (side 2 only with rewind), the Old all six and the right stick */
  for(int model=0;model<2;model++) {
  g_new3ds=model;reopen();
  uint32_t m=v.ops->buttons(&v);
  for(unsigned t=0;t<CV_TOUCH_COUNT;t++)assert(!!(m&1u<<(CV_TOUCH0+t))==(model?t>=2:t<=4));
  assert(!!(m&1u<<CV_TOUCH_STICK)==!model);
 }
 g_new3ds=true;caps_rw=false;reopen();assert(!(v.ops->buttons(&v)&1u<<CV_TOUCH5));caps_rw=true;reopen();
 caps_ff=false;reopen();assert(!(v.ops->buttons(&v)&1u<<CV_TOUCH4));caps_ff=true;reopen();
 /* a touch slot leads with Recommended and Hide; Recommended is stored as the preset, not as what it resolves to */
 {cv_action_t t0[8];unsigned n=v.ops->choices(&v,CV_TOUCH2,t0,8,0);
  assert(n==8 && t0[0].id==INPUT_BIND_PRESET && !strcmp(t0[0].label,"Recommended") && t0[1].id==-1 && !strcmp(t0[1].label,"Hide"));
  cv_action_t rest[24];unsigned r2=v.ops->choices(&v,CV_TOUCH2,rest,24,8);
  assert(r2>=10);for(unsigned i=0;i<r2;i++)assert(rest[i].id!=-1 && rest[i].id!=INPUT_BIND_PRESET);}
 changed[0]=0;saves=0;
 assert(v.ops->assign(&v,CV_TOUCH2,INPUT_BIND_PRESET) && maps[12]==INPUT_BIND_PRESET && !strcmp(changed,"map_TOUCH_L3") && saves==1);
 assert(v.ops->assign(&v,CV_TOUCH2,-1) && maps[12]==-1 && !v.ops->assigned(&v,CV_TOUCH2,&a));
 assert(v.ops->assign(&v,CV_TOUCH3,RETRO_DEVICE_ID_JOYPAD_L2) && v.ops->assigned(&v,CV_TOUCH3,&a) && a.id==RETRO_DEVICE_ID_JOYPAD_L2);
 /* the Old's right stick: Right stick or Hide, saved as touch_stick */
 g_new3ds=false;reopen();changed[0]=0;
 {cv_action_t st[4];assert(v.ops->choices(&v,CV_TOUCH_STICK,st,4,0)==3 && st[0].id==1 && st[1].id==0);}
 assert(v.ops->assign(&v,CV_TOUCH_STICK,1) && stick==1 && !strcmp(changed,"touch_stick") && v.ops->assigned(&v,CV_TOUCH_STICK,&a));
 assert(v.ops->assign(&v,CV_TOUCH_STICK,0) && !v.ops->assigned(&v,CV_TOUCH_STICK,&a));
 in_game=true;clears=0;assert(v.ops->can_inherit(&v) && cv_apply(&v,CV_TOUCH_STICK,CV_DEFAULT) && clears==1);
 assert(cv_apply(&v,CV_TOUCH0,CV_DEFAULT) && clears==2);in_game=false;assert(!v.ops->can_inherit(&v));
 assert(cv_apply(&v,CV_TOUCH0,9) && cv_apply(&v,CV_TOUCH_STICK,1));
 assert(!cv_apply(&v,CV_TOUCH0,CV_SAVE) && !cv_apply(&v,CV_TOUCH0,CV_LOAD));
 assert(v.ops->reset_all(&v) && maps[10]==INPUT_BIND_PRESET && !stick);
 assert(cv_apply(&v,CV_TOUCH2,CV_TURBO+8) && maps[12]==INPUT_TURBO_A);
 reopen();
 assert(v.ops->assigned(&v,CV_TOUCH2,&a) && a.id==CV_TURBO+8 && a.sym==CV_SYM_CIRCLE);
 assert(cv_apply(&v,CV_TOUCH2,CV_TURBO) && maps[12]==INPUT_TURBO_B);
 assert(v.ops->assigned(&v,CV_TOUCH2,&a) && a.id==CV_TURBO && a.sym==CV_SYM_CROSS);
 assert(!cv_apply(&v,CV_TOUCH2,CV_TURBO+9) && !cv_apply(&v,CV_TOUCH_STICK,CV_TURBO));
 legacy_touch_picker();
 puts("control_view ps1: ok");
 return 0;
}
