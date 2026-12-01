#include <math.h>
#include "app_version.h"
#include "app_policy.h"
#include "app_main.h"
#include "app_config.h"
#include "ui_format.h"
#include "ui_style.h"
#include "platform_video.h"
#include "theme.h"
#include "ui.h"
#include "libui.h"
#include "bb_registry.h"
#include "dev_switches.h"
#include "cold_code.h"
#include "home.h"
#include "home_presentation.h"
#include "page_turn.h"
#include "shelf.h"
static PSX3D_COLD u32 accent(int i,u8 a){return theme_alpha(theme()->accent[i&3],a);}
#include "components/home_presentation.inc"

PSX3D_COLD const char *home_empty_help(bool at_library)
{
 static char text[96];ui_empty_help(text,sizeof(text),g_cfg.games_dir,at_library);return text;
}

// The lamp glows while the room loads and then fades in from this picture.
static void dawn_top(void *ud) { (void)ud; shelf_scene_dawn(true); }
static void dawn_bottom(void *ud) { (void)ud; shelf_scene_dawn(false); }
void home_dawn(void)
{
 for (int i = 0; i < 2; i++) {   // both frame buffers
  ui_begin();
  ui_page_present(false, dawn_top, dawn_bottom, NULL);
 }
 boot_mark("first picture");
}
