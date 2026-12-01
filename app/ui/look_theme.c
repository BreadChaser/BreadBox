#include <stdbool.h>
#include "theme.h"
#include "app_config.h"
#include "cold_code.h"
#include "ui_words.h"

/* PSX3D is the no-nonsense look: no menu animation (owner, 2026-11-25). */
static const bb_look looks[BB_LOOK_COUNT] BB_MENU_CONST = {
 { UI_ROOM_TITLE, "day", false, true, 1.0f },
 { "PSX3D", "psx3d", true, true, 0.0f },
 { "Simple", "simple", false, false, 1.0f },
};
PSX3D_COLD const bb_look *theme_look_get(int look)
{
 return &looks[look>=0 && look<BB_LOOK_COUNT ? look : BB_LOOK_ROOM];
}
PSX3D_COLD int theme_look(void) { return theme()->look; }
PSX3D_COLD bool theme_is_room(void) { return theme_look()==BB_LOOK_ROOM; }
BB_MENU_CODE float theme_anim_scale(void) { return theme_look_get(theme_look())->anim_scale; }
PSX3D_COLD void theme_select(int index)
{
 g_cfg.theme=index>=0 && index<theme_count() ? index : theme_default();
 theme_menu_refresh();
}
PSX3D_COLD void theme_select_look(int look)
{
 theme_select(theme_from_saved_id(theme_look_get(look)->saved_id));
}
