#if defined(BB_RESIDENT_MODULE_BUILD) && defined(__arm__)
#define __3DS__ 1
#endif
/* Move an existing game's progress into its own folder (include/breadbox/bb_move.h).
 *
 * The folder is one generation (bb_gen.h): the first move builds it beside its place and installs it whole. After
 * that the old location is never merged file by file: when its complete inventory differs from the receipt (a file
 * changed, added, removed, or all of them gone) the player is asked once. "Use the older copy" builds a new
 * generation from the old files (which stay) and moves the current one whole into Backups; "Keep this one" only
 * records the old files in the receipt. Every replacement goes through bb_gen.c's swap or single-file replace. */
#pragma GCC optimize("Oz")
#include "bb_timing.h"
#include "app_log.h"
#include "bb_move_internal.h"
#include "cold_code.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS && !defined(BB_USE_FOLDERS_MODULE)
#include "bb_gen.h"
#include "bb_gen_internal.h"
#include "bb_owner_readers.h"
#include "bbfs.h"
#include "bb_slots.h"
#include "bb_state_disk.h"
#include "bb_system.h"
#include "history.h"
#include "safefile.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>
#ifdef __3DS__
#include <3ds.h>
#ifndef BB_RESIDENT_MODULE_BUILD
BB_MENU_OBJECT_TEXT_CONST;
#endif
#else
#include <sys/statvfs.h>
#endif

#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#endif

#include "sd_stamp.h"
#include "bb_resync_cache.h"

enum { MODE_MEASURE, MODE_COPY, MODE_COLLECT, MODE_FAST_COLLECT, MODE_FAMILY_CHECK };

typedef struct {
	const bbm_game *game;
	const bbm_family *family;
	const char *stage;
	int mode;
	uint64_t bytes;
	unsigned files, done;
	bool deferred, no_space, changed;
	bool listed;          /* a comparison walk reading each old folder once (its listing answers "absent") */
	bool use_prescan;     /* reuse launch's fresh legacy scan (zero duplicate flat-dir sweeps) */
	unsigned item_idx;    /* current walk_items index for item_scanned() */
	bool primary_here, bak_here;   /* the last carry() found its file / its .bak */
	bbm_ring_rename rename;        /* the ring source being walked */
	char group[300];
	char owner_tag[64];
	bbm_receipt_data rd;
	bbm_buf note;
	old_item *items, *measured;   /* what the copy carried; what the measure counted (bbm_fresh_old_files_same) */
	unsigned item_count, item_cap, measured_count, measured_cap;
	const void *owner_rec;
	size_t owner_rec_bytes;
	bb_move_plan *plan;
	bbg_dir dir;          /* the folder files are replaced in (resync, family check), opened for its owner */
	/* the in-game save's name in the folder walked into, and the one a new generation of this game records (the same:
	 * the folder's recorded name) */
	char save_name[BBG_SAVE_NAME], next_name[BBG_SAVE_NAME];
	const bbp_folder_owner *spec;  /* the first move's: its claim on the old files is made before the commit */
	void *legacy_context;
} walk_t;

static bool aside_dir(char *out, size_t cap, const char *group);
static bbm_legacy_choice_fn legacy_choice_handler BB_LATE_BSS;
static void *legacy_choice_ctx BB_LATE_BSS;


_Static_assert(sizeof ((bbm_question *)0)->folder == SAFE_PATH_CAP, "bbm_question.folder holds a save path");

void bbm_set_legacy_choice_handler(bbm_legacy_choice_fn fn, void *ctx) { legacy_choice_handler = fn; legacy_choice_ctx = ctx; }

void bbm_progress_note_file(const char *rel) __attribute__((weak));
void bbm_progress_step_file(void) __attribute__((weak));
static void progress_note_file(const char *rel) { if (bbm_progress_note_file) bbm_progress_note_file(rel); }
static void progress_step_file(void) { if (bbm_progress_step_file) bbm_progress_step_file(); }

static bool has_suffix(const char *s, const char *suf)
{
	size_t sl = strlen(s), fl = strlen(suf);
	return sl >= fl && !strcmp(s + sl - fl, suf);
}

static void plan_add_kind(bb_move_plan *plan, bb_plan_kind kind)
{
	if (!plan || (unsigned)kind >= BB_PLAN_KIND_COUNT) return;
	plan->files++;
	plan->kinds_mask |= (1u << (unsigned)kind);
	plan->by_kind[kind]++;
}

bb_plan_kind bbm_file_kind(const char *rel)
{
	if (!rel || !*rel) return BB_PLAN_OTHER;
	char clean[BBM_NAME_MAX];
	snprintf(clean, sizeof clean, "%s", rel);
	if (has_suffix(clean, ".bak")) clean[strlen(clean) - 4] = 0;
	const char *leaf = strrchr(clean, '/');
	leaf = leaf ? leaf + 1 : clean;
	if (!strncmp(leaf, "Memory card", 11) || has_suffix(leaf, ".mcr")) return BB_PLAN_MEMORY_CARD;
	if (has_suffix(leaf, ".sav")) return BB_PLAN_BATTERY;        /* "<name>.sav" */
	if (has_suffix(leaf, ".rtc")) return BB_PLAN_CLOCK;
	if (!strncmp(leaf, "Continue.state", 14))
		return has_suffix(leaf, ".thm") ? BB_PLAN_POSTCARD_PIC :
		       has_suffix(leaf, ".time") ? BB_PLAN_POSTCARD_TIME : BB_PLAN_CONTINUE;
	if (has_suffix(leaf, ".thm")) return BB_PLAN_POSTCARD_PIC;
	if (has_suffix(leaf, ".time")) return BB_PLAN_POSTCARD_TIME;
	if (has_suffix(leaf, ".state")) return BB_PLAN_STATE;
	if (!strcmp(leaf, "Cheats.cht") || !strcmp(leaf, "Cheats on.ini")) return BB_PLAN_CHEATS;
	if (!strcmp(leaf, "Controls.ini") || has_suffix(leaf, " Controls.ini")) return BB_PLAN_CONTROLS;
	if (has_suffix(leaf, ".ini")) return BB_PLAN_SETTINGS;
	if (has_suffix(leaf, ".bbd")) return BB_PLAN_DRAWING;
	if (!strcmp(leaf, "board.dat")) return BB_PLAN_PIN_BOARD;
	return BB_PLAN_OTHER;
}

const char *bbm_kind_label(bb_plan_kind kind)
{
	static const char *const labels[BB_PLAN_KIND_COUNT] = {
		"battery save", "clock", "memory card", "Continue point", "postcard",
		"postcard picture", "postcard time", "settings", "controls", "cheats",
		"drawing", "pin board", "save file"
	};
	return (unsigned)kind < BB_PLAN_KIND_COUNT ? labels[kind] : labels[BB_PLAN_OTHER];
}

const char *bbm_file_kind_label(const char *rel) { return bbm_kind_label(bbm_file_kind(rel)); }

static uint64_t card_free(void)
{
#ifdef __3DS__
	FS_ArchiveResource resource;
	return R_SUCCEEDED(FSUSER_GetSdmcArchiveResource(&resource)) ?
		(uint64_t)resource.clusterSize * resource.freeClusters : 0;
#else
	struct statvfs info;
	return statvfs(BBP_ROOT, &info) ? 0 : (uint64_t)info.f_bavail * info.f_frsize;
#endif
}

static bool present(const char *path, struct stat *info) { return !stat(path, info); }

static bool cached_present(walk_t *w, const char *path, struct stat *info)
{
	/* Only the measure may use Setup's cached listing: the copy and the receipt take size and time from the card,
	 * for the files the measure found (one that came since is caught by the fresh look before the receipt). */
	if (w->mode == MODE_COPY && w->measured_count && bbm_batch_cache_active()) {
		bool measured = false;
		for (unsigned i = 0; !measured && i < w->measured_count; i++) measured = !strcasecmp(w->measured[i].src, path);
		if (!measured) { errno = ENOENT; return false; }
	}
	if ((w->mode == MODE_MEASURE || ((w->mode == MODE_COLLECT || w->mode == MODE_FAST_COLLECT) && w->listed)) && bbm_batch_cache_active()) {
		bool is_dir = false;
		uint64_t sz = UINT64_MAX;
		int r = bbm_cache_path_lookup(path, &is_dir, &sz);
		if (r == 0) { errno = ENOENT; return false; }
#ifndef __3DS__
		if (w->mode != MODE_MEASURE) r = -1;
#endif
		if (r == 1) {
			if (is_dir) { memset(info, 0, sizeof *info); info->st_mode = S_IFDIR; return true; }
			if (sz != UINT64_MAX) {
				memset(info, 0, sizeof *info);
				info->st_mode = S_IFREG;
				info->st_size = (off_t)sz;
				return true;
			}
		}
	}
	return present(path, info);
}

static bbm_record *find_record(walk_t *w, const char *old)
{
	for (unsigned i = 0; i < w->rd.record_count; i++)
		if (!strcmp(w->rd.records[i].old, old)) return &w->rd.records[i];
	return NULL;
}

static bool note_file_tag(walk_t *w, char tag, const char *from, const char *rel, uint64_t size, uint64_t stamp,
	uint32_t crc, uint64_t fnv)
{
	return bbm_buf_printf(&w->note, "%c %llu %llu %08x %016llx %s\t%s\n",
		tag, (unsigned long long)size, (unsigned long long)stamp,
		(unsigned)crc, (unsigned long long)fnv, from, rel);
}

static bool note_file(walk_t *w, const char *from, const char *rel, uint64_t size, uint64_t stamp,
	uint32_t crc, uint64_t fnv)
{
	return note_file_tag(w, 'F', from, rel, size, stamp, crc, fnv);
}


/* ---- walk helpers (MEASURE, COPY, COLLECT old side, FAMILY_CHECK) ------------------------------------------ */

static bool add_old_item(walk_t *w, const char *from, const char *rel, uint64_t size, uint64_t stamp,
	uint32_t crc, uint64_t fnv, time_t mtime)
{
	return bbm_item_add(&w->items, &w->item_count, &w->item_cap, from, rel, size, stamp, crc, fnv, mtime);
}

static bool carry_one_suffix(walk_t *w, const char *from, const char *to, bool is_bak)
{
	if (bbm_cancelled()) return false;
	struct stat info;
	bool here;
	uint64_t psz = UINT64_MAX;
	int ps = w->use_prescan ? w->game->item_scanned(w->item_idx, is_bak, &psz, w->game->item_context) : -1;
	if (ps == 0) { here = false; errno = ENOENT; }
	else if (ps == 1 && psz != UINT64_MAX) { memset(&info, 0, sizeof info); info.st_mode = S_IFREG; info.st_size = (off_t)psz; here = true; }
	else here = cached_present(w, from, &info);
	if (is_bak) w->bak_here = here;
	else w->primary_here = here;
	if (!here && errno != ENOENT) { w->deferred = true; return false; }
	if (here && !S_ISREG(info.st_mode)) { w->deferred = true; return false; }
	const char *rel = to + strlen(w->stage) + 1;

	if (w->mode == MODE_MEASURE) {
		if (!here) return true;
		uint64_t seen = bbm_batch_cache_active() ? UINT64_MAX : (uint64_t)info.st_size;   /* cached: name only */
		if (!bbm_item_add(&w->measured, &w->measured_count, &w->measured_cap, from, rel, seen, 0, 0, 0, 0))
			return false;
		w->bytes += (uint64_t)info.st_size;
		w->files++;
		if (w->plan) plan_add_kind(w->plan, bbm_file_kind(rel));
		return true;
	}
	if (w->mode == MODE_COPY) {
		if (!here) return true;
		progress_note_file(rel);
		uint64_t sz = (uint64_t)info.st_size, pre = bb_resync_pre_stamp(w->game && w->game->resync_fast_cache, from, rel, &info);
		uint32_t crc = 0; uint64_t fnv = 0; bb_resync_sampler sam;
		const char *slash = strrchr(rel, '/');
		if (slash && (w->family || slash - rel != sizeof "Slot 1" - 1 || strncmp(rel, "Slot 1/", sizeof "Slot 1")) && !bbm_make_parents(to))
			return false;
		if (!bbm_copy_and_verify_sample(from, to, sz, &crc, &fnv, pre ? &sam : NULL)) return false;
		if (!is_bak && bbm_file_kind(rel) == BB_PLAN_BATTERY && !bbm_write_battery_seal_stage(to, sz, crc, fnv)) return false;
		if (is_bak && !bbm_seal_backup_only(w->stage, to, sz, crc, fnv)) return false;
		uint64_t stamp = sd_stamp(from, &info);
		if (!note_file(w, from, rel, sz, stamp, crc, fnv) || !add_old_item(w, from, rel, sz, stamp, crc, fnv, info.st_mtime))
			return false;
		bb_resync_note_sample(w->items, w->item_count, pre, &sam);
		w->done++;
		progress_step_file();
		if (w->game && w->game->progress) w->game->progress(w->done, w->files, w->game->progress_context);
		if (w->family && w->family->progress) w->family->progress(w->done, w->files, w->family->context);
		return true;
	}
	if (w->mode == MODE_COLLECT || w->mode == MODE_FAST_COLLECT) {
		if (!here) return true;
		uint64_t sz = (uint64_t)info.st_size, stamp = 0, fnv = 0, pre = 0; uint32_t crc = 0; bb_resync_sampler sam;
		bool fast = w->mode == MODE_FAST_COLLECT;
		if (!bb_resync_collect_one(fast, w->game && w->game->resync_fast_cache, from, rel, &info, &stamp, &crc, &fnv, &pre, &sam)) return false;
		if (!add_old_item(w, from, rel, sz, stamp, crc, fnv, fast || info.st_mtime ? info.st_mtime : (time_t)stamp)) return false;
		bb_resync_note_sample(w->items, w->item_count, pre, &sam);
		return true;
	}
	/* MODE_FAMILY_CHECK: simple global family (Drawings / Settings) resync via .bb-tx. */
	bbm_record *r = find_record(w, from);
	if (r) r->seen = true;
	if (!here) {
		if (r) w->changed = true;
		return true;
	}
	uint64_t old_size = (uint64_t)info.st_size;
	uint64_t stamp = sd_stamp(from, &info);
	uint32_t crc = 0; uint64_t fnv = 0;
	if (!bbm_fingerprint(from, old_size, &crc, &fnv)) return false;
	struct stat dst_st;
	bool dst_here = present(to, &dst_st);
	if (!dst_here && errno != ENOENT) return false;
	if (dst_here && !S_ISREG(dst_st.st_mode)) return false;
	if (r && r->size == old_size && r->crc == crc && r->fnv == fnv) {
		if (r->stamp != stamp) w->changed = true;
		return note_file(w, from, rel, r->size, stamp, r->crc, r->fnv);
	}
	/* Old family file changed or appeared: it replaces the new copy, which goes to Backups (bbg_replace_file_from). */
	if (dst_here) {
		uint32_t nc = 0; uint64_t nf = 0;
		if (!bbm_fingerprint(to, (uint64_t)dst_st.st_size, &nc, &nf)) return false;
		if ((uint64_t)dst_st.st_size == old_size && nc == crc && nf == fnv) {
			w->changed = true;
			return note_file(w, from, rel, old_size, stamp, crc, fnv);
		}
	}
	char sub[SAFE_PATH_CAP], aside[SAFE_PATH_CAP];
	const char *leaf = strrchr(to, '/');
	size_t sl = strlen(w->stage);
	if (!leaf || strncmp(to, w->stage, sl) || to[sl] != '/' || !aside_dir(aside, sizeof aside, w->group)) return false;
	bbg_dir in = w->dir;                                   /* the file's own folder, inside the checked one */
	if (leaf > to + sl) {
		if (snprintf(sub, sizeof sub, "%.*s", (int)(leaf - to - sl - 1), to + sl + 1) >= (int)sizeof sub ||
		    bbg_dir_sub(&w->dir, sub, &in) != BBG_DIR_OURS)
			return false;
	}
	bool app_config = !strcmp(from, BBP_CONFIG_FILE) || !strcmp(from, BBP_CONFIG_FILE ".bak");
	char *snapshot = app_config ? bbm_config_snapshot(from, old_size, crc, fnv) : NULL;
	if (app_config && !snapshot) {
		w->deferred = true;
		return false;
	}
	bbg_result replaced = snapshot ? bbg_replace_file(&in, leaf + 1, snapshot, (size_t)old_size, aside) :
		bbg_replace_file_from(&in, leaf + 1, from, aside);
	free(snapshot);
	if (replaced != BBG_OK) return false;
	w->changed = true;
	return note_file(w, from, rel, old_size, stamp, crc, fnv);
}

static bool carry(walk_t *w, const char *from, const char *to)
{
	if (!w->use_prescan) {
		int rec = bbm_has_recovery_for(from, w->mode == MODE_MEASURE || w->mode == MODE_COPY || w->listed);
		if (rec != 0) { w->deferred = true; return false; }
	}
	if (!carry_one_suffix(w, from, to, false)) return false;
	char from_bak[SAFE_PATH_CAP], to_bak[SAFE_PATH_CAP];
	if (snprintf(from_bak, sizeof from_bak, "%s.bak", from) >= (int)sizeof from_bak ||
	    snprintf(to_bak, sizeof to_bak, "%s.bak", to) >= (int)sizeof to_bak)
		return false;
	return carry_one_suffix(w, from_bak, to_bak, true);
}

static bool carry_kind(walk_t *w, bbp_kind kind, unsigned n, const char *arg)
{
	const bbm_game *g = w->game;
	bbp_game before = *g->old, after = *g->old;
	char from[SAFE_PATH_CAP], to[SAFE_PATH_CAP];
	if (kind == BBP_PROFILE && g->profile_key) before.key = g->profile_key;
	after.progress_dir = w->stage;
	/* the stage may be a build with no record yet: never asked; a plan counts kinds, any name serves */
	after.save_name = *w->save_name ? w->save_name : "Save";
	int a = bbp_path(from, sizeof from, kind, &before, n, arg);
	int b = bbp_path(to, sizeof to, kind, &after, n, arg);
	if (b < 0) return true;
	if (a < 0 || a >= (int)sizeof from || b >= (int)sizeof to) return false;
	return carry(w, from, to);
}

static bool walk_family(walk_t *w)
{
	static const char *const sfx[3] = {"", ".thm", ".time"};
	const bbm_game *g = w->game;
	if (!carry_kind(w, BBP_BATTERY, 0, NULL) || !carry_kind(w, BBP_RTC, 0, NULL)) return false;
	for (unsigned n = 0; n <= BB_SLOT_LAST; n++)
		for (unsigned k = 0; k < 3; k++)
			if (!carry_kind(w, BBP_POSTCARD, n, sfx[k])) return false;
	if (!carry_kind(w, g->settings_in_config ? BBP_CONFIG_GAME : BBP_PROFILE, 0, "settings") ||
	    !carry_kind(w, BBP_PROFILE, 0, "controls") || !carry_kind(w, BBP_CHEATS, 0, NULL))
		return false;
	if (w->mode == MODE_COPY) {
		char cht[SAFE_PATH_CAP], on_path[SAFE_PATH_CAP];
		struct stat st;
		if (snprintf(cht, sizeof cht, "%s/Cheats.cht", w->stage) < (int)sizeof cht &&
		    snprintf(on_path, sizeof on_path, "%s/Slot 1/Cheats on.ini", w->stage) < (int)sizeof on_path &&
		    present(cht, &st)) {
			char *on_data = NULL; size_t on_len = 0;
			if (!bbm_build_slot1_cheats_on(cht, &on_data, &on_len)) return false;
			bool ok = true;
			if (on_data) {
				ok = bbm_write_stage_verified(on_path, on_data, on_len);
				free(on_data);
			}
			if (!ok) return false;
		}
	}
	return true;
}

typedef bool (*item_fn)(unsigned, char *, size_t, char *, size_t, void *);

static bool walk_items(walk_t *w, item_fn item, void *context)
{
	char from[SAFE_PATH_CAP], rel[BBM_NAME_MAX], to[SAFE_PATH_CAP];
	const bool exact = (w->mode == MODE_MEASURE || w->mode == MODE_COPY) && !w->family && w->game &&
		w->game->item_seen;
	for (unsigned i = 0; item(i, from, sizeof from, rel, sizeof rel, context); i++) {
		if (bbm_cancelled()) return false;
		if (bbm_join_path(to, sizeof to, w->stage, rel) >= (int)sizeof to) return false;
		w->item_idx = i;
		w->primary_here = w->bak_here = false;
		if (!carry(w, from, to)) return false;
		/* Each file the adapter saw, the file and its .bak counted apart: never left behind with a publish after it
		 * (2026-12-10, the cards Setup left; a vanished card whose .bak survived). */
		if (exact && ((w->game->item_seen(i, false, context) && !w->primary_here) ||
		              (w->game->item_seen(i, true, context) && !w->bak_here))) {
			w->deferred = true;
			return false;
		}
	}
	return true;
}

static bool measure_ring_dir(walk_t *w, const char *old_dir)
{
	char full[SAFE_PATH_CAP];
	if (bbm_batch_cache_active() &&
	    (bbm_cache_dir_exists(BBP_BACKUPS_DIR) == 0 || bbm_cache_path_lookup(old_dir, NULL, NULL) == 0))
		return true;
	DIR *dir = opendir(old_dir);
	if (!dir) return errno == ENOENT;
	bool ok = true;
	for (;;) {
		errno = 0;
		struct dirent *e = readdir(dir);
		if (!e) { if (errno) ok = false; break; }
		if (bbm_cancelled()) { ok = false; break; }
		if (e->d_name[0] == '.' || strlen(e->d_name) >= BBM_NAME_MAX) continue;
		if (bbm_join_path(full, sizeof full, old_dir, e->d_name) >= (int)sizeof full) { ok = false; break; }
		/* The count needs no size. The actual move still measures and checks each source afresh. */
		if (w->plan && e->d_type == DT_REG) {
			plan_add_kind(w->plan, bbm_file_kind(e->d_name));
			w->files++;
			continue;
		}
		struct stat info;
		if (stat(full, &info)) { ok = false; break; }
		if (!S_ISREG(info.st_mode)) continue;
		w->bytes += (uint64_t)info.st_size;
		w->files++;
		if (w->plan) plan_add_kind(w->plan, bbm_file_kind(e->d_name));
		/* an item adapter's first move also looks at its rings fresh before the receipt (bb_move.h fresh_item) */
		else if (w->stage && w->game && w->game->fresh_item &&
		         !bbm_item_add(&w->measured, &w->measured_count, &w->measured_cap, full, e->d_name, (uint64_t)info.st_size,
		                       0, 0, 0, 0)) { ok = false; break; }
	}
	if (closedir(dir)) ok = false;
	return ok;
}

static bool walk_ring_sources(walk_t *w, bool (*visit)(walk_t *, const char *))
{
	if (w->family || !w->game || !w->game->old) return true;
	char dir[SAFE_PATH_CAP];
	if (!w->game->ring_source) {
		int n = bbp_path(dir, sizeof dir, BBP_BACKUP_GROUP, w->game->old, 0, NULL);
		return n >= 0 && n < (int)sizeof dir && visit(w, dir);
	}
	for (unsigned i = 0;; i++) {
		memset(&w->rename, 0, sizeof w->rename);
		if (!w->game->ring_source(i, dir, sizeof dir, &w->rename, w->game->item_context)) break;
		if (!dir[0] || !visit(w, dir)) return false;
	}
	return true;
}

bool bbm_plan_backup_rings(const bbm_game *game, bb_move_plan *out)
{
	walk_t w = {.game = game, .plan = out};
	return walk_ring_sources(&w, measure_ring_dir);
}

static bool walk_all(walk_t *w)
{
	if (w->family) return walk_items(w, w->family->item, w->family->context);
	bool ok = w->game->item ? walk_items(w, w->game->item, w->game->item_context) : walk_family(w);
	if (ok && w->mode == MODE_MEASURE && !bbm_old_files_accounted(w->game))   /* batch: its listing; launch: listed now */
		ok = !(w->deferred = true);   /* Setup's early refusal from its cached listings; the commit checks the card */
	if (ok && w->mode == MODE_MEASURE) ok = walk_ring_sources(w, measure_ring_dir);
	return ok;
}

static void backup_group(walk_t *w)
{
	if (w->family) {
		snprintf(w->group, sizeof w->group, "%s", w->family->backup_group);
		return;
	}
	if (!bbm_backup_group_for(w->game, w->stage, w->group, sizeof w->group)) w->group[0] = 0;   /* Slot 1's ring */
}

/* A ring file copied (or already there) on a first move, for the fresh look before its receipt (bb_move.h fresh_item). */
static bool carried_ring(walk_t *w, const char *from, const char *name, const struct stat *info)
{
	return !w->game || !w->game->fresh_item ||
		bbm_item_add(&w->items, &w->item_count, &w->item_cap, from, name, (uint64_t)info->st_size, sd_stamp(from, info),
		             0, 0, info->st_mtime);
}

/* One-time initial backup ring copy during initial move ONLY (never re-imported after move). The copies are staged
 * inside the build (.bb-ring, a control name: not a generation member), so a move that fails or is cut takes them
 * with its build; they join the Backups group only after the commit (bbm_ring_publish), under the name the ring
 * source gives them (bbm_ring_rename). */
static bool copy_ring_dir(walk_t *w, const char *old_dir)
{
	char from[SAFE_PATH_CAP], to[SAFE_PATH_CAP];
	if (bbm_batch_cache_active() &&
	    (bbm_cache_dir_exists(BBP_BACKUPS_DIR) == 0 || bbm_cache_path_lookup(old_dir, NULL, NULL) == 0))
		return true;
	DIR *dir = opendir(old_dir);
	if (!dir) return errno == ENOENT;
	bool ok = true, made = false;
	for (;;) {
		if (!ok || bbm_cancelled()) { ok = false; break; }
		errno = 0;
		struct dirent *entry = readdir(dir);
		if (!entry) { if (errno) ok = false; break; }
		if (entry->d_name[0] == '.' || strlen(entry->d_name) >= BBM_NAME_MAX) continue;
		char name[sizeof entry->d_name + sizeof w->rename.to];
		size_t nl = strlen(entry->d_name), fl = strlen(w->rename.from);
		if (fl && nl > fl && !strcasecmp(entry->d_name + nl - fl, w->rename.from))
			snprintf(name, sizeof name, "%.*s%s", (int)(nl - fl), entry->d_name, w->rename.to);
		else
			snprintf(name, sizeof name, "%s", entry->d_name);
		if (bbm_join_path(from, sizeof from, old_dir, entry->d_name) >= (int)sizeof from ||
		    bbm_join_path(to, sizeof to, w->group, name) >= (int)sizeof to) { ok = false; break; }
		struct stat info;
		if (stat(from, &info)) { ok = false; break; }
		if (S_ISDIR(info.st_mode)) continue;
		if (!S_ISREG(info.st_mode)) { ok = false; break; }
		struct stat dst_info;
		if (!stat(to, &dst_info)) {
			if (!S_ISREG(dst_info.st_mode) || dst_info.st_size != info.st_size ||
			    !safe_compare_files(from, to, (size_t)info.st_size)) { ok = false; break; }
			ok = bbm_buf_printf(&w->rd.ring, "R %s\n", name) && carried_ring(w, from, name, &info);
			if (ok) {
				progress_step_file();
				if (w->game && w->game->progress) w->game->progress(++w->done, w->files, w->game->progress_context);
			}
			continue;
		}
		if (errno != ENOENT) { ok = false; break; }
		char staged[SAFE_PATH_CAP];
		if (snprintf(staged, sizeof staged, "%s/" BBM_RING_STAGE, w->stage) >= (int)sizeof staged) { ok = false; break; }
		if (!made) {
			made = !mkdir(staged, 0777) || errno == EEXIST;
			if (!made) { ok = false; break; }
		}
		progress_note_file(name);
		uint32_t rc = 0; uint64_t rf = 0;
		ok = snprintf(staged, sizeof staged, "%s/" BBM_RING_STAGE "/%s", w->stage, name) < (int)sizeof staged &&
			bbm_copy_and_verify(from, staged, (uint64_t)info.st_size, &rc, &rf) &&
			bbm_buf_printf(&w->rd.ring, "R %s\n", name) && carried_ring(w, from, name, &info);
		if (ok) {
			progress_step_file();
			if (w->game && w->game->progress) w->game->progress(++w->done, w->files, w->game->progress_context);
		}
	}
	if (closedir(dir)) ok = false;
	return ok;
}

/* After the commit: the staged ring copies join the game's Backups group (renamed in; a name already there stays, and
 * so does its staged copy, never unlinked: a cut rename on FAT can leave both names on the same clusters). Also on a
 * later start, when a cut came between the commit and this (one stat when there is nothing to do). */
void bbm_ring_publish(const char *folder, const bbm_game *game)
{
	char stage[SAFE_PATH_CAP], group[SAFE_PATH_CAP], from[SAFE_PATH_CAP], to[SAFE_PATH_CAP];
	struct stat st;
	if (!folder || !game || snprintf(stage, sizeof stage, "%s/" BBM_RING_STAGE, folder) >= (int)sizeof stage ||
	    stat(stage, &st) || !bbm_backup_group_for(game, folder, group, sizeof group))
		return;
	(void)mkdir(BB_PROGRESS_ROOT, 0777);
	(void)mkdir(BBP_PROGRESS_BACKUPS_DIR, 0777);
	bbm_cache_note_made(BBP_PROGRESS_BACKUPS_DIR);
	if (mkdir(group, 0777) && errno != EEXIST) return;
	DIR *d = opendir(stage);
	if (!d) return;
	bool kept = false;
	for (struct dirent *e; (e = readdir(d));) {
		if (bbm_cancelled()) { kept = true; break; }
		if (e->d_name[0] == '.' || bbm_join_path(from, sizeof from, stage, e->d_name) >= (int)sizeof from ||
		    bbm_join_path(to, sizeof to, group, e->d_name) >= (int)sizeof to)
			continue;
		struct stat b;
		if (!stat(to, &b) || errno != ENOENT || bbfs_rename(from, to) != BBFS_OK) kept = true;
	}
	closedir(d);
	if (!kept) (void)rmdir(stage);
}

static void walk_free(walk_t *w)
{
	bbm_receipt_free(&w->rd);
	bbm_buf_free(&w->note);
	free(w->items);
	free(w->measured);
	w->items = w->measured = NULL;
	w->item_count = w->item_cap = w->measured_count = w->measured_cap = 0;
}

/* ---- a game or family as one generation (bb_gen.h) --------------------------------------------------------- */

/* The lease key of an owner tag (game.id's digest tag, or a family's): 16 hex digits. */
static void owner16(const char *tag, char out[BBG_OWNER])
{
	uint64_t h = bbm_fnv1a64_step(14695981039346656037ull, (const unsigned char *)tag, strlen(tag));
	snprintf(out, BBG_OWNER, "%016llx", (unsigned long long)h);
}

static const char *const game_shape[] = {"Slot 1", NULL};   /* every generation of a game has its first playthrough */

bool bbm_gen_game_address(bbg_game *g, const char *folder, const char *owner_tag, const char *group)
{
	memset(g, 0, sizeof *g);
	g->dirs = game_shape;
	const char *slash = folder ? strrchr(folder, '/') : NULL;
	if (!slash || !owner_tag || !group || !*group) return false;
	owner16(owner_tag, g->owner);
	g->carry_receipt = bbm_carry_receipt;
	return snprintf(g->system_dir, sizeof g->system_dir, "%.*s", (int)(slash - folder), folder) < (int)sizeof g->system_dir &&
	      snprintf(g->game_dir, sizeof g->game_dir, "%s", folder) < (int)sizeof g->game_dir &&
	      snprintf(g->backup_dir, sizeof g->backup_dir, "%s", group) < (int)sizeof g->backup_dir;
}

bool bbm_gen_game(bbg_game *g, const char *folder, const char *owner_tag, const char *group)
{
	if (!bbm_gen_game_address(g, folder, owner_tag, group)) return false;
	/* the folder's own owner record, when it has one: the strong identity every engine call checks (a caller with
	 * the record in hand sets it instead: bbg_set_strong) */
	char rec_path[SAFE_PATH_CAP];
	unsigned char rec[BBG_STRONG_MAX + 1];
	FILE *f = snprintf(rec_path, sizeof rec_path, "%s/" BBG_OWNER_RECORD, folder) < (int)sizeof rec_path ?
		fopen(rec_path, "rb") : NULL;
	size_t got = f ? fread(rec, 1, sizeof rec, f) : 0;
	if (f) fclose(f);
	if (got && got <= BBG_STRONG_MAX) (void)bbg_set_strong(g, rec, got);
	/* the folder's recorded save name: every generation of this game must carry it (none yet: a first move) */
	if (!bbg_folder_save_name(folder, g->save_name)) g->save_name[0] = 0;
	return true;
}

bool bbm_backup_group_for(const bbm_game *game, const char *folder, char *out, size_t cap)
{
	if (!game || !game->old || !folder) return false;
	bbp_game moved = *game->old;
	if (game->dest_history_key) moved.history_key = game->dest_history_key;
	moved.progress_dir = folder;
	/* the game's own group (Whole/, Set aside/, Replaced, Slot 1's ring): never a bound later slot's ring */
	const bbp_playthrough first = {&moved, BBP_FIRST_PLAYTHROUGH, BBP_INITIAL_GENERATION};
	int n = bbp_playthrough_path(out, cap, BBP_BACKUP_GROUP, &first, 0, NULL);
	return n > 0 && (size_t)n < cap;
}

/* The caller's reservation when it gave a valid one, else a fresh one for this call (dropped by lease_exit). */
typedef struct { char owner[BBG_OWNER]; uint32_t token; bool took; } lease_t;
static bool lease_enter(lease_t *l, const char *owner, uint32_t given)
{
	snprintf(l->owner, sizeof l->owner, "%s", owner);
	l->took = false;
	l->token = given;
	if (given && bbg_lease_valid(owner, given)) return true;
	l->token = bbg_lease_take(owner);
	return l->took = l->token != 0;
}
static void lease_exit(lease_t *l)
{
	if (l->took) bbg_lease_drop(l->owner, l->token);
}

/* Interrupted single-file replacements beside `dir`'s files (receipt, family files) finish first. */
typedef struct { char names[32][BBM_NAME_MAX]; unsigned n; bbm_folder_probe *probe; const char *dir; } pending_scan;
static bool pending_visit(const char *name, bool is_dir, void *context)
{
	pending_scan *p = context;
	if (p->probe) {
		if (bbfs_name_eq(p->dir, name, BBM_RING_STAGE)) p->probe->has_ring = true;
		else if (bbfs_name_eq(p->dir, name, BBP_SLOT_MANAGED) || bbfs_name_eq(p->dir, name, BBP_SLOT_MANIFEST_NAME)) p->probe->has_slot_layout = true;
		else if (!strcmp(name, "Slot 1")) p->probe->has_slot1 = true;
		else if (!strncmp(name, "Slot ", 5)) p->probe->has_other_slot = true;
	}
	const char *m = strstr(name, ".n-");
	if (!m) m = strstr(name, ".o-");
	if (is_dir || !m || strlen(m) != 3 + 16 + 1 + 8 + 1 + 16 || p->n == 32) return true;
	char base[BBM_NAME_MAX];
	snprintf(base, sizeof base, "%.*s", (int)(m - name), name);
	if (bbfs_name_eq(p->dir, base, BBP_SLOT_MANIFEST_NAME) || bbfs_name_eq(p->dir, base, BBP_SLOT_JOURNAL) ||
	    bbfs_name_eq(p->dir, base, BBP_SLOT_MANAGED)) return true;   /* the slot engine's, never a launch's */
	for (unsigned i = 0; i < p->n; i++) if (!strcmp(p->names[i], base)) return true;
	snprintf(p->names[p->n++], BBM_NAME_MAX, "%s", base);
	return true;
}

bool bbm_probe_folder(const bbg_game *game, const char *folder, bbm_folder_probe *out)
{
	if (out) memset(out, 0, sizeof *out);
	pending_scan p = {.n = 0, .probe = out, .dir = folder};
	bbg_dir d;
	bbg_dir_state st = bbg_open_dir(game, folder, &d);
	if (st == BBG_DIR_ABSENT) return false;
	if (st != BBG_DIR_OURS && st != BBG_DIR_DAMAGED) return true;     /* another game's or unreadable: not settled */
	bbfs_rc rc = bbg_dir_list(&d, NULL, pending_visit, &p);
	if (rc == BBFS_OK && out) { out->has_pending = p.n > 0; out->ok = true; }
	return rc == BBFS_ABSENT ? false : rc != BBFS_OK || p.n > 0;
}
bool bbm_pending_files(const bbg_game *game, const char *folder) { return bbm_probe_folder(game, folder, NULL); }

static bbg_result recover_pending_files(const bbg_dir *dir, const char *aside, bool *recovered, bbm_folder_probe *probe)
{
	if (recovered) *recovered = false;
	if (probe) memset(probe, 0, sizeof *probe);
	pending_scan p = {.n = 0, .probe = probe, .dir = dir ? dir->path_ : NULL};
	if (dir->state == BBG_DIR_ABSENT) return BBG_OK;
	if (dir->state == BBG_DIR_FOREIGN) return BBG_FOREIGN;
	if (dir->state == BBG_DIR_UNKNOWN) return BBG_UNKNOWN;
	bbfs_rc rc = bbg_dir_list(dir, NULL, pending_visit, &p);
	if (rc == BBFS_ABSENT) return BBG_OK;
	if (rc != BBFS_OK) return BBG_UNKNOWN;
	for (unsigned i = 0; i < p.n; i++) {
		bbg_result r = bbg_recover_file(dir, p.names[i], aside);
		if (r != BBG_OK && r != BBG_ABSENT) return r;
		if (recovered) *recovered = true;
	}
	if (probe && p.n == 0) { probe->has_pending = false; probe->ok = true; }
	return BBG_OK;
}

static bool aside_dir(char *out, size_t cap, const char *group) { return snprintf(out, cap, "%s/Replaced", group) < (int)cap; }

/* ---- the summary the question card shows ------------------------------------------------------------------- */

static void summarize_one_file(bbm_side_summary *sum, const char *path, const char *rel, time_t mtime)
{
	if (mtime > sum->newest_mtime) sum->newest_mtime = mtime;
	bb_plan_kind k = bbm_file_kind(rel);
	if (k == BB_PLAN_BATTERY && !has_suffix(rel, ".bak")) sum->has_battery = true;
	else if ((k == BB_PLAN_STATE || k == BB_PLAN_CONTINUE) && !has_suffix(rel, ".bak")) sum->postcards++;
	else if (k == BB_PLAN_POSTCARD_TIME && !has_suffix(rel, ".bak")) {
		uint32_t stamp[2] = {0};
		FILE *f = fopen(path, "rb");
		if (f) {
			if (fread(stamp, sizeof stamp, 1, f) == 1 && stamp[1] > sum->latest_saved)
				sum->latest_saved = stamp[1];
			fclose(f);
		}
	} else if (k == BB_PLAN_POSTCARD_PIC && !has_suffix(rel, ".bak")) {
		struct { char magic[8]; uint32_t crc, saved, played; uint16_t w, h; } th = {0};
		FILE *f = fopen(path, "rb");
		if (f) {
			if (fread(&th, sizeof th, 1, f) == 1) {
				if (th.saved > sum->latest_saved) sum->latest_saved = th.saved;
				if (th.played > sum->played_secs) sum->played_secs = th.played;
			}
			fclose(f);
		}
	}
}

static void summarize_folder(bbm_side_summary *sum, const char *folder)
{
	char slot[SAFE_PATH_CAP];
	if (snprintf(slot, sizeof slot, "%s/Slot 1", folder) >= (int)sizeof slot) return;
	DIR *d = opendir(slot);
	struct dirent *e;
	while (d && (e = readdir(d))) {
		char full[SAFE_PATH_CAP], rel[BBM_NAME_MAX];
		struct stat st;
		if (e->d_name[0] == '.' || bbm_join_path(full, sizeof full, slot, e->d_name) >= (int)sizeof full ||
		    snprintf(rel, sizeof rel, "Slot 1/%s", e->d_name) >= (int)sizeof rel || stat(full, &st) || !S_ISREG(st.st_mode))
			continue;
		summarize_one_file(sum, full, rel, st.st_mtime);
	}
	if (d) closedir(d);
}

/* ---- receipts --------------------------------------------------------------------------------------------- */

/* Do not inventory the other cartridge as an old copy of this one. Only this game's own settings
 * and controls belong on its receipt. The generation builder verifies the complete stage. */
bool bbm_seed_game(const char *stage, void *context)
{
	const bbm_seed *seed = context;
	walk_t w = {.stage = stage, .mode = MODE_COPY, .game = seed->target->move};
	bbp_game target = *w.game->old;
	if (!bbp_owner_save_name(seed->target, w.save_name)) return false;
	target.progress_dir = stage;
	target.save_name = w.save_name;
	bool ok = bbm_seed_progress(seed, &target) &&
		bbm_game_owner_tag(stage, w.owner_tag) && bbm_buf_printf(&w.note, "BBMOVE3\nO %s\n", w.owner_tag) &&
		carry_kind(&w, w.game->settings_in_config ? BBP_CONFIG_GAME : BBP_PROFILE, 0, "settings") &&
		carry_kind(&w, BBP_PROFILE, 0, "controls") && bbm_finalize_receipt_buf(&w.note, NULL, BBM_NOTE_MIN) &&
		bbm_write_receipt_checked(stage, &w.note, w.owner_tag);
	walk_free(&w);
	return ok;
}

bool bbm_write_clean_receipt(const char *stage)
{
	char owner[64];
	if (!bbm_game_owner_tag(stage, owner)) return false;
	bbm_buf note = {0};
	bool ok = bbm_buf_printf(&note, "BBMOVE3\nO %s\n", owner) &&
		bbm_finalize_receipt_buf(&note, NULL, BBM_NOTE_MIN) &&
		bbm_write_receipt_checked(stage, &note, owner);
	bbm_buf_free(&note);
	return ok;
}

/* The receipt for the old side as collected now; tag 0 keeps each record's own tag (F or K). */
static bool build_receipt(walk_t *w, char tag, size_t pad)
{
	bbm_buf_free(&w->note);
	if (!bbm_buf_printf(&w->note, "BBMOVE3\nO %s\n", w->owner_tag)) return false;
	/* a rewrite from the records (new SD times, a receipt read from its fallback) keeps the first move's mark: its
	 * released-layout claim may still be owed */
	if (!tag && w->rd.first_move && !bbm_buf_printf(&w->note, "M first\n")) return false;
	for (unsigned i = 0; i < w->item_count; i++) {
		const old_item *it = &w->items[i];
		char t = tag;
		if (!t) {
			const bbm_record *r = find_record(w, it->src);
			t = r && r->kept_only ? 'K' : 'F';
		}
		if (!note_file_tag(w, t, it->src, it->rel, it->size, it->stamp, it->crc, it->fnv)) return false;
	}
	return bbm_finalize_receipt_buf(&w->note, &w->rd.ring, pad);
}

static bbg_result replace_receipt(walk_t *w, const char *folder, char tag, size_t pad)
{
	char aside[SAFE_PATH_CAP];
	if (!build_receipt(w, tag, pad) || !bbm_receipt_bytes_ok(&w->note, w->owner_tag) ||
	    !aside_dir(aside, sizeof aside, w->group))
		return BBG_FAILED;
	(void)folder;
	return bbg_replace_file(&w->dir, BBM_RECEIPT, w->note.data, w->note.len, aside);
}

/* ---- the first move: the walker copies into the build, the receipt last ------------------------------------ */

static bool fill(const char *stage, void *context)
{
	walk_t *w = context;
	uint64_t room = w->game->free_bytes ? w->game->free_bytes() : card_free();
	bool ok = false;
	w->stage = stage;
	w->mode = MODE_MEASURE;
	w->bytes = w->files = w->done = w->measured_count = 0;
	backup_group(w);
	if (!(w->owner_rec ? bbm_game_owner_tag_mem(w->owner_rec, w->owner_rec_bytes, w->owner_tag)
	                   : bbm_game_owner_tag(stage, w->owner_tag)))
		return false;
	BB_TIMING("move measure begin\n");
	if (!walk_all(w)) goto done;
	BB_TIMING("move measure done (%u files)\n", w->files);
	if (w->bytes + (1u << 20) > room) { w->no_space = true; goto done; }
	w->mode = MODE_COPY;
	/* "M first": this receipt is the first move's; only its adapter work (a released-layout claim) may follow it */
	if (!bbm_buf_printf(&w->note, "BBMOVE3\nO %s\nM first\n", w->owner_tag) || !walk_all(w)) goto done;
	BB_TIMING("move copy done\n");
	if (!w->group[0] || !walk_ring_sources(w, copy_ring_dir)) goto done;
	BB_TIMING("move ring done\n");
	if (!bbm_fresh_old_files_same(w->game, NULL, w->measured, w->measured_count, w->items, w->item_count))
		w->deferred = true;
	BB_TIMING("move fresh check done\n");
	if (w->deferred || !bbm_finalize_receipt_buf(&w->note, &w->rd.ring, BBM_NOTE_MIN)) goto done;
	/* the old files' claim (a shared NES key), durable before the commit: after it no other game takes them */
	if (w->spec && w->spec->claim && !w->spec->claim(w->legacy_context)) goto done;
	ok = bbm_write_receipt_checked(stage, &w->note, w->owner_tag);
	if (ok && w->game->resync_fast_cache) (void)bb_resync_cache_save(stage, NULL, w->items, w->item_count);
done:
	walk_free(w);
	return ok;
}

bbm_result bbm_move_cartridge(char *out, size_t cap, bbp_folder_owner *spec, const bbm_game *game, void *legacy_context)
{
	walk_t walk = {.game = game, .owner_rec = spec->owner_record, .owner_rec_bytes = spec->owner_bytes, .spec = spec,
		.legacy_context = legacy_context};
	if (!bbp_owner_save_name(spec, walk.save_name)) return BBM_FAILED;   /* the first generation records it */
	spec->fill = fill;
	spec->fill_context = &walk;
	spec->fill_reports_files = true;
	if (bbp_publish_game_folder(out, cap, spec)) {
		BB_TIMING("move published\n");
		bbm_ring_publish(out, game);
		return BBM_MOVED;
	}
	if (walk.deferred) return BBM_DEFERRED;
	return walk.no_space ? BBM_NO_SPACE : BBM_FAILED;
}

bool bbm_legacy_deferred(const bbm_game *game)
{
	walk_t w = {.game = game, .stage = BB_PROGRESS_ROOT "/plan", .mode = MODE_MEASURE};
	bool ok = !game || (!walk_all(&w) && w.deferred);
	walk_free(&w);
	return ok;
}

/* ---- after the move: the old location compared with the receipt, asked once ------------------------------- */

static bool same_items(const old_item *a, unsigned na, const old_item *b, unsigned nb)
{
	if (na != nb) return false;
	for (unsigned i = 0; i < na; i++) {
		bool hit = false;
		for (unsigned j = 0; j < nb && !hit; j++)
			hit = !strcmp(a[i].src, b[j].src) && a[i].size == b[j].size &&   /* rel: named for its folder */
				a[i].crc == b[j].crc && a[i].fnv == b[j].fnv;
		if (!hit) return false;
	}
	return true;
}

typedef struct {
	walk_t *w;
	const char *folder;
	old_item *asked;
	unsigned nasked;
} older_ctx;

/* The build for "Use the older copy": game.id from the folder, then every old file copied (verified) with the
 * seal and the cheat switches made from the copied bytes, then the receipt of exactly what was copied. */
static bbg_result older_fill(const char *build, void *context)
{
	older_ctx *c = context;
	walk_t *w = c->w;
	memcpy(w->save_name, w->next_name, sizeof w->save_name);     /* the new generation's names */
	char from[SAFE_PATH_CAP], to[SAFE_PATH_CAP];
	struct stat st;
	uint32_t crc; uint64_t fnv;
	if (snprintf(from, sizeof from, "%s/game.id", c->folder) >= (int)sizeof from ||
	    snprintf(to, sizeof to, "%s/game.id", build) >= (int)sizeof to || stat(from, &st) ||
	    !bbm_copy_and_verify(from, to, (uint64_t)st.st_size, &crc, &fnv))
		return BBG_UNKNOWN;
	free(w->items);
	w->items = NULL;
	w->item_count = w->item_cap = 0;
	bbm_buf_free(&w->note);
	w->stage = build;
	w->mode = MODE_COPY;
	w->bytes = w->files = w->done = 0;
	if (!bbm_buf_printf(&w->note, "BBMOVE3\nO %s\n", w->owner_tag)) return BBG_FAILED;
	if (!walk_all(w)) return w->deferred ? BBG_CHANGED : BBG_UNKNOWN;
	if (!same_items(w->items, w->item_count, c->asked, c->nasked)) return BBG_CHANGED;
	if (!bbm_finalize_receipt_buf(&w->note, &w->rd.ring, BBM_NOTE_MIN) ||
	    !bbm_write_receipt_checked(build, &w->note, w->owner_tag))
		return BBG_UNKNOWN;
	return BBG_OK;
}

/* After the copy: the whole old side, read again, is still what the card showed. */
static bool older_still_same(void *context)
{
	older_ctx *c = context;
	walk_t fresh = {.game = c->w->game, .stage = c->folder, .mode = MODE_COLLECT};
	bool ok = walk_all(&fresh) && same_items(fresh.items, fresh.item_count, c->asked, c->nasked);
	walk_free(&fresh);
	return ok;
}

static bbm_sync sync_of(bbg_result r)
{
	switch (r) {
	case BBG_OK: return BBM_SYNC_UPDATED;
	case BBG_CHANGED: return BBM_SYNC_DEFERRED;
	case BBG_NO_SPACE: return BBM_SYNC_NO_SPACE;
	case BBG_HOLD: return BBM_SYNC_HOLD;
	default: return BBM_SYNC_FAILED;
	}
}

static bbm_sync answer_older(walk_t *w, const char *folder, uint32_t given)
{
	bbg_game g;
	lease_t lease;
	older_ctx c = {.w = w, .folder = folder, .nasked = w->item_count};
	uint64_t bytes = 0;
	if (!bbm_gen_game(&g, folder, w->owner_tag, w->group)) return BBM_SYNC_FAILED;
	memcpy(g.save_name, w->next_name, sizeof g.save_name);
	c.asked = w->item_count ? malloc((size_t)w->item_count * sizeof *c.asked) : NULL;
	if (w->item_count && !c.asked) return BBM_SYNC_FAILED;
	if (w->item_count) memcpy(c.asked, w->items, (size_t)w->item_count * sizeof *c.asked);
	for (unsigned i = 0; i < c.nasked; i++) bytes += c.asked[i].size + 4096;
	bbg_source src = {.kind = BBG_KIND_OLDER, .fill = older_fill, .still_same = older_still_same, .context = &c,
		.fill_bytes = bytes + BBM_NOTE_MIN};
	bbm_sync r = BBM_SYNC_FAILED;
	if (lease_enter(&lease, g.owner, given)) {
		g.lease = lease.token;
		r = sync_of(bbg_swap(&g, &src));
		lease_exit(&lease);
	}
	free(c.asked);
	return r;
}

/* Identity of an old-side inventory (names, sizes, both checksums; absences by omission). */
static uint64_t snapshot_of(const old_item *it, unsigned n)
{
	uint64_t h = 0x51 + n;
	for (unsigned i = 0; i < n; i++) {
		uint64_t x = bbm_fnv1a64_step(14695981039346656037ull, (const unsigned char *)it[i].src, strlen(it[i].src));
		x ^= it[i].fnv * 0x9e3779b97f4a7c15ull ^ ((uint64_t)it[i].crc << 32) ^ it[i].size;
		h += (x ^ (x >> 29)) * 0xbf58476d1ce4e5b9ull;
	}
	return h ? h : 1;
}

/* The old side, read again just before an answer commits, is still the snapshot it was given for. */
static bool old_side_is(const walk_t *w, uint64_t snapshot)
{
	walk_t fresh = {.game = w->game, .stage = w->stage, .mode = MODE_COLLECT};
	bool same = walk_all(&fresh) && snapshot_of(fresh.items, fresh.item_count) == snapshot;
	walk_free(&fresh);
	return same;
}

bbg_result bbm_recover_pending_probe(const bbg_game *game, const char *folder, const char *group, bbm_folder_probe *out)
{
	char aside[SAFE_PATH_CAP];
	bbg_dir d;
	if (!aside_dir(aside, sizeof aside, group)) return BBG_FAILED;
	(void)bbg_open_dir(game, folder, &d);
	return recover_pending_files(&d, aside, NULL, out);
}
bbg_result bbm_recover_pending(const bbg_game *game, const char *folder, const char *group)
{
	return bbm_recover_pending_probe(game, folder, group, NULL);
}

static bool game_of_folder(bbg_game *g, const char *folder, const bbm_game *game);

static bool walk_all_cb(void *ctx) { return walk_all(ctx); }
bbm_sync bbm_resync_ex_pre(const char *folder, const bbm_game *game, const bbm_job *job, bbm_question *ask,
	bbm_receipt_data *pre_rd, bool pre_from_fallback, bool pre_no_pending)
{
	walk_t w = {.game = game, .stage = folder, .mode = MODE_COLLECT};
	if (pre_rd) { w.rd = *pre_rd; memset(pre_rd, 0, sizeof *pre_rd); }
	if (!folder || !game) { walk_free(&w); return BBM_SYNC_FAILED; }
	bbm_sync result = BBM_SYNC_FAILED;
	bool from_fallback = pre_from_fallback, old_changed = false, stamp_changed = false, recovered = false;
	char tag[64], owner[BBG_OWNER];
	lease_t lease = {.took = false};
	bbg_game g;
	backup_group(&w);
	bool have_pre = w.rd.owner_tag[0] != 0;
	if (have_pre) snprintf(tag, sizeof tag, "%s", w.rd.owner_tag);
	else if (!bbm_game_owner_tag(folder, tag)) { walk_free(&w); return BBM_SYNC_FAILED; }
	if (!w.group[0] || !bbm_gen_game(&g, folder, tag, w.group)) { walk_free(&w); return BBM_SYNC_FAILED; }
	owner16(tag, owner);
	if (!lease_enter(&lease, owner, job ? job->lease : 0)) { walk_free(&w); return BBM_SYNC_FAILED; }
	bbg_dir_state ds = bbg_open_dir(&g, folder, &w.dir);
	if (ds != BBG_DIR_OURS) { result = ds == BBG_DIR_ABSENT ? BBM_SYNC_FAILED : sync_of(BBG_FOREIGN); goto done; }
	if (!bbg_folder_save_name(folder, w.save_name) || !w.save_name[0]) goto done;
	memcpy(w.next_name, w.save_name, sizeof w.next_name);
	if (!pre_no_pending) {
		char aside[SAFE_PATH_CAP];
		bbg_result fr = aside_dir(aside, sizeof aside, w.group) ? recover_pending_files(&w.dir, aside, &recovered, NULL) : BBG_FAILED;
		if (fr != BBG_OK) { result = sync_of(fr); goto done; }
	}
	if ((!have_pre || recovered) && !bbm_load_verified_receipt(folder, false, &w.rd, NULL, &from_fallback)) goto done;
	snprintf(w.owner_tag, sizeof w.owner_tag, "%s", w.rd.owner_tag);
	BB_TIMING("resync collect begin\n");
	w.use_prescan = (!job || job->answer == BBM_CHOICE_HOLD) && game->item && game->item_scanned &&
		game->item_scanned(0, false, NULL, game->item_context) >= 0;
	if (!w.use_prescan) { bbm_batch_cache_begin(); w.listed = true; }
	bool fast_hit = false;
	if (game->resync_fast_cache && !from_fallback && (!job || job->answer == BBM_CHOICE_HOLD)) {
		w.mode = MODE_FAST_COLLECT;
		fast_hit = bb_resync_run_fast(folder, &w.rd, walk_all_cb, &w, w.use_prescan, &w.items, &w.item_count, &w.item_cap, &w.deferred);
		w.mode = MODE_COLLECT;
	}
	bool walked = fast_hit || (!w.deferred && !bbm_cancelled() && walk_all(&w));
	BB_TIMING("resync collect done\n");
	if (!w.use_prescan) { w.listed = false; bbm_batch_cache_end(); }
	w.use_prescan = false;
	if (fast_hit) { result = BBM_SYNC_CLEAN; goto done; }
	uint64_t rbytes = 0;
	for (unsigned i = 0; i < w.item_count; i++) rbytes += w.items[i].size;
	log_printf("launch: resync files=%u bytes=%llu walked=%d\n", w.item_count, (unsigned long long)rbytes, walked);
	if (!walked) { result = w.deferred ? BBM_SYNC_UNREADABLE : BBM_SYNC_FAILED; goto done; }
	for (unsigned i = 0; i < w.item_count; i++) {
		const old_item *it = &w.items[i];
		bbm_record *r = find_record(&w, it->src);
		if (!r) { old_changed = true; continue; }
		if (r->size != it->size || r->crc != it->crc || r->fnv != it->fnv) old_changed = true;
		else if (r->stamp != it->stamp) stamp_changed = true;
	}
	if (!old_changed) {
		bool rewrite = from_fallback || stamp_changed;
		result = rewrite ? sync_of(replace_receipt(&w, folder, 0, BBM_NOTE_MIN)) : BBM_SYNC_CLEAN;
		if (game->resync_fast_cache && (result == BBM_SYNC_CLEAN || result == BBM_SYNC_UPDATED))
			(void)bb_resync_cache_save(folder, rewrite ? NULL : &w.rd, w.items, w.item_count);
		goto done;
	}
	uint64_t snapshot = snapshot_of(w.items, w.item_count);
	result = BBM_SYNC_ASK;
	bbm_question local, *q = ask ? ask : &local;
	memset(q, 0, sizeof *q);
	snprintf(q->folder, sizeof q->folder, "%s", folder);
	q->info = (bbm_legacy_choice_info){.folder = q->folder, .system = game->old ? game->old->system : "", .snapshot = snapshot};
	summarize_folder(&q->info.current, folder);
	for (unsigned i = 0; i < w.item_count; i++) summarize_one_file(&q->info.older, w.items[i].src, w.items[i].rel, w.items[i].mtime);
	bbm_legacy_choice choice = BBM_CHOICE_HOLD;
	if (job && job->answer != BBM_CHOICE_HOLD) {
		if (job->snapshot != snapshot) goto done;
		choice = job->answer;
	} else if (legacy_choice_handler) {
		choice = legacy_choice_handler(&q->info, legacy_choice_ctx);
	}
	if (choice == BBM_CHOICE_KEEP_CURRENT)
		result = old_side_is(&w, snapshot) ? sync_of(replace_receipt(&w, folder, 'K', BBM_NOTE_MIN)) : BBM_SYNC_ASK;
	else if (choice == BBM_CHOICE_USE_OLDER)
		result = answer_older(&w, folder, lease.token);
	if (result == BBM_SYNC_UPDATED && game->resync_fast_cache)
		(void)bb_resync_cache_save(folder, NULL, w.items, w.item_count);
done:
	lease_exit(&lease);
	walk_free(&w);
	return result;
}

bbm_sync bbm_resync_ex(const char *folder, const bbm_game *game, const bbm_job *job, bbm_question *ask) { return bbm_resync_ex_pre(folder, game, job, ask, NULL, false, false); }
bbm_sync bbm_resync(const char *folder, const bbm_game *game) { return bbm_resync_ex_pre(folder, game, NULL, NULL, NULL, false, false); }

/* ---- whole backups of a game (Earlier saves) --------------------------------------------------------------- */

static bool game_of_folder(bbg_game *g, const char *folder, const bbm_game *game)
{
	char tag[64], group[SAFE_PATH_CAP];
	return bbm_game_owner_tag(folder, tag) && bbm_backup_group_for(game, folder, group, sizeof group) &&
		bbm_gen_game(g, folder, tag, group);
}

int bbm_whole_backup_list(const char *folder, const bbm_game *game, bbm_whole_backup *out, int max)
{
	bbg_game g;
	if (!out || max <= 0 || !game_of_folder(&g, folder, game)) return -1;
	bbg_whole *w = calloc((size_t)max, sizeof *w);
	int n = w ? bbg_whole_list(&g, w, max) : -1;
	for (int i = 0; i < n; i++) {
		memset(&out[i], 0, sizeof out[i]);
		snprintf(out[i].path, sizeof out[i].path, "%s", w[i].dir);
		out[i].when = (time_t)w[i].when;
		out[i].file_count = w[i].members;
	}
	free(w);
	return n;
}

bbm_sync bbm_whole_backup_restore(const char *folder, const bbm_game *game, const char *backup_dir, bool from_hold)
{
	bbg_game g;
	lease_t lease;
	if (!backup_dir || !game_of_folder(&g, folder, game)) return BBM_SYNC_FAILED;
	if (!lease_enter(&lease, g.owner, 0)) return BBM_SYNC_FAILED;       /* busy: the game's session or a launch */
	g.lease = lease.token;
	bbg_result r = from_hold ? bbg_hold_restore(&g, backup_dir) : bbg_restore(&g, backup_dir);
	lease_exit(&lease);
	return sync_of(r);
}

/* ---- global families --------------------------------------------------------------------------------------- */

static bool family_game(bbg_game *g, const bbm_family *family)
{
	char tag[64];
	if (!bbm_family_owner_tag(family->dest, tag) || !bbm_gen_game(g, family->dest, tag, family->backup_group)) return false;
	g->dirs = NULL;   /* a family folder has no playthroughs */
	return true;
}

/* A family's generation settled and its interrupted single-file replacements finished. */
bool bbm_family_recover(const char *dest, const char *backup_group)
{
	bbm_family f = {.dest = dest, .backup_group = backup_group};
	bbg_game g;
	lease_t lease;
	char aside[SAFE_PATH_CAP];
	if (!family_game(&g, &f) || !aside_dir(aside, sizeof aside, backup_group) || !lease_enter(&lease, g.owner, 0)) return false;
	g.lease = lease.token;
	bbg_result r = bbg_recover(&g);
	bbg_dir d;
	(void)bbg_open_dir(&g, dest, &d);
	if (r == BBG_OK) r = recover_pending_files(&d, aside, NULL, NULL);
	lease_exit(&lease);
	return r == BBG_OK || r == BBG_ABSENT;
}

bool bbm_family_moved_dir(const char *dir)
{
	return bbm_load_verified_receipt(dir, true, NULL, NULL, NULL);
}

bool bbm_family_moved(const bbm_family *family)
{
	return family && family->dest && bbm_family_moved_dir(family->dest);
}

static bbg_result family_fill(const char *build, void *context)
{
	walk_t *w = context;
	w->stage = build;
	w->mode = MODE_COPY;
	if (!bbm_buf_printf(&w->note, "BBMOVE3\nO %s\n", w->owner_tag) || !walk_all(w))
		return w->deferred ? BBG_CHANGED : BBG_UNKNOWN;
	if (!bbm_fresh_old_files_same(NULL, w->family, w->measured, w->measured_count, w->items, w->item_count))
		return BBG_CHANGED;
	if (!bbm_finalize_receipt_buf(&w->note, &w->rd.ring, BBM_FAMILY_NOTE_MIN) ||
	    !bbm_write_receipt_checked(build, &w->note, w->owner_tag))
		return BBG_UNKNOWN;
	return BBG_OK;
}

bbm_result bbm_family_move(const bbm_family *family)
{
	if (!family || !family->dest) return BBM_FAILED;
	if (!bbm_family_recover(family->dest, family->backup_group)) return BBM_FAILED;
	if (bbm_family_moved(family)) return BBM_NOTHING;
	if (bbm_dir_is_populated(family->dest)) return BBM_FAILED;
	walk_t w = {.family = family, .stage = family->dest, .mode = MODE_MEASURE};
	bbm_result result = BBM_FAILED;
	bbg_game g;
	lease_t lease;
	uint64_t room = family->free_bytes ? family->free_bytes() : card_free();
	backup_group(&w);
	if (!bbm_family_owner_tag(family->dest, w.owner_tag) || !family_game(&g, family)) goto done;
	if (!walk_all(&w)) { result = w.deferred ? BBM_DEFERRED : BBM_FAILED; goto done; }
	if (w.bytes + (1u << 20) > room) { result = BBM_NO_SPACE; goto done; }
	struct stat st;
	if (!stat(family->dest, &st) && rmdir(family->dest)) goto done;   /* an empty folder only (checked above) */
	bbg_source src = {.kind = BBG_KIND_MOVE, .fill = family_fill, .context = &w, .fill_bytes = w.bytes, .reports_files = true};
	if (!lease_enter(&lease, g.owner, 0)) goto done;
	g.lease = lease.token;
	bbg_result r = bbg_swap(&g, &src);
	lease_exit(&lease);
	result = r == BBG_OK ? BBM_MOVED : r == BBG_NO_SPACE ? BBM_NO_SPACE : r == BBG_CHANGED ? BBM_DEFERRED : BBM_FAILED;
done:
	walk_free(&w);
	return result;
}

/* Replaced family files wait in Backups/<group>/Replaced; they join the group's history ring (the names Earlier saves
 * and undo read) by one rename each. A cut leaves them where they are, still kept. */
static bool promote_replaced(const char *group)
{
	char aside[SAFE_PATH_CAP];
	if (!aside_dir(aside, sizeof aside, group)) return false;
	DIR *d = opendir(aside);
	if (!d) return errno == ENOENT;
	unsigned max_seq = 0;
	DIR *g = opendir(group);
	struct dirent *e;
	while (g && (e = readdir(g))) {
		unsigned seq = 0;
		if (e->d_name[0] != '.' && sscanf(e->d_name, "%8u-", &seq) == 1 && seq > max_seq) max_seq = seq;
	}
	if (g) closedir(g);
	bool ok = true;
	long long now = (long long)time(NULL);
	while (ok && (e = readdir(d))) {
		const char *tail = strstr(e->d_name, "-replaced");
		if (e->d_name[0] == '.' || !tail || tail[9]) continue;
		char from[SAFE_PATH_CAP], to[SAFE_PATH_CAP], leaf[BBM_NAME_MAX], base[BBM_NAME_MAX];
		/* "<name>-<tx16>-replaced": the original name keeps its extension in the ring */
		size_t blen = (size_t)(tail - e->d_name);
		if (blen <= 17 || blen - 17 >= sizeof base) continue;
		snprintf(base, sizeof base, "%.*s", (int)(blen - 17), e->d_name);
		ok = bbm_join_path(from, sizeof from, aside, e->d_name) < (int)sizeof from &&
			snprintf(leaf, sizeof leaf, BBP_BACKUP_NAME_FMT, ++max_seq, "restore", now > 0 ? now : 1,
				bbm_kind_ext(base)) < (int)sizeof leaf &&
			bbm_join_path(to, sizeof to, group, leaf) < (int)sizeof to &&
			bbfs_rename(from, to) == BBFS_OK;
	}
	closedir(d);
	return bbg_fence() && ok;
}

bbm_sync bbm_family_resync(const bbm_family *family)
{
	if (!family || !family->dest || !bbm_family_recover(family->dest, family->backup_group)) return BBM_SYNC_FAILED;
	walk_t w = {.family = family, .stage = family->dest, .mode = MODE_FAMILY_CHECK};
	bbm_sync result = BBM_SYNC_FAILED;
	bool from_fallback = false;
	bbg_game g;
	backup_group(&w);
	if (!family_game(&g, family) || bbg_open_dir(&g, family->dest, &w.dir) != BBG_DIR_OURS) goto done;
	if (!bbm_load_verified_receipt(family->dest, true, &w.rd, NULL, &from_fallback)) goto done;
	snprintf(w.owner_tag, sizeof w.owner_tag, "%s", w.rd.owner_tag);
	if (!bbm_buf_printf(&w.note, "BBMOVE3\nO %s\n", w.owner_tag)) goto done;
	if (!walk_all(&w)) {                       /* replaces each changed file in place (bbg_replace_file_from) */
		result = w.deferred ? BBM_SYNC_DEFERRED : BBM_SYNC_FAILED;
		goto done;
	}
	for (unsigned i = 0; i < w.rd.record_count; i++)
		if (!w.rd.records[i].seen) w.changed = true;
	if (!bbm_finalize_receipt_buf(&w.note, &w.rd.ring, BBM_FAMILY_NOTE_MIN) ||
	    !bbm_receipt_bytes_ok(&w.note, w.owner_tag))
		goto done;
	if (w.changed || from_fallback) {
		char aside[SAFE_PATH_CAP];
		bbg_result r = aside_dir(aside, sizeof aside, w.group) ?
			bbg_replace_file(&w.dir, BBM_RECEIPT, w.note.data, w.note.len, aside) : BBG_FAILED;
		result = r == BBG_OK ? BBM_SYNC_UPDATED : sync_of(r);
		if (result == BBM_SYNC_UPDATED && !promote_replaced(w.group)) result = BBM_SYNC_FAILED;
	} else {
		result = BBM_SYNC_CLEAN;
	}
done:
	walk_free(&w);
	return result;
}

static bool config_entry_is_game(const char *name)
{
	char base[128];
	if (name[0] == '.' || !bbm_strip_recovery_suffix(name, base, sizeof base)) return false;
	return has_suffix(base, ".ini") && !has_suffix(base, "-settings.ini") &&
		!has_suffix(base, "-controls.ini") && strchr(base, '-') != NULL;
}

typedef struct { bool (*filter)(const char *, void *); void *ctx; bool found; } dir_hit_ctx;
static bool dir_hit_cb(const char *name, bool is_dir, uint64_t size, void *ctx)
{
	(void)is_dir; (void)size;
	dir_hit_ctx *d = ctx;
	if (!d->filter || d->filter(name, d->ctx)) { d->found = true; return false; }
	return true;
}

static bbp_legacy_result dir_has_entry(const char *path, bool (*filter)(const char *, void *), void *ctx)
{
	if (bbm_batch_cache_active()) {
		dir_hit_ctx h = {filter, ctx, false};
		return !bbm_cache_visit(path, dir_hit_cb, &h) ? BBP_LEGACY_UNREADABLE :
			h.found ? BBP_LEGACY_PRESENT : BBP_LEGACY_CLEAR;
	}
	DIR *dir = opendir(path);
	if (!dir) return errno == ENOENT ? BBP_LEGACY_CLEAR : BBP_LEGACY_UNREADABLE;
	bbp_legacy_result result = BBP_LEGACY_CLEAR;
	for (;;) {
		errno = 0;
		struct dirent *entry = readdir(dir);
		if (!entry) { if (errno) result = BBP_LEGACY_UNREADABLE; break; }
		if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
		if (!filter || filter(entry->d_name, ctx)) { result = BBP_LEGACY_PRESENT; break; }
	}
	closedir(dir);
	return result;
}

static bool filter_config_game(const char *name, void *ctx) { (void)ctx; return config_entry_is_game(name); }
static bool filter_saves_entry(const char *name, void *ctx) { (void)ctx; return !has_suffix(name, ".rom-owner"); }
typedef struct { const char *sys; bool check_config; } backup_filter_ctx;

static bool filter_backup_system(const char *name, void *ctx)
{
	const backup_filter_ctx *b = ctx;
	if (name[0] == '.') return false;
	size_t sl = strlen(b->sys);
	if (!strncasecmp(name, b->sys, sl) && name[sl] == '-') return true;
	return b->check_config && (!strncasecmp(name, "gb3-", 4) || !strncasecmp(name, "gb4-", 4) ||
		!strncasecmp(name, "gb2-", 4) || !strncasecmp(name, "gbs-", 4));
}

bbp_legacy_result bbm_system_has_legacy(const char *system_id, bool check_config)
{
	static const bbp_kind folders[] = {
		BBP_FOLDER_SAVES, BBP_FOLDER_STATES, BBP_FOLDER_GAMES, BBP_FOLDER_CHEATS
	};
	if (!system_id || !*system_id) return BBP_LEGACY_UNREADABLE;
	bbp_game g = {.system = system_id};
	for (unsigned i = 0; i < sizeof folders / sizeof folders[0]; i++) {
		char dir[SAFE_PATH_CAP];
		int n = bbp_path(dir, sizeof dir, folders[i], &g, 0, NULL);
		if (n < 0 || n >= (int)sizeof dir) return BBP_LEGACY_UNREADABLE;
		bbp_legacy_result r = dir_has_entry(dir, folders[i] == BBP_FOLDER_SAVES ? filter_saves_entry : NULL, NULL);
		if (r != BBP_LEGACY_CLEAR) return r;
	}
	if (check_config) {
		bbp_legacy_result r = dir_has_entry(BBP_CONFIG_DIR, filter_config_game, NULL);
		if (r != BBP_LEGACY_CLEAR) return r;
	}
	backup_filter_ctx bctx = {.sys = system_id, .check_config = check_config};
	return dir_has_entry(BBP_BACKUPS_DIR, filter_backup_system, &bctx);
}
bool bbm_receipt_first_move_only(const char *folder)
{
	bbm_receipt_data rd;
	memset(&rd, 0, sizeof rd);
	if (!bbm_load_verified_receipt(folder, false, &rd, NULL, NULL)) return false;
	bool first = rd.first_move && rd.record_count > 0;
	bbm_receipt_free(&rd);
	return first;
}

bool bbm_count_receipt(const char *folder, bool is_family, unsigned *files_out)
{
	bb_move_plan plan;
	if (files_out) *files_out = 0;
	if (!bbm_load_verified_receipt(folder, is_family, NULL, &plan, NULL)) return false;
	if (files_out) *files_out = plan.files;
	return true;
}

bool bbm_plan_route(const bbp_folder_owner *owner, bbp_legacy_result (*check_legacy)(void *),
	void *legacy_context, bb_move_plan *out)
{
	if (out) memset(out, 0, sizeof *out);
	if (!owner || !owner->move || !out) return false;
	char receipts[BBG_PATH]; bool pending = false;
	int counted = bbp_count_owner(owner, receipts, &pending);   /* the one classification, counting mode */
	if (counted < 0) return false;
	if (counted > 0) {
		if (!bbm_load_verified_receipt(receipts, false, NULL, out, NULL)) return false;
		if (pending) out->pending = out->receipted;          /* the batch still runs this game */
		return true;
	}
	if (check_legacy) {
		bbp_legacy_result legacy = check_legacy(legacy_context);
		if (legacy == BBP_LEGACY_UNREADABLE) return false;
		out->retained = legacy == BBP_LEGACY_PRESENT && owner->move_ok && !owner->move_ok(legacy_context);
		if (legacy == BBP_LEGACY_CLEAR || out->retained) return true;
	}
	walk_t w = {.game = owner->move, .stage = BB_PROGRESS_ROOT "/plan", .mode = MODE_MEASURE, .plan = out};
	bool ok = walk_all(&w);
	walk_free(&w);
	if (!ok) memset(out, 0, sizeof *out);
	return ok;
}

static bbp_legacy_result plan_two_keys(void *aliases) { return bbp_legacy_progress(aliases, 2); }

bool bbm_plan_key_family(const bbp_folder_owner *owner, const bbp_game *game, const char *legacy_key, bb_move_plan *out)
{
	if (!owner || !game || !out) return false;
	bbp_game aliases[] = {*game, *game};
	aliases[1].key = legacy_key;
	return bbm_plan_route(owner, plan_two_keys, aliases, out);
}

bool bbm_plan_game(const bbp_folder_owner *owner, const bbm_game *game, unsigned *planned, unsigned *receipted)
{
	if (planned) *planned = 0;
	if (receipted) *receipted = 0;
	if (!owner || !game) return false;
	bbp_folder_owner spec = *owner;
	spec.move = game;
	bb_move_plan plan;
	if (!bbm_plan_route(&spec, NULL, NULL, &plan)) return false;
	if (planned) *planned = plan.files;
	if (receipted) *receipted = plan.receipted;
	return true;
}

bool bbm_plan_family_info(const bbm_family *family, bb_move_plan *out)
{
	if (out) memset(out, 0, sizeof *out);
	if (!family || !out) return false;
	bbg_game g;
	if (family_game(&g, family)) {
		bbg_result pr = bbp_family_state(&g);
		if (pr != BBG_OK && pr != BBG_ABSENT) return false;
	}
	if (bbm_load_verified_receipt(family->dest, true, NULL, out, NULL)) return true;
	if (bbm_dir_is_populated(family->dest)) return false;
	walk_t w = {.family = family, .stage = family->dest, .mode = MODE_MEASURE, .plan = out};
	bool ok = walk_all(&w);
	walk_free(&w);
	if (!ok) { memset(out, 0, sizeof *out); return false; }
	return true;
}

bool bbm_plan_family(const bbm_family *family, unsigned *planned, unsigned *receipted)
{
	if (planned) *planned = 0;
	if (receipted) *receipted = 0;
	bb_move_plan plan;
	if (!bbm_plan_family_info(family, &plan)) return false;
	if (planned) *planned = plan.files;
	if (receipted) *receipted = plan.receipted;
	return true;
}
#endif
