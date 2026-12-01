/* Read-only ruled cards use the shared repeat, sheet and touch motion. */
#include "ui_card_scroll.h"
#include "ui_card_slide.h"
#include "ui_pause.h"
#include "cold_code.h"
#include "look_theme.h"

PSX3D_COLD u32 ui_card_scroll_input(ui_card_scroll_t *s,flist_t *list,int rows,u32 keys,input_contact_t touch)
{
 bool room=theme_is_room();
 int unused=0;
 float limit=room?ui_room_card_scroll_limit(rows):fmaxf(0,rows-UI_CARD_ROWS);
 keys=ui_list_input(list,-1,&unused,keys&~KEY_TOUCH,false);
 if(keys&(KEY_UP|KEY_CPAD_UP))s->top--;
 if(keys&(KEY_DOWN|KEY_CPAD_DOWN))s->top++;
 if(touch.down && touch.x>=UI_CARD_X && touch.x<UI_CARD_X+UI_CARD_W &&
    touch.y>=(room?UI_CARD_Y:UI_CARD_ROWS_Y) && touch.y<(room?BAR_TOP:UI_CARD_ROWS_Y+UI_CARD_ROWS*UI_CARD_ROW)) {
  s->dragging=true;s->drag_y=touch.y;s->drag_top=room?list->scroll:s->top;
 }
 if(s->dragging && touch.held) {
  const float offset=(s->drag_y-touch.y)/(float)UI_CARD_ROW;
  s->top=s->drag_top+(room?offset:roundf(offset));
 }
 if(!touch.held)s->dragging=false;
 if(s->top<0)s->top=0;if(s->top>limit)s->top=limit;
 ui_card_readonly_scroll(list,s->top,rows,s->dragging);
 return keys;
}
