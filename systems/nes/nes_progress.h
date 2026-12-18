/* Read progress written by experimental NES builds. GPL-2.0-or-later. */
#ifndef BB_NES_PROGRESS_H
#define BB_NES_PROGRESS_H
#include "bb_system.h"

bool bb_nes_import_progress(const bb_content_id *cart, const bb_content_id *legacy, const char *save_dir);
bool bb_nes_progress_imported(const bb_content_id *legacy);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_progress_owner.h"
#include "bb_move.h"
typedef struct bb_nes_owner {
	char magic[BBP_OWNER_MARKER_BYTES];
	unsigned char digest[BBP_OWNER_ID_BYTES];
	uint32_t crc;
} bb_nes_owner;
#define BB_NES_OWNER_MAGIC "BBNESID1"
bool bb_nes_loose_owner_ok(const char *save_dir, const char *cart_key, const bb_nes_owner *owner);
bool bb_nes_claim_loose_owner(const char *save_dir, const char *cart_key, const bb_nes_owner *owner);
bbp_route_result bb_nes_progress_route(char out[512], const bb_content_id *cart, const bb_content_id *legacy,
	const char *save_dir, const char *title, const bb_nes_owner *owner, bool create);
/* batch: a first-start batch move (never a launch: the session's reservation is left alone) */
bbp_route_result bb_nes_progress_route_as(char out[512], const bb_content_id *cart, const bb_content_id *legacy,
	const char *save_dir, const char *title, const bb_nes_owner *owner, bool create, bool batch);
bool bb_nes_plan_route(const bb_content_id *cart, const bb_content_id *legacy,
	const char *save_dir, const bb_nes_owner *owner, bb_move_plan *out);
int bb_nes_earlier_saves(const bb_content_id *cart, const bb_content_id *legacy, const bb_nes_owner *owner,
	const char *title);
#endif
#endif
