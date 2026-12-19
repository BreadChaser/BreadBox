/* Moves one game's existing progress into its own game folder (the 0.9.6 layout). Copy, read back, compare;
 * the folder appears with one rename only when every file is verified. Old files are never changed or removed. */
#ifndef BB_MOVE_H
#define BB_MOVE_H
#include "bb_gen.h"
#include "bb_progress_owner.h"
#include "bb_system.h"
#include <time.h>

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
typedef enum {
	BBM_MOVED,    /* the folder is published and holds a verified copy of every old file */
	BBM_NOTHING,  /* a family that is already moved */
	BBM_DEFERRED, /* a cut-off write, a damaged file or an unreadable folder: the game stays on the old route */
	BBM_NO_SPACE, /* the card cannot hold the copy: nothing was written that remains */
	BBM_FAILED
} bbm_result;

uintptr_t bbm_thread_id(void);   /* nonzero owner key for the batch cache and PS1 planning inventory */

#define BBM_RECEIPT "moved.id" /* in the game folder: what the move copied; old files may stay beside it */
/* The folder came from a move (or clean new-layout publish): strict BBMOVE3 owner+checksum check. */
bool bbm_write_clean_receipt(const char *stage);
bool bbm_family_moved_dir(const char *dir);
/* True if directory exists and contains any non-dot entry (or is unreadable). */
bool bbm_dir_is_populated(const char *path);
/* Update the Slot 1/.battery.seal checksum record to match the slot's existing save (e.g. after a 0.9.6 save). */
bool bbm_battery_seal_write(const char *battery_path);
/* Strip any safefile recovery suffix (.bak, .tmp, .rep, .bad, .bad2..bad99, candidate combinations). */
bool bbm_strip_recovery_suffix(const char *name, char *out, size_t cap);

/* What a cartridge system's move leaves in the old folders on purpose (bbm_game.left_behind). `records`: what follows
 * the game's key in the name of an identity record ("<key>.owner"); `stages`: a tail the adapter's own unfinished step
 * adds to a name the move carries ("<key>.sav.import"). NULL-terminated lists, either may be NULL. */
typedef struct bbm_left_behind {
	const char *const *records;
	const char *const *stages;
} bbm_left_behind;

typedef struct { char from[16], to[16]; } bbm_ring_rename;   /* empty from: carried as they are */

typedef struct bbm_game {
	const bbp_game *old;       /* system and identity key of the old files */
	const char *profile_key;   /* key of the old per-game settings and controls, NULL = the same key */
	const char *dest_history_key; /* verified owner digest hex for Saves/Backups/<sys>-<owner>-1 (NULL = old->key) */
	bool settings_in_config;   /* old settings live in config/<key>.ini (the GBA way) */
	uint64_t (*free_bytes)(void); /* NULL = the card's real free space */
	/* Called after each file is copied (files done, files in all) from the thread that runs the move: a first-start
	 * step shows its bar from this. The move runs off the frame loop and never calls back after it returns. NULL ok. */
	void (*progress)(unsigned done, unsigned total, void *context);
	void *progress_context;
	/* A system whose files are not the cartridge kinds (PlayStation): lists its old files itself. index 0.. in a fixed
	 * order; `from` = the old path, `rel` = the name inside the game folder ("Slot 1/Postcard 3.state", "Cheats.cht";
	 * folders in it are made). Primary names only, the .bak companion is carried with them. False after the last. When
	 * set, `old`'s key kinds are not walked; `old` still names the backup ring. NULL for cartridge systems. */
	bool (*item)(unsigned index, char *from, size_t from_cap, char *rel, size_t rel_cap, void *context);
	void *item_context;
	size_t item_context_bytes; /* Bounded resync copies this pointer-free inventory before starting its worker. */
	/* Optional initial backup sources, indexed using the same inventory as item(). Entries of a source whose name ends
	 * in rename->from are carried ending in rename->to (the name the reader of that file's copies looks for). */
	bool (*ring_source)(unsigned index, char *dir, size_t cap, bbm_ring_rename *rename, const void *context);
	/* Optional, for an adapter whose item() list is its own inventory: whether it saw item index's file itself (bak
	 * false) or its .bak (bak true). Each file it saw and the measure or the copy does not carry stops the move before
	 * anything is published, so no receipt names less than the game's old files (a vanished card with its .bak still
	 * there included). */
	bool (*item_seen)(unsigned index, bool bak, const void *context);
	/* Optional, for such an adapter: every file its item() could list (each kind and slot, whether its inventory saw it
	 * or not), for the fresh look before the first receipt; with ring_source, the ring folders are listed then too. A
	 * file that came, went or changed since the measure stops the move (bbm_fresh_old_files_same). */
	bool (*fresh_item)(unsigned index, char *from, size_t from_cap, char *rel, size_t rel_cap, void *context);
	/* Optional: pre-scanned item state from this launch's fresh legacy scan (resync only, answer == HOLD).
	 * Returns 0 = absent (no primary/.bak/recovery), 1 = present (*size_out = exact size or UINT64_MAX),
	 * -1 = uncertain/unavailable (fall back to normal directory listing and stat). */
	int (*item_scanned)(unsigned index, bool bak, uint64_t *size_out, const void *context);
	/* Optional: enable the .bb-resync.id fast path for large (>256 KiB) old save states only
	 * (small files <=256 KiB are still always content-hashed). Currently PlayStation only. */
	bool resync_fast_cache;
	/* Cartridge systems (no item list): set, every file in the game's old folders named after its key is a kind the
	 * move carries (with its .bak / recovery companions), or one of these, or it stops the game's move before anything
	 * is published, with a log line naming it: a receipt can never name less than the game's old files. */
	const bbm_left_behind *left_behind;
} bbm_game;

/* A revision gets only the previous cartridge's in-game save and its own preferences. */
typedef struct {
	const bbp_folder_owner *target;
	bbp_game source;
	const bbp_folder_owner *previous;
} bbm_seed;
bool bbm_seed_game(const char *stage, void *context);

bool bbm_plan_backup_rings(const bbm_game *game, bb_move_plan *out);

typedef enum {
	BBM_SYNC_CLEAN,    /* the old files are as they were when moved */
	BBM_SYNC_UPDATED,  /* whole-game choice applied or receipt repaired */
	BBM_SYNC_DEFERRED, /* a cut-off write in the old files, or they changed during the copy: nothing changed */
	BBM_SYNC_FAILED,
	BBM_SYNC_ASK,      /* the old files changed and nobody answered: nothing changed, the question comes again */
	BBM_SYNC_NO_SPACE, /* the answer does not fit on the card: nothing changed, play the current copy */
	BBM_SYNC_HOLD,     /* the folder is held (outside the fault model): only a whole restore gets out */
	BBM_SYNC_UNREADABLE /* the old location could not be read (a cut-off write there): nothing changed, current plays */
} bbm_sync;

/* Whole-game ask-once choice when the old (0.9.5) location changed after the move.
 * The old location is never merged file by file: the player chooses once per change
 * whether to keep the 0.9.6 folder or swap in the 0.9.5 generation as a whole.
 * The unchosen side goes to Saves/Backups/<group>/ as one dated group; nothing is deleted.
 * Until answered (handler NULL or returns BBM_CHOICE_HOLD), launch holds (BBP_ROUTE_BLOCKED).
 * UI callers must guard button presses with question_press.c (fix/card-press-during-dim-in). */
typedef enum {
	BBM_CHOICE_HOLD,         /* unanswered / Back: block writable launch, mutate nothing */
	BBM_CHOICE_KEEP_CURRENT, /* keep 0.9.6 folder; archive older side as one group; update receipt */
	BBM_CHOICE_USE_OLDER     /* swap in 0.9.5 generation atomically; archive current side as one group */
} bbm_legacy_choice;

typedef struct {
	time_t newest_mtime;   /* newest mtime across this side's progress files (0 if unknown) */
	uint32_t latest_saved; /* newest Continue/postcard .time unix timestamp (0 if none) */
	uint32_t played_secs;  /* play time seconds from newest postcard .thm (0 if unknown) */
	unsigned postcards;    /* count of postcards + Continue present */
	bool has_battery;
} bbm_side_summary;

typedef struct {
	const char *folder;
	const char *system;
	bbm_side_summary current; /* 0.9.6 game folder */
	bbm_side_summary older;   /* 0.9.5 legacy location */
	uint64_t snapshot;        /* identity of the old-side inventory shown: an answer applies to it only */
} bbm_legacy_choice_info;

/* One launch's work on one game, passed down explicitly (never a process-wide preset): its reservation, and the
 * player's answer with the snapshot it was given for. A snapshot that changed meanwhile is asked again. */
typedef struct {
	char owner[BBG_OWNER];
	uint32_t lease;             /* the caller's reservation (bbg_lease_take); 0: the call takes its own */
	bbm_legacy_choice answer;   /* BBM_CHOICE_HOLD: not answered yet */
	uint64_t snapshot;
} bbm_job;

typedef bbm_legacy_choice (*bbm_legacy_choice_fn)(const bbm_legacy_choice_info *info, void *ctx);
/* An answer given without a card (tests; the route's own second pass). Production asks through bbm_cards. */
void bbm_set_legacy_choice_handler(bbm_legacy_choice_fn fn, void *ctx);
/* The question an unanswered resync (BBM_SYNC_ASK) needs, owned by the caller's job and copied to it by value
 * (info.folder points at folder: bbm_question_take after a copy). */
typedef struct { bbm_legacy_choice_info info; char folder[528]; } bbm_question;
static inline void bbm_question_take(bbm_question *q) { q->info.folder = q->folder; }

/* Whole backups of a game (Earlier saves): the generations a swap moved out, newest first; a restore copies one back
 * (it stays listed) and moves the current one out whole. from_hold: the hold card's way out (sets the held folder
 * aside first, in the same transaction). */
typedef struct {
	char path[BBG_PATH];
	time_t when;
	unsigned file_count;
} bbm_whole_backup;
int bbm_whole_backup_list(const char *folder, const bbm_game *game, bbm_whole_backup *out, int max);
bbm_sync bbm_whole_backup_restore(const char *folder, const bbm_game *game, const char *backup_dir, bool from_hold);

/* The player's cards, shown by the launch route on its own thread (never on the resync worker): the question, a
 * notice that changes nothing (card full, old location unreadable), and the hold card's / Earlier saves' pick of a
 * whole backup (index into list, or -1). Registered once at boot (app/ui/progress_cards.c, built into the resident module). */
typedef enum { BBM_NOTICE_CARD_FULL, BBM_NOTICE_UNREADABLE, BBM_NOTICE_OTHER_SAVE, BBM_NOTICE_OLD_SAVE_TAKEN } bbm_notice;
/* Why the list is shown: the game's options; the hold card; the hold card because another game's folder uses this
 * game's folder name (the copy put back gets its own folder, the pending newer copy is set aside in Backups). */
typedef enum { BBM_PICK_OPTIONS, BBM_PICK_HOLD, BBM_PICK_HOLD_NAME_USED } bbm_pick_reason;
typedef struct {
	bbm_legacy_choice (*ask)(const bbm_legacy_choice_info *info, void *ctx);
	void (*notice)(bbm_notice what, void *ctx);
	int (*pick_whole)(const bbm_whole_backup *list, int n, bbm_pick_reason why, void *ctx);
	void *ctx;
} bbm_cards;
void bbm_set_cards(const bbm_cards *set);
void bb_progress_cards_install(void);
bbg_result bbp_family_state(const bbg_game *g);   /* Drawings / Settings generation state (owner-state module) */   /* app/ui/progress_cards.c */
const bbm_cards *bbm_get_cards(void);

/* The generation of a game folder (owner tag of its game.id) or of a family, and the game's Backups group. */
bool bbm_gen_game(bbg_game *g, const char *folder, const char *owner_tag, const char *group);
bool bbm_backup_group_for(const bbm_game *game, const char *folder, char *out, size_t cap);
bool bbm_family_recover(const char *dest, const char *backup_group);

/* A moved game's launch: compares the old location's complete inventory with the receipt. Unchanged: CLEAN (or
 * UPDATED after a receipt repair). Changed: asks once (bbm_set_legacy_choice_handler); the answer commits through
 * bb_gen.c. Run it with the game's lease held (the route holds it). */
bbm_sync bbm_resync(const char *folder, const bbm_game *game);
bbm_sync bbm_resync_ex(const char *folder, const bbm_game *game, const bbm_job *job, bbm_question *ask);
/* Interrupted single-file replacements in a game folder (its receipt) finished; before any moved/legacy decision. */
bbg_result bbm_recover_pending(const bbg_game *game, const char *folder, const char *group);
/* Bounded, close-aware launch resync: runs on a cancellable worker with idle/total deadlines and
 * APT pumping (3DS) or pluggable policy (host tests). Retains ownership of interrupted work until
 * recovery and blocks concurrent reuse while an abandoned worker is still in flight. */
typedef struct {
	unsigned idle_ms;           /* 0 = default (10000 ms) */
	unsigned max_ms;            /* 0 = default (60000 ms) */
	bool (*cancel)(void *ctx);  /* optional cancel/close predicate polled by the waiter */
	void (*pump)(void *ctx);    /* optional event pump during wait loop */
	void *ctx;
} bbm_resync_policy;
/* lease_key: the game's lease held by the caller; when the wait gives up on a live worker, *lease_handed = true and the
 * worker drops the lease when it ends (the game stays busy, other games go on). */
bbm_sync bbm_resync_bounded(const char *folder, const bbm_game *game, const bbm_resync_policy *policy,
	const bbm_job *job, bool *lease_handed, bbm_question *ask);
void bbm_set_launch_resync_policy(const bbm_resync_policy *policy);
int bbm_publish_empty_wait(char *out, size_t cap, const bbp_folder_owner *owner);
#define BBM_RING_STAGE ".bb-ring"   /* a first move's backup-ring copies inside its build, until the commit */
void bbm_ring_publish(const char *folder, const bbm_game *game);
bool bbm_resync_worker_busy(void);

/* Called by bbp_route_game_folder for a serialized launch whose legacy proof found old progress. The folder
 * is known to be absent. spec is a private copy: fill and fill_context are set here. */
/* Thread-local cancellation scope (checked between files and between hash/copy chunks; a stopped move leaves the old files as the one place). */
typedef struct {
	bool (*prev_fn)(void *);
	void *prev_ctx;
} bbm_cancel_guard;

void bbm_cancel_push(bbm_cancel_guard *g, bool (*fn)(void *), void *ctx);
void bbm_cancel_pop(const bbm_cancel_guard *g);
bool bbm_cancelled(void);

bbm_result bbm_move_cartridge(char *out, size_t cap, bbp_folder_owner *spec, const bbm_game *game, void *legacy_context);

/* ---- a global family: drawings, settings ------------------------------------------------------------------------
 * Not tied to a game: a list of old files copied (read back, compared) into a new folder, a receipt written last, and the
 * same resync afterwards (a 0.9.5 session's newer file replaces the new copy, the older one goes to Backups; a file 0.9.5
 * removed leaves too). Until the receipt exists the new folder is not trusted: readers keep using the old files. */
typedef struct bbm_family {
	const char *dest;          /* the new folder (made if absent) */
	const char *backup_group;  /* where replaced copies go (history locator under Saves/Backups) */
	/* The old file number `index` (primary names only; its .bak is carried with it): from = full old path, rel = the name
	 * inside dest. False when there are no more. May list a folder once and remember it in context. */
	bool (*item)(unsigned index, char *from, size_t from_cap, char *rel, size_t rel_cap, void *context);
	void *context;
	uint64_t (*free_bytes)(void);   /* NULL = the card's real free space */
	void (*progress)(unsigned done, unsigned total, void *context);
} bbm_family;
bbm_result bbm_family_move(const bbm_family *family);          /* BBM_MOVED, or BBM_NOTHING when already moved */
bbm_sync bbm_family_resync(const bbm_family *family);
bool bbm_family_moved(const bbm_family *family);               /* the receipt exists: use dest */

/* ---- every game of a system, for the first-start step ------------------------------------------------------------
 * The shell hands over how to list its games and how to move one (the adapter's route with create=true, which moves the
 * game when it has old progress and does nothing for a game that has none). The helper walks them in order, one at a
 * time, off the frame thread, and can be stopped and started again: moving a game that is already moved costs one
 * folder listing and a resync, so a restart just runs again from `start`. It never calls back after it returns. */
typedef enum { BBM_ONE_MOVED, BBM_ONE_NOTHING, BBM_ONE_DEFERRED, BBM_ONE_FAILED } bbm_one;
typedef struct {
	unsigned count;
	bool (*path)(unsigned index, char *out, size_t cap, void *context);   /* game number `index` (false: skip it) */
	bbm_one (*move)(const char *path, void *context);
	bool (*cancel)(void *context);          /* NULL, or true to stop before the next game */
	void (*progress)(unsigned done, unsigned total, void *context);   /* after each game */
	void *context;
} bbm_batch;
typedef struct { unsigned next, moved, nothing, deferred, failed, plan_failed, conflicts; bool stopped; } bbm_totals;
/* start: the index to begin with (0, or `next` of an earlier stopped run). Games that deferred or failed stay on the old
 * route and are listed in the totals; a later run tries them again. */
bbm_totals bbm_move_all(const bbm_batch *batch, unsigned start);

/* ---- live file-level progress for the held first-boot Setup page -------------------------------------------------
 * The Setup worker owns one bbm_progress_store (no static BSS), initialized via bbm_progress_init() BEFORE spawning the
 * worker thread, and runs bbm_setup_run() / bbm_move_all_planned() off the frame thread.
 * The UI thread polls bbm_progress_read() every frame: word-atomic lock-free seqlock, zero SD access, never blocks.
 * Resume after a HOME close or power cut: the next boot re-plans the same batch; games/families with a valid BBMOVE3
 * receipt trust the receipt's file count as already done while still resyncing any post-receipt 0.9.5 edits. */
typedef enum {
	BBM_PHASE_PLANNING,  /* counting files and reading receipts before the first copy */
	BBM_PHASE_MOVING,    /* copying files; files_total is known and fixed for the batch */
	BBM_PHASE_DONE,      /* finished cleanly: !stopped, 0 failed/deferred/plan_failed/conflicts, all receipted */
	BBM_PHASE_FAILED,    /* finished with items that failed, deferred, or had unresolved conflicts */
	BBM_PHASE_STOPPED    /* cancelled cleanly during planning or moving; not done */
} bbm_phase;

enum { BBM_TITLE_CAP = 64, BBM_KIND_CAP = 32 };

typedef struct {
	bbm_phase phase;
	unsigned files_done;    /* receipted + verified copied files; always <= files_total */
	unsigned files_total;   /* total files across the whole batch (fixed once leaving PLANNING) */
	unsigned failed_files;  /* files whose move deferred or failed and stayed in place */
	unsigned failed_games;  /* games or families that failed planning/moving and stayed in place */
	unsigned conflicts;     /* both-sides-diverged files preserved under Backups/.../conflicts/ */
	char title[BBM_TITLE_CAP]; /* active game display title (or "Drawings" / "Settings") */
	char kind[BBM_KIND_CAP];   /* active file kind ("battery save", "state", "memory card", ...) */
} bbm_progress;

enum { BBM_PROGRESS_WORDS = (sizeof(bbm_progress) + sizeof(uint32_t) - 1) / sizeof(uint32_t) };

typedef struct {
	unsigned seq;              /* even = consistent snapshot, odd = writer publishing words */
	unsigned item_base;        /* worker-only: files_done before the active item started */
	unsigned item_limit;       /* worker-only: planned file cap for the active item */
	unsigned item_copied;      /* worker-only: files copied so far inside the active item */
	bbm_progress shadow;       /* worker-only staging copy; reader never reads shadow */
	uint32_t words[BBM_PROGRESS_WORDS]; /* published strictly via atomic word loads/stores */
} bbm_progress_store;

/* Initialize once BEFORE making store visible to a polling UI thread. */
void bbm_progress_init(bbm_progress_store *store);
/* Atomically publish a snapshot from the worker thread (monotonic seq). */
void bbm_progress_write(bbm_progress_store *store, const bbm_progress *snap);
/* Bounded lock-free try-read for the UI thread (zero SD access, never spins, race-free). Returns true and fills *out
 * on a consistent snapshot; returns false (leaving *out untouched) if the worker is mid-update so the UI keeps its
 * previous snapshot. Safe on single-core cooperative threads (Old 3DS) and multi-core readers. */
bool bbm_progress_read(const bbm_progress_store *store, bbm_progress *out);

/* Cheap per-system legacy inventory check (zero ROM reads/hashes, zero writes): lists saves/<id>, states/<id>,
 * games/<id>, cheats/<id> (plus per-game keys in config/ when check_config is true). Returns BBP_LEGACY_CLEAR when
 * no old-layout files exist at all, BBP_LEGACY_PRESENT when at least one exists, or BBP_LEGACY_UNREADABLE on error. */
bbp_legacy_result bbm_system_has_legacy(const char *system_id, bool check_config);

/* Count files and kinds for one game or global family without copying (zero writes, zero SD mutation):
 * when a valid moved.id receipt exists, trusts the receipt (out->files == out->receipted and per-kind counts from it);
 * otherwise counts existing old files (out->receipted == 0). bbm_plan_route / bbm_plan_key_family mirror
 * bbp_route_game_folder / bbp_route_key_family (checking check_legacy and owner->move_ok) so the planned total matches
 * exactly what move_path() will move. False if unreadable or deferred. */
bool bbm_plan_route(const bbp_folder_owner *owner, bbp_legacy_result (*check_legacy)(void *), void *legacy_context,
	bb_move_plan *out);
bool bbm_plan_key_family(const bbp_folder_owner *owner, const bbp_game *game, const char *legacy_key,
	bb_move_plan *out);
bool bbm_plan_game(const bbp_folder_owner *owner, const bbm_game *game, unsigned *planned, unsigned *receipted);
bool bbm_plan_family_info(const bbm_family *family, bb_move_plan *out);
bool bbm_plan_family(const bbm_family *family, unsigned *planned, unsigned *receipted);
bb_plan_kind bbm_file_kind(const char *rel);
const char *bbm_kind_label(bb_plan_kind kind);
const char *bbm_file_kind_label(const char *rel);

typedef struct {
	unsigned count;
	/* Plan item `index` without copying: write its display title, total files to move, and files already receipted.
	 * Return true with *planned == 0 when verified nothing to move; return false when planning failed/deferred. */
	bool (*plan)(unsigned index, char *title, size_t title_cap, unsigned *planned, unsigned *receipted, void *context);
	/* Run the real move/resync for item `index` (e.g. adapter move_path or family move); carry() updates `store` per file. */
	bbm_one (*move)(unsigned index, void *context);
	bool (*cancel)(void *context); /* NULL, or true to stop cleanly before the next item (checked in planning AND moving) */
	void *context;
} bbm_plan_batch;

bbm_totals bbm_move_all_planned(bbm_progress_store *store, const bbm_plan_batch *batch);

/* Single Setup worker entry point: moves Drawings + Settings (when include_families is true) and all deduplicated
 * game owners in one live-progress pass, with honest counts and clean cancellation. */
typedef struct {
	const char *title;    /* display title shown on the held Setup screen */
	const char *path;     /* ROM path passed to plan/move */
	const char *owner_id; /* optional deduplication key (e.g. verified owner digest/key; NULL = path) */
	bool (*plan)(const char *path, bb_move_plan *out, void *ctx);
	bbm_one (*move)(const char *path, void *ctx);
	void *ctx;
} bbm_setup_item;

typedef struct {
	bool include_families; /* true: include Drawings and Settings families before games */
	const bbm_setup_item *items;
	unsigned count;
	bool (*cancel)(void *ctx);
	void *cancel_ctx;
} bbm_setup_batch;

bbm_totals bbm_setup_run(bbm_progress_store *store, const bbm_setup_batch *batch);
#endif
#endif
