/* All systems share the same browse, pick and hotkey input flow. */
#include "cd_picture_tap.h"
#include <stddef.h>

static unsigned neighbour(const cd_model *m,cd_input_kind dir)
{
 const cd_target_t *f=&m->layout->t[m->focus];
 unsigned best=m->focus;
 int score=10000;
 for(unsigned i=0;i<m->layout->n;i++) {
  const cd_target_t *t=&m->layout->t[i];
  int dx=t->x-f->x,dy=t->y-f->y;
  int along=dir==CD_IN_UP?-dy:dir==CD_IN_DOWN?dy:dir==CD_IN_LEFT?-dx:dx;
  int side=dir==CD_IN_UP || dir==CD_IN_DOWN?dx:dy;
  if(side<0)side=-side;
  if(along<=0 || side>2*along)continue;
  /* Prefer the opposite cap on the same axis. A diagonal step to an
   * adjacent face button still beats a distant shoulder. */
  int cost=along+side+(side!=0);
  if(!side && f->id>=CV_L && f->id<=CV_ZR && t->id>=CV_L && t->id<=CV_ZR)cost/=3;
  if(t->id<=CV_Y && f->id<=CV_Y && !side)cost/=2;
  if(cost<score){best=i;score=cost;}
 }
 return best;
}

bool cd_top_edge(const cd_model *m)
{
 return !m->neutral && neighbour(m,CD_IN_UP)==m->focus;
}

static cd_out open_picker(cd_model *m)
{
 const cd_target_t *t=&m->layout->t[m->focus];
 m->neutral=false;
 m->picked=t->id;
 int count=cv_count(&m->view,t->id),checked=-1;
 if(!count){m->notice="No choices here";return CD_OUT_REFUSED;}
 cv_action_t now,a;
 int id=m->view.ops->assigned(&m->view,t->id,&now)?now.id:CV_NONE;
 m->turbo=cv_turbo(id);
 id=cv_base(id);
 if(t->id==CV_TOUCH_STICK && id==CV_NONE)id=0;
 for(int i=0;i<count;i++)
  if(cv_at(&m->view,t->id,i,&a) && a.id==id){checked=i;break;}
 r15_pick_open(&m->picker,t->x+m->dx,t->y,t->r,count,checked);
 m->mode=CD_PICKED;
 return CD_OUT_REDRAW;
}

static cd_out pick(cd_model *m,const cd_input *in)
{
 r15_picker *p=&m->picker;
 r15_pick_result result=R15_PICK_STAY;
 if(in->kind==CD_IN_Y || (in->kind==CD_IN_TAP && cdp_has_point(cd_turbo_box(p),in->x,in->y))) {
  cv_action_t a;
  p->pressed=-1;
  if(!cv_at(&m->view,m->picked,p->focus,&a) || !cv_can_turbo(m->picked,a.id))return CD_OUT_NONE;
  m->turbo=!m->turbo;
  return CD_OUT_REDRAW;
 }
 switch(in->kind) {
 case CD_IN_UP:case CD_IN_DOWN:case CD_IN_LEFT:case CD_IN_RIGHT: {
  int page=p->list.visible_rows;
  r15_pick_move(p,in->kind==CD_IN_UP?-1:in->kind==CD_IN_DOWN?1:in->kind==CD_IN_LEFT?-page:page);
  return CD_OUT_REDRAW;
 }
 case CD_IN_TAP:result=r15_pick_down(p,in->x,in->y);break;
 case CD_IN_DRAG:r15_pick_drag(p,in->x,in->y);return CD_OUT_NONE;
 case CD_IN_RELEASE:result=r15_pick_up(p);break;
 case CD_IN_A:result=R15_PICK_CHOOSE;break;
 case CD_IN_B:result=R15_PICK_CANCEL;break;
 default:return CD_OUT_NONE;
 }
 if(result==R15_PICK_STAY)return CD_OUT_NONE;
 if(result==R15_PICK_CHOOSE) {
  cv_action_t a;
  if(!cv_at(&m->view,m->picked,p->focus,&a) || a.id==CV_DISABLED) {
   m->notice="Not available";return CD_OUT_REFUSED;
  }
  if(!cv_apply(&m->view,m->picked,cd_pick_id(m,a.id))){m->notice="Could not save";return CD_OUT_REFUSED;}
 }
 m->mode=CD_REST;
 return CD_OUT_REDRAW;
}

static cd_out hotkeys(cd_model *m,const cd_input *in)
{
 switch(in->kind) {
 case CD_IN_UP:if(m->sel)m->sel--;return CD_OUT_REDRAW;
 case CD_IN_DOWN:if(m->sel+1<CV_HK_COUNT)m->sel++;return CD_OUT_REDRAW;
 case CD_IN_B:m->mode=CD_REST;return CD_OUT_REDRAW;
 case CD_IN_TAP: {
  unsigned i=0;
  while(i<CV_HK_COUNT && !cdp_has_point(cd_hotkey_row(i),in->x-m->dx,in->y))i++;
  if(i==CV_HK_COUNT)return CD_OUT_NONE;
  m->sel=i;
  break;
 }
 case CD_IN_LEFT:case CD_IN_RIGHT:case CD_IN_A:break;
 default:return CD_OUT_NONE;
 }
 cv_hotkey_t hk[CV_HK_COUNT];
 m->view.ops->hotkeys(&m->view,hk);
 if(!hk[m->sel].present){m->notice="Not available";return CD_OUT_REFUSED;}
 if(!m->view.ops->hotkey_step(&m->view,m->sel,in->kind==CD_IN_LEFT?-1:1)){
  m->notice="Could not save";return CD_OUT_REFUSED;
 }
 m->view.ops->hotkeys(&m->view,hk);
 m->notice=hk[m->sel].warning;
 return CD_OUT_REDRAW;
}

cd_out cd_step(cd_model *m,const cd_input *in)
{
 if(in->kind!=CD_IN_DRAG && in->kind!=CD_IN_RELEASE)m->notice=NULL;
 if(m->mode==CD_PICKED)return pick(m,in);
 if(m->mode==CD_HOTKEYS)return hotkeys(m,in);
 if(in->kind==CD_IN_X && !m->view.ops->can_inherit(&m->view))return CD_OUT_NONE;
 /* Touch entry has no visible target. Never act on the initial array index. */
 if(m->neutral && (in->kind==CD_IN_A || in->kind==CD_IN_X)) {
  m->neutral=false;
  return CD_OUT_REDRAW;
 }
 switch(in->kind) {
 case CD_IN_UP:case CD_IN_DOWN:case CD_IN_LEFT:case CD_IN_RIGHT:
  if(!m->neutral)m->focus=neighbour(m,in->kind);
  m->neutral=false;
  return CD_OUT_REDRAW;
 case CD_IN_A:return open_picker(m);
 case CD_IN_B:return CD_OUT_CLOSE;
 case CD_IN_HOTKEYS:m->mode=CD_HOTKEYS;m->sel=0;return CD_OUT_REDRAW;
 case CD_IN_X:
  if(cv_apply(&m->view,m->layout->t[m->focus].id,CV_DEFAULT))return CD_OUT_REDRAW;
  m->notice="Could not save";return CD_OUT_REFUSED;
 case CD_IN_Y:return CD_OUT_ASK_RESET;
 case CD_IN_TAP: {
  int i=cd_hit(m,in->x-m->dx,in->y);
  if(i>=0){m->focus=i;return open_picker(m);}
  break;
 }
 default:break;
 }
 return CD_OUT_NONE;
}

void cd_open(cd_model *m,const control_view_t *v)
{
 const cd_layout_t *base=v->family==CV_FAMILY_SLATE?cd_slate_layout():cd_layout(v->new_model);
 *m=(cd_model){.view=*v,.active={m->targets,base->n},.layout=&m->active};
 for(unsigned i=0;i<base->n;i++)m->targets[i]=base->t[i];
 unsigned mask=v->ops->buttons(v);
 if(mask&(1u<<CV_UP)) {
  const cdp_picture_t *pic=cd_picture(v);
  for(unsigned i=0;i<pic->ncontrols;i++) {
   const cdp_control_t *c=&pic->controls[i];
   if(c->id!=CV_DPAD)continue;
   for(int j=0;j<4;j++){
    int x=c->ax+(j==2?-10:j==3?10:0),y=c->ay+(j==0?-10:j==1?10:0);
    cd_rect hit={x-9,y-9,18,18};
    m->targets[m->active.n++]=(cd_target_t){CV_UP+j,hit,x,y,5};
   }
  }
 }
}

bool cd_reset(cd_model *m)
{
 m->mode=CD_REST;
 if(m->view.ops->reset_all(&m->view))return true;
 m->notice="Could not save";
 return false;
}
