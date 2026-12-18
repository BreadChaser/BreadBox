/* Internal helpers shared by the folder mover and owner routes. */
#ifndef BB_MOVE_INTERNAL_H
#define BB_MOVE_INTERNAL_H
#include "bb_move.h"
#include "bb_progress_files.h"
#include "safefile.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS

void bbm_refresh_config_dir(void);

/* Build the transaction address for a caller that already has the owner record and save name. */
bool bbm_gen_game_address(bbg_game *g, const char *folder, const char *owner_tag, const char *group);

enum {
	BBM_NOTE_MIN = 12288,
	BBM_FAMILY_NOTE_MIN = 65536,
	BBM_RECEIPT_MAX = 1024 * 1024,
	BBM_NAME_MAX = 128,
	BBM_OLD_MAX = SAFE_PATH_CAP   /* every old path the mover can carry */
};

typedef struct {
	char *data;
	size_t len, cap;
} bbm_buf;

/* One old file as a walk saw it: path, name in the game folder, size, SD time, and (when copied) its checksums. */
typedef struct {
	char src[SAFE_PATH_CAP];
	char rel[BBM_NAME_MAX];
	uint64_t size, stamp, fnv, pre_strict, sfnv;
	uint32_t crc, scrc;
	time_t mtime;
	bool has_sample;
} old_item;
bool bbm_item_add(old_item **v, unsigned *n, unsigned *cap, const char *src, const char *rel, uint64_t size,
	uint64_t stamp, uint32_t crc, uint64_t fnv, time_t mtime);
/* Right before a first receipt (a game's or a family's) is committed: a fresh inventory of the old files, read from the
 * card and never from the batch cache, must be file for file what the measure counted and the copy carried (a primary
 * and its .bak are two files), with the copy's sizes and SD times. False, with a log line naming the file, otherwise:
 * the move stops before anything is published and is tried again later. */
bool bbm_fresh_old_files_same(const bbm_game *game, const bbm_family *family, const old_item *measured, unsigned nm,
	const old_item *carried, unsigned nc);

bool bbm_buf_reserve(bbm_buf *b, size_t extra);
bool bbm_buf_add(bbm_buf *b, const void *src, size_t len);
bool bbm_buf_printf(bbm_buf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void bbm_buf_free(bbm_buf *b);

typedef struct {
	uint64_t size, stamp, fnv;
	uint32_t crc;
	char old[BBM_OLD_MAX], rel[BBM_NAME_MAX];
	bool seen, kept_only;
} bbm_record;

typedef struct {
	char owner_tag[64];
	bbm_record *records;
	unsigned record_count, record_cap;
	bbm_buf ring;
	bool first_move;     /* "M first": written by the first move only; any later receipt (Keep, Use older, repair) has none */
} bbm_receipt_data;

void bbm_receipt_free(bbm_receipt_data *rd);
bool bbm_receipt_add_record(bbm_receipt_data *rd, const bbm_record *rec);


/* Chunked, cancellable hashing / copy / stage write helpers. */
typedef struct { uint32_t size, crc; uint64_t fnv; unsigned idx; } bb_resync_sampler;
FILE *bbm_open_read_unbuf(const char *path);
uint64_t bbm_fnv1a64_step(uint64_t h, const unsigned char *buf, size_t n);
bool bbm_fingerprint(const char *path, uint64_t size, uint32_t *crc, uint64_t *fnv);
bool bbm_fingerprint_sample(const char *path, uint64_t size, uint32_t *crc, uint64_t *fnv, bb_resync_sampler *sam);
bool bbm_copy_and_verify(const char *src, const char *dst, uint64_t size, uint32_t *crc, uint64_t *fnv);
bool bbm_copy_and_verify_sample(const char *src, const char *dst, uint64_t size, uint32_t *crc, uint64_t *fnv,
	bb_resync_sampler *sam);
bbg_game bbm_slot_managed(const bbg_game *g);
bool bbm_seed_progress(const bbm_seed *seed, const bbp_game *target);
bool bbm_write_battery_seal_stage(const char *dst_bat, uint64_t sz, uint32_t crc, uint64_t fnv);
bool bbm_seal_backup_only(const char *stage, const char *to_bak, uint64_t size, uint32_t crc, uint64_t fnv);
bool bbm_write_stage_verified(const char *path, const void *data, size_t size);
/* A verified, complete snapshot of the legacy app config for transactional replacement. */
char *bbm_config_snapshot(const char *path, uint64_t size, uint32_t crc, uint64_t fnv);
char *bbm_slurp_bounded(const char *path, size_t max_bytes, size_t *len_out, bool *absent_out);
int bbm_join_path(char *out, size_t cap, const char *dir, const char *name);
bool bbm_make_parents(const char *path);

/* Owner tags. */
bool bbm_game_owner_tag_mem(const void *bytes, size_t len, char out[64]);
bool bbm_carry_receipt(const bbg_game *g, const void *in, size_t len, void **out, size_t *out_len);   /* bb_gen.h carry_receipt */
bool bbm_game_owner_tag(const char *folder, char out[64]);
bool bbm_family_owner_tag(const char *dest, char out[64]);

/* Full safefile recovery namespace (.tmp, .rep, .bad, .bad2..bad99, candidate combinations). */
bool bbm_is_recovery_suffix(const char *suf);
/* bb_move_tx.c: false when an old file of a cartridge game is neither carried nor left on purpose (bbm_game.left_behind). */
bool bbm_old_files_accounted(const bbm_game *game);
/* Returns 1 if any recovery name exists beside `path`, 0 if absent, -1 if unreadable. */
int bbm_has_recovery_for(const char *path, bool use_cache);

/* Battery seal helpers. */
bool bbm_battery_seal_path(const char *battery_path, char out[SAFE_PATH_CAP]);
void bbm_battery_seal_fill(bbp_battery_seal *s, uint64_t psize, uint32_t pcrc, uint64_t pfnv,
	uint64_t nsize, uint32_t ncrc, uint64_t nfnv);
/* Returns 1 if valid (or no seal exists and require_seal==false), 0 if corrupt/mismatch, -1 if unreadable. */
int bbm_battery_seal_check(const char *battery_path, uint64_t size, uint32_t crc, uint64_t fnv,
	bool *had_seal_out);

/* Receipt verification & atomic write (validates ALL candidates .new/.bak/.tmp before selection). */
bool bbm_load_verified_receipt(const char *folder, bool is_family, bbm_receipt_data *rd,
	bb_move_plan *plan, bool *from_fallback);
int bbm_receipt_state_load(const char *folder, bbm_receipt_data *rd, bool *from_fallback);
typedef struct {
	bool ok, has_ring, has_slot_layout, has_pending, has_slot1, has_other_slot;
} bbm_folder_probe;
bool bbm_probe_folder(const bbg_game *game, const char *folder, bbm_folder_probe *out);
bbg_result bbm_recover_pending_probe(const bbg_game *game, const char *folder, const char *group, bbm_folder_probe *out);
bbm_sync bbm_resync_ex_pre(const char *folder, const bbm_game *game, const bbm_job *job, bbm_question *ask,
	bbm_receipt_data *pre_rd, bool pre_from_fallback, bool pre_no_pending);
bbm_sync bbm_resync_bounded_pre(const char *folder, const bbm_game *game, const bbm_resync_policy *policy,
	const bbm_job *job, bool *lease_handed, bbm_question *ask, bbm_receipt_data *pre_rd, bool pre_from_fallback,
	bool pre_no_pending);
const char *bbm_kind_ext(const char *path);
/* Write a staged receipt only once this build's own reader takes its bytes. */
bool bbm_receipt_bytes_ok(const bbm_buf *note, const char *owner_tag);
bool bbm_write_receipt_checked(const char *dir, const bbm_buf *note, const char *owner_tag);
bool bbm_finalize_receipt_buf(bbm_buf *note, const bbm_buf *ring, size_t min_padded_size);
/* Slot 1/Cheats on.ini made from a RetroArch .cht file (NULL buffer: nothing to make; false: unreadable) */
bool bbm_build_slot1_cheats_on(const char *cht_path, char **out_buf, size_t *out_len);
#endif
#endif
