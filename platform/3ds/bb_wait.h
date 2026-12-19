#pragma once
/* A kernel wait that times out returns 0x09401BFE: a positive "informational" result, so R_SUCCEEDED() accepts it.
 * Only 0 means the object was signaled. Use these instead of R_SUCCEEDED on a wait (see 609ce9f93 for the SNES waits). */
#include <3ds.h>
#include <stdbool.h>

static inline bool bb_wait_signaled(Result rc) { return rc == 0; }

/* Wait for an event handle and close it: true only when it was signaled in time. */
static inline bool bb_wait_event_close(Handle ev, s64 timeout_ns)
{
	Result rc = svcWaitSynchronization(ev, timeout_ns);
	svcCloseHandle(ev);
	return bb_wait_signaled(rc);
}
