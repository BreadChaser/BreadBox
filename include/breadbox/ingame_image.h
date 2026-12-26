/* In-game loadable image contract (0x0d300000, romfs:/modules/ingame.bbp, 256 KiB cap):
 * loaded on demand for Pause during play, Settings/Options, Postcards, Questions, and
 * Controls overlay launch (one single refcounted load/release path; residency knob
 * BB_INGAME_KEEP_AT_HOME controls Home-time residency).
 * Reuses direct-import and slot helpers from home_image.h. GPL-2.0-or-later. */
#ifndef BB_INGAME_IMAGE_H
#define BB_INGAME_IMAGE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bb_settings.h"
#include "bb_feature_ui.h"
#include "home_image.h"

enum {
 BB_INGAME_IMAGE_ABI = 2u,
 BB_INGAME_IMAGE_IMPORT_BYTES = 12u,        /* sizeof(bb_ingame_imports) on ARM32 */
};

/* How long the in-game image stays loaded outside a game:
 * 0 = on-demand load/release for Settings/Options at Home (same path as Pause).
 * 1 = keep ingame.bbp resident while at Home (still released on game launch). */
#ifndef BB_INGAME_KEEP_AT_HOME
#define BB_INGAME_KEEP_AT_HOME 0
#endif

typedef bb_home_imports bb_ingame_imports;
#ifdef __arm__
_Static_assert(sizeof(bb_ingame_imports) == BB_INGAME_IMAGE_IMPORT_BYTES, "ARM32 bb_ingame_imports ABI size");
#endif

typedef struct {
 uint32_t abi;
 uint32_t size;
 const void *const *import_table;
 uint32_t import_count;
 /* Settings UI (settings_ui.c) */
 void (*settings_run)(const struct bb_system *, const bb_settings_context *, void (*top)(void *), void *ud);
 void (*settings_room_run)(const ui_destination *scene, void (*look_changed)(void));
 void (*settings_game)(const struct bb_system *, const char *path, const char *key,
                       const char *title, void (*top)(void *), void *ud);
 bool (*settings_ui_run)(bool game, void (*top)(void *));
 const char *(*settings_source_name)(bb_setting_source);
 bool (*settings_child_top)(void);
 bool (*settings_child_tag_visible)(void);
 bool (*settings_ui_take_folders)(void);
 bool (*settings_ui_hands_row)(void);
 bool (*settings_ui_active)(void);
 bool (*settings_ui_debug_capture)(void);
 bool (*settings_ui_debug_key)(const char *name);
 void (*options_action)(const bb_profile *, const char *system, const char *key,
                        bb_options_cheats cheats, bool reset_controls);
 /* Pause card & Continue question (bb_pause.c + components/bb_pause.inc) */
 bool (*pause_run)(void);
 int (*pause_prompt)(void);
 bool (*pause_confirm)(const char *title, const char *text, const char *action);
 bool (*pause_quick)(bool save);
 void (*quick_wait)(bool save, bool show_game);
 bool (*pause_ready_visible)(void);
 bool (*pause_closing)(int *row, uint32_t *keys);
 uint32_t (*pause_swap_keys)(int row, uint32_t keys, uint32_t swaps);
 uint32_t (*pause_card_swap_keys)(uint32_t keys, uint32_t swaps);
 void (*pause_row_value)(int kind, const void *slots, void *out);
 void (*pause_slots_saved)(void *slots, int card);
 uint32_t (*pause_card_input)(const ui_button_t *bar, int nbar, uint32_t keys);
 void (*pause_present_top)(const char *title, const float *game_box, void (*game)(void *), const void *slots);
 void (*pause_present_card)(const void *list, int n, int sel, void *row_fn, void *ud,
                            const char *title, const char *notice, const ui_button_t *bar, int nbar);
 bool (*pause_scene_top)(const char *tag);
 int (*continue_input)(uint32_t keys, bool older);
 void (*continue_present_top)(const char *title, void *tex, float tw, float th, uint32_t saved);
 void (*continue_present_card)(const char *title, void *tex, float tw, float th, uint32_t saved,
                               const char *stamp, bool older, const char *note);
 void (*pause_shared_game)(void *ud);
 /* Pause panel adapter for emu.c (pause_panel.c) */
 void (*pause_panel_update)(void *list, int sel, int n);
 void (*pause_panel_rows)(const void *list, int n, int sel, void *read_fn, void *data, const void *card);
 void (*pause_panel_bar)(const ui_button_t *bar, int nbar);
 uint32_t (*pause_panel_input)(const void *list, int n, int *sel, uint32_t keys);
 bool (*pause_panel_controls_selected)(void);
 void (*pause_frame_top)(const void *tag, const float *box, void (*game)(void *), void *ud);
 /* Shared Postcards board & palette (postcards.c + components/postcards.inc + postcard_palette.c) */
 void (*pc_card_clear)(void *c);
 bool (*pc_picture)(void *c, const uint16_t *px, unsigned w, unsigned h);
 void (*pc_open)(void *v, bool saving, bool has_continue, const char *game, const char *stamp);
 void (*pc_close)(void *v);
 void (*pc_notice)(void *v, const char *text);
 void (*pc_animate)(void *v, int anim, int card);
 bool (*pc_animating)(const void *v);
 int (*pc_bar_build)(ui_button_t *out, bool saving, bool confirm, bool used, bool slot, bool backups);
 uint32_t (*pc_bar_keys)(const void *v, uint32_t edges);
 bool (*pc_input)(void *v, uint32_t *keys);
 void (*pc_tick)(void *v, float dt);
 void (*pc_continue_card)(const void *c);
 void (*postcards_top)(void *view);
 void (*postcards_bottom)(void *view);
 void (*pc_palette_get)(void *palette);
 int (*backup_paper)(void *v, void *p);
 /* Cheats, Controls UI & Overlay launcher (bb_feature_ui.c + controls_diagram_port.c) */
 bool (*cheats_focus_text)(const char **kind, const char **text);
 bool (*controls_ui)(void *controls, bool game);
 bool (*cheats_ui)(const void *ops, bool game);
 const char *(*cheats_keyboard)(void *cheats);
 bool (*controls_screen_open)(void *request, bool show_game);
 /* Questions, Dialogs & Question Guard (ui_questions.c + ui_dialog.c + question_press.c) */
 bool (*ui_confirm)(const char *title, const char *message, bool show_game);
 bool (*ui_confirm_action)(const char *title, const char *message, const char *action, bool show_game);
 bool (*ui_confirm_pick_update)(const char *title, const char *message, const char *yes, const char *no,
                                void (*update)(void *), void *arg);
 bool (*ui_confirm_pick)(const char *title, const char *message, const char *yes, const char *no);
 bool (*ui_confirm_pick_exit)(const char *title, const char *message, const char *yes, const char *no);
 bool (*ui_confirm_choice)(const char *title, const char *message, const char *action, const char *back, bool show_game);
 bool (*ui_confirm_page)(const char *title, const char *message, const char *action, const char *back, bool show_game);
 bool (*ui_confirm_notice)(const char *title, const char *message, const char *action, const char *back, bool show_game);
 bool (*ui_confirm_destructive)(const char *title, const char *message, const char *action, const char *back, bool show_game);
 bool (*ui_confirm_destructive_action)(const char *title, const char *message, const char *action, bool show_game);
 void (*ui_confirm_ok)(const char *title, const char *message, bool show_game);
 int (*ui_confirm_pick_n_page)(const char *title, const char *message, const char *const *answers, int n, int lit, int page);
 int (*ui_confirm_pick_n)(const char *title, const char *message, const char *const *answers, int n, int lit);
 int (*ui_confirm_pick_x)(const char *title, const char *message, const char *const *answers, int n, int lit);
 int (*ui_dialog_pages)(const char *text);
 void (*ui_dialog_body)(const char *title, const char *scope, const char *text, int page);
 void (*ui_dialog_draw_page)(const char *title, const char *scope, const char *text, int page, const ui_button_t *bar, int n);
 void (*ui_dialog_card)(const void *f, int n, int sel, void *row_fn, void *ud, const char *title, const ui_button_t *bar, int nbar);
 void (*ui_dialog_draw)(const char *title, const char *scope, const char *text, const ui_button_t *bar, int n);
 void (*ui_question_open)(void);
 uint32_t (*ui_question_swap_keys)(uint32_t keys, uint32_t swap_mask);
 bool (*ui_question_aside)(void);
 bool (*ui_question_turn_pending)(unsigned route);
 /* System Settings B model */
 struct {
  bool (*open)(const bb_settings_context *context);
  unsigned (*rows)(void);
  bool (*read)(unsigned index, bb_settings_row *out);
  void (*change)(int id, int dir);
  void (*clear)(int id);
  void (*reset)(bb_settings_reset scope);
  void (*close)(void);
  bool (*resume_requested)(void);
  bb_settings_reset_mode (*reset_mode)(void);
  bool (*refresh_row)(int id, bb_settings_row *out);
  const char *(*option_name)(int id, unsigned index);
  void (*controls_reset)(void);
  void (*pause_controls)(bool game);
 } sys_settings;
} bb_ingame_exports;

static inline bool bb_ingame_exports_valid(const bb_ingame_exports *exp, uint32_t base, size_t code_bytes)
{
 if(!exp || exp->abi != BB_INGAME_IMAGE_ABI || exp->size != sizeof(*exp))
  return false;
 if(!bb_home_imports_valid(exp->import_table, exp->import_count))
  return false;
 const uintptr_t fns[] = {
  (uintptr_t)exp->settings_run,
  (uintptr_t)exp->settings_room_run,
  (uintptr_t)exp->settings_game,
  (uintptr_t)exp->settings_ui_run,
  (uintptr_t)exp->settings_source_name,
  (uintptr_t)exp->settings_child_top,
  (uintptr_t)exp->settings_child_tag_visible,
  (uintptr_t)exp->settings_ui_take_folders,
  (uintptr_t)exp->settings_ui_hands_row,
  (uintptr_t)exp->settings_ui_active,
  (uintptr_t)exp->settings_ui_debug_capture,
  (uintptr_t)exp->settings_ui_debug_key,
  (uintptr_t)exp->pause_run,
  (uintptr_t)exp->pause_prompt,
  (uintptr_t)exp->pause_confirm,
  (uintptr_t)exp->pause_quick,
  (uintptr_t)exp->quick_wait,
  (uintptr_t)exp->pause_ready_visible,
  (uintptr_t)exp->pause_closing,
  (uintptr_t)exp->pause_swap_keys,
  (uintptr_t)exp->pause_card_swap_keys,
  (uintptr_t)exp->pause_row_value,
  (uintptr_t)exp->pause_slots_saved,
  (uintptr_t)exp->pause_card_input,
  (uintptr_t)exp->pause_present_top,
  (uintptr_t)exp->pause_present_card,
  (uintptr_t)exp->pause_scene_top,
  (uintptr_t)exp->continue_input,
  (uintptr_t)exp->continue_present_top,
  (uintptr_t)exp->continue_present_card,
  (uintptr_t)exp->pause_shared_game,
  (uintptr_t)exp->pause_panel_update,
  (uintptr_t)exp->pause_panel_rows,
  (uintptr_t)exp->pause_panel_bar,
  (uintptr_t)exp->pause_panel_input,
  (uintptr_t)exp->pause_panel_controls_selected,
  (uintptr_t)exp->pause_frame_top,
  (uintptr_t)exp->pc_card_clear,
  (uintptr_t)exp->pc_picture,
  (uintptr_t)exp->pc_open,
  (uintptr_t)exp->pc_close,
  (uintptr_t)exp->pc_notice,
  (uintptr_t)exp->pc_animate,
  (uintptr_t)exp->pc_animating,
  (uintptr_t)exp->pc_bar_build,
  (uintptr_t)exp->pc_bar_keys,
  (uintptr_t)exp->pc_input,
  (uintptr_t)exp->pc_tick,
  (uintptr_t)exp->pc_continue_card,
  (uintptr_t)exp->postcards_top,
  (uintptr_t)exp->postcards_bottom,
  (uintptr_t)exp->pc_palette_get,
  (uintptr_t)exp->backup_paper,
  (uintptr_t)exp->cheats_focus_text,
  (uintptr_t)exp->controls_ui,
  (uintptr_t)exp->cheats_ui,
  (uintptr_t)exp->cheats_keyboard,
  (uintptr_t)exp->controls_screen_open,
  (uintptr_t)exp->ui_confirm,
  (uintptr_t)exp->ui_confirm_action,
  (uintptr_t)exp->ui_confirm_pick_update,
  (uintptr_t)exp->ui_confirm_pick,
  (uintptr_t)exp->ui_confirm_pick_exit,
  (uintptr_t)exp->ui_confirm_choice,
  (uintptr_t)exp->ui_confirm_page,
  (uintptr_t)exp->ui_confirm_notice,
  (uintptr_t)exp->ui_confirm_destructive,
  (uintptr_t)exp->ui_confirm_destructive_action,
  (uintptr_t)exp->ui_confirm_ok,
  (uintptr_t)exp->ui_confirm_pick_n_page,
  (uintptr_t)exp->ui_confirm_pick_n,
  (uintptr_t)exp->ui_confirm_pick_x,
  (uintptr_t)exp->ui_dialog_pages,
  (uintptr_t)exp->ui_dialog_body,
  (uintptr_t)exp->ui_dialog_draw_page,
  (uintptr_t)exp->ui_dialog_card,
  (uintptr_t)exp->ui_dialog_draw,
  (uintptr_t)exp->ui_question_open,
  (uintptr_t)exp->ui_question_swap_keys,
  (uintptr_t)exp->ui_question_aside,
  (uintptr_t)exp->ui_question_turn_pending,
  (uintptr_t)exp->sys_settings.open,
  (uintptr_t)exp->sys_settings.rows,
  (uintptr_t)exp->sys_settings.read,
  (uintptr_t)exp->sys_settings.change,
  (uintptr_t)exp->sys_settings.clear,
  (uintptr_t)exp->sys_settings.reset,
  (uintptr_t)exp->sys_settings.close,
  (uintptr_t)exp->sys_settings.resume_requested,
  (uintptr_t)exp->sys_settings.reset_mode,
  (uintptr_t)exp->sys_settings.refresh_row,
  (uintptr_t)exp->sys_settings.option_name,
  (uintptr_t)exp->sys_settings.controls_reset,
  (uintptr_t)exp->sys_settings.pause_controls,
 };
 for(size_t i = 0; i < sizeof(fns) / sizeof(fns[0]); i++) {
  if(!bb_home_fn_in_code(fns[i], base, code_bytes))
   return false;
 }
 if(exp->options_action && !bb_home_fn_in_code((uintptr_t)exp->options_action, base, code_bytes))
  return false;
 return true;
}

static inline bool bb_ingame_image_should_eager_restore(bool keep_at_home, bool poison_on)
{
 return keep_at_home && !poison_on;
}

/* Pure refcount transition helpers (host-tested in tests/menu_overlay/home_host.c). */
static inline bool bb_ingame_ref_should_release(unsigned *depth, bool keep_now)
{
 if(!depth || *depth == 0u)
  return false;
 (*depth)--;
 return *depth == 0u && !keep_now;
}

/* Boot, reload, refcounted acquire/release, and query the in-game image (platform/3ds/bb_home_image.c). */
bool bb_ingame_image_boot(void);
void bb_ingame_image_log_boot(void);
bool bb_ingame_image_load(void);
bool bb_ingame_image_acquire(void);
void bb_ingame_image_release_ref(void);
void bb_ingame_image_restore(void);
void bb_ingame_image_release(void);
bool bb_ingame_image_loaded(void);
uint32_t bb_ingame_image_generation(void);
const bb_ingame_exports *bb_ingame_image_exports(void);
extern const bb_settings_ops bb_ingame_sys_settings;
#endif
