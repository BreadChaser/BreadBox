#include <assert.h>
#include <stdio.h>
#include "ui_card_slide.h"
#include "ui_motion.h"

/* While the paper travels the highlight is the selected row or nothing: never another row standing in for it. */
static void focus_fits(float scroll,int count,int selected)
{
 int focus=ui_room_card_focus(scroll,count,selected);
 assert(focus==selected || focus==-1);
 if(focus<0)return;
 float top=UI_ROOM_CARD_ROWS_Y+(focus-scroll)*UI_CARD_ROW;
 assert(top>=UI_CARD_FOOT_MARGIN-.01f);
 assert(top+UI_CARD_ROW<=UI_ROOM_CARD_BODY_BOTTOM+.01f);
}

static void lengths(void)
{
 /* Folders can display up to 4096 entries plus their scope row. */
 for(int count=1;count<=4097;count++) {
  const float limit=ui_room_card_scroll_limit(count);
  float previous=0;
  for(int row=0;row<count;row++) {
   const float target=ui_room_card_target(row,count);
   if(count<=UI_ROOM_CARD_ROWS || row<UI_ROOM_CARD_FOLLOW_START)assert(target==0);
   else assert(target>previous && target<=limit);
   assert(ui_room_card_focus(target,count,row)==row && ui_room_card_row_whole(target,0,row));   /* settled: whole above the bar, as drawn */
   previous=target;
  }
  assert(previous==limit);
  if(count>UI_ROOM_CARD_ROWS) {
   const float foot=UI_CARD_Y+ui_room_card_height(count)-limit*UI_CARD_ROW;
   assert(fabsf(foot-(BAR_TOP-UI_ROOM_CARD_END_GAP))<.01f);
  }
 }
}

static void travel(flist_t *paper,int count,int selected)
{
 const float start=paper->scroll,target=ui_room_card_target(selected,count);
 for(int i=0;i<=8;i++) {
  ui_room_card_slide(paper,target,i?UI_MOTION_UI_S/8:0);
  const float expected=start+(target-start)*ui_motion_ease(i/8.0f);
  assert(fabsf(paper->scroll-expected)<.001f);
  focus_fits(paper->scroll,count,selected);
 }
 assert(ui_room_card_focus(paper->scroll,count,selected)==selected);
}

int main(void)
{
 const int peek=UI_ROOM_CARD_ROWS_Y+UI_ROOM_CARD_ROWS*UI_CARD_ROW;
 assert(peek<BAR_TOP && peek+UI_CARD_ROW>BAR_TOP);
 assert(BAR_TOP-peek==UI_ROOM_CARD_PEEK);
 lengths();
 for(int count=8;count<=64;count++) {
  flist_t sheet={.init=true};
  for(int row=0;row<count;row++)travel(&sheet,count,row);
  for(int row=count-2;row>=0;row--)travel(&sheet,count,row);
  travel(&sheet,count,count-1); /* wrap both ways */
  travel(&sheet,count,0);
 }
 /* quick moves outrun the slide (one frame per press, every list length, both ways): the selected row is whole on
    the sheet every frame, then the sheet settles where the slide would put it */
 for(int count=8;count<=64;count++)for(int start=0;start<count;start++)for(int dir=-1;dir<=1;dir+=2) {
  flist_t quick={0};
  ui_room_card_follow(&quick,start,count,0);quick.init=true;
  int row=start;
  for(int press=0;press<6 && row+dir>=0 && row+dir<count;press++) {
   row+=dir;ui_room_card_follow(&quick,row,count,1/60.0f);
   assert(ui_room_card_focus(quick.scroll,count,row)==row);
  }
  for(int frame=0;frame<60;frame++){ui_room_card_follow(&quick,row,count,1/60.0f);assert(ui_room_card_focus(quick.scroll,count,row)==row);}
  assert(fabsf(quick.scroll-ui_room_card_target(row,count))<.001f);
 }
 flist_t sheet={.init=true};
 ui_room_card_slide(&sheet,3,UI_MOTION_UI_S/2);
 float mid=sheet.scroll;
 ui_room_card_slide(&sheet,0,0);
 assert(mid==sheet.scroll);
 ui_room_card_slide(&sheet,0,UI_MOTION_UI_S);
 assert(sheet.scroll==0);
 puts("Room sheet: peek and exposed paper edge, every card length and row, travel in both directions and wrap PASS");
}
