/* Linked into the calling overlay. All geometry and touch coordinates are screen pixels. */
#include "r15_picker.h"
#include "r15_list_geometry.inc"

static int bound(int v,int low,int high){return v<low?low:v>high?high:v;}

static bool pinned(const r15_picker *p)
{
 return p->checked>=0 && (p->checked<p->first || p->checked>=p->first+p->list.visible_rows);
}

int r15_pick_index(const r15_picker *p,int row)
{
 if(row<0 || row>=p->list.visible_rows)return -1;
 if(pinned(p))return row?p->first+row-1:p->checked;
 return p->first+row;
}

static int last(const r15_picker *p)
{
 int n=p->count-p->list.visible_rows;
 return n+(p->checked>=0 && p->checked<n);
}

static void reveal(r15_picker *p)
{
 if(p->focus<p->first)p->first=p->focus;
 while(p->focus>r15_pick_index(p,p->list.visible_rows-1) && p->first<last(p))p->first++;
}

void r15_pick_open(r15_picker *p,int x,int y,int radius,int count,int checked)
{
 *p=(r15_picker){.count=count,.checked=checked,.pressed=-1,.side=x>=R15_SCREEN_W/2?1:-1};
 if(count<=0)return;
 int rows=bound(count,1,R15_PICK_ROWS);
 int h=rows*R15_PICK_PITCH+63;
 int top=bound((R15_SCREEN_H-h)/2-1,4,R15_SCREEN_H-h-4);
 int edge=x-p->side*(radius+R15_PICK_TIP);
 int width=bound((p->side>0?edge:R15_SCREEN_W-edge)-4,1,201);
 int left=p->side>0?edge-width:edge;
 /* Keep rows and anchor fixed. Reserve a second footer line even when
  * the focused choice has no swap or hold note. */
 p->card=(r15_rect){left,top,width,h+R15_PICK_NOTE_H};
 p->tip_y=bound(y,top+10,top+h-10);
 r15_list_geo *g=&p->list;
 g->visible_rows=rows;
 g->row_height=R15_PICK_PITCH;
 g->area=(r15_rect){left+R15_PICK_PAD,top+R15_PICK_HEADER,width-R15_PICK_PAD-R15_PICK_GUTTER,rows*R15_PICK_PITCH};
 for(int i=0;i<rows;i++)
  g->row_band[i]=(r15_rect){g->area.x,g->area.y+i*R15_PICK_PITCH,g->area.w,R15_PICK_PITCH};
 p->focus=bound(checked,0,count-1);
 p->first=bound(p->focus-rows/2,0,last(p));
 reveal(p);
}

void r15_pick_move(r15_picker *p,int delta)
{
 if(!p->count)return;
 p->pressed=-1;
 p->focus=(p->focus+delta%p->count+p->count)%p->count;
 reveal(p);
}

r15_pick_result r15_pick_down(r15_picker *p,int x,int y)
{
 p->pressed=-1;
 if(!r15_rect_contains(&p->card,x,y))return R15_PICK_CANCEL;
 int row=r15_list_hit(&p->list,x,y);
 if(row>=0) {
  p->pressed=p->focus=r15_pick_index(p,row);
  p->start_y=y;
  p->start_first=p->first;
  p->dragging=false;
 } else if(x>=p->card.x+p->card.w-R15_PICK_GUTTER && y>=p->list.area.y && y<p->list.area.y+p->list.area.h)
  r15_pick_move(p,y<p->list.area.y+p->list.area.h/2?-1:1);
 return R15_PICK_STAY;
}

void r15_pick_drag(r15_picker *p,int x,int y)
{
 if(p->pressed<0)return;
 int dy=p->start_y-y;
 int row=r15_list_hit(&p->list,x,y);
 if(dy>5 || dy< -5 || r15_pick_index(p,row)!=p->pressed)p->dragging=true;
 if(!p->dragging)return;
 p->first=bound(p->start_first+(dy+(dy<0?-9:9))/R15_PICK_PITCH,0,last(p));
 p->focus=r15_pick_index(p,bound((y-(int)p->list.area.y)/R15_PICK_PITCH,0,p->list.visible_rows-1));
}

r15_pick_result r15_pick_up(r15_picker *p)
{
 bool pick=p->pressed>=0 && !p->dragging;
 p->pressed=-1;
 return pick?R15_PICK_CHOOSE:R15_PICK_STAY;
}

static void scroll_track(const r15_picker *p,const r15_pick_pen *pen)
{
 r15_list_geo track=p->list;
 int x=p->card.x+p->card.w-12,y=track.area.y+15,h=track.area.h-30;
 track.area.x=x-1;
 track.area.w=R15_SCROLL_W;
 track.row_band[0].y=y;
 track.row_height=h/track.visible_rows;
 r15_rect thumb;
 if(!r15_scrollbar_rect(&track,p->count,p->first,&thumb))return;
 pen->rect(x-1,y,R15_SCROLL_W,h,pen->rule);
 pen->rect(thumb.x,thumb.y,thumb.w,thumb.h,pen->ink);
 for(int sign=-1;sign<=1;sign+=2) {
  int tip=sign<0?y-8:y+h+8;
  pen->line(x-4,tip-sign*4,x,tip,pen->ink,2);
  pen->line(x,tip,x+4,tip-sign*4,pen->ink,2);
 }
}

void r15_pick_draw(const r15_picker *p,const r15_pick_pen *pen,const char *glyph,const char *current,
                   const r15_pick_row rows[],const char *footer)
{
 int x=p->card.x,y=p->card.y,w=p->card.w,foot=y+p->card.h-R15_PICK_NOTE_H-32;
 int edge=x+(p->side>0?w:0),ty=p->tip_y;
 uint32_t ink=pen->ink;
 for(int i=0;i<R15_PICK_TIP;i++)
  pen->rect(edge+p->side*(i-2),ty-7+i*7/R15_PICK_TIP,1,15-2*(i*7/R15_PICK_TIP),pen->paper);
 pen->line(edge,ty-7,edge+p->side*R15_PICK_TIP,ty,ink,2);
 pen->line(edge,ty+7,edge+p->side*R15_PICK_TIP,ty,ink,2);
 /* Only short cap names fit the circular badge. Keep the physical
  * direction or touch slot legible beside its assigned action. */
 if(glyph[0] && glyph[1] && glyph[2]) {
  int label=(w-22)/2;
  pen->word(x+9,y+15,label,glyph,ink,false);
  pen->word(x+13+label,y+15,label,current,ink,false);
 } else {
  int r=10;
  if(!pen->hand_drawn)pen->ring(x+11+r,y+15,r,ink,1);
  pen->word(x+11+r,y+15,2*r-3,glyph,ink,true);
  pen->word(x+20+2*r,y+15,w-30-2*r,current,ink,false);
 }
 pen->line(x+9,y+30,x+w-9,y+30,pen->rule,1);
 pen->line(x+9,foot,x+w-9,foot,pen->rule,1);
 for(int i=0;i<p->list.visible_rows;i++) {
  r15_rect b=p->list.row_band[i];
  int n=r15_pick_index(p,i),cy=b.y+R15_PICK_PITCH/2;
  if(n==p->focus)pen->mark(b.x,cy-7,b.w,13,n);
  if(n==p->checked) {
   pen->line(x+11,cy,x+16,cy+5,ink,2);
   pen->line(x+16,cy+5,x+25,cy-5,ink,2);
   if(pinned(p))pen->line(b.x,cy+9,b.x+b.w,cy+9,pen->rule,1);
  }
  if(rows[i].hold) {
   int cx=b.x+b.w-8;
   pen->ring(cx,cy,5,ink,1);
   pen->line(cx,cy-3,cx,cy,ink,1);
   pen->line(cx,cy,cx+3,cy+2,ink,1);
  }
  pen->word(x+29,cy,b.w-22-(rows[i].hold?16:0),rows[i].label,ink,false);
 }
 scroll_track(p,pen);
 if(footer)pen->word(x+10,y+p->card.h-13,w-20,footer,ink,false);
}
