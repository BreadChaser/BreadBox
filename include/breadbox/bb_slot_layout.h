/* A folder Save Slots manages: its layout marker or its Slots.ini. The launch route never offers loose saves for it
 * (bb_progress_owner.c); the generation guard refuses a whole-folder swap of it (bb_gen.c). */
#pragma once
#include "bb_gen.h"
#include "bb_paths.h"
#include "bbfs.h"
#include <stdbool.h>
#include <stdio.h>

static inline bool bbp_slot_layout(const char *folder)
{
	static const char *const names[2] = {BBP_SLOT_MANAGED, BBP_SLOT_MANIFEST_NAME};
	for (unsigned i = 0; i < 2; i++) {
		char p[BBG_PATH];
		bool is_dir = false;
		if (snprintf(p, sizeof p, "%s/%s", folder, names[i]) < (int)sizeof p && bbfs_stat(p, &is_dir, NULL) == BBFS_OK)
			return true;
	}
	return false;
}
