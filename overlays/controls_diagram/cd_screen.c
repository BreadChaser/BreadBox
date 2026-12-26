/* The Controls screen: draws cd_model's state through the app's primitives and runs its frame loop. */
#include "controls_diagram_overlay.h"
#include "cd_model.h"
#include "cd_backends.h"
#include "cd_picture.h"
#include "cd_picture_tap.h"
#include <stddef.h>
#include <libretro.h>
#include "ui_style.h"
#include "r15_screens.h"
#include "ui_mark.h"

extern const bb_controls_diagram_platform *bb_cd_io;
#define IO bb_cd_io

#define CDP_DIM_ALPHA (150u << 24)
#define CDP_ALPHA_MASK 0xff000000u
#define CDP_CHANNEL_MAX 255u
#define CDP_CHANNEL_BITS 8
#define CDP_COLOR_BITS 24
#define CDP_WHITE 0xffffffffu
#define CDP_PAPER_LIFT 70               /* the chips' paper: the page's, a little lighter */
#define CDP_BLACK 0xff000000u
#define CDP_SHELL_LIFT 40               /* the console drawing: screen glass and wells against the body colour */
#define CDP_WELL_SHADE 38
#define CDP_LUMA(c) ((((c) & CDP_CHANNEL_MAX) + (((c) >> CDP_CHANNEL_BITS) & CDP_CHANNEL_MAX) + (((c) >> (CDP_CHANNEL_BITS * 2)) & CDP_CHANNEL_MAX)))
static uint32_t mix32(uint32_t a,uint32_t b,int k)   /* b over a, k of 255 */
{
 uint32_t out=a&CDP_ALPHA_MASK;
 for(int s=0;s<CDP_COLOR_BITS;s+=CDP_CHANNEL_BITS)
  out|=((((a>>s)&CDP_CHANNEL_MAX)*(uint32_t)(CDP_CHANNEL_MAX-(uint32_t)k)+((b>>s)&CDP_CHANNEL_MAX)*(uint32_t)k)/CDP_CHANNEL_MAX)<<s;
 return out;
}
static void label(int x,int baseline,uint32_t color,int align,const char *text)
{
 int pct=align>>CD_FONT_SHIFT;
 float scale=pct?pct*0.01f:align&CD_ALIGN_LARGE?R15_SCR_ROW_FONT*1.3f:R15_SCR_ROW_FONT;
 int a=align&CD_ALIGN_MASK;
 IO->text(x,baseline-scale*IO->baseline(UI_FACE_BODY),scale,color,a==CD_ALIGN_CENTER?CD_TEXT_CENTER:a==CD_ALIGN_RIGHT?CD_TEXT_RIGHT:0,text);
}
static void shell_palette(cd_palette *p)
{
 const bb_theme_colors *c=&IO->theme()->colors;
 *p=(cd_palette){.ink=c->ink,.soft=c->ink_muted,.body=c->surface,.line=c->rule_line,
                 .dim=(c->ink_muted & ~CDP_ALPHA_MASK)|CDP_DIM_ALPHA};
 bool dark=CDP_LUMA(p->ink)>CDP_LUMA(p->body);
 p->paper=mix32(p->body,CDP_WHITE,CDP_PAPER_LIFT);
 p->screen=mix32(p->body,dark?CDP_BLACK:CDP_WHITE,CDP_SHELL_LIFT);
 p->well=mix32(p->body,dark?CDP_WHITE:CDP_BLACK,CDP_WELL_SHADE);
 p->rim=p->line;
}

/* ---- shapes from the app's line, rect and dot: a ring is sixteen chords, a corner four ---- */
static const signed char circle[17][2]={{100,0},{92,38},{71,71},{38,92},{0,100},{-38,92},{-71,71},{-92,38},{-100,0},{-92,-38},{-71,-71},{-38,-92},{0,-100},{38,-92},{71,-71},{92,-38},{100,0}};
static void p_ring(int cx,int cy,int r,uint32_t c,int thick)
{
 for(int k=0;k<16;k++)IO->line(cx+r*circle[k][0]/100,cy+r*circle[k][1]/100,cx+r*circle[k+1][0]/100,cy+r*circle[k+1][1]/100,c,thick);
}
static void p_chip(int x,int y,int w,int h,int r,uint32_t line,uint32_t fill,int thick)
{
 if(r*2>h)r=h/2;
 if(r*2>w)r=w/2;
 if(fill) {
  IO->rect(x+r,y,w-2*r,h,fill);IO->rect(x,y+r,w,h-2*r,fill);
  IO->dot(x+r,y+r,r,fill);IO->dot(x+w-r,y+r,r,fill);IO->dot(x+r,y+h-r,r,fill);IO->dot(x+w-r,y+h-r,r,fill);
 }
 if(!line)return;
 /* A centered 1px line puts both edges on pixel centers. On hardware
  * an entire span can disappear. Cover the pixels with solid strips. */
 if(thick==1) {
  IO->rect(x+r,y,w-2*r+1,1,line);IO->rect(x+r,y+h,w-2*r+1,1,line);
  IO->rect(x,y+r,1,h-2*r+1,line);IO->rect(x+w,y+r,1,h-2*r+1,line);
  if(r<=1)return; /* the strips already meet diagonally */
 } else {
  IO->line(x+r,y,x+w-r,y,line,thick);IO->line(x+r,y+h,x+w-r,y+h,line,thick);
  IO->line(x,y+r,x,y+h-r,line,thick);IO->line(x+w,y+r,x+w,y+h-r,line,thick);
 }
 for(int q=0;q<4;q++) {                       /* each corner: a quarter of the circle table */
  int cx=q&1?x+w-r:x+r,cy=q>>1?y+h-r:y+r,k0=q==0?8:q==1?12:q==2?4:0;
  for(int k=k0;k<k0+4;k++)IO->line(cx+r*circle[k][0]/100,cy+r*circle[k][1]/100,cx+r*circle[k+1][0]/100,cy+r*circle[k+1][1]/100,line,thick);
 }
}

static void word(int x,int y,int width,const char *text,uint32_t ink,bool center)
{
 float scale=R15_SCR_ROW_FONT;
 float w=IO->width(scale,text);
 if(w>width)scale*=width/w;
 IO->text(x,y+scale*(10-IO->baseline(UI_FACE_SYSTEM)),scale,ink,center?CD_TEXT_CENTER:0,text);
}
static cv_action_t current(const cd_model *m,cv_button_t b)
{
 cv_action_t a;
 if(m->view.ops->assigned(&m->view,b,&a))return a;
 return (cv_action_t){CV_NONE,CV_IS_TOUCH(b)?"Hide":"None",CV_SYM_WORD};
}

#include "cd_mini.inc"
typedef struct { const cd_model *m; const cd_palette *p; int dx, dy; const cdp_picture_t *pic; uint32_t dimmed; const miniature *mini; bool hand_drawn; } scene;   /* dimmed: bit i = button i has no action on this system */

#define CD_LARGE_WORD 3   /* a label of up to three letters (L3, R2, A) is drawn large; longer words stay row-sized to fit a control */
static int cd_len(const char *s){int n=0;while(s[n])n++;return n;}
/* Standalone small marks use integer columns, including in the list looks. */
static void bolt(const scene *s,int x,int y,uint32_t ink)
{
 static const unsigned char rows[]={30,28,28,56,63,14,12,24,16,32};
 for(unsigned j=0;j<sizeof(rows);j++)
  for(unsigned k=0;k<6;k++)if(rows[j]&(32u>>k))IO->rect(x-3+k+s->dx,y-5+j+s->dy,1,1,ink);
}
static void head(int x,int y,int dir,uint32_t ink)
{
 for(int i=0;i<4;i++)IO->rect(x+i*dir,y-3+i,1,7-2*i,ink);
}
static void symbol(int sym,int x,int y,int r,uint32_t ink)
{
 static const int ids[]={0,RETRO_DEVICE_ID_JOYPAD_A,RETRO_DEVICE_ID_JOYPAD_B,RETRO_DEVICE_ID_JOYPAD_X,RETRO_DEVICE_ID_JOYPAD_Y};
 if(sym==CV_SYM_START)head(x-2,y,1,ink);
 else if(sym==CV_SYM_SELECT)IO->rect(x-r,y-1,2*r,3,ink);
 else if(sym==CV_SYM_FAST_FORWARD || sym==CV_SYM_REWIND) {
  int dir=sym==CV_SYM_REWIND?-1:1;
  head(x-4*dir,y,dir,ink);head(x+dir,y,dir,ink);
 } else if((unsigned)sym<sizeof(ids)/sizeof(*ids))IO->symbol(ids[sym],x,y,2*r,ink);
}
/* ---- the console: the picture's primitives in array order, then each control's action ---- */
static uint32_t pen_color(const scene *s,unsigned pen,bool editable)
{
 const cd_palette *p=s->p;
 switch(pen) {
 case CDP_PEN_INK:return p->ink;
 case CDP_PEN_DETAIL:return p->soft;
 case CDP_PEN_RIM:return p->rim;
 case CDP_PEN_BODY:return p->body;
 case CDP_PEN_SCREEN:return p->screen;
 case CDP_PEN_WELL:return p->well;
 case CDP_PEN_CONTROL:return editable?p->ink:p->soft;
 default:return p->ink;
 }
}
#define CD_CIRCLE_STEPS 16
#define CD_TURN 360
static int chord_end(int r,int c){return (r*c+(c<0?-50:50))/100;}
static void p_arc(int cx,int cy,int r,int start,int sweep,uint32_t c,int thick)
{
 int k0=start*CD_CIRCLE_STEPS/CD_TURN,n=sweep*CD_CIRCLE_STEPS/CD_TURN;   /* the art's arcs are whole quarters: whole runs of the circle table's chords */
 for(int k=k0;k<k0+n;k++)IO->line(cx+chord_end(r,circle[k&15][0]),cy+chord_end(r,circle[k&15][1]),cx+chord_end(r,circle[(k+1)&15][0]),cy+chord_end(r,circle[(k+1)&15][1]),c,thick);
}
static void draw_ops(const scene *s)
{
 const cd_model *m=s->m;
 bool dirs=(m->view.ops->buttons(&m->view)>>CV_UP)&1u;
 for(unsigned i=0;i<s->pic->nops;i++) {
  const cdp_primitive_t *o=&s->pic->ops[i];
  bool unused=o->layer>=CDP_TAB_BASE && (s->dimmed & (1u<<(o->layer-CDP_TAB_BASE)));
  uint32_t c=unused?(o->stroke?s->p->dim:s->p->body):pen_color(s,o->pen,(o->layer==CDP_LAYER_CPAD||o->layer==CDP_LAYER_DPAD)?dirs:true);
  int x=o->p[0]+s->dx,y=o->p[1]+s->dy;
  switch(o->op) {
  case CDP_OP_LINE:IO->line(x,y,o->p[2]+s->dx,o->p[3]+s->dy,c,o->stroke);break;
  case CDP_OP_ARC:p_arc(x,y,o->p[2],o->p[3],o->p[4],c,o->stroke);break;
  case CDP_OP_CIRCLE:p_ring(x,y,o->p[2],c,o->stroke);break;
  case CDP_OP_DISK:IO->dot(x,y,o->p[2],c);break;
  default:
   if(!o->stroke)IO->rect(x,y,o->p[2],o->p[3],c);
   else {
    int w=o->p[2],h=o->p[3];
    IO->line(x,y,x+w,y,c,o->stroke);IO->line(x,y+h,x+w,y+h,c,o->stroke);IO->line(x,y,x,y+h,c,o->stroke);IO->line(x+w,y,x+w,y+h,c,o->stroke);
   }
  }
 }
}

#define CDP_ICON_RADIUS 8.0f
#define CDP_Z_TEXT 0.58f
/* Pause glyphs are authored at 16 px. Fit the whole image inside a cap,
 * including on looks whose icon painter ignores its radius argument. */
static void p_state(bool save,int cx,int cy,int radius,uint32_t color,uint32_t surface)
{
 cd_matrix saved;
 float scale=radius/CDP_ICON_RADIUS;
 IO->ink->save(&saved);
 IO->ink->translate(cx,cy);
 IO->ink->scale(scale,scale);
 IO->ink->icon(save?IO->ink->save_icon:IO->ink->load_icon,0,0,CDP_ICON_RADIUS,color,surface);
 IO->ink->restore(&saved);
}

/* Scale the complete Settings stroke, including both end caps, into the requested band. */
#define CDP_FULL 1.0f
static void cap_mark(int x,int y,int w,int h,int row)
{
 cd_matrix saved;
 const bb_theme_pack *pack=IO->theme();
 /* Multiplicative notebook ink disappears on dark paper. Draw the shared
  * Settings highlight at the cap depth, above the console body. */
 if(!IO->ink->room() || CDP_LUMA(pack->colors.ink)>CDP_LUMA(pack->colors.surface)) {
  r15_rect band={x,y,w,h};
  if(pack->bottom.highlight_style==BB_THEME_HL_MARKER) {
   band.y-=R15_MARKER_ROW_Y_OFF;
   band.h+=R15_MARKER_ROW_H_SUB;
  }
  IO->ink->highlight(pack,&band,CDP_Z_TEXT);
  return;
 }
 int width=w<UI_MARK_MIN_W?UI_MARK_MIN_W:w;
 IO->ink->save(&saved);
 IO->ink->translate(x,y);
 IO->ink->scale((float)w/width,(float)h/UI_MARK_HEIGHT);
 IO->mark(UI_MARK_BEFORE,width-UI_MARK_AFTER,UI_MARK_ABOVE,row,CDP_FULL,CDP_FULL,CDP_Z_TEXT);
 IO->ink->restore(&saved);
}

static void action(const scene *s,cv_action_t a,int x,int y,int r,bool cap,bool print)
{
 uint32_t ink=s->p->ink;
 int id=cv_base(a.id);
 if(a.id==CV_PAUSE){IO->rect(x-3,y-3,2,6,ink);IO->rect(x+1,y-3,2,6,ink);return;}
 if(cv_state(a.id)){p_state(a.id==CV_SAVE,x,y,r>5?5:r,ink,s->p->body);return;}
 if(cap && (id==2 || id==3))a.sym=id==2?CV_SYM_SELECT:CV_SYM_START;
 if(a.sym!=CV_SYM_WORD){symbol(a.sym,x,y,r,ink);return;}
 if(cap && id>=4 && id<=7) {
  int dx=(id==7)-(id==6),dy=(id==5)-(id==4);
  IO->line(x-dx*3,y-dy*3,x+dx*3,y+dy*3,ink,1);
  for(int k=-1;k<=1;k+=2)IO->line(x+dx*3,y+dy*3,x+dy*k*3,y+dx*k*3,ink,1);
  return;
 }
 const char *text=cv_turbo(a.id)?a.label+6:a.label;
 int pct=cap?s->pic->print_pct+4:print || cd_len(text)>CD_LARGE_WORD?s->pic->print_pct:0;
 int room=print?s->pic->shell.x+s->pic->shell.w-x+s->dx-3:cap?12:31;
 if(!pct && IO->width(R15_SCR_ROW_FONT*1.3f,text)>room)pct=s->pic->print_pct;
 if(pct) {
  float width=IO->width(pct*0.01f,text);
  if(width>room)pct=(int)(pct*room/width);
 }
 label(x,y+(pct?pct/12:6),ink,(print?CD_ALIGN_LEFT:CD_ALIGN_CENTER)|(pct?pct<<CD_FONT_SHIFT:CD_ALIGN_LARGE),text);
}
static void draw_controls(const scene *s)
{
 const cd_model *m=s->m;
 const cd_palette *p=s->p;
 uint32_t shown=m->view.ops->buttons(&m->view);
 cv_button_t selected=m->neutral?CV_BUTTON_COUNT:m->layout->t[m->focus].id;
 for(unsigned i=0;i<s->pic->ncontrols;i++) {
  const cdp_control_t *c=&s->pic->controls[i];
  cv_button_t b=c->id;
  if(!(shown&(1u<<b)))continue;
  cv_action_t a={0};
  bool have=m->view.ops->assigned(&m->view,b,&a);
  bool face=c->shape==CDP_SHAPE_FACE,print=c->mode==CDP_MODE_PRINT;
  int r=c->visible.w/2,x=c->visible.x+r+s->dx,y=c->visible.y+c->visible.h/2;
  if(face || c->shape==CDP_SHAPE_KEY || c->shape==CDP_SHAPE_NUB) {
   IO->dot(x,y,r,have?p->ink:p->dim);
   IO->dot(x,y,r-1,c->shape==CDP_SHAPE_NUB?p->well:p->body);
  }
  if(selected==b) {
   if(face)cap_mark(x-r-1,y-5,2*r+2,10,b);
   else cap_mark(c->focus.x+s->dx,c->ay-6,c->focus.w,12,b);
  }
  if(b==CV_CPAD && (shown&(1u<<CV_UP))) {
   IO->line(x-4,y,x+4,y,p->ink,1);IO->line(x,y-4,x,y+4,p->ink,1);
  }
  if(b==CV_DPAD && (shown&(1u<<CV_UP))) {
   for(unsigned j=0;j<m->layout->n;j++) {
    const cd_target_t *t=&m->layout->t[j];
    if(t->id<CV_UP || t->id>CV_RIGHT)continue;
    int cx=t->x+s->dx,cy=t->y;
    if(t->id==selected)cap_mark(cx-5,cy-4,10,8,j);
    if(m->view.ops->assigned(&m->view,t->id,&a) && a.id!=4+(int)(t->id-CV_UP)) {
     IO->rect(cx-4,cy-4,8,8,p->well);
     action(s,a,cx,cy,3,true,false);
    }
   }
  }
  if(!have || b>CV_SELECT)continue;
  bool icon=a.sym!=CV_SYM_WORD || cv_state(a.id) || a.id==CV_PAUSE;
  action(s,a,c->ax+s->dx+(print && icon?2+c->radius:0),c->ay,c->radius,face,print);
  if(cv_turbo(a.id))bolt(s,x-s->dx+c->bolt_x,y+c->bolt_y,p->ink);
 }
}

static uint32_t dim_mask(const scene *s)
{
 uint32_t shown=s->m->view.ops->buttons(&s->m->view),mask=0;
 for(unsigned i=0;i<s->pic->ncontrols;i++) {
  cv_action_t a={0};
  cv_button_t b=(cv_button_t)s->pic->controls[i].id;
  if(((shown>>b)&1u) && s->pic->controls[i].mode==CDP_MODE_LEADER && !s->m->view.ops->assigned(&s->m->view,b,&a))mask|=1u<<b;
 }
 return mask;
}
static void dashed(cd_rect b,uint32_t color)
{
 for(int x=2;x<b.w-2;x+=4) {
  IO->rect(b.x+x,b.y+1,2,1,color);IO->rect(b.x+x,b.y+b.h-2,2,1,color);
 }
 for(int y=2;y<b.h-2;y+=4) {
  IO->rect(b.x+1,b.y+y,1,2,color);IO->rect(b.x+b.w-2,b.y+y,1,2,color);
 }
}
static __attribute__((noinline)) void mini_draw(const scene *s)
{
 const miniature *m=s->mini;
 const cd_palette *p=s->p;
 cd_rect b=m->pause;
 if(!b.w)return;
 b.x+=s->dx;b.y+=s->dy;
 int x=b.x+b.w/2,y=b.y+b.h/2,h=m->pen?m->bar_h:b.h;
 IO->rect(x-3,y-3,2,6,p->soft);IO->rect(x+1,y-3,2,6,p->soft);
 for(unsigned j=(s->m->view.family==CV_FAMILY_SLATE?cd_slate_layout():cd_layout(s->m->view.new_model))->n;j<m->layout.n;j++) {
  const cd_target_t *t=&m->targets[j];
  unsigned i=t->id-CV_TOUCH0;
  int tx=t->hit.x+s->dx,ty=t->hit.y+s->dy;
  bool focus=!m->fixed && !s->m->neutral && s->m->focus==j;
  int cx=tx+t->hit.w/2,cy=ty+t->hit.h/2;
  if(i==CV_TOUCH_COUNT) {
   int r=t->hit.w/2;
   IO->dot(cx,cy,r,m->live[i]||focus?p->ink:p->dim);
   IO->dot(cx,cy,r-1,p->screen);
   if(focus)cap_mark(cx-r,cy-5,2*r,10,i);
   if(m->live[i])p_ring(cx,cy,R15_PP_CAP_R*r/R15_PP_WELL_R,p->soft,1);
   continue;
  }
  if(focus)cap_mark(tx+1,cy-5,t->hit.w-2,10,i);
  if(!m->live[i]) {
   dashed((cd_rect){tx,ty,t->hit.w,t->hit.h},focus?p->ink:p->dim);
   continue;
  }
  if(i>=4 && m->pen) {
   IO->rect(tx+2,ty,t->hit.w-4,1,p->soft);

  } else if(i<4 && m->expanded[i].w) {
   cd_rect r=m->expanded[i];p_chip(r.x+s->dx,r.y+s->dy,r.w-1,r.h-1,1,p->ink,0,1);
  } else p_chip(tx,ty,t->hit.w-1,t->hit.h-1,1,m->fixed?p->soft:p->ink,0,1);
  if(m->pen && m->live[CV_TOUCH_COUNT] && i<4) {
   const cd_target_t *stick=t-1-i;
   cx=s->dx+stick->x+(cx>stick->x+s->dx?1:-1)*R15_PP_MARK_DX*s->pic->lcd.w/320;
   cy=s->dy+stick->y+(cy>stick->y+s->dy?1:-1)*R15_PP_MARK_DY*s->pic->lcd.h/240;
  }
  const cv_action_t *a=&m->action[i];
  if(a->sym==CV_SYM_WORD && m->cartridge) {
   /* Narrow bar cells need the same compact glyphs as physical caps. */
   bool turbo=cv_turbo(a->id);
   action(s,*a,cx-(turbo?3:0),cy,5,i>=4 || turbo || cd_len(a->label)>1,false);
   if(turbo)bolt(s,cx-s->dx+5,cy-s->dy,p->ink);
  } else if(cv_turbo(a->id)){symbol(a->sym,cx,cy,5,p->ink);bolt(s,cx-s->dx+7,cy-s->dy,p->ink);}
  else if(a->sym==CV_SYM_WORD)label(cx,cy+5,p->ink,CD_ALIGN_CENTER|(t->hit.w>34?CD_ALIGN_LARGE:0),a->label);
  else symbol(a->sym,cx,cy,5,m->fixed?p->soft:p->ink);
 }
 p_chip(b.x,b.y,b.w-1,h-1,1,p->soft,0,1);
}
static void upper(char *out,const char *in,unsigned cap)
{
 unsigned i=0;
 for(;in[i] && i+1<cap;i++)out[i]=in[i]>='a' && in[i]<='z'?(char)(in[i]-32):in[i];
 out[i]=0;
}

static const char *source(cv_button_t b)
{
 static const char *const name[]={"A","B","X","Y","L","R","ZL","ZR","Start","Select",
  "D-pad","Circle Pad","C-Stick","Touch L2","Touch R2","Touch L3","Touch R3","Touch 1","Touch 2","Touch stick",
  "D-pad up","D-pad down","D-pad left","D-pad right"};
 return b<CV_BUTTON_COUNT?name[b]:"";
}
static char *append(char *p,char *end,const char *s)
{
 while(*s && p<end)*p++=*s++;
 *p=0;
 return p;
}
static const char *preview(const cd_model *m,const cv_action_t *a,char *buf,char *end)
{
 if(m->notice)return m->notice;
 if(a->id==CV_DISABLED)return "Not available";
 cv_swap_t swap={.other=CV_BUTTON_COUNT};
 if(!cv_preview(&m->view,m->picked,cd_pick_id(m,a->id),&swap))return "Not available";
 if(swap.other!=CV_BUTTON_COUNT) {
  char *p=append(buf,end,"Swap: ");
  p=append(p,end,source(swap.other));
  p=append(p,end," -> ");
  append(p,end,swap.receives.label?swap.receives.label:"None");
  return buf;
 }
 if(cv_state(a->id))return "0.5 s";
 if(a->id==CV_FF_HOLD || a->id==CV_REWIND)return "Hold";
 return NULL;
}
#define R15_POPUP_RECT(x,y,z,w,h,c) do { (void)(z); IO->rect(x,y,w,h,c); } while(0)
#define R15_POPUP_ALPHA(c,a) (((c)&~CDP_ALPHA_MASK)|((uint32_t)(a)<<CDP_COLOR_BITS))
#include "components/r15_popup_frame.inc"

static void turbo_footer(const scene *s,const cv_action_t *a)
{
 const cd_model *m=s->m;
 cd_rect hit=cd_turbo_box(&m->picker);
 int x=hit.x+15,y=hit.y+hit.h/2;
 bool enabled=cv_can_turbo(m->picked,a->id);
 uint32_t color=enabled?s->p->ink:s->p->dim;
 if(!s->hand_drawn)p_ring(x,y,9,color,1);
 word(x,y,14,"Y",color,true);
 bolt(s,x+18-s->dx,y-s->dy,color);
 word(x+26,y,35,"Turbo",color,false);
 x+=65;y-=6;
 p_chip(x,y,13,13,1,color,0,1);
 if(enabled && m->turbo) {
  IO->line(x+2,y+6,x+5,y+10,color,2);
  IO->line(x+5,y+10,x+12,y+2,color,2);
 }
}

static void picker(const scene *s)
{
 const cd_model *m=s->m;
 const r15_picker *p=&m->picker;
 const cd_palette *c=s->p;

 r15_pick_pen pen={c->ink,c->body,c->line,IO->line,IO->rect,cap_mark,p_ring,word,s->hand_drawn};
 r15_pick_row rows[R15_PICK_ROWS];
 cv_action_t selected={CV_DISABLED,"Not available",CV_SYM_WORD};
 for(int i=0;i<p->list.visible_rows;i++) {
  int n=r15_pick_index(p,i);
  cv_action_t a;
  if(!cv_at(&m->view,m->picked,n,&a))a=(cv_action_t){CV_DISABLED,"Not available",CV_SYM_WORD};
  rows[i]=(r15_pick_row){a.label,cv_state(a.id)||a.id==CV_REWIND||a.id==CV_FF_HOLD};
  if(n==p->focus)selected=a;
 }
 char buf[80];
 const char *note=preview(m,&selected,buf,buf+sizeof(buf)-1);
 r15_popup_frame(&p->card,IO->popup(&p->card));
 r15_pick_draw(p,&pen,source(m->picked),current(m,m->picked).label,rows,note);
 turbo_footer(s,&selected);
 IO->popup(NULL);
}
static void draw(void *ud)
{
 const scene *s=ud;
 const cd_model *m=s->m;
 const cd_palette *p=s->p;
 if(m->mode==CD_HOTKEYS) {
  static const char *const name[]={"Pause menu","Quick save","Quick load","Fast forward","Rewind"};
  cv_hotkey_t hk[CV_HK_COUNT];
  m->view.ops->hotkeys(&m->view,hk);
  for(unsigned i=0;i<CV_HK_COUNT;i++) {
   cd_rect r=cd_hotkey_row(i);r.x+=m->dx;
   p_chip(r.x,r.y,r.w,r.h,5,p->ink,p->paper,i==m->sel?2:1);
   if(i==m->sel)cap_mark(r.x+5,r.y+9,r.w-10,13,i);
   word(r.x+8,r.y+16,100,name[i],hk[i].present?p->ink:p->dim,false);
   word(r.x+114,r.y+16,104,hk[i].present?hk[i].combo:"Unavailable",p->ink,false);
  }
  return;
 }
 scene art=*s;
 art.dimmed=dim_mask(s);
 draw_ops(&art);
 mini_draw(&art);
 draw_controls(&art);
 if(m->mode==CD_PICKED)picker(s);
}

static unsigned build_bar(const cd_model *m,ui_button_t *bar)
{
 unsigned n=0;
 if(m->mode!=CD_HOTKEYS) {
  if(m->view.ops->can_inherit(&m->view))bar[n++]=(ui_button_t){CD_KEY_X,"Inherit",UI_ICON_RESET,false};
  bar[n++]=(ui_button_t){CD_KEY_Y,"Reset",UI_ICON_START,false};
  bar[n++]=(ui_button_t){CD_KEY_L,"Hotkeys",UI_ICON_SLIDERS,false};
 }
 bar[n++]=(ui_button_t){CD_KEY_A,"Change",UI_ICON_CHANGE,false};
 bar[n++]=(ui_button_t){CD_KEY_B,"Back",UI_ICON_BACK,false};
 return n;
}

static cd_input_kind read_input(uint32_t keys,bool release)
{
 if(keys&CD_KEY_B)return CD_IN_B;
 if(keys&CD_KEY_TOUCH)return CD_IN_TAP;
 if(keys&CD_KEY_DRAG)return CD_IN_DRAG;
 if(release)return CD_IN_RELEASE;
 if(keys&(CD_KEY_UP|CD_KEY_CPAD_UP))return CD_IN_UP;
 if(keys&(CD_KEY_DOWN|CD_KEY_CPAD_DOWN))return CD_IN_DOWN;
 if(keys&(CD_KEY_LEFT|CD_KEY_CPAD_LEFT))return CD_IN_LEFT;
 if(keys&(CD_KEY_RIGHT|CD_KEY_CPAD_RIGHT))return CD_IN_RIGHT;
 if(keys&CD_KEY_A)return CD_IN_A;
 if(keys&CD_KEY_X)return CD_IN_X;
 if(keys&CD_KEY_Y)return CD_IN_Y;
 if(keys&CD_KEY_L)return CD_IN_HOTKEYS;
 return CD_IN_NONE;
}

unsigned cd_run(const bb_controls_diagram_request *req)
{
 cd_model m;
 control_view_t view;
 if(req->backend==CD_BACKEND_RETRO)cd_view_retro(&view,req->controls);
 else cd_view_ps1(&view,req->new_model,req->caps);
 view.ctx=req->controls;
 view.family=req->slate?CV_FAMILY_SLATE:CV_FAMILY_CLAMSHELL;
 cd_open(&m,&view);
 cd_panel_style style;
 m.neutral=IO->origin(&m.dx,&style);
 bool touched=false;
 for(;;) {
  if(!IO->apt_loop())return BB_CD_QUIT;
  miniature mini;
  const cdp_picture_t *pic=cd_picture(&m.view);
  mini_build(&mini,&m,pic,style);
  ui_button_t bar[5];
  unsigned nbar=build_bar(&m,bar);
  cd_palette palette;
  shell_palette(&palette);
  scene s={&m,&palette,m.dx,0,pic,0,&mini,style.hand_drawn};
  char scope[16];upper(scope,m.view.ops->scope(&m.view),sizeof scope);
  int tx=0,ty=0;
  bool modal=m.mode==CD_PICKED;
  cd_navigation nav=modal?CD_NAV_PICKER:m.mode==CD_HOTKEYS?CD_NAV_HOTKEYS:
                    cd_top_edge(&m)?CD_NAV_TOP:CD_NAV_BODY;
  uint32_t keys=IO->frame("Controls",scope,modal?NULL:m.notice,bar,nbar,nav,draw,&s,&tx,&ty);
  cd_input in={read_input(keys,touched),tx,ty};
  touched=(keys&(CD_KEY_TOUCH|CD_KEY_DRAG))!=0;
  if(in.kind==CD_IN_NONE)continue;
  cd_out out=cd_step(&m,&in);
  if(out==CD_OUT_CLOSE)return BB_CD_CLOSED;
  if(out==CD_OUT_ASK_RESET && IO->confirm_reset("Reset controls?",m.view.ops->can_inherit(&m.view)?"This game's buttons and touch controls go back to what all games use. Hotkeys shared by every system, saves and cheats are kept.":"Buttons and touch controls go back to their defaults. Hotkeys shared by every system, saves and cheats are kept.",m.view.ops->can_inherit(&m.view)))cd_reset(&m);
  if(out!=CD_OUT_NONE)IO->sfx(out==CD_OUT_REFUSED?CD_SFX_ERROR:out==CD_OUT_REDRAW?CD_SFX_MOVE:CD_SFX_VALUE);
 }
}
