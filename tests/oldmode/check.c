#include <assert.h>
#include <stdio.h>
#include "bb_oldmode.h"

int main(void)
{
	const char *ignored[] = {"", "oldmod", "OLDMODE", "oldmode=1", "oldmode=off",
	                         "no-oldmode", "oldmode\n", "token=oldmode", "remote"};
	assert(!bb_oldmode_requested(true, true));
	for (size_t i = 0; i < sizeof(ignored) / sizeof(*ignored); i++) {
		bb_oldmode_startup_word(ignored[i]);
		assert(!bb_oldmode_requested(true, true));
	}
	bb_oldmode_startup_word("oldmode");
	assert(!bb_oldmode_requested(false, true));
	assert(!bb_oldmode_requested(true, false));
	assert(bb_oldmode_requested(true, true));
	puts("Old mode requires the exact startup token on an authorized New 3DS");
}
