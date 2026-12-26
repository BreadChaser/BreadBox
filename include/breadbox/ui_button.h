#pragma once
#include <stdint.h>

// touch button bar replacing the prompt lines (ui.c): B leftmost, A rightmost
// each tab shows its icon and the button's glyph, no words; no icon: B back, A check
enum { UI_ICON_NONE, UI_ICON_STAR, UI_ICON_SORT, UI_ICON_RESCAN, UI_ICON_LEFT, UI_ICON_RIGHT, UI_ICON_FOLDER,
	UI_ICON_BACK, UI_ICON_PLAY, UI_ICON_CHECK, UI_ICON_CROSS, UI_ICON_PLUS, UI_ICON_TRASH, UI_ICON_SAVE,
	UI_ICON_LOAD, UI_ICON_RESET, UI_ICON_UP, UI_ICON_OPEN, UI_ICON_CHANGE, UI_ICON_TOGGLE, UI_ICON_DISC, UI_ICON_EXIT,
	UI_ICON_TV, UI_ICON_BOOKS, UI_ICON_SCOPE, UI_ICON_QR, UI_ICON_PADS, UI_ICON_TOGETHER,   // the room's places (drawn, no glyph)
	UI_ICON_SLIDERS, UI_ICON_FF, UI_ICON_REWIND, UI_ICON_SUN,   // the pause card's rows (drawn)
	UI_ICON_PAUSE,   // the in-game menu button (drawn)
	UI_ICON_MOON,    // the Night room style (drawn; Day is the sun)
	UI_ICON_START, UI_ICON_SEARCH }; // start over: back to the start (a bar and PLAY's triangle turned back); the last bar glyph (icons.c)
typedef struct ui_button { uint32_t key; const char *label; uint8_t icon; uint8_t on; } ui_button_t;
#define UI_BAR_MAX 6
