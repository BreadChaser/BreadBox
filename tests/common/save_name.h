/* The in-game save and clock of a game folder's slot, named by the folder's recorded save name (the generation
 * manifest): the one way tests name them. A folder recording none has no save: the helpers give "" paths' names
 * as "<folder>/Slot n/.sav" so a test that expects a name fails loudly. */
#pragma once
#include "bb_gen.h"
#include <stdio.h>
/* The same reader the path builder asks (bb_paths.h bbp_recorded_save_name: the owner-state module, or a fixture's
 * own hook), else the engine's; weak here so fixtures linked without them still build. */
bool bbg_folder_save_name(const char *folder, char out[BBG_SAVE_NAME]) __attribute__((weak));
bool bbp_recorded_save_name(const char *progress_dir, char *out, size_t cap) __attribute__((weak));
static inline void bbt_recorded(const char *folder, char name[BBG_SAVE_NAME])
{
	if (bbp_recorded_save_name ? !bbp_recorded_save_name(folder, name, BBG_SAVE_NAME) :
	    (!bbg_folder_save_name || !bbg_folder_save_name(folder, name)))
		name[0] = 0;
}

static inline int bbt_slot_file(char *out, size_t cap, const char *folder, unsigned slot, const char *ext)
{
	char name[BBG_SAVE_NAME];
	bbt_recorded(folder, name);
	return snprintf(out, cap, "%s/Slot %u/%s%s", folder, slot, name, ext);
}
/* Slot 1's save, the usual case. */
static inline int bbt_save_path(char *out, size_t cap, const char *folder)
{
	return bbt_slot_file(out, cap, folder, 1, ".sav");
}
/* "Slot 1/<name>.sav" inside the folder (a whole backup keeps the name of the folder it was). */
static inline int bbt_save_rel(char *out, size_t cap, const char *folder)
{
	char name[BBG_SAVE_NAME];
	bbt_recorded(folder, name);
	return snprintf(out, cap, "Slot 1/%s.sav", name);
}
/* For fixtures that name the save in an expression ("<save><suffix>", e.g. ".bak"): one of four static buffers, so a
 * few may appear in one expression. */
static inline const char *bbt_save_sfx(const char *folder, const char *suffix)
{
	static char path[4][600];
	static unsigned next;
	char *out = path[next++ % 4];
	int n = bbt_save_path(out, sizeof path[0], folder);
	if (n > 0 && (size_t)n < sizeof path[0]) snprintf(out + n, sizeof path[0] - (size_t)n, "%s", suffix);
	return out;
}
static inline const char *bbt_save_of(const char *folder) { return bbt_save_sfx(folder, ""); }
