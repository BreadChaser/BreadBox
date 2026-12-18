#pragma once
#include "cd_picture.h"
/* Prefer the visible control, then the nearest expanded stylus target. */
static inline bool cdp_has_point(cd_rect b,int x,int y)
{
 return x>=b.x && y>=b.y && x<b.x+b.w && y<b.y+b.h;
}
static inline bool cdp_on_control(const cdp_control_t *c,int x,int y)
{
 if(cdp_has_point(c->extra,x,y))return true;
 /* The action beside a small key can lie over another control's expanded target. */
 if((c->shape==CDP_SHAPE_KEY || c->shape==CDP_SHAPE_TAB) && cdp_has_point(c->focus,x,y))return true;
 cd_rect b=c->visible;
 if(!cdp_has_point(b,x,y))return false;
 if(c->shape==CDP_SHAPE_FACE || c->shape==CDP_SHAPE_KEY || c->shape==CDP_SHAPE_NUB || c->shape==CDP_SHAPE_PAD) {
  int r=b.w/2,dx=x-b.x-r,dy=y-b.y-r;
  return dx*dx+dy*dy<=r*r;
 }
 return true;
}
/* A cap wins over its neighbour's enlarged stylus region. */
static inline int cd_hit(const cd_model *m,int x,int y)
{
 const cdp_picture_t *pic=cd_picture(&m->view);
 int hit=-1,best=320*320;
 for(unsigned i=0;i<m->layout->n;i++) {
  const cd_target_t *t=&m->layout->t[i];
  if(t->id<=CV_SELECT)for(unsigned j=0;j<pic->ncontrols;j++) {
   const cdp_control_t *c=&pic->controls[j];
   if(c->id==t->id && cdp_on_control(c,x,y))return i;
  }
  if(cdp_has_point(t->hit,x,y)) {
   int dx=x-t->x,dy=y-t->y,d=dx*dx+dy*dy;
   if(d<best){hit=i;best=d;}
  }
 }
 return hit;
}
