/* Cold discovery and exclusive publication. The output is copied to the
 * caller's buffer. No worker object or callback survives the request. */
#ifndef BB_PROGRESS_OWNER_H
#define BB_PROGRESS_OWNER_H
#include "bb_paths.h"
#include "bb_gen.h"

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
bool bbp_game_folder_path(char *out, size_t cap, const char *system_folder,
	const char *title, const char *tag);

typedef enum {
	BBP_FOLDER_UNREADABLE, /* a directory or owner could not be verified, or two owners matched */
	BBP_FOLDER_ABSENT,
	BBP_FOLDER_FOUND
} bbp_folder_result;
typedef enum {
	BBP_OWNER_UNREADABLE, /* a damaged owner record or read failure */
	BBP_OWNER_OTHER,
	BBP_OWNER_MATCH,
	BBP_OWNER_MISSING
} bbp_owner_result;


typedef enum {
	BBP_LEGACY_UNREADABLE,
	BBP_LEGACY_CLEAR,
	BBP_LEGACY_PRESENT
} bbp_legacy_result;
/* List the old path-service folders once for all generated IDs of this game.
 * Include the sampled/profile key, any previous save keys and backup groups.
 * The adapter also checks human-derived loose names and any system-specific
 * import sources before claiming a new folder. */
bbp_legacy_result bbp_legacy_progress(const bbp_game *games, size_t count);
bbp_legacy_result bbp_legacy_saves(const bbp_game *games, size_t count);   /* the same without settings and button mappings */
typedef struct {
	const bbp_game *games;
	size_t count;
	const char *const *unresolved_prefixes, *const *record_names;
	bool profile, history;
} bbp_legacy_names;
/* Match a primary, recovery companion, or unresolved legacy owner. GBA uses
 * this with the entries already retained in its per-launch inventory. */
bool bbp_legacy_name_matches(const char *name, const bbp_legacy_names *names);
/* Adapters that already own an inventory of the other legacy folders can
 * also pass unresolved group prefixes that could belong to the same owner. */
bbp_legacy_result bbp_legacy_backups(const bbp_game *games, size_t count, const char *const *unresolved_prefixes);

struct bbm_game;
typedef enum { BBP_ROUTE_BLOCKED, BBP_ROUTE_LEGACY, BBP_ROUTE_NEW } bbp_route_result;
typedef struct bbp_folder_owner {
	const char *system_folder, *title, *tag;
	const void *owner_record;
	size_t owner_bytes;
	bbp_owner_result (*verify)(const char *, void *);
	void *context;
	/* Optional: puts the game's existing progress into the private stage before it is published
	 * (bb_move.c). False leaves nothing behind. */
	bool (*fill)(const char *stage, void *context);
	void *fill_context;
	bool fill_reports_files;   /* fill writes only through the mover's verified writers (bbg_source.reports_files) */
	/* Optional: the adapter has settled its own import and the old files of this identity are the whole
	 * progress. A serialized launch (create) then moves them into the new folder (bb_move.h). */
	const struct bbm_game *move;
	/* Optional: asked with the route's legacy context before a move; false leaves the game on the old route (another old
	 * family belongs to it that the move does not carry). NULL: move. */
	bool (*move_ok)(void *context);
	/* Optional: the old files' claim for this game (a key shared by several cartridges: NES), made durable inside the
	 * first move's build, before its commit. False: no move. Called with the route's legacy context. */
	bool (*claim)(void *context);
	/* Optional: set by the legacy check when the old files belong to another game (claimed by it): the fresh folder
	 * this game starts with says so once (BBM_NOTICE_OLD_SAVE_TAKEN). */
	const bool *old_save_taken;
	uint32_t lease;   /* set by the route for its own calls (the game's reservation); 0 elsewhere */
	bool batch;       /* a batch move (first-start setup), not a launch: it never ends or keeps the session's reservation */
	/* A verified, moved folder plays whatever the old side shows: an old side the
	 * adapter cannot prove its own is not compared, the preview never vetoes on the old side, and a deferred old side
	 * with nothing answered plays Current. false: the old side can hold the game (the first move's rules). */
	bool settled_plays;
	/* Optional: the live folder this launch's preview found and settled moments ago. Looked at first (its owner record
	 * read, its generation and pending work found finished) so the confirm does not search the system folder again;
	 * anything else there falls back to the search. In a first-publication request this points to the tagged name
	 * the route found empty, and the publisher must verify it again before using it. */
	const char *known_live;
	/* Optional first-launch publisher for a verified empty owner. Returns 1 on success, 0 on I/O failure,
	 * -1 when the player left the wait. It must finish using this request before returning. */
	int (*launch_publish)(char *out, size_t cap, const struct bbp_folder_owner *owner);
	/* Once published this owner's folder is authoritative, even if released files later change. */
	bool folder_authoritative;
	bool keeps_flat;   /* This adapter supports playing older saves indefinitely outside a folder. */
	bool peek_only;    /* A card lookup may inspect, never recover, a pending folder. */
	/* Optional: adapter's full legacy check for on-demand folder creation / move in Save Slots. */
	bbp_legacy_result (*legacy_check)(void *context);
	void *legacy_context;
} bbp_folder_owner;
/* Publish a new owner folder for a game whose files the caller has already settled (route CLEAR), or whose
 * files spec->fill copies in. Only the serialized launch may call it. */
bool bbp_publish_game_folder(char *out, size_t cap, const bbp_folder_owner *spec);
bool bbp_owner_save_name(const bbp_folder_owner *owner, char out[BBG_SAVE_NAME]);
void bbp_session_saves_done(void);
bool bbp_route_declined(void);       /* the last launch route ended by the player's Back: quit quietly, no error */   /* the session's saves are written: its reservation ends (any thread) */   /* the name a first publication records */
/* An owner settled before another caller acts on it (GBA revision adoption): the launch's classification under the
 * owner's lease, recovery included. 1 settled (out = its folder; *moved: it has a receipt), 0 none, -1 held, busy,
 * another game's, or unknown. */
int bbp_settle_owner(const bbp_folder_owner *owner, char *out, size_t cap, bool *moved);
/* 1 verified (including a fresh game), 0 absent, -1 held. */
int bbp_slot_receipt_state(const char *folder);
/* The routed folder's receipt is still its first move's (written by that move's transaction, gone after any Keep,
 * Use older or repair): what a system adapter may finish of that move in the released layout (NES's claim). */
bool bbp_first_move_complete(const char *folder);
/* Another owner's folder under this tag took files from the released layout: 1, none 0, unknown -1. */
int bbp_tag_moved_by_other(const char *system_folder, const char *tag,
	bbp_owner_result (*verify)(const char *, void *), void *context);
/* The launched game's reservation is given back once its saves are drained (after bb_session_end). */
void bbp_session_end(void);
bool bbp_route_menu_held(bool clear);   /* the last batch route yielded to another owner or a menu */
void bbp_route_batch_generation(unsigned generation);   /* the menu generation the batch's wait ended on */
void bbm_batch_cache_forget(void);      /* the owner's listings are read again (a menu changed files the journal did not) */
uint32_t bbp_session_lease(void);   /* the launch session's reservation (0: none) */
/* The batch planner's view of an owner, the same classification as a launch (from the batch's cached listings):
 * 1 counted (receipts = the folder whose receipt counts; *pending: a move not installed yet or pending receipt or
 * Toss work, so the batch still runs it), 0 absent (plan the old files), -1 held, another game's, or unknown. */
int bbp_count_owner(const bbp_folder_owner *owner, char receipts[384], bool *pending);
/* Earlier saves from the game's options (before play): 1 restored, 0 nothing chosen, -1 busy or not done. */
int bbp_earlier_saves(const bbp_folder_owner *owner);
/* Cartridge adapters supply their own record bytes. The common format is a
 * 32-byte identity and its CRC, with an optional eight-byte format marker. */
enum { BBP_OWNER_ID_BYTES = 32, BBP_OWNER_MARKER_BYTES = 8 };
typedef struct {
	const void *record;
	unsigned marker_bytes;
} bbp_cartridge_owner;
bbp_owner_result bbp_verify_cartridge_owner(const char *path, void *context);
bbp_route_result bbp_route_key_family(char *out, size_t cap, const bbp_folder_owner *owner,
	const bbp_game *game, const char *legacy_key, bool create);
/* Save Slots outside launches (the Save Slots screen and Earlier saves settle the owner): the app registers the slot
 * engine's recover, which finishes an interrupted slot operation of a folder the slot engine manages (only it may
 * open one). A launch never calls it: its pre-launch look (BB_SLOT_PLAY) is read only. Not registered: a
 * slot-managed folder is not opened (held, never guessed). `game` (bbp_slot_game) is the folder's slot descriptor. */
typedef struct {
	bbg_result (*recover)(const bbg_game *owner, const bbp_game *game);
} bbp_slot_ops;
void bbp_set_slot_ops(const bbp_slot_ops *ops);
bool bbp_bind_launch_slot(const bbp_folder_owner *owner, const char *folder, uint32_t lease);   /* bb_slot_launch.c */
#ifndef BB_RESIDENT_MODULE_BUILD   /* the app's route: absent from host builds that do not test it */
bool bbp_bind_launch_slot(const bbp_folder_owner *owner, const char *folder, uint32_t lease) __attribute__((weak));
#define bind_launch_slot(owner, folder, lease) (!bbp_bind_launch_slot || bbp_bind_launch_slot(owner, folder, lease))
#endif
/* The registered engine's recover (bb_slot_launch.c, in the folder module): BBG_BUSY when none is registered. */
bbg_result bbp_slot_recover(const bbg_game *managed, const bbp_game *game);
/* The one descriptor of a game's playthroughs (`folder`'s): what every slot operation, its recovery after a power cut
 * and the running game name the per-playthrough files and backup rings with. It is the move's destination (bb_move's
 * backup group): the system's own id and key, and the verified owner's history key. False: the owner has no mover. */
bool bbp_slot_game(const bbp_folder_owner *owner, const char *folder, bbp_game *out);
/* One launch's request (start_game, menu thread), from bbp_launch_begin to bbp_launch_end (every exit of the launch).
 * Its slot: 1..3 (the card's), 0 (the Active slot), or BBP_LAUNCH_SHOWN | n (Home's Continue: the Active slot, which
 * Home showed as n). A launch writes nothing of the slots: the pre-launch asks the slot engine once, read only
 * (BB_SLOT_PLAY on the menu thread, while the overlay still loads), and hands the answer to bbp_launch_verified:
 * 0, the launch goes on (the route binds that slot under the session's reservation); BBG_CHANGED, Home showed
 * another slot (nothing starts, Home looks again); else why nothing starts. A slot-managed folder is never
 * launched unverified (never as an implicit Slot 1). Nothing of the request outlives the launch. */
#define BBP_LAUNCH_SHOWN 0x10u
#define BBP_LAUNCH_CARD 0x20u   /* the game card's start: a slot action left pending is finished first */
void bbp_launch_begin(unsigned slot);
bool bbp_launch_armed(void);   /* a launch's request is open (the folder module) */
bool bbp_launch_skips_look(const bbp_folder_owner *owner);   /* a launch of a game without a slot folder */
int bbp_launch_verified(const char *folder, int result, unsigned number, uint32_t generation);
/* While on (an adapter whose owner is known only after loading, looking at each owner a file can be): each look's
 * answer is kept by its owner's folder and the launch goes on; the route binds only the folder the confirmed owner
 * reaches, refusing it when its own look refused. */
void bbp_launch_candidates(bool on);
/* While on, an owner route's job (bbp_visit_owner) runs for every bbp_earlier_saves call, not only the first: the
 * adapter visits each owner a file can be. True: a job is pending (a launch's look), so there is something to visit. */
bool bbp_owner_job_each(bool on);
/* Clear the request and return the ownership warning if this launch found one. */
const char *bbp_launch_end(void);
/* Read the warning before clearing the request (PlayStation's in-launch card). */
const char *bbp_launch_owner_warning(void);
/* The Save Slots screen uses each adapter's own owner route: shell_op is the system's earlier_saves operation, which
 * builds the same owner spec its launch uses. For this one call bbp_earlier_saves runs job on the settled folder,
 * under the game's reservation (held for the whole job), instead of the Earlier saves list. -1: busy or not found. */
typedef int (*bbp_owner_job)(const bbg_game *owner, const bbp_game *game, void *context);   /* bbp_slot_game */
/* A read-only visit skips recovery, dialogs and all writes. */
int bbp_visit_owner(int (*shell_op)(const char *path), const char *path, bbp_owner_job job, void *context, bool read_only);
enum { BBP_VISIT_OPEN = 0, BBP_VISIT_CREATE = 1u, BBP_VISIT_MOVE_FLAT = 2u };
int bbp_visit_owner_ex(int (*shell_op)(const char *path), const char *path, bbp_owner_job job, void *context,
	bool read_only, unsigned mode);

/* Select one route. Only the serialized launch may pass create=true. The
 * adapter supplies the legacy proof, including its import sources. Read-only
 * lookups can return the original route when the owner directory is absent. */
bbp_route_result bbp_route_game_folder(char *out, size_t cap, const bbp_folder_owner *owner,
	bbp_legacy_result (*check_legacy)(void *), void *legacy_context, bool create);
/* Worker-only scope (home_continue_worker.c): recover a pending Toss in the last-played game's folder under its
 * lease during Home's background Continue probe; never affects other threads or peek_only calls. */
void bbp_continue_toss_recover(bool on);

/* Batch-scoped directory listing cache (refcounted across plan_scope and bbm_move_all_planned):
 * lists each directory once per batch, answers absent/present in RAM with zero trial opens,
 * and invokes registered adapter cleanup callbacks when the outermost scope closes. */
void bbm_batch_cache_begin(void);
void bbm_batch_cache_end(void);
bool bbm_batch_cache_active(void);
void bbm_batch_register_cleanup(void (*fn)(void));
/* Returns 1 if present in cached dir (fills is_dir/size if non-NULL; size==UINT64_MAX if size unknown), 0 if provably absent, -1 if cache inactive/unreadable. */
int bbm_cache_lookup(const char *dir, const char *name, bool *is_dir, uint64_t *size);
int bbm_cache_path_lookup(const char *path, bool *is_dir, uint64_t *size);
/* Returns 1 if dir is cached as existing, 0 if cached as absent (ENOENT), -1 if cache inactive/unreadable. */
int bbm_cache_dir_exists(const char *dir);
void bbm_cache_note_added(const char *dir, const char *name, bool is_dir, uint64_t size);
void bbm_cache_note_made(const char *path);   /* a folder made outside the journal: the batch cache follows it */
bool bbm_cache_visit(const char *dir, bool (*cb)(const char *name, bool is_dir, uint64_t size, void *ctx), void *ctx);
#endif
#ifndef bind_launch_slot   /* no Save Slots on the launch route: Slot 1 as before */
#define bind_launch_slot(owner, folder, lease) true
#endif
#endif
