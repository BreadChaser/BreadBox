#pragma once
#include <math.h>
#include "stubs.h"

typedef struct ui_button { u32 key; const char *label; u8 icon; bool active; } ui_button_t;
enum { UI_ICON_NONE, UI_ICON_CHECK, UI_ICON_CROSS, UI_ICON_TRASH, UI_BAR_MAX = 6 };   /* TRASH: the folder build's Earlier saves bar */
#define UI_SWAP_MENU 0u
void ui_begin(void);
void ui_menu_top(void *ud);
void ui_tabs_icons(const ui_button_t *buttons, int n, int selected);
void ui_tabs_draw(const ui_button_t *buttons, int n, int selected);
int ui_tabs_hit(int n, u32 keys);
void ui_dialog_body(const char *title, const char *eyebrow, const char *message, int page);
void ui_confirm_ok(const char *title, const char *message, bool show_game);
int ui_confirm_pick_n(const char *title, const char *message, const char *const *answers, int n, int lit);
