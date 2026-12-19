#ifndef BB_POSTCARD_FILES_H
#define BB_POSTCARD_FILES_H

#include "history.h"
#include "safefile.h"
#include <stdint.h>

/* Archive the same copy the loader would use. Inspect every candidate before
 * deleting, including copies shadowed by a good primary. */
typedef enum {
	POSTCARD_KEPT, POSTCARD_MISSING, POSTCARD_READ_FAILED, POSTCARD_ARCHIVE_FAILED,
	POSTCARD_REMOVE_FAILED, POSTCARD_OCCUPIED, POSTCARD_STALE
} postcard_result;

typedef struct {
	postcard_result result;
	unsigned removed, failed;  // attempted slot moves, first three indexed by safe_source_t
	unsigned staged, restored, retained; // journal stages and their outcomes
	hist_entry_t entry;
} postcard_change;

typedef struct {
	time_t (*saved)(const char *);
	/* Optional tag check for formats whose pictures and dates identify their
	 * state. A different or malformed companion returns SAFE_NAME_ABSENT. */
	safe_name_t (*sidecar_matches)(const void *state, const char *suffix, FILE *sidecar, time_t *saved);
	/* Optional copy-identity check on the exact candidate chosen before archiving,
	 * preserving or deleting. source_path is NULL when the slot is absent; data is
	 * NULL when the copy was not held in memory (streamed or unverified). */
	bool (*matches)(const char *source_path, const void *data, size_t size,
		safe_source_t selected, unsigned present, const void *expected);
} postcard_metadata;

bool postcard_scan_shared_slots(const char *state_base, uint32_t *present, uint32_t *recovery);
bool postcard_present(const char *path);
uint32_t postcard_slots_present(const char *base,bool (*exists)(unsigned));
bool postcard_archive_continue(const char *path,const char *key,const char *magic,
 uint32_t (*saved)(const char *,const char *),hist_kind_t (*prior)(const char *,time_t *),hist_kind_t kind,
 const safe_format_t *keep_live,const postcard_metadata *meta);
bool postcard_preserve_unverified(const char *path, const safe_format_t *, const char *group, const char *ext);
postcard_result postcard_preserve_expected(const char *path, const safe_format_t *, const char *group,
	const char *ext, const postcard_metadata *, const void *expected);
postcard_change postcard_archive(const char *path, const safe_format_t *fmt, const char *group,
	const char *ext, hist_kind_t kind, const postcard_metadata *, bool remove_slot);
postcard_change postcard_archive_expected(const char *path, const safe_format_t *fmt, const char *group,
	const char *ext, hist_kind_t kind, const postcard_metadata *, bool remove_slot, const void *expected);
bool postcard_last_deleted(const char *group, const char *base, const char *slot_prefix, hist_entry_t *out, unsigned *slot);
postcard_result postcard_restore(const char *path, const hist_entry_t *entry);
bool postcard_recover_toss_tree(const char *states_root);
bool postcard_recover_toss_folder(const char *game_folder);
bool postcard_has_pending_toss(const char *game_folder);
bool postcard_recover_toss_saves(const char *saves_root);

#endif
