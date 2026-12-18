/* Home's Continue and the real save queue: every write that changes the Continue point goes through the queue's one
 * boundary (the epoch), for every system. A PlayStation auto-save is queued outside bb_save_end(); a retry queues its
 * own job. Both must hold Home's read while they run and make it ask again when they are done, and the jobs that do not
 * touch the point (play log, board, music) must do neither.
 *   continue_epoch   epoch and idle answer as the kinds say */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "bb_save.h"

void log_printf(const char *format, ...) { (void)format; }
bool breadbox_import_busy(void) { return false; }
static void slow(void *arg) { (void)arg; usleep(150000); }
static void quick(void *arg) { (void)arg; }

int main(void)
{
	/* nothing queued: Home may read at once */
	assert(bb_later_continue_idle());
	unsigned e = bb_later_epoch();
	/* jobs that never touch the point: no epoch, no hold, even while they run */
	bb_later(BB_JOB_PLAYLOG, slow, NULL);
	bb_later(BB_JOB_ROOM_BOARD, quick, NULL);
	bb_later(BB_JOB_MUSIC, quick, NULL);
	assert(bb_later_epoch() == e && bb_later_continue_idle());
	bb_save_settle();
	/* a PlayStation quit: the auto-save job (queued by the core, not by bb_save_end) holds the read while it runs and
	 * is counted, behind a slow earlier job like a slow card's first write */
	bb_later(BB_JOB_PLAYLOG, slow, NULL);
	bb_later(BB_JOB_PS1_AUTO, slow, NULL);
	assert(bb_later_epoch() == e + 1 && !bb_later_continue_idle());
	bb_save_settle();
	assert(bb_later_continue_idle() && bb_later_epoch() == e + 1);
	/* every kind that writes what Continue shows counts once when queued: the end state, the session's end, a pause
	 * point, the TV's last picture */
	const bb_later_kind kinds[] = { BB_JOB_STATE, BB_JOB_SESSION_END, BB_JOB_PAUSE, BB_JOB_LAST_PICTURE };
	for (unsigned i = 0; i < sizeof kinds / sizeof *kinds; i++) {
		unsigned before = bb_later_epoch();
		bb_later(BB_JOB_PLAYLOG, slow, NULL);   /* keeps the thread busy: the job below is still queued */
		bb_later(kinds[i], quick, NULL);
		assert(bb_later_epoch() == before + 1 && !bb_later_continue_idle());
		bb_save_settle();
		assert(bb_later_continue_idle());
	}
	/* a save retry queues its own job: counted, held, and counted again when it has written the point */
	unsigned before = bb_later_epoch();
	assert(bb_save_final_retry_async());
	assert(bb_later_epoch() >= before + 1);
	bb_save_settle();
	assert(bb_later_continue_idle() && bb_later_epoch() >= before + 1);
	/* the PSX3D import publishing a point moves the same boundary, with no job in the queue */
	before = bb_later_epoch();
	bb_later_continue_changed();
	assert(bb_later_epoch() == before + 1 && bb_later_continue_idle());
	puts("continue_epoch: every write that changes the Continue point (PlayStation auto-save, retry included) is counted and holds the read; the other jobs do not");
	return 0;
}
