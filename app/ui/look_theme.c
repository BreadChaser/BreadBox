#include <stdbool.h>
#include "theme.h"
#include "theme_pack.h"
#include "app_config.h"
#include "cold_code.h"
#include "ui_words.h"

extern const bb_theme_pack *theme_pack_active(void) __attribute__((weak));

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
PSX3D_COLD bool theme_is_room(void)
{
 if (theme_pack_active) {
  const bb_theme_pack *p = theme_pack_active();
  if (p) return p->top_mode == BB_THEME_TOP_ROOM;
 }
 return theme_look()==BB_LOOK_ROOM;
}
BB_MENU_CODE float theme_anim_scale(void)
{
 if (theme_pack_active) {
  const bb_theme_pack *p = theme_pack_active();
  if (p && !p->is_builtin) return p->anim_scale;
 }
 return theme_look_get(theme_look())->anim_scale;
}
static int saved_override BB_MENU_DATA = -1;

BB_MENU_CODE int theme_saved_index(void)
{
 return saved_override < 0 ? g_cfg.theme : saved_override;
}

static BB_MENU_CODE void theme_use(int index, int saved)
{
 g_cfg.theme = index >= 0 && index < theme_count() ? index : theme_default();
 saved_override = saved == g_cfg.theme ? -1 : saved;
 theme_menu_refresh();
}

BB_MENU_CODE void theme_show(int index)
{
 theme_use(index, theme_saved_index());
}

BB_MENU_CODE void theme_select(int index)
{
 theme_use(index, -1);
}
PSX3D_COLD void theme_select_look(int look)
{
 theme_select(theme_from_saved_id(theme_look_get(look)->saved_id));
}
