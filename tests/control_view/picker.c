#include <assert.h>
#include <stdio.h>
#include "r15_picker.h"

static void check(const r15_picker *p)
{
 int ticks=0,marks=0;
 for(int i=0;i<p->list.visible_rows;i++) {
  int n=r15_pick_index(p,i);
  assert(n>=0 && n<p->count);
  ticks+=n==p->checked;
  marks+=n==p->focus;
  for(int j=0;j<i;j++)assert(n!=r15_pick_index(p,j));
  r15_rect b=p->list.row_band[i];
  assert(r15_list_hit(&p->list,b.x,b.y)==i);
  assert(r15_list_hit(&p->list,b.x+b.w-1,b.y+b.h-1)==i);
  assert(r15_list_hit(&p->list,b.x+b.w,b.y)==-1);
 }
 assert(marks==1 && ticks==(p->checked>=0));
}

int main(void)
{
 r15_picker p;
 for(int x=0;x<320;x++)for(int y=0;y<240;y+=239) {
  r15_pick_open(&p,x,y,21,30,0);
  assert(p.card.x>=4 && p.card.x+p.card.w<=316);
  assert(p.card.y>=4 && p.card.y+p.card.h<=236);
  assert(p.side>0?p.card.x+p.card.w<=x-21:p.card.x>=x+21);
  assert(p.tip_y>p.card.y && p.tip_y<p.card.y+p.card.h);
  assert(r15_pick_down(&p,x,y)==R15_PICK_CANCEL);
  assert(r15_pick_up(&p)==R15_PICK_STAY);
 }
 for(int n=1;n<=42;n++)for(int c=-1;c<n;c++) {
  r15_pick_open(&p,251,101,21,n,c);
  assert(p.card.x==20 && p.card.w==201);
  for(int i=0;i<2*n;i++) {
   check(&p);
   r15_pick_move(&p,i<n?-1:1);
  }
  r15_pick_move(&p,7);check(&p);
  r15_pick_move(&p,-7);check(&p);
 }
 r15_pick_open(&p,251,101,21,30,0);
 assert(r15_pick_down(&p,50,180)==R15_PICK_STAY && p.focus==6);
 assert(r15_pick_up(&p)==R15_PICK_CHOOSE);
 assert(r15_pick_up(&p)==R15_PICK_STAY);
 r15_pick_down(&p,50,180);
 r15_pick_drag(&p,50,107);
 assert(p.first==4);
 check(&p);
 assert(r15_pick_up(&p)==R15_PICK_STAY);
 r15_pick_down(&p,50,120);
 r15_pick_drag(&p,319,120);
 r15_pick_drag(&p,50,120);
 assert(r15_pick_up(&p)==R15_PICK_STAY);
 puts("picker: anchors, hits, pinned tick, wrap, paging and drag passed");
}
