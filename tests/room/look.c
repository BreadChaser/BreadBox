#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "app_config.h"
#include "menu_look.h"
#include "room.h"
#include "theme.h"

psx3d_config g_cfg;
bool ui_wants_3d;
static bool closing, gpu = true, in_game, available, loaded, shelf_available = true, style_ok = true;
static unsigned opens, releases, cubbies, prepared, notices, style_calls;

bool aptShouldClose(void) { return closing; }
bool aptMainLoop(void) { return !closing; }
bool gspHasGpuRight(void) { return gpu; }
bool bb_session_active(void) { return in_game; }
bool video_room_3d(void) { return true; }
void video_gpu_idle(void) { assert(gpu && !closing); }
bool room_scene_open(void) { assert(gpu && !closing && !in_game); opens++; return loaded = available; }
const room_file *room_scene_file(void) { static const room_file file = {0}; return loaded ? &file : NULL; }
void room_scene_release(void) { assert(loaded && gpu && !closing); loaded = false; releases++; }
bool room_scene_style(const char *id) { assert(loaded && theme()->id == id); style_calls++; return style_ok; }
void room_scene_library_follow(bool now) { assert(loaded && now); cubbies++; }
bool shelf_scene_prepare(void) { assert(loaded); prepared++; return shelf_available; }
void shelf_scene_release(void) { assert(gpu && !closing); }
bool ui_confirm_action(const char *title, const char *message, const char *action, bool game)
{
 assert(strstr(title, "open its room") && *message && !strcmp(action, "A  Back") && !game);
 notices++;
 return true;
}

#include "../../app/ui/menu_look.c"

int main(void)
{
 int day = theme_default(), psx3d = theme_from_saved_id("psx3d"), simple = theme_from_saved_id("simple");
 theme_select(day);
 assert(!menu_look_apply(day, MENU_LOOK_RESUME));
 assert(opens == 1 && !loaded && g_cfg.theme == simple && theme_saved_index() == day && !ui_wants_3d);
 menu_look_room_notice();
 assert(notices == 1 && menu_look_apply(simple, MENU_LOOK_RESUME) && opens == 1);

 theme_select(psx3d);
 assert(menu_look_apply(psx3d, MENU_LOOK_RESUME) && opens == 1 && !ui_wants_3d);
 assert(!menu_look_apply(day, MENU_LOOK_SELECT));
 assert(opens == 2 && theme_saved_index() == psx3d && g_cfg.theme == psx3d);

 available = true;
 assert(menu_look_apply(day, MENU_LOOK_PREVIEW));
 assert(opens == 3 && loaded && cubbies == 1 && prepared == 1 && ui_wants_3d);
 assert(g_cfg.theme == day && theme_saved_index() == psx3d);
 assert(menu_look_apply(psx3d, MENU_LOOK_RESUME));
 assert(releases == 1 && !loaded && !ui_wants_3d && theme_saved_index() == psx3d);
 assert(menu_look_apply(day, MENU_LOOK_SELECT) && theme_saved_index() == day && opens == 4);

 // Switching styles while the Room is open: PREVIEW skips reload, RESUME/SELECT reloads,
 // and a failed style switch rolls back the theme and leaves the previous Room live.
 int night = theme_from_saved_id("night");
 assert(night != day);
 unsigned before_style = style_calls;
 assert(menu_look_apply(night, MENU_LOOK_PREVIEW) && loaded && style_calls == before_style);
 assert(g_cfg.theme == night && theme_saved_index() == day);
 style_ok = false;
 assert(!menu_look_apply(night, MENU_LOOK_SELECT) && loaded && style_calls == before_style + 1);
 assert(theme_saved_index() == day);
 menu_look_room_notice();
 assert(notices == 2);
 style_ok = true;
 assert(menu_look_apply(day, MENU_LOOK_RESUME) && loaded && g_cfg.theme == day);

 // The picker can go back even if the file disappears while the Room is hidden.
 assert(menu_look_apply(simple, MENU_LOOK_PREVIEW) && loaded && releases == 1 && !ui_wants_3d);
 available = false;
 assert(menu_look_apply(day, MENU_LOOK_RESUME) && opens == 4 && ui_wants_3d);

 closing = true;
 assert(!menu_look_apply(simple, MENU_LOOK_SELECT));
 closing = false;
 gpu = false;
 assert(!menu_look_apply(simple, MENU_LOOK_SELECT));
 gpu = true;
 in_game = true;
 assert(!menu_look_apply(simple, MENU_LOOK_SELECT));
 assert(loaded && releases == 1 && theme_saved_index() == day);
 in_game = false;

 // The game lifecycle released the old Room. The restore can fall back to Simple.
 room_scene_release();
 assert(!menu_look_apply(day, MENU_LOOK_RESUME));
 assert(opens == 5 && !loaded && theme_saved_index() == day && g_cfg.theme == simple && !ui_wants_3d);
 available = true;
 shelf_available = false;
 assert(!menu_look_apply(day, MENU_LOOK_SELECT));
 assert(opens == 6 && !loaded && theme_saved_index() == day && g_cfg.theme == simple && !ui_wants_3d);
 puts("Room look: boot and game restore fall back safely, previews cancel, and APT gates GPU work");
}
