/* Cold playthrough management. A caller must hold the game's exclusive lease
 * for the duration of the overlay call, including recovery. */
#pragma once
#include "bb_slot_store.h"
#include "bb_progress_owner.h"
#include <string.h>
#include "bbfs.h"
#include "menu_overlay.h"

#define BB_SAVE_SLOTS_ABI 9u   /* 9: Round-15 scrolling picker callback on bb_slot_picker; overlay.json "abi" must match */
#define BB_SAVE_SLOTS_TAG 2u

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* BB_SLOT_PLAY: the playthrough a launch or a picture uses. target 0 = the Active slot (bb_slot_active), else that
 * slot; verified with bb_slot_bind and answered in target/generation (and manifest_out when given). It writes nothing
 * of its own. BB_SLOT_SELECT: the player chose slot `target` (generation, revision as read) to use or play: it
 * becomes the Active slot (written in Slots.ini; already Active: nothing written). Nothing else changes it. Generation
 * 0 is a launch's choice: the slot as it is now; empty or already Active: nothing written, BBG_OK. */
/* BB_SLOT_REMOVED: the game's deleted slots that can be put back (BB_SLOT_RESTORE into an empty slot), into
 * removed_out (up to removed_cap; removed_count answered). A game keeps at most BB_SLOT_REMOVED_LIMIT of them: a
 * BB_SLOT_REMOVE beyond that is refused (BBG_HOLD) before anything moves, so Earlier saves always lists them all. */
enum { BB_SLOT_REMOVED_LIMIT = 16 };
typedef enum { BB_SLOT_RECOVER, BB_SLOT_CREATE, BB_SLOT_COPY, BB_SLOT_REMOVE, BB_SLOT_RESTORE, BB_SLOT_DISCARD, BB_SLOT_EXPORT,
	BB_SLOT_COMPARE_EXPORT, BB_SLOT_QUERY, BB_SLOT_RENAME, BB_SLOT_PLAY, BB_SLOT_REMOVED, BB_SLOT_SELECT, BB_SLOT_IMPORT, BB_SLOT_PICTURE } bb_slot_action;

typedef struct {
	uint32_t generation;    /* the archived playthrough (BB_SLOT_RESTORE's generation) */
	unsigned slot;          /* the slot it was deleted from */
	bb_slot_record record;  /* its record then: name, play time */
} bb_slot_removed;

/* Adapters supply exact compatible source leaves and released destinations.
 * A NULL source archives the older legacy file and leaves the name empty. */
typedef struct {
	const char *source_leaf, *legacy_path;
} bb_slot_export_file;

enum {
	BB_SLOT_PICK_FOLDER = 1u << 0,
	BB_SLOT_PICK_HEADING = 1u << 1,
	BB_SLOT_PICK_DIM = 1u << 2,
	BB_SLOT_PICK_ACCENT = 1u << 3
};

typedef struct {
	const char *label;
	const char *value;
	uint8_t flags;
} bb_slot_pick_item;

typedef struct {
	const char *rom, *title;
	int (*pick)(const char *, const char *, const char *const *, int, int);
	void (*alert)(const char *, const char *, bool);
	int (*choose)(const char *title, const char *eyebrow, const char *empty_msg,
	              const bb_slot_pick_item *items, int count, int initial);
} bb_slot_picker;

typedef struct {
	const bbg_game *owner;
	const bbp_game *game;
	bb_slot_action action;
	unsigned source, target;
	uint32_t revision, generation;
	bb_slot_manifest *manifest_out;
	const char *name;
	const bb_slot_export_file *export_files;
	unsigned export_count;
	uint32_t export_id; /* written by export, supplied by compare */
	unsigned shared_cards; /* PlayStation adaptor: bit 0/1 selects a shared card */
	bool confirmed; /* guard handled by the menu before a remove or discard request */
	union {
		bb_slot_removed *removed_out; /* BB_SLOT_REMOVED */
		char *picture; /* BB_SLOT_PICTURE, caller owns BBG_PATH bytes */
	};
	unsigned removed_cap, removed_count;
	const bb_slot_picker *picker;
} bb_slot_request;

typedef struct {
	bool (*lease_valid)(const char *, uint32_t);
	bbg_result (*recover_game)(const bbg_game *);
	int (*receipt)(const char *);
	bbfs_rc (*dir_stat)(const bbg_dir *, const char *, bool *);
	void (*hash_mem)(const void *, size_t, uint32_t *, uint64_t *);
	bbg_result (*stage)(const bbg_dir *, const char *, const void *, size_t, char *);   /* bbg_stage_file */
	bbg_result (*install)(const bbg_dir *, const char *, const char *, const char *);   /* bbg_install_file */
	bbg_result (*recover_file)(const bbg_dir *, const char *, const char *);
	bbg_dir_state (*open_dir)(const bbg_game *, const char *, bbg_dir *);
	bbfs_rc (*slurp)(const bbg_dir *, const char *, size_t, char **, size_t *);
	bbfs_rc (*put)(const char *, const char *, const void *, size_t, uint64_t *, uint32_t *, uint64_t *);
	bbfs_rc (*hash)(const char *, uint64_t *, uint32_t *, uint64_t *);
	bbfs_rc (*stat)(const char *, bool *, uint64_t *);
	bbfs_rc (*mkdir)(const char *);
	bbfs_rc (*rename)(const char *, const char *);
	bbfs_rc (*unlink)(const char *);
	bbfs_rc (*rmdir)(const char *);
	bbfs_rc (*list)(const char *, bbfs_visit, void *);
	uint64_t (*space)(const char *);
	bool (*fence)(void);
	void (*free)(void *);
	int (*format)(char *, size_t, const char *, ...);
	int (*path)(char *, size_t, bbp_kind, const bbp_playthrough *, unsigned, const char *);
	void *(*alloc)(size_t);
	bbfs_rc (*open_read)(const char *, bbfs_file **);
	bbfs_rc (*read)(bbfs_file *, void *, size_t, size_t *);
	bbfs_rc (*close)(bbfs_file *);
	bool (*import_ports)(const char *, unsigned *, bool *);
	bool (*identity)(const char *, const char *, char *, size_t, char [10]);
	bool (*reading)(unsigned done, unsigned total);
	char **last_folder; /* App-owned session cache, allocated only after a browser pick. */
	int (*wrap)(const char *, char *, int, int, int);
	bool (*cart_header)(const char *, unsigned char *);
	void *(*zip_open)(const char *, uint64_t *);
	int (*zip_read)(void *, void *, unsigned);
	int (*zip_end)(void *);
	int (*zip_close)(void *);
	bool (*date)(const char *, char [24]);
} bb_save_slots_imports;
_Static_assert(sizeof(bb_save_slots_imports) == 38 * sizeof(void *), "slot overlay import table");

extern const bb_save_slots_imports *bb_save_slots_io;
bbg_result bb_slot_replace(const bbg_dir *dir, const char *name, const void *data, size_t len, const char *aside);   /* overlay */

unsigned bb_save_slots_entry(const bb_overlay_imports *imports, void *arg);
bool bb_picture_browse(const bb_slot_picker *picker, char path[BBG_PATH]);
bbg_result bb_save_slots_manage(bb_slot_request *request);
/* Boot: the launch route plays the slot the card chose (bbp_set_slot_ops). */
void bb_save_slots_launch_bind(void);
/* After the launch's drain, before bb_session_begin; with slot_after_open once the core has loaded the game (menu thread): verify and bind the slot the launch plays
 * (slot: the launch's request, 0 = the Active slot; bb_progress_owner.h). */
struct bb_system;
int bb_save_slots_prelaunch(const struct bb_system *system, const char *path, unsigned slot);   /* 0, or why not */
/* BB_SLOT_PLAY fills target and generation. Finish the call before reading
 * either field, regardless of the compiler's argument evaluation order. */
static inline int bb_slot_verify_play(const bbg_game *owner, const bbp_game *game, unsigned want,
	bbg_result (*call)(bb_slot_request *))
{
	bb_slot_request req = {.action = BB_SLOT_PLAY, .target = want, .owner = owner, .game = game};
	bbg_result result = call(&req);
	return bbp_launch_verified(game->progress_dir, result, req.target, req.generation);
}
/* Ask the system about shared cards under the verified folder's lease. A failed lookup never
 * means no shared cards. Only a successful zero mask can say that. */
static inline bbg_result bb_slot_card_ports(bb_slot_request *req, bool (*ports)(const char *folder, unsigned *mask))
{
	if ((req->action != BB_SLOT_CREATE && req->action != BB_SLOT_COPY) || req->target < 2)
		return BBG_OK;
	unsigned mask = 0;
	if (!ports || !req->game || !req->game->system || !req->game->progress_dir || !ports(req->game->progress_dir, &mask) || mask > 3) return BBG_BUSY;
	req->shared_cards = mask;
	return BBG_OK;
}
#endif
