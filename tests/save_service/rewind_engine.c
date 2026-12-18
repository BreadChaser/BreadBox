/* The real rewind engine (systems/common/retro_rewind.c, GBA form, worker thread on a host pthread), compiled apart from the
 * save service tests that drive it (battery_pin_flow.c): its statics must not meet theirs. GPL-2.0-or-later. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <3ds.h>
#include "app_log.h"
#include "retro_rewind.h"
#include "threads_shim.h"
#define BB_REWIND_CLOSE_TEST 1
#include "../../systems/common/retro_rewind.c"
void bb_platform_join_save(void *thread) { threadJoin(thread, U64_MAX); }
