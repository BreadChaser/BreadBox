// Menu backdrops follow the selected look. Pause dialogs, and every card drawn while a game
// holds the memory (a launch's loading card, its questions), keep the plain page color.
// Call only from menu draw callbacks.
#include <citro2d.h>
#include "scene.h"
#include "theme.h"
#include "app_config.h"
#include "app_log.h"
#include "bb_registry.h"
#include "shelf.h"
#include "list_look.h"
#ifdef __3DS__
#include "cold_code.h"
#endif
#ifndef BB_MENU_CODE
#define BB_MENU_CODE __attribute__((noinline))
#define BB_MENU_CONST
#define BB_LATE_BSS
#endif

void scene_draw(bool is_bottom)
{
	if (config_in_game() || bb_session_active()) {   // the menu was released for the game: build nothing of it again
		C2D_DrawRectSolid(0, 0, .1f, is_bottom ? 320 : 400, 240, theme()->surface);
		return;
	}
 if(theme_is_room())shelf_scene_backdrop(is_bottom);
 else list_look_backdrop(is_bottom);
}

static unsigned menu_refused BB_LATE_BSS;
static bool menu_refused_logged BB_LATE_BSS;
BB_MENU_CONST static const char refused_line[] = "menu: %s not built: a game holds the memory\n";
/* Between the menu's release for a game and the game's end nothing of the menu may be made
 * again: it would stay held through the whole game (0.9.5: the shelf rebuilt by the GBA
 * loading card cost the game 373 KB of heap). Every menu builder asks here first. */
BB_MENU_CODE bool scene_menu_may_build(const char *what)
{
	if (!bb_session_active()) {
		menu_refused_logged = false;
		return true;
	}
	menu_refused++;
	if (!menu_refused_logged) {
		menu_refused_logged = true;
		log_printf(refused_line, what);
	}
	return false;
}
BB_MENU_CODE unsigned scene_menu_refusals(void) { return menu_refused; }
