/* Welcome opens before What's new. A fresh profile can browse while Welcome waits for the importer.
 * The other readiness waits discard presses and expire after eight seconds of consecutive Home frames. */
#include <3ds.h>
#include "cold_code.h"
#include "welcome.h"
#include "whatsnew.h"

#define FIRST_RUN_WAIT_S 8
static bool welcome_skipped;   // given up for this run: config still says the first start has not been shown
static bool fresh_profile BB_MENU_BSS;
#ifdef BB_HOME_IMAGE_BUILD
void bb_first_run_state_save(bool *fresh, bool *skipped) { *fresh = fresh_profile; *skipped = welcome_skipped; }
void bb_first_run_state_restore(bool fresh, bool skipped) { fresh_profile = fresh; welcome_skipped = skipped; }
#endif
void bb_first_run_set_fresh(bool fresh) { fresh_profile = fresh; }
PSX3D_COLD bool bb_welcome_pending(void) { return bb_welcome_due() && !welcome_skipped; }
PSX3D_COLD bool bb_first_run_browse(bool room_ready) { return fresh_profile && room_ready && bb_welcome_pending(); }
PSX3D_COLD bool bb_first_run_hold(bool browse)
{
	static unsigned steps;
	static u64 waited, last;
	unsigned now_steps = (bb_welcome_pending() ? 1u : 0u) | (bb_whatsnew_waiting() ? 2u : 0u);
	u64 now = svcGetSystemTick(), gap = last ? now - last : 0;
	last = now;
	if (browse) { steps = 0; return false; }   /* keep the queued cards while the player is browsing */
	if (now_steps != steps) { steps = now_steps; waited = 0; }   // a step done starts the next one's wait
	if (!now_steps) return false;
	/* Only Home frames in a row are waiting for the card: while Welcome's own loop, the games-folder picker or a game
	 * owns the input no frame of Home comes, and the gap is not time spent waiting. */
	if (gap <= SYSCLOCK_ARM11 / 4) waited += gap;
	if (waited < SYSCLOCK_ARM11 * (u64)FIRST_RUN_WAIT_S) return true;
	if (bb_welcome_pending()) welcome_skipped = true;
	if (bb_whatsnew_waiting()) bb_whatsnew_defer();
	return false;
}
