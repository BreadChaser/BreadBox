/* Room paper moves along its ruled rows through a fixed viewport. */
#include "ui_card_slide.h"
#include "ui_motion.h"

float ui_room_card_height(int count)
{
 return fmaxf(UI_CARD_H, UI_ROOM_CARD_ROWS_Y + count * UI_CARD_ROW + UI_CARD_FOOT_MARGIN - UI_CARD_Y);
}

float ui_room_card_scroll_limit(int count)
{
 if (count <= UI_ROOM_CARD_ROWS) return 0;
 return (UI_CARD_Y + ui_room_card_height(count) - BAR_TOP + UI_ROOM_CARD_END_GAP) / UI_CARD_ROW;
}

float ui_room_card_target(int selected, int count)
{
 if (selected < UI_ROOM_CARD_FOLLOW_START || count <= UI_ROOM_CARD_ROWS) return 0;
 /* Follow every selection past the fifth row's lead-in. The last row lands
  * with the foot of the paper visible above the action bar. */
 const int lead = UI_ROOM_CARD_FOLLOW_START - 1;
 return ui_room_card_scroll_limit(count) * ((float)(selected - lead) / (count - 1 - lead));
}

void ui_room_card_slide(flist_t *card, float target, float dt)
{
 /* On Room paper scroll_v is elapsed time and hl_v is the starting offset.
  * List themes keep using these fields as spring velocities. */
 if (!card->init) {
  card->scroll_target = card->hl_v = card->scroll = target;
  card->scroll_v = UI_MOTION_UI_S;
 } else if (card->scroll_target != target) {
  card->hl_v = card->scroll;
  card->scroll_target = target;
  card->scroll_v = 0;
 }
 card->scroll_v = fminf(UI_MOTION_UI_S, card->scroll_v + dt);
 const float progress = ui_motion_ease(card->scroll_v / UI_MOTION_UI_S);
 card->scroll = card->hl_v + (card->scroll_target - card->hl_v) * progress;
}

/* The offset nearest `scroll` at which row `selected` is wholly in view (ui_room_card_visible's band, a hair inside):
 * a sheet still sliding never leaves the selected row under the action bar or above the paper's top. */
float ui_room_card_keep(float scroll, int selected)
{
 const float hair = 1e-3f;
 const float most = selected - (UI_CARD_FOOT_MARGIN - UI_ROOM_CARD_ROWS_Y) / (float)UI_CARD_ROW - hair;
 const float least = selected + 1 - (UI_ROOM_CARD_BODY_BOTTOM - UI_ROOM_CARD_ROWS_Y) / (float)UI_CARD_ROW + hair;
 return scroll > most ? most : scroll < least ? least : scroll;
}

/* One frame of a Room list following its selection: the slide toward the selected row's place, and quick moves
 * that outrun it never leave that row under the bar (or over the top) while it is lit. */
void ui_room_card_follow(flist_t *card, int selected, int count, float dt)
{
 ui_room_card_slide(card, ui_room_card_target(selected, count), dt);
 const float keep = ui_room_card_keep(card->scroll, selected);
 if (keep != card->scroll) { card->scroll = card->hl_v = keep; card->scroll_v = 0; }
}

void ui_room_card_visible(float scroll, int count, int *first, int *last)
{
 /* Reserve a little ink and tilt clearance at the viewport edges. */
 const float top = scroll + (UI_CARD_FOOT_MARGIN - UI_ROOM_CARD_ROWS_Y) / (float)UI_CARD_ROW;
 const float bottom = scroll + (UI_ROOM_CARD_BODY_BOTTOM - UI_ROOM_CARD_ROWS_Y) / (float)UI_CARD_ROW - 1;
 *first = (int)ceilf(top);
 if (*first < 0) *first = 0;
 *last = (int)floorf(bottom);
 if (*last >= count) *last = count - 1;
}

/* Row `row` as the sheet draws it: at `scroll`, moved down `offset` px by the slide-in, turned with the card about
 * its middle; true when its whole band, corner to corner across the sheet, is on the screen above the action bar. */
bool ui_room_card_row_whole(float scroll, float offset, int row)
{
 const float top = UI_ROOM_CARD_ROWS_Y + (row - scroll) * UI_CARD_ROW;
 const float mx = UI_CARD_X + UI_CARD_W / 2.0f, my = UI_CARD_Y + UI_CARD_H / 2.0f;
 const float s = sinf(UI_CARD_TILT), c = cosf(UI_CARD_TILT);
 for (int corner = 0; corner < 4; corner++) {
  const float x = (corner & 1 ? UI_CARD_X + UI_CARD_W : UI_CARD_X) - mx, y = top + (corner & 2 ? UI_CARD_ROW : 0) - my;
  const float screen = my + x * s + y * c + offset;
  if (screen < 0 || screen > BAR_TOP) return false;
 }
 return true;
}

/* The highlighted row: the selected one once its whole band is in view, else none (-1). The highlight is never
 * on another row, so what is lit is always what A, X and Left / Right act on. */
int ui_room_card_focus(float scroll, int count, int selected)
{
 int first, last;
 ui_room_card_visible(scroll, count, &first, &last);
 return selected >= first && selected <= last && selected >= 0 ? selected : -1;
}
