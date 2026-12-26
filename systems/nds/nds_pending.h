/* Durable sidecar persistence for post-restore Nintendo DS branch saves (<battery>.pending)
 * and automatic BreadBox Save History archiving on second restore or resolution. GPL-2.0-or-later. */
#ifndef BB_NDS_PENDING_H
#define BB_NDS_PENDING_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "nds_core.h"

typedef struct {
	char     pending_path[528];
	char     hist_group[160];
	uint32_t flushed_gen;
	bool     has_disk_file;
	bool     last_flush_failed;
	void   (*before_history)(void); /* optional barrier before touching shared history */
} bb_nds_pending_store;

typedef bool (*bb_nds_confirm_fn)(void *ctx, const char *title, const char *body, const char *accept_label);

typedef enum {
	BB_NDS_EXIT_PROCEED = 0, /* safe to exit (no pending, resolved, or explicitly discarded) */
	BB_NDS_EXIT_RETRY   = 1, /* write failed and player chose to keep playing / retry */
} bb_nds_exit_result;

void bb_nds_pending_init(bb_nds_pending_store *st, bb_nds *nds,
                         const char *battery_path, const char *hist_group,
                         void (*before_history)(void));
bool bb_nds_adopt_existing_battery(bb_nds *nds, const char *battery_path);
bool bb_nds_pending_probe_size(const bb_nds_pending_store *st, size_t *out_size);
bool bb_nds_pending_flush(bb_nds_pending_store *st, bb_nds *nds);
bool bb_nds_pending_promote(bb_nds_pending_store *st, bb_nds *nds, bool (*flush_committed)(void));
bool bb_nds_pending_archive_and_clear(bb_nds_pending_store *st, bb_nds *nds);
bool bb_nds_pending_load_startup(bb_nds_pending_store *st, size_t size, void **out_buf);
bool bb_nds_pending_resolve_startup(bb_nds_pending_store *st, bb_nds *nds,
                                    const void *disk_buf, size_t size, bool use_pending,
                                    bool (*flush_committed)(void));
bool bb_nds_sync_battery_size(bb_nds *nds, size_t *known_bytes, bool *failed,
                              bool (*resize_fn)(void), bool (*queue_fn)(void),
                              void (*invalidate_fn)(void), void (*notice_fn)(const char *));
bool bb_nds_handle_save_mismatch(bb_nds *nds, void (*invalidate_fn)(void),
                                 void (*notice_fn)(const char *), char *error, size_t cap);
void bb_nds_check_save_failed(bool (*save_failed_fn)(void), bool *noticed_failed,
                              void (*notice_fn)(const char *));
bool bb_nds_finish_session(bool live_ok, bool save_resize_failed, bool execution_ok,
                           bool saved_ok, char *error, size_t cap);
bb_nds_exit_result bb_nds_pending_exit_step(bb_nds_pending_store *st, bb_nds *nds,
                                            bb_nds_confirm_fn confirm, void *confirm_ctx,
                                            bool (*flush_committed)(void),
                                            bool (*is_alive)(void));

#endif
