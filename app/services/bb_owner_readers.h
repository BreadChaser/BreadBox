/* The low-level readers of an owner's state. Only the owner-state module (bb_progress_owner.c) decides from them;
 * every other caller asks it (bb_progress_owner.h). tests/owner_state/check.sh fails if another object refers to
 * one of these. The defining files include this header too. */
#pragma once
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS   /* folder builds only, like everything it declares */
#include "bb_gen.h"
#include <stdbool.h>
#include <stdint.h>

struct bbm_game;
bbg_result bbg_recover_find(const bbg_game *game, char game_dir_out[BBG_PATH]);
bbg_result bbg_peek(const bbg_game *game);
bool bbg_committed_next(const bbg_game *game, char out[BBG_PATH]);
bool bbg_tx_name(const bbg_game *game, const char *name);
bbg_result bbg_vacant_state(const bbg_game *game);
bool bbm_pending_files(const bbg_game *game, const char *folder);
bool bbm_legacy_deferred(const struct bbm_game *game);
/* moved.id of a game folder: 1 a verifying receipt, 0 none at all, -1 unknown (unreadable, or present but none
 * verifies): never "not moved". */
int bbm_receipt_state(const char *folder);
bool bbm_count_receipt(const char *folder, bool is_family, unsigned *files_out);
/* The receipt is still the first move's ("M first", at least one moved file): its adapter work may follow. */
bool bbm_receipt_first_move_only(const char *folder);
/* The owner's folder by its record, from a listing (cached in a batch): a lookup, never a decision. */
#include "bb_progress_owner.h"
bbp_folder_result bbp_find_game_folder(char *out, size_t cap, const char *system_folder,
	const char *tag, bbp_owner_result (*verify)(const char *, void *), void *context);
#endif
