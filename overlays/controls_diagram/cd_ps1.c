/* Controls view over the PlayStation model (input_map_*, config_*): the same saved keys (map_A ... map_SELECT) and
 * values as the list used. The D-pad is fixed, the Circle Pad is the left stick, the C-stick the right stick. */
#include <string.h>
#include "cd_backends.h"
#include "app_input.h"
#include <libretro.h>
#define SVC bb_cd_svc

static bool g_new3ds;
static unsigned caps;   /* CD_CAP_*: what the running game's preset offers */
static bool offered(int id)
{
 if(id==INPUT_FF_TOGGLE || id==INPUT_FF_HOLD)return caps&CD_CAP_FAST_FORWARD;
 if(id==INPUT_REWIND_HOLD)return g_new3ds && (caps&CD_CAP_REWIND);
 return true;
}
/* The touch slots the list showed: the New has the last four (top, bottom, side 1, side 2), the Old all six and a right stick. */
static bool slot_shown(unsigned t)
{
 if(g_new3ds && t<2)return false;
 if(t==4)return caps&CD_CAP_FAST_FORWARD;
 if(t==5)return g_new3ds && (caps&CD_CAP_REWIND);
 return true;
}
static uint32_t buttons(const control_view_t *v)
{
 uint32_t m=control_view_family_mask(v->new_model);
 for(unsigned t=0;t<CV_TOUCH_COUNT;t++)if(slot_shown(t))m|=1u<<(CV_TOUCH0+t);
 if(!g_new3ds)m|=1u<<CV_TOUCH_STICK;
 return m;
}
static int slot_of(cv_button_t b){return b<=CV_SELECT?(int)b:b>=CV_TOUCH0 && b<=CV_TOUCH5?INPUT_PHYSICAL_N+(int)(b-CV_TOUCH0):-1;}
static bool assigned(const control_view_t *v,cv_button_t b,cv_action_t *out)
{
 (void)v;
 if(b==CV_TOUCH_STICK){if(!SVC->stick_binding())return false;*out=(cv_action_t){1,"Right stick",CV_SYM_WORD};return true;}
 int slot=slot_of(b);
 if(slot<0)return false;
 int single=cd_single(v,b);
 int id=single<0?SVC->map_get(slot):single==BB_CONTROL_PAUSE?CV_PAUSE:single==BB_CONTROL_SAVE?CV_SAVE:CV_LOAD;
 if(id<0 || !offered(id))return false;       /* -1 does nothing in the game */
 if(id==INPUT_TURBO_A || id==INPUT_TURBO_B)id=CV_TURBO+(id==INPUT_TURBO_A?RETRO_DEVICE_ID_JOYPAD_A:RETRO_DEVICE_ID_JOYPAD_B);
 *out=cd_action(id);
 return out->id!=CV_DISABLED;
}
static cv_fixed_t fixed(const control_view_t *v,cv_button_t b)
{
 (void)v;
 return b==CV_DPAD?CV_FIXED_DIRECTIONS:b==CV_CPAD?CV_FIXED_LEFT_STICK:b==CV_CSTICK?CV_FIXED_RIGHT_STICK:CV_FIXED_NONE;
}
/* Keep touch targets and preset IDs independent of the physical catalogue. */
static unsigned choices(const control_view_t *v,cv_button_t b,cv_action_t *out,unsigned max,unsigned offset)
{
 if(!CV_IS_TOUCH(b))return cd_catalogue(v,b,out,max,offset);
 static const signed char touch[]={INPUT_BIND_PRESET,-1,9,8,0,1,10,11,12,13,14,15,3,2,4,5,6,7,
  INPUT_FF_TOGGLE,INPUT_FF_HOLD,INPUT_REWIND_HOLD};
 static const cv_action_t stick[]={{1,"Right stick",CV_SYM_WORD},{0,"Hide",CV_SYM_WORD},{CV_DEFAULT,"Back to default",CV_SYM_WORD}};
 unsigned n=b==CV_TOUCH_STICK?3:sizeof touch+1;
 if(!max)return n;
 if(offset>=n)return 0;
 if(max>n-offset)max=n-offset;
 for(unsigned i=0;i<max;i++){
  if(b==CV_TOUCH_STICK){out[i]=stick[offset+i];continue;}
  if(offset+i==sizeof touch){out[i]=cd_action(CV_DEFAULT);continue;}
  int id=touch[offset+i];
  if(id<0)out[i]=(cv_action_t){id,id==-1?"Hide":"Recommended",CV_SYM_WORD};
  else out[i]=cd_action(id);
  if(!offered(id))out[i].id=CV_DISABLED;
 }
 return max;
}
/* A PS1 default has no physical shortcut. Keep the mask for a legacy
 * shortcut even when it is already hidden. Only an explicit choice in
 * Hotkeys releases it. Pairs never have a bit in this mask. */
static unsigned shortcut_keys(const control_view_t *v)
{
 unsigned hidden=SVC->hidden_singles?SVC->hidden_singles(0):0,keys=0;
 for(int x=CV_X;x<=CV_Y;x++)if(cd_single(v,x)>=0)keys|=1u<<x;
 for(;hidden;hidden>>=2)if(hidden&3)keys|=1u<<((hidden&3)+1);
 return keys;
}
/* Reopening legacy shortcuts initializes both speed flags to the device
 * defaults. Restore the preset limits given to this instance of Controls. */
static bool commit_maps(bb_controls *c,unsigned slots,const int *ids,unsigned singles)
{
 if(!SVC->map_commit || !SVC->map_commit(slots,ids,singles,cd_commit_maps))return false;
 c->speed_ff_row=offered(INPUT_FF_TOGGLE);
 c->speed_rewind_row=offered(INPUT_REWIND_HOLD);
 return true;
}
static bool assign(const control_view_t *v,cv_button_t b,int id)
{
 if((unsigned)b<=CV_SELECT) {
  cv_swap_t swap;
  if(!SVC->map_commit || !cv_preview(v,b,id,&swap))return false;
  cv_action_t old;
  if(assigned(v,b,&old) && old.id==id)return true;
  unsigned slots=1u<<b;
  int ids[INPUT_PHYSICAL_N]={0};
  ids[b]=id;
  if(swap.other!=CV_BUTTON_COUNT){
   slots|=1u<<swap.other;
   ids[swap.other]=swap.receives.id;
  }
  return commit_maps(v->ctx,slots,ids,shortcut_keys(v));
 }
 if(!CV_IS_TOUCH(b) || !SVC->map_commit)return false;
 cv_swap_t no_swap;
 if(id!=CV_DEFAULT && !cv_preview(v,b,id,&no_swap))return false;
 int ids[CONTROL_SINGLES]={0};
 unsigned slot=INPUT_PHYSICAL_N+b-CV_TOUCH0;
 /* Touch slots still store their original two pulse codes. */
 ids[slot]=cv_turbo(id)?(cv_base(id)==RETRO_DEVICE_ID_JOYPAD_A?INPUT_TURBO_A:INPUT_TURBO_B):id;
 return commit_maps(v->ctx,1u<<slot,ids,0);
}
static bool can_inherit(const control_view_t *v){(void)v;return SVC->in_game();}   /* as the list: Inherit is a game's choice only */
static bool reset_all(const control_view_t *v)
{
 int defaults[CONTROL_SINGLES];
 for(int i=0;i<CONTROL_SINGLES;i++)defaults[i]=CV_DEFAULT;
 return commit_maps(v->ctx,(1u<<CONTROL_SINGLES)-1,defaults,shortcut_keys(v));
}
static const char *scope(const control_view_t *v){(void)v;return SVC->in_game()?"This game":"All games";}

/* A drawing edit masks a legacy single in the PS1 map file. Re-selecting
 * that same shortcut only needs to undo the mask. Other row edits write
 * the original masked values back unchanged in the shortcut profile. */
static bool store_hotkey(bb_controls *c,unsigned row,int value)
{
 const cd_services *s=bb_cd_svc;
 if(!s->hidden_singles || row>=BB_CONTROL_ROWS)return cd_store_row(c,row,value);
 unsigned hidden=s->hidden_singles(0);
 int saved=(hidden>>(2*(row-BB_CONTROL_PAUSE)))&3;
 if(saved && value==saved) {
  int ids[10]={0};
  ids[value+1]=CV_DEFAULT;
  return commit_maps(c,1u<<(value+1),ids,0);
 }
 bb_controls next=*c;
 for(int i=0;i<3;i++) {
  unsigned old=(hidden>>(2*i))&3;
  if(old)next.profile.value[BB_CONTROL_PAUSE+i]=old;
 }
 if(!cd_store_row(&next,row,value))return false;
 s->hidden_singles(3u<<(2*(row-BB_CONTROL_PAUSE)));
 c->profile=next.profile;
 for(int i=0;i<3;i++)if((hidden>>(2*i))&3 && row!=BB_CONTROL_PAUSE+(unsigned)i)
  c->profile.value[BB_CONTROL_PAUSE+i]=0;
 return true;
}
static bool ps1_hotkey_step(const control_view_t *v,cv_hotkey_id id,int dir)
{
 if((unsigned)id>=CV_HK_COUNT)return false;
 unsigned saved=SVC->hidden_singles?(SVC->hidden_singles(0)>>(2*id))&3:0;
 return bb_controls_cycle(v->ctx,BB_CONTROL_PAUSE+id,dir,SVC->map_get,saved,
                          SVC->controls_warning,store_hotkey);
}

static const control_view_ops_t ops={buttons,assigned,fixed,choices,assign,can_inherit,reset_all,scope,cd_hotkeys,ps1_hotkey_step};

void cd_view_ps1(control_view_t *v,bool new_model,unsigned capabilities)
{
 g_new3ds=new_model;caps=capabilities;
 *v=(control_view_t){&ops,NULL,new_model,CV_FAMILY_CLAMSHELL};
}

/* Stage the whole physical edit, including a consumed legacy shortcut.
 * Keep key names and serialization in the picker. Game snapshots delete
 * before inserting, so replacing a binding in a full file still works. */
static bool cd_stage_maps(control_edit *e,control_record *records,int *count,int capacity)
{
 static const char *const keys[]={"map_A","map_B","map_X","map_Y","map_L","map_R",
  "map_ZL","map_ZR","map_START","map_SELECT","map_TOUCH_L2","map_TOUCH_R2","map_TOUCH_L3",
  "map_TOUCH_R3","map_TOUCH_X1","map_TOUCH_X2","touch_stick","map_singles"};
 _Static_assert(INPUT_PHYSICAL_N==10 && INPUT_REMAP_N==CONTROL_STICK,"physical slot order changed");
 if(!e->slots || !e->actions || e->slots>>CONTROL_SINGLES || (e->singles&~12u))return false;
 e->restore=0;
 int *claimed=&e->next[CONTROL_SINGLES];
 for(unsigned i=0;i<CONTROL_SINGLES;i++) {
  unsigned bit=1u<<i;
  e->key[i]=keys[i];
  if(i!=CONTROL_STICK)e->next[i]=e->raw(i);
  if(!(e->slots&bit))continue;
  int id=e->actions[i],base=i==CONTROL_STICK?e->stick_base:
   e->defaults?e->defaults[i]:i<INPUT_PHYSICAL_N?e->factory(i):INPUT_BIND_PRESET;
  if(id==CV_DEFAULT) {
   id=base;
   *claimed&=~bit;
  } else {
   if(i==CONTROL_STICK ? (unsigned)id>1 : i>=INPUT_PHYSICAL_N ?
      id<INPUT_BIND_PRESET || id>INPUT_TURBO_B : !control_physical_valid(id))return false;
  }
  *claimed|=e->singles&bit;
  if(id==base)e->restore|=bit;
  e->next[i]=id;
 }
 if(!records)return true;
 unsigned omit=e->restore|((!*claimed)<<CONTROL_SINGLES);
 for(int drop=1;drop>=0;drop--)for(unsigned i=0;i<=CONTROL_SINGLES;i++) {
  if(i<CONTROL_SINGLES && !(e->slots&(1u<<i)))continue;
  if(!!(omit&(1u<<i))!=drop)continue;
  int j=0;
  while(j<*count && strcmp(keys[i],records[j].key))j++;
  if(drop) {
   if(j<*count)records[j]=records[--*count];
   continue;
  }
  if(j==*count) {
   if(j==capacity)return false;
   (*count)++;
   strcpy(records[j].key,keys[i]);
  }
  int id=e->next[i];
  char *p=records[j].value;
  if(id<0){*p++='-';id=-id;}
  if(id>=10)*p++='0'+id/10;
  *p++='0'+id%10;
  *p=0;
 }
 return true;
}

bool cd_commit_maps(const control_writer *w,unsigned slots,const int *actions,unsigned singles)
{
 bool game=*w->in_game;
 control_edit e={.slots=slots,.actions=actions,.singles=singles,
   .stick_base=game?*w->stick_base:-1,.raw=w->raw,.factory=w->factory,
   .defaults=game?w->defaults:NULL};
 e.next[CONTROL_STICK]=*w->stick;
 e.next[CONTROL_SINGLES]=game?(unsigned)w->get("map_singles",0):*w->singles;
 if(game) {
  w->settle();
  if(!w->commit(&e,cd_stage_maps))return false;
 } else {
  if(!cd_stage_maps(&e,NULL,NULL,0))return false;
  *w->pending=e.next;
  *w->restore=e.restore;
  bool ok=w->save();
  *w->pending=NULL;
  *w->restore=0;
  if(!ok)return false;
  *w->singles=e.next[CONTROL_SINGLES];
 }
 for(int i=0;i<=CONTROL_STICK;i++)if(slots&(1u<<i)) {
  if(!game && (e.restore&(1u<<i)))w->forget(e.key[i]);
  if(i==CONTROL_STICK)*w->stick=e.next[i];
  else w->set(i,e.next[i]);
 }
 if((slots&12u) && w->reopen)w->reopen(w->game_key());
 return true;
}
