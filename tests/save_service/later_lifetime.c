/* A read taken back (bb_later_cancel) while it still waits behind a slow job stays in the later queue: the thread pops it
 * later and touches its record. So a record must outlive that pop. The page turn keeps its back-art read record in its
 * permanent state block, never in the block it frees when the pause closes (page_turn.c).
 *   later_lifetime kept   the record outlives the pop: clean.
 *   later_lifetime freed  the record is freed right after the cancel (the earlier layout): AddressSanitizer must stop it. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "bb_save.h"

void log_printf(const char *format, ...) { (void)format; }
bool breadbox_import_busy(void) { return false; }
static void slow_job(void *arg) { (void)arg; usleep(200000); }

int main(int argc, char **argv)
{
	assert(argc == 2);
	bool freed = !strcmp(argv[1], "freed");
	bb_later_file *r = calloc(1, sizeof(*r));
	assert(r);
	r->path = "later_lifetime_no_such_file";
	bb_later(BB_JOB_STATE, slow_job, NULL);   /* holds the thread, so the read below is still queued when it is cancelled */
	bb_later_read(BB_JOB_ROOM_READ, r);
	bb_later_cancel(r);
	assert(bb_later_state(r) == BB_LATER_FAILED);
	if (freed) {
		free(r);                /* the thread pops the entry after this: a read of freed memory */
		bb_save_settle();
		puts("later_lifetime: the freed record was not caught");
		return 0;
	}
	bb_save_settle();           /* the queue drained: the cancelled entry was popped and did nothing */
	assert(bb_later_state(r) == BB_LATER_FAILED && !r->buf);
	free(r);
	puts("later_lifetime: ok");
	return 0;
}
