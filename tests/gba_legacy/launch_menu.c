/* The menu side of a GBA launch for check.c's launch-card case: the production backdrop
 * dispatcher (app/ui/scene.c) behind the loading card, with the shelf's build modelled the
 * way shelf_scene_prepare_gpu makes it (atlases, grain, text buffers: made on the first
 * backdrop frame that finds them gone, kept until the menu is released again). */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <citro2d.h>
#include "theme.h"
#include "look_theme.h"
#include "app_config.h"
#include "scene.h"
#include "launch_menu.h"

static bool session, room = true;
static unsigned shelf_alive, shelf_builds, card_frames;
static theme_t page;
const theme_t *theme(void) { return &page; }
bool theme_is_room(void) { return room; }
bool config_in_game(void) { return false; }   /* the GBA keeps no PS1 game config */
bool bb_session_active(void) { return session; }
void C2D_DrawRectSolid(float x, float y, float z, float w, float h, u32 c) { (void)x; (void)y; (void)z; (void)w; (void)h; (void)c; }
void log_printf(const char *fmt, ...) { va_list a; va_start(a, fmt); vfprintf(stderr, fmt, a); va_end(a); }
void shelf_scene_backdrop(bool bottom)
{
	(void)bottom;
	if (!shelf_alive) { shelf_alive = 1; shelf_builds++; }   /* the spine atlases, grain and text buffers */
}
void list_look_backdrop(bool bottom) { (void)bottom; }

void launch_menu_open(void) { session = false; scene_draw(false); assert(shelf_alive); }
/* bb_session_begin: bb_platform_release_menu frees the shelf (shelf_release), then the session is active. */
void launch_menu_release(void) { shelf_alive = 0; session = true; }
void launch_menu_end(void) { session = false; }
/* prepare_progress: video_present_vsync(false, ui_menu_top, draw_prepare): with no dialog up, ui_menu_top is scene_draw(false). */
void launch_card_frame(void) { card_frames++; scene_draw(false); }
unsigned launch_card_frames(void) { return card_frames; }
unsigned launch_menu_shelf_alive(void) { return shelf_alive; }
unsigned launch_menu_shelf_builds(void) { return shelf_builds; }
void launch_menu_reset_counts(void) { card_frames = shelf_builds = 0; }
