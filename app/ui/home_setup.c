/* Home's Setup lifecycle. Drawing is provided by the shared notebook. */
#include "home_presentation.h"
#include "app_config.h"
#include "app_input.h"
#include "app_log.h"
#include "app_main.h"
#include "bb_datapack.h"
#include "bb_index.h"
#include "bb_registry.h"
#include "bb_setup.h"
#include "bb_setup_view.h"
#include "cold_code.h"
#include "covers.h"
#include "devtools.h"
#include "games_dir.h"
#include "platform_video.h"
#include "shelf.h"
#include "look_theme.h"
#include "room.h"
#include "ui_motion.h"
#include "ui_pause.h"
#include "ui_trace.h"
#include "uisound.h"

/* Both Setup and ordinary Home present through the same clock. Refresh the
 * bookcase once after publication, before either eye draws the first room. */
BB_MENU_CODE float home_boot_progress(void)
{
	static u64 start BB_MENU_BSS;
	u64 now = svcGetSystemTick();
	if (!start) {
		if (theme_is_room()) room_scene_library_follow(true);
		start = now;
	}
	return ui_motion_boot_progress((float)(now - start) / SYSCLOCK_ARM11);
}

static bool setup_ready_logged BB_MENU_BSS;
static BB_MENU_CONST const ui_button_t back={KEY_B,"Back",UI_ICON_BACK,false};
#ifdef __3DS__
#include "r15_screens.h"
#define BACK_KEYS(keys) r15_bar_card_touch(&back,1,false,0,NULL,(keys))   /* Back sits in the bar card's left rail */
#else
#define BACK_KEYS(keys) ui_bar_input(&back,1,(keys))
#endif

static void held_bottom(void *unused)
{
	(void)unused;
	bb_setup_view_draw(BB_SETUP_VIEW_HELD, &back);
	ui_trace_begin("Setup", 0, 0, 0);
}
static void ready_bottom(void *unused)
{
	(void)unused;
	bb_setup_view_draw(BB_SETUP_VIEW_READY, &back);
	ui_trace_begin("Setup", 0, 0, 0);
	ui_trace_button(KEY_B, "Back", 0, 0, 0, 0);
}
static void background_bottom(void *unused)
{
	(void)unused;
	bb_setup_view_draw(BB_SETUP_VIEW_BACKGROUND, &back);
}

void bb_background_work_open(void (*top)(void *),void *context)
{
	while(aptMainLoop()){
		if(!gspHasGpuRight())break;
		if(dev_tick(false) || dev_ui_pending())break;
		if(covers_home_frame())continue;
		input_poll();
		u32 keys=BACK_KEYS(input_keys_down());
		if(ui_swap_keys(keys,UI_SWAP_MENU)&KEY_B)break;
		ui_begin();
		covers_collection_start();
		datapack_poll();
		video_present_vsync(false,top,background_bottom,context);
	}
}

BB_MENU_CODE
bool home_setup_frame(bool *setup_seen, bool *first_frame,
                      void (*present)(void (*bottom)(void *)))
{
	if (!bb_setup_tick() && !*setup_seen) return false;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
	const bool held=false;   /* Back leaves during the save move too: it goes on behind the menu */
#define setup_dismiss bb_setup_leave
#else
	bool held=bb_setup_moving_saves();
#define setup_dismiss bb_setup_dismiss
#endif
	if (!gspHasGpuRight()) return true;
	if (held) {
		setup_ready_logged = false;
		dev_tick_keys();
	} else {
		if (!setup_ready_logged) {
			setup_ready_logged = true;
			static const char ready_msg[] BB_MENU_TEXT_CONST = "setup: ready\n";
			log_printf(ready_msg);
		}
		if (dev_tick(false) || dev_ui_pending()) {
			setup_dismiss();
			*setup_seen = false;
			return false;
		}
	}
	input_poll();
	if (covers_home_frame()) return true;
	if (!held) {
		covers_collection_start();
		datapack_poll();
	}
	if (!held && (BACK_KEYS(input_keys_down()) & KEY_B)) {
		static const char done_msg[] BB_MENU_TEXT_CONST = "setup: done\n";
		log_printf(done_msg);
		setup_dismiss();
		*setup_seen = false;
		sfx_play(SFX_BACK);
		return true;
	}
	*setup_seen = true;
	music_update();
	present(held?held_bottom:ready_bottom);
	if (*first_frame) {
		*first_frame=false;
		boot_mark("first frame");
		music_stream();
	}
	return true;
}

BB_MENU_CODE bool home_refresh_game_list(void)
{
	bool have_games = bb_system_total() != 0;
	if (have_games) covers_collection_start();
	return have_games;
}

BB_MENU_CODE void home_welcome_collection_poll(void)
{
	bb_games_dir_discover_poll();
	if (g_cfg.games_dir[0] && bb_index_poll(true)) shelf_library_changed();
}
