/* Round 15 chrome layout and C2D renderer are resident. The app supplies draw/UI callbacks. */
#include "r15_chrome.h"

#ifdef BB_USE_RESIDENT_MODULE
#include "cold_code.h"
#include "app_config.h"
#include "libui.h"
#include "doodle.h"
#include "r15_screens.h"
#include "r15_ui_io.h"
#include "resident_module.h"
#include "theme_assets.h"
#include "ui.h"
#include "ui_style.h"
#include "theme.h"
#include "ui_font.h"
#include <citro2d.h>
#include <stdint.h>

extern int config_rail_side(void) __attribute__((weak));
extern int config_rail_labels(void) __attribute__((weak));
extern int config_button_style(void) __attribute__((weak));

BB_MENU_OBJECT_TEXT_CONST;

const bb_r15_ui_api *bb_r15_ui_mod;

#include "components/r15_bridge.inc"

static int r15_io_icon_to_ui(int icon)
{
 switch (icon) {
 case R15_ACT_ICON_OPEN:    return UI_ICON_OPEN;
 case R15_ACT_ICON_SHARE:   return UI_ICON_TOGETHER;
 case R15_ACT_ICON_RESCAN:  return UI_ICON_RESCAN;
 case R15_ACT_ICON_EXIT:    return UI_ICON_EXIT;
 case R15_ACT_ICON_PLAY:    return UI_ICON_PLAY;
 case R15_ACT_ICON_BACK:    return UI_ICON_BACK;
 case R15_ACT_ICON_STAR:    return UI_ICON_STAR;
 case R15_ACT_ICON_SORT:    return UI_ICON_SORT;
 case R15_ACT_ICON_SLIDERS: return UI_ICON_SLIDERS;
 case R15_ACT_ICON_SAVE:    return UI_ICON_SAVE;
 case R15_ACT_ICON_LOAD:    return UI_ICON_LOAD;
 case R15_ACT_ICON_REWIND:  return UI_ICON_REWIND;
 case R15_ACT_ICON_FF:      return UI_ICON_FF;
 case R15_ACT_ICON_PAUSE:   return UI_ICON_PAUSE;
 case R15_ACT_ICON_CHANGE:  return UI_ICON_CHANGE;
 case R15_ACT_ICON_RESET:   return UI_ICON_RESET;
 case R15_ACT_ICON_TRASH:   return UI_ICON_TRASH;
 case R15_ACT_ICON_PLUS:    return UI_ICON_PLUS;
 case R15_ACT_ICON_DISC:    return UI_ICON_DISC;
 case R15_ACT_ICON_FOLDER:  return UI_ICON_FOLDER;
 case R15_ACT_ICON_CHECK:   return UI_ICON_CHECK;
 case R15_ACT_ICON_CROSS:   return UI_ICON_CROSS;
 default:                   return UI_ICON_NONE;
 }
}

static int r15_io_rail_side(void) { return config_rail_side ? config_rail_side() : -1; }
static int r15_io_rail_labels(void) { return config_rail_labels ? config_rail_labels() : -1; }
static int r15_io_doodle_pencil_shown(void) { return doodle_pencil_shown(); }
static int r15_io_button_style(void) { return config_button_style ? config_button_style() : -1; }

static const bb_r15_ui_io io = {
 .draw_rect = r15_io_draw_rect,
 .draw_circle = r15_io_draw_circle,
 .draw_image = r15_io_draw_image,
 .text_ex = r15_io_text_ex,
 .text_width = r15_io_text_width,
 .fit = r15_io_fit,
 .fit_ex = r15_io_fit_ex,
 .icon_draw = r15_io_icon_draw,
 .icon_to_ui = r15_io_icon_to_ui,
 .face_baseline = ui_face_baseline,
 .title_font = r15_io_title_font,
 .body_font = r15_io_body_font,
 .body_scale = ui_face_body_scale,
 .rail_side = r15_io_rail_side,
 .rail_labels = r15_io_rail_labels,
 .doodle_pencil_shown = r15_io_doodle_pencil_shown,
 .button_style = r15_io_button_style,
};

static volatile bool r15_ui_bound;

void bb_r15_ui_bind(void)
{
 bb_r15_ui_mod = bb_resident_exports_get()->r15_ui;
 bb_r15_ui_mod->bind(&io);
 __atomic_store_n(&r15_ui_bound, true, __ATOMIC_RELEASE);
}

/* The first startup frames are drawn while the bind runs on the worker thread. */
bool bb_r15_ui_ready(void) { return __atomic_load_n(&r15_ui_bound, __ATOMIC_ACQUIRE); }

bool r15_rect_contains(const r15_rect *r, float x, float y) { return bb_r15_ui_mod->rect_contains(r, x, y); }
void r15_chrome_draw_highlight_at(const bb_theme_pack *pack, const r15_rect *band, float z)
{
 bb_r15_ui_mod->highlight_at(pack, band, z);
}
void r15_frame_active(r15_frame_geo *out)
{
 bb_r15_ui_mod->frame_active(out);
 /* Frozen game adapters read this derived pad flag. Pads face the bar. */
 g_cfg.touch_click_left = out->rail_side == BB_THEME_RAIL_RIGHT;
}

#else
#include "../../modules/resident/r15_chrome.c"
bool bb_r15_ui_ready(void) { return true; }
#endif
