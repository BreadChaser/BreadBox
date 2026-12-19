/* The camera wait (bb_wait.h, used by cam_capture in bb_forwarder_media_3ds.c): only a signaled event is a frame. */
#include <assert.h>
#include "bb_wait.h"

#define TIMEOUT 0x09401BFE   /* what svcWaitSynchronization returns when the time ran out */

static Result next_result;
static unsigned closed;
static s64 last_timeout;

Result svcWaitSynchronization(Handle handle, s64 timeout)
{
	assert(handle == 7);
	last_timeout = timeout;
	return next_result;
}
Result svcCloseHandle(Handle handle) { assert(handle == 7); closed++; return 0; }

int main(void)
{
	_Static_assert(R_SUCCEEDED(TIMEOUT), "the SDK macro accepts a timeout: this is the trap");
	next_result = 0;
	assert(bb_wait_event_close(7, 1000000000LL) && closed == 1 && last_timeout == 1000000000LL);
	next_result = TIMEOUT;
	assert(!bb_wait_event_close(7, 1000000000LL) && closed == 2);   /* a stalled camera: no frame, handle still closed */
	next_result = (Result)0xD8E007F7;   /* a failure */
	assert(!bb_wait_event_close(7, 1000000000LL) && closed == 3);
	return 0;
}
