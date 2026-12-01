/* Draw and paginate the shared bottom-screen dialog. */
#include <stdio.h>
#include <string.h>
#include "ui.h"
#include "ui_pause.h"
#include "theme.h"
#include "look_theme.h"
#include "ui_prose.h"

// Dialog text at the text floor, split into pages that end above the bar (UI_DIALOG_LINES lines a page).
// Returns the page count; draws page `page` when draw is true.
static int ui_dialog_flat_text(const char *s, int page, bool draw)
{
	int lines = ui_wrap_lines(s, UI_DIALOG_TEXT_W, UI_DIALOG_TEXT_X, UI_DIALOG_TEXT_Y, UI_DIALOG_LINE,
		page * UI_DIALOG_LINES, draw ? UI_DIALOG_LINES : 0, theme()->help_text);
	return lines ? (lines + UI_DIALOG_LINES - 1) / UI_DIALOG_LINES : 1;
}
int ui_dialog_pages(const char *text)
{
 if(!text || !*text)return 1;
 if(!theme_is_room())return ui_dialog_flat_text(text,0,false);
 int lines=ui_room_card_text_lines(text);
 return (lines+UI_ROOM_CARD_ROWS-1)/UI_ROOM_CARD_ROWS;
}

void ui_dialog_body(const char *title,const char *scope,const char *text,int page)
{
 if(theme_is_room())ui_room_card_text(title,scope,text,page);
 else {
  ui_menu_backdrop();ui_menu_header(title,scope);
  ui_dialog_flat_text(text?text:"",page,true);
 }
}
void ui_dialog_draw_page(const char *title,const char *scope,const char *text,int page,const ui_button_t *bar,int n)
{
 char counter[24];
 int pages=ui_dialog_pages(text);
 scope=NULL;   /* no scope word ("BreadBox", the game): the page counter only, when there are pages */
 if(pages>1){snprintf(counter,sizeof(counter),"%d / %d",page+1,pages);scope=counter;}
 ui_dialog_body(title,scope,text,page);
 ui_trace_dialog(title,text,page);
 ui_bar_draw(bar,n);
}
void ui_dialog_draw(const char *title,const char *scope,const char *text,const ui_button_t *bar,int n)
{ui_dialog_draw_page(title,scope,text,0,bar,n);}
typedef struct { const char *text; int percent; } progress_sheet;
static void room_progress_art(void *ud)
{
 const progress_sheet *p=ud;
 const float w=UI_CARD_X+UI_CARD_W-UI_CARD_RIGHT-UI_CARD_TEXT_X;
 const float base=UI_ROOM_CARD_RULE_Y+UI_CARD_ROW;
 const ui_prose_t *lines=ui_prose_layout(p->text,w);   /* wrapped once per message, not every frame */
 if(!lines)ui_wrap_lines(p->text,w,UI_CARD_TEXT_X,UI_PAPER_TOP(base,UI_TEXT_FLOOR),UI_CARD_ROW,
                         UI_LOOK_ZERO,UI_ROOM_CARD_ROWS-UI_LOOK_TWO,theme_room(theme())->ink);
 else for(int i=UI_LOOK_ZERO;i<lines->n && i<UI_ROOM_CARD_ROWS-UI_LOOK_TWO;i++) {
  char line[UI_ROOM_PROSE_LINE];
  ui_prose_line(lines,i,line,sizeof(line));
  ui_text_ex(NULL,UI_CARD_TEXT_X,UI_PAPER_TOP(base,UI_TEXT_FLOOR)+i*UI_CARD_ROW,UI_TEXT_FLOOR,theme_room(theme())->ink,UI_LOOK_ZERO,line);
 }
 if(p->percent<UI_LOOK_ZERO)return;
 const float bar=base+UI_CARD_ROW;
 const float fill=w*fminf(p->percent,UI_PROGRESS_PERCENT_MAX)/UI_PROGRESS_PERCENT_MAX;
 C2D_DrawRectSolid(UI_CARD_TEXT_X,bar,UI_CARD_Z_SELECT,w,UI_PROGRESS_BAR_HEIGHT,theme()->section_line);
 C2D_DrawRectSolid(UI_CARD_TEXT_X,bar,UI_CARD_Z_SELECT+UI_Z_STEP,fill,UI_PROGRESS_BAR_HEIGHT,theme()->accent[0]);
}
void ui_room_card_progress(const char *title,const char *message,int percent)
{
 progress_sheet paper={message,percent};
 ui_room_card_art(title,room_progress_art,&paper);
}
