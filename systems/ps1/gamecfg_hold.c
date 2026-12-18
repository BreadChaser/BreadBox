/* GPL-2.0-or-later. One player action, one write of a game's settings file (gamecfg.h gamecfg_batch_begin / _end). */
#include <stdbool.h>
#include "gamecfg.h"
#include "cold_code.h"

extern void (*const gamecfg_writer)(void);
int gamecfg_batch_depth BB_LATE_BSS;
bool gamecfg_batch_dirty BB_LATE_BSS;

BB_MENU_CODE void gamecfg_batch_begin(void) { gamecfg_batch_depth++; }
BB_MENU_CODE void gamecfg_batch_end(void)
{
	if (gamecfg_batch_depth > 0 && --gamecfg_batch_depth == 0 && gamecfg_batch_dirty) {
		gamecfg_batch_dirty = false;
		gamecfg_writer();
	}
}
