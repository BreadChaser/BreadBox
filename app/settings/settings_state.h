#pragma once
#include "cold_code.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>
#include "page_turn.h"
#include "theme.h"
#include "theme_pack.h"
#include "r15_screens.h"
#include "menu_look.h"
#include "room.h"
#include "ui_format.h"
#include "ui_fit.h"
#include "app_paths.h"
#include "app_config.h"
#include "audio_boost.h"
#include "customize_ids.h"
#include "settings_ui.h"
#include "settings_turn.h"
#include "platform_video.h"
#include "app_input.h"
#include "ui_list.h"
#include "ui_pause.h"
#include "ui.h"
#include "uisound.h"
#include "libui.h"
#include "hand_styles.h"
#include "app_main.h"
#include "bb_settings.h"
#ifdef __3DS__
#include "bb_save.h"
#include "box_picker.h"
#include "covers.h"
#include "save_slots_overlay.h"
#endif
#include "bb_text.h"
#include "bb_update.h"
#include "bb_registry.h"
#include "bb_setup.h"
#include "bb_feature_ui.h"
#include "bb_paths.h"
#include "bb_forwarder_ui.h"
#include "bb_slot_ui.h"
#include "breadbox_import.h"
#include "breadbox_credits.h"
#include "control_model.h"
#include "devtools.h"
#include "ui_motion.h"
#include "app_log.h"
#include "dev_switches.h"
#include "doodle.h"
#include "question_text.h"
#include "ui_words.h"
/* Private page state and model binding shared by list and diagram navigation. */
#define SETTINGS_ROWS 192
#define SETTINGS_DEPTH 4
/* Row ids the shell owns (adapters use 0..9999). A system's row on the Systems page: APP_SYSTEM + registry index. */
enum { APP_CUSTOMIZE=10000,APP_SYSTEMS,APP_COLLECTION,APP_UPDATES,APP_ABOUT,
 APP_THEME,APP_PAPER,APP_HANDS,APP_SKIN,APP_GLOVES,APP_HOTKEY,APP_HOTKEY_LAST=APP_HOTKEY+INPUT_HOTKEY_N-1,APP_SIDE,
 APP_RAIL_LABELS,APP_BTN_STYLE,APP_ICONS,APP_UI_FONT,APP_AUTO_DIM,APP_AUDIO_BOOST,
 APP_FOLDER,APP_IMPORT,APP_CREDITS,APP_INSTALL,APP_WELCOME,APP_ADVANCED,APP_DRAWINGS,APP_EARLIER,
 APP_BACKGROUND_WORK,APP_FORWARDER,APP_SAVE_SLOTS,APP_BOX_ART,APP_FACE,APP_SYSTEM=11000 };
typedef enum { PAGE_TOP,PAGE_CUSTOMIZE,PAGE_HANDS,PAGE_SYSTEMS,PAGE_SYSTEM,PAGE_ADVANCED,PAGE_COLLECTION,PAGE_ABOUT,PAGE_BOX_ART,PAGE_COUNT } settings_page;
static const char *const page_titles[PAGE_COUNT]={"Settings","Customize","Hands","Systems",NULL,"Advanced","Collection","About","Box art"};
typedef struct {settings_page page;const bb_system_t *system;int selected;} settings_level;
/* A value picker (A on a row of PICKER_MIN_CHOICES or more): every choice on one card. Moving shows the highlighted choice
 * at once where it can be (preview), B puts the saved one back (restore, else preview of it), A keeps it (commit). */
typedef struct {
 const bb_setting_option *options;
 const char *title,*key;int count,current,reset;   /* current: the saved choice ("Active"); reset: the choice X selects (PICKER_NONE: none); key: the tooltip's text key */
 const char *(*label)(int,void *);const char *(*desc_key)(int,void *);   /* a choice's name, and its own tooltip key (NULL: key) */
 void (*preview)(int,void *);void (*restore)(void *);void (*commit)(int,void *);void *ud;   /* live; B puts the saved one back; A keeps */
} value_picker;
enum { PICKER_SHORT_NAME=19,PICKER_FIRST_FILE=2,PICKER_MIN_CHOICES=4,PICKER_BAR_MAX=3,PICKER_MARK=2,PICKER_STEPS=64,PICKER_TEXT=48,PICKER_NONE=-1,PICKER_STAY=0,PICKER_CANCEL,PICKER_ACCEPT };
typedef struct {
 bb_settings_row row;
 char label[128],value[160],section[48],notice[192],shown[68];   /* shown: a picker row's value with its ">" */
} settings_cached_row;
typedef struct {
 settings_level levels[SETTINGS_DEPTH];int depth;   /* levels[depth-1] is on the card */
 int remembered[PAGE_COUNT+BB_MAX_SYSTEMS];        /* the row each page was left on: a second visit is one press */
 settings_cached_row *rows;int count,desc_lines,desc_typed,desc_note;
 bool reserve_stale;int reserve_count;   /* the box height is worked out when a page opens (or its row count changes), not on every value press */
 flist_t list;   /* the shown page's motion (one: a page reopens on its remembered row, not its scroll) */
 char folder_value[PATH_LEN];   /* one full path, in the existing static state; no per-row heap growth */
 bb_settings_context context;const bb_settings_ops *ops;const bb_system_t *ops_system;
 bool from_game,scope_focus,game_dim;
 bool (*switch_model)(bool);
 bb_profile held,held_controls,*diagram;
 int source_ids[SETTINGS_ROWS],sources;
 bb_setting_source source_kinds[SETTINGS_ROWS];
 bool theme_picker;int value_page;
 void (*top)(void *);void *top_ud;
 const ui_destination *scene;ui_destination backdrop;float scene_time,scene_visibility,page_time;
 char scope[192],source[96],title[128];   /* title: the game's clean name (ui_clean_title), as the library and pause card say it */
 flist_t *appearance_list;int appearance_selected,appearance_previous;
 char pick_name[96];
 const value_picker *picker;flist_t pick_list;int pick_selected,pick_applied,pick_lines;bool pick_previewed;   /* the open value picker, its card and the box height of its longest text */
#if BB_PROGRESS_PATHS
 bool recovery_only;   /* the game's settings could not be routed (held or unknown): only Earlier saves, no writes */
#endif
#ifdef __3DS__
 box_choices *art;
 bb_later_task art_task;
 int art_choice;
#endif
} settings_state;
/* Only a game entry owns a switch. The bound game and launch identity never
 * change when the model temporarily exposes its system defaults. */
static BB_MENU_CODE bool scope_available(const settings_state *s)
{
 if(!s || !s->from_game || !s->depth || !s->ops_system)return false;
 const settings_level *l=&s->levels[s->depth-1];
 return (l->page==PAGE_SYSTEM || l->page==PAGE_ADVANCED) &&
        (s->switch_model || s->ops_system->settings_profile);
}
static BB_MENU_CODE void scope_sources(settings_state *s)
{
 s->sources=0;
 if(s->ops){
  unsigned n=s->ops->count();
  for(unsigned i=0;i<n && s->sources<SETTINGS_ROWS;i++){
   bb_settings_row r;
   if(s->ops->read(i,&r) && (r.source==BB_SOURCE_CHANGED || r.source==BB_SOURCE_RECOMMENDED)){
    s->source_ids[s->sources]=r.id;
    s->source_kinds[s->sources++]=r.source;
   }
  }
 }
 const bb_system_t *sys=s->ops_system;
 s->game_dim=sys->dim_preference && sys->dim_preference(BB_DIM_SOURCE);
}
static BB_MENU_CODE bool scope_bind(settings_state *s,bool system)
{
 if(system==!s->context.game)return true;
 const bb_system_t *sys=s->ops_system;
 if(system)scope_sources(s);
 if(s->switch_model){
  if(!s->switch_model(system))return false;
 }else{
  if(!sys->settings_profile(&s->held,system))return false;
#ifdef BB_RETRO_SPEED
  bb_profile *controls=s->context.running?&bb_active_controls.profile:s->diagram;
  if(controls)bb_profile_scope(controls,&s->held_controls,system);
#endif
 }
 s->context.game=!system;
 return true;
}
