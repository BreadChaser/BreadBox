#include "page_turn.h"
#include "platform_video.h"
#include "app_input.h"
#include "ui_list.h"
#include "ui_pause.h"
#include "cold_code.h"
#include "ui.h"
#ifdef __3DS__
#include "r15_screens.h"
#endif
#include "uisound.h"
#include "libui.h"
#include "look_theme.h"
#include "app_main.h"
#include "bb_feature_ui.h"
#include "controls_screen.h"
#include "ui_format.h"
#include "bb_pause.h"
#include "bb_settings.h"
#include "settings_turn.h"
#include "devtools.h"
#include "ui_words.h"
#include "cold_code.h"
#include <stdio.h>
#include <stdlib.h>
#include "bb_text.h"
#if BB_PROGRESS_PATHS
#include "bb_paths.h"
#endif
#ifndef BB_HOME_IMAGE_BUILD
bb_controls bb_active_controls;
#if BB_PROGRESS_PATHS
BB_MENU_CODE void bb_controls_device_open_game(bb_controls *c,const bbp_game *game,bool shoulders) {
#else
void bb_controls_device_open(bb_controls *c,const char *sys,const char *key,bool shoulders) {
#endif
 const uint32_t keys[]={KEY_A,KEY_B,KEY_X,KEY_Y,KEY_L,KEY_R,g_new3ds?KEY_ZL:0,g_new3ds?KEY_ZR:0,KEY_START,KEY_SELECT,KEY_UP|KEY_CPAD_UP,KEY_DOWN|KEY_CPAD_DOWN,KEY_LEFT|KEY_CPAD_LEFT,KEY_RIGHT|KEY_CPAD_RIGHT};
#if BB_PROGRESS_PATHS
 bb_controls_open_game(c,game,g_new3ds?BB_NEW:BB_OLD,keys,shoulders);
#else
 bb_controls_open(c,sys,key,g_new3ds?BB_NEW:BB_OLD,keys,shoulders);
#endif
}
#if BB_PROGRESS_PATHS
void bb_controls_device_open(bb_controls *c,const char *sys,const char *key,bool shoulders) {
 bbp_game game={.system=sys,.key=key};
 if(key && sys){
  const bb_system_t *system=bb_system_by_id(sys);
  if(system && system->shell && system->shell->progress_folder)
   game.progress_dir=system->shell->progress_folder(key);
 }
 bb_controls_device_open_game(c,&game,shoulders);
}
#endif
#endif
static flist_t *feature_list_ptr;
#define feature_list (*feature_list_ptr)
static int feature_row;
static const bb_cheat_ops *cheat_ops;
static const char *feature_notice;
static ui_button_t feature_bar[]={
 {KEY_B,"Back",UI_ICON_BACK,false},{KEY_A,"Change",UI_ICON_OPEN,false},{KEY_X,"Reset / Add",UI_ICON_RESET,false}
};
static bool feature_game;   /* opened from the pause card: the paused game stays on the top screen */
static const char *feature_label(int row,void *unused) {
 (void)unused;
 if(row>=cheat_ops->count())return "Add cheat";
 const char *name=cheat_ops->label(row);   /* the whole name: a long one scrolls on the selected row, whatever the rows above say */
 return row==feature_row || !row || ui_text_width(NULL,UI_CARD_ROW_SIZE,name)<=UI_CARD_W/UI_LOOK_TWO?name:bb_cheat_fold(name,cheat_ops->label(row-1));
}
/* What the top screen's description box shows for the focused row: the code's kind and its whole description.
 * false: no cheat is focused (the Add row, or a mapping list). */
BB_MENU_CODE bool bb_cheats_focus_text(const char **kind,const char **text) {
 if(!cheat_ops || feature_row>=cheat_ops->count())return false;
 *kind=cheat_ops->note?cheat_ops->note(feature_row):NULL;*text=cheat_ops->label(feature_row);return true;
}
static const char *feature_value(int row,void *unused) {
 (void)unused;
 return row<cheat_ops->count()?cheat_ops->value(row):">";
}
static void feature_top(void *);
static void feature_bottom(void *);
__attribute__((optimize("Os"))) static bool run_pages(bool game);
/* The pages read their description texts from the table, which is open while they are. */
static bool run(bool game){bb_text_open();bool r=run_pages(game);bb_text_close();return r;}
static __attribute__((noinline,section(".bb_menu.text.feature_begin")))
void feature_begin(bool game)
{
 feature_row=0;feature_list.init=false;feature_notice=NULL;feature_game=game;ui_swap_enter();
 /* the bar says what A and X do here: a cheat is switched on or off; X adds one */
 feature_bar[1].label="On / Off";feature_bar[1].icon=UI_ICON_TOGGLE;
 feature_bar[2].label="Add cheat";feature_bar[2].icon=UI_ICON_PLUS;
}
__attribute__((optimize("Os"))) static bool run_pages(bool game) {
 feature_begin(game);
 while(bb_settings_turn()) {
  if(dev_tick(game))return true;
  if(dev_ui_pending())return false;
  if(!bb_settings_visible())break;
  input_poll();int n=cheat_ops->count()+1;
#ifdef __3DS__
  u32 k=ui_card_input(&feature_list,n,&feature_row,r15_bar_card_touch(feature_bar,3,feature_notice!=NULL,n,&feature_row,input_keys_down()));
#else
  u32 k=ui_card_input(&feature_list,n,&feature_row,ui_bar_input(feature_bar,3,input_keys_down()));
#endif
  k=ui_swap_keys(k,UI_SWAP_MENU);
  if(k&KEY_B) {
   ui_page_navigate(PAGE_CHEATS_BACK);
   return false;
  }
  /* L / R jump through a long list: a screenful, or a tenth of it when that is more (the list of a game can have
   * thousands); the card follows the selection, and nothing here is proportional to the list's length */
  if((k&(KEY_L|KEY_R)) && n>UI_CARD_ROWS) {
   int jump=n/10>UI_CARD_ROWS?n/10:UI_CARD_ROWS;
   feature_row=(k&KEY_R)?(feature_row+jump<n?feature_row+jump:n-1):(feature_row>jump?feature_row-jump:0);
   sfx_play(SFX_MOVE);
  }
  /* one sound per press: a cheat flips (toggle), adding opens the keyboard (select) */
  if(k&KEY_X) {
   if(cheat_ops->add){sfx_play(SFX_SELECT);feature_notice=cheat_ops->add();}
  } else if(n && (k&(KEY_A|KEY_LEFT|KEY_RIGHT))) {
   if(feature_row<cheat_ops->count()){feature_notice=cheat_ops->toggle(feature_row);sfx_play(feature_notice?SFX_ERROR:SFX_TOGGLE);}
   else if((k&KEY_A) && cheat_ops->add){sfx_play(SFX_SELECT);feature_notice=cheat_ops->add();}
  }
  if(!bb_settings_visible())break;
  n=cheat_ops->count()+1;
  if(theme_is_room())ui_card_update(&feature_list,feature_row,n);
  else flist_update(&feature_list,feature_row,n,UI_CARD_ROWS);
  if(!game)music_update();
  ui_begin();ui_page_present(false,feature_top,feature_bottom,NULL);
 }
 return true;
}
static __attribute__((noinline,section(".bb_menu.text.cheats_open_guarded")))
bool cheats_open_guarded(const bb_cheat_ops *ops)
{
 if(!bb_settings_visible())return false;
 cheat_ops=ops;
 ui_page_navigate(PAGE_CHEATS_OPEN);
 if(ops->enter)ops->enter();
 return true;
}

static __attribute__((noinline,section(".bb_menu.text.feature_leave")))
void feature_leave(void)
{
 if(bb_settings_visible())ui_swap_enter();
}

bool bb_controls_ui(bb_controls *c,bool game)
{
 static const cd_services services BB_MENU_DATA={
  .profile_set=bb_profile_set,.profile_clear=bb_profile_clear,.speed_change=bb_controls_speed_change,.controls_warning=bb_controls_warning,
  .controls_row_shown=bb_controls_row_shown,
  .hotkey_get=bb_settings_hotkey_get,.hotkey_name=input_hotkey_combo_name};
 bb_controls_diagram_request request={.backend=CD_BACKEND_RETRO,.controls=c,.new_model=c->profile.model==BB_NEW,.services=&services};
 return bb_controls_screen_open(&request,game);
}

bool bb_cheats_ui(const bb_cheat_ops *ops,bool game)
{
 if(!ops)return false;
 if(!feature_list_ptr){feature_list_ptr=calloc(1,sizeof(*feature_list_ptr));if(!feature_list_ptr)return false;}
 if(!cheats_open_guarded(ops)){free(feature_list_ptr);feature_list_ptr=NULL;return true;}
 bool r=run(game);
 if(ops->leave)ops->leave();
 feature_leave();
 free(feature_list_ptr);feature_list_ptr=NULL;
 return r;
}

static __attribute__((noinline,section(".bb_menu.text.cheat_keyboard_input")))
bool cheat_keyboard_input(char *text, size_t cap, const char *hint)
{
 SwkbdState kb;
 swkbdInit(&kb,SWKBD_TYPE_QWERTY,2,cap-1);
 swkbdSetHintText(&kb,hint);
 return swkbdInputText(&kb,text,cap)==SWKBD_BUTTON_CONFIRM && bb_settings_visible();
}

const char *bb_cheats_keyboard(bb_cheats *c)
{
 char name[129]="",code[1024]="";
 if(!cheat_keyboard_input(name,sizeof(name),"Cheat name"))return NULL;
 if(!cheat_keyboard_input(code,sizeof(code),"Cheat code (use + between codes)"))return NULL;
 return bb_cheats_add(c,name,code)?"Code added. Press A on it to turn it on.":c->refused?c->refused:"Could not add the code. Check the name, the code and the SD card.";
}
#include "components/features.inc"

#ifndef BB_HOME_IMAGE_BUILD
/* The running cartridge owns its file. Before launch the Options page
 * lends this same view a file only for the duration of the modal editor. */
bb_cheats *bb_active_cheats;
static BB_MENU_CODE int file_count(void){return bb_active_cheats?(int)bb_cheats_count(bb_active_cheats):0;}
static BB_MENU_CODE const char *file_label(int i){return bb_active_cheats?bb_cheats_label(bb_active_cheats,(unsigned)i):"";}
static BB_MENU_CODE const char *file_value(int i){return bb_active_cheats && bb_cheats_enabled(bb_active_cheats,(unsigned)i)?"On":"Off";}
static BB_MENU_CODE void file_enter(void){if(bb_active_cheats)bb_cheats_enter(bb_active_cheats);}
static BB_MENU_CODE void file_leave(void){if(bb_active_cheats)bb_cheats_leave(bb_active_cheats);}
static BB_MENU_CODE const char *file_toggle(int i){return bb_active_cheats && bb_cheats_toggle(bb_active_cheats,(unsigned)i)?NULL:bb_active_cheats?bb_cheats_refusal(bb_active_cheats):"Could not save cheats";}
static BB_MENU_CODE const char *file_add(void){return bb_active_cheats?bb_cheats_keyboard(bb_active_cheats):NULL;}
static BB_MENU_CODE const char *file_note(int i){return bb_active_cheats?bb_cheats_note(bb_active_cheats,(unsigned)i):NULL;}
BB_MENU_CONST const bb_cheat_ops bb_file_cheats={file_count,file_label,file_value,file_toggle,file_add,file_note,file_enter,file_leave};

BB_MENU_CODE void bb_menu_cheats_ui(bb_cheats *file)
{
 bb_cheats *previous=bb_active_cheats;
 bb_active_cheats=file;
 bb_cheats_ui(&bb_file_cheats,false);
 bb_active_cheats=previous;
}
#endif
