#pragma once

#include "bb_gen.h"
#include "bb_paths.h"

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#define BB_SLOT_OWNER ".slot-owner"
enum { BB_SLOT_NAME_BYTES = 48 };

typedef struct {
	uint32_t generation; /* zero means empty */
	uint32_t seconds;
	char name[BB_SLOT_NAME_BYTES]; /* empty means the numbered label */
} bb_slot_record;

typedef struct {
	uint32_t revision; /* zero means implicit Slot 1 from the move receipt */
	uint32_t last_generation;
	uint32_t active; /* the slot a game opens by default: selected explicitly or preserved across an import */
	bb_slot_record slot[BBP_PLAYTHROUGH_COUNT];
} bb_slot_manifest;

/* The caller holds the game's exclusive generation lease. Loading can finish
 * a manifest publication interrupted by power loss. */
bbg_result bb_slot_load(const bbg_game *game, bb_slot_manifest *out);
bbg_result bb_slot_publish(const bbg_game *game, unsigned number, uint32_t revision, uint32_t expected, const bb_slot_record *record, bool importing);
/* bb_slot_publish of an emptied row in two halves: staged before its slot's folder moves, installed (renames) after. */
bbg_result bb_slot_stage(const bbg_game *game, unsigned number, uint32_t revision, uint32_t expected,
	const bb_slot_record *record, char *leaf);
bbg_result bb_slot_install(const bbg_game *game, unsigned number, const char *leaf);
bbg_result bb_slot_read(const bbg_game *game, unsigned *number, uint32_t *generation, bb_slot_manifest *out);
/* Read the Active donor under its lease. OK with number and generation zero means a verified all-empty manifest. */
bbg_result bb_slot_donor(const bbg_game *game, unsigned *number, uint32_t *generation);
bbg_result bb_slot_rename(const bbg_game *game, unsigned number, uint32_t generation,
	uint32_t revision, const char *name);
bbg_result bb_slot_bind(const bbg_game *owner, const bbp_game *game, unsigned number,
	bbp_playthrough *out);
/* The slot a game opens by default: its Active slot (the player's last choice) while it holds a playthrough, else the
 * lowest occupied slot, never an empty one. Slot 1 only when none is occupied (a launch of it is then refused:
 * BB_SLOT_PLAY answers BBG_HOLD). Nothing is tracked: playing never changes it. */
static inline unsigned bb_slot_active(const bb_slot_manifest *m)
{
	if (m && m->active >= 1 && m->active <= BBP_PLAYTHROUGH_COUNT && m->slot[m->active - 1].generation) return m->active;
	for (unsigned i = 0; m && i < BBP_PLAYTHROUGH_COUNT; i++)
		if (m->slot[i].generation) return i + 1;
	return BBP_FIRST_PLAYTHROUGH;
}
/* Read-only, no reservation (any thread): folder/Slots.ini when whole and checksummed. False: none (Slot 1 only). */
bool bbp_slot_peek(const char *folder, bb_slot_manifest *out);
/* The player chose slot `number` (generation checked) to use or play: it becomes the Active slot. The manifest is
 * replaced whole (staged, the old one set aside), so a power cut leaves the old or the new choice; already Active:
 * nothing written. */
bbg_result bb_slot_select(const bbg_game *game, unsigned number, uint32_t generation, uint32_t revision);
/* A read-only look at the published Slots.ini, for a launch that could not finish a manifest's interrupted
 * replacement (a full card): the file as it is, checksummed and the owner's. Nothing is written. */
bbg_result bb_slot_load_published(const bbg_game *game, bb_slot_manifest *out);
#endif
