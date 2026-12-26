// Frontend settings and core option overrides (config.c)
#pragma once
#include <stdbool.h>
#include "app_paths.h"

// config.c - frontend settings plus core option overrides
typedef struct {
	char last_dir[PATH_LEN];
	char games_dir[PATH_LEN];   // Y in the browser jumps here
	char reserved0[256];        // was last_title (the 2D library's selection, retired): no reader or writer.
	                            // Frozen per-frame play controls read the members below by offset; drop it when the
	                            // layout baseline moves.
	int  smooth;       // bilinear filtering
	int  theme;        // menu colours (theme.c), index into the theme table
	int  hand_skin;    // the room's hands: skin tone (HAND_SKINS), gloves (HAND_GLOVES)
	int  hand_glove;
	int  show_fps;
	int  stereo;       // 3D slider: 0 off, 1 screen depth, 2 real (per-object)
	int  stereo_screen; // 3D setting (New 3DS): 0 Real 3D, 1 Screen depth
	int  debug;        // show debug tools in the menu
	int  stretch;      // stretch the picture to 400x240
	int  sounds;       // interface sounds
	int  music;        // library music
	int  bottom_off;   // reserved for the frozen PS1 runner, always zero
	int  audio_stretch; // maximum slowdown in percent (forced on, defaults.ini)
	int  touch_stick;  // Old 3DS virtual right stick
	int  touch_click_left; // legacy pad orientation cached from the active frame
	int  controller;   // all-games Controller: 0 digital, 1 analog (DualShock at start)
	// main menu Continue: the last game played here (home.c)
	char last_game[256];        // its title ("" = name from the path)
	char last_game_save[256];   // save name it was started with ("" = from the path)
	char last_game_state[256];  // save name it ended up with (states/<this>.sta)
	char last_game_path[PATH_LEN];
} psx3d_config;

extern psx3d_config g_cfg;
void config_user_changed(const char *key);
bool config_setting_changed(const char *key);
void config_user_forget(const char *key);
int config_factory_value(const char *key);
void config_core_default(const char *key);
void config_customize_defaults(void);  /* after the default look has been applied */
void config_set_user_core_override(const char *key, const char *value);
int input_hotkey_factory(int slot);
bool config_present(void);        /* BreadBox has its own config.ini (or its backup / unfinished copy) */
bool config_import_psx3d(void);   /* first start beside PSX3D: its config.ini, copied */
/* config.ini "welcome", the first-launch welcome (welcome.c): -1 no key (a BreadBox from before it), 0 still to
 * show, 1 seen. Not a setting: no reset changes it. */
extern int config_welcome;
typedef enum { CONFIG_MISSING, CONFIG_READ, CONFIG_UNREADABLE, CONFIG_PARTIAL } config_result;
config_result config_load(void);
bool config_recover_defaults(void);
config_result config_recovery_prompt(config_result result);
void config_migrate_touch_side(void);
void config_save_on_exit(void); /* only an asynchronous settings write */
void config_save(void);   // the settings file: written by the later thread, not at all when nothing changed
bool config_save_sync(void);   // the same, and done (false: not written)
bool config_last_save_ok(void);   // the newest settings asked for are on the card (final after bb_save_settle)
bool config_save_notice_take(void);   // a write failed every try since the last call: show the save-failed notice
void config_reset_defaults(void);
bool config_game_reset(void);
bool config_game_clear(const char *key);
bool config_game_overridden(const char *key);
bool config_game_differs(const char *key);   /* overridden, and not equal to the value the game would have without it */
void config_game_drop_inherited(const char *key);   /* a per-game choice equal to the inherited value is dropped */
int config_controller(void);     // effective Controller for this game (1 = analog)
bool config_rewind_on(void);     // Rewind is on for the running game
void config_game_reset_advanced(const char *const *keys, int n);
bool config_control_overridden(int row);
const char *input_control_key(int row);
void config_control_clear(int row);

void config_controls_save(void);
void config_controls_defaults(void);
const char *config_core_override(const char *key);
bool config_widescreen(void);
int config_screen_mode(void);
void config_set_screen_mode(int mode);
void config_game_begin(const char *game);
void config_game_edit_begin(const char *game);
void config_game_set_screen(int mode);
void config_game_end(void);
void config_game_store(void);
bool config_in_game(void);
const char *config_game_key(void);
bool config_ws_fix(void);
void config_ws_sync(void);
void config_set_widescreen(bool on);
void config_set_core_override(const char *key, const char *value);

void config_sync_stereo(void);
void config_set_stereo_active(bool on);

/* Bottom-screen action rail preferences (stored outside psx3d_config so frozen offsets never move).
 * -1 = follow active theme pack default; 0 = left / off; 1 = right / on. */
int config_rail_side(void);
void config_rail_side_set(int side);
int config_rail_labels(void);
void config_rail_labels_set(int on);
/* Independent sidebar button/icon style override (-1 = Theme default, 0 = Hand-drawn, 1 = Clean). */
int config_button_style(void);
void config_button_style_set(int style);
/* Independent UI body font (app/ui/config_customize.c): "" = Theme, "hand", "clean", "classic", "mono", "pixel",
 * "rounded", or "sd:<name>" for sdmc:/3ds/BreadBox/Fonts/<name>.bcfnt. An unknown id is stored as Theme. */
const char *config_ui_font_id(void);
void config_ui_font_set_id(const char *id);
/* Independent prompt-icon pack: "" = Theme, "hand" (built-in sketches), "clean" (vector icons), or
 * "sd:<folder>" for sdmc:/3ds/BreadBox/Icons/<folder>/<icon>.png. */
const char *config_icon_pack_id(void);
void config_icon_pack_set_id(const char *id);
/* Independent paper override (-1 = Theme, 0 = Notebook, 1 = Blue grid, 2 = Black sketchbook, 3 = Green ledger). */
int config_paper_style(void);
void config_paper_style_set(int paper);
/* In-game bottom screen auto-dim on idle (outside psx3d_config so frozen offsets never move).
 * -1 = Auto (off for systems with auto_dim_off, on for others), 0 = Off, 1 = On. */
struct bb_system;
int config_auto_dim(void);
void config_auto_dim_set(int mode);
bool config_auto_dim_for(const struct bb_system *sys);
/* Audio boost for quiet games (outside psx3d_config so frozen offsets never move). 0=Off, 1=+3dB, 2=+6dB, 3=+9dB, 4=+12dB. */
int config_audio_boost(void);
void config_audio_boost_set(int level);

/* Physical Controls edits. Values are indexed by physical slot. */
void config_open_control_hotkeys(const char *key);
unsigned config_hidden_singles(unsigned clear);
