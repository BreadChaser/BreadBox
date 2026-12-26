/* State shared across the resident folder routines and app session owner. */
#pragma once
#include "bb_progress_files.h"
#include "bb_progress_owner.h"
#include "bb_gen_internal.h"

/* What launches remember between them, on the heap (the late zeroed area is nearly full): the session's reservation
 * and the owners already told a notice this run (the notice's letter, then the owner). */
typedef struct { char key[BBG_OWNER]; uint32_t lease; char (*told)[BBG_OWNER + 1]; unsigned ntold; } launch_memory;
typedef struct { char key[BBG_OWNER]; uint32_t lease; bool handed, held; } route_lease;

launch_memory *bbp_launch_memory(void);
bool bbp_route_spec(bbg_game *g, const bbp_folder_owner *owner, const char *folder);
typedef bool (*bbp_cache_walk)(const char *dir,
	bool (*visit)(const char *, bool, uint64_t, void *), void *context);
bbp_scan_result bbp_scan_directory_impl(const char *path, bbp_scan_visit visit, void *context,
	unsigned batch, bool *present);
bool bbp_scan_state_slots_impl(const char *base, uint32_t *present, uint32_t *recovery);
bool bbp_legacy_name_matches_impl(const char *name, const bbp_legacy_names *names);
bool bbp_tagged_folder_name(const char *name, const char *tag);
bbp_folder_result bbp_scan_game_folder(char *out, size_t cap, const char *parent, const char *tag,
	bbp_owner_result (*verify)(const char *, void *), void *context, bbp_cache_walk cache_walk, bool *empty);
bool bbp_empty_game_tree(const char *folder, bool (*remove_directory)(const char *));
const char *bbp_unknown_owner_message(void);
void bbp_route_clear_declined(void);
void bbp_launch_note_owner_issue(void);
bool bbp_route_stand_back(bool has_lease);
bbp_route_result bbp_route_locked(char *out, size_t cap, const bbp_folder_owner *owner,
    bbp_legacy_result (*check_legacy)(void *), void *legacy_context, bool create, route_lease *rl);
int bbg_read_folder_save_name(const char *folder, char out[BBG_SAVE_NAME]);
