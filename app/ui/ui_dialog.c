/* Draw and paginate the shared bottom-screen dialog. */
#include <stdio.h>
#include <string.h>
#include "ui.h"
#include "ui_pause.h"
#include "theme.h"
#include "look_theme.h"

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
/* A question as a list (ui_confirm_pick_n): the shared card with its rows, then the bar's own buttons. */
void ui_dialog_card(const flist_t *f,int n,int sel,void (*row)(int,void *,ui_card_row_t *),void *ud,const char *title,const ui_button_t *bar,int nbar)
{ui_card_t card={.title=title};ui_card_draw(f,n,sel,row,ud,&card);ui_bar_draw(bar,nbar);}
void ui_dialog_draw(const char *title,const char *scope,const char *text,const ui_button_t *bar,int n)
{ui_dialog_draw_page(title,scope,text,0,bar,n);}
