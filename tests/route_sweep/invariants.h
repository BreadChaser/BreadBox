/* Mechanical invariant checker (I1..I5) for tests/route_sweep/. */
#ifndef ROUTE_SWEEP_INVARIANTS_H
#define ROUTE_SWEEP_INVARIANTS_H

#include "sweep.h"
#include <stdbool.h>

typedef struct {
	bool ok;
	bool recorded_exception;
	char which[8];      /* "I1", "I2", "I3", "I4", "I5", or "EXTRA" */
	char detail[512];
} invariant_verdict;

/* Check I1..I5 on the card tree after restart (snap_after = full snapshot of card_root).
 * If snap_released_before is non-NULL and cut->keep_active is true, verifies I4 against snap_released_after. */
invariant_verdict check_invariants(const char *card_root,
	const sweep_game_desc games[SWEEP_MAX_GAMES], unsigned ngames,
	const fs_cut_shared *cut, const restart_outcome *out,
	const tree_snap *snap_after,
	const tree_snap *snap_released_before, const tree_snap *snap_released_after);

#endif
