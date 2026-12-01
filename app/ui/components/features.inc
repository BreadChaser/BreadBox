#include "ui_desc_page.h"
/* Shared binding and cheat child cards. */
static bb_setting_source feature_source(int index)
{
 if(!controls)return BB_SOURCE_NONE;
 unsigned row=bb_controls_row_at(controls,(unsigned)index);
#ifdef BB_RETRO_SPEED
 if(bb_controls_row_shared(row))return BB_SOURCE_ALL;   /* the app's pairs: one value for all systems */
#endif
 return controls->profile.game_path[0] && (controls->profile.overrides&(1<<row))?BB_SOURCE_CHANGED:BB_SOURCE_SYSTEM;
}
/* The cheats page's description box: the focused cheat's kind above its whole name (and description); a text longer than
 * the box turns pages every few seconds, the page shown in the kind line. The box keeps the same height on every row. */
static int feature_row_seen BB_LATE_BSS;
static u64 feature_row_tick BB_LATE_BSS;
BB_MENU_CODE static void feature_cheat_box(void)
{
 char type[UI_DESC_TYPE_BYTES];
 ui_desc_t box={.lines=UI_DESC_LINES,.typed=true};
 const char *kind=NULL,*text=NULL;
 if(bb_cheats_focus_text(&kind,&text) && text && *text) {
  if(feature_row_seen!=feature_row+UI_LOOK_ONE){feature_row_seen=feature_row+UI_LOOK_ONE;feature_row_tick=svcGetSystemTick();}
  const int pages=ui_desc_pages(ui_desc_total_lines(text),UI_DESC_LINES);
  box.page=ui_desc_page_at(pages,(unsigned)((svcGetSystemTick()-feature_row_tick)/SYSCLOCK_ARM11),UI_DESC_PAGE_S);
  if(pages>UI_LOOK_ONE)snprintf(type,sizeof(type),"%s  %d/%d",kind?kind:"",box.page+UI_LOOK_ONE,pages);
  else snprintf(type,sizeof(type),"%s",kind?kind:"");
  box.text=text;box.type=type;
 }
 ui_desc_box(&box);
}
BB_MENU_CODE static void feature_overlay(void *unused)
{
 (void)unused;
 const bool cheats=!controls && cheat_ops;
 if(cheats && (feature_game || bb_settings_child_tag_visible()))feature_cheat_box();
 if(feature_game)return;   /* the paused game's tag is its own (the notice is on it) */
 /* a tag only for a real notice (no repeated row name, no helper lines) */
 if(!bb_settings_child_tag_visible())return;
 const char *desc=feature_notice?NULL:feature_desc();
 if(desc){ui_desc_t box={.text=desc};ui_desc_box(&box);return;}
 if(!feature_notice)return;
 ui_tag_t tag={.title=feature_notice,.hot=0};
 ui_tag(&tag,UI_SETTINGS_TAG_X,UI_SETTINGS_TAG_Y);
}
BB_MENU_CODE static void feature_scene(void *unused)
{
 (void)unused;
 if(feature_game && bb_pause_scene_top(feature_notice))return;
 if(!bb_settings_child_top())libui_draw_backdrop();
}
static void feature_top(void *unused)
{
 static const ui_destination scene={.draw_top=feature_scene};   /* the picture rises above the box */
 (void)unused;
 ui_top_raise(!controls && cheat_ops?ui_desc_height(UI_DESC_LINES,UI_DESC_EXTRA(true,false)):UI_LOOK_ZERO);
 ui_destination_draw_top(&scene,feature_overlay,NULL);
 ui_top_raise(UI_LOOK_ZERO);
}
static void feature_card_row(int index,void *unused,ui_card_row_t *out)
{
 (void)unused;*out=(ui_card_row_t){.label=feature_label(index,NULL),.value=feature_value(index,NULL),
  .source=feature_source(index),.arrows=controls || index<cheat_ops->count()};
}
BB_MENU_CODE static void feature_bottom(void *unused)
{
 (void)unused;ui_begin();
 /* no standing helper line: the bar says what A and X do (it contradicted them, and was cut at the foot) */
 ui_card_t card={.eyebrow="SETTINGS",.title=controls?"Button mappings":"Cheats",.notice=feature_notice};
 ui_card_draw(&feature_list,controls?(int)bb_controls_rows_shown(controls):cheat_ops->count()+1,feature_row,feature_card_row,NULL,&card);
 ui_bar_draw(feature_bar,3);
}
