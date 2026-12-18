/* State shared across the resident folder routines and app session owner. */
#pragma once
#include "bb_progress_owner.h"
#include "bb_gen_internal.h"

/* What launches remember between them, on the heap (the late zeroed area is nearly full): the session's reservation
 * and the owners already told a notice this run (the notice's letter, then the owner). */
typedef struct { char key[BBG_OWNER]; uint32_t lease; char (*told)[BBG_OWNER + 1]; unsigned ntold; } launch_memory;
typedef struct { char key[BBG_OWNER]; uint32_t lease; bool handed, held; } route_lease;

launch_memory *bbp_launch_memory(void);
bool bbp_route_spec(bbg_game *g, const bbp_folder_owner *owner, const char *folder);
void bbp_route_clear_declined(void);
bool bbp_route_stand_back(bool has_lease);
bbp_route_result bbp_route_locked(char *out, size_t cap, const bbp_folder_owner *owner,
    bbp_legacy_result (*check_legacy)(void *), void *legacy_context, bool create, route_lease *rl);
int bbg_read_folder_save_name(const char *folder, char out[BBG_SAVE_NAME]);
