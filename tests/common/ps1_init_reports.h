/* Link the app's handoff wrapper without the LCD in the two core-init harnesses. */
#pragma once
#include <assert.h>
#include "bb_loading.h"

static unsigned init_reports;

void bb_loading_report(unsigned at, unsigned ceiling, unsigned ms, bool cancel)
{
	assert(!cancel && ms > 0);
	if (init_reports % 2 == 0)
		assert(at == 360 && ceiling == 400);
	else
		assert(at == 400 && ceiling == 470);
	init_reports++;
}
