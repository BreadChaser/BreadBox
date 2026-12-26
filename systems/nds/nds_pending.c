/* Durable sidecar persistence for post-restore Nintendo DS branch saves (<battery>.pending)
 * and automatic BreadBox Save History archiving on second restore or resolution. GPL-2.0-or-later. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "history.h"
#include "nds_pending.h"
#include "safefile.h"
#include "ui_words.h"
#include "cold_code.h"

/* This file goes to the layout's gaps (BB_MENU_OBJECT) and its zeroed state, where it is large, to the slot behind the
 * engine image (BB_SESSION_BSS): a Nintendo DS build keeps the shipping layout (docs/dev/loadable-core.md). */
BB_MENU_OBJECT;
BB_MENU_TEXT_STRINGS;


static void remove_pending_files(bb_nds_pending_store *st)
{
	char tmp[544];
	remove(st->pending_path);
	if (snprintf(tmp, sizeof(tmp), "%s.bak", st->pending_path) < (int)sizeof(tmp))
		remove(tmp);
	if (snprintf(tmp, sizeof(tmp), "%s.tmp", st->pending_path) < (int)sizeof(tmp))
		remove(tmp);
	st->has_disk_file = false;
	st->flushed_gen = 0u;
}

static bool on_restore_archive(void *ctx, const void *data, size_t size)
{
	bb_nds_pending_store *st = ctx;
	if (!st || !data || !size) return false;
	if (st->before_history) st->before_history();
	/* Archive the prior post-restore branch save permanently into Save History AND update
	 * the sidecar file. Succeed ONLY if at least one destination persisted the bytes! */
	bool hist_ok = st->hist_group[0] && history_add(st->hist_group, HIST_SAVE, ".sav", data, size);
	safe_format_t fmt = { .size = size };
	bool side_ok = st->pending_path[0] && safe_write(st->pending_path, &fmt, data, true);
	if (side_ok) st->has_disk_file = true;
	st->last_flush_failed = !(hist_ok || side_ok);
	return hist_ok || side_ok;
}

void bb_nds_pending_init(bb_nds_pending_store *st, bb_nds *nds,
                         const char *battery_path, const char *hist_group,
                         void (*before_history)(void))
{
	memset(st, 0, sizeof(*st));
	if (battery_path && battery_path[0])
		snprintf(st->pending_path, sizeof(st->pending_path), "%s.pending", battery_path);
	if (hist_group && hist_group[0])
		snprintf(st->hist_group, sizeof(st->hist_group), "%s", hist_group);
	st->before_history = before_history;
	if (nds)
		bb_nds_backup_set_archive_cb(nds, on_restore_archive, st);
}

static bool probe_any_save_file(const char *path, size_t *out_size, bool *out_native)
{
	if (!path || !path[0]) return false;
	bool saw_any = false;
	for (safe_source_t s = SAFE_CURRENT; s <= SAFE_TEMP; s++) {
		char cand[SAFE_PATH_CAP];
		long sz = 0;
		if (!safe_candidate_path(cand, path, s)) continue;
		if (safe_name(cand, &sz) == SAFE_NAME_PRESENT) {
			saw_any = true;
			if (sz > 0 && bb_nds_battery_native_size((size_t)sz)) {
				if (out_size) *out_size = (size_t)sz;
				if (out_native) *out_native = true;
				return true;
			}
		}
	}
	if (out_native) *out_native = false;
	return saw_any;
}

bool bb_nds_adopt_existing_battery(bb_nds *nds, const char *battery_path)
{
	if (!nds || !battery_path || !battery_path[0]) return false;
	size_t sz = 0;
	bool native = false;
	if (!probe_any_save_file(battery_path, &sz, &native))
		return true; /* absent: keep deferred size until the game writes */
	if (native)
		return bb_nds_backup_adopt_size(nds, sz);
	/* Non-native / damaged file on disk: commit size so bb_save_begin validates & asks. */
	bb_nds_backup_commit_size(nds);
	return true;
}

bool bb_nds_pending_probe_size(const bb_nds_pending_store *st, size_t *out_size)
{
	bool native = false;
	return st && probe_any_save_file(st->pending_path, out_size, &native) && native;
}

bool bb_nds_pending_flush(bb_nds_pending_store *st, bb_nds *nds)
{
	if (!st || !nds || !st->pending_path[0]) return false;
	void *pdata = NULL;
	size_t psize = 0;
	if (!bb_nds_backup_pending_data(nds, &pdata, &psize)) return true;
	uint32_t gen = bb_nds_backup_pending_generation(nds);
	if (st->has_disk_file && gen == st->flushed_gen) return true;
	safe_format_t fmt = { .size = psize };
	if (!safe_write(st->pending_path, &fmt, pdata, true)) {
		st->last_flush_failed = true;
		return false;
	}
	st->flushed_gen = gen;
	st->has_disk_file = true;
	st->last_flush_failed = false;
	return true;
}

bool bb_nds_pending_promote(bb_nds_pending_store *st, bb_nds *nds, bool (*flush_committed)(void))
{
	if (!st || !nds || !flush_committed) return false;
	/* Require durable sidecar BEFORE mutating committed data so a dual-write failure
	 * never silently overwrites committed RAM or discards the in-memory pending copy. */
	if (!bb_nds_pending_flush(st, nds))
		return false;
	void *pdata = NULL, *cdata = NULL;
	size_t psize = 0, csize = 0;
	if (!bb_nds_backup_pending_data(nds, &pdata, &psize)
	    || !bb_nds_battery_data(nds, &cdata, &csize) || psize != csize)
		return false;
	uint8_t *old_copy = malloc(csize);
	if (!old_copy) return false;
	memcpy(old_copy, cdata, csize);
	/* Stage pending bytes into committed RAM WITHOUT freeing b->pending yet; flush to
	 * card first and delete/clear pending ONLY after the new main save is durable. */
	memcpy(cdata, pdata, psize);
	bool ok = flush_committed();
	if (ok) {
		(void)bb_nds_backup_commit_pending(nds);
		remove_pending_files(st);
		st->last_flush_failed = false;
	} else {
		memcpy(cdata, old_copy, csize);
		st->last_flush_failed = true;
	}
	free(old_copy);
	return ok;
}

bool bb_nds_pending_archive_and_clear(bb_nds_pending_store *st, bb_nds *nds)
{
	if (!st || !nds) return false;
	void *pdata = NULL;
	size_t psize = 0;
	if (bb_nds_backup_pending_data(nds, &pdata, &psize)) {
		if (st->before_history) st->before_history();
		if (!st->hist_group[0] || !history_add(st->hist_group, HIST_SAVE, ".sav", pdata, psize)) {
			st->last_flush_failed = true;
			return false; /* keep pending in RAM & sidecar if archiving failed */
		}
	}
	bb_nds_backup_discard_pending(nds);
	remove_pending_files(st);
	st->last_flush_failed = false;
	return true;
}

bool bb_nds_pending_load_startup(bb_nds_pending_store *st, size_t size, void **out_buf)
{
	if (!st || !out_buf || !size || !st->pending_path[0]) return false;
	*out_buf = NULL;
	safe_format_t fmt = { .size = size };
	safe_info_t info;
	void *buf = safe_load(st->pending_path, &fmt, 0, &info);
	if (!buf) return false;
	st->has_disk_file = true;
	*out_buf = buf;
	return true;
}

bool bb_nds_pending_resolve_startup(bb_nds_pending_store *st, bb_nds *nds,
                                    const void *disk_buf, size_t size, bool use_pending,
                                    bool (*flush_committed)(void))
{
	if (!st || !nds || !disk_buf || !size) return false;
	if (use_pending) {
		/* NEVER delete <save>.pending without a flush callback proving the main save
		 * reached the SD card (through the shared save service and journal). */
		if (!flush_committed) {
			st->last_flush_failed = true;
			return false;
		}
		void *old_ptr = NULL;
		size_t old_sz = 0;
		bool had_old = bb_nds_battery_data(nds, &old_ptr, &old_sz) && old_sz > 0u;
		uint8_t *old_copy = had_old ? malloc(old_sz) : NULL;
		if (had_old && !old_copy) {
			st->last_flush_failed = true;
			return false;
		}
		if (had_old) memcpy(old_copy, old_ptr, old_sz);
		if (!bb_nds_backup_replace_committed(nds, disk_buf, size)) {
			free(old_copy);
			return false;
		}
		bool ok = flush_committed();
		if (ok) {
			remove_pending_files(st);
			st->last_flush_failed = false;
		} else {
			if (had_old) (void)bb_nds_backup_replace_committed(nds, old_copy, old_sz);
			else (void)bb_nds_backup_set_type(nds, BB_NDS_BACKUP_NONE);
			st->last_flush_failed = true;
		}
		free(old_copy);
		return ok;
	}
	if (st->before_history) st->before_history();
	if (!st->hist_group[0] || !history_add(st->hist_group, HIST_SAVE, ".sav", disk_buf, size))
		return false;
	remove_pending_files(st);
	return true;
}

bool bb_nds_sync_battery_size(bb_nds *nds, size_t *known_bytes, bool *failed,
                              bool (*resize_fn)(void), bool (*queue_fn)(void),
                              void (*invalidate_fn)(void), void (*notice_fn)(const char *))
{
	if (!nds || !known_bytes || !failed || !resize_fn) return false;
	if (*failed) return false;
	void *bp = NULL;
	size_t cur = 0;
	if (!bb_nds_battery_data(nds, &bp, &cur)) cur = 0;
	if (cur == *known_bytes) return true;
	if (resize_fn()) {
		*known_bytes = cur;
		if (cur > 0u && bb_nds_battery_generation(nds) > 0u && queue_fn)
			(void)queue_fn();
		return true;
	}
	*failed = true;
	if (notice_fn) notice_fn("Could not save. Check the SD card before quitting.");
	if (invalidate_fn) invalidate_fn();
	return false;
}

void bb_nds_check_save_failed(bool (*save_failed_fn)(void), bool *noticed_failed,
                              void (*notice_fn)(const char *))
{
	if (!save_failed_fn || !noticed_failed) return;
	if (save_failed_fn()) {
		if (!*noticed_failed) {
			*noticed_failed = true;
			if (notice_fn) notice_fn("Could not save. Check the SD card before quitting.");
		}
	} else {
		*noticed_failed = false;
	}
}

bool bb_nds_handle_save_mismatch(bb_nds *nds, void (*invalidate_fn)(void),
                                 void (*notice_fn)(const char *), char *error, size_t cap)
{
	if (!nds || !bb_nds_backup_save_mismatch(nds)) return false;
	if (invalidate_fn) invalidate_fn();
	if (notice_fn) notice_fn(UI_SAVE_DAMAGED_KEEP);
	if (error && cap)
		snprintf(error, cap, "%s", UI_SAVE_DAMAGED_KEEP);
	return true;
}

bool bb_nds_finish_session(bool live_ok, bool save_resize_failed, bool execution_ok,
                           bool saved_ok, char *error, size_t cap)
{
	if (!live_ok) return false;
	if (!saved_ok) {
		if (error && cap) {
			snprintf(error, cap, "%s",
			         (execution_ok || save_resize_failed)
			             ? UI_SAVE_RETRY_FROM_COLLECTION
			             : UI_POSTCARD_LOAD_RESTART);
		}
		return false;
	}
	return true;
}

bb_nds_exit_result bb_nds_pending_exit_step(bb_nds_pending_store *st, bb_nds *nds,
                                            bb_nds_confirm_fn confirm, void *confirm_ctx,
                                            bool (*flush_committed)(void),
                                            bool (*is_alive)(void))
{
	if (!st || !nds || !bb_nds_backup_has_pending(nds)) return BB_NDS_EXIT_PROCEED;
	/* Try to persist the sidecar first so HOME exit / power loss keeps it if possible. */
	bool side_ok = bb_nds_pending_flush(st, nds);
	if (is_alive && !is_alive()) return BB_NDS_EXIT_PROCEED;
	if (!confirm) return side_ok ? BB_NDS_EXIT_PROCEED : BB_NDS_EXIT_RETRY;

	for (;;) {
		bool replace = confirm(confirm_ctx, "Replace newer save?",
		                       "The game saved after a rewind or postcard. Replace your newer save? The other copy stays in Save History.",
		                       "Replace save");
		if (is_alive && !is_alive()) return BB_NDS_EXIT_PROCEED;

		bool ok = replace ? bb_nds_pending_promote(st, nds, flush_committed)
		                  : bb_nds_pending_archive_and_clear(st, nds);
		if (ok) return BB_NDS_EXIT_PROCEED;

		/* Both destinations failed: NEVER drop pending progress silently! Keep it in memory,
		 * tell the player, offer Retry / Keep playing, and exit ONLY on explicit discard! */
		bool keep_playing = confirm(confirm_ctx, "Could not save rewind progress",
		                            "Both save destinations rejected writes. Your progress is still in memory. Keep playing to retry, or discard it?",
		                            "Keep playing");
		if (is_alive && !is_alive()) return BB_NDS_EXIT_PROCEED;
		if (keep_playing) return BB_NDS_EXIT_RETRY;

		bool confirm_discard = confirm(confirm_ctx, "Discard rewind progress?",
		                               "Quit without saving the progress made after your rewind or postcard? Your newer committed save stays safe.",
		                               "Discard and quit");
		if (is_alive && !is_alive()) return BB_NDS_EXIT_PROCEED;
		if (confirm_discard) {
			bb_nds_backup_discard_pending(nds);
			return BB_NDS_EXIT_PROCEED;
		}
		/* Player backed out of discarding -> loop back to retry save choice! */
	}
}
