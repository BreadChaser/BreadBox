/* Walk the same physical controls and popup on every console. */
#include <assert.h>
#include <stdio.h>
#include "cd_picture_tap.h"
#include "controls_diagram_overlay.h"
#include "ui_style.h"
#include "bb_controls.h"
#include "cd_mini.inc"
static unsigned extra;
static int act[CV_BUTTON_COUNT],writes,steps,resets;
static bool fail;
static const cv_action_t pool[]={
 {8,"A",0},{0,"B",0},{10,"L",0},{11,"R",0},{3,"Start",0},{2,"Select",0},
 {4,"Up",0},{5,"Down",0},{CV_PAUSE,"Pause menu",0},{CV_NONE,"None",0},{CV_DEFAULT,"Back to default",0}
};
static uint32_t buttons(const control_view_t *v){return control_view_family_mask(v->new_model)|extra;}
static bool assigned(const control_view_t *v,cv_button_t b,cv_action_t *o)
{
 (void)v;
 if(act[b]==CV_NONE)return false;
 *o=(cv_action_t){act[b],"action",0};return true;
}
static unsigned choices(const control_view_t *v,cv_button_t b,cv_action_t *o,unsigned max,unsigned offset)
{
 (void)v;(void)b;
 unsigned n=sizeof(pool)/sizeof(*pool),i=0;
 if(!max)return n;
 while(i<max && offset+i<n){o[i]=pool[offset+i];i++;}
 return i;
}
static bool assign(const control_view_t *v,cv_button_t b,int id)
{
 cv_swap_t swap;
 if(fail || !cv_preview(v,b,id,&swap))return false;
 if(swap.other!=CV_BUTTON_COUNT)act[swap.other]=swap.receives.id;
 act[b]=id;writes++;return true;
}
static bool reset_all(const control_view_t *v){(void)v;resets++;return true;}
static void hotkeys(const control_view_t *v,cv_hotkey_t o[CV_HK_COUNT])
{(void)v;for(unsigned i=0;i<CV_HK_COUNT;i++)o[i]=(cv_hotkey_t){i,i<3,"Off",NULL};}
static bool hotkey_step(const control_view_t *v,cv_hotkey_id id,int d)
{(void)v;(void)id;steps+=d;return true;}
static bool game;
static bool can_inherit(const control_view_t *v){(void)v;return game;}
static const control_view_ops_t ops={.can_inherit=can_inherit,.buttons=buttons,.assigned=assigned,.choices=choices,.assign=assign,
 .reset_all=reset_all,.hotkeys=hotkeys,.hotkey_step=hotkey_step};
static cd_out key(cd_model *m,cd_input_kind k){return cd_step(m,&(cd_input){.kind=k});}
static cd_out tap(cd_model *m,int x,int y){return cd_step(m,&(cd_input){CD_IN_TAP,x,y});}
static const cd_target_t *at(const cd_model *m){return &m->layout->t[m->focus];}
static void go_to(cd_model *m,unsigned id)
{
 /* Walk real directional edges. A measured diamond sometimes needs a detour. */
 unsigned queue[CV_SHOWN_COUNT],from[CV_SHOWN_COUNT],n=1;
 cd_input_kind path[CV_SHOWN_COUNT];
 bool seen[CV_SHOWN_COUNT]={0};
 seen[m->focus]=true;queue[0]=m->focus;
 for(unsigned i=0;i<n;i++) {
  unsigned here=queue[i];
  if(m->layout->t[here].id==id) {
   cd_input_kind steps[CV_SHOWN_COUNT];unsigned count=0;
   while(here!=m->focus){steps[count++]=path[here];here=from[here];}
   while(count)key(m,steps[--count]);
   assert(at(m)->id==id);return;
  }
  for(int d=CD_IN_UP;d<=CD_IN_RIGHT;d++) {
   cd_model c=*m;c.focus=here;key(&c,d);
   if(seen[c.focus])continue;
   seen[c.focus]=true;queue[n++]=c.focus;from[c.focus]=here;path[c.focus]=d;
  }
 }
 assert(!"unreachable");
}

static void run(int family,int dx)
{
 control_view_t v={&ops,NULL,family==1,family==2};
 cd_model m;
 cd_open(&m,&v);
 m.dx=dx;
 assert(at(&m)->id==CV_A);
 int initial=writes;
 game=false;
 assert(key(&m,CD_IN_X)==CD_OUT_NONE && writes==initial);
 game=true;
 m.neutral=true;
 assert(key(&m,CD_IN_X)==CD_OUT_REDRAW && !m.neutral && m.mode==CD_REST && writes==initial);
 m.neutral=true;
 assert(key(&m,CD_IN_A)==CD_OUT_REDRAW && !m.neutral && m.mode==CD_REST && writes==initial);
 key(&m,CD_IN_LEFT);assert(at(&m)->id==CV_Y);
 key(&m,CD_IN_RIGHT);assert(at(&m)->id==CV_A);
 key(&m,CD_IN_UP);assert(at(&m)->id==CV_X);
 key(&m,CD_IN_DOWN);assert(at(&m)->id==CV_B);
 key(&m,CD_IN_UP);assert(at(&m)->id==CV_X);
 assert(m.layout->n==(v.new_model?10u:8u));
 for(unsigned i=0;i<m.layout->n;i++) {
  const cd_target_t *t=&m.layout->t[i];
  cd_rect r=t->hit;
  assert(r.w>=15 && r.h>=16 && r.x+dx>=0 && r.x+dx+r.w<=320 && r.y+r.h<=240);
  for(unsigned j=0;j<i;j++) {
   cd_rect q=m.layout->t[j].hit;
   assert(r.x+r.w<=q.x || q.x+q.w<=r.x || r.y+r.h<=q.y || q.y+q.h<=r.y);
  }
  go_to(&m,t->id);
  assert(key(&m,CD_IN_A)==CD_OUT_REDRAW && m.picked==t->id);
  assert(key(&m,CD_IN_B)==CD_OUT_REDRAW && m.mode==CD_REST);
  assert(tap(&m,t->x+dx,t->y)==CD_OUT_REDRAW && m.picked==t->id);
  assert(key(&m,CD_IN_RELEASE)==CD_OUT_NONE && m.mode==CD_PICKED);
  assert(tap(&m,t->x+dx,t->y)==CD_OUT_REDRAW && m.mode==CD_REST);
  assert(key(&m,CD_IN_RELEASE)==CD_OUT_NONE && m.mode==CD_REST);
 }
 m.neutral=true;
 key(&m,CD_IN_LEFT);assert(!m.neutral);
 act[CV_X]=CV_PAUSE;act[CV_START]=3;
 go_to(&m,CV_X);
 tap(&m,at(&m)->x+dx,at(&m)->y);
 assert(m.picked==CV_X && m.picker.checked==8);
 key(&m,CD_IN_RIGHT);assert(m.picker.focus==4);
 fail=true;assert(key(&m,CD_IN_A)==CD_OUT_REFUSED && m.mode==CD_PICKED && m.notice);
 fail=false;
 int before=writes;
 r15_rect row=m.picker.list.row_band[4-m.picker.first];
 tap(&m,row.x+2,row.y+3);
 assert(m.picker.focus==4 && writes==before);
 key(&m,CD_IN_RELEASE);
 assert(writes==before+1 && act[CV_X]==3 && act[CV_START]==CV_PAUSE && at(&m)->id==CV_X);
 assert(key(&m,CD_IN_X)==CD_OUT_REDRAW && act[CV_X]==CV_DEFAULT);
 assert(key(&m,CD_IN_Y)==CD_OUT_ASK_RESET && cd_reset(&m));
 key(&m,CD_IN_HOTKEYS);
 assert(m.mode==CD_HOTKEYS);
 key(&m,CD_IN_RIGHT);key(&m,CD_IN_LEFT);assert(!steps);
 assert(tap(&m,dx+90,155)==CD_OUT_REFUSED);
 key(&m,CD_IN_B);
 assert(key(&m,CD_IN_B)==CD_OUT_CLOSE);
}
static void turbo_picker(void)
{
 control_view_t v={&ops,NULL,true,0};
 cd_model m;
 for(int i=0;i<CV_BUTTON_COUNT;i++)act[i]=CV_NONE;
 act[CV_A]=8;act[CV_Y]=CV_TURBO+8;
 cd_open(&m,&v);
 int before=writes;
 key(&m,CD_IN_A);
 assert(!m.turbo && m.picker.checked==0);
 assert(key(&m,CD_IN_Y)==CD_OUT_REDRAW && m.turbo && writes==before);
 cv_swap_t swap;
 assert(cv_preview(&v,CV_A,cd_pick_id(&m,8),&swap) && swap.other==CV_Y && swap.receives.id==8);
 key(&m,CD_IN_A);
 assert(act[CV_A]==CV_TURBO+8 && act[CV_Y]==8 && writes==before+1);
 key(&m,CD_IN_A);
 assert(m.turbo && m.picker.checked==0);
 cd_rect box=cd_turbo_box(&m.picker);
 assert(tap(&m,box.x+80,box.y+14)==CD_OUT_REDRAW && !m.turbo);
 key(&m,CD_IN_RELEASE);
 assert(m.mode==CD_PICKED && writes==before+1);
 key(&m,CD_IN_A);
 assert(act[CV_A]==8 && act[CV_Y]==CV_TURBO+8);
 key(&m,CD_IN_A);key(&m,CD_IN_Y);key(&m,CD_IN_B);
 key(&m,CD_IN_A);
 assert(!m.turbo && writes==before+2);
 key(&m,CD_IN_Y);
 for(int i=0;i<8;i++)key(&m,CD_IN_DOWN);
 assert(key(&m,CD_IN_Y)==CD_OUT_NONE && tap(&m,box.x+12,box.y+14)==CD_OUT_NONE);
 assert(m.turbo && m.mode==CD_PICKED);
 key(&m,CD_IN_A);
 assert(act[CV_A]==CV_PAUSE && !cv_can_turbo(CV_UP,8));
}
int main(void)
{
 for(int fam=0;fam<3;fam++){run(fam,0);run(fam,-70);}
 assert(resets==6);
 turbo_picker();
 for(int fam=0;fam<3;fam++)for(int mode=0;mode<5;mode++) {
  control_view_t v={&ops,NULL,fam==1,fam==2};
  extra=mode==0?15u<<CV_UP:fam==1?15u<<CV_TOUCH2:(31u<<CV_TOUCH0)|(1u<<CV_TOUCH_STICK);
  cd_model m;cd_open(&m,&v);
  miniature mini;
  if(mode)mini_build(&mini,&m,cd_picture(&v),(cd_panel_style){.mirror=mode%2,.flat=mode>2,.panel=r15_play_panel_layout,.geometry=ui_play_geometry});
  for(unsigned i=0;i<m.layout->n;i++) {
   const cd_target_t *t=&m.layout->t[i];
   go_to(&m,t->id);
   assert(key(&m,CD_IN_A)==CD_OUT_REDRAW && m.picked==t->id);
   key(&m,CD_IN_B);
   assert(tap(&m,t->x,t->y)==CD_OUT_REDRAW && m.picked==t->id);
   key(&m,CD_IN_B);
  }
 }
 puts("control_view: physical targets, mirrored rail, swap, release, failure, hotkeys passed");
}
