#include <assert.h>
#include <stdbool.h>
#include "cold_code.h"
#undef PSX3D_COLD
#define PSX3D_COLD
bool gspHasGpuRight(void);
#include "../../app/ui/whatsnew_ui.c"
#include "card_advance.h"
#include "ui_card_slide.h"
static unsigned font_index;
float ui_text_width(C2D_Font font,float size,const char *s)
{(void)font;float width=0;for(;*s;s++)width+=advance[font_index][(unsigned char)*s];return width*size;}
static float measured(const char *s,float size,void *ud){(void)ud;return ui_text_width(NULL,size,s);}
/* The input policy delegates repeat and motion to these shared list operations. */
u32 ui_list_input(const flist_t *f,int n,int *sel,u32 keys,bool horizontal)
{(void)f;(void)sel;assert(n==-1);assert(!horizontal);return keys;}
u32 ui_list_input_wrap(const flist_t *f,int n,int *sel,u32 keys,bool horizontal)
{return ui_list_input(f,n,sel,keys,horizontal);}
static bool room;
bool theme_is_room(void){return room;}
void ui_card_readonly_scroll(flist_t *f,float sel,int n,bool dragging)
{
 (void)n;
 (void)dragging;
 if(room)ui_room_card_slide(f,sel,UI_MOTION_UI_S);
 else f->scroll=sel;
 f->init=true;
}
static void long_notes(void)
{
 assert(rename("long-notes.txt","romfs:/gfx/whatsnew.txt")==0);
 bb_whatsnew_prepare();
 int count=notes.count;
 assert(count==64);
 ui_fit_line *lines=notes.lines;

 for(int look=0;look<2;look++) {
  room=look;
  flist_t list={0};
  ui_card_scroll_t scroll={0};
  input_contact_t touch={0};
  for(int i=0;i<count/2;i++)ui_card_scroll_input(&scroll,&list,count,KEY_DOWN,touch);
  for(int i=0;i<count/2;i++)ui_card_scroll_input(&scroll,&list,count,KEY_CPAD_DOWN,touch);
  int last=(int)list.scroll+UI_CARD_ROWS-1;
  if(room) {
   int first;
   ui_room_card_visible(list.scroll,count,&first,&last);
   assert(ui_room_card_row_whole(list.scroll,0,last));
  }
  assert(last==count-1 && !strcmp(lines[last],"Highlight 64"));
 }
 room=false;
 bb_whatsnew_exit();
}
int main(void)
{
 for(font_index=0;font_index<sizeof(advance)/sizeof(*advance);font_index++) {
 bb_whatsnew_prepare();
 assert(notes.count>0);
 for(int i=0;i<notes.count;i++) {
  char fitted[UI_FIT_LINE_MAX];bool cut;
  float size=ui_fit_bounded(notes.lines[i],UI_CARD_ROW_SIZE,UI_CARD_ROW_SIZE,
   UI_CARD_X+UI_CARD_W-UI_CARD_RIGHT-UI_CARD_TEXT_X-UI_CARD_NUDGE,measured,NULL,fitted,sizeof(fitted),&cut);
  assert(!cut && size==UI_CARD_ROW_SIZE && !strcmp(fitted,notes.lines[i]));
 }
 bb_whatsnew_exit();
 }
 font_index=0;
 long_notes();
 char text[]="One change\nAnother change\nThird change";ui_fit_line lines[3];
 assert(prepare(text,lines)==3);assert(!strcmp(lines[0],"One change"));assert(!strcmp(lines[2],"Third change"));
 char longline[128];memset(longline,'W',sizeof(longline)-1);longline[127]=0;assert(!prepare(longline,NULL));
 flist_t list={0};ui_card_scroll_t scroll={0};input_contact_t touch={0};
 for(int i=0;i<20;i++)ui_card_scroll_input(&scroll,&list,12,KEY_DOWN,touch);
 assert(scroll.top==6 && list.scroll==6 && list.lift[6]==0);
 ui_card_scroll_input(&scroll,&list,12,KEY_CPAD_UP,touch);assert(scroll.top==5);
 for(int i=0;i<20;i++)ui_card_scroll_input(&scroll,&list,12,KEY_UP,touch);
 assert(scroll.top==0);
 touch=(input_contact_t){UI_CARD_TEXT_X,UI_CARD_ROWS_Y+UI_CARD_ROW*4,true,true};
 ui_card_scroll_input(&scroll,&list,12,0,touch);touch.down=false;touch.y-=UI_CARD_ROW*3;
 ui_card_scroll_input(&scroll,&list,12,0,touch);assert(scroll.top==3);
 touch.held=false;assert(ui_card_scroll_input(&scroll,&list,12,KEY_A|KEY_B,touch)==(KEY_A|KEY_B));assert(!scroll.dragging);
 ui_card_scroll_input(&scroll,&list,3,KEY_DOWN,touch);assert(!scroll.top && !list.scroll);
 puts("One highlight per line; button, Circle Pad and drag scroll bounds: PASS");
}
