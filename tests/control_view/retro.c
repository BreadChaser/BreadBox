/* The Controls view over the shared profile model, on the real profile files: saved keys and values are unchanged,
 * remap, turbo, directions, hotkeys, Old-model rows, and reset per scope (game inherits, system returns to default). */
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <libretro.h>
#include "control_runtime.h"
#include "cd_backends.h"

/* the app's shared pairs, as Settings > Customize keeps them */
uint32_t bb_button_time;
static int shared[2]={39,35};
static int hk_get(int slot){return shared[slot];}
static const char *hk_name(int combo){return combo?"Select+R":"off";}
static const cd_services svc={.profile_set=bb_profile_set,.profile_clear=bb_profile_clear,
 .controls_warning=bb_controls_warning,.controls_row_shown=bb_controls_row_shown,
 .hotkey_get=hk_get,.hotkey_name=hk_name};

static char *slurp(const char *path)
{
 FILE *f=fopen(path,"rb");assert(f);
 static char text[4096];size_t n=fread(text,1,sizeof(text)-1,f);text[n]=0;fclose(f);return text;
}
static const uint32_t keys[14]={1,2,4,8,16,32,64,128,256,512,1024,2048,4096,8192};
static bool open_view(control_view_t *v,bb_controls *c,const char *key,unsigned model)
{
 bb_controls_open(c,"gba",key,model,keys,true);
 cd_view_retro(v,c);
 return v->new_model==(model==BB_NEW);
}
static int action_id(const control_view_t *v,cv_button_t b)
{
 cv_action_t a;return v->ops->assigned(v,b,&a)?cd_compact(a.id):0;
}

static bool set_target(const control_view_t *v,cv_button_t b,int target)
{
 return v->ops->assign(v,b,cd_expand(target));
}

/* Each source through both sample orders. A complete speed pair is still
 * physical when it reaches the speed engine. All other keys are independent. */
static void physical_rows(const bb_controls *base,bool early)
{
 bb_controls c=*base;
 uint32_t pad[16],a,b,h;
 memset(c.profile.value,0,sizeof(c.profile.value));
 for(unsigned i=0;i<BB_CONTROL_ROWS;i++) {
  if(i>=10 && i<BB_CONTROL_TOUCH)continue;
  uint32_t key=i<10?keys[i]:bb_touch_bit(i-BB_CONTROL_TOUCH);
  for(int v=0;v<=CV_RETRO_REWIND;v++) {
   if(!bb_controls_target_available(&c,v))continue;
   c.profile.value[i]=v;
   bb_controls_map(&c,pad,&a,&b);
   int id=cd_expand(v);
   for(unsigned frame=0;frame<7;frame++) {
    uint32_t down=frame?0:key;
    bb_button_time=frame==0?0:frame==1?499:frame+498;
    h=early?control_early_sample(&c,key,down):key;
    unsigned action=bb_controls_actions(&c,h,down,&h);
    unsigned expected=id==CV_PAUSE && !frame?1:id==CV_SAVE && frame==2?2:id==CV_LOAD && frame==2?4:0;
    assert(action==expected);
    assert(control_mapped_speed.toggle==(id==CV_FF && !frame));
    assert(control_mapped_speed.hold==(id==CV_FF_HOLD));
    assert(control_mapped_speed.rewind==(id==CV_REWIND));
    for(int j=0;j<16;j++) {
     bool press=(h&pad[j])!=0;
     if(frame%6<3)press|=!!(h&(j==8?a:j==0?b:0));
     assert(press==(id==j || (id==CV_TURBO+j && frame%6<3)));
    }
   }
  }
  c.profile.value[i]=0;
 }
 c.profile.value[CV_X]=5;
 c.profile.value[CV_START]=CV_RETRO_PAUSE;
 c.profile.value[CV_L]=7;c.profile.value[CV_R]=8;
 bb_controls_map(&c,pad,&a,&b);
 uint32_t both=keys[CV_X]|keys[CV_L]|keys[CV_R];
 assert(!bb_controls_actions(&c,both,both,&h));
 assert((pad[3]&h)==keys[CV_X] && (pad[4]&h) && (pad[5]&h));
 assert(bb_controls_actions(&c,keys[CV_START],keys[CV_START],&h)==1 && !h);
 c.profile.value[CV_START]=0;
 bb_controls_map(&c,pad,&a,&b);
 assert(!bb_controls_actions(&c,keys[CV_START],keys[CV_START],&h));
}

static void check_actions(const char *sys,bool shoulders)
{
 bb_controls c={0};control_view_t v;
 bb_controls_open(&c,sys,NULL,BB_NEW,keys,shoulders);
 cd_view_retro(&v,&c);
 c.speed_ff_row=c.speed_rewind_row=true;
 uint32_t map[16],ta,tb;
 bb_controls_map(&c,map,&ta,&tb);assert(!control_early_needed);
 c.profile.system_values=1;
 bb_controls_map(&c,map,&ta,&tb);assert(control_early_needed);
 c.profile.system_values=0;
 c.profile.overrides=1;
 bb_controls_map(&c,map,&ta,&tb);assert(control_early_needed);
 c.profile.overrides=0;
 physical_rows(&c,shoulders);
 for(int b=CV_A;b<=CV_SELECT;b++){
  bool seen[84]={0};
  unsigned n=cv_count(&v,b);
  assert(n==(shoulders?18u:16u));
  cv_action_t a;
  for(unsigned i=0;i<n;i++){
   assert(cv_at(&v,b,i,&a) && a.label && *a.label);
   if(i==n-1){assert(a.id==CV_DEFAULT);continue;}
   if(i==n-2){assert(a.id==CV_NONE);continue;}
   assert((unsigned)a.id<84 && !seen[a.id]);seen[a.id]=true;
   assert(!cv_turbo(a.id) && strncmp(a.label,"Turbo ",6) && cd_expand(cd_compact(a.id))==a.id);
  }
  cv_swap_t preview;
  assert(seen[3] && cv_preview(&v,b,CV_TURBO+3,&preview) && seen[CV_SAVE] && seen[CV_PAUSE] && seen[CV_REWIND]);
  assert(seen[10]==shoulders && cv_preview(&v,b,CV_TURBO+11,&preview)==shoulders && !cv_at(&v,b,n,&a));
 }
 cv_swap_t swap;
 assert(cv_preview(&v,CV_X,3,&swap) && swap.other==CV_START && swap.receives.id==CV_PAUSE);
 assert(!cv_preview(&v,CV_X,CV_DISABLED,&swap) && !cv_count(&v,CV_DPAD));
 assert(!cd_compact(CV_NONE) && cd_compact(84)<0 && cd_expand(CV_RETRO_TURBO_Y+1)==CV_NONE);
 for(int t=CV_RETRO_X;t<=CV_RETRO_TURBO_Y;t++){
  assert(!bb_controls_target_available(&c,t) && cd_compact(cd_expand(t))==t);
 }
 assert(set_target(&v,CV_Y,12));
 assert(v.ops->assign(&v,CV_L,CV_SAVE) && v.ops->assign(&v,CV_R,CV_LOAD));
 bb_controls_open(&c,sys,"Pilot",BB_NEW,keys,shoulders);
 assert(action_id(&v,CV_Y)==12 && action_id(&v,CV_L)==21 && action_id(&v,CV_R)==22);
 assert(set_target(&v,CV_Y,15));
 bb_controls_open(&c,sys,"Pilot",BB_NEW,keys,shoulders);
 assert(action_id(&v,CV_Y)==15);
 uint32_t pad[16],a,b,h;
 bb_controls_map(&c,pad,&a,&b);
 for(int frame=0;frame<12;frame++){
  assert(!bb_controls_actions(&c,keys[3],frame?0:keys[3],&h));
  assert(!!(h&pad[RETRO_DEVICE_ID_JOYPAD_START])==(frame%6<3));
 }
 for(unsigned i=0;i<2;i++) {
  uint32_t key=keys[4+i];
  assert(!bb_controls_actions(&c,key,key,&h) && !h);
  bb_button_time+=499;
  assert(!bb_controls_actions(&c,key,0,&h) && !h);
  assert(!bb_controls_actions(&c,0,0,&h));
  assert(!bb_controls_actions(&c,key,key,&h));
  bb_button_time+=500;
  assert(bb_controls_actions(&c,key,0,&h)==(i?4u:2u) && !h);
  bb_button_time+=501;
  assert(!bb_controls_actions(&c,key,0,&h));
  assert(!bb_controls_actions(&c,0,0,&h));
 }
 assert(v.ops->reset_all(&v) && action_id(&v,CV_Y)==12);
 bb_controls_open(&c,sys,NULL,BB_NEW,keys,shoulders);
 assert(v.ops->reset_all(&v) && !action_id(&v,CV_Y) && action_id(&v,CV_L)!=21 && action_id(&v,CV_R)!=22);
 if(shoulders)return;
 assert(!set_target(&v,CV_A,3) && !set_target(&v,CV_B,4));
 /* Write legacy values through the raw profile store, including a game override. */
 assert(bb_profile_set(&c.profile,0,3) && bb_profile_set(&c.profile,1,4));
 assert(bb_profile_set(&c.profile,BB_CONTROL_SAVE,3));
 bb_controls_open(&c,sys,NULL,BB_NEW,keys,false);
 assert(!action_id(&v,CV_A) && !action_id(&v,CV_B));
 assert(set_target(&v,CV_Y,1));
 assert(strstr(slurp(c.profile.system_path),"a=3\n") && strstr(slurp(c.profile.system_path),"b=4\n"));
 bb_controls_open(&c,sys,"OLD",BB_NEW,keys,false);
 assert(bb_profile_set(&c.profile,2,4));
 bb_controls_open(&c,sys,"OLD",BB_NEW,keys,false);
 assert(!action_id(&v,CV_A) && !action_id(&v,CV_B) && action_id(&v,CV_X)==23);
 assert(!bb_controls_target(&c,0) && c.profile.value[BB_CONTROL_SAVE]==3);
 bb_controls_map(&c,map,&ta,&tb);
 assert(!map[RETRO_DEVICE_ID_JOYPAD_L] && !map[RETRO_DEVICE_ID_JOYPAD_R]);
 assert(set_target(&v,CV_A,2) && cv_apply(&v,CV_A,CV_DEFAULT) && !action_id(&v,CV_A));
 assert(strstr(slurp(c.profile.game_path),"x=4\n"));
 assert(set_target(&v,CV_X,0) && !strstr(slurp(c.profile.game_path),"x=4\n"));
 assert(set_target(&v,CV_B,2));
 assert(bb_controls_change(&c,1,1) && action_id(&v,CV_B)==5);
 assert(bb_controls_change(&c,1,-1) && action_id(&v,CV_B)==2);
}

static void fixture(const char *path,const char *data)
{
 FILE *f=fopen(path,"wb");assert(f && fputs(data,f)>=0 && !fclose(f));
}
/* Exercise picker IDs through the real writer, reopened profile and
 * runtime masks, including GBA's early speed pass. */
static void persisted_commands(const char *sys,bool shoulders)
{
 bb_controls c={0};
 control_view_t v;
 uint32_t pad[16],a,b,h;
 const int ids[]={CV_PAUSE,CV_FF,CV_REWIND};
 for(unsigned i=0;i<3;i++) {
  bb_controls_open(&c,sys,"Commands",BB_NEW,keys,shoulders);
  c.speed_ff_row=c.speed_rewind_row=true;
  cd_view_retro(&v,&c);
  assert(cv_apply(&v,CV_Y,ids[i]));
  bb_controls_open(&c,sys,"Commands",BB_NEW,keys,shoulders);
  c.speed_ff_row=c.speed_rewind_row=true;
  bb_controls_map(&c,pad,&a,&b);
  h=shoulders?control_early_sample(&c,keys[CV_Y],keys[CV_Y]):keys[CV_Y];
  unsigned cmd=bb_controls_actions(&c,h,keys[CV_Y],&h);
  assert(!h && cmd==(ids[i]==CV_PAUSE));
  assert(control_mapped_speed.toggle==(ids[i]==CV_FF));
  assert(control_mapped_speed.rewind==(ids[i]==CV_REWIND));
 }
 assert(v.ops->reset_all(&v));
}
static void persisted_swap(const char *sys,bool shoulders)
{
 bb_controls c={0};
 control_view_t v;
 c.speed_ff_row=c.speed_rewind_row=true;
 bb_controls_open(&c,sys,"Saved",BB_NEW,keys,shoulders);
 assert(!c.speed_ff_row && !c.speed_rewind_row);
 cd_view_retro(&v,&c);
 /* Legacy compact profile plus current held Quick actions. */
 fixture(c.profile.system_path,"a=2\nb=1\ny=11\nquick_load=5\n");
 fixture(c.profile.game_path,"y=12\nzl=21\nzr=22\nup=8\n");
 bb_controls_open(&c,sys,"Saved",BB_NEW,keys,shoulders);
 assert(action_id(&v,CV_Y)==12 && action_id(&v,CV_A)==2);
 assert(action_id(&v,CV_UP)==8 && cv_apply(&v,CV_UP,4) && action_id(&v,CV_UP)==7);
 assert(action_id(&v,CV_X)==23 && action_id(&v,CV_START)==5);
 uint32_t pad[16],a,b,h;
 bb_controls_map(&c,pad,&a,&b);
 assert(pad[0]==keys[CV_A] && pad[8]==keys[CV_B] && b==keys[CV_Y]);
 assert(bb_controls_actions(&c,keys[CV_X],keys[CV_X],&h)==1 && !h);
 uint32_t lr=keys[CV_L]|keys[CV_R];
 assert(bb_controls_actions(&c,lr,lr,&h)==4 && !h);
 assert(cv_apply(&v,CV_X,RETRO_DEVICE_ID_JOYPAD_START));
 assert(!strcmp(slurp(c.profile.game_path),"x=5\ny=12\nzl=21\nzr=22\nstart=23\npause=0\n"));
 bb_controls_open(&c,sys,"Saved",BB_NEW,keys,shoulders);
 assert(action_id(&v,CV_X)==5 && action_id(&v,CV_START)==23 && c.profile.value[BB_CONTROL_LOAD]==5);
 bb_controls_map(&c,pad,&a,&b);
 assert(!bb_controls_actions(&c,keys[CV_X],keys[CV_X],&h) && (h&pad[3]));
 assert(bb_controls_actions(&c,keys[CV_START],keys[CV_START],&h)==1 && !h);
 assert(cv_apply(&v,CV_Y,CV_DEFAULT) && action_id(&v,CV_Y)==11);
 assert(cv_apply(&v,CV_UP,5) && action_id(&v,CV_UP)==8);
 assert(v.ops->reset_all(&v) && !c.profile.overrides && action_id(&v,CV_X)==23 && action_id(&v,CV_UP)==7);
 assert(cv_apply(&v,CV_X,3) && cv_apply(&v,CV_X,CV_DEFAULT) && action_id(&v,CV_X)==23);
 assert(v.ops->reset_all(&v) && action_id(&v,CV_X)==23);
 assert(bb_profile_set(&c.profile,BB_CONTROL_PAUSE,2));
 assert(cv_apply(&v,CV_X,CV_DEFAULT) && action_id(&v,CV_Y)==23 && action_id(&v,CV_X)==23);
 assert(cv_apply(&v,CV_Y,CV_DEFAULT) && action_id(&v,CV_Y)==11 && action_id(&v,CV_X)==23);
 assert(bb_profile_set(&c.profile,BB_CONTROL_PAUSE,6));
 assert(v.ops->reset_all(&v) && c.profile.value[BB_CONTROL_PAUSE]==6 && action_id(&v,CV_X)==23);
 assert(bb_profile_clear(&c.profile,BB_CONTROL_PAUSE) && v.ops->reset_all(&v));
 /* Block the rename path without making the original unreadable. */
 char tmp[280];snprintf(tmp,sizeof tmp,"%s.tmp",c.profile.game_path);
 assert(!mkdir(tmp,0700));
 bb_profile before=c.profile;
 assert(!cv_apply(&v,CV_X,RETRO_DEVICE_ID_JOYPAD_START));
 assert(!memcmp(&before,&c.profile,sizeof before) && !*slurp(c.profile.game_path));
 assert(!rmdir(tmp));
 const char *bad[]={"x=5\ny=","x=5","format=4\nx=5\n","x=27\n","pause=7\n","x=1\nx=2\n"};
 for(unsigned i=0;i<sizeof bad/sizeof *bad;i++){
  fixture(c.profile.game_path,bad[i]);
  bb_controls_open(&c,sys,"Saved",BB_NEW,keys,shoulders);
  before=c.profile;
  assert(!cv_apply(&v,CV_A,RETRO_DEVICE_ID_JOYPAD_START) && !v.ops->reset_all(&v));
  assert(!memcmp(&before,&c.profile,sizeof before) && !strcmp(slurp(c.profile.game_path),bad[i]));
 }
 fixture(c.profile.game_path,"");fixture(c.profile.system_path,"");
}

static void touch_rows(const char *sys,bool shoulders)
{
 for(int newer=0;newer<2;newer++){
  bb_controls c={0};control_view_t v;
  bb_controls_open(&c,sys,NULL,newer?BB_NEW:BB_OLD,keys,shoulders);
  cd_view_retro(&v,&c);
  assert(!cv_count(&v,CV_TOUCH_STICK));
  assert(!!cv_count(&v,CV_TOUCH0)==!newer);
  assert(action_id(&v,CV_TOUCH4)==CV_RETRO_FF && action_id(&v,CV_TOUCH5)==CV_RETRO_REWIND);
  for(int i=0;i<4;i++)assert(!action_id(&v,CV_TOUCH0+i));
  assert(bb_profile_set(&c.profile,0,2));
  char original[1024];strcpy(original,slurp(c.profile.system_path));
  bb_controls_open(&c,sys,NULL,newer?BB_NEW:BB_OLD,keys,shoulders);
  assert(action_id(&v,CV_A)==2);
  assert(cv_apply(&v,CV_TOUCH2,8+CV_TURBO));
  assert(action_id(&v,CV_TOUCH2)==11);
  assert(cv_apply(&v,CV_TOUCH4,CV_NONE));
  assert(cv_apply(&v,CV_TOUCH4,CV_DEFAULT));
  assert(cv_apply(&v,CV_TOUCH2,CV_DEFAULT));
  assert(!strcmp(original,slurp(c.profile.system_path)));
  assert(v.ops->reset_all(&v));
 }
}

int main(void)
{
 char dir[]="control-view-XXXXXX";assert(mkdtemp(dir));assert(!chdir(dir));
 mkdir("sdmc:",0700);mkdir("sdmc:/3ds",0700);mkdir("sdmc:/3ds/BreadBox",0700);
 bb_cd_svc=&svc;
 touch_rows("gba",true);touch_rows("gb",false);touch_rows("nes",false);
 persisted_commands("gba",true);persisted_commands("gb",false);persisted_commands("nes",false);
 persisted_swap("gba",true);persisted_swap("gb",false);persisted_swap("nes",false);
 check_actions("gb",false);check_actions("nes",false);check_actions("gba",true);
 static bb_controls c;control_view_t v;cv_action_t a;

 /* the controls a console has: one rule, Old has no ZL / ZR / C-stick */
 assert(open_view(&v,&c,NULL,BB_NEW));
 uint32_t m=v.ops->buttons(&v);
 assert(m&1u<<CV_ZL && m&1u<<CV_ZR && m&1u<<CV_CSTICK && m&1u<<CV_START && m&1u<<CV_DPAD);
 assert(open_view(&v,&c,NULL,BB_OLD));
 m=v.ops->buttons(&v);
 assert(!(m&1u<<CV_ZL) && !(m&1u<<CV_ZR) && !(m&1u<<CV_CSTICK) && m&1u<<CV_L && m&1u<<CV_R);
 assert(!set_target(&v,CV_ZL,1) && !v.ops->assigned(&v,CV_ZL,&a));       /* a hidden row is not editable */
 assert(control_view_family_mask(false)==m-(63u<<CV_TOUCH0)-(1u<<CV_UP)-(1u<<CV_DOWN)-(1u<<CV_LEFT)-(1u<<CV_RIGHT));

 /* defaults, as the list showed them */
 assert(v.ops->assigned(&v,CV_A,&a) && a.id==8 && !strcmp(a.label,"A") && a.sym==CV_SYM_WORD);
 assert(v.ops->assigned(&v,CV_START,&a) && a.sym==CV_SYM_WORD && v.ops->assigned(&v,CV_SELECT,&a) && a.sym==CV_SYM_WORD);
 assert(v.ops->assigned(&v,CV_X,&a) && a.id==CV_PAUSE && !v.ops->assigned(&v,CV_Y,&a));        /* unassigned, not missing */
 assert(v.ops->fixed(&v,CV_DPAD)==CV_FIXED_DIRECTIONS && v.ops->assigned(&v,CV_UP,&a) && a.id==4);
 assert(!strcmp(v.ops->scope(&v),"All games"));
 assert(!v.ops->can_inherit(&v));                         /* all games: nothing to go back to */

 assert(bb_profile_set(&c.profile,BB_CONTROL_PAUSE,0));
 /* remap: the saved key is the old one ("x") and the value the old index; it survives a reopen */
 assert(set_target(&v,CV_X,2));
 assert(action_id(&v,CV_X)==2 && c.profile.value[2]==2);
 {char *t=slurp(c.profile.system_path);assert(strstr(t,"x=2"));}
 assert(open_view(&v,&c,NULL,BB_OLD) && action_id(&v,CV_X)==2);
 uint32_t out[16],ta,tb;bb_controls_map(&c,out,&ta,&tb);
 assert(out[RETRO_DEVICE_ID_JOYPAD_B]==c.keys[2]);
 /* turbo and directions go through the same call */
 assert(set_target(&v,CV_Y,11));bb_controls_map(&c,out,&ta,&tb);assert(ta==c.keys[3]);
 assert(set_target(&v,CV_UP,8) && c.profile.value[10]==8);
 assert(!v.ops->assign(&v,CV_A,13) && !set_target(&v,CV_DPAD,1));          /* not a target / not a button */

 /* an old file written by the list (a= x= y= up=) loads into the view unchanged */
 assert(open_view(&v,&c,NULL,BB_NEW) && action_id(&v,CV_X)==2 && action_id(&v,CV_Y)==11 && action_id(&v,CV_UP)==8);

 /* system reset puts everything back to the defaults */
 assert(v.ops->reset_all(&v));
 assert(open_view(&v,&c,NULL,BB_NEW) && action_id(&v,CV_X)==23 && action_id(&v,CV_Y)==0 && action_id(&v,CV_UP)==7);

 /* scopes: a game's choice is an exception; Inherit and the game reset return to the system's value, not the default */
 assert(set_target(&v,CV_A,2));                                           /* system: A is now B */
 assert(open_view(&v,&c,"ONE",BB_NEW) && !strcmp(v.ops->scope(&v),"This game") && action_id(&v,CV_A)==2);
 assert(v.ops->can_inherit(&v));
 assert(set_target(&v,CV_A,3) && action_id(&v,CV_A)==3);
 assert(set_target(&v,CV_X,4));
 assert(cv_apply(&v,CV_A,CV_DEFAULT) && action_id(&v,CV_A)==2);                   /* inherits the system's B */
 assert(set_target(&v,CV_A,2) && !(c.profile.overrides&1u));              /* equal to the inherited value: no exception */
 assert(v.ops->reset_all(&v));
 assert(open_view(&v,&c,"ONE",BB_NEW) && action_id(&v,CV_A)==2 && action_id(&v,CV_X)==23 && !c.profile.overrides);
 assert(open_view(&v,&c,"TWO",BB_NEW) && action_id(&v,CV_A)==2);             /* another game still sees the system value */
 assert(open_view(&v,&c,NULL,BB_NEW) && v.ops->reset_all(&v) && action_id(&v,CV_A)==1);
 assert(bb_profile_clear(&c.profile,BB_CONTROL_PAUSE));

 /* hotkeys: three profile pairs always; the app's pairs only where the system offers them */
 cv_hotkey_t hk[CV_HK_COUNT];
 v.ops->hotkeys(&v,hk);
 assert(hk[CV_HK_PAUSE].present && hk[CV_HK_QUICK_SAVE].present && hk[CV_HK_QUICK_LOAD].present);
 assert(!strcmp(hk[CV_HK_PAUSE].combo,"X") && !hk[CV_HK_PAUSE].warning && !strcmp(hk[CV_HK_QUICK_SAVE].combo,"Off"));
 /* a clash: quick save asked for pause's pair is refused by the stepping, never written */
 for(int i=0;i<8;i++){assert(v.ops->hotkey_step(&v,CV_HK_QUICK_SAVE,1));v.ops->hotkeys(&v,hk);assert(!hk[CV_HK_QUICK_SAVE].warning);
  assert(strcmp(hk[CV_HK_QUICK_SAVE].combo,hk[CV_HK_PAUSE].combo));}
 assert(open_view(&v,&c,NULL,BB_NEW) && v.ops->reset_all(&v));
 puts("control_view retro: ok");
 return 0;
}
