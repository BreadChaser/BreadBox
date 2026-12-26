/* In-game loadable image entry point (0x0d300000, romfs:/modules/ingame.bbp, 256 KiB cap).
 * Publishes the typed export table for screens reachable during play:
 * Settings, Pause, Postcards, Questions, Dialogs, Features, Controls launcher, PS1 Settings model.
 * GPL-2.0-or-later. */
#include "bb_feature_ui.h"
#include "bb_pause.h"
#include "bb_settings.h"
#include "controls_screen.h"
#include "ingame_image.h"
#include "postcard_palette.h"
#include "postcards.h"
#include "ps1_settings.h"
#include "settings_ui.h"

extern const void *const bb_ingame_import_table[];
extern const uint32_t bb_ingame_import_count;

/* Pause / Dialog / Question / PS1 Settings entry points compiled inside ingame.bbp. */
bool ui_confirm(const char *, const char *, bool);
bool ui_confirm_action(const char *, const char *, const char *, bool);
bool ui_confirm_pick_update(const char *, const char *, const char *, const char *, void (*)(void *), void *);
bool ui_confirm_pick(const char *, const char *, const char *, const char *);
bool ui_confirm_pick_exit(const char *, const char *, const char *, const char *);
bool ui_confirm_choice(const char *, const char *, const char *, const char *, bool);
bool ui_confirm_page(const char *, const char *, const char *, const char *, bool);
bool ui_confirm_notice(const char *, const char *, const char *, const char *, bool);
bool ui_confirm_destructive(const char *, const char *, const char *, const char *, bool);
bool ui_confirm_destructive_action(const char *, const char *, const char *, bool);
void ui_confirm_ok(const char *, const char *, bool);
int ui_confirm_pick_n_page(const char *, const char *, const char *const *, int, int, int);
int ui_confirm_pick_n(const char *, const char *, const char *const *, int, int);
int ui_confirm_pick_x(const char *, const char *, const char *const *, int, int);
int ui_dialog_pages(const char *);
void ui_dialog_body(const char *, const char *, const char *, int);
void ui_dialog_draw_page(const char *, const char *, const char *, int, const ui_button_t *, int);
void ui_dialog_card(const flist_t *, int, int, void (*)(int, void *, ui_card_row_t *), void *, const char *, const ui_button_t *, int);
void ui_dialog_draw(const char *, const char *, const char *, const ui_button_t *, int);
void ui_question_open(void);
u32 ui_question_swap_keys(u32, u32);
bool ui_question_aside(void);
bool ui_question_turn_pending(unsigned);
void bb_quick_wait(bool, bool);
const char *bb_cheats_keyboard(bb_cheats *);
bool bb_cheats_focus_text(const char **, const char **);
bool ps1_settings_ui_open(const bb_settings_context *);
unsigned ps1_settings_ui_rows(void);
bool ps1_settings_ui_read(unsigned, bb_settings_row *);
void ps1_settings_ui_change(int, int);
void ps1_settings_ui_clear(int);
void ps1_settings_ui_reset(bb_settings_reset);
void ps1_settings_ui_close(void);
bool ps1_settings_ui_resume_requested(void);
bb_settings_reset_mode ps1_settings_ui_reset_mode(void);
bool ps1_settings_ui_refresh_row(int, bb_settings_row *);
const char *ps1_settings_ui_option_name(int, unsigned);
int backup_paper(pc_view *, pc_palette *);
void ps1_pause_controls(bool);

unsigned bb_ingame_image_entry(const bb_overlay_imports *imp, void *arg)
{
 if(!imp || !arg || imp->abi != BB_INGAME_IMAGE_ABI || imp->size != sizeof(bb_ingame_imports) || !imp->table)
  return 0u;
 const bb_ingame_imports *in = (const bb_ingame_imports *)imp->table;
 if(in->abi != BB_INGAME_IMAGE_ABI || in->size != sizeof(*in))
  return 0u;
 if(!bb_home_imports_valid(bb_ingame_import_table, bb_ingame_import_count))
  return 0u;

 bb_ingame_exports *out = (bb_ingame_exports *)arg;
 if(out->size != sizeof(*out))
  return 0u;

 out->abi = BB_INGAME_IMAGE_ABI;
 out->size = sizeof(*out);
 out->import_table = bb_ingame_import_table;
 out->import_count = bb_ingame_import_count;
 /* Settings UI */
 out->settings_run = bb_settings_run;
 out->settings_room_run = bb_settings_room_run;
 out->settings_game = bb_settings_game;
 out->settings_ui_run = settings_ui_run;
 out->settings_source_name = bb_settings_source_name;
 out->settings_child_top = bb_settings_child_top;
 out->settings_child_tag_visible = bb_settings_child_tag_visible;
 out->settings_ui_take_folders = settings_ui_take_folders;
 out->settings_ui_hands_row = settings_ui_hands_row;
 out->settings_ui_active = settings_ui_active;
 out->settings_ui_debug_capture = settings_ui_debug_capture;
 out->settings_ui_debug_key = settings_ui_debug_key;
#ifdef BB_RETRO_SPEED
 out->options_action = bb_options_action;
#else
 out->options_action = NULL;
#endif
 /* Pause card & Continue question */
 out->pause_run = bb_pause_run;
 out->pause_prompt = bb_pause_prompt;
 out->pause_confirm = bb_pause_confirm;
 out->pause_quick = bb_pause_quick;
 out->quick_wait = bb_quick_wait;
 out->pause_ready_visible = pause_ready_visible;
 out->pause_closing = bb_pause_closing;
 out->pause_swap_keys = bb_pause_swap_keys;
 out->pause_card_swap_keys = bb_pause_card_swap_keys;
 out->pause_row_value = (void (*)(int, const void *, void *))bb_pause_row_value;
 out->pause_slots_saved = (void (*)(void *, int))bb_pause_slots_saved;
 out->pause_card_input = bb_pause_card_input;
 out->pause_present_top = (void (*)(const char *, const float *, void (*)(void *), const void *))bb_pause_present_top;
 out->pause_present_card = (void (*)(const void *, int, int, void *, void *, const char *, const char *, const ui_button_t *, int))bb_pause_present_card;
 out->pause_scene_top = bb_pause_scene_top;
 out->continue_input = bb_continue_input;
 out->continue_present_top = (void (*)(const char *, void *, float, float, uint32_t))bb_continue_present_top;
 out->continue_present_card = (void (*)(const char *, void *, float, float, uint32_t, const char *, bool, const char *))bb_continue_present_card;
 out->pause_shared_game = bb_pause_shared_game;
 /* Pause panel adapter */
 out->pause_panel_update = (void (*)(void *, int, int))bb_pause_panel_update;
 out->pause_panel_rows = (void (*)(const void *, int, int, void *, void *, const void *))bb_pause_panel_rows;
 out->pause_panel_bar = bb_pause_panel_bar;
 out->pause_panel_input = (uint32_t (*)(const void *, int, int *, uint32_t))bb_pause_panel_input;
 out->pause_panel_controls_selected = bb_pause_panel_controls_selected;
 out->pause_frame_top = (void (*)(const void *, const float *, void (*)(void *), void *))bb_pause_frame_top;
 /* Shared Postcards board & palette */
 out->pc_card_clear = (void (*)(void *))pc_card_clear;
 out->pc_picture = (bool (*)(void *, const uint16_t *, unsigned, unsigned))pc_picture;
 out->pc_open = (void (*)(void *, bool, bool, const char *, const char *))pc_open;
 out->pc_close = (void (*)(void *))pc_close;
 out->pc_notice = (void (*)(void *, const char *))pc_notice;
 out->pc_animate = (void (*)(void *, int, int))pc_animate;
 out->pc_animating = (bool (*)(const void *))pc_animating;
 out->pc_bar_build = pc_bar_build;
 out->pc_bar_keys = (uint32_t (*)(const void *, uint32_t))pc_bar_keys;
 out->pc_input = (bool (*)(void *, uint32_t *))pc_input;
 out->pc_tick = (void (*)(void *, float))pc_tick;
 out->pc_continue_card = (void (*)(const void *))pc_continue_card;
 out->postcards_top = postcards_top;
 out->postcards_bottom = postcards_bottom;
 out->pc_palette_get = (void (*)(void *))pc_palette_get;
 out->backup_paper = (int (*)(void *, void *))backup_paper;
 /* Features & Controls launcher */
 out->cheats_focus_text = bb_cheats_focus_text;
 out->controls_ui = (bool (*)(void *, bool))bb_controls_ui;
 out->cheats_ui = (bool (*)(const void *, bool))bb_cheats_ui;
 out->cheats_keyboard = (const char *(*)(void *))bb_cheats_keyboard;
 out->controls_screen_open = (bool (*)(void *, bool))bb_controls_screen_open;
 /* Questions, Dialogs & Continue Question Guard */
 out->ui_confirm = ui_confirm;
 out->ui_confirm_action = ui_confirm_action;
 out->ui_confirm_pick_update = ui_confirm_pick_update;
 out->ui_confirm_pick = ui_confirm_pick;
 out->ui_confirm_pick_exit = ui_confirm_pick_exit;
 out->ui_confirm_choice = ui_confirm_choice;
 out->ui_confirm_page = ui_confirm_page;
 out->ui_confirm_notice = ui_confirm_notice;
 out->ui_confirm_destructive = ui_confirm_destructive;
 out->ui_confirm_destructive_action = ui_confirm_destructive_action;
 out->ui_confirm_ok = ui_confirm_ok;
 out->ui_confirm_pick_n_page = ui_confirm_pick_n_page;
 out->ui_confirm_pick_n = ui_confirm_pick_n;
 out->ui_confirm_pick_x = ui_confirm_pick_x;
 out->ui_dialog_pages = ui_dialog_pages;
 out->ui_dialog_body = ui_dialog_body;
 out->ui_dialog_draw_page = ui_dialog_draw_page;
 out->ui_dialog_card = (void (*)(const void *, int, int, void *, void *, const char *, const ui_button_t *, int))ui_dialog_card;
 out->ui_dialog_draw = ui_dialog_draw;
 out->ui_question_open = ui_question_open;
 out->ui_question_swap_keys = ui_question_swap_keys;
 out->ui_question_aside = ui_question_aside;
 out->ui_question_turn_pending = ui_question_turn_pending;
 /* System Settings B model (PS1) */
 out->sys_settings.open = ps1_settings_ui_open;
 out->sys_settings.rows = ps1_settings_ui_rows;
 out->sys_settings.read = ps1_settings_ui_read;
 out->sys_settings.change = ps1_settings_ui_change;
 out->sys_settings.clear = ps1_settings_ui_clear;
 out->sys_settings.reset = ps1_settings_ui_reset;
 out->sys_settings.close = ps1_settings_ui_close;
 out->sys_settings.resume_requested = ps1_settings_ui_resume_requested;
 out->sys_settings.reset_mode = ps1_settings_ui_reset_mode;
 out->sys_settings.refresh_row = ps1_settings_ui_refresh_row;
 out->sys_settings.option_name = ps1_settings_ui_option_name;
 out->sys_settings.controls_reset = ps1_settings_controls_reset;
 out->sys_settings.pause_controls = ps1_pause_controls;
 return 1u;
}
