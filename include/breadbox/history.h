// Save backups:
// a ring of the last HIST_RING
// automatic saves per game, so a misclick (Start game at "Continue?", a
// wrong Load, saving over or deleting a slot, Reset) never destroys
// progress, plus copies of each memory card (the card when a session
// started, the first card of each day, a pinned copy before the game
// formats or empties it).
//
// <root>/<group>/<seq>-<kind>-<time><ext>   e.g. backups/Crash Bandicoot/00000012-start-1792345678.sta
// plus <entry>.thm for a state's thumbnail. <time> is when that version was
// written (seconds, the 3DS clock): the SD card's file times can't be read
// on the 3DS, so the name carries it. <group> is the game's save name,
// or a shared card file's name. Entries are self-describing (one file each,
// put in place by one rename or a crash-safe write). ".start-over" records
// an interrupted group archive. Staged names retain that identity if the
// record is lost. States and cards carry their own checksums.
#ifndef HISTORY_H
#define HISTORY_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

typedef enum {
	// states: the ring
	HIST_TIMER,        // an older Continue auto-save taken while playing
	HIST_EXIT,         // an older Continue auto-save taken on leaving (exit, HOME, sleep)
	HIST_LOAD,         // the game before a state was loaded
	HIST_SAVE,         // a slot's old save, before it was saved over
	HIST_RESET,        // the game before Restart game
	HIST_START,        // the Continue point when the player chose Start game
	HIST_DELETE,       // a slot the player deleted
	HIST_RESTORE,      // the game before an Undo / a restore from the ring
	// memory cards
	HIST_CARD_SESSION, // the card when the game started (newest only)
	HIST_CARD_DAY,     // the first card of a day (HIST_CARD_DAYS days)
	HIST_CARD_PIN,     // before the game formatted / emptied it, or before a put-back
	HIST_PAUSE, HIST_HOME, HIST_SLEEP,
 HIST_KINDS
} hist_kind_t;

#define HIST_RING 10              // each of automatic, postcard safety and battery copies per game
static inline bool hist_auto(hist_kind_t k) { return k==HIST_TIMER || k==HIST_EXIT || (k>=HIST_PAUSE && k<=HIST_SLEEP); }
#define HIST_CARD_DAYS 7
#define HIST_CARD_PINS 10         // per card file
#ifndef HIST_BUDGET
#define HIST_BUDGET (300u << 20)  // ring entries and live Quick files together, bytes
#endif
#define HIST_IDLE_DAYS 30         // over the budget: games not played for this long ...
#define HIST_IDLE_KEEP 2          // ... keep only their newest few first

typedef struct {
	unsigned seq;
	hist_kind_t kind;
	char ext[16];             // ".sta", ".st3", ".srm", ".mcd"...
	time_t when;              // when that version was written (from the name)
	long size;
	bool thumb;               // <path>.thm exists
	char path[320];           // <root>/<game>/<seq>-<kind>-<time><ext>
	bool archive_held;        // excluded from retention while Start over is incomplete
} hist_entry_t;

static inline bool hist_is_card(hist_kind_t k) { return k >= HIST_CARD_SESSION && k <= HIST_CARD_PIN; }

// Where the backups live (default PSX3D_DIR "/backups"; tests set another)
void history_set_root(const char *root);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
// Redirect one active legacy group name to its routed Saves/Backups/ group
// without modifying pinned callers. Pass NULL, NULL to clear.
void history_set_alias(const char *from, const char *to);
#endif
// Optional cooperative budget for an exclusive background history operation.
// NULL clears it; false cancels further retention mutations.
void history_set_checkpoint(bool (*fn)(void *),void *ctx);
// Enable only while the frontend exclusively owns the backup tree.
void history_session_begin(bool enable,const char *group);
// Invalidate the cached global budget bound after an external write to Backups/.
void history_budget_invalidate(void);
// Same persistence/retention, no log calls; requires exclusive history ownership.
bool history_add_quiet(const char *,hist_kind_t,const char *,const void *,size_t);
// Move an existing file (and its thumbnail thm, may be NULL) into the
// backups as the group's newest entry, written at when (0: now). Never
// copies. False: the archive could not be verified. A failed rollback can
// leave a recoverable file at the logged backup name. *out: a verified entry.
bool history_adopt(const char *group, hist_kind_t kind, const char *ext, const char *file, const char *thm,
	time_t when, hist_entry_t *out);
// The same, retention sparing one entry: a restore moves another entry out of the ring after this one joins it, and
// that entry (path) must not be the one a full ring drops. The argument belongs to this one call; nothing is kept.
bool history_adopt_sparing(const char *group, hist_kind_t kind, const char *ext, const char *file, const char *thm,
	time_t when, hist_entry_t *out, const char *spare);
typedef struct {
 const char *path, *thumbnail;
 hist_kind_t kind;
 time_t saved;
} hist_copy;

// A partial Start over is held even after restart and protects its archived
// copies from retention until the remaining moves and all destinations verify.
bool history_archive_pending(const char *group);
bool history_archive_protects(const char *group, const hist_entry_t *entry);
bool history_can_swap(const char *path, const char *group, const hist_entry_t *entry, unsigned *present);
// Move the backup, temporary and current copies oldest first. Retry resumes
// the same archive. The caller keeps the Continue write hold on failure.
bool history_adopt_copies(const char *group,const char *ext,const hist_copy *copies,unsigned count,hist_entry_t *newest);
// The file name the next entry gets (the folder is created); write it
// crash-safe (safe_write), then call history_added().
bool history_next(const char *group, hist_kind_t kind, const char *ext, time_t when, char *path, size_t len);
void history_added(const char *group, const char *path);
// Take back a file that was written for history_added and never added (its thumbnail too)
void history_discard(const char *path);
// The same, sparing one entry from this addition's retention (the ring trim and the budget; its bytes stay counted).
void history_added_sparing(const char *group, const char *path, const char *spare);
// Write data as a new entry (crash-safe, no thumbnail)
bool history_add(const char *group, hist_kind_t kind, const char *ext, const void *data, size_t size);
// Exclusive launch. Publish the session and the first image of the day.
void history_card_start(const char *group, const char *ext, const void *data, size_t size);
// The group's entries, newest first (at most max); returns -1 on an incomplete scan.
// cards: true for memory card copies, false for the ring.
bool history_last_save(const char *group,const char *ext,hist_entry_t *out);
int history_list(const char *group, bool cards, hist_entry_t *out, int max);
// One card's copies only (its ext), filtered before the max: in a game folder both cards share one group, and the
// other card's newer copies must not fill the list.
#include "bb_progress_build.h"
#if BB_PS1_FOLDERS
int history_list_card(const char *group, const char *ext, hist_entry_t *out, int max);
#define HISTORY_LIST_CARD(group, ext, out, max) history_list_card(group, ext, out, max)
#else
#define HISTORY_LIST_CARD(group, ext, out, max) history_list(group, true, out, max)
#endif
/* Game saves, newest first. Preserves kind and filename time, including migrated .sav overwrites. */
int history_game_saves(const char *group,const char *ext,hist_entry_t *out,int max);
typedef bool (*hist_probe)(hist_entry_t *,bool previous,bool verify);
const char *history_ring_tag(hist_kind_t k);
const char *history_card_kind(hist_kind_t k);
/* Keep the original time for archive identity and restore checks. An unset clock
 * can predate even the first build (October 14, 2026). Show that as unknown. */
static inline uint32_t history_display_time(uint32_t saved) { return saved >= 1791936000u ? saved : 0; }
void history_age_text(char *out,size_t len,uint32_t saved);
void history_ring_why(char *out,size_t len,const hist_entry_t *e);

bool history_keep_current(const char *group,const char *path,const char *ext,
 time_t when,const char *spare,hist_kind_t kind);
/* The picture reader is valid only during this synchronous picker call. */
typedef bool (*hist_preview)(const hist_entry_t *,uint16_t *);
typedef int (*hist_picker)(const hist_entry_t *,int,hist_preview);
bool history_picture(const hist_entry_t *entry,uint16_t *out);
// Number of probeable points, or -1 when history is unavailable.
int history_older(const char *group,const char *current,hist_entry_t *out,int limit,hist_probe probe);
bool history_choose(const char *group,const char *path,const char *ext,hist_probe probe,hist_picker pick,hist_entry_t *out);
bool bb_save_older(hist_picker pick);
int bb_older_pick(const hist_entry_t *points,int count,hist_preview picture);
// Put an entry back as <file> (its thumbnail as <file>.thm): a rename
bool history_take(const hist_entry_t *e, const char *file);
const char *history_kind_name(hist_kind_t kind);
// "now" for the names and limits (tests set history_fake_now; 0: the clock)
extern time_t history_fake_now;
time_t history_now(void);
#endif
