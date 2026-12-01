// The Room game card: which letters its tabs show, where each tab is, what a touch in the tab column opens,
// and the selected game's two facts. components/shelf_card.inc draws them and the row's bars
// from the same geometry. Only letters that have games get a tab, so every tab goes somewhere.
#include <math.h>
#include <time.h>
#include "playlog.h"
#include <citro2d.h>
#include "shelf.h"
#include "ui.h"
#include "libui.h"
#include "ui_style.h"
#include "ui_format.h"
#include "ui_card_internal.h"
#include "library_model.h"
#include "cold_code.h"
#include "theme.h"
#include "ui_marquee.h"
#include "ui_pause.h"

PSX3D_COLD bool shelf_card_letters_on(const shelf_view *v)
{
 bool out=v->pto==1 || v->pull>UI_LOOK_OUT_THRESHOLD;
 return v->level==SHELF_ONE && !out && v->sort==SHELF_SORT_AZ && v->rows[v->row].n>0;
}

static PSX3D_COLD void letters_of(const shelf_view *v, shelf_card_letters_t *l)
{
 const shelf_row *row=&v->rows[v->row];
 int first[BB_LETTERS],current=bb_library_letter(row->box[v->sel[v->row]].title);
 bb_library_letters(row,first);
 l->n=l->cur=0;
 for(int i=0;i<BB_LETTERS;i++) {
  if(first[i]<0)continue;
  if(i==current)l->cur=l->n;
  l->letter[l->n]=i;l->game[l->n++]=first[i];
 }
 l->shown=l->n<UI_LETTERS_SHOWN?l->n:UI_LETTERS_SHOWN;
 int from=l->cur-l->shown/2;
 l->from=from<0?0:from>l->n-l->shown?l->n-l->shown:from;
}

static PSX3D_COLD void letter_name(int letter, char name[2])
{
 name[0]=letter==BB_LETTER_OTHER?'#':(char)('A'+letter-1);
 name[1]=0;
}

// The i-th tab as drawn (card coordinates): the current letter's tab starts UI_ROOM_TAB_RAISE further left.
static PSX3D_COLD void letter_cell(int i, bool current, float *x, float *y, float *w, float *h)
{
 *x=current?UI_ROOM_TAB_LEFT:UI_ROOM_TAB_X;*y=UI_ROOM_TAB_Y+i*UI_ROOM_TAB_H+UI_ROOM_TAB_GAP;   // the cut above it is not the tab
 *w=UI_CARD_X+UI_CARD_W-*x;*h=UI_ROOM_TAB_H-UI_ROOM_TAB_GAP;
}

// "Played 12 h 30 min" and "Last played Nov 18" (a year when not this one), or "Not played yet": lines written.
// Play time shows whenever there is some, with or without a day; a day from before the 3DS (a console whose
// clock was never set) is not written.
PSX3D_COLD int shelf_card_facts(const shelf_box *b, time_t now, char lines[2][UI_ROOM_FACTS_MAX])
{
 const bool day=b->last>=UI_CLOCK_EARLIEST;
 lines[0][0]=lines[1][0]=0;
 if(!b->seconds && !day){snprintf(lines[0],UI_ROOM_FACTS_MAX,"Not played yet");return 1;}
 int n=0;
 char t[32];
 if(b->seconds || b->last){ui_format_time(t,sizeof(t),b->seconds);snprintf(lines[n++],UI_ROOM_FACTS_MAX,"Played %s",t);}
 if(day){ui_format_day(t,sizeof(t),(time_t)b->last,now>=UI_CLOCK_EARLIEST?now:0);snprintf(lines[n++],UI_ROOM_FACTS_MAX,"Last played %s",t);}
 return n;
}

// The facts as the card shows them: formatted again only when the play time, the day or today changes (not per
// frame; the Old formats nothing while the selection rests).
PSX3D_COLD int shelf_card_facts_shown(const shelf_box *b, time_t now, const char **one, const char **two)
{
 static struct { long long seconds, last, today; int n; bool set; char lines[2][UI_ROOM_FACTS_MAX]; } c;
 const long long today=(long long)PLAYLOG_DAY(now);
 if(!c.set || c.seconds!=(long long)b->seconds || c.last!=(long long)b->last || c.today!=today) {
  c.n=shelf_card_facts(b,now,c.lines);
  c.seconds=(long long)b->seconds;c.last=(long long)b->last;c.today=today;c.set=true;
 }
 *one=c.lines[0];*two=c.lines[1];
 return c.n;
}

// The selected game's title line: one line, its own size down to the title floor, and scrolling sideways inside
// its box when even that does not fit (ui_marquee.h). Measured when the game or its title changes, never per frame.
static ui_marquee_t title_line;
PSX3D_COLD const ui_marquee_t *shelf_card_title(const shelf_view *v)
{
 const shelf_row *row=&v->rows[v->row];
 const shelf_box *b=v->level==SHELF_ONE && row->n?&row->box[v->sel[v->row]]:NULL;
 char who[UI_MARQUEE_KEY];
 snprintf(who,sizeof(who),"%.16s:%d:%.200s",b && b->system?b->system->id:"",b?b->row:0,b?b->key:"");   /* the row: two discs share a key */
 ui_marquee_set(&title_line,who,libui_font(),b?b->title:"",UI_CARD_TITLE_SIZE,UI_CARD_TITLE_MIN,UI_ROOM_TITLE_W1,v->t);
 return &title_line;
}

#include "components/shelf_card.inc"

// A touch (card coordinates) on a tab as drawn: that tab's letter's first game. Anywhere else in the tab column, from
// a raised tab's edge rightwards and from the first tab's top down to the action bar, off the sheet's edge too (a
// cut between tabs, under the last one, beyond the paper): LETTER_STRIP_EMPTY, so it never opens the game.
// Elsewhere: -1.
PSX3D_COLD int shelf_card_letter_hit(const shelf_view *v, float x, float y)
{
 if(!shelf_card_letters_on(v) || x<UI_ROOM_TAB_LEFT || y<UI_ROOM_TAB_Y)return -1;
 shelf_card_letters_t l;
 letters_of(v,&l);
 for(int i=0;i<l.shown;i++) {
  float cx,cy,w,h;
  letter_cell(i,l.from+i==l.cur,&cx,&cy,&w,&h);
  if(x>=cx && x<cx+w && y>=cy && y<cy+h)return l.game[l.from+i];
 }
 return LETTER_STRIP_EMPTY;
}
