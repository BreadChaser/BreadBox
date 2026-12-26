#pragma once
#include "bb_system.h"

/* Jewel cases use library rows even in builds without downloaded logos. */
static inline bool box_library_rows(const bb_system_t *system)
{
#if BB_PROGRESS_PATHS
	if (system->shell && system->shell->setup_library_rows) return true;
#endif
	return system->spine_art && system->spine_art->library_rows;
}
