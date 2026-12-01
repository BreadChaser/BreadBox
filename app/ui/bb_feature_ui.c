#include "page_turn.h"
#include "platform_video.h"
#include "app_input.h"
#include "ui_list.h"
#include "ui_pause.h"
#include "cold_code.h"
#include "ui.h"
#include "uisound.h"
#include "libui.h"
#include "look_theme.h"
#include "app_main.h"
#include "bb_feature_ui.h"
#include "ui_format.h"
#include "bb_pause.h"
#include "bb_settings.h"
#include "devtools.h"
#include "ui_words.h"
#include "cold_code.h"
#include <stdio.h>
#include "bb_text.h"
bb_controls bb_active_controls;
void bb_controls_device_open(bb_controls *c,const char *sys,const char *key,bool shoulders) {
 const uint32_t keys[]={KEY_A,KEY_B,KEY_X,KEY_Y,KEY_L,KEY_R,g_new3ds?KEY_ZL:0,g_new3ds?KEY_ZR:0,KEY_START,KEY_SELECT,KEY_UP|KEY_CPAD_UP,KEY_DOWN|KEY_CPAD_DOWN,KEY_LEFT|KEY_CPAD_LEFT,KEY_RIGHT|KEY_CPAD_RIGHT};
 bb_controls_open(c,sys,key,g_new3ds?BB_NEW:BB_OLD,keys,shoulders);
}
static flist_t feature_list;
static int feature_row;
static bb_controls *controls;
static const bb_cheat_ops *cheat_ops;
static const char *feature_notice;
static ui_button_t feature_bar[]={
 {KEY_B,"Back",UI_ICON_BACK,false},{KEY_A,"Change",UI_ICON_OPEN,false},{KEY_X,"Reset / Add",UI_ICON_RESET,false}
};
static bool feature_game;   /* opened from the pause card: the paused game stays on the top screen */
static const char *controls_error(void)
{return bb_profile_writable(&controls->profile)?"Could not save controls":UI_SETTINGS_UNAVAILABLE;}
static const char *feature_label(int row,void *unused) {
 (void)unused;
#ifdef BB_RETRO_SPEED
 if(controls)return bb_controls_label(controls,bb_controls_row_at(controls,(unsigned)row));
#else
 if(controls)return controls->profile.schema[bb_controls_row_at(controls,(unsigned)row)].label;
#endif
 if(row>=cheat_ops->count())return "Add cheat";
 const char *name=cheat_ops->label(row);   /* the whole name: a long one scrolls on the selected row, whatever the rows above say */
 return row==feature_row || !row || ui_text_width(NULL,UI_CARD_ROW_SIZE,name)<=UI_CARD_W/UI_LOOK_TWO?name:bb_cheat_fold(name,cheat_ops->label(row-1));
}
/* What the top screen's description box shows for the focused row: the code's kind and its whole description.
 * false: no cheat is focused (the Add row, or a mapping list). */
BB_MENU_CODE bool bb_cheats_focus_text(const char **kind,const char **text) {
 if(controls || !cheat_ops || feature_row>=cheat_ops->count())return false;
 *kind=cheat_ops->note?cheat_ops->note(feature_row):NULL;*text=cheat_ops->label(feature_row);return true;
}
static const char *feature_value(int row,void *unused) {
 (void)unused;
 if(controls)return bb_controls_value(controls,bb_controls_row_at(controls,(unsigned)row));
 return row<cheat_ops->count()?cheat_ops->value(row):">";
}
/* the focused mapping's description for the top screen (NULL: the label says it all) */
BB_MENU_CODE static const char *feature_desc(void) {
 if(!controls)return NULL;
 const char *key=controls->profile.schema[bb_controls_row_at(controls,(unsigned)feature_row)].key;
 return !strcmp(key,"pause")?bb_text("app.hotkey_pause"):!strcmp(key,"quick_save")?bb_text("app.hotkey_save"):!strcmp(key,"quick_load")?bb_text("app.hotkey_load"):NULL;
}
static void feature_top(void *);
static void feature_bottom(void *);
static bool run_pages(bool game);
/* The pages read their description texts from the table, which is open while they are. */
static bool run(bool game){bb_text_open();bool r=run_pages(game);bb_text_close();return r;}
static bool run_pages(bool game) {
 feature_row=0;feature_list.init=false;feature_notice=controls && !bb_profile_writable(&controls->profile)?UI_SETTINGS_UNAVAILABLE:NULL;feature_game=game;ui_swap_enter();
 /* the bar says what A and X do here: a cheat is switched on or off; X adds one (or resets a mapping) */
 feature_bar[1].label=controls?"Change":"On / Off";feature_bar[1].icon=controls?UI_ICON_CHANGE:UI_ICON_TOGGLE;
 feature_bar[2].label=controls?"Use default":"Add code";feature_bar[2].icon=controls?UI_ICON_RESET:UI_ICON_PLUS;
 while(aptMainLoop()) {
  if(dev_tick(game))return true;
  if(dev_ui_pending())return false;
  input_poll();int n=controls?(int)bb_controls_rows_shown(controls):cheat_ops->count()+1;
  u32 k=ui_card_input(&feature_list,n,&feature_row,ui_bar_input(feature_bar,3,input_keys_down()));
  k=ui_swap_keys(k,UI_SWAP_MENU);
  if(k&KEY_B) {
   ui_page_navigate(controls ? PAGE_CONTROLS_BACK : PAGE_CHEATS_BACK);
   return false;
  }
  /* L / R jump through a long list: a screenful, or a tenth of it when that is more (the list of a game can have
   * thousands); the card follows the selection, and nothing here is proportional to the list's length */
  if(!controls && (k&(KEY_L|KEY_R)) && n>UI_CARD_ROWS) {
   int jump=n/10>UI_CARD_ROWS?n/10:UI_CARD_ROWS;
   feature_row=(k&KEY_R)?(feature_row+jump<n?feature_row+jump:n-1):(feature_row>jump?feature_row-jump:0);
   sfx_play(SFX_MOVE);
  }
  /* one sound per press: a mapping changes (value), a cheat flips (toggle), adding opens the keyboard (select) */
  if(k&KEY_X) {
#ifdef BB_RETRO_SPEED
   if(controls){if(!bb_controls_clear(controls,bb_controls_row_at(controls,(unsigned)feature_row))){feature_notice=controls_error();sfx_play(SFX_ERROR);}else{feature_notice=NULL;sfx_play(SFX_VALUE);}}
#else
   if(controls){if(!bb_profile_clear(&controls->profile,bb_controls_row_at(controls,(unsigned)feature_row))){feature_notice=controls_error();sfx_play(SFX_ERROR);}else{feature_notice=NULL;sfx_play(SFX_VALUE);}}
#endif
   else if(cheat_ops->add){sfx_play(SFX_SELECT);feature_notice=cheat_ops->add();}
  } else if(n && (k&(KEY_A|KEY_LEFT|KEY_RIGHT))) {
   if(controls){if(!bb_controls_change(controls,bb_controls_row_at(controls,(unsigned)feature_row),k&KEY_LEFT?-1:1)){feature_notice=controls_error();sfx_play(SFX_ERROR);}else{feature_notice=NULL;sfx_play(SFX_VALUE);}}
   else if(feature_row<cheat_ops->count()){feature_notice=cheat_ops->toggle(feature_row);sfx_play(feature_notice?SFX_ERROR:SFX_TOGGLE);}
   else if((k&KEY_A) && cheat_ops->add){sfx_play(SFX_SELECT);feature_notice=cheat_ops->add();}
  }
  if(controls && bb_profile_writable(&controls->profile) && bb_controls_warning(controls,bb_controls_row_at(controls,(unsigned)feature_row)))feature_notice=bb_controls_warning(controls,bb_controls_row_at(controls,(unsigned)feature_row));
  if(!gspHasGpuRight())return true;
  n=controls?(int)bb_controls_rows_shown(controls):cheat_ops->count()+1;
  if(theme_is_room())ui_card_update(&feature_list,feature_row,n);
  else flist_update(&feature_list,feature_row,n,UI_CARD_ROWS);
  if(!game)music_update();
  ui_begin();ui_page_present(false,feature_top,feature_bottom,NULL);
 }
 return true;
}
bool bb_controls_ui(bb_controls *c,bool game){controls=c;cheat_ops=NULL;ui_page_navigate(PAGE_CONTROLS_OPEN);bool r=run(game);controls=NULL;ui_swap_enter();return r;}
bool bb_cheats_ui(const bb_cheat_ops *ops,bool game){controls=NULL;cheat_ops=ops;if(!ops)return false;ui_page_navigate(PAGE_CHEATS_OPEN);if(ops->enter)ops->enter();bool r=run(game);if(ops->leave)ops->leave();ui_swap_enter();return r;}
const char *bb_cheats_keyboard(bb_cheats *c) {
 char name[129]="",code[1024]="";SwkbdState kb;
 swkbdInit(&kb,SWKBD_TYPE_QWERTY,2,128);swkbdSetHintText(&kb,"Cheat name");
 if(swkbdInputText(&kb,name,sizeof(name))!=SWKBD_BUTTON_CONFIRM)return NULL;
 swkbdInit(&kb,SWKBD_TYPE_QWERTY,2,1023);swkbdSetHintText(&kb,"Core cheat code (use + between codes)");
 if(swkbdInputText(&kb,code,sizeof(code))!=SWKBD_BUTTON_CONFIRM)return NULL;
 return bb_cheats_add(c,name,code)?"Code added. Press A on it to turn it on.":c->refused?c->refused:"Could not add the code. Check the name, the code and the SD card.";
}
#include "components/features.inc"
