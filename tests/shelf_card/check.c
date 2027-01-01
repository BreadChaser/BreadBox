/* The Room game card (app/ui/shelf_card.c + components/shelf_card.inc) through its own drawing code, recorded:
   - letter tabs: only letters with games, a window round the current one; a touch anywhere on a drawn tab goes
     to that letter's first game (the raised current tab included) and a touch elsewhere in the tab column never
     falls through to "open the game" (LETTER_STRIP_EMPTY); every tab is at least the old strip's 36 x 21 px;
   - the bars: one rectangle per game, feet on the second ruled line, never taller than one line;
   - the facts: "Played ..." / "Last played ..." in the app's wording, "Not played yet" before the first play;
   - layout: bars, facts, hint line and tabs never overlap; the paper corner under the facts stays plain. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <citro2d.h>
#include "shelf.h"
#include "bb_forwarder_ui.h"
#include "ui_card_internal.h"
#include "ui_card_slide.h"

typedef struct { float x0, y0, x1, y1; int kind; } box_t;
enum { K_BAR, K_TAB, K_FACT, K_PLANK, K_CARET, K_TITLE, K_STAMP };
static box_t drawn[256];static int ndrawn,kind=K_BAR,rects,triangles;
static char written[1024];
static void add(float x0,float y0,float x1,float y1){assert(ndrawn<256);drawn[ndrawn++]=(box_t){x0,y0,x1,y1,kind};}
void C2D_DrawRectSolid(float x,float y,float z,float w,float h,u32 c){(void)z;(void)c;rects++;add(x,y,x+w,y+h);}
void C2D_DrawTriangle(float x,float y,u32 a,float x2,float y2,u32 b,float x3,float y3,u32 c,float z)
{(void)a;(void)b;(void)c;(void)z;triangles++;int k=kind;kind=K_CARET;add(fminf(x,fminf(x2,x3)),fminf(y,fminf(y2,y3)),fmaxf(x,fmaxf(x2,x3)),fmaxf(y,fmaxf(y2,y3)));kind=k;}
float ui_face_baseline(int face){(void)face;return 24;}
void ui_card_paper(paper_t *p){memset(p,0,sizeof(*p));p->ink=1;p->soft=2;}
u32 theme_alpha(u32 c,int a){return (c&0xffffff)|((u32)a<<24);}
static theme_t host_theme;const theme_t *theme(void){return &host_theme;}
/* Text widths: the title face from tests/app/host/Michroma-Regular.ttf (advance at 30 px, measured once with
   ImageMagick), the text face the conservative console model of tests/ui_fit/strings.py (+5%). */
static float title_px(char c)
{
 static const char *const glyphs=" !#$&()*+,-./0123456789:;<=>?ABCDEFGHIJKLMNOPQRSTUVWXYZ[]^_`abcdefghijklmnopqrstuvwxyz{|}~";
 static const unsigned char adv[]={8,8,22,31,35,11,11,20,20,6,15,6,15,28,28,28,28,30,28,28,29,28,29,6,6,20,20,20,27,
  31,31,31,32,26,25,32,32,8,25,29,24,41,34,31,29,31,30,31,28,31,30,48,31,31,30,12,12,16,16,14,
  22,24,23,24,23,15,23,23,6,13,20,8,36,23,23,24,24,14,23,19,23,23,32,23,23,21,14,6,14,20};
 const char *at=strchr(glyphs,c);
 return at && c?adv[at-glyphs]:31;   /* anything else: as wide as a capital */
}
static float body_px(char c)
{
 if(strchr("il.,:;'|!I ",c))return 6;
 if(strchr("frtj()/-\"1",c))return 7;
 if(strchr("MW",c) || (unsigned char)c>127)return 16;
 if(strchr("ABCDEFGHJKLNOPQRSTUVXYZmw+",c))return 13;
 return 10;
}
static C2D_Font title_face=(C2D_Font)1;
C2D_Font libui_font(void){return title_face;}
static float measure(const char *s,float size,void *font)
{
 float w=0;
 for(;*s;s++)w+=font?title_px(*s)*size:body_px(*s)*size*30/21*1.05f;
 return w;
}
static int fit_calls;
int ui_fit_lines(C2D_Font f,const char *s,float size,float min,float width,int max,ui_fit_line *out,float *got)
{fit_calls++;return ui_fit_lines_bounded(s,size,min,width,max,measure,f,out,got);}
const char *ui_fit_ex(C2D_Font f,const char *s,float size,float min,float width,float *scale)
{static char out[UI_FIT_LINE_MAX];*scale=ui_fit_bounded(s,size,min,width,measure,f,out,sizeof(out),NULL);return out;}
/* the title the card drew last, and the clip it was drawn in */
static float clip0=-1e9f,clip1=1e9f;static int clips;
static char title_drawn[256];static float title_x,title_size;
static void text(C2D_Font f,float x,float y,float size,u32 c,u32 flags,const char *s)
{
 (void)c;
 strncat(written,s,sizeof(written)-strlen(written)-2);strcat(written,"|");
 float w=measure(s,size,f),left=flags&C2D_AlignCenter?x-w/2:x;
 /* ink: capitals and ascenders over the baseline, descenders under it (host baseline 24/30 of the size) */
 float base=y+size*24;
 if(kind==K_TITLE){snprintf(title_drawn,sizeof(title_drawn),"%s",s);title_x=x;title_size=size;left=fmaxf(left,clip0);w=fminf(left+w,clip1)-left;}
 int k=kind;if(k==K_BAR)kind=K_FACT;add(left,base-UI_PAPER_CAP*1.4f,left+w,base+4);kind=k;
}
float bb_library_strip_length(const shelf_row *r){return fmaxf(r->end-40,400);}
float shelf_scene_strip_position(const shelf_row *r,float x){return UI_ROOM_SKETCH_X+(x-40)/bb_library_strip_length(r)*UI_ROOM_SKETCH_W;}
#include "../../app/ui/library_letters.c"
/* the title's clip (ui_card.c): the drawn title box is cut to these columns */
void ui_card_clip_columns(float x0,float x1){clip0=x0;clip1=x1;clips++;}
void ui_card_clip_sheet(void){clip0=-1e9f;clip1=1e9f;}
static int measures;
float ui_text_width(C2D_Font f,float size,const char *s){measures++;return measure(s,size,f);}
#include "../../app/ui/ui_marquee.c"
#include <time.h>
#define time(unused) ((void)(unused),(time_t)1795003200)   /* 2026-11-18: the card's clock stands still here, whatever day the test runs */
#include "../../app/ui/shelf_card.c"
#undef time

static shelf_box boxes[40];
static shelf_row row;
static shelf_view view;
static void shelf_of(const char *const *titles,int n)
{
 memset(boxes,0,sizeof(boxes));
 for(int i=0;i<n;i++){snprintf(boxes[i].title,sizeof(boxes[i].title),"%s",titles[i]);boxes[i].t=14;boxes[i].h=i%3?142:190;boxes[i].x=47+i*15;}
 row=(shelf_row){.box=boxes,.n=n,.end=40+n*15};
 view=(shelf_view){.rows=&row,.nrows=1,.level=SHELF_ONE,.sort=SHELF_SORT_AZ,.t=10};
}
static void draw(int sel)
{
 view.sel[0]=sel;
 ndrawn=0;written[0]=0;
 kind=K_TITLE;shelf_card_title_draw(&view,text);
 kind=K_BAR;
 shelf_card_sketch(&view);
 /* the plank is the sketch's last rectangle */
 drawn[ndrawn-1].kind=K_PLANK;
 shelf_card_details(&view,text,NULL,0);
 kind=K_TAB;assert(shelf_card_letters(&view,text));kind=K_BAR;
 /* the FAVORITE stamp the scene draws there (shelf_scene_draw.c stamp: 76 x 24, turned .22) */
 kind=K_STAMP;add(UI_ROOM_CARD_STAMP_X-41,UI_ROOM_CARD_STAMP_Y-UI_ROOM_CARD_STAMP_HALF,UI_ROOM_CARD_STAMP_X+41,UI_ROOM_CARD_STAMP_Y+UI_ROOM_CARD_STAMP_HALF);kind=K_BAR;
}
static bool overlap(box_t a,box_t b){return a.x0<b.x1 && b.x0<a.x1 && a.y0<b.y1 && b.y0<a.y1;}
static void layout(void)
{
 int bars=0,tabs=0,titles=0;
 for(int i=0;i<ndrawn;i++) {
  box_t a=drawn[i];
  /* on the sheet and above the action bar; under the title row, except the title's own first line */
  assert(a.x0>=UI_CARD_X && a.x1<=UI_CARD_X+UI_CARD_W && a.y1<=BAR_TOP);
  if(a.kind!=K_TITLE)assert(a.y0>UI_ROOM_CARD_RULE_Y);
  else {titles++;assert(a.x0>=UI_CARD_TEXT_X-.01f && a.x1<=UI_CARD_TEXT_X+UI_ROOM_TITLE_W1+.01f);}   /* inside its box, as clipped */
  if(a.kind==K_BAR) {   /* feet on the floor line, top under the line above */
   bars++;assert(fabsf(a.y1-UI_ROOM_SKETCH_FLOOR)<.01f && a.y0>UI_ROOM_SKETCH_FLOOR-UI_CARD_ROW && a.x1<=UI_ROOM_TAB_LEFT);
  }
  tabs+=a.kind==K_TAB;
  {   /* the lower right, under the facts and left of the tabs: plain paper (no postcard, no frame) */
   const box_t corner={UI_CARD_X+UI_CARD_W/2.0f,UI_ROOM_FACTS_Y+UI_CARD_ROW+UI_CARD_FOOT_MARGIN,UI_ROOM_TAB_LEFT,BAR_TOP,0};
   if(a.kind!=K_TAB)assert(!overlap(a,corner));
  }
  for(int j=0;j<ndrawn;j++) {
   box_t b=drawn[j];
   if(a.kind==b.kind)continue;
   bool related=(a.kind==K_BAR||a.kind==K_PLANK||a.kind==K_CARET)&&(b.kind==K_BAR||b.kind==K_PLANK||b.kind==K_CARET);
   if(!related && overlap(a,b)){fprintf(stderr,"overlap %d [%g %g %g %g] %d [%g %g %g %g] %s\n",a.kind,a.x0,a.y0,a.x1,a.y1,b.kind,b.x0,b.y0,b.x1,b.y1,written);assert(0);}
  }
 }
 assert(bars==row.n && tabs>0 && titles>0);
}
/* each written tab: a touch anywhere on what is drawn goes to its letter's first game */
static void targets(const int *games,int n)
{
 shelf_card_letters_t l;letters_of(&view,&l);
 for(int i=0;i<n;i++) {
  float x,y,w,h;
  letter_cell(i,l.from+i==l.cur,&x,&y,&w,&h);
  assert(w>=36 && h>=21);   /* the drawn tab, cut excluded */
  assert(shelf_card_letter_hit(&view,x+w/2,y+h/2)==games[i]);
  assert(shelf_card_letter_hit(&view,x,y)==games[i] && shelf_card_letter_hit(&view,x+w-.5f,y+h-.5f)==games[i]);
  if(l.from+i==l.cur)assert(shelf_card_letter_hit(&view,UI_ROOM_TAB_LEFT,y+h/2)==games[i]);   /* the raised edge */
  else assert(shelf_card_letter_hit(&view,UI_ROOM_TAB_LEFT,y+h/2)==LETTER_STRIP_EMPTY);       /* beside a tab: never A */
  assert(shelf_card_letter_hit(&view,x+w/2,y-.5f)==LETTER_STRIP_EMPTY);   /* the cut above a tab: not a tab, never A */
  assert(shelf_card_letter_hit(&view,UI_CARD_X+UI_CARD_W+.5f,y+h/2)==LETTER_STRIP_EMPTY);   /* beyond the paper's edge */
  assert(shelf_card_letter_hit(&view,UI_BOTTOM_SCREEN_WIDTH-1,y+h/2)==LETTER_STRIP_EMPTY);
 }
 if(n<UI_LETTERS_SHOWN)assert(shelf_card_letter_hit(&view,UI_ROOM_TAB_X+5,UI_ROOM_TAB_Y+n*UI_ROOM_TAB_H+5)==LETTER_STRIP_EMPTY);
 /* below the column, down to the action bar (including screen (300,198)): nothing, never A */
 assert(shelf_card_letter_hit(&view,UI_ROOM_TAB_X+5,UI_ROOM_TAB_BOTTOM+1)==LETTER_STRIP_EMPTY);
 assert(shelf_card_letter_hit(&view,UI_ROOM_TAB_LEFT,BAR_TOP-1)==LETTER_STRIP_EMPTY);
 {float sx=300,sy=198;ui_room_card_unturn(&sx,&sy);assert(sx>=UI_ROOM_TAB_LEFT && shelf_card_letter_hit(&view,sx,sy)==LETTER_STRIP_EMPTY);}
 assert(shelf_card_letter_hit(&view,UI_ROOM_TAB_LEFT-1,UI_ROOM_TAB_Y+5)==-1);   /* the sheet itself: A opens */
 assert(shelf_card_letter_hit(&view,UI_ROOM_SKETCH_X+UI_ROOM_SKETCH_W/2,120)==-1);
}
static void facts(void)
{
 char l[2][UI_ROOM_FACTS_MAX];
 shelf_box b={0};
 assert(shelf_card_facts(&b,1795003200,l)==1 && !strcmp(l[0],"Not played yet"));
 b.last=1795003200;b.seconds=12*3600+30*60;   /* 2026-11-18 */
 assert(shelf_card_facts(&b,1795003200,l)==2 && !strcmp(l[0],"Played 12 h 30 min") && !strcmp(l[1],"Last played Nov 18"));
 b.last=1763467200;assert(shelf_card_facts(&b,1795003200,l)==2 && !strcmp(l[1],"Last played Nov 18 2025"));   /* another year */
 b.seconds=20;assert(shelf_card_facts(&b,1795003200,l)==2 && !strcmp(l[0],"Played < 1 min"));
 b.last=0;b.seconds=5400;assert(shelf_card_facts(&b,1795003200,l)==1 && !strcmp(l[0],"Played 1 h 30 min"));   /* no day: the time still shows */
 b.last=86400*3;assert(shelf_card_facts(&b,1795003200,l)==1 && !strcmp(l[0],"Played 1 h 30 min"));   /* a clock never set: no 1970 day */
 b.seconds=0;assert(shelf_card_facts(&b,1795003200,l)==1 && !strcmp(l[0],"Not played yet"));
 b.last=1795003200;b.seconds=0;assert(shelf_card_facts(&b,86400,l)==2 && !strcmp(l[1],"Last played Nov 18 2026"));   /* today unknown: the year */
}

/* The title line (ui_marquee.h through shelf_card_title): one line, never "...". A title that fits never moves; a long
   one rests 1.5 s, glides at the set speed, rests 1 s at its end, jumps back; a new game starts it again; it is
   measured when the game changes, never per frame; over one cycle every part of the longest title is shown. */
static const char *const longest[]={
 "Advanced Dungeons & Dragons - Iron & Blood - Warriors of Ravenloft","Disney-Pixar Toy Story 2 - Buzz Lightyear to the Rescue!",
 "World of Dragon Warrior - Torneko - The Last Hope","Mario & Luigi - Superstar Saga","Kirby"};
static void title_at(float t){view.t=t;written[0]=0;kind=K_TITLE;shelf_card_title_draw(&view,text);kind=K_BAR;}
static void titles(void)
{
 const char *one[]={"Kirby","Ape Escape","Zone"};
 shelf_of(one,3);
 title_at(10);assert(!strcmp(title_drawn,"Kirby") && title_x==UI_CARD_TEXT_X && !clips);
 for(float t=10;t<40;t+=.5f){title_at(t);assert(title_x==UI_CARD_TEXT_X);}   /* fits: never moves, never clipped */
 /* 95 copies of "W": drawn whole, scrolling, never "..." */
 char ws[96];memset(ws,'W',95);ws[95]=0;
 const char *wide[]={ws,"Ape","Zone"};shelf_of(wide,3);
 title_at(100);assert(!strcmp(title_drawn,ws) && !strstr(title_drawn,UI_FIT_ELLIPSIS) && clips);
 for(unsigned i=0;i<sizeof(longest)/sizeof(*longest);i++) {
  const char *names[]={longest[i],"Ape","Zone"};shelf_of(names,3);
  const float t0=50;title_at(t0);
  const ui_marquee_t *m=shelf_card_title(&view);
  assert(!strcmp(title_drawn,longest[i]) && title_size>=UI_CARD_TITLE_MIN-.001f);
  const float travel=m->text_w-m->box_w;
  if(travel<=0){assert(title_x==UI_CARD_TEXT_X);continue;}
  const float glide=travel/UI_MARQUEE_SPEED,cycle=UI_MARQUEE_HOLD_START+glide+UI_MARQUEE_HOLD_END;
  assert(fabsf(ui_marquee_cycle(m)-cycle)<.001f);
  measures=0;
  title_at(t0+UI_MARQUEE_HOLD_START-.01f);assert(title_x==UI_CARD_TEXT_X);   /* rests at the start */
  title_at(t0+UI_MARQUEE_HOLD_START+glide/2);assert(fabsf(UI_CARD_TEXT_X-title_x-travel/2)<.01f);   /* halfway */
  title_at(t0+UI_MARQUEE_HOLD_START+glide+.01f);assert(fabsf(UI_CARD_TEXT_X-title_x-travel)<.01f);   /* rests at its end: */
  assert(title_x+m->text_w<=UI_CARD_TEXT_X+m->box_w+.01f);   /* ... its last letter inside the box: all of it was shown */
  title_at(t0+cycle+.01f);assert(title_x==UI_CARD_TEXT_X);   /* back to the start */
  assert(measures==0);   /* the frames measured nothing */
  view.sel[0]=1;title_at(t0+cycle+.6f);view.sel[0]=0;title_at(t0+cycle+.7f);   /* another game, then back: */
  assert(title_x==UI_CARD_TEXT_X);   /* from the beginning again */
  title_at(t0+cycle+.7f+UI_MARQUEE_HOLD_START+.5f);assert(title_x<UI_CARD_TEXT_X);
  draw(0);layout();   /* the card around it never moves */
 }
 /* two discs of one game side by side (same title, same key, other catalog rows): moving to the other starts it again */
 {
  const char *twin[]={longest[0],longest[0],"Zone"};shelf_of(twin,3);
  snprintf(boxes[0].key,sizeof(boxes[0].key),"game.cue");snprintf(boxes[1].key,sizeof(boxes[1].key),"game.cue");
  boxes[0].row=4;boxes[1].row=9;
  view.sel[0]=0;title_at(200);title_at(200+UI_MARQUEE_HOLD_START+1);assert(title_x<UI_CARD_TEXT_X);   /* under way */
  view.sel[0]=1;title_at(200+UI_MARQUEE_HOLD_START+1.1f);assert(title_x==UI_CARD_TEXT_X);   /* the other row: from the start */
 }
}

/* The card's facts are formatted once per change (not per frame), and follow every change: the play time, the day,
   and today (a year appears once it is not this one). */
static void facts_follow_changes(void)
{
 shelf_box b={0};const char *one,*two;
 b.seconds=4000;b.last=1795003200;
 assert(shelf_card_facts_shown(&b,1795003200,&one,&two)==2 && !strcmp(one,"Played 1 h 06 min") && !strcmp(two,"Last played Nov 18"));
 const char *kept=one;
 assert(shelf_card_facts_shown(&b,1795003200+60,&one,&two)==2 && one==kept);   /* the same day: nothing new */
 b.seconds=7200;assert(shelf_card_facts_shown(&b,1795003200,&one,&two)==2 && !strcmp(one,"Played 2 h 00 min"));
 assert(shelf_card_facts_shown(&b,1795003200+400*86400,&one,&two)==2 && !strcmp(two,"Last played Nov 18 2026"));   /* a year on */
 b.seconds=0;b.last=0;assert(shelf_card_facts_shown(&b,1795003200,&one,&two)==1 && !strcmp(one,"Not played yet"));
}

/* Recently played / Most played (no letter tabs): the L/R hint and a sort notice never take a fact line; a game
   with a play time and a day shows both, the hint under them, clear of the FAVORITE stamp. */
static void hint_under_facts(void)
{
 static const char *const few[]={"Ape Escape","Crash Bandicoot","Kirby"};
 shelf_of(few,3);view.sort=SHELF_SORT_RECENT;view.sel[0]=1;
 boxes[1].last=1795003200;boxes[1].seconds=4000;boxes[1].fav=true;
 assert(!shelf_card_letters(&view,text));
 for(int with=0;with<2;with++) {
  ndrawn=0;written[0]=0;kind=K_BAR;
  assert(!shelf_card_details(&view,text,with?UI_HINT_LR_JUMP:"Collection updated",0));
  assert(strstr(written,"Played 1 h 06 min|Last played Nov 18|"));
  assert(strstr(written,with?"Jump 5":"Collection updated"));   /* the hint (its glyphs measured conservatively here) */
  kind=K_STAMP;add(UI_ROOM_CARD_STAMP_X-41,UI_ROOM_CARD_STAMP_Y-UI_ROOM_CARD_STAMP_HALF,UI_ROOM_CARD_STAMP_X+41,UI_ROOM_CARD_STAMP_Y+UI_ROOM_CARD_STAMP_HALF);kind=K_BAR;
  for(int i=0;i<ndrawn;i++)for(int j=i+1;j<ndrawn;j++)assert(!overlap(drawn[i],drawn[j]));   /* three lines and the stamp apart */
  for(int i=0;i<ndrawn;i++)assert(drawn[i].y1<=BAR_TOP);
 }
 ndrawn=0;written[0]=0;kind=K_BAR;
 view.notice="Turning is unavailable in this theme";
 assert(shelf_card_details(&view,text,view.notice,0));
 view.notice=NULL;
 assert(strstr(written,"Turning") && strstr(written,"this theme|") && !strstr(written,"..."));
 for(int i=0;i<ndrawn;i++)assert(drawn[i].y1<=BAR_TOP);
 view.sort=SHELF_SORT_AZ;
}

#if R15_SAVE_SLOTS
static void (*work)(void *);
static void *job;
static unsigned found, seen_slot, seen_used, later_epoch;
static bool moving;
unsigned bb_later_epoch(void){return later_epoch;}
bool bb_later_continue_idle(void){return !moving;}
bool bb_index_defer_low(void (*fn)(void *),void *arg){work=fn;job=arg;return true;}
bool bb_index_cancelled(void){return false;}
static bool (*read_cancel)(void *);
static void *read_context;
void safe_set_read_cancel(bool (*cancel)(void *),void *context)
{
 assert(!!cancel==!!context && !!cancel!=!!read_cancel);
 read_cancel=cancel;
 read_context=context;
}
unsigned bb_continue_slot_seen(bool reset){
 unsigned old=seen_slot;
 if(reset) seen_slot=seen_used=0;
 return old;
}
unsigned bb_continue_used_seen(void){return seen_used;}
static bool cart_check(const char *path,uint32_t *saved,bool (*cancel)(void *),void *arg){
 (void)saved;assert(cancel==read_cancel && arg==read_context && !cancel(arg) && !strcmp(path,"selected"));
 seen_slot=1; seen_used=found?0x81:0;return false;
}
static bool disc_check(const char *path,char *name,size_t cap,const char *key,unsigned seen[2]){
 assert(name && cap>=512);
 assert(read_cancel && !read_cancel(read_context) && !strcmp(path,"selected") && !strcmp(key,"disc"));
 seen[0]=found;seen[1]=found?0x81:0;return found;
}
static void delayed_answer(void){
 const bb_legacy_continue_ops legacy={.card_lookup=disc_check};
 const bb_shell_ops ops[]={{.continue_path=cart_check},{.legacy_continue=&legacy}};
 for(int i=0;i<2;i++)for(found=0;found<=1;found++){
  const bb_system_t sys={.shell=&ops[i]};
  bool occ[3]={0}; char row[32];
  shelf_card_selection s={.displayed=3};
  bb_save_slots_forget(); work=NULL;
  shelf_card_answer(&s,bb_save_slots_active(&sys,"selected",i?"ps1:disc":"gba:cart",occ));
  r15_row_view slots=bb_save_slots_row(row,sizeof row,s.displayed);
  assert(work && !s.displayed && !strcmp(slots.label,"Save slots") && !strcmp(slots.value,">"));
  work(job);
  assert(!read_cancel && !read_context);
  /* A move queued before the card took the answer. Drop it and wait for a fresh look. */
  work=NULL; moving=true; later_epoch++;
  const char *key=i?"ps1:disc":"gba:cart";
  assert(!bb_save_slots_active(&sys,"selected",key,occ) && !work);
  moving=false; later_epoch++;
  assert(!bb_save_slots_active(&sys,"selected",key,occ) && work);
  work(job);
  assert(!read_cancel && !read_context);
  shelf_card_answer(&s,bb_save_slots_active(&sys,"selected",i?"ps1:disc":"gba:cart",occ));
  slots=bb_save_slots_row(row,sizeof row,s.displayed);
  assert(s.displayed==(int)found && occ[0]==found && !strcmp(slots.value,found?"Slot 1 of 3 >":">"));
  shelf_card_slots_result(&s,BB_SLOT_UI_CHOSE_2);
  shelf_card_answer(&s,1); assert(s.displayed==2);
 }
}
#endif

int main(void)
{
 facts();
 hint_under_facts();
 facts_follow_changes();
 titles();
 static const char *const few[]={"Ape Escape","Crash","Kirby","Kirby Squeak","Metroid","Spyro"};
 shelf_of(few,6);
 boxes[2].last=1795003200;boxes[2].seconds=4000;
 draw(0);assert(strstr(written,"Not played yet|") && strstr(written,"A|C|K|M|S|"));
 layout();
 draw(2);assert(strstr(written,"Played 1 h 06 min|Last played Nov 18|"));
 layout();
 targets((const int[]){0,1,2,4,5},5);
 static const char *const all[]={"007","Ape","Bio","Crash","Dino","Ein","FF7","GT2","Harvest","IQ","Jade","Kirby",
  "Legend","Mario & Luigi: Superstar Saga, a very long title","Need","Odd","Parappa","Quake","RE2","Silent","Tekken","Um","Vagrant","Wipeout","Xeno","Yu","Zone"};
 shelf_of(all,27);
 for(int sel=0;sel<27;sel+=13) {
  boxes[sel].last=1795003200;boxes[sel].seconds=999999;
  draw(sel);layout();
 }
 draw(0);assert(strstr(written,"#|A|B|C|D|E|F|"));targets((const int[]){0,1,2,3,4,5,6},7);
 /* a long title changes nothing under it: all seven tabs, round the current letter */
 draw(13);assert(strstr(written,"J|K|L|M|N|O|P|"));targets((const int[]){10,11,12,13,14,15,16},7);
 draw(26);assert(strstr(written,"T|U|V|W|X|Y|Z|"));
 /* one rectangle per bar (cheap on the Old) and the floor line */
 rects=triangles=0;shelf_card_sketch(&view);assert(rects==27+1 && triangles==0);
 /* no tabs in another order, with a box out of the shelf, or on an empty shelf */
 view.sort=SHELF_SORT_RECENT;assert(!shelf_card_letters(&view,text) && shelf_card_letter_hit(&view,UI_ROOM_TAB_X+5,UI_ROOM_TAB_Y+5)==-1);
 view.sort=SHELF_SORT_AZ;view.pto=1;assert(!shelf_card_letters(&view,text));
 view.pto=0;row.n=0;assert(!shelf_card_letters_on(&view));
 for(int row=0;row<R15_GC_ROWS_MAX;row++) {
  for(u32 lr=KEY_L;lr;lr=lr==KEY_L?KEY_R:0) {
   int selected=row;
   u32 k=lr,held=lr;
   assert(shelf_game_card_step(&selected,&k,&held,true,R15_GC_ROWS_MAX)==0);
   assert(selected==row && k==lr && held==lr);
  }
 }
 /* Regression: Game Card physical D-pad Up/Down, L/R pass-through, A row dispatch, and X/Y/B pass-through.
    Folders builds: Continue, Play from postcard, Save slots (the PSX3D import is in Settings and inside Save slots). */
#if R15_SAVE_SLOTS
 delayed_answer();
 {
  int gc_row=0;
  u32 k=KEY_DDOWN|KEY_A,held=KEY_DDOWN;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_SHOWN)==1 && gc_row==1 && !(k&(KEY_DDOWN|KEY_A)) && !(held&KEY_DDOWN));
  k=KEY_DDOWN;held=KEY_DDOWN;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_SHOWN)==1 && gc_row==2 && !(held&KEY_DDOWN));
  k=KEY_A;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_SHOWN)==3 && !(k&KEY_A)); /* row 2 -> Save slots */
  k=KEY_DDOWN;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_SHOWN)==1 && gc_row==0);   /* wrap 2 -> 0 */
  k=KEY_DUP;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_SHOWN)==1 && gc_row==2);   /* wrap 0 -> 2 */
  gc_row=0;k=KEY_A;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_SHOWN)==0 && (k&KEY_A));   /* row 0 -> launch */
  gc_row=1;k=KEY_A;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_SHOWN)==7 && !(k&KEY_A));   /* row 1 opens the postcard board */
  k=KEY_X|KEY_Y|KEY_B;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_SHOWN)==0 && k==(KEY_X|KEY_Y|KEY_B));
  /* Premature A while lifting on Save slots must strip KEY_A (never fall through to launch). */
  gc_row=2;k=KEY_A;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,false,R15_GC_ROWS_SHOWN)==5 && !(k&KEY_A));
  gc_row=-2;k=KEY_L;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_SHOWN)==0 && gc_row==0 && k==KEY_L);
  gc_row=99;k=KEY_DUP;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_SHOWN)==1 && gc_row==2);
  assert(R15_GC_ROW_IMPORT<0 && R15_GC_ROWS_SHOWN==3);
  /* The Home Menu shortcut row is the fourth: reached by Down from Save slots, A opens it (6), early A is held (5),
     wraps to Continue, and a card without the shortcut screen (3 rows) never opens it. */
  assert(R15_GC_ROW_SHORTCUT==R15_GC_ROWS_SHOWN);
  gc_row=2;k=KEY_DDOWN;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_MAX)==1 && gc_row==R15_GC_ROW_SHORTCUT);
  k=KEY_A;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_MAX)==6 && !(k&KEY_A));
  k=KEY_A;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,false,R15_GC_ROWS_MAX)==5 && !(k&KEY_A));
  k=KEY_DDOWN;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_MAX)==1 && gc_row==0);
  gc_row=R15_GC_ROW_SHORTCUT;k=KEY_A;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_SHOWN)==0 && gc_row==0);
  assert((int)R15_GC_ROWS_MAX<=(int)R15_GAME_CARD_ROWS && BB_CARD_SHORTCUT_NEW);
 }
#else
 /* Without Save Slots: two rows without the shortcut screen (Continue, Play from postcard), no slot change, L/R left for the box, A always launches. */
 {
  int gc_row=0;
  u32 k=KEY_DDOWN,held=KEY_DDOWN;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_SHOWN)==1 && gc_row==1);
  k=KEY_DDOWN;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_SHOWN)==1 && gc_row==0);   /* wrap 1 -> 0 */
  k=KEY_DUP;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_SHOWN)==1 && gc_row==1);   /* wrap 0 -> 1 */
  gc_row=0;k=KEY_A;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_SHOWN)==0 && (k&KEY_A));   /* row 0 -> launch */
  gc_row=1;k=KEY_A;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_SHOWN)==7 && !(k&KEY_A));   /* row 1 opens the postcard board */
  gc_row=1;k=KEY_A;held=0;
  assert(shelf_game_card_step(&gc_row,&k,&held,false,R15_GC_ROWS_SHOWN)==5 && !(k&KEY_A));  /* a postcard request during the lift does not launch */
  for(int stale=2;stale<=3;stale++) {   /* a row left from a wider card clamps to Continue */
   gc_row=stale;k=KEY_DDOWN;held=0;
   assert(shelf_game_card_step(&gc_row,&k,&held,true,R15_GC_ROWS_SHOWN)==1 && gc_row==1);
  }
  assert(R15_GC_ROW_SLOTS<0 && R15_GC_ROW_IMPORT<0 && R15_GC_ROWS_SHOWN==2 && R15_CONTINUE_RAIL_COUNT==3);
 }
#endif
 puts("shelf card: tabs, bars on the rules, facts, layout and the scrolling title ok");
 return 0;
}
