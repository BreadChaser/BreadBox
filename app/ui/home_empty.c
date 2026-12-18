#include "ht_trace.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "app_policy.h"
#include "app_config.h"
#include "app_input.h"
#include "bb_platform.h"
#include "bb_registry.h"
#include "bb_index.h"
#include "breadbox_formats.h"
#include "games_dir.h"
#include "devtools.h"
#include "home.h"
#include "whatsnew.h"
#include "shelf.h"
#include "library.h"
#include "libui.h"
#include "platform_video.h"
#include "settings_ui.h"
#include "scene.h"
#include "uisound.h"
#include "ui.h"
#ifdef __3DS__
#include "r15_screens.h"
#endif
#include "page_turn.h"
#include "ui_pause.h"
#include "ui_format.h"
#include "cold_code.h"
#include "bb_update.h"
#include "dev_switches.h"
static float fade;
#include "home_presentation.h"
#define DEFAULT_GAMES_DIR "sdmc:/roms/psx"
/* The notice on the card: what happened, the folder (the card cuts it from the front, so its end shows) and what
 * the buttons do (ui_empty_notice); drawn while empty_msg_frames runs. */
static const char *empty_what;
static char empty_dir[PATH_LEN];
static int empty_msg_frames;
static PSX3D_COLD void empty_say(const char *what, const char *dir, const char *end)
{
	empty_what = what;
	if (dir) snprintf(empty_dir, sizeof(empty_dir), "%s%s", dir, end);   // the line's own closing dot stays with the path's end
	else empty_dir[0] = 0;
}

static void empty_top(void *ud); /* shared presentation */

static const ui_button_t empty_bar[3] = {
	{ KEY_B, "Menu", 0, false }, { KEY_Y, "Folders", UI_ICON_FOLDER, false }, { KEY_SELECT, "Rescan", UI_ICON_RESCAN, false },
};

static void empty_bottom(void *ud); /* shared presentation */

static PSX3D_COLD int empty_loop(void)
{

	fade = 1;
	empty_msg_frames = 0;
	bool checking = false;
	if (g_cfg.games_dir[0]) {   // a folder was chosen but holds no games: say so, don't just look unchanged
		if (bb_games_dir_gone) {   // the saved choice is kept: the card may only be unreadable for now
			empty_say("Can't read", g_cfg.games_dir, ".");
			empty_msg_frames = 1 << 30;   // stays until the folder reads or another is chosen
		} else
		{
		empty_say("No games found in", g_cfg.games_dir, ".");
		empty_msg_frames = 300;
		}
	}
	music_play(true);
	ui_wants_3d = true;
	int r = 0;
	while (aptMainLoop()) {
 HT("loop");
		bb_games_dir_probe probe = bb_games_dir_discover_poll();
		if (probe == BB_GAMES_DIR_FOUND) {
			checking = true;
			empty_say("Finding games in",g_cfg.games_dir,"...");
			empty_msg_frames = 1 << 30;
		} else if (probe == BB_GAMES_DIR_ABSENT) {
			if (g_cfg.games_dir[0]) empty_say("Can't read",g_cfg.games_dir,".");
			else empty_say("No games folder found.",NULL,"");
			empty_msg_frames = g_cfg.games_dir[0] ? 1 << 30 : 240;
		}
		if(bb_index_poll(true))shelf_library_changed();
		if(bb_system_total()>0){r=3;break;}
		if(checking && !bb_index_busy()) {
			checking = false;
			empty_say("Still no games in",g_cfg.games_dir,".");
			empty_msg_frames = 180;
		}
		HT("preload/dev begin");
        if (dev_tick(false)) { r = 3; break; }
		HT("dev done");
        int screen = dev_ui_take(); bb_whatsnew_room(screen, false, NULL);
		if (screen == DEV_UI_SETTINGS) {
            settings_ui_run(false, empty_top);
            if (settings_ui_take_folders()) { ui_page_navigate(PAGE_SETTINGS_FOLDERS); r = 2; break; }
            continue;
        }
		input_poll(); HT("input");
#ifdef __3DS__
		u32 k = r15_bar_card_touch(empty_bar, 3, empty_msg_frames > 0, 0, NULL, input_keys_down());
#else
		u32 k = ui_header_back(ui_bar_input(empty_bar, 3, input_keys_down()));
#endif
        k=ui_swap_keys(k,UI_SWAP_MENU);
		if (k & KEY_B) { sfx_play(SFX_BACK); r = 1; break; }
		if (k & KEY_Y) { sfx_play(SFX_SELECT); r = 2; break; }
		if (k & KEY_X) { sfx_play(SFX_SELECT); settings_ui_run(false, empty_top); if (settings_ui_take_folders()) { ui_page_navigate(PAGE_SETTINGS_FOLDERS); r = 2; break; } continue; }
		if (k & KEY_SELECT) {
			sfx_play(SFX_SELECT);
			if(!bb_games_dir_discover_start(true))sfx_play(SFX_ERROR);
		}
		music_update(); HT("music");

		if (fade > 0) fade = fmaxf(0, fade - 3.0f / 60.0f);
		if (empty_msg_frames > 0) empty_msg_frames--;
		// HOME > Close can end a library_load above (it polls aptMainLoop): nothing may be drawn after it
		if (!aptMainLoop() || !gspHasGpuRight()) { r = 0; break; }
		ui_begin();
		ui_page_present(false, empty_top, empty_bottom, NULL);
	}
	music_play(false);
	ui_wants_3d = false;
	return r;
}
/* The empty-library page is a page of the notebook: it turns in; leaving to the main menu or the shelf turns the next page in. */
PSX3D_COLD int home_empty_library_run(void)
{
	int r = empty_loop();
	if (r == 1 && aptMainLoop()) ui_page_navigate(PAGE_EMPTY_BACK);
	if (r == 3 && aptMainLoop()) ui_page_navigate(PAGE_EMPTY_REFRESH);
	return r;
}


#include "components/home_empty.inc"
