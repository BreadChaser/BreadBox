/* A failed drain leaves the menu and all background-owned data intact. */
#include "cold_code.h"
#include "covers.h"
#include "bb_system.h"
#include "bb_platform.h"
#include "last_picture.h"
#include "uisound.h"
#include "icons.h"
#include "shelf.h"
#include "room.h"
#include "libui.h"
#include "whatsnew.h"
#include "statsview.h"
#include "doodle.h"
#include "page_turn.h"
#include "ui_mark.h"
#include "ui_fixture.h"

extern void theme_assets_release_top(void) __attribute__((weak));

/* Launch only, after the drain: release the page snapshots, cover textures, decoded cover logos,
 * unfinished shelf grain, FPS overlay text and the highlight mark's texture. A separate gap-pool function keeps the cold window fixed. */
BB_MENU_CODE static void bb_menu_release_kept_blocks(void)
{
 ui_page_turn_release();
 covers_release_gpu();covers_release_logos();
 shelf_scene_grain_release();statsview_release();ui_mark_release();
 if(theme_assets_release_top)theme_assets_release_top();
 ui_fixture_release();   /* test-hook builds: a linear-hold goes before the game (nothing in a release build) */
}

BB_MENU_CODE bool bb_platform_release_menu(void)
{
 if(!bb_launch_take_prepared())return false;
 bb_last_picture_release();
 bb_menu_release_kept_blocks();music_unload();
 icons_release();
 libui_release_menu();bb_whatsnew_exit();doodle_release_menu();
 shelf_release();room_scene_release();room_hands_release();
 if(home_release_cache())room_scene_tv_maps_release();
 covers_kept_shelf_seat();   /* everything of the menu's is free */
 shelf_kept_colors_seat();
 return true;
}
