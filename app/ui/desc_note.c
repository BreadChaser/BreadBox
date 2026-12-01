/* GPL-2.0-or-later. The description box's cost note (ui_desc_box, components/desc_box.inc): one line under the text, words
 * first (minor / major are said, not only coloured), then the marker: the room's highlighter stroke in red (major) or yellow
 * (minor); the list looks' flat bar in the same two colours. */
#include <citro2d.h>
#include "cold_code.h"
#include "theme.h"
#include "ui.h"
#include "ui_fit.h"
#include "ui_mark.h"
#include "ui_pause.h"
#include "ui_style.h"
BB_MENU_CODE void ui_desc_note(const ui_desc_t *d, float x, float y, float w, uint32_t ink)
{
 const bool major = d->cost >= UI_LOOK_TWO;
 const char *text = ui_fit(d->cost_text, UI_TEXT_FLOOR, w);
 const float tw = ui_text_width(NULL, UI_TEXT_FLOOR, text);
 if (theme_is_room()) {
  ui_text_ex(NULL, x, y, UI_TEXT_FLOOR, ink, UI_LOOK_ZERO, text);
  ui_mark_ink(x, x + tw, y + UI_DESC_NOTE_BASE, d->cost, UI_LOOK_ONE, UI_LOOK_ONE, UI_CARD_Z_SELECT,
   major ? UI_COST_INK_MAJOR_R : UI_COST_INK_MINOR_R, major ? UI_COST_INK_MAJOR_G : UI_COST_INK_MINOR_G, major ? UI_COST_INK_MAJOR_B : UI_COST_INK_MINOR_B);
 } else {
  C2D_DrawRectSolid(x - UI_MARK_BEFORE, y - UI_DESC_NOTE_PAD, UI_CARD_Z_SELECT, tw + UI_MARK_BEFORE + UI_MARK_AFTER, UI_DIALOG_LINE - UI_DESC_NOTE_PAD, major ? UI_COST_BAR_MAJOR : UI_COST_BAR_MINOR);
  ui_text_ex(NULL, x, y, UI_TEXT_FLOOR, major ? UI_COST_BAR_INK_MAJOR : UI_COST_BAR_INK_MINOR, UI_LOOK_ZERO, text);
 }
}
