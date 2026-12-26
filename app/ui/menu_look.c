#include "menu_look.h"
#include "app_config.h"
#include "bb_registry.h"
#include "cold_code.h"
#include "platform_video.h"
#include "room.h"
#include "shelf.h"
#include "theme.h"
#include "theme_pack.h"
#include "ui.h"

extern const bb_theme_pack *theme_pack_get(int index) __attribute__((weak));
extern const char *theme_pack_room_style_id(const bb_theme_pack *pack) __attribute__((weak));
extern bool theme_pack_room_path(const bb_theme_pack *pack, char *out, size_t cap) __attribute__((weak));
extern bool theme_assets_sync_active(void) __attribute__((weak));
extern void room_scene_set_path(const char *path) __attribute__((weak));
extern bool room_scene_path_differs(const char *path) __attribute__((weak));

BB_MENU_OBJECT_TEXT_CONST;

bool menu_look_apply(int index, menu_look_mode mode)
{
 if (aptShouldClose() || !gspHasGpuRight() || bb_session_active()) return false;

 bool uses_room = theme_get(index)->look == BB_LOOK_ROOM;
 bool room_open = room_scene_file() != NULL;
 int prev_theme = g_cfg.theme, prev_saved = theme_saved_index();
 char want_room[BB_THEME_PATH_MAX] = "";
 if (uses_room && theme_pack_get && theme_pack_room_path) {
  const bb_theme_pack *target_pack = theme_pack_get(index);
  if (target_pack) theme_pack_room_path(target_pack, want_room, sizeof(want_room));
 }
 if (uses_room && room_open && want_room[0] && room_scene_path_differs && room_scene_path_differs(want_room)) {
  video_gpu_idle();
  shelf_scene_release();
  room_scene_release();
  room_open = false;
 }
 bool was_open = room_open;
 if (uses_room && !room_open) {
  if (room_scene_set_path && want_room[0]) room_scene_set_path(want_room);
  if (!room_scene_open()) {
   if (mode == MENU_LOOK_RESUME && index == g_cfg.theme) {
    theme_show(theme_from_saved_id(theme_look_get(BB_LOOK_SIMPLE)->saved_id));
    ui_wants_3d = false;
   }
   return false;
  }
  if (mode != MENU_LOOK_RESUME && !shelf_scene_prepare()) {
   shelf_scene_release();
   room_scene_release();
   return false;
  }
 }

 if (mode == MENU_LOOK_SELECT) theme_select(index);
 else if (index != g_cfg.theme) theme_show(index);
 const bb_theme_pack *pack = theme_pack_get ? theme_pack_get(g_cfg.theme) : NULL;
 if (theme_assets_sync_active) theme_assets_sync_active();
 if (uses_room) {
  const char *style_id = (pack && theme_pack_room_style_id) ? theme_pack_room_style_id(pack) : theme()->id;
  if (!(mode == MENU_LOOK_PREVIEW && was_open) && !room_scene_style(style_id)) {
   if (mode == MENU_LOOK_SELECT) theme_select(prev_saved);
   if (g_cfg.theme != prev_theme) theme_show(prev_theme);
   if (theme_assets_sync_active) theme_assets_sync_active();
   return false;
  }
  room_scene_library_follow(true);
 } else if (room_open && mode != MENU_LOOK_PREVIEW) {
  video_gpu_idle();
  shelf_scene_release();
  room_scene_release();
 }
 ui_wants_3d = uses_room && video_room_3d();
 return true;
}

void menu_look_room_notice(void)
{
 if (aptMainLoop() && gspHasGpuRight())
  ui_confirm_action("BreadBox can't open its room",
   "Its room file is missing or there is not enough memory. Start BreadBox again; if this keeps happening, reinstall it.",
   "A  Back", false);
}
