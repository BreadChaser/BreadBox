/* Hold an accepted state job until the test releases it or a lifecycle
 * boundary settles the queue. Refusal also exercises the inline fallback. */
#include "bb_save.h"
static bool hold_card;
static void (*queued_card)(void *);
bool bb_later_try(bb_later_kind kind, void (*fn)(void *), void *arg)
{
	CHECK(kind == BB_JOB_STATE && !arg && !queued_card);
	if (!hold_card) return false;
	queued_card = fn;
	return true;
}
void bb_save_settle(void)
{
	void (*fn)(void *) = queued_card;
	queued_card = NULL;
	if (fn) fn(NULL);
}
