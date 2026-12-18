/* Which game Home's Continue is for (the last one started): its tile is a launch target only while the snapshot on
 * screen was read for it (home_continue.inc). */
#include "app_config.h"
#include "bb_save.h"
#include "home.h"
#include "ui_format.h"
#include "cold_code.h"
unsigned bb_home_continue_key(void)
{unsigned h=2166136261u;for(const char *c=g_cfg.last_game_path;*c;c++)h=(h^(unsigned char)*c)*16777619u;for(const char *c=g_cfg.last_game_save;*c;c++)h=(h^(unsigned char)*c)*16777619u;return h;}

BB_MENU_CODE __attribute__((optimize("Oz")))
void home_clean_title(const char *title, char *out, size_t cap)
{
 ui_clean_title(title, out, cap);
}

// A game started here: the main menu continues it next time.
BB_MENU_CODE __attribute__((optimize("Oz")))
void home_note_game(const char *path, const char *save_name, const char *title, const char *state_name)
{
	if (bb_save_stopped()) return; // stopped at its Continue point: never ran, the Room keeps its last game
	// A library launch has no title ("" = from the path): Last played and Continue name it as the library does
	char derived[sizeof(g_cfg.last_game)];
	if ((!title || !title[0]) && state_name && state_name[0]) {
		home_clean_title(state_name, derived, sizeof(derived));
		title = derived;
	}
	if (!strcmp(g_cfg.last_game_path, path) && !strcmp(g_cfg.last_game_state, state_name) &&
	    !strcmp(g_cfg.last_game, title ? title : "") && !strcmp(g_cfg.last_game_save, save_name ? save_name : ""))
		return;
	snprintf(g_cfg.last_game_path, sizeof(g_cfg.last_game_path), "%s", path);
	snprintf(g_cfg.last_game_state, sizeof(g_cfg.last_game_state), "%s", state_name);
	ui_copy_text(g_cfg.last_game, sizeof(g_cfg.last_game), title ? title : "");
	snprintf(g_cfg.last_game_save, sizeof(g_cfg.last_game_save), "%s", save_name ? save_name : "");
	config_save();
	cont_request_refresh(); /* Auto-import can change Continue while the room is open. */
}
