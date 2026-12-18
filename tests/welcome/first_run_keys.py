#!/usr/bin/env python3
"""What's new follows Welcome with no gap in which Home takes a press, and the gate never stays armed.

The first-boot benchmark: What's new opened 0.67 s after Welcome closed, under the A aimed at Collection (3 of 3 fresh
runs); mashing past Setup reached Collection and Welcome came after the first game. The review: a gate that runs out
while What's new is still armed lets the card open later over whatever the player does. The production gate
(app/ui/first_run.c) is compiled as it is and run against stand-ins for the two "is it due" questions and the clock."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
HARNESS = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "3ds.h"
#define SYSCLOCK_ARM11 1000
static u64 now;
static bool welcome_due, notes_waiting, deferred;
static u64 svcGetSystemTick(void) { return now; }
bool bb_welcome_due(void) { return welcome_due; }
bool bb_whatsnew_waiting(void) { return notes_waiting && !deferred; }
void bb_whatsnew_defer(void) { deferred = true; }   /* the card stays due for the next start */
#include "first_run.c"
#define KEY_A 1u

int main(void)
{
	const u64 frame = SYSCLOCK_ARM11 / 60, wait = SYSCLOCK_ARM11 * (u64)FIRST_RUN_WAIT_S;
	/* nothing due (an ordinary start): the room takes every press */
	assert(!bb_first_run_hold(false));
	/* the wait is short: a held room is dead time to the player (12 s on a slow card in the benchmark) */
	assert(FIRST_RUN_WAIT_S <= 8);
	/* a first start: Welcome has not opened yet: the room takes no press, so a mashed one reaches nothing */
	welcome_due = true; now = 10;
	assert(bb_first_run_hold(false));
	now += frame; assert(bb_first_run_hold(false));
	notes_waiting = true;
	/* Welcome done, What's new not open yet (0.67 s of Home frames): still held; shown: free again */
	welcome_due = false;
	for (int i = 0; i < 40; i++) { now += frame; assert(bb_first_run_hold(false)); }
	notes_waiting = false; now += frame;
	assert(!bb_first_run_hold(false));
	/* a step that is not ready after its wait is cancelled for this run, not left armed: the room is free, and the card
	 * does not open later over whatever the player is doing */
	notes_waiting = true; now += frame;
	assert(bb_first_run_hold(false));
	for (u64 t = 0; t < wait - 2 * frame; t += frame) { now += frame; assert(bb_first_run_hold(false) && !deferred); }
	for (int i = 0; i < 4; i++) now += frame;
	assert(!bb_first_run_hold(false) && deferred);   /* expired: the card is cancelled before the room could open it */
	assert(!bb_whatsnew_waiting() && !bb_first_run_hold(false));
	/* the same for Welcome: skipped for this run (it stays due in config), and What's new behind it is not held either */
	deferred = false; welcome_due = true; notes_waiting = true; now += frame;
	assert(bb_first_run_hold(false));
	for (u64 t = 0; t <= wait; t += frame) { now += frame; (void)bb_first_run_hold(false); }
	assert(!bb_welcome_pending() && deferred && !bb_first_run_hold(false));
	/* a new player spends 30 s in Welcome's own loop and the games-folder picker, then comes back: the time spent there is
	 * not time spent waiting, so What's new still follows Welcome */
	deferred = false; welcome_skipped = false; welcome_due = true; notes_waiting = false; now += frame;
	assert(bb_first_run_hold(false));
	for (int i = 0; i < 30; i++) { now += frame; assert(bb_first_run_hold(false)); }   /* Home frames before Welcome opens */
	now += SYSCLOCK_ARM11 * 30;   /* Welcome and the picker own the input */
	assert(bb_first_run_hold(false) && bb_welcome_pending());   /* the first Home frame back: the resume opens Welcome */
	welcome_due = false; notes_waiting = true;   /* Welcome done */
	now += frame; assert(bb_first_run_hold(false) && !deferred);
	now += SYSCLOCK_ARM11 * 30;   /* a long gap in Home frames (a slow stall, a nested card) */
	assert(bb_first_run_hold(false) && !deferred && bb_whatsnew_waiting());
	/* a wait that runs out in the same frame the card is ready: the hold decides first (home.c asks it before the
	 * automatic notes), so the card is cancelled, not opened under the player */
	deferred = false; now += frame;
	assert(bb_first_run_hold(false));
	for (u64 t = 0; t < wait - 10 * frame; t += frame) { now += frame; assert(bb_first_run_hold(false)); }
	now += 12 * frame;   /* ready and out of time in the same frame */
	assert(!bb_first_run_hold(false) && deferred && !bb_whatsnew_waiting());
	/* A verified fresh profile can browse through the importer wait, including time away from Home. */
	deferred = false; welcome_due = true; notes_waiting = true; now += frame;
	assert(!bb_first_run_browse(true));
	bb_first_run_set_fresh(true);
	assert(!bb_first_run_browse(false) && bb_first_run_hold(false));
	for (u64 t = 0; t <= 2 * wait; t += frame) {
		now += frame;
		assert(bb_first_run_browse(true) && !bb_first_run_hold(true));
	}
	now += SYSCLOCK_ARM11 * 30;
	assert(bb_welcome_pending() && bb_whatsnew_waiting() && !bb_first_run_hold(true));
	welcome_due = false;
	assert(!bb_first_run_browse(true) && bb_first_run_hold(false));
	assert(bb_whatsnew_waiting());
	puts("What's new after Welcome: no press reaches the room in between, none is kept, and a gate that runs out cancels the step PASS");
	return 0;
}
'''
with tempfile.TemporaryDirectory() as td:
    td = Path(td)
    (td / '3ds.h').write_text('#pragma once\n#include <stdint.h>\ntypedef uint64_t u64;\n')
    (td / 'cold_code.h').write_text('#define PSX3D_COLD\n#define BB_MENU_BSS\n')
    (td / 'welcome.h').write_text('#include <stdbool.h>\nbool bb_welcome_due(void);bool bb_welcome_pending(void);bool bb_first_run_hold(bool);\n')
    (td / 'whatsnew.h').write_text('#include <stdbool.h>\nbool bb_whatsnew_waiting(void);void bb_whatsnew_defer(void);\n')
    (td / 't.c').write_text(HARNESS)
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-I' + str(td), '-I' + str(root / 'app/ui'),
                    str(td / 't.c'), '-o', str(td / 't')], check=True)
    subprocess.run([str(td / 't')], check=True)
