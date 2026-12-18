// Crash-safe saving: a file is written to <name>.tmp first and only then put
// in place, so a power cut, flat battery or crash during the write never
// leaves a cut-off memory card or state. rename() on the 3DS would delete an
// existing file first, so the old version is renamed away before.
//
// Memory cards, states and their thumbnails keep the previous good version as
// <name>.bak; loading falls back to it (then to a complete <name>.tmp) when
// <name> is missing or damaged. A damaged <name> is never deleted: it is kept
// as <name>.bad (.bad2 ... when taken) when it has to make room.
#ifndef SAFEFILE_H
#define SAFEFILE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <time.h>

typedef enum { SAFE_NONE, SAFE_CURRENT, SAFE_BACKUP, SAFE_TEMP } safe_source_t;

// What a good copy of a binary file is: exactly size bytes whose first head
// bytes pass valid() (NULL: any content) and, if given, whose whole content
// passes deep() (memory card checksums). A copy that passes valid() but not
// deep() is "weak": it is loaded only when no good copy exists, it never
// takes the place of a good backup, and it is kept as <name>.bad instead.
typedef struct {
	size_t size;
	size_t head;
	bool (*valid)(const void *head);
	bool (*deep)(const void *data, size_t size);
	// the backup about to be replaced (a version two saves old): keep it
	// somewhere else (history.c renames it away). NULL permits disposal. If a
	// hook leaves a Continue backup in place, publish via verified .tmp.
	void (*retire)(const char *bak, void *ctx);
	union {
		void *ctx;         // context when retire is set
		size_t legacy_size; // optional smaller version for reads and rotation when retire is NULL
	};
} safe_format_t;

// One name on the SD card. Only "no such file" (ENOENT) proves ABSENT; any
// other metadata, open, read or close error is UNREADABLE: the file may be
// there and good, so nothing may take its place or start without it.
typedef enum { SAFE_NAME_ABSENT, SAFE_NAME_PRESENT, SAFE_NAME_UNREADABLE } safe_name_t;
safe_name_t safe_name(const char *path, long *size);
/* Read exactly one candidate into caller-owned storage. A short or growing
 * record is unreadable. Only ENOENT on open proves this name absent. */
safe_name_t safe_read_exact(const char *path, void *data, size_t size);
/* Read up to size in bounded chunks, reporting progress to tracked writers. */
size_t safe_read_chunks(FILE *file, void *data, size_t size);

#define SAFE_PATH_CAP 528
/* A Continue publication gap has no current file. Its completed .tmp
 * precedes .bak, including after a history move refused rotation. */
static inline safe_source_t safe_order(safe_source_t step,bool gap)
{
 if(!gap || step==SAFE_CURRENT)return step;
 return step==SAFE_BACKUP?SAFE_TEMP:SAFE_BACKUP;
}
/* Canonical slot candidates. */
bool safe_candidate_path(char out[SAFE_PATH_CAP], const char *path, safe_source_t source);
safe_name_t safe_candidates(const char *path, unsigned *present);
/* Checks an individual candidate through EOF. The selected copy still needs
 * format validation with safe_load. */
safe_name_t safe_read_candidate(const char *path);
/* Compare existing files exactly, including EOF, without writing either. */
bool safe_compare_files(const char *a, const char *b, size_t size);
/* Copy to a distinct caller-owned private stage, then re-open and compare
 * all bytes and EOF. The caller serializes the source, owns stage cleanup
 * and publishes only after a successful verification. */
bool safe_copy_stage(const char *source, const char *stage, size_t size);
bool safe_verify(const char *path, const void *data, size_t size);
/* As safe_verify, compared in chunks of the caller's scratch buffer (at least
 * 4 KB; NULL compares through a 4 KB stack buffer). Fewer, larger SD reads. */
bool safe_verify_in(const char *path, const void *data, size_t size, void *scratch, size_t cap);
/* Write and check a private staging name before publishing to an empty name.
 * The caller owns the staging name and serializes changes to the destination.
 * The read-back check uses scratch as safe_verify_in does. */
bool safe_publish_new(const char *path, const char *stage, const void *data, size_t size, void *scratch, size_t cap);
/* As safe_publish_new when a complete listing of path's folder, taken by the caller, showed path, path.bak and
 * path.tmp absent: the same write and read-back without re-checking those names, and a rename that refuses (false)
 * when path exists after all. stage: the caller's private name (never one of path's recovery names); it is removed
 * when its write or read-back fails, and left complete when only the rename failed. */
bool safe_publish_fresh(const char *path, const char *stage, const void *data, size_t size, void *scratch, size_t cap);

// What safe_load found. Only SAFE_ABSENT may start an empty save; SAFE_DAMAGED
// may ask the player; SAFE_UNREADABLE and SAFE_NO_MEMORY mean nothing is known.
typedef enum {
	SAFE_LOADED,       // a copy was returned (from, weak)
	SAFE_ABSENT,       // every copy tried answered "no such file"
	SAFE_DAMAGED,      // copies were read and none is usable
	SAFE_UNREADABLE,   // a copy could not be read, and none read is good
	SAFE_NO_MEMORY,    // no memory to read it
} safe_outcome_t;

/* Validate one format with a deep check, using its registered streaming
 * check if no whole buffer fits. No file contents are returned. */
safe_outcome_t safe_check_state_copy(const char *path, const safe_format_t *fmt);

typedef struct {
	safe_outcome_t outcome;
	safe_source_t from;   // where the returned copy came from
	bool rejected;        // a copy was there but damaged or unreadable
	bool weak;            // the returned copy fails deep(): there is no better one
	bool failed;          // outcome is SAFE_UNREADABLE or SAFE_NO_MEMORY (older callers)
	size_t bytes;         // validated copy length when loaded
} safe_info_t;

// Write size = fmt->size bytes. keep_backup: a good current version stays as
// <name>.bak; a damaged one is kept as <name>.bad instead.
bool safe_write(const char *path, const safe_format_t *fmt, const void *data, bool keep_backup);
/* Overwrite an optional, CRC-checked metadata sidecar (.time, .thm) directly
 * without temporary/backup rotation. A power cut leaves a short or mismatched
 * file that every reader ignores; the save state itself is untouched. */
bool safe_write_sidecar(const char *path, const void *data, size_t size);
/* The exit watchdog measures the workers it drains. Each worker brackets
 * a job. The counter measures I/O and job completion without implying durability.
 * Report bytes transferred or one unit for a completed directory operation. */
typedef enum { SAFE_WRITER_LATER, SAFE_WRITER_BATTERY, SAFE_WRITER_POSTCARD, SAFE_WRITERS } safe_writer_role;
void safe_track_job(safe_writer_role role, bool running);
void safe_worker_note(size_t amount);
unsigned safe_worker_progress(void);

/* Call before the first write and free the result only after fclose.
 * NULL means the stream retains the ordinary stdio buffering. */
void *safe_output_buffer(FILE *file, unsigned long long bytes);

// Text files: fprintf into the returned <name>.tmp, then safe_finish() puts it
// in place (ok = false or a write error throws it away). No .bak is kept.
FILE *safe_begin(const char *path);
bool safe_finish(FILE *f, const char *path, bool ok);
// Before reading a text file: bring back <name> if a replace was interrupted.
void safe_recover(const char *path);

// The best good copy, in a new buffer of fmt->size bytes (NULL: none). The
// returned copy may be shorter when fmt->legacy_size is set. Tries
// <name>, then <name>.bak, then <name>.tmp (the first weak copy if none is
// good), minus the sources in skip (bits
// 1 << SAFE_CURRENT etc., for copies the caller could not use). A copy that
// could not be read is passed over only for a good copy after it; a weak copy
// is never chosen over one that could not be read. Nothing on the SD card
// changes. info->outcome says why nothing came back.
void *safe_load(const char *path, const safe_format_t *fmt, unsigned skip, safe_info_t *info);
/* A launch-scoped shortcut for initial progress reads. The callback proves
 * that all recovery names are absent and declines on uncertainty. */
#ifdef __3DS__
void safe_startup_probe(bool (*absent)(const char *));
#endif
void *safe_startup_load(const char *path, const safe_format_t *fmt, safe_info_t *info);
// Whole-file buffers (safe_load's result, a deep check's copy) come from
// alloc while one is set (NULL: malloc). A buffer from safe_load goes back
// through safe_release. The save service sets them around its main-thread
// state operations.
void safe_set_buffers(void *(*alloc)(size_t size), void (*release)(void *data));
void safe_release(void *data);
// For files whose fmt->deep is deep: check(f, size) streams the open file from
// its start when no whole copy fits: 1 it passes deep, 0 it does not, -1 the
// bytes could not be read (an I/O error is never a verdict).
typedef struct {
	bool (*deep)(const void *data, size_t size);
	int (*check)(FILE *f, size_t size);
	/* Format-specific history for writers whose legacy_size occupies ctx. */
	bool (*archive)(const char *backup);
} safe_stream_check;
// checks: a table ended by {NULL, NULL}; NULL: none.
void safe_set_stream_checks(const safe_stream_check *checks);
// After loading from <name>.bak or <name>.tmp (from): make <name> a good copy
// again. The source copy is never rewritten or removed first: a .tmp is
// renamed into place, a .bak is copied. A damaged <name> becomes <name>.bad;
// one the SD card cannot read whole stays where it is (false: not repaired).
bool safe_repair(const char *path, const safe_format_t *fmt, const void *data, safe_source_t from);
// A save is there: <name> or its backup, or a good <name>.tmp (a first save
// cut off before it was put in place), or the SD card could not say (only "no
// such file" is no save). *mtime: its time, 0 when unknown.
bool safe_stat(const char *path, const safe_format_t *fmt, time_t *mtime);
// Delete <name>, its backup and any leftover temp file (a .bad stays)
void safe_remove(const char *path);

// A damaged file is set aside: renamed to the first free <file>.bad, .bad2
// ... .bad99; an existing .bad is never removed or written over. true: done,
// or nothing was there. false: it stays (no free name, or the SD card could
// not say whether a name is taken).
bool safe_park(const char *path);
typedef enum { SAFE_TEXT_MISSING, SAFE_TEXT_READY, SAFE_TEXT_PARKED, SAFE_TEXT_UNREADABLE } safe_text_result_t;
/* Check text inputs before opening them; non-files and over-limit files stay as .bad. */
safe_text_result_t safe_text_prepare(const char *path, size_t max_size);
safe_text_result_t safe_text_recover_prepare(const char *path, size_t max_size);
/* fopen(path, "r") for a text file the app reads at launch: a regular file bigger than max_size is never opened
 * (NULL, errno EFBIG); every other case is exactly fopen's. */
FILE *safe_text_open(const char *path, size_t max_size);
/* Start-up, before anything large: newlib keeps the open streams in a table that grows by blocks it never frees.
 * Grown later (more files open at once than ever before, as during a return after a game), its block lands wherever
 * the heap has room then and splits the largest free block through every game after. Opening SAFE_STREAMS_RESERVED
 * in-memory streams at once here makes the table that big at the bottom of the heap; no card access. Returns how
 * many were opened. */
#define SAFE_STREAMS_RESERVED 16
int safe_reserve_streams(void);
// The player chose a good copy (from the backups) for a damaged <name>: the
// damaged .tmp/.bak are set aside, the copy is written as <name>.tmp and read
// back, then the damaged <name> is set aside and the copy put in place. A cut
// at any step leaves the damaged <name> (the question is asked again) or the
// complete copy as <name>.tmp (the next load takes it). false: not in place.
// aside (may be NULL: safe_park) moves <name> away instead, once the copy is
// read back (the save service keeps a smaller save in the backups).
bool safe_restore(const char *path, const safe_format_t *fmt, const void *data,
	bool (*aside)(const char *path, void *ctx), void *ctx);
// The player chose to start empty: <name>.tmp, <name>.bak, then <name> are
// set aside (safe_park). false: something stayed in place.
bool safe_set_aside(const char *path);

#ifdef SAFEFILE_TEST
// host tests: stop a replace after this many steps, as if the power went off
extern int safe_test_crash_after;
#endif

/* Optional serialized writer scheduler; unset between background permits. */
void safe_set_checkpoint(bool (*fn)(void *),void *ctx);
bool safe_checkpoint(void);
/* One read-only inventory on the library worker. Separate from the save
 * writer's checkpoint so either thread can finish without waking the other. */
void safe_set_read_cancel(bool (*fn)(void *),void *ctx);
bool safe_read_cancelled(void *unused);
bool safe_read_bound(void);   /* this thread is the worker running that inventory */
#ifdef __3DS__
void *safe_zip_open(const void *path);
#endif
/* Optional diagnostic observer, bound to the same thread as the checkpoint.
 * Never called on the UI/other writers while an importer stack is suspended. */
void safe_set_io_observer(void (*fn)(const char *,const char *,bool));
void safe_observe_io(const char *,const char *,bool);
/* Test builds with BB_SD_LAG (switch sdlag=MS): one more card request of that length, for bulk reads that do not
 * go through the safe file calls (small covers, logos, kept boxes), so Azahar keeps a console's order. */
#ifdef BB_SD_LAG
void safe_sd_lag(void);
#else
#define safe_sd_lag() ((void)0)
#endif

#endif
