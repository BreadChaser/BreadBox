/* The pen play panel (play_panel.c) asks PlayStation about its touch slots: a slot's name (L2, R3, Circle...) and
 * whether it is offered in play now. */
#include "app_input.h"
#include "cold_code.h"

BB_MENU_OBJECT;

bool rewind_active(void);   /* rewind.h (only this one query: suites that reuse the app host test keep their own rewind stubs) */

const char *ui_play_mark_name(int symbol)
{
	return input_ps1_name(symbol);
}

/* Rewind only while the history is open (holding it otherwise only says "Enable Rewind in Settings first").
 * On New 3DS both stick clicks (L3 and R3) are offered side-by-side by default; Hide stays hidden in the panel. */
bool ui_play_slot_offered(int slot, int symbol, bool new_model)
{
	(void)slot;
	(void)new_model;
	if (symbol == INPUT_REWIND_HOLD) return rewind_active();
	return true;
}
