/* Drive the actual drawing callbacks with a deliberately wide font. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "cd_screen.c"
static int marks,frames,previewed,highlights,badge_lines,card_height;
static bool use_swap=true;
static bb_theme_pack pack={.colors={.ink=1,.ink_muted=0xff234567,.surface=3}};
/* Count only solid pixel strips. A centered one-pixel line can miss
 * every sample on the handheld, even when its endpoints are in bounds. */
static cd_rect box;
static uint32_t box_ink;
static int edges,ticks;
static void rect(int x,int y,int w,int h,uint32_t color)
{
 assert(x>=0 && y>=0 && x+w<=320 && y+h<=240);
 if(!box.w || color!=box_ink)return;
 if(x==box.x+1 && w==box.w-2 && h==1) {
  if(y==box.y)edges|=1;
  if(y==box.y+box.h-1)edges|=2;
 }
 if(y==box.y+1 && h==box.h-2 && w==1) {
  if(x==box.x)edges|=4;
  if(x==box.x+box.w-1)edges|=8;
 }
}
static void line(int x,int y,int u,int v,uint32_t c,int w)
{
 if(box.w && w==2 && x>=box.x && u<box.x+box.w && y>=box.y && v<box.y+box.h)ticks++;
 if(frames && w==1 && y>=25 && y<54 && v>=25 && v<54)badge_lines++;
 rect(x,y,1,1,c);rect(u,v,1,1,c);
}
static float width(float scale,const char *name){return scale*20*strlen(name);}
static float base(int f){(void)f;return 25;}
static void text(float x,float y,float font,uint32_t c,uint32_t align,const char *name)
{
 (void)c;
 if(!strcmp(name,"Swap: Start -> Pause menu"))previewed++;
 if(!strcmp(name,"Start") && y<50)assert(font>=0.3f);
 float w=width(font,name);
 if(align==CD_TEXT_CENTER)x-=w/2;
 assert(x>=0 && x+w<=320 && y>0 && y<240 && font>0);
}
static void dot(int x,int y,int r,uint32_t c){rect(x-r,y-r,r*2,r*2,c);}
static const cd_matrix *active;
static float tx,ty,sx,sy;
static void save(cd_matrix *m){assert(!active);active=m;}
static void restore(const cd_matrix *m){assert(active==m);active=NULL;}
static void translate(float x,float y){tx=x;ty=y;}
static void scale(float x,float y){sx=x;sy=y;}
static bool room(void){return true;}
static void highlight(const bb_theme_pack *theme,const r15_rect *b,float z)
{
 assert(theme==&pack && z==CDP_Z_TEXT);
 assert(b->w>0 && b->h>R15_MARKER_ROW_H_SUB && b->h<=13+R15_MARKER_ROW_H_SUB);
 highlights++;
}
static const cd_ink ink={.highlight=highlight,.save=save,.restore=restore,.translate=translate,.scale=scale,.room=room};
static void mark(float x,float end,float line_y,int row,float progress,float strength,float depth)
{
 (void)row;
 assert(active && x==UI_MARK_BEFORE && line_y==UI_MARK_ABOVE && progress==1 && strength==1 && depth==0.58f);
 rect(tx,ty,(end+UI_MARK_AFTER)*sx,UI_MARK_HEIGHT*sy,0);
 assert(sy*UI_MARK_HEIGHT<=13.01f);marks++;
}
static uint32_t buttons(const control_view_t *v){(void)v;return 0xffff;}
static bool assigned(const control_view_t *v,cv_button_t b,cv_action_t *a)
{(void)v;if(CV_IS_TOUCH(b))return false;*a=(cv_action_t){CV_FF_HOLD,"Hold to fast forward",CV_SYM_FAST_FORWARD};return true;}
static cv_fixed_t fixed(const control_view_t *v,cv_button_t b){(void)v;(void)b;return CV_FIXED_NONE;}
static const bb_theme_colors *popup(const r15_rect *card)
{
 static const bb_theme_colors colors={0};
 if(card){assert(!frames);frames++;card_height=card->h;}else {assert(frames==1);frames--;}
 return &colors;
}
bool cv_at(const control_view_t *v,cv_button_t b,unsigned i,cv_action_t *a)
{
 (void)v;(void)b;assert(i<20);
 *a=(cv_action_t){i==5?3:CV_LOAD,i==5?"Start":"Quick load",CV_SYM_WORD};
 return true;
}
bool cv_preview(const control_view_t *v,cv_button_t b,int id,cv_swap_t *swap)
{
 (void)v;(void)b;assert(id==3);
 *swap=(cv_swap_t){use_swap?CV_START:CV_BUTTON_COUNT,{CV_PAUSE,"Pause menu",CV_SYM_WORD}};
 return true;
}
static const bb_theme_pack *theme(void)
{
 return &pack;
}
static const bb_controls_diagram_platform platform={.theme=theme,.popup=popup,.dot=dot,.mark=mark,.ink=&ink,.rect=rect,.line=line,.width=width,.baseline=base,.text=text};
const bb_controls_diagram_platform *bb_cd_io=&platform;
static bool game;
static bool can_inherit(const control_view_t *v){(void)v;return game;}
int main(void)
{
 const control_view_ops_t ops={.can_inherit=can_inherit,.buttons=buttons,.assigned=assigned,.fixed=fixed};
 cd_palette colors;
 shell_palette(&colors);
 assert(colors.ink==1 && colors.body==3 && colors.dim==0x96234567);
 for(int i=0;i<3;i++) {
  cd_model m={.view={&ops,NULL,i==0,i==2},.layout=i==2?cd_slate_layout():cd_layout(i==0)};
  ui_button_t bar[5];
  game=false;
  assert(build_bar(&m,bar)==4 && bar[0].key==CD_KEY_Y);
  game=true;
  assert(build_bar(&m,bar)==5 && bar[0].key==CD_KEY_X);
  const int icons[]={UI_ICON_RESET,UI_ICON_START,UI_ICON_SLIDERS,UI_ICON_CHANGE,UI_ICON_BACK};
  for(unsigned j=0;j<5;j++)assert(bar[j].icon==icons[j] && !bar[j].on);
  assert(!strcmp(current(&m,CV_TOUCH0).label,"Hide"));
  assert(!strcmp(current(&m,CV_TOUCH_STICK).label,"Hide"));
  miniature mini={0};
  scene s={.m=&m,.p=&colors,.pic=cd_picture(&m.view),.mini=&mini};
  for(m.dx=0;m.dx>=-70;m.dx-=70)for(m.focus=0;m.focus<m.layout->n;m.focus++) {
   marks=0;s.dx=m.dx;draw(&s);
   assert(marks==1);
   const cd_target_t *t=&m.layout->t[m.focus];
   m.picked=t->id;m.mode=CD_PICKED;
   r15_pick_open(&m.picker,m.dx+t->x,t->y,t->r,20,0);
   r15_pick_move(&m.picker,5);
   marks=previewed=badge_lines=0;
   draw(&s);
   assert(marks==2 && frames==0 && previewed==1);
   assert(card_height==m.picker.card.h);
   if(t->id==CV_A) {
    assert(badge_lines==16);
    cd_rect hit=cd_turbo_box(&m.picker);
    box=(cd_rect){hit.x+80,hit.y+hit.h/2-6,14,14};
    for(int hand=0;hand<2;hand++)for(int state=0;state<3;state++) {
     s.hand_drawn=hand;m.turbo=state!=0;
     box_ink=state==2?colors.dim:colors.ink;
     edges=ticks=0;
     turbo_footer(&s,&(cv_action_t){.id=state==2?CV_LOAD:3});
     assert(edges==15 && ticks==(state==1?2:0));
    }
    m.turbo=false;
    box=(cd_rect){90,99,40,78};
    edges=0;
    p_chip(box.x,box.y,box.w-1,box.h-1,1,box_ink,0,1);
    assert(edges==15);
    box.w=0;
    int h=card_height;
    use_swap=false;s.hand_drawn=true;
    pack.colors.ink=0xfff8f7f2;
    badge_lines=marks=previewed=highlights=0;
    draw(&s);
    assert(!previewed && card_height==h && !badge_lines && !marks && highlights==2);
    m.mode=CD_REST;
    draw(&s);
    assert(highlights==3 && !marks);
    pack.colors.ink=1;s.hand_drawn=false;use_swap=true;
   }
   m.mode=CD_REST;
  }
 }
 puts("control_view: one cap marker and bounded action labels on all shells passed");
}
