/* App-side trampoline for Settings living in the in-game image (romfs:/modules/ingame.bbp).
 * Uses ONE single on-demand load/release path (at Home and during gameplay Pause -> Settings):
 * loads ingame.bbp into 0x0d300000 for the visit and releases (+ poisons in debug) immediately
 * on close so zero in-game-image pages remain mapped while idle or playing.
 * Home-only home.bbh (0x0d200000) is NEVER loaded during play.
 * GPL-2.0-or-later. */
#include "bb_feature_ui.h"
#include "bb_registry.h"
#include "bb_settings.h"
#include "cold_code.h"
#include "ingame_image.h"
#include "settings_turn.h"
#include "settings_ui.h"
#include "ui.h"

BB_MENU_OBJECT_TEXT_CONST;

/* Post-close results captured into app-owned state before any transient image release
 * (so Settings > Games folder and hands preview stay intact in on-demand/poison builds
 * and across a failed reload, with zero app-held image addresses). */
static bool app_folders_requested;
static bool app_hands_row;

static void capture_post_close_state(const bb_ingame_exports *exp)
{
 if(exp && exp->settings_ui_take_folders && exp->settings_ui_take_folders())
  app_folders_requested = true;
 app_hands_row = (exp && exp->settings_ui_hands_row) ? exp->settings_ui_hands_row() : false;
}

static void unavailable_notice(bool running)
{
 if(bb_settings_visible())
  ui_confirm_action("Settings unavailable",
                    "There is not enough free memory to open Settings.",
                    "A  Back", running);
}

void bb_settings_run(const struct bb_system *system, const bb_settings_context *context,
                     void (*top)(void *), void *ud)
{
 app_folders_requested = false;
 app_hands_row = false;
 if(!bb_ingame_image_acquire()) {
  unavailable_notice(context && context->running);
  return;
 }
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 if(exp && exp->settings_run)
  exp->settings_run(system, context, top, ud);
 capture_post_close_state(exp);
 bb_ingame_image_release_ref();
}

void bb_settings_room_run(const ui_destination *scene, void (*look_changed)(void))
{
 app_folders_requested = false;
 app_hands_row = false;
 if(!bb_ingame_image_acquire()) {
  unavailable_notice(false);
  return;
 }
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 if(exp && exp->settings_room_run)
  exp->settings_room_run(scene, look_changed);
 capture_post_close_state(exp);
 bb_ingame_image_release_ref();
}

void bb_settings_game(const struct bb_system *sys, const char *path, const char *key,
                      const char *title, void (*top)(void *), void *ud)
{
 app_folders_requested = false;
 app_hands_row = false;
 if(!bb_ingame_image_acquire()) {
  unavailable_notice(false);
  return;
 }
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 if(exp && exp->settings_game)
  exp->settings_game(sys, path, key, title, top, ud);
 capture_post_close_state(exp);
 bb_ingame_image_release_ref();
}

bool settings_ui_run(bool game, void (*top)(void *))
{
 app_folders_requested = false;
 app_hands_row = false;
 if(!bb_ingame_image_acquire()) {
  unavailable_notice(game);
  return false;
 }
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 bool resume = (exp && exp->settings_ui_run) ? exp->settings_ui_run(game, top) : false;
 capture_post_close_state(exp);
 bb_ingame_image_release_ref();
 return resume;
}

const char *bb_settings_source_name(bb_setting_source source)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 if(exp && exp->settings_source_name)
  return exp->settings_source_name(source);
 switch(source) {
 case BB_SOURCE_SYSTEM: return "System";
 case BB_SOURCE_RECOMMENDED: return "Recommended";
 case BB_SOURCE_CHANGED: return "Changed";
 case BB_SOURCE_ALL: return "All systems";
 default: return "";
 }
}

bool bb_settings_child_top(void)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 return exp && exp->settings_child_top ? exp->settings_child_top() : false;
}

bool bb_settings_child_tag_visible(void)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 return exp && exp->settings_child_tag_visible ? exp->settings_child_tag_visible() : true;
}

bool settings_ui_take_folders(void)
{
 if(app_folders_requested) {
  app_folders_requested = false;
  return true;
 }
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 return exp && exp->settings_ui_take_folders ? exp->settings_ui_take_folders() : false;
}

bool settings_ui_hands_row(void)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 if(exp && exp->settings_ui_hands_row)
  app_hands_row = exp->settings_ui_hands_row();
 return app_hands_row;
}

bool settings_ui_active(void)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 return exp && exp->settings_ui_active ? exp->settings_ui_active() : false;
}

bool settings_ui_debug_capture(void)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 return exp && exp->settings_ui_debug_capture ? exp->settings_ui_debug_capture() : false;
}

bool settings_ui_debug_key(const char *name)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 return exp && exp->settings_ui_debug_key ? exp->settings_ui_debug_key(name) : false;
}

bool settings_ui_cheats(void)
{
 if(!bb_settings_visible())
  return false;
 const bb_system_t *s = bb_session_system();
 return s ? bb_cheats_ui(s->cheats, true) : false;
}

#ifdef BB_RETRO_SPEED
void bb_options_action(const bb_profile *profile, const char *system,
                       const char *key, bb_options_cheats cheats, bool reset_controls)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 if(exp && exp->options_action)
  exp->options_action(profile, system, key, cheats, reset_controls);
}
#endif
