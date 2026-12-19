/* The notebook is drawn synchronously. The resident code borrows these UI ports for one frame. */
#include <stdio.h>
#include "bb_setup_view_io.h"
#include "bb_registry.h"
#include "cold_code.h"
#include "ui_pause.h"
#include "look_theme.h"
#include "covers.h"
#include "theme.h"
#include "ui.h"
#include "ui_style.h"
#ifdef __3DS__
#include "r15_screens.h"
#endif
#ifdef BB_USE_RESIDENT_MODULE
#include "resident_module.h"
#else
#include "../../modules/resident/setup_view.c"
#endif

static BB_MENU_CODE uint32_t setup_ink(bool room)
{
 return room ? theme_room(theme())->ink : theme()->help_text;
}
static BB_MENU_CODE uint64_t setup_time_ms(void) { return osGetTime(); }
static BB_MENU_CODE float setup_width(float size, const char *text) { return ui_text_width(NULL, size, text); }
static BB_MENU_CODE float setup_paper_top(float baseline, float size) { return UI_PAPER_TOP(baseline, size); }

#include "components/setup_text.inc"

#ifdef __3DS__
static BB_MENU_CODE void setup_rows_card(const char *title, const char *const *labels, const char *const *values,
                                         unsigned n, const ui_button_t *back)
{
 r15_row_view rows[R15_LIST_MAX_VISIBLE];
 if (n > R15_LIST_MAX_VISIBLE) n = R15_LIST_MAX_VISIBLE;
 for (unsigned i = 0; i < n; i++) rows[i] = (r15_row_view){ labels[i], values[i][0] ? values[i] : NULL, false, false, false };
 r15_bar_card_draw(NULL, title, NULL, NULL, rows, (int)n, -1, back, back ? 1 : 0);
}
#endif

static const bb_setup_view_io ports BB_MENU_TEXT_CONST = {
 .snprintf = snprintf,
 .bb_index_scan_progress = bb_index_scan_progress,
 .bb_system_total = bb_system_total,
 .time_ms = setup_time_ms,
 .bb_setup_read_saves = bb_setup_read_saves,
 .covers_transfers = covers_transfers,
 .covers_collection_progress = covers_collection_progress,
 .covers_spine_progress = covers_spine_progress,
 .text = setup_text,
 .text_width = setup_width,
 .ui_fit = ui_fit,
 .ink = setup_ink,
 .paper_top = setup_paper_top,
 .theme_is_room = theme_is_room,
 .datapack_check_status = datapack_check_status,
 .ui_room_card_art = ui_room_card_art,
 .ui_menu_backdrop = ui_menu_backdrop,
 .ui_menu_header = ui_menu_header,
 .ui_bar_draw = ui_bar_draw,
#ifdef __3DS__
 .rows_card = setup_rows_card,
#endif
};

BB_MENU_CODE void bb_setup_view_draw(bb_setup_page page, const ui_button_t *back)
{
#ifdef BB_USE_RESIDENT_MODULE
 const bb_resident_exports *exports = bb_resident_exports_get();
 if (exports) exports->setup_view->draw(&ports, page, back);
#else
 mod_setup_view_draw(&ports, page, back);
#endif
}

#include "components/setup.inc"
