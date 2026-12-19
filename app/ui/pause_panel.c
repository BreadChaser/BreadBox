/* The running game's card uses the common Pause rail and list. */
#include <3ds.h>
#include "bb_pause.h"
#include "cold_code.h"
#include "r15_screens.h"
#include "ui_trace.h"

#pragma GCC optimize ("Os")

/* Controls shares the controller's Settings command. Keep the extra display
 * row outside the fixed-size game menu, including when every slot is used. */

#include "bb_session_undo.h"
#include "quick_notices.h"

static BB_LATE_BSS struct {
    const flist_t *list;
    void (*read)(int, void *, ui_card_row_t *);
    void *data;
    int count;
    int sel, scroll;
    int target[5];  /* rail slots 1..4 map to commands, X and B are direct keys */
    bool controls, extra, quick;
} panel;

static BB_MENU_TAIL void panel_row(int index, void *unused, r15_row_view *out)
{
    (void)unused;
    ui_card_row_t row = {0};
    /* Both Settings and Controls use the same arrow and tone. */
    int controls = panel.target[4];
    if(index==1 && bb_session_undo) {
        row.label=bb_pause_row_name(BB_PAUSE_UNDO);
        row.value=bb_undo_age();
    } else panel.read(index - (index >= controls) - (index>1 && panel.extra), panel.data, &row);
    if (index == controls) row.label = bb_pause_row_name(BB_PAUSE_CONTROLS);
    ui_trace_row(index, row.label, row.value, row.heading);
    *out = (r15_row_view){row.label, row.value, row.heading, row.dim, row.tone == UI_TONE_BLUE};
}

BB_MENU_TAIL void bb_pause_panel_update(flist_t *list, int sel, int n)
{
    if (!sel) panel.controls = panel.quick = false;
    if(sel && panel.extra && !panel.quick)sel++;
    panel.sel = sel + (sel && (sel >= panel.target[4] || panel.controls));
    ui_card_update(list, panel.sel, n + 1 + panel.extra);
}

BB_MENU_TAIL void bb_pause_panel_rows(const flist_t *list, int n, int sel, void (*read)(int, void *, ui_card_row_t *),
                                      void *data, const ui_card_t *card)
{
    panel.list = list;
    panel.read = read;
    panel.data = data;
    panel.extra = bb_session_undo;
    panel.target[2] = panel.target[3] = -1;
    for (int i = 0; i < n; i++) {
        ui_card_row_t r = {0};
        read(i, data, &r);
        if (i==1 && r.icon==UI_ICON_BACK) panel.extra=false;
        if (r.icon == UI_ICON_LOAD) panel.target[1] = r.dim ? -1 : i;
        if (r.icon == UI_ICON_STAR) panel.target[4] = i+panel.extra;
        if (r.icon == UI_ICON_REWIND && !r.dim) panel.target[2] = i;
        if (r.icon == UI_ICON_FF) panel.target[3] = i;
    }
    n+=panel.extra;
    panel.count=n+1;
    (void)sel;
    panel.scroll = panel.sel < R15_PAUSE_VISIBLE_ROWS ? 0 : panel.sel + 1 - R15_PAUSE_VISIBLE_ROWS;
    ui_trace_begin(card->title, n + 1, panel.sel, panel.scroll);
    r15_draw_pause_screen(card->title, card->notice, panel.target[1] >= 0, panel.target[2] >= 0,
                          false, true, panel_row, NULL, n + 1, panel.scroll, panel.sel);
}

BB_MENU_TAIL void bb_pause_panel_bar(const ui_button_t *bar, int nbar)
{
    (void)bar;
    (void)nbar;
    ui_card_mark_drawn(panel.list, panel.count, panel.sel);
}

BB_MENU_TAIL u32 bb_pause_panel_input(const flist_t *list, int n, int *sel, u32 keys)
{
    n+=panel.extra;
    int row = panel.sel, action = -1, hit = -1;
    if (keys & KEY_TOUCH) {
        touchPosition tp;
        hidTouchRead(&tp);
        keys = (keys & ~KEY_TOUCH) | r15_pause_touch_dispatch(panel.target[1] >= 0, panel.target[2] >= 0,
                    false, true, tp.px, tp.py, &action, &hit);
    }
    if (keys & KEY_Y) action = 1;
    if (action > 0 && action <= 4 && panel.target[action] >= 0) {
        panel.controls = panel.quick = false;
        *sel = panel.target[action];
        return KEY_A;
    }
    if (hit >= 0 && hit + panel.scroll <= n) {
        hit += panel.scroll;
        if (hit == row) keys |= KEY_A;
        else { row = hit; keys &= ~KEY_A; }
    }
    keys = ui_card_input(list, n + 1, &row, keys);
    panel.controls = row == panel.target[4];
    panel.quick = row==1 && bb_session_undo;
    *sel = row - (row >= panel.target[4]) - (row>1 && panel.extra);
    if(panel.quick && (keys&KEY_A)) {
        bb_session_undo();
        return KEY_B;
    }
    return keys;
}

BB_MENU_TAIL bool bb_pause_panel_controls_selected(void)
{
    return panel.controls;
}

/* Match the legacy drawer to the standard 3:2 frame without stretching.
 * Leave the shared controller and its per-system display settings alone.
 * ui_pause_scene supplies the uniform zoom and the game's transition. */
BB_MENU_TAIL void bb_pause_frame_top(const ui_tag_t *tag, const float *box, void (*game)(void *), void *ud)
{
    float frame[4];
    if (box && game != bb_pause_shared_game) {
        float w = box[2], h = box[3];
        if (w < h * 1.5f) w = h * 1.5f;
        else h = w / 1.5f;
        frame[0] = box[0] + (box[2] - w) * 0.5f;
        frame[1] = box[1] + (box[3] - h) * 0.5f;
        frame[2] = w;
        frame[3] = h;
        box = frame;
    }
    ui_pause_scene(tag, box, game, ud);
}
