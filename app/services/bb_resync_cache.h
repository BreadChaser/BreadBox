/* Content-sampled resync fast-path cache (.bb-resync.id) for already-moved PlayStation games. */
#ifndef BB_RESYNC_CACHE_H
#define BB_RESYNC_CACHE_H
#include "bb_move_internal.h"
#include <sys/stat.h>

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS

#define BBM_RESYNC_CACHE ".bb-resync.id"
enum {
	BBM_FAST_MIN_SKIP_BYTES = 262144,   /* only PS1 save-state payloads > 256 KiB may take the sampled shortcut */
	BBM_SAMPLE_BLOCKS = 16,             /* first 4 KiB, last 4 KiB, and 14 evenly spaced 4 KiB interior blocks */
	BBM_SAMPLE_BYTES = 4096,
	BBM_RESYNC_CACHE_MAX = 65536,
	BBM_RESYNC_CACHE_MAX_ENTRIES = 128
};

typedef struct {
	unsigned files, skipped;
	uint64_t bytes;
} bb_resync_stats;

#if defined(BB_DEV_RESYNC_LOG) && BB_DEV_RESYNC_LOG
uint32_t bb_resync_ms_now(void);
void bb_resync_log(const char *tag, uint32_t bytes, uint32_t t0, const char *detail);
#define BB_RESYNC_T0(name) uint32_t name = bb_resync_ms_now()
#define BB_RESYNC_LOG(tag, bytes, t0, detail) bb_resync_log(tag, bytes, t0, detail)
#else
#define BB_RESYNC_T0(name) ((void)0)
#define BB_RESYNC_LOG(tag, bytes, t0, detail) ((void)0)
#endif

/* True iff `rel` is a PlayStation save-state payload (Continue/Postcard .state or its .bak) strictly above 256 KiB. */
bool bb_resync_is_state_payload(const char *rel, uint64_t size);

/* Strict SD write stamp for skippable state payloads (0 when disabled, non-state, <=256 KiB, or no strict stamp). */
uint64_t bb_resync_pre_stamp(bool enabled, const char *path, const char *rel, const struct stat *st);

/* Stream-accumulate the 16 x 4 KiB sampled content fingerprint during a sequential read (zero extra SD reads). */
void bb_resync_sample_step(bb_resync_sampler *s, uint32_t pos, const unsigned char *buf, size_t n);

/* Verify .bb-resync.id against `rd` and `items`. Non-states and <=256 KiB files are ALWAYS fully hashed via
 * bbm_fingerprint(); >256 KiB PS1 save-state payloads must match path, size, strict SD stamp (non-zero and
 * <= cache write stamp), AND a fresh 16 x 4 KiB unbuffered sample fingerprint. Any mismatch or error -> false. */
bool bb_resync_cache_verify(const char *folder, const bbm_receipt_data *rd,
	const old_item *items, unsigned item_count, bb_resync_stats *out);

/* Write .bb-resync.id after a verified full-hash pass. When `rd` is NULL, reloads the verified receipt from
 * `folder`. Publishes only if a fresh post-hash strict SD stamp equals the pre-hash strict stamp on every state. */
bool bb_resync_cache_save(const char *folder, const bbm_receipt_data *rd, const old_item *items, unsigned item_count);

void bb_resync_note_sample(old_item *items, unsigned count, uint64_t pre, const bb_resync_sampler *s);
bool bb_resync_collect_one(bool fast, bool cache_on, const char *from, const char *rel, const struct stat *info,
	uint64_t *stamp, uint32_t *crc, uint64_t *fnv, uint64_t *pre, bb_resync_sampler *sam);
bool bb_resync_run_fast(const char *folder, const bbm_receipt_data *rd, bool (*walk_fn)(void *), void *ctx,
	bool use_prescan, old_item **items, unsigned *count, unsigned *cap, const bool *deferred);

#endif
#endif
