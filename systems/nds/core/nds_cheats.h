/* Clean-room Action Replay DS (ARDS) cheat engine for Nintendo DS. GPL-2.0-or-later.
 * Parses standard "XXXXXXXX YYYYYYYY" ARDS code lines (space, newline, or '+' separated)
 * and executes standard opcodes 0x0..0xF / 0xD0..0xDC per frame via SMC-safe RAM writes. */
#ifndef BB_NDS_CHEATS_H
#define BB_NDS_CHEATS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "nds_core.h"

#define BB_NDS_CHEATS_MAX_ENTRIES 20u
#define BB_NDS_CHEATS_MAX_WORDS   128u

typedef struct {
	bool     enabled;
	unsigned count; /* number of (op, val) pairs */
	uint32_t op[BB_NDS_CHEATS_MAX_WORDS];
	uint32_t val[BB_NDS_CHEATS_MAX_WORDS];
} bb_nds_cheat_entry;

typedef struct {
	bb_nds_cheat_entry entries[BB_NDS_CHEATS_MAX_ENTRIES];
} bb_nds_cheat_engine;

void bb_nds_cheats_reset(bb_nds_cheat_engine *eng);
bool bb_nds_cheats_set(bb_nds_cheat_engine *eng, unsigned index, bool enabled, const char *code);
void bb_nds_cheats_apply(const bb_nds_cheat_engine *eng, bb_nds *nds);

#endif
