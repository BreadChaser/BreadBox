/* App-side state holder and refcounted trampolines for Pause, Postcards,
 * Questions, Dialogs, Features, and Controls launcher
 * living in romfs:/modules/ingame.bbp (0x0d300000, 256 KiB cap).
 *
 * Gameplay hot paths (bb_pause_active, bb_pause_begin, bb_pause_notice,
 * bb_pause_suspend/restore, bb_pause_quit_*, bb_continue_went_back*,
 * bb_pause_last_picture, bb_controls_device_open*) run purely in the app
 * and NEVER load ingame.bbp. GPL-2.0-or-later. */
#include <3ds.h>
#include <stdio.h>
#include <string.h>
#include "app_config.h"
#include "app_input.h"
#include "app_main.h"
#include "bb_feature_ui.h"
#include "bb_pause.h"
#include "bb_pause_host_state.h"
#include "bb_registry.h"
#include "bb_save.h"
#include "bb_settings.h"
#include "cold_code.h"
#include "controls_diagram_overlay.h"
#include "controls_screen.h"
#include "history.h"
#include "ingame_image.h"
#include "last_picture.h"
#include "postcard_palette.h"
#include "postcards.h"
#include "ui.h"
#include "ui_format.h"
#include "ui_pause.h"
#include "ui_words.h"
#if BB_PROGRESS_PATHS
#include "bb_paths.h"
#endif

BB_MENU_OBJECT_TEXT_CONST;

/* ---- Shared app-owned Pause & Dialog state (survives unload/poison) ---- */
static bb_pause_host_state host_state BB_MENU_BSS;
static bool host_state_inited BB_MENU_BSS;
static bool scene_held BB_MENU_BSS;
static bool sys_model_held BB_MENU_BSS;
static uint32_t sys_model_gen BB_MENU_BSS;

void bb_ingame_image_on_hard_release(void)
{
 scene_held = false;
 sys_model_held = false;
}

bb_pause_host_state *bb_pause_host_state_get(void)
{
 if(!host_state_inited) {
  host_state_inited = true;
  host_state.closing_row = -1;
  host_state.pressed_row = -1;
 }
 return &host_state;
}

/* ---- Const UI data kept in app .rodata so callers never hold image pointers ---- */
const ui_button_t bb_pause_bar[3] = {
 { KEY_B, "Resume", UI_ICON_PLAY, false },
 { KEY_X, "Save", UI_ICON_SAVE, false },
 { KEY_A, "Select", UI_ICON_OPEN, false },
};
const ui_button_t bb_continue_bar[4] = {
 { KEY_B, "Back", UI_ICON_BACK, R15_BAR_ANSWERS },
 { KEY_X, "Start over", UI_ICON_START, false },
 { KEY_A, "Continue", UI_ICON_PLAY, false },
 { KEY_Y, "Older", UI_ICON_LOAD, false },
};
const char saving_postcard[] BB_MENU_CONST = "Saving...";
const char bb_continue_over_failed[] BB_MENU_CONST = UI_CONTINUE_OVER_FAILED;

static const char *const kind_name[] = {
 "Resume", "Undo", "Save postcard", "Load postcard", "Settings",
 "Controls", "Cheats", "", UI_RESTART_GAME, "Quit game",
};
static const unsigned char kind_icon[] = {
 UI_ICON_PLAY, UI_ICON_BACK, UI_ICON_SAVE, UI_ICON_LOAD, UI_ICON_SLIDERS,
 UI_ICON_PADS, UI_ICON_STAR, UI_ICON_NONE, UI_ICON_RESET, UI_ICON_EXIT,
};
_Static_assert(sizeof(kind_name) / sizeof(*kind_name) == BB_PAUSE_KINDS &&
               sizeof(kind_icon) == BB_PAUSE_KINDS, "one name and icon per shared row");

/* ---- Worker-safe & launch-time controls model (never loads ingame.bbp) ---- */
bb_controls bb_active_controls BB_MENU_BSS;
static void controls_open_common(bb_controls *c, const void *game,
                                 const char *sys, const char *key, bool shoulders)
{
 const uint32_t keys[] = {
  KEY_A, KEY_B, KEY_X, KEY_Y, KEY_L, KEY_R,
  g_new3ds ? KEY_ZL : 0, g_new3ds ? KEY_ZR : 0,
  KEY_START, KEY_SELECT,
  KEY_UP | KEY_CPAD_UP, KEY_DOWN | KEY_CPAD_DOWN,
  KEY_LEFT | KEY_CPAD_LEFT, KEY_RIGHT | KEY_CPAD_RIGHT,
 };
#if BB_PROGRESS_PATHS
 (void)sys; (void)key;
 bb_controls_open_game(c, (const bbp_game *)game, g_new3ds ? BB_NEW : BB_OLD, keys, shoulders);
#else
 (void)game;
 bb_controls_open(c, sys, key, g_new3ds ? BB_NEW : BB_OLD, keys, shoulders);
#endif
}
#if BB_PROGRESS_PATHS
BB_MENU_CODE void bb_controls_device_open_game(bb_controls *c, const bbp_game *game, bool shoulders)
{
 controls_open_common(c, game, NULL, NULL, shoulders);
}
void bb_controls_device_open(bb_controls *c, const char *sys, const char *key, bool shoulders)
{
 bbp_game game = { .system = sys, .key = key };
 if(key && sys) {
  const bb_system_t *system = bb_system_by_id(sys);
  if(system && system->shell && system->shell->progress_folder)
   game.progress_dir = system->shell->progress_folder(key);
 }
 bb_controls_device_open_game(c, &game, shoulders);
}
#else
void bb_controls_device_open(bb_controls *c, const char *sys, const char *key, bool shoulders)
{
 controls_open_common(c, NULL, sys, key, shoulders);
}
#endif

/* ---- Gameplay-hot & session-state functions (zero ingame.bbp loads) ---- */
static void quit_picture_drop(void)
{
 if(host_state.quit_px)
  linearFree(host_state.quit_px);
 host_state.quit_px = NULL;
}

bool bb_pause_last_picture(const char *game_path)
{
 if(!host_state.quit_px)
  return false;
 bb_last_picture_save(game_path, host_state.quit_px,
                      (int)host_state.quit_w, (int)host_state.quit_h, (int)host_state.quit_w);
 quit_picture_drop();
 return true;
}

bool bb_pause_quit_chosen(void) { return host_state.quit_chosen; }
void bb_pause_quit_mark(void) { host_state.quit_chosen = true; }
void bb_pause_quit_clear(void) { host_state.quit_chosen = false; }

void bb_pause_begin(const bb_pause_config *c)
{
 quit_picture_drop();
 host_state.undo_card.file_plus_one = 0;
 host_state.config = *c;
 host_state.menu_row = host_state.state_slot = 0;
 host_state.paused = host_state.undo_ready = false;
 host_state.undo_delete = host_state.undo_checked = false;
 host_state.menu_list.init = false;
 host_state.notice_until = 0;
}

void bb_pause_notice(const char *s)
{
 snprintf(host_state.notice, sizeof(host_state.notice), "%s", s);
 host_state.notice_until = svcGetSystemTick() + 3ULL * SYSCLOCK_ARM11;
}

bool bb_pause_active(void) { return host_state.paused; }
void bb_pause_reset(void) { bb_save_pause_over(); if(host_state.config.reset) host_state.config.reset(); }
bool bb_pause_suspend(bool make_continue)
{
 host_state.config.pause(true);
 return bb_save_checkpoint(make_continue);
}
void bb_pause_restore(void)
{
 if(host_state.config.rebase)
  host_state.config.rebase();
 if(!host_state.paused)
  host_state.config.pause(false);
}

void bb_continue_went_back(void) { host_state.went_back = true; }
bool bb_continue_went_back_take(void)
{
 bool b = host_state.went_back;
 host_state.went_back = false;
 return b;
}
BB_MENU_CODE void bb_pause_continue_note_set(const char *note)
{
 host_state.session_continue_note = note;
}

PSX3D_COLD void bb_pause_rows_open(void) { host_state.closing_row = host_state.pressed_row = -1; }
PSX3D_COLD void bb_pause_card_open(int *row) { bb_pause_rows_open(); host_state.open_card_row = row; }
const char *bb_pause_row_name(int kind) { return kind >= 0 && kind < BB_PAUSE_KINDS ? kind_name[kind] : ""; }
unsigned char bb_pause_row_icon(int kind) { return kind >= 0 && kind < BB_PAUSE_KINDS ? kind_icon[kind] : UI_ICON_NONE; }

const char *bb_pause_hotkey(int i)
{
 static char out[32] BB_MENU_BSS;
 const char *name = input_hotkey_combo_name(input_hotkey_get(i));
 if(!strcmp(name, "off"))
  return "";
 return ui_keys_text(name, out, sizeof(out));
}

BB_MENU_CODE void bb_undo_mark(void) { host_state.undo_time = history_now(); }
BB_MENU_CODE const char *bb_undo_age(void)
{
 static char age[24] BB_MENU_BSS;
 history_age_text(age, sizeof(age), host_state.undo_time);
 return age;
}

void bb_pause_scene_set(const char *title, void (*box)(float *), void (*game)(void *))
{
 host_state.paused_scene.title = title;
 host_state.paused_scene.box = box;
 host_state.paused_scene.game = game;
 if(game && !scene_held) {
  if(bb_ingame_image_acquire())
   scene_held = true;
 } else if(!game && scene_held) {
  scene_held = false;
  bb_ingame_image_release_ref();
 }
}

void ui_confirm_set_bg(void (*draw)(void *), void *ud)
{
 host_state.pick_bg = draw;
 host_state.pick_bg_ud = ud;
}

/* ---- Refcounted trampolines into romfs:/modules/ingame.bbp ---- */
static const bb_ingame_exports *acquire_exp(void)
{
 if(!bb_ingame_image_acquire())
  return NULL;
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 if(!exp)
  bb_ingame_image_release_ref();
 return exp;
}

#define CALL_VOID(field, ...) do { \
 const bb_ingame_exports *_e = acquire_exp(); \
 if(_e && _e->field) { _e->field(__VA_ARGS__); } \
 if(_e) bb_ingame_image_release_ref(); \
} while(0)

#define CALL_RET(ret_type, def, field, ...) do { \
 const bb_ingame_exports *_e = acquire_exp(); \
 ret_type _r = (def); \
 if(_e && _e->field) _r = _e->field(__VA_ARGS__); \
 if(_e) bb_ingame_image_release_ref(); \
 return _r; \
} while(0)

/* Pause card & Continue */
BB_MENU_CODE bool bb_pause_run(void) { CALL_RET(bool, false, pause_run); }
int bb_pause_prompt(void) { CALL_RET(int, BB_CONTINUE_BACK, pause_prompt); }
bool bb_pause_confirm(const char *t, const char *x, const char *a) { CALL_RET(bool, false, pause_confirm, t, x, a); }
bool bb_pause_quick(bool save) { CALL_RET(bool, false, pause_quick, save); }
BB_MENU_CODE void bb_quick_wait(bool save, bool show_game) { CALL_VOID(quick_wait, save, show_game); }
BB_MENU_CODE bool pause_ready_visible(void) { CALL_RET(bool, true, pause_ready_visible); }
PSX3D_COLD bool bb_pause_closing(int *row, u32 *keys) { CALL_RET(bool, false, pause_closing, row, keys); }
PSX3D_COLD u32 bb_pause_swap_keys(int row, u32 keys, u32 swaps) { CALL_RET(u32, keys, pause_swap_keys, row, keys, swaps); }
PSX3D_COLD u32 bb_pause_card_swap_keys(u32 keys, u32 swaps) { CALL_RET(u32, keys, pause_card_swap_keys, keys, swaps); }
void bb_pause_row_value(int kind, const bb_pause_slots *sl, ui_card_row_t *out) { CALL_VOID(pause_row_value, kind, sl, out); }
void bb_pause_slots_saved(bb_pause_slots *s, int card) { CALL_VOID(pause_slots_saved, s, card); }
BB_MENU_TAIL u32 bb_pause_card_input(const ui_button_t *bar, int nbar, u32 keys) { CALL_RET(u32, keys, pause_card_input, bar, nbar, keys); }
void bb_pause_present_top(const char *title, const float *box, void (*game)(void *), const bb_pause_slots *s) { CALL_VOID(pause_present_top, title, box, game, s); }
void bb_pause_present_card(const flist_t *list, int n, int sel, void (*row)(int, void *, ui_card_row_t *), void *ud,
                           const char *title, const char *notice, const ui_button_t *bar, int nbar)
{
 CALL_VOID(pause_present_card, list, n, sel, (void *)row, ud, title, notice, bar, nbar);
}
bool bb_pause_scene_top(const char *tag) { CALL_RET(bool, false, pause_scene_top, tag); }
int bb_continue_input(u32 keys, bool older) { CALL_RET(int, BB_CONTINUE_ASK, continue_input, keys, older); }
void bb_continue_present_top(const char *title, C3D_Tex *tex, float tw, float th, u32 saved) { CALL_VOID(continue_present_top, title, tex, tw, th, saved); }
void bb_continue_present_card(const char *title, C3D_Tex *tex, float tw, float th, u32 saved,
                              const char *stamp, bool older, const char *note)
{
 CALL_VOID(continue_present_card, title, tex, tw, th, saved, stamp, older, note);
}
void bb_pause_shared_game(void *ud) { CALL_VOID(pause_shared_game, ud); }

/* Pause panel adapter (emu.c) */
BB_MENU_TAIL void bb_pause_panel_update(flist_t *list, int sel, int n) { CALL_VOID(pause_panel_update, list, sel, n); }
BB_MENU_TAIL void bb_pause_panel_rows(const flist_t *list, int n, int sel, void (*read)(int, void *, ui_card_row_t *),
                                      void *data, const ui_card_t *card)
{
 CALL_VOID(pause_panel_rows, list, n, sel, (void *)read, data, card);
}
BB_MENU_TAIL void bb_pause_panel_bar(const ui_button_t *bar, int nbar) { CALL_VOID(pause_panel_bar, bar, nbar); }
BB_MENU_TAIL u32 bb_pause_panel_input(const flist_t *list, int n, int *sel, u32 keys) { CALL_RET(u32, keys, pause_panel_input, list, n, sel, keys); }
BB_MENU_TAIL bool bb_pause_panel_controls_selected(void)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 return exp && exp->pause_panel_controls_selected ? exp->pause_panel_controls_selected() : false;
}
BB_MENU_TAIL void bb_pause_frame_top(const ui_tag_t *tag, const float *box, void (*game)(void *), void *ud) { CALL_VOID(pause_frame_top, tag, box, game, ud); }

/* Postcards board & palette */
void pc_card_clear(pc_card *c) { CALL_VOID(pc_card_clear, c); }
bool pc_picture(pc_card *c, const u16 *px, unsigned w, unsigned h) { CALL_RET(bool, false, pc_picture, c, px, w, h); }
void pc_open(pc_view *v, bool saving, bool has_continue, const char *game, const char *stamp) { CALL_VOID(pc_open, v, saving, has_continue, game, stamp); }
void pc_close(pc_view *v) { CALL_VOID(pc_close, v); }
void pc_notice(pc_view *v, const char *text) { CALL_VOID(pc_notice, v, text); }
void pc_animate(pc_view *v, int anim, int card) { CALL_VOID(pc_animate, v, anim, card); }
bool pc_animating(const pc_view *v)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 return exp && exp->pc_animating ? exp->pc_animating(v) : false;
}
int pc_bar_build(ui_button_t *out, bool saving, bool confirm, bool used, bool slot, bool backups)
{
 CALL_RET(int, 0, pc_bar_build, out, saving, confirm, used, slot, backups);
}
u32 pc_bar_keys(const pc_view *v, u32 edges) { CALL_RET(u32, edges, pc_bar_keys, v, edges); }
bool pc_input(pc_view *v, u32 *keys) { CALL_RET(bool, false, pc_input, v, keys); }
void pc_tick(pc_view *v, float dt) { CALL_VOID(pc_tick, v, dt); }
void pc_continue_card(const pc_continue *c) { CALL_VOID(pc_continue_card, c); }
void postcards_top(void *view) { CALL_VOID(postcards_top, view); }
void postcards_bottom(void *view) { CALL_VOID(postcards_bottom, view); }
PSX3D_COLD void pc_palette_get(pc_palette *palette) { CALL_VOID(pc_palette_get, palette); }
int backup_paper(pc_view *v, pc_palette *p) { CALL_RET(int, 0, backup_paper, v, p); }

/* Features & Controls overlay launcher */
BB_MENU_CODE bool bb_cheats_focus_text(const char **kind, const char **text)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 return exp && exp->cheats_focus_text ? exp->cheats_focus_text(kind, text) : false;
}
bool bb_controls_ui(bb_controls *c, bool game) { CALL_RET(bool, false, controls_ui, c, game); }
bool bb_cheats_ui(const bb_cheat_ops *ops, bool game) { CALL_RET(bool, false, cheats_ui, ops, game); }
const char *bb_cheats_keyboard(bb_cheats *c) { CALL_RET(const char *, NULL, cheats_keyboard, c); }
bb_cheats *bb_active_cheats BB_MENU_BSS;
static BB_MENU_CODE int file_count(void) { return bb_active_cheats ? (int)bb_cheats_count(bb_active_cheats) : 0; }
static BB_MENU_CODE const char *file_label(int i) { return bb_active_cheats ? bb_cheats_label(bb_active_cheats, (unsigned)i) : ""; }
static BB_MENU_CODE const char *file_value(int i) { return bb_active_cheats && bb_cheats_enabled(bb_active_cheats, (unsigned)i) ? "On" : "Off"; }
static BB_MENU_CODE void file_enter(void) { if(bb_active_cheats) bb_cheats_enter(bb_active_cheats); }
static BB_MENU_CODE void file_leave(void) { if(bb_active_cheats) bb_cheats_leave(bb_active_cheats); }
static BB_MENU_CODE const char *file_toggle(int i) { return bb_active_cheats && bb_cheats_toggle(bb_active_cheats, (unsigned)i) ? NULL : bb_active_cheats ? bb_cheats_refusal(bb_active_cheats) : "Could not save cheats"; }
static BB_MENU_CODE const char *file_add(void) { return bb_active_cheats ? bb_cheats_keyboard(bb_active_cheats) : NULL; }
static BB_MENU_CODE const char *file_note(int i) { return bb_active_cheats ? bb_cheats_note(bb_active_cheats, (unsigned)i) : NULL; }
BB_MENU_CONST const bb_cheat_ops bb_file_cheats = { file_count, file_label, file_value, file_toggle, file_add, file_note, file_enter, file_leave };
BB_MENU_CODE void bb_menu_cheats_ui(bb_cheats *file)
{
 bb_cheats *previous = bb_active_cheats;
 bb_active_cheats = file;
 bb_cheats_ui(&bb_file_cheats, false);
 bb_active_cheats = previous;
}
bool bb_controls_screen_open(bb_controls_diagram_request *request, bool show_game) { CALL_RET(bool, false, controls_screen_open, request, show_game); }

/* Questions, Dialogs & Continue Question Guard */
bool ui_confirm(const char *t, const char *m, bool g) { CALL_RET(bool, false, ui_confirm, t, m, g); }
bool ui_confirm_action(const char *t, const char *m, const char *a, bool g) { CALL_RET(bool, false, ui_confirm_action, t, m, a, g); }
bool ui_confirm_pick_update(const char *t, const char *m, const char *y, const char *n, void (*u)(void *), void *arg) { CALL_RET(bool, false, ui_confirm_pick_update, t, m, y, n, u, arg); }
bool ui_confirm_pick(const char *t, const char *m, const char *y, const char *n) { CALL_RET(bool, false, ui_confirm_pick, t, m, y, n); }
BB_MENU_CODE bool ui_confirm_pick_exit(const char *t, const char *m, const char *y, const char *n) { CALL_RET(bool, false, ui_confirm_pick_exit, t, m, y, n); }
bool ui_confirm_choice(const char *t, const char *m, const char *a, const char *b, bool g) { CALL_RET(bool, false, ui_confirm_choice, t, m, a, b, g); }
BB_MENU_CODE bool ui_confirm_page(const char *t, const char *m, const char *a, const char *b, bool g) { CALL_RET(bool, false, ui_confirm_page, t, m, a, b, g); }
BB_MENU_CODE bool ui_confirm_notice(const char *t, const char *m, const char *a, const char *b, bool g) { CALL_RET(bool, false, ui_confirm_notice, t, m, a, b, g); }
BB_MENU_CODE bool ui_confirm_destructive(const char *t, const char *m, const char *a, const char *b, bool g) { CALL_RET(bool, false, ui_confirm_destructive, t, m, a, b, g); }
BB_MENU_CODE bool ui_confirm_destructive_action(const char *t, const char *m, const char *a, bool g) { CALL_RET(bool, false, ui_confirm_destructive_action, t, m, a, g); }
void ui_confirm_ok(const char *t, const char *m, bool g) { CALL_VOID(ui_confirm_ok, t, m, g); }
PSX3D_COLD int ui_confirm_pick_n_page(const char *t, const char *m, const char *const *ans, int n, int lit, int page) { CALL_RET(int, -1, ui_confirm_pick_n_page, t, m, ans, n, lit, page); }
PSX3D_COLD int ui_confirm_pick_n(const char *t, const char *m, const char *const *ans, int n, int lit) { CALL_RET(int, -1, ui_confirm_pick_n, t, m, ans, n, lit); }
PSX3D_COLD int ui_confirm_pick_x(const char *t, const char *m, const char *const *ans, int n, int lit) { CALL_RET(int, -1, ui_confirm_pick_x, t, m, ans, n, lit); }
int ui_dialog_pages(const char *text) { CALL_RET(int, 1, ui_dialog_pages, text); }
void ui_dialog_body(const char *t, const char *s, const char *x, int p) { CALL_VOID(ui_dialog_body, t, s, x, p); }
void ui_dialog_draw_page(const char *t, const char *s, const char *x, int p, const ui_button_t *bar, int n) { CALL_VOID(ui_dialog_draw_page, t, s, x, p, bar, n); }
void ui_dialog_card(const flist_t *f, int n, int sel, void (*row)(int, void *, ui_card_row_t *), void *ud,
                    const char *t, const ui_button_t *bar, int nbar)
{
 CALL_VOID(ui_dialog_card, f, n, sel, (void *)row, ud, t, bar, nbar);
}
void ui_dialog_draw(const char *t, const char *s, const char *x, const ui_button_t *bar, int n) { CALL_VOID(ui_dialog_draw, t, s, x, bar, n); }
void ui_question_open(void) { CALL_VOID(ui_question_open); }
u32 ui_question_swap_keys(u32 keys, u32 swap_mask) { CALL_RET(u32, keys, ui_question_swap_keys, keys, swap_mask); }
bool ui_question_aside(void) { CALL_RET(bool, false, ui_question_aside); }
bool ui_question_turn_pending(unsigned route) { CALL_RET(bool, false, ui_question_turn_pending, route); }

/* System Settings B model (holds one ingame.bbp ref between open and close) */
static bool sys_settings_open_trampoline(const bb_settings_context *context)
{
 if(!bb_ingame_image_acquire())
  return false;
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 bool ok = exp && exp->sys_settings.open && exp->sys_settings.open(context);
 if(!ok) {
  bb_ingame_image_release_ref();
  return false;
 }
 sys_model_held = true;
 sys_model_gen = bb_ingame_image_generation();
 return true;
}
static unsigned sys_settings_rows_trampoline(void)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 return exp && exp->sys_settings.rows ? exp->sys_settings.rows() : 0u;
}
static bool sys_settings_read_trampoline(unsigned index, bb_settings_row *out)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 return exp && exp->sys_settings.read ? exp->sys_settings.read(index, out) : false;
}
static void sys_settings_change_trampoline(int id, int dir)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 if(exp && exp->sys_settings.change)
  exp->sys_settings.change(id, dir);
}
static void sys_settings_clear_trampoline(int id)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 if(exp && exp->sys_settings.clear)
  exp->sys_settings.clear(id);
}
static void sys_settings_reset_trampoline(bb_settings_reset scope)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 if(exp && exp->sys_settings.reset)
  exp->sys_settings.reset(scope);
}
static void sys_settings_close_trampoline(void)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 if(exp && exp->sys_settings.close)
  exp->sys_settings.close();
 if(sys_model_held) {
  sys_model_held = false;
  if(sys_model_gen == bb_ingame_image_generation())
   bb_ingame_image_release_ref();
 }
}
static bool sys_settings_resume_trampoline(void)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 return exp && exp->sys_settings.resume_requested ? exp->sys_settings.resume_requested() : false;
}
static bb_settings_reset_mode sys_settings_reset_mode_trampoline(void)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 return exp && exp->sys_settings.reset_mode ? exp->sys_settings.reset_mode() : BB_RESET_BLOCKED;
}
static bool sys_settings_refresh_trampoline(int id, bb_settings_row *out)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 return exp && exp->sys_settings.refresh_row ? exp->sys_settings.refresh_row(id, out) : false;
}
static const char *sys_settings_option_name_trampoline(int id, unsigned index)
{
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 return exp && exp->sys_settings.option_name ? exp->sys_settings.option_name(id, index) : NULL;
}

const bb_settings_ops bb_ingame_sys_settings = {
 sys_settings_open_trampoline,
 sys_settings_rows_trampoline,
 sys_settings_read_trampoline,
 sys_settings_change_trampoline,
 sys_settings_clear_trampoline,
 sys_settings_reset_trampoline,
 sys_settings_close_trampoline,
 sys_settings_resume_trampoline,
 sys_settings_reset_mode_trampoline,
 sys_settings_refresh_trampoline,
 .option_name = sys_settings_option_name_trampoline,
};
