/* A game's progress as one generation: a directory replaced whole. Fault model: a cut at any file call (M1); in addition the last two
 * directory operations before a cut may each be lost and data of files not yet closed may be torn (M2).
 * "Answered" means committed: a cut between the player's answer and the commit asks again, nothing lost. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { BBG_PATH = 384, BBG_REL = 160, BBG_OWNER = 17, BBG_MAX_MEMBERS = 512, BBG_RECEIPT_MAX = 1024 * 1024,
	BBG_STRONG_MAX = 64, BBG_SAVE_NAME = 100 };
#define BBG_OWNER_RECORD "game.id"   /* a game folder's strong owner record (bbp_progress_owner_path) */

typedef enum {
	BBG_OK,        /* a settled generation (S0) */
	BBG_ABSENT,    /* no generation yet (V0): the first move may run */
	BBG_CHANGED,   /* the source changed while it was copied: nothing changed, ask again */
	BBG_NO_SPACE,  /* not enough room for the copy: nothing changed (card-full rule) */
	BBG_BUSY,      /* another owner holds this game */
	BBG_HOLD,      /* evidence outside the fault model: nothing launched, nothing touched */
	BBG_UNKNOWN,   /* an I/O error: nothing changed, this launch only */
	BBG_FAILED,    /* a caller error (wrong state for the request) */
	BBG_FOREIGN,   /* the folder at this name belongs to another game (its owner record): nothing touched */
	BBG_TAKEN      /* the live name is not free (a folder or another owner's transaction names it): pick another */
} bbg_result;

typedef enum { BBG_KIND_MOVE, BBG_KIND_OLDER, BBG_KIND_RESTORE, BBG_KIND_HOLD_RESTORE } bbg_kind;

typedef struct bbg_game_s {
	char owner[BBG_OWNER];     /* canonical owner digest, 16 lowercase hex: the lease key and part of every name */
	char system_dir[BBG_PATH]; /* S: the system's save folder, parent of G */
	char game_dir[BBG_PATH];   /* G: the live generation */
	char backup_dir[BBG_PATH]; /* Saves/Backups/<group>: Whole/ and Set aside/ live here */
	uint64_t (*free_bytes)(void); /* NULL = bbfs_free_bytes(system_dir) */
	bool slot_management;     /* only the slot engine may open a managed game for recovery */
	uint32_t lease;            /* the caller's reservation of `owner` (bbg_lease_take): every call checks it */
	const char *const *dirs;   /* folders every generation of this game has ("Slot 1"), NULL-terminated: its shape */
	/* The owner's strong record (the bytes of G/game.id): a directory whose record differs is another game's and is
	 * never read, parked, renamed or installed over. strong_len 0: no record (Drawings, Settings). */
	unsigned char strong[BBG_STRONG_MAX];
	unsigned strong_len;
	/* The in-game save's name ("<name>.sav", clock "<name>.rtc" in each slot), recorded in the generation manifest
	 * at the game's first publication and carried by every later generation: used only while none is recorded.
	 * "": none (folders from earlier test builds keep the fallback names of bb_paths.h). */
	char save_name[BBG_SAVE_NAME];
	/* A restore's carried receipt (the live one, else the backup's): checked for this game and made fit to carry
	 * into the restored generation (*out malloc'd). False: damaged or not this game's. NULL: carried as read. */
	bool (*carry_receipt)(const struct bbg_game_s *game, const void *in, size_t len, void **out, size_t *out_len);
} bbg_game;
/* The recorded save name of G's generation into out ("" when none is recorded); BBG_FOREIGN for another game's. */
bbg_result bbg_save_name(const bbg_game *game, char out[BBG_SAVE_NAME]);
bool bbg_save_name_valid(const char *name);
bool bbg_folder_save_name(const char *folder, char out[BBG_SAVE_NAME]);
bool bbg_set_strong(bbg_game *g, const void *record, size_t len);

/* A game, transaction or backup directory opened FOR an owner (bb_gen_io.c): the only form in which the engine and its
 * callers name one. ours / ours-damaged (a transaction folder named with this owner's id, its record cut short) may be
 * read and moved; foreign (another game's) is never touched; absent and unknown are their own answers. */
typedef enum { BBG_DIR_ABSENT, BBG_DIR_OURS, BBG_DIR_DAMAGED, BBG_DIR_FOREIGN, BBG_DIR_UNKNOWN } bbg_dir_state;
typedef struct { char path_[BBG_PATH]; bbg_dir_state state; bool is_dir; } bbg_dir;   /* path_: the I/O layer's */
bbg_dir_state bbg_open_dir(const bbg_game *game, const char *path, bbg_dir *out);

typedef struct {
	const char *src;          /* a file to copy, or NULL: data/len */
	const void *data;
	size_t len;
	char rel[BBG_REL];        /* name inside the generation ("Slot 1/Postcard 1.state") */
	bool is_dir;              /* a folder of the generation's shape (empty or not): made, listed, verified */
	bool has_expect;          /* the bytes the player was shown (the copy must equal them) */
	uint64_t size;
	uint32_t crc;
	uint64_t fnv;
} bbg_item;

typedef struct {
	bbg_kind kind;
	unsigned count;
	bool (*item)(unsigned index, bbg_item *out, void *context);
	bool (*still_same)(void *context); /* after the copy: the source's whole inventory is still what was shown */
	void *context;
	const void *receipt;               /* moved.id of the new generation (control, verified with it); NULL = none */
	size_t receipt_len;
	/* Instead of items: write the whole build directory (verified copies, the receipt included) and return BBG_OK,
	 * BBG_CHANGED, BBG_NO_SPACE or BBG_UNKNOWN; the manifest is then exactly what is in it. fill_bytes: its size. */
	bbg_result (*fill)(const char *build_dir, void *context);
	uint64_t fill_bytes;
	/* The fill writes only through bbm_copy_and_verify and bbm_write_stage_verified, which report each file's size and
	 * fingerprints from its read-back (bbg_stage_note): the manifest takes them, and a staged name not reported (or a
	 * reported one not staged) fails the build. false: every staged file is read and hashed again. */
	bool reports_files;
	const char *save_name;             /* the name recorded with the source (a whole backup's), or NULL */
} bbg_source;

/* A verified staged write of size bytes with these fingerprints (read back from the card): kept for the build being
 * filled (bbg_source.reports_files), nothing otherwise. */
void bbg_stage_note(const char *path, uint64_t size, uint32_t crc, uint64_t fnv);

/* Saves root for the fence tokens (".bb-fence"); provisions them and fences once (the boot fence). */
bool bbg_boot(const char *saves_root);
bool bbg_fence(void);
uint32_t bbg_changes(void);   /* changes when a transaction renames anything: cached listings of game folders are stale */
/* Single-entry read-only game.id cache for read-only bbp_route_game_folder(create=false) and read-only
 * bbp_earlier_saves lookups. The cached entry outlives the scope until invalidated, dropped or replaced; serving
 * still requires the caller's thread to be inside a peek scope. Any new writer of game.id must go through bbfs_*
 * or safe_* (or call bbg_owner_id_invalidate_path / bbg_owner_id_drop). */
enum { BBG_OWNER_ID_OK = 0, BBG_OWNER_ID_ABSENT = -1, BBG_OWNER_ID_BAD = -2, BBG_OWNER_ID_ERR = -3 };
void bbg_owner_id_drop(void);
void bbg_owner_id_invalidate_path(const char *path);
bool bbg_owner_id_peek_enter(void);
void bbg_owner_id_peek_leave(bool entered);
int bbg_owner_id_read(const char *path, unsigned char out[BBG_STRONG_MAX], size_t *len_out);

/* One owner per game: a reservation is a token, taken before any file call and passed down with the job (the game's
 * bbg_game.lease); a call with another caller's token is refused. 0 = busy. */
uint32_t bbg_lease_take(const char *owner);
void bbg_lease_drop(const char *owner, uint32_t token);
bool bbg_lease_valid(const char *owner, uint32_t token);

/* The recovery table: finishes a committed swap, parks uncommitted work, verifies and settles. Run first. */
bbg_result bbg_recover(const bbg_game *game);
/* For a route that has not found G: game_dir empty; finishes a committed first move and says where G is. */
/* Read-only callers: BBG_OK (settled), BBG_ABSENT, BBG_BUSY (in flight: show nothing), BBG_HOLD, BBG_UNKNOWN. */
/* Replace G with a complete generation built from src (first move: no G; use-older: loose files). */
bbg_result bbg_swap(const bbg_game *game, const bbg_source *src);

/* Whole backups (Earlier saves): listing, restore (copied; the backup stays), and the hold card's restore. */
typedef struct { char dir[BBG_PATH]; long long when; unsigned members; } bbg_whole;
int bbg_whole_list(const bbg_game *game, bbg_whole *out, int max);
bbg_result bbg_restore(const bbg_game *game, const char *whole_dir);
bbg_result bbg_hold_restore(const bbg_game *game, const char *whole_dir);

/* One file (receipt, its repair, Drawings / Settings): stage and rename; the replaced file moves to `aside`. */
bbg_result bbg_replace_file(const bbg_dir *dir, const char *name, const void *data, size_t len, const char *aside);
bbg_result bbg_replace_file_from(const bbg_dir *dir, const char *name, const char *src, const char *aside);
bbg_result bbg_recover_file(const bbg_dir *dir, const char *name, const char *aside);
/* bbg_replace_file in two halves: stage (every allocation; leaf: the stage's name, BBG_REL) and install (renames only;
 * published once it returns BBG_OK, even when the pre-image could not be parked yet). */
bbg_result bbg_stage_file(const bbg_dir *dir, const char *name, const void *data, size_t len, char *leaf);
bbg_result bbg_install_file(const bbg_dir *dir, const char *name, const char *leaf, const char *aside);

/* Test hooks: ids and dates, and forgetting the leases as a process death does. */
void bbg_set_hooks(uint64_t (*new_id)(void), long long (*now)(void));
void bbg_test_reboot(void);
