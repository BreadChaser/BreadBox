#!/usr/bin/env python3
"""Run actual shared scroll/hit-test/navigation functions, including old-metric callers."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2]
s=(root/'app/ui/ui.c').read_text()+'\n'+(root/'app/ui/ui_card.c').read_text()
def function(name):
 import re
 m=re.search(r'(?m)^(?:BB_MENU_CODE )?(?:static )?(?:UI_CARD_ENTRY |UI_CARD_GLUE )?(?:bool|float|void|int|u32) '+name+r'\([^;]*?\)\s*\{',s)
 a=m.start();i=m.end();depth=1
 while depth:
  depth+=(s[i]=='{')-(s[i]=='}');i+=1
 return s[a:i]
h=(root/'include/breadbox/ui_list.h').read_text();a=h.index('#define FLIST_MAX');b=h.index('void flist_update',a)
code='''#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "3ds.h"
#include "ui_style.h"
#include "ui_motion.h"
#include "ui_card_slide.h"
#define UI_CARD_ENTRY
#define BB_MENU_CODE
#define UI_CARD_GLUE
#define UI_CARD_FORWARD(name, extent, call) call
static float reveal=1.0f;float ui_card_progress(void){return reveal;}   /* the card sliding in: <1 */
static bool room;
bool theme_is_room(void){return room;}
#define SYSCLOCK_ARM11 60000ULL
static u64 fixture_tick;
static u64 svcGetSystemTick(void){fixture_tick+=1000;return fixture_tick;}
static u32 held;
static touchPosition touch;
u32 input_keys_held(void){return held;}
void hidTouchRead(touchPosition *p){*p=touch;}
void ui_card_touch(touchPosition *p){hidTouchRead(p);}   /* a straight card: the tilt has its own test (tests/card_tilt) */
enum {SFX_MOVE};static int moves;static void sfx_now(int e){(void)e;moves++;}
/* the notice strip the card drew last (ui_card_draw_body sets it) */
static float notice_top=1,notice_bottom=0;
static u32 ui_moved(u32 keys){return keys&~KEY_A;}   /* ui.c: a move with A is the move only (no hand-over here) */
static struct { const flist_t *list; int n, row; bool whole; } drawn={0,0,-1,false};   /* what the last drawn frame showed */
'''+'#include "ui_card_scroll.h"\n'+'\n'.join(function(n) for n in ['flist_dt','flist_update','flist_snap','flist_row_at','list_keys','ui_list_input',
 'ui_card_frame_step','card_update_flat','ui_list_input_wrap','card_input_flat','card_reveal_offset','ui_card_update_body',
 'ui_card_readonly_scroll','room_card_touch','room_card_drawn','ui_card_mark_drawn','room_card_input','card_input','ui_card_input_body','ui_card_input_ends','ui_room_card_browser_input',
 'ui_card_update','ui_card_input'])+r'''
/* one frame after input, as the app runs it: the update, then the draw (whose record of the lit row A acts on is
   the production room_card_drawn, called from ui_card_draw_body) */
static void step_frame(flist_t *f,int sel,int n){ui_card_update(f,sel,n);if(room)room_card_drawn(f,n,sel);}
int main(void){
 flist_t f={0};int sel=0;
 flist_snap(&f,0,315,7);assert(f.scroll==0);
 // Canonical geometry even when an old caller still supplies y40/21.
 assert(flist_row_at(&f,40,21,4)==0);
 assert(flist_row_at(&f,40,21,27)==0);
 assert(flist_row_at(&f,40,21,28)==1);
 assert(flist_row_at(&f,40,21,196)==-1);
 assert(flist_row_at(&f,40,21,0)==-1);
 touch=(touchPosition){20,28};u32 k=ui_list_input(&f,315,&sel,KEY_TOUCH,false);
 assert(sel==1 && !(k&KEY_A));k=ui_list_input(&f,315,&sel,KEY_TOUCH,false);assert(k&KEY_A);
 touch.py+=UI_LIST_ROW;k=ui_list_input(&f,315,&sel,KEY_DOWN|KEY_TOUCH,false);assert(sel==2 && !(k&KEY_A));touch.py-=UI_LIST_ROW;sel=1;   /* Down onto the tapped row: the move only */
 touch.py=210;k=ui_list_input(&f,315,&sel,KEY_TOUCH,false);assert(sel==1 && !(k&KEY_A));
 touch=(touchPosition){319,52};k=ui_list_input(&f,315,&sel,KEY_TOUCH,false);assert(sel==1);
 sel=0;ui_list_input(&f,315,&sel,KEY_UP,false);assert(sel==0);
 sel=314;ui_list_input(&f,315,&sel,KEY_DOWN,false);assert(sel==314);
 // Settings Left/Right remain values rather than navigation.
 sel=2;ui_list_input(&f,4,&sel,KEY_LEFT,false);assert(sel==2);
 held=KEY_DOWN;sel=0;ui_list_input(&f,315,&sel,KEY_DOWN,false);assert(sel==1);
 for(int i=0;i<18;i++)ui_list_input(&f,315,&sel,0,false);assert(sel==1);
 for(int i=0;i<4;i++)ui_list_input(&f,315,&sel,0,false);assert(sel==2);
 held=0;sel=0;k=ui_list_input(&f,0,&sel,KEY_A,false);assert(!(k&KEY_A));
 for(int i=0;i<180;i++)flist_update(&f,314,315,7);
 assert(fabsf(f.scroll-(315-UI_LIST_ROWS))<.01f && fabsf(f.hl-314)<.01f);   /* the last page of UI_LIST_ROWS rows */
 // Refresh to an empty list clamps the scroll back to zero.
 for(int i=0;i<180;i++)flist_update(&f,0,0,7);assert(fabsf(f.scroll)<.01f);
 // The notebook card: a page of UI_CARD_ROWS rows fits without scrolling; more scroll by whole rows; its own touch rows.
 {
  flist_t c={0};int cs=UI_CARD_ROWS-1;
  for(int i=0;i<180;i++)step_frame(&c,cs,UI_CARD_ROWS);assert(fabsf(c.scroll)<.01f && fabsf(c.hl-(UI_CARD_ROWS-1))<.01f);
  cs=11;for(int i=0;i<180;i++)step_frame(&c,cs,12);assert(fabsf(c.scroll-(12-UI_CARD_ROWS))<.01f);
  c.scroll=c.scroll_target=0;cs=0;
  touch=(touchPosition){UI_CARD_TEXT_X,UI_CARD_ROWS_Y+3*UI_CARD_ROW+UI_CARD_ROW/2};
  k=ui_card_input(&c,12,&cs,KEY_TOUCH);assert(cs==3 && !(k&KEY_A));
  k=ui_card_input(&c,12,&cs,KEY_TOUCH);assert(cs==3 && (k&KEY_A));
  touch.py+=UI_CARD_ROW;k=ui_card_input(&c,12,&cs,KEY_DOWN|KEY_TOUCH);assert(cs==4 && !(k&KEY_A));   /* Down onto the tapped row: the move only */
  touch.py-=UI_CARD_ROW;cs=3;
  touch.py=UI_CARD_ROWS_Y+UI_CARD_ROWS*UI_CARD_ROW+UI_CARD_ROW;   /* below the card's rows: the bar's tap, not ours */
  k=ui_card_input(&c,12,&cs,KEY_TOUCH);assert(cs==3 && (k&KEY_TOUCH) && !(k&KEY_A));
  touch=(touchPosition){UI_CARD_TEXT_X,UI_CARD_ROWS_Y-2};k=ui_card_input(&c,12,&cs,KEY_TOUCH);assert(cs==3 && (k&KEY_TOUCH));
  /* the one wrap rule (every look): a fresh press at an end goes to the other end, in both directions */
  cs=0;k=ui_card_input(&c,12,&cs,KEY_UP);assert(cs==11);k=ui_card_input(&c,12,&cs,KEY_DOWN|KEY_RIGHT);assert(cs==0 && (k&KEY_RIGHT));
  cs=11;ui_card_input(&c,12,&cs,KEY_DOWN);assert(cs==0);
  cs=0;ui_card_input(&c,12,&cs,KEY_CPAD_UP);assert(cs==11);cs=11;ui_card_input(&c,12,&cs,KEY_CPAD_DOWN);assert(cs==0);
  /* a held direction repeats to the end and stops there */
  held=KEY_UP;cs=1;ui_card_input(&c,12,&cs,KEY_UP);assert(cs==0);
  for(int i=0;i<UI_REPEAT_DELAY+UI_REPEAT_INTERVAL*4;i++)ui_card_input(&c,12,&cs,0);assert(cs==0);
  held=KEY_DOWN;cs=10;ui_card_input(&c,12,&cs,KEY_DOWN);assert(cs==11);
  for(int i=0;i<UI_REPEAT_DELAY+UI_REPEAT_INTERVAL*4;i++)ui_card_input(&c,12,&cs,0);assert(cs==11);
  held=0;
  /* the ends variant (Backups) and the plain list (grids, folders) stop at both ends even for a fresh press */
  cs=0;ui_card_input_ends(&c,12,&cs,KEY_UP);assert(cs==0);cs=11;ui_card_input_ends(&c,12,&cs,KEY_DOWN);assert(cs==11);
  cs=0;ui_list_input(&c,12,&cs,KEY_UP,false);assert(cs==0);cs=11;ui_list_input(&c,12,&cs,KEY_DOWN,false);assert(cs==11);
  cs=0;ui_list_input_wrap(&c,12,&cs,KEY_UP,false);assert(cs==11);cs=11;ui_list_input_wrap(&c,12,&cs,KEY_DOWN,false);assert(cs==0);
 }
 // Read-only cards use these same production repeat and motion functions.
 {
  flist_t reader={0};ui_card_scroll_t scroll={0};input_contact_t contact={0};
  held=KEY_CPAD_DOWN;ui_card_scroll_input(&scroll,&reader,12,held,contact);
  for(int i=0;i<180;i++)ui_card_scroll_input(&scroll,&reader,12,0,contact);
  assert(scroll.top==6 && reader.scroll==6 && !reader.scroll_v);
  held=KEY_UP;ui_card_scroll_input(&scroll,&reader,12,held,contact);
  for(int i=0;i<180;i++)ui_card_scroll_input(&scroll,&reader,12,0,contact);
  assert(scroll.top==0 && reader.scroll==0);
  held=0;contact=(input_contact_t){UI_CARD_TEXT_X,UI_CARD_ROWS_Y+4*UI_CARD_ROW,true,true};
  ui_card_scroll_input(&scroll,&reader,12,0,contact);contact.down=false;contact.y-=3*UI_CARD_ROW;
  for(int i=0;i<180;i++)ui_card_scroll_input(&scroll,&reader,12,0,contact);
  assert(scroll.top==3 && reader.scroll==3 && !reader.scroll_v);
  contact.held=false;assert(ui_card_scroll_input(&scroll,&reader,12,KEY_B,contact)==KEY_B);
  ui_card_scroll_input(&scroll,&reader,3,KEY_DOWN,contact);assert(!scroll.top);
 }
 // Overflowing Room paper wraps with its whole viewport; a jump brings the sheet there at once and nothing pressed is dropped.
 room=true;
 { // a row the notice strip covers is not picked by a touch on the strip
  flist_t paper={0};int selected=0;
  step_frame(&paper,selected,12);
  const float row6=UI_ROOM_CARD_ROWS_Y+6*UI_CARD_ROW;
  notice_top=row6;notice_bottom=row6+UI_CARD_NOTICE_H;
  touch=(touchPosition){100,(u16)(row6+UI_CARD_ROW/2)};
  u32 k=ui_card_input(&paper,12,&selected,KEY_TOUCH);assert(selected==0 && !(k&KEY_A));
  notice_top=1;notice_bottom=0;
  k=ui_card_input(&paper,12,&selected,KEY_TOUCH);assert(selected==6);   /* no notice: that row */
  /* a footer notice covering only the lower part of row 6 still hides the whole row: its blank top is not a target */
  selected=0;notice_top=row6+UI_CARD_ROW/2;notice_bottom=notice_top+UI_CARD_NOTICE_H;
  touch=(touchPosition){100,(u16)(row6+3)};
  k=ui_card_input(&paper,12,&selected,KEY_TOUCH);assert(selected==0 && !(k&KEY_A));
  /* Down from row six while tapping the hidden seventh row: the D-pad moves there, the tap is no A on it */
  selected=5;notice_top=row6;notice_bottom=row6+UI_CARD_NOTICE_H;
  touch=(touchPosition){100,(u16)(row6+UI_CARD_ROW/2)};
  k=ui_card_input(&paper,12,&selected,KEY_DOWN|KEY_TOUCH);assert(selected==6 && !(k&KEY_A));
  notice_top=1;notice_bottom=0;
  /* no notice: a visible row partly scrolled off the top is a target (Room lists, Settings, the folder browser) */
  paper.scroll=paper.scroll_target=3.5f;selected=0;
  touch=(touchPosition){100,10};
  const int under=(int)floorf((10+paper.scroll*UI_CARD_ROW-UI_ROOM_CARD_ROWS_Y)/UI_CARD_ROW);
  assert(UI_ROOM_CARD_ROWS_Y+(under-paper.scroll)*UI_CARD_ROW<0);   /* the fixture: that row's top is off the screen */
  k=ui_card_input(&paper,12,&selected,KEY_TOUCH);assert(selected==under && !(k&KEY_A));
  k=ui_card_input(&paper,12,&selected,KEY_TOUCH);assert(selected==under && (k&KEY_A));
  selected=0;k=ui_room_card_browser_input(&paper,12,&selected,KEY_TOUCH);assert(selected==under);
 }
 {
  flist_t folders={0};int cursor=0;
  step_frame(&folders,cursor,12);
  ui_room_card_browser_input(&folders,12,&cursor,KEY_LEFT);assert(cursor==0);
  ui_room_card_browser_input(&folders,12,&cursor,KEY_CPAD_RIGHT);assert(cursor==1);
  cursor=11;
  ui_room_card_browser_input(&folders,12,&cursor,KEY_DOWN);assert(cursor==11);
  cursor=0;ui_room_card_browser_input(&folders,12,&cursor,KEY_UP);assert(cursor==0);   /* the folder browser's ends stop */
 }
 { /* the Room sheet: both directions wrap on a press, neither on a held repeat */
  flist_t w={0};int at=0;step_frame(&w,at,12);
  ui_card_input(&w,12,&at,KEY_UP);assert(at==11);ui_card_input(&w,12,&at,KEY_DOWN);assert(at==0);
  held=KEY_UP;ui_card_input(&w,12,&at,0);for(int i=0;i<UI_REPEAT_DELAY+UI_REPEAT_INTERVAL*4;i++)ui_card_input(&w,12,&at,0);assert(at==0);
  held=KEY_DOWN;at=11;ui_card_input(&w,12,&at,0);for(int i=0;i<UI_REPEAT_DELAY+UI_REPEAT_INTERVAL*4;i++)ui_card_input(&w,12,&at,0);assert(at==11);held=0;
  at=0;ui_card_input_ends(&w,12,&at,KEY_UP);assert(at==0);at=11;ui_card_input_ends(&w,12,&at,KEY_DOWN);assert(at==11);
 }
 {
  flist_t paper={0};int selected=UI_ROOM_CARD_FOLLOW_START-1;
  step_frame(&paper,selected,12);
  assert(paper.scroll==0);
  k=ui_card_input(&paper,12,&selected,KEY_DOWN);
  assert(selected==UI_ROOM_CARD_FOLLOW_START);
  step_frame(&paper,selected,12);
  assert(paper.scroll>0 && paper.scroll<ui_room_card_target(selected,12));
  for(int frame=0;frame<20;frame++)step_frame(&paper,selected,12);
  assert(fabsf(paper.scroll-ui_room_card_target(selected,12))<.001f);
  touch=(touchPosition){160,UI_ROOM_CARD_ROWS_Y+UI_CARD_ROW/2};
  int touched=(int)floorf(paper.scroll+.5f);
  k=ui_card_input(&paper,12,&selected,KEY_TOUCH);
  assert(selected==touched && !(k&KEY_A));
  selected=11;
  for(int frame=0;frame<20;frame++)step_frame(&paper,selected,12);
  assert(fabsf(paper.scroll-ui_room_card_scroll_limit(12))<.001f);
  k=ui_card_input(&paper,12,&selected,KEY_DOWN|KEY_A);
  assert(selected==0 && !(k&KEY_A));   /* a press that comes with a move is the move only */
  step_frame(&paper,selected,12);assert(paper.scroll==0 && paper.hl==0);   /* the wrap: there at once, lit */
  k=ui_card_input(&paper,12,&selected,KEY_A);assert(selected==0 && (k&KEY_A));   /* drawn lit: A acts on it */
  /* the reviewer's path: wrap from the last row, two quick Downs, then A on its own frame: it acts */
  /* each frame the selected row is on the sheet and lit, so the A acts on the row the player sees */
  selected=11;for(int frame=0;frame<20;frame++)step_frame(&paper,selected,12);
  for(int press=0;press<3;press++) {
   k=ui_card_input(&paper,12,&selected,KEY_DOWN);step_frame(&paper,selected,12);
   int first,last;ui_room_card_visible(paper.scroll,12,&first,&last);
   assert(selected>=first && selected<=last && paper.hl==selected);
  }
  k=ui_card_input(&paper,12,&selected,KEY_A);assert(selected==2 && (k&KEY_A) && paper.hl==2);
 }
 { /* a list reopened at the same address (Settings resets its list when a page opens), or showing other contents:
     the last frame drawn of the old one does not count, so A on the first poll does nothing */
  flist_t page={0};int at=1;
  for(int frame=0;frame<20;frame++)step_frame(&page,at,6);
  assert(ui_card_input(&page,6,&at,KEY_A)&KEY_A);   /* drawn: acts */
  page=(flist_t){0};at=1;                           /* reopened before a frame is drawn */
  assert(!(ui_card_input(&page,6,&at,KEY_A)&KEY_A));
  for(int frame=0;frame<20;frame++)step_frame(&page,at,6);
  assert(!(ui_card_input(&page,7,&at,KEY_A)&KEY_A));   /* its rows changed since the drawn frame */
  assert(ui_card_input(&page,6,&at,KEY_A)&KEY_A);
 }
 { /* the nine-row Room pause card, frame by frame as the pause loop runs it at 60 Hz: input, then update, then draw.
     The card slides in over the first frames (its reveal follows the frame's time). Four quick Downs from the fourth
     row, A pressed with the fourth, then A alone twice; and the reviewer's reveal path (idle x7, u . u d . d u, then
     A alone) that ends on the ninth row whole above the bar. A is returned exactly when no move came with it and the
     last drawn frame lit that row whole (the real drawn record, not the selection) */
  const char *paths[2]={"...dddqaa",".......u.ud.duA"};
  for(int path=0;path<2;path++) {
   flist_t pause={0};int row=path?0:3,got=0;
   drawn.list=NULL;
   for(int i=0;paths[path][i];i++) {
    reveal=path?ui_motion_ease(fminf(1.0f,i/60.0f/UI_MOTION_UI_S)):1.0f;   /* the reveal path: the pause card's slide-in at 60 Hz */
    const char c=paths[path][i];
    const u32 press=c=='d'?KEY_DOWN:c=='u'?KEY_UP:c=='q'?KEY_DOWN|KEY_A:c=='a'||c=='A'?KEY_A:0;
    const int was=row;
    const bool lit=drawn.list==&pause && drawn.row==was && drawn.whole;
    u32 out=ui_card_input(&pause,9,&row,press);
    const bool expect=(press&KEY_A) && row==was && lit;
    assert(!!(out&KEY_A)==expect);
    got+=!!(out&KEY_A);
    if(c=='q')assert(row==7 && !(out&KEY_A));   /* the fourth Down with A: the move only */
    if(c=='A')assert(row==8 && (out&KEY_A));    /* the ninth row, whole on screen in the drawn frame: A acts */
    step_frame(&pause,row,9);
    assert(drawn.row==row && (reveal<1.0f || drawn.whole));   /* once in, every drawn frame shows its lit row whole */
   }
   assert(path || got==2);
   reveal=1.0f;
   for(int frame=0;frame<30;frame++){step_frame(&pause,row,9);assert(ui_room_card_focus(pause.scroll,9,row)==row);}
   assert(fabsf(pause.scroll-ui_room_card_target(row,9))<.001f);   /* and it still settles where it would */
  }
 }
 {
  flist_t reader={0};ui_card_scroll_t scroll={0};
  input_contact_t contact={UI_CARD_TEXT_X,UI_ROOM_CARD_ROWS_Y+4*UI_CARD_ROW,true,true};
  ui_card_scroll_input(&scroll,&reader,12,0,contact);
  contact.down=false;contact.y-=UI_CARD_ROW+5;
  ui_card_scroll_input(&scroll,&reader,12,0,contact);
  assert(fabsf(reader.scroll*UI_CARD_ROW-(UI_CARD_ROW+5))<.001f);
  contact.held=false;
  ui_card_scroll_input(&scroll,&reader,12,0,contact);
  assert(reader.scroll==scroll.top);
 }
 { /* Regression: R15 Settings/Pause draw paths skip ui_card_draw() and call ui_card_mark_drawn() instead.
      Without ui_card_mark_drawn(), Room mode masks A/Left/Right; after ui_card_mark_drawn(), all deliver cleanly. */
  flist_t r15={0};int sel=1;
  drawn.list=NULL;reveal=1.0f;room=true;
  ui_card_update(&r15,sel,6);
  assert(!(ui_card_input(&r15,6,&sel,KEY_A)&KEY_A));
  assert(!(ui_card_input(&r15,6,&sel,KEY_LEFT)&KEY_LEFT));
  assert(!(ui_card_input(&r15,6,&sel,KEY_RIGHT)&KEY_RIGHT));
  ui_card_mark_drawn(&r15,6,sel);
  assert((ui_card_input(&r15,6,&sel,KEY_A)&KEY_A)!=0);
  assert((ui_card_input(&r15,6,&sel,KEY_LEFT)&KEY_LEFT)!=0);
  assert((ui_card_input(&r15,6,&sel,KEY_RIGHT)&KEY_RIGHT)!=0);
  assert((ui_card_input(&r15,6,&sel,KEY_CPAD_LEFT)&KEY_CPAD_LEFT)!=0);
  assert((ui_card_input(&r15,6,&sel,KEY_CPAD_RIGHT)&KEY_CPAD_RIGHT)!=0);
 }

}
'''
with tempfile.TemporaryDirectory() as t:
 p=Path(t);(p/'check.c').write_text(code)
 subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-include','stddef.h','-fsanitize=address,undefined','-I'+str(root/'tests/app/host'),'-I'+str(root/'app/ui'),'-I'+str(root/'include/breadbox'),'-I'+str(root/'platform/3ds'),str(p/'check.c'),str(root/'app/ui/card_scroll.c'),str(root/'app/ui/ui_card_slide.c'),'-lm','-o',str(p/'check')],check=True)
 subprocess.run([str(p/'check')],check=True)
print('Shared list canonical geometry, section navigation, tap/open, repeat, empty/clamped scroll, pause card scroll and touch rows PASS')
