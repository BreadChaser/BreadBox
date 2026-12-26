/* Controls view over the shared profile model (bb_controls): GBA, Game Boy / Color and NES. Keys and values are
 * the profile's own; nothing here writes a file of its own. */
#include "cd_backends.h"
#include <string.h>
#define SVC bb_cd_svc

/* the profile row behind a control: A B X Y L R ZL ZR Start Select, then the four directions */
static int row_of(cv_button_t b)
{
 if(b>=CV_TOUCH0 && b<=CV_TOUCH5)return BB_CONTROL_TOUCH+b-CV_TOUCH0;
 if(b<=CV_SELECT)return (int)b;
 if(b>=CV_UP && b<=CV_RIGHT)return 10+(int)(b-CV_UP);
 return -1;
}
static bb_controls *model(const control_view_t *v){return v->ctx;}
static uint32_t buttons(const control_view_t *v)
{
 uint32_t touch=(v->new_model?60u:63u)<<CV_TOUCH0;
 return touch|control_view_family_mask(v->new_model)|1u<<CV_UP|1u<<CV_DOWN|1u<<CV_LEFT|1u<<CV_RIGHT;
}
static bool assigned(const control_view_t *v,cv_button_t b,cv_action_t *out)
{
 int row=row_of(b);
 if(row<0 || !SVC->controls_row_shown(model(v),(unsigned)row))return false;
 int single=cd_single(v,b);
 int id=single<0?cd_expand(bb_controls_target(model(v),row)):
        single==BB_CONTROL_PAUSE?CV_PAUSE:single==BB_CONTROL_SAVE?CV_SAVE:CV_LOAD;
 if(id==CV_NONE)return false;
 *out=cd_action(id);
 return true;
}
static cv_fixed_t fixed(const control_view_t *v,cv_button_t b)
{
 (void)v;
 return b==CV_DPAD || b==CV_CPAD?CV_FIXED_DIRECTIONS:CV_FIXED_NONE;
}
static unsigned choices(const control_view_t *v,cv_button_t b,cv_action_t *out,unsigned max,unsigned offset)
{
 if(b<CV_UP || b>CV_RIGHT)return cd_catalogue(v,b,out,max,offset);
 const bb_controls *c=model(v);
 unsigned n=0,copied=0;
 static const int targets[]={1,2,CV_RETRO_X,CV_RETRO_Y,3,4,5,6,7,8,9,10,0};
 for(unsigned i=0;i<sizeof targets/sizeof *targets;i++) {
  int target=targets[i];
  if(!bb_controls_target_available(c,target))continue;
  if(n++>=offset && copied<max)out[copied++]=cd_action(cd_expand(target));
 }
 if(n++>=offset && copied<max)out[copied++]=cd_action(CV_DEFAULT);
 return max?copied:n;
}
static int inherited(const bb_profile *p,unsigned row)
{
 return p->game_path[0]?p->inherited[row]:row>=BB_CONTROL_TOUCH?bb_touch_default(row):p->schema[row].def[p->model];
}

/* Build one complete profile snapshot. The normal store writes the edited
 * source last, so the old owner and any consumed shortcut travel with it. */
static void stage(bb_profile *p,unsigned row,int value)
{
 uint32_t *mask=p->game_path[0]?&p->overrides:&p->system_values;
 p->value[row]=value;
 if(value==inherited(p,row))*mask&=~(1u<<row);
 else *mask|=1u<<row;
}
/* A legacy hotkey row can hold either a single key or a combination.
 * Keep pairs in their row. When a pair or another key occupies the row,
 * materialize the restored single action on the physical button instead. */
static int single_edit(bb_profile *p,unsigned row,bool restore)
{
 int value=inherited(p,row);
 if(row!=CV_X && row!=CV_Y)return value;
 int key=(int)row-1;
 for(unsigned h=BB_CONTROL_PAUSE;h<BB_CONTROL_TOUCH;h++) {
  int base=inherited(p,h);
  if(p->value[h]==key)stage(p,h,0);
  if(!restore || base!=key)continue;
  if(!p->value[h])stage(p,h,key);
  else value=h==BB_CONTROL_PAUSE?CV_RETRO_PAUSE:h==BB_CONTROL_SAVE?21:22;
 }
 return value;
}
static bool assign(const control_view_t *v,cv_button_t b,int id)
{
 bb_controls *c=model(v);
 int row=row_of(b);
 cv_swap_t swap;
 if(row<0 || !cv_preview(v,b,id,&swap))return false;
 bb_profile next=c->profile;
 bool restore=id==CV_DEFAULT;
 int base=single_edit(&next,row,restore);
 int value=restore?base:cd_compact(id);
 if(value<0)return false;
 cv_action_t current;
 if(!restore && assigned(v,b,&current) && current.id==id)return true;
 if(swap.other!=CV_BUTTON_COUNT) {
  int to=cd_compact(swap.receives.id);
  if(to<0)return false;
  single_edit(&next,swap.other,false);
  stage(&next,swap.other,to);
 }
 bool ok=value==inherited(&next,row)?SVC->profile_clear(&next,row):SVC->profile_set(&next,row,value);
 if(ok)c->profile=next;
 return ok;
}
static bool can_inherit(const control_view_t *v){return model(v)->profile.game_path[0]!=0;}
static bool reset_all(const control_view_t *v)
{
 bb_controls *c=model(v);
 bb_profile next=c->profile;
 for(unsigned h=BB_CONTROL_PAUSE;h<BB_CONTROL_TOUCH;h++)
  if(next.value[h]<=2)stage(&next,h,inherited(&next,h));
 for(unsigned r=BB_CONTROL_TOUCH;r<BB_CONTROL_ROWS;r++)stage(&next,r,inherited(&next,r));
 for(unsigned r=0;r<BB_CONTROL_BUTTONS;r++)stage(&next,r,single_edit(&next,r,true));
 if(!SVC->profile_clear(&next,0))return false;
 c->profile=next;
 return true;
}
static const char *scope(const control_view_t *v){return model(v)->profile.game_path[0]?"This game":"All games";}

static const control_view_ops_t ops={buttons,assigned,fixed,choices,assign,can_inherit,reset_all,scope,cd_hotkeys,cd_hotkey_step};

void cd_view_retro(control_view_t *v,bb_controls *c)
{
 *v=(control_view_t){&ops,c,c->profile.model==BB_NEW,CV_FAMILY_CLAMSHELL};
}
