#if defined(BB_RESIDENT_MODULE_BUILD) && defined(__arm__)
#define __3DS__ 1   /* use the card's FAT timestamp through the resident imports */
#endif
/* The global families that move into their own folders (include/breadbox/bb_paths.h, bb_move.h): drawings and
 * settings. Boot reads the receipts; the first-start step (or any worker) runs the move and the resync off the frame
 * loop. Zero static mutable state: every scratch buffer lives on the stack or heap for the call's duration only. */
#pragma GCC optimize("Oz")
#include "bb_paths.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS && !defined(BB_USE_FOLDERS_MODULE)
#include "bb_move_internal.h"
#include "bb_registry.h"
#include "cold_code.h"
#include "safefile.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef __3DS__
#ifndef BB_RESIDENT_MODULE_BUILD
BB_MENU_OBJECT_TEXT_CONST;
#endif
#endif


extern const bb_system_t *const bb_systems[] __attribute__((weak));
extern const unsigned bb_system_count __attribute__((weak));

#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#endif

#include "sd_stamp.h"

enum { PAGES_MAX = 400, PAGE_NAME = 16, SETTINGS_ITEMS_MAX = 5 + BB_MAX_SYSTEMS * 2 };

typedef struct {
	void (*progress)(unsigned done, unsigned total, void *context);
	void *progress_context;
	char (*pages)[PAGE_NAME];
	unsigned count;
} drawings_ctx;

typedef struct {
	char from[SAFE_PATH_CAP];
	char rel[128];
} settings_pair;

typedef struct {
	void (*progress)(unsigned done, unsigned total, void *context);
	void *progress_context;
	settings_pair *items;
	unsigned count;
} settings_ctx;

static bool hex_drawing_name(const char *name, char out[PAGE_NAME])
{
	for (unsigned i = 0; i < 8; i++) {
		char c = name[i];
		if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
			return false;
	}
	if (strcmp(name + 8, ".bbd") && strcmp(name + 8, ".bbd.bak") && strcmp(name + 8, ".bbd.tmp"))
		return false;
	memcpy(out, name, 12);
	out[12] = 0;
	return true;
}

/* Pre-list doodles/ before moving or resyncing: an unreadable directory or overflow fails closed so an empty
 * receipt is never written over a player's drawings. */
static bool list_drawings(char (**out)[PAGE_NAME], unsigned *count)
{
	*out = NULL;
	*count = 0;
	errno = 0;
	DIR *dir = opendir(BBP_DOODLES_DIR);
	if (!dir) return errno == ENOENT;
	char (*pages)[PAGE_NAME] = calloc(PAGES_MAX, PAGE_NAME);
	if (!pages) { closedir(dir); return false; }
	unsigned n = 0;
	bool ok = true;
	for (;;) {
		errno = 0;
		struct dirent *entry = readdir(dir);
		if (!entry) { if (errno) ok = false; break; }
		char base[PAGE_NAME];
		if (!hex_drawing_name(entry->d_name, base)) continue;
		bool seen = false;
		for (unsigned i = 0; i < n; i++)
			if (!strcmp(pages[i], base)) { seen = true; break; }
		if (seen) continue;
		if (n >= PAGES_MAX) { ok = false; break; }
		memcpy(pages[n++], base, sizeof base);
	}
	closedir(dir);
	if (!ok) { free(pages); return false; }
	*out = pages;
	*count = n;
	return true;
}

static bool drawings_item(unsigned index, char *from, size_t from_cap, char *rel, size_t rel_cap, void *context)
{
	const drawings_ctx *ctx = context;
	if (index < ctx->count) {
		snprintf(from, from_cap, BBP_DOODLES_DIR "/%s", ctx->pages[index]);
		snprintf(rel, rel_cap, "%s", ctx->pages[index]);
		return true;
	}
	if (index == ctx->count) {
		snprintf(from, from_cap, "%s", BBP_BOARD_FILE);
		snprintf(rel, rel_cap, "board.dat");
		return true;
	}
	return false;
}

static void drawings_progress(unsigned done, unsigned total, void *context)
{
	const drawings_ctx *ctx = context;
	if (ctx->progress) ctx->progress(done, total, ctx->progress_context);
}

static void system_display_name(char *out, size_t cap, const bb_system_t *s)
{
	const char *name = s->name && s->name[0] ? s->name : s->id;
	size_t len = strlen(name);
	const char *cut = strstr(name, " /");
	if (cut && (size_t)(cut - name) < len) len = (size_t)(cut - name);
	cut = strstr(name, " (");
	if (cut && (size_t)(cut - name) < len) len = (size_t)(cut - name);
	snprintf(out, cap, "%.*s", (int)len, name);
}

static bool add_settings_pair(settings_ctx *ctx, const char *from, const char *rel)
{
	if (ctx->count >= SETTINGS_ITEMS_MAX) return false;
	settings_pair *p = &ctx->items[ctx->count++];
	return snprintf(p->from, sizeof p->from, "%s", from) < (int)sizeof p->from &&
		snprintf(p->rel, sizeof p->rel, "%s", rel) < (int)sizeof p->rel;
}

static bool build_settings_items(settings_ctx *ctx)
{
	ctx->items = calloc(SETTINGS_ITEMS_MAX, sizeof *ctx->items);
	ctx->count = 0;
	if (!ctx->items) return false;
	bool ok = add_settings_pair(ctx, BBP_CONFIG_FILE, "BreadBox.ini") &&
		add_settings_pair(ctx, BBP_UNIFIED_SIDE_MARKER, "touch-side-migrated-v2") &&
		add_settings_pair(ctx, BBP_TOUCH_SIDE_MARKER, "touch-side-migrated-v1") &&
		add_settings_pair(ctx, BBP_TOUCH_INTRO_MARKER, "touch-controls-seen-v2");
	unsigned systems = (&bb_system_count && bb_systems) ? bb_system_count : 0;
	for (unsigned i = 0; ok && i < systems; i++) {
		const bb_system_t *s = bb_systems[i];
		if (!s || !s->id || !s->id[0]) continue;
		char display[64], from[SAFE_PATH_CAP], rel[128];
		system_display_name(display, sizeof display, s);
		if (s->settings_model) {
			if (snprintf(from, sizeof from, BBP_CONFIG_DIR "/%s.ini", s->id) >= (int)sizeof from ||
			    snprintf(rel, sizeof rel, "%s.ini", display) >= (int)sizeof rel ||
			    !add_settings_pair(ctx, from, rel))
				ok = false;
		} else if (s->settings) {
			if (snprintf(from, sizeof from, BBP_CONFIG_DIR "/%s-settings.ini", s->id) >= (int)sizeof from ||
			    snprintf(rel, sizeof rel, "%s.ini", display) >= (int)sizeof rel ||
			    !add_settings_pair(ctx, from, rel))
				ok = false;
		}
		if (ok && s->controls) {
			if (snprintf(from, sizeof from, BBP_CONFIG_DIR "/%s-controls.ini", s->id) >= (int)sizeof from ||
			    snprintf(rel, sizeof rel, "%s Controls.ini", display) >= (int)sizeof rel ||
			    !add_settings_pair(ctx, from, rel))
				ok = false;
		}
	}
	if (!ok) { free(ctx->items); ctx->items = NULL; ctx->count = 0; }
	return ok;
}

static bool settings_item(unsigned index, char *from, size_t from_cap, char *rel, size_t rel_cap, void *context)
{
	const settings_ctx *ctx = context;
	if (index >= ctx->count) return false;
	snprintf(from, from_cap, "%s", ctx->items[index].from);
	snprintf(rel, rel_cap, "%s", ctx->items[index].rel);
	return true;
}

static void settings_progress(unsigned done, unsigned total, void *context)
{
	const settings_ctx *ctx = context;
	if (ctx->progress) ctx->progress(done, total, ctx->progress_context);
}

#define DRAWINGS_GROUP BBP_PROGRESS_BACKUPS_DIR "/drawings"
#define SETTINGS_GROUP BBP_PROGRESS_BACKUPS_DIR "/settings"

static bbm_family settings_family(settings_ctx *ctx)
{
	return (bbm_family){.dest = BBP_SETTINGS_NEW_DIR, .backup_group = SETTINGS_GROUP,
		.item = settings_item, .context = ctx, .progress = settings_progress};
}

/* Reuse the receipt already loaded by the boot recovery. On the 3DS, the
 * stat supplies size and the archive supplies the FAT timestamp. */
static bool flat_config_changed(const bbm_receipt_data *receipt)
{
	struct stat st;
	if (stat(BBP_CONFIG_FILE, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0) return false;
	for (unsigned i = 0; i < receipt->record_count; i++) {
		const bbm_record *r = &receipt->records[i];
		if (strcmp(r->old, BBP_CONFIG_FILE)) continue;
		if ((uint64_t)st.st_size != r->size) return true;
		uint64_t stamp = sd_stamp_strict(BBP_CONFIG_FILE, &st);
		return !stamp || stamp != r->stamp;
	}
	return true;
}

static void resync_boot_settings(const bbm_receipt_data *receipt)
{
	if (!flat_config_changed(receipt)) return;
	settings_ctx ctx = {0};
	if (!build_settings_items(&ctx)) return;
	bbm_family family = settings_family(&ctx);
	(void)bbm_family_resync(&family);
	free(ctx.items);
}

static bool native_families_active(void)
{
	struct stat st;
	return !stat(BBP_NATIVE_FAMILIES_DIR, &st) && S_ISDIR(st.st_mode);
}

static bool receipt_present(const char *dir)
{
	return bbm_family_moved_dir(dir);
}

static bool start_one_family(const char *dir, const char *group, bool *blocked, bbm_receipt_data *receipt)
{
	*blocked = false;
	if (!bbm_family_recover(dir, group)) {
		*blocked = true;
		return false;
	}
	if (bbm_load_verified_receipt(dir, true, receipt, NULL, NULL)) return true;
	if (bbm_dir_is_populated(dir)) *blocked = true;
	return false;
}

void bbp_families_start(void)
{
	if (native_families_active()) {
		bool d_blk = !bbm_family_recover(BBP_DRAWINGS_NEW_DIR, DRAWINGS_GROUP);
		bool s_blk = !bbm_family_recover(BBP_SETTINGS_NEW_DIR, SETTINGS_GROUP);
		bbp_families_set_blocked(d_blk, s_blk);
		bbp_families_use(true, true);
		return;
	}
	bool d_blk = false, s_blk = false;
	bool d_use = start_one_family(BBP_DRAWINGS_NEW_DIR, DRAWINGS_GROUP, &d_blk, NULL);
	bbm_receipt_data receipt = {0};
	bool s_use = start_one_family(BBP_SETTINGS_NEW_DIR, SETTINGS_GROUP, &s_blk, &receipt);
	/* Recovery can finish publishing a snapshot from before the last flat
	 * settings write. Reconcile it before config_load captures Continue. */
	if (s_use) resync_boot_settings(&receipt);
	bbm_receipt_free(&receipt);
	bbp_families_set_blocked(d_blk, s_blk);
	bbp_families_use(d_use, s_use);
}

bool bbp_families_plan_one(bool settings, unsigned *planned, unsigned *receipted)
{
	if (planned) *planned = 0;
	if (receipted) *receipted = 0;
	if (native_families_active()) return true;
	if (!settings) {
		drawings_ctx dctx = {0};
		if (!list_drawings(&dctx.pages, &dctx.count)) return false;
		bbm_family family = {.dest = BBP_DRAWINGS_NEW_DIR,
			.backup_group = DRAWINGS_GROUP,
			.item = drawings_item, .context = &dctx};
		bool ok = bbm_plan_family(&family, planned, receipted);
		free(dctx.pages);
		return ok;
	}
	settings_ctx sctx = {0};
	if (!build_settings_items(&sctx)) return false;
	bbm_family family = settings_family(&sctx);
	/* A settings writer's temporary file is not an interrupted save. */
	bbp_settings_lock(true);
	bool ok = bbm_plan_family(&family, planned, receipted);
	bbp_settings_lock(false);
	free(sctx.items);
	return ok;
}

static bbm_one move_settings(settings_ctx *ctx, bool drawings_ready)
{
	if (!build_settings_items(ctx)) return BBM_ONE_FAILED;
	bbm_family family = settings_family(ctx);
	/* What's new may queue config.ini after the batch waited for settings. Choose the
	 * writer's path either before measurement or after publication, never in between.
	 * A completed write may have rotated .bak since the batch listed the app folder. */
	bbp_settings_lock(true);
	bbm_refresh_config_dir();
	bbm_result moved = bbm_family_move(&family);
	bbm_one result = moved == BBM_DEFERRED ? BBM_ONE_DEFERRED : BBM_ONE_FAILED;
	if (moved == BBM_MOVED || moved == BBM_NOTHING) {
		bbp_families_use(drawings_ready, true);
		result = BBM_ONE_MOVED;
		if (moved == BBM_NOTHING) {
			bbm_sync sync = bbm_family_resync(&family);
			if (sync == BBM_SYNC_CLEAN) result = BBM_ONE_NOTHING;
			else if (sync == BBM_SYNC_DEFERRED) result = BBM_ONE_DEFERRED;
			else if (sync != BBM_SYNC_UPDATED) result = BBM_ONE_FAILED;
		}
	}
	bbp_settings_lock(false);
	free(ctx->items);
	return result;
}

bbm_one bbp_families_move_one(bool settings)
{
	if (native_families_active()) return BBM_ONE_NOTHING;
	bool drawings_ready = receipt_present(BBP_DRAWINGS_NEW_DIR);
	bool settings_ready = receipt_present(BBP_SETTINGS_NEW_DIR);
	if (!settings) {
		drawings_ctx dctx = {0};
		if (!list_drawings(&dctx.pages, &dctx.count)) return BBM_ONE_FAILED;
		bbm_family family = {.dest = BBP_DRAWINGS_NEW_DIR,
			.backup_group = DRAWINGS_GROUP,
			.item = drawings_item, .context = &dctx};
		bbm_result moved = bbm_family_move(&family);
		free(dctx.pages);
		dctx.pages = NULL;
		if (moved == BBM_DEFERRED) return BBM_ONE_DEFERRED;
		if (moved != BBM_MOVED && moved != BBM_NOTHING) return BBM_ONE_FAILED;
		drawings_ready = true;
		bbp_families_use(drawings_ready, settings_ready);
		if (moved == BBM_MOVED) return BBM_ONE_MOVED;
		bbm_sync ds = list_drawings(&dctx.pages, &dctx.count) ? bbm_family_resync(&family) : BBM_SYNC_FAILED;
		free(dctx.pages);
		if (ds == BBM_SYNC_DEFERRED) return BBM_ONE_DEFERRED;
		if (ds != BBM_SYNC_CLEAN && ds != BBM_SYNC_UPDATED) return BBM_ONE_FAILED;
		return ds == BBM_SYNC_UPDATED ? BBM_ONE_MOVED : BBM_ONE_NOTHING;
	}
	settings_ctx sctx = {0};
	return move_settings(&sctx, drawings_ready);
}

bool bbp_families_plan(unsigned *drawings_planned, unsigned *drawings_receipted,
                       unsigned *settings_planned, unsigned *settings_receipted)
{
	bool drawings = bbp_families_plan_one(false, drawings_planned, drawings_receipted);
	return bbp_families_plan_one(true, settings_planned, settings_receipted) && drawings;
}

/* One worker call for the first-start step: moves what is not moved, then brings in what 0.9.5 changed. Returns the number
 * of families that could not be completed (they stay on the old files). */
unsigned bbp_families_move(void (*progress)(unsigned done, unsigned total, void *context), void *context)
{
	if (native_families_active()) return 0;
	unsigned left = 0;
	bool drawings_ready = receipt_present(BBP_DRAWINGS_NEW_DIR);
	bool settings_ready = receipt_present(BBP_SETTINGS_NEW_DIR);

	drawings_ctx dctx = {.progress = progress, .progress_context = context};
	if (!list_drawings(&dctx.pages, &dctx.count)) {
		left++;
	} else {
		bbm_family family = {.dest = BBP_DRAWINGS_NEW_DIR,
			.backup_group = DRAWINGS_GROUP,
			.item = drawings_item, .context = &dctx, .progress = drawings_progress};
		bbm_result moved = bbm_family_move(&family);
		free(dctx.pages);
		dctx.pages = NULL;
		if (moved != BBM_MOVED && moved != BBM_NOTHING) {
			left++;
		} else {
			drawings_ready = true;
			bbp_families_use(drawings_ready, settings_ready);
			if (moved == BBM_NOTHING) {
				bbm_sync ds = list_drawings(&dctx.pages, &dctx.count) ? bbm_family_resync(&family) : BBM_SYNC_FAILED;
				if (ds != BBM_SYNC_CLEAN && ds != BBM_SYNC_UPDATED)
					left++;
				free(dctx.pages);
			}
		}
	}

	settings_ctx sctx = {.progress = progress, .progress_context = context};
	bbm_one result = move_settings(&sctx, drawings_ready);
	if (result != BBM_ONE_MOVED && result != BBM_ONE_NOTHING) left++;
	return left;
}

/* ---- live progress store, batch mover and unified Setup entry point ------------------------------------------ */

static bbm_progress_store *active_progress BB_LATE_BSS;

static void progress_publish(bbm_progress_store *s)
{
	if (s->shadow.files_done > s->shadow.files_total) s->shadow.files_done = s->shadow.files_total;
	uint32_t tmp[BBM_PROGRESS_WORDS];
	memset(tmp, 0, sizeof tmp);
	memcpy(tmp, &s->shadow, sizeof s->shadow);
	unsigned seq = __atomic_load_n(&s->seq, __ATOMIC_RELAXED);
	__atomic_store_n(&s->seq, seq + 1u, __ATOMIC_RELEASE);
	__atomic_thread_fence(__ATOMIC_SEQ_CST);
	for (unsigned i = 0; i < BBM_PROGRESS_WORDS; i++)
		__atomic_store_n(&s->words[i], tmp[i], __ATOMIC_RELAXED);
	__atomic_store_n(&s->seq, seq + 2u, __ATOMIC_RELEASE);
}

void bbm_progress_init(bbm_progress_store *store)
{
	memset(store, 0, sizeof *store);
	store->shadow.phase = BBM_PHASE_PLANNING;
	uint32_t tmp[BBM_PROGRESS_WORDS];
	memset(tmp, 0, sizeof tmp);
	memcpy(tmp, &store->shadow, sizeof store->shadow);
	for (unsigned i = 0; i < BBM_PROGRESS_WORDS; i++)
		__atomic_store_n(&store->words[i], tmp[i], __ATOMIC_RELAXED);
	__atomic_store_n(&store->seq, 0u, __ATOMIC_RELEASE);
}

void bbm_progress_write(bbm_progress_store *store, const bbm_progress *snap)
{
	if (!store || !snap) return;
	store->shadow = *snap;
	progress_publish(store);
}

enum { PROGRESS_READ_TRIES = 4 };

bool bbm_progress_read(const bbm_progress_store *store, bbm_progress *out)
{
	if (!store || !out) return false;
	for (unsigned attempt = 0; attempt < PROGRESS_READ_TRIES; attempt++) {
		unsigned s1 = __atomic_load_n(&store->seq, __ATOMIC_ACQUIRE);
		if (s1 & 1u) continue;
		uint32_t tmp[BBM_PROGRESS_WORDS];
		for (unsigned i = 0; i < BBM_PROGRESS_WORDS; i++)
			tmp[i] = __atomic_load_n(&store->words[i], __ATOMIC_RELAXED);
		__atomic_thread_fence(__ATOMIC_ACQUIRE);
		unsigned s2 = __atomic_load_n(&store->seq, __ATOMIC_RELAXED);
		if (s1 == s2) {
			bbm_progress snap;
			memcpy(&snap, tmp, sizeof snap);
			if (snap.files_done > snap.files_total) snap.files_done = snap.files_total;
			*out = snap;
			return true;
		}
	}
	return false;
}

void bbm_progress_note_file(const char *rel)
{
	bbm_progress_store *s = active_progress;
	if (!s) return;
	snprintf(s->shadow.kind, sizeof s->shadow.kind, "%s", bbm_file_kind_label(rel));
	progress_publish(s);
}

void bbm_progress_step_file(void)
{
	bbm_progress_store *s = active_progress;
	if (!s) return;
	if (s->item_copied < s->item_limit) {
		s->item_copied++;
		unsigned next = s->item_base + s->item_copied;
		if (next > s->shadow.files_total) next = s->shadow.files_total;
		s->shadow.files_done = next;
	}
	progress_publish(s);
}

bbm_totals bbm_move_all(const bbm_batch *batch, unsigned start)
{
	bbm_totals totals = {.next = start};
	char path[SAFE_PATH_CAP];
	for (unsigned i = start; i < batch->count; i++) {
		if (batch->cancel && batch->cancel(batch->context)) {
			totals.stopped = true;
			return totals;
		}
		if (batch->path(i, path, sizeof path, batch->context)) {
			switch (batch->move(path, batch->context)) {
			case BBM_ONE_MOVED: totals.moved++; break;
			case BBM_ONE_NOTHING: totals.nothing++; break;
			case BBM_ONE_DEFERRED: totals.deferred++; break;
			case BBM_ONE_FAILED: totals.failed++; break;
			}
		}
		totals.next = i + 1;
		if (batch->progress) batch->progress(i + 1, batch->count, batch->context);
	}
	return totals;
}

typedef struct {
	unsigned planned, receipted;
	bool active;
	char title[BBM_TITLE_CAP];
} plan_slot;

bbm_totals bbm_move_all_planned(bbm_progress_store *store, const bbm_plan_batch *batch)
{
	bbm_totals totals = {0};
	if (!store || !batch) return totals;
	/* Keep cached directory listings and resolved identities alive across BOTH Phase 1 (planning) and Phase 2 (copy). */
	bbm_batch_cache_begin();
	/* Never call bbm_progress_init/memset on a live store: publish monotonically from shadow. */
	memset(&store->shadow, 0, sizeof store->shadow);
	store->shadow.phase = BBM_PHASE_PLANNING;
	progress_publish(store);

	plan_slot *slots = batch->count ? calloc(batch->count, sizeof *slots) : NULL;
	if (batch->count && !slots) {
		store->shadow.phase = BBM_PHASE_FAILED;
		store->shadow.failed_games = batch->count;
		progress_publish(store);
		totals.failed = batch->count;
		bbm_batch_cache_end();
		return totals;
	}

	/* Phase 1: build the whole-batch file plan before the first copy, checking cancel per item & per chunk. */
	bbm_cancel_guard cg;
	bbm_cancel_push(&cg, batch->cancel, batch->context);
	unsigned total = 0, done = 0;
	for (unsigned i = 0; i < batch->count; i++) {
		if (batch->cancel && batch->cancel(batch->context)) {
			totals.stopped = true;
			break;
		}
		unsigned p = 0, r = 0;
		if (!batch->plan(i, slots[i].title, sizeof slots[i].title, &p, &r, batch->context)) {
			if (batch->cancel && batch->cancel(batch->context)) {
				totals.stopped = true;
				break;
			}
			totals.plan_failed++;
			store->shadow.failed_games++;
			continue;
		}
		if (r > p) r = p;
		slots[i].planned = p;
		slots[i].receipted = r;
		slots[i].active = (p > r);            /* fully receipted (already moved): no copy-phase work */
		total += p;
		done += r;
	}
	if (totals.stopped) {
		bbm_cancel_pop(&cg);
		store->shadow.phase = BBM_PHASE_STOPPED;
		store->shadow.files_total = 0;
		store->shadow.files_done = 0;
		progress_publish(store);
		free(slots);
		bbm_batch_cache_end();
		return totals;
	}
	store->shadow.phase = BBM_PHASE_MOVING;
	store->shadow.files_total = total;
	store->shadow.files_done = done;
	progress_publish(store);

	/* Phase 2: move or resync each planned item, updating title + kind + files_done live per file. */
	for (unsigned i = 0; i < batch->count; i++) {
		if (batch->cancel && batch->cancel(batch->context)) {
			totals.stopped = true;
			break;
		}
		if (!slots[i].active) {                      /* already moved (all receipted): counted, nothing to do */
			if (slots[i].planned) totals.nothing++;
			totals.next = i + 1;
			continue;
		}
		unsigned remaining = slots[i].planned - slots[i].receipted;
		store->item_base = done;
		store->item_limit = remaining;
		store->item_copied = 0;
		snprintf(store->shadow.title, sizeof store->shadow.title, "%s", slots[i].title);
		store->shadow.kind[0] = 0;
		progress_publish(store);

		active_progress = store;
		bbm_one outcome = batch->move(i, batch->context);
		active_progress = NULL;

		if (outcome == BBM_ONE_FAILED && batch->cancel && batch->cancel(batch->context)) {
			totals.stopped = true;
			break;
		}

		switch (outcome) {
		case BBM_ONE_MOVED:
			totals.moved++;
			done += remaining;
			break;
		case BBM_ONE_NOTHING:
			totals.nothing++;
			done += remaining;
			break;
		case BBM_ONE_DEFERRED:
			totals.deferred++;
			store->shadow.failed_files += remaining;
			store->shadow.failed_games++;
			break;
		case BBM_ONE_FAILED:
			totals.failed++;
			store->shadow.failed_files += remaining;
			store->shadow.failed_games++;
			break;
		}
		if (done > total) done = total;
		store->shadow.files_done = done;
		progress_publish(store);
		totals.next = i + 1;
	}

	store->shadow.title[0] = 0;
	store->shadow.kind[0] = 0;
	if (totals.stopped) {
		store->shadow.phase = BBM_PHASE_STOPPED;
	} else if (totals.failed > 0 || totals.deferred > 0 || totals.plan_failed > 0 ||
	           totals.conflicts > 0 || store->shadow.failed_games > 0 ||
	           store->shadow.failed_files > 0 || done != total) {
		store->shadow.phase = BBM_PHASE_FAILED;
	} else {
		store->shadow.phase = BBM_PHASE_DONE;
	}
	progress_publish(store);
	bbm_cancel_pop(&cg);
	free(slots);
	bbm_batch_cache_end();
	return totals;
}

typedef struct {
	const bbm_setup_batch *batch;
	unsigned fam_count;
	unsigned *dedup;
	unsigned dedup_count;
} setup_ctx;

static bool setup_plan_cb(unsigned index, char *title, size_t title_cap, unsigned *planned, unsigned *receipted, void *ctx)
{
	setup_ctx *s = ctx;
	if (index < s->fam_count) {
		bool settings = (index == 1);
		snprintf(title, title_cap, "%s", settings ? "Settings" : "Drawings");
		return bbp_families_plan_one(settings, planned, receipted);
	}
	const bbm_setup_item *it = &s->batch->items[s->dedup[index - s->fam_count]];
	snprintf(title, title_cap, "%s", it->title ? it->title : "");
	if (!it->plan) return false;
	bb_move_plan info = {0};
	if (!it->plan(it->path, &info, it->ctx)) return false;
	*planned = info.files;
	*receipted = info.receipted > info.pending ? info.receipted - info.pending : 0;   /* a committed move not installed
	                                                                                 * yet still runs */
	if (info.pending && *planned <= *receipted) *planned = *receipted + 1;   /* even one of no files: it is work */
	return true;
}

static bbm_one setup_move_cb(unsigned index, void *ctx)
{
	setup_ctx *s = ctx;
	if (index < s->fam_count) {
		bool settings = (index == 1);
		return bbp_families_move_one(settings);
	}
	const bbm_setup_item *it = &s->batch->items[s->dedup[index - s->fam_count]];
	return it->move ? it->move(it->path, it->ctx) : BBM_ONE_FAILED;
}

static bool setup_cancel_cb(void *ctx)
{
	setup_ctx *s = ctx;
	return s->batch->cancel && s->batch->cancel(s->batch->cancel_ctx);
}

bbm_totals bbm_setup_run(bbm_progress_store *store, const bbm_setup_batch *batch)
{
	bbm_totals zero = {0};
	if (!store || !batch) return zero;
	unsigned *dedup = batch->count ? calloc(batch->count, sizeof *dedup) : NULL;
	if (batch->count && !dedup) {
		memset(&store->shadow, 0, sizeof store->shadow);
		store->shadow.phase = BBM_PHASE_FAILED;
		store->shadow.failed_games = batch->count;
		progress_publish(store);
		zero.failed = batch->count;
		return zero;
	}
	unsigned dcount = 0;
	for (unsigned i = 0; i < batch->count; i++) {
		const char *key = batch->items[i].owner_id ? batch->items[i].owner_id : batch->items[i].path;
		bool dup = false;
		if (key && *key) {
			for (unsigned j = 0; j < dcount; j++) {
				const char *prev = batch->items[dedup[j]].owner_id ? batch->items[dedup[j]].owner_id : batch->items[dedup[j]].path;
				if (prev && !strcmp(prev, key)) { dup = true; break; }
			}
		}
		if (!dup) dedup[dcount++] = i;
	}
	setup_ctx sctx = {
		.batch = batch,
		.fam_count = batch->include_families ? 2u : 0u,
		.dedup = dedup,
		.dedup_count = dcount
	};
	bbm_plan_batch pb = {
		.count = sctx.fam_count + dcount,
		.plan = setup_plan_cb,
		.move = setup_move_cb,
		.cancel = batch->cancel ? setup_cancel_cb : NULL,
		.context = &sctx
	};
	bbm_totals out = bbm_move_all_planned(store, &pb);
	free(dedup);
	return out;
}

#endif
