#include <math.h>
#include "app_version.h"
#include "app_policy.h"
#include "app_main.h"
#include "app_config.h"
#include "ui_format.h"
#include "ui_style.h"
#include "ui_pause.h"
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
#ifdef __3DS__
#include "r15_screens.h"
#include "r15_ui_io.h"
#endif
static PSX3D_COLD u32 accent(int i,u8 a){return theme_alpha(theme()->accent[i&3],a);}
#include "components/home_presentation.inc"

PSX3D_COLD const char *home_empty_help(bool at_library)
{
 static char text[96];ui_empty_help(text,sizeof(text),g_cfg.games_dir,at_library);return text;
}

#include "startup_bottom.inc"
void ui_begin_text(void);

BB_MENU_CODE void home_storage_frame(bool setup)
{
 if (setup) ui_begin_text();
 video_startup_present(setup ? storage_bottom : NULL);
}

void home_startup_picture(bool setup)
{
 for (int i = 0; i < 2; i++) {
  ui_begin();   // the workers have joined; publish the first library snapshot
  video_startup_present(setup ? storage_bottom : NULL);
 }
 boot_mark("first picture");
}
