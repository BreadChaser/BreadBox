/* The first-launch welcome's card (home_welcome.inc): its lines are the bar card's rows, its buttons sit in the left
 * rail, as on every other screen. The words are measured the way those rows draw them. */
#include "cold_code.h"
#include "shelf.h"
#include "ui.h"
#ifdef __3DS__
#include <stdio.h>
#include "r15_screens.h"
#endif
#include "welcome_card.h"

#ifdef __3DS__
PSX3D_COLD float welcome_card_measure(const char *s, void *ud) { (void)ud; return r15_dialog_measure(s); }
PSX3D_COLD float welcome_card_width(void) { return r15_dialog_text_width(); }
PSX3D_COLD u32 welcome_card_keys(const ui_button_t *bar, int n, u32 keys) { return r15_bar_card_touch(bar, n, false, 0, NULL, keys); }
PSX3D_COLD void welcome_card_draw(const shelf_card *c, const ui_button_t *bar, int n)
{
	r15_row_view rows[SHELF_CARD_ROWS];
	char counter[16];
	for (int i = 0; i < c->nrows; i++) rows[i] = (r15_row_view){ c->row[i].label ? c->row[i].label : "", NULL, false, false, false };
	snprintf(counter, sizeof(counter), "%d / %d", c->page, c->pages);
	r15_bar_card_draw(NULL, c->title, c->pages > 1 ? counter : NULL, NULL, rows, c->nrows, -1, bar, n);
}
#else
PSX3D_COLD float welcome_card_measure(const char *s, void *ud) { (void)ud; return shelf_scene_line_width(s); }
PSX3D_COLD float welcome_card_width(void) { return UI_ROOM_TEXT_R - UI_ROOM_TEXT_X; }
PSX3D_COLD u32 welcome_card_keys(const ui_button_t *bar, int n, u32 keys) { return ui_bar_input(bar, n, keys); }
#endif
