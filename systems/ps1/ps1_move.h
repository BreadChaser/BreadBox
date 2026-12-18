/* PlayStation per-game folder identity, legacy proof, mover callbacks, and
 * route selection (0.9.6 SD layout). One-time mover: in 3DS folder builds it
 * runs from the resident module (storage_folders part, typed exports in
 * modules/resident/bb_folders_exports.inc); never called during gameplay,
 * suspend or exit, and it holds no play-time state (ps1_progress_paths.c
 * binds what a launch returns). */
#ifndef BB_PS1_MOVE_H
#define BB_PS1_MOVE_H
#include "bb_paths.h"
#include "bb_progress_owner.h"
#include "bb_move.h"

#if BB_PS1_FOLDERS

/* A game's owner: the released save name, the exact name 0.9.5's lookup (saveid) gives the
 * file the player started; nothing else decides which folder is a game's. game.id = "ps1:" + that name (the base's
 * generation identity, receipt owner tag and lease key); the folder tag and the backup key are hashes of it. Two files
 * that get the same name are one game, as their loose saves were in 0.9.5. */
typedef struct {
	char save_name[512];                  /* the released save name: the owner, and the old files' name */
	char title[256];                      /* the folder's title: the save name */
	char tag[32];                         /* PS1-XXXXXXXX: FNV-1a 32 of the save name */
	char backup_key[48];                  /* PS1-XXXXXXXX-YYYYYYYY: the backup group's generated key */
	char backup_group[300];               /* Saves/Backups/ps1-<backup_key>-1 */
} ps1_identity_t;

/* The owner record (game.id) for id: "ps1:" + its save name. Returns byte length or -1. */
int ps1_owner_record_format(const ps1_identity_t *id, char *out, size_t cap);

/* A candidate folder's owner check: its game.id is exactly this game's record. */
bbp_owner_result ps1_owner_verify(const char *path, void *context);
#ifndef __3DS__
bbp_owner_result ps1_owner_check(const char *path, ps1_identity_t *id);   /* host fixtures: one game.id, one identity */
#endif

/* The identity of a released save name: tag, backup key and group. false: a name no receipt or record can hold
 * (the game stays on the 0.9.5 layout). */
bool ps1_identity_for_name(const char *save_name, ps1_identity_t *id);

/* Fixed-order PlayStation file list callback for bb_move.c (bbm_game.item). */
bool ps1_move_item(unsigned index, char *from, size_t from_cap, char *rel, size_t rel_cap, void *context);

/* Route a PlayStation game (read-only when create=false; publishes or moves and
 * resyncs when create=true). Optional free_bytes / progress hooks for tests and
 * the first-start progress bar. */
bbp_route_result ps1_progress_route(ps1_identity_t *id, char *folder, size_t cap,
	bool create, uint64_t (*free_bytes)(void),
	void (*progress)(unsigned done, unsigned total, void *ctx), void *progress_ctx);

/* Canonical backup-group path (Saves/Backups/ps1-<key>-1), shared by mover, resync and session. */
int ps1_backup_group_path(char *out, size_t cap, const char *backup_key);

/* What a launch binds for its session (ps1_progress_activate). */
typedef struct {
	char folder[512];         /* the verified game folder (BBP_ROUTE_NEW) */
	char backup_group[300];   /* its backup group */
} ps1_launch_folder;

/* Launch after the core confirms the owner, before the frontend opens saves: a moved game's folder, resynced; a game
 * not moved yet plays its released files (Setup's batch moves it behind the menu; never the shared pcsx-card files). The mover never
 * touches the session's play-time state; ps1_launch_progress_for_save
 * (ps1_progress_paths.h) binds the result. */
bbp_route_result ps1_launch_folder_for_save(const char *path, const char *save_name, ps1_launch_folder *out);


/* Read-only folder lookup for Continue / pre-launch settings (thread-safe). */
bbp_route_result ps1_route_for_save(const char *path, const char *save_name, char *folder, size_t cap);
bool ps1_readonly_route_for_save(const char *path, const char *save_name, char *folder, size_t cap);
/* The launch's look before the core reads the disc: first finishes this game's interrupted move or receipt work (a
 * power cut during a launch's move), then the read-only lookup. Menu thread only (it writes). */
bbp_route_result ps1_settled_route_for_save(const char *path, const char *save_name, char *folder, size_t cap);
/* Another game of this save name's file name has its own name ("<name> [...].id", saveid's alias), or the listing
 * failed: the name a start has before loading may be that other game's. */
bool ps1_name_ambiguous(const char *save_name);

/* Cheap flat-directory legacy pre-check (zero disc reads, zero writes):
 * returns false when saves/, states/, games/, cheats/ hold no old-layout
 * PlayStation files (ignoring subdirectories and shared pcsx-card*.mcd);
 * returns true if any exist or a directory is unreadable (fail closed). */
bool ps1_has_legacy(void);

/* Optional batch scope around repeated ps1_plan_path() calls: caches the flat
 * legacy pre-check once for the batch (open=true) and releases it (open=false). */
void ps1_plan_scope(bool open);

/* Earlier saves from the game's options before play (bbp_earlier_saves): 1 restored, 0 none chosen, -1 not. */
int ps1_card_owner(const char *name);
int ps1_earlier_saves(const char *path);

/* bb_shell_ops.plan_path(path, out): count-only; the file's save name from saveid_begin(path, NULL) (false when it
 * is unreadable or decided only after loading: the game plays its confirmed saves), its files from the flat inventory;
 * already-receipted folders report receipted == files. */
bool ps1_plan_path(const char *path, bb_move_plan *out);

/* bb_shell_ops.move_path(path): 0 moved/already moved, 2 deferred/legacy, 3 blocked/failed. */
int ps1_move_path(const char *path);

#endif
#endif
