/* The pen play panel (play_panel.c) asks PlayStation about its touch slots: a slot's name (L2, R3, Circle...) and
 * whether it is offered in play now. */
#include "app_input.h"
#include "cold_code.h"
#include "presets.h"

BB_MENU_OBJECT;

bool rewind_active(void);   /* rewind.h (only this one query: suites that reuse the app host test keep their own rewind stubs) */

const char *ui_play_mark_name(int symbol)
{
	return input_ps1_name(symbol);
}

/* Rewind only while the history is open (holding it otherwise only says "Enable Rewind in Settings first").
 * New 3DS: "Touch top" (L3 by default) only when the player mapped it or the game's curated preset needs the stick
 * clicks (Ape Escape: crouch / dive); otherwise the default shows only what the console lacks most, R3, as 0.9.5 did.
 * Hide stays hidden (the slot is not visible at all then). */
bool ui_play_slot_offered(int slot, int symbol, bool new_model)
{
	if (symbol == INPUT_REWIND_HOLD) return rewind_active();
	if (new_model && slot == 2 && input_map_raw(INPUT_PHYSICAL_N + 2) == INPUT_BIND_PRESET) {
		game_preset_options_t c = game_capabilities();
		return c.needs_l3r3 == 1 || c.touch_bindings[2] != INPUT_BIND_PRESET;   /* curated: always, not only in analog mode */
	}
	return true;
}
