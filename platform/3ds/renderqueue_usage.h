#pragma once

#include <stdbool.h>

// The full command bank contains 2^18 words. Scale the unused count to
// full-bank units before converting it to a fraction.
static inline float renderqueue_usage(unsigned remaining, bool half_bank)
{
	if (half_bank)
		remaining <<= 1;
	return 1.0f - (float)remaining * 0x1p-18f;
}
