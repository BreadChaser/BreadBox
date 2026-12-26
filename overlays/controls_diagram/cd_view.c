#include <string.h>
/* Shared parts of the Controls view: the controls a console has, and the app's own fast-forward / rewind pairs
 * (one value for all systems, edited the way Settings > Customize edits them). */
#include "control_view.h"
#include "cd_backends.h"

const cd_services *bb_cd_svc;

uint32_t control_view_family_mask(bool new_model)
{
 uint32_t m=(1u<<CV_ZL)-1;                       /* A B X Y L R */
 m|=1u<<CV_START|1u<<CV_SELECT|1u<<CV_DPAD|1u<<CV_CPAD;
 if(new_model)m|=1u<<CV_ZL|1u<<CV_ZR|1u<<CV_CSTICK;
 return m;
}

/* slot 0 = fast forward, 1 = rewind (the app's shared pairs) */
const char *control_view_shared_combo(int slot)
{
 const char *name=bb_cd_svc->hotkey_name(bb_cd_svc->hotkey_get(slot));
 /* The input service formats both names in one scratch buffer. The
  * sheet reads both rows before drawing either one. */
 static char names[2][32];
 if(name[0]=='o' && name[1]=='f')return "Off";
 unsigned i=0;
 while(i+1<sizeof names[slot] && name[i]){names[slot][i]=name[i];i++;}
 names[slot][i]=0;
 return names[slot];
}
void cd_hotkeys(const control_view_t *v,cv_hotkey_t out[CV_HK_COUNT])
{
 bb_controls *c=v->ctx;
 memset(out,0,CV_HK_COUNT*sizeof(*out));
 for(unsigned i=0;i<3;i++) {
  unsigned row=BB_CONTROL_PAUSE+i;
  const char *const *values=c->schema[row].values;
  const char *name=values?values[c->profile.value[row]]:"Off";
  out[i]=(cv_hotkey_t){(cv_hotkey_id)i,true,name,bb_cd_svc->controls_warning(c,row)};
 }
 for(unsigned i=0;i<2;i++) {
  bool present=i?c->speed_rewind_row:c->speed_ff_row;
  cv_hotkey_id id=CV_HK_FAST_FORWARD+i;
  out[id]=(cv_hotkey_t){id,present,present?control_view_shared_combo(i):"",
   present?bb_cd_svc->controls_warning(c,BB_CONTROL_ROWS+i):NULL};
 }
}
bool cd_hotkey_step(const control_view_t *v,cv_hotkey_id id,int dir)
{
 /* The five rows follow the profile and shared rows in the same order. */
 return (unsigned)id<CV_HK_COUNT && bb_controls_cycle(v->ctx,bb_hotkey_row(id),dir,bb_cd_svc->map_get,0,
  bb_cd_svc->controls_warning,cd_store_row);
}

#include "cd_backends.h"
#include <libretro.h>

/* Libretro order in the action table, independent of menu and file order. */
#define GAME(name,sym) {name,"Turbo " name,CV_SYM_##sym}
typedef struct { const char *plain,*turbo; cv_symbol_t symbol; } game_action;
static const game_action game[2][16]={
 {GAME("B",WORD),GAME("Y",WORD),GAME("Select",WORD),GAME("Start",WORD),
  GAME("Up",WORD),GAME("Down",WORD),GAME("Left",WORD),GAME("Right",WORD),
  GAME("A",WORD),GAME("X",WORD),GAME("L",WORD),GAME("R",WORD)},
 {GAME("Cross",CROSS),GAME("Square",SQUARE),GAME("Select",SELECT),GAME("Start",START),
  GAME("Up",WORD),GAME("Down",WORD),GAME("Left",WORD),GAME("Right",WORD),
  GAME("Circle",CIRCLE),GAME("Triangle",TRIANGLE),GAME("L1",WORD),GAME("R1",WORD),
  GAME("L2",WORD),GAME("R2",WORD),GAME("L3",WORD),GAME("R3",WORD)}
};
#undef GAME
static const signed char ordered[]={9,8,0,1,10,11,12,13,14,15,3,2,4,5,6,7};
static const signed char stored_ids[]={CV_NONE,8,0,10,11,3,2,4,5,6,7};
static const signed char extras[]={CV_SAVE,CV_LOAD,CV_PAUSE,CV_FF,CV_FF_HOLD,CV_REWIND};
_Static_assert(RETRO_DEVICE_ID_JOYPAD_A==8 && RETRO_DEVICE_ID_JOYPAD_START==3,"joypad IDs");
int cd_expand(int n)
{
 if(n>=1 && n<=20)return stored_ids[n>10?n-10:n]+(n>10?CV_TURBO:0);
 if(n>=CV_RETRO_X && n<=CV_RETRO_TURBO_Y)
  return ((n-CV_RETRO_X)&1?RETRO_DEVICE_ID_JOYPAD_Y:RETRO_DEVICE_ID_JOYPAD_X)+(n>=CV_RETRO_TURBO_X?CV_TURBO:0);
 return n>=21 && n<=CV_RETRO_REWIND?extras[n-21]:CV_NONE;
}
int cd_compact(int id)
{
 for(int n=0;n<=CV_RETRO_TURBO_Y;n++)if(cd_expand(n)==id)return n;
 return -1;
}

cv_action_t cd_action(int id)
{
 if((unsigned)cv_base(id)<16) {
  const game_action *g=&game[bb_cd_svc->map_get!=NULL][cv_base(id)];
  if(g->plain)return (cv_action_t){id,cv_turbo(id)?g->turbo:g->plain,g->symbol};
 }
 static const cv_action_t actions[]={
  {CV_PAUSE,"Pause menu",CV_SYM_WORD},{CV_FF,"Fast forward",CV_SYM_FAST_FORWARD},
  {CV_FF_HOLD,"Hold to fast forward",CV_SYM_FAST_FORWARD},{CV_REWIND,"Rewind",CV_SYM_REWIND},
  {CV_SAVE,"Quick save",CV_SYM_WORD},{CV_LOAD,"Quick load",CV_SYM_WORD},
  {CV_NONE,"None",CV_SYM_WORD},{CV_DEFAULT,"Back to default",CV_SYM_WORD}};
 for(unsigned i=0;i<sizeof actions/sizeof *actions;i++)if(actions[i].id==id)return actions[i];
 return (cv_action_t){CV_DISABLED,"Unavailable",CV_SYM_WORD};
}

int cd_single(const control_view_t *v,cv_button_t b)
{
 const bb_controls *c=v->ctx;
 if(c && (b==CV_X || b==CV_Y))
  for(int row=BB_CONTROL_PAUSE;row<BB_CONTROL_TOUCH;row++)
   if(c->profile.value[row]==(int)b-1)return row;
 return -1;
}

enum { CD_MAX_CHOICES=sizeof ordered+sizeof extras+2 }; /* None and Back to default */
unsigned cd_catalogue(const control_view_t *v,cv_button_t b,cv_action_t *out,unsigned max,unsigned offset)
{
 const bb_controls *c=v->ctx;
 if(!c || ((!CV_IS_TOUCH(b) || bb_cd_svc->map_get) && ((unsigned)b>CV_SELECT || !(control_view_family_mask(v->new_model)&(1u<<b)))))return 0;
 bool ps=bb_cd_svc->map_get!=NULL;
 int ids[CD_MAX_CHOICES];
 unsigned n=0;
 for(unsigned j=0;j<sizeof ordered;j++){
  int id=ordered[j];
  if(ps || bb_controls_target_available(c,cd_compact(id)))ids[n++]=id;
 }
 ids[n++]=CV_PAUSE;
 if(c->speed_ff_row){ids[n++]=CV_FF;ids[n++]=CV_FF_HOLD;}
 if(c->speed_rewind_row)ids[n++]=CV_REWIND;
 ids[n++]=CV_SAVE;ids[n++]=CV_LOAD;ids[n++]=CV_NONE;ids[n++]=CV_DEFAULT;
 if(!max)return n;
 if(!out || offset>=n)return 0;
 if(max>n-offset)max=n-offset;
 for(unsigned i=0;i<max;i++){
  out[i]=cd_action(ids[offset+i]);
  if(CV_IS_TOUCH(b) && out[i].id==CV_NONE)out[i].label="Hide";
 }
 return max;
}

unsigned cv_count(const control_view_t *v,cv_button_t b)
{
 return (unsigned)b<CV_BUTTON_COUNT && (v->ops->buttons(v)&(1u<<b))?v->ops->choices(v,b,NULL,0,0):0;
}
bool cv_at(const control_view_t *v,cv_button_t b,unsigned i,cv_action_t *a)
{
 return a && i<cv_count(v,b) && v->ops->choices(v,b,a,1,i)==1;
}
bool cv_preview(const control_view_t *v,cv_button_t b,int id,cv_swap_t *swap)
{
 cv_action_t choices[CD_MAX_CHOICES];
 unsigned n=cv_count(v,b);
 if(!swap || !n || n>CD_MAX_CHOICES || v->ops->choices(v,b,choices,n,0)!=n)return false;
 unsigned i=0;
 int base=cv_base(id);
 if(cv_turbo(id) && !cv_can_turbo(b,base))return false;
 while(i<n && choices[i].id!=base)i++;
 if(i==n || id==CV_DISABLED)return false;
 *swap=(cv_swap_t){CV_BUTTON_COUNT,{CV_NONE,"None",CV_SYM_WORD}};
 if((unsigned)b>CV_SELECT || id==CV_NONE || id==CV_DEFAULT)return true;
 cv_action_t old;
 if(v->ops->assigned(v,b,&old)) {
  if(old.id==id)return true;
  swap->receives=old;
 }
 /* Leave legacy duplicates alone. Prefer the natural owner when present. */
 static const signed char native[]={8,0,9,1,10,11,12,13,3,2};
 for(unsigned j=0;j<=CV_SELECT;j++) {
  cv_action_t other;
  if(j==b || !(v->ops->buttons(v)&(1u<<j)) || !v->ops->assigned(v,j,&other) || other.id!=id)continue;
  if(swap->other==CV_BUTTON_COUNT || native[j]==cv_base(id))swap->other=j;
 }
 return true;
}
bool cv_apply(const control_view_t *v,cv_button_t b,int id)
{
 cv_swap_t swap;
 return cv_preview(v,b,id,&swap) && v->ops->assign(v,b,id);
}
