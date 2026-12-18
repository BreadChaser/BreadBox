#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "page_turn.h"
#include "cold_code.h"
#include "app_version.h"
#include "app_config.h"
#include "app_log.h"
#include "app_input.h"
#include "devtools.h"
#include "platform_video.h"
#include "uisound.h"
#include "ui.h"
#ifdef __3DS__
#include "r15_screens.h"
#endif
#include "ui_pause.h"
#include "ui_card_scroll.h"
#include "ui_fixture.h"
#include "ui_trace.h"
#include "bb_settings.h"
#include "bb_update.h"
#include "whatsnew.h"
#include "whatsnew_text.h"

static void (*room_present)(void (*)(void *));
typedef struct {ui_fit_line *lines;int count;flist_t *list;ui_card_scroll_t scroll;} notes_card;
static notes_card *current;
static notes_card notes;
static const ui_button_t bar[]={ {KEY_A,"Done",UI_ICON_CHECK,false} };

/* Copy one highlight to each ruled line; generation already enforces the width. */
static PSX3D_COLD int prepare(char *text,ui_fit_line *out)
{
 int count=0;char *next;
 for(char *s=text;*s;s=next+1) {
  next=strchr(s,'\n');
  if(next)*next=0;
  bool fits=strlen(s)<UI_FIT_LINE_MAX && ui_text_width(NULL,UI_CARD_ROW_SIZE,s)<=
     UI_CARD_X+UI_CARD_W-UI_CARD_RIGHT-UI_CARD_TEXT_X-UI_CARD_NUDGE;
  if(fits && out)strcpy(out[count],s);
  if(next)*next='\n';
  if(!fits)return 0;
  count++;
  if(!next)break;
 }
 return count;
}

#ifndef __3DS__
static PSX3D_COLD void row(int i,void *ud,ui_card_row_t *r)
{notes_card *c=ud;r->label=c->lines[i];}
#endif

#include "components/whatsnew.inc"

static PSX3D_COLD void bottom(void *ud)
{
 (void)ud;notes_card *c=current;
 ui_card_t card={.title=bb_whatsnew_title()};
#ifdef BB_UI_FIXTURES   /* the dev remote's status names this screen (the room's own present draws no trace of its own) */
 ui_trace_begin(card.title,c->count,0,0);
 ui_trace_button(KEY_A,"Done",0,0,0,0);
#endif
 notes_paper(c->list,c->count,-1,&card,bar,1);
}

static PSX3D_COLD void top(void *ud)
{(void)ud;if(!bb_settings_child_top())ui_menu_top(NULL);}

PSX3D_COLD void bb_whatsnew_prepare(void)
{
 if(notes.lines || !BB_CHANGELOG_HAS_HIGHLIGHTS)return;
 char *text=bb_whatsnew_read_asset();if(!text)return;
 int count=prepare(text,NULL);
 ui_fit_line *lines=count?calloc((size_t)count,sizeof(*lines)):NULL;
 if(lines) {
  prepare(text,lines);
  notes=(notes_card){.lines=lines,.count=count};
 }
 free(text);
}

PSX3D_COLD void bb_whatsnew_exit(void)
{free(notes.lines);notes=(notes_card){0};}

PSX3D_COLD const char *bb_whatsnew_label(void){return "What's new";}

PSX3D_COLD void bb_whatsnew_open(void)
{
 if(config_in_game() || !notes.lines)return;
 flist_t list={0};notes_card c=notes;c.list=&list;
#ifdef BB_UI_FIXTURES
 ui_fit_line fixture[12];int n=ui_fixture_notes();
 if(n){for(int i=0;i<n;i++)snprintf(fixture[i],sizeof(fixture[i]),"Highlight %d",i+1);c.lines=fixture;c.count=n;}
#endif
 current=&c;log_printf("whatsnew: opened %s (%d lines)\n",BB_CHANGELOG_VERSION,c.count);
 ui_page_navigate(room_present ? PAGE_NOTES_AUTO : PAGE_NOTES_OPEN);
 ui_swap_enter();
 bool presented=false, done=false;
 while(aptMainLoop()) {
  if(dev_tick(false) || dev_ui_pending())break;
  input_poll();
#ifdef __3DS__
  u32 k=ui_swap_keys(r15_bar_card_touch(bar,1,false,0,NULL,input_keys_down()),UI_SWAP_MENU);
#else
  u32 k=ui_swap_keys(ui_bar_input(bar,1,input_keys_down()),UI_SWAP_MENU);
#endif
  if(presented && (k&(KEY_A|KEY_B))){sfx_play(SFX_SELECT);done=true;break;}   /* never closed unseen: a press before its first frame is dropped */
  ui_card_scroll_input(&c.scroll,c.list,c.count,k,input_contact());
  music_update();
  if(gspHasGpuRight()) {
   if(room_present)room_present(bottom);else {ui_begin();ui_page_present(false,top,bottom,&c);}
   if(!presented){presented=true;(void)bb_whatsnew_take();}
  }
 }
 if(done && aptMainLoop())ui_page_navigate(PAGE_NOTES_BACK);
 current=NULL;log_printf("whatsnew: closed\n");
}

PSX3D_COLD bool bb_whatsnew_waiting(void){return notes.lines && bb_whatsnew_due();}

PSX3D_COLD void bb_whatsnew_room(int screen,bool ready,void (*present)(void (*)(void *)))
{
 room_present=present;
 if(screen==DEV_UI_WHATSNEW || (ready && bb_whatsnew_waiting()))bb_whatsnew_open();
 room_present=NULL;   /* only this opening is the room's own card: from Settings > Updates the page turns like every other */
}
