/* The dark in-game bottom screen, app side: every system fills one r15_play_panel (r15_chrome.h) and the
 * shared component draws it and answers its touches.
 *   - Game Boy, Game Boy Color, NES (systems/common/retro_ctr.c): the bar alone.
 *   - PlayStation and GBA (the frozen ui_play_controls panel): the link routes ui_play_draw to
 *     __wrap_ui_play_draw and the existing __wrap_ui_play_poll answers touches from the same model
 *     (app/ui/play_panel_hooks.c). Detailed statistics keeps the original panel.
 * Cell 0 is always Pause. */
#pragma once
#include <stdbool.h>
#include "r15_chrome.h"

/* The bar's speed cells, in the order they follow Pause. */
enum { PLAY_CELL_PAUSE = 0 };

/* An empty panel with the player's bar side and labels toggle; cell 0 = Pause. */
void play_panel_start(r15_play_panel *panel);
/* Append a cell (icon name, bar glyph R15_ACT_ICON_*, word); returns its index, -1 when the bar is full. */
int play_panel_cell(r15_play_panel *panel, const char *icon, int glyph, const char *word, bool lit);
/* True when the in-game bottom screen uses the shared panel. */
bool play_panel_pen(bool newer);

#include "ui_play_controls.h"
/* PlayStation / GBA touches on the pen panel (ui_play_poll's contract); false: the original answers. */
bool play_panel_poll(ui_play_controls *panel, input_contact_t contact);
