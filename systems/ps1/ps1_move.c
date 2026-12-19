/* PlayStation per-game folder identity, legacy proof, mover callbacks, and
 * route selection. Cold menu-tail code: built for size. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#pragma GCC optimize("Oz")
#include "ps1_move.h"
#if BB_PS1_FOLDERS && !defined(BB_USE_FOLDERS_MODULE)
#include "ps1_move_inv.h"
#include "bb_progress_owner.h"
#include "bb_setup.h"
#ifdef BB_RESIDENT_MODULE_BUILD
#define MENU_GENERATION() bb_menu_saves_generation()
#define MENU_CLEAR(g) bb_menu_saves_clear(g)
#else
bool bb_menu_saves_clear(unsigned generation) __attribute__((weak));
#define MENU_CLEAR(g) (!bb_menu_saves_clear || bb_menu_saves_clear(g))
unsigned bb_menu_saves_generation(void) __attribute__((weak));   /* bb_setup.c; host suites without Setup: none */
#define MENU_GENERATION() (bb_menu_saves_generation ? bb_menu_saves_generation() : 0u)
#endif
#include "app_log.h"
#include "app_paths.h"
#include "ps1_progress_paths.h"
#include "bb_progress_files.h"
#include "bb_slots.h"
#include "cold_code.h"
#include "history.h"
#include "safefile.h"
#include "bb_gen.h"
#include "saveid.h"
#include "question_text.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#if defined(__3DS__) && !defined(BB_RESIDENT_MODULE_BUILD)
BB_MENU_OBJECT_TEXT_CONST;
#endif
#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#endif

static uint32_t name_hash_b(const char *s)
{
	uint32_t h = 5381u;   /* djb2 */
	for (; *s; s++)
		h = h * 33u + (unsigned char)*s;
	return h;
}

int ps1_backup_group_path(char *out, size_t cap, const char *backup_key)
{
	if (!out || !cap || !backup_key || !*backup_key)
		return -1;
	bbp_game g = {.system = "ps1", .key = backup_key, .progress_dir = BB_PROGRESS_ROOT "/PlayStation"};
	return bbp_path(out, cap, BBP_BACKUP_GROUP, &g, 0, NULL);
}

static bool loose_key_valid(const char *key)
{
	if (!key || !*key)
		return false;
	size_t len = strlen(key);
	if (key[len - 1] == ' ' || key[len - 1] == '.')
		return false;
	for (const unsigned char *p = (const unsigned char *)key; *p; p++)   /* UTF-8 names (0.9.5 saves them) are fine */
		if (*p < 0x20 || *p == 0x7f || strchr("\\/:*?\"<>|~", *p))
			return false;
	return true;
}

/* Exact family: "key" or "key.<ext>" */
static bool exact_family_entry(const char *name, const char *key)
{
	size_t len = strlen(key);
	return !strncasecmp(name, key, len) && (!name[len] || name[len] == '.');
}

enum { PS1_ITEMS = 8 + BB_SLOTS * 2 };   /* card, Continue + picture, postcards + pictures, settings, four cheat files */

typedef struct {
	char save_name[sizeof(((ps1_identity_t *)0)->save_name)];
	uint64_t present_mask;
	uint64_t seen_primary, seen_bak; /* which exact files of each listed item the inventory saw */
	uint64_t primary_size[PS1_ITEMS], bak_size[PS1_ITEMS];
	bool filter_present; /* true on initial move (skip provably absent slots); false on resync */
	bool scan_valid, scan_uncertain;
} ps1_item_ctx_t;

typedef struct {
	const ps1_identity_t *id;
	unsigned scan_dir; /* PS1_DIR_SAVES..PS1_DIR_BACKUPS during scan */
	bool own_present;
	bool unreadable;
	bool journal;   /* a postcard Toss journal of this game boot could not finish */
	bool has_old_ring;
	bool precomputed;
	bool scan_uncertain;
	uint64_t present_mask;
	uint64_t seen_primary, seen_bak; /* per item: the file itself / its .bak was seen (the per-file check) */
	uint64_t *target_mask; /* optional pointer into ps1_item_ctx_t.present_mask */
	uint64_t *target_primary, *target_bak;
	bool *target_filter;   /* optional pointer into ps1_item_ctx_t.filter_present */
	ps1_item_ctx_t *target_items;
} ps1_legacy_ctx_t;

/* Strip a single trailing recovery/stage suffix (.bak, .tmp, .bad, .bad2, .bad3, .rep). */
static void strip_recovery_sfx(const char *in, char *out, size_t cap)
{
	static const char *const sfxs[] = {".bak", ".tmp", ".bad3", ".bad2", ".bad", ".rep"};
	snprintf(out, cap, "%s", in);
	size_t n = strlen(out);
	for (unsigned i = 0; i < sizeof sfxs / sizeof sfxs[0]; i++) {
		size_t fl = strlen(sfxs[i]);
		if (n > fl && !strcasecmp(out + n - fl, sfxs[i])) {
			out[n - fl] = 0;
			return;
		}
	}
}

/* Map a flat filename in dir_idx to its ps1_move_item raw index (0..47), or -1 if not a movable slot. */
static int match_item_slot(const ps1_legacy_ctx_t *ctx, unsigned dir_idx, const char *name)
{
	char base[512];
	strip_recovery_sfx(name, base, sizeof base);
	size_t kl = strlen(ctx->id->save_name);
	if (dir_idx == PS1_DIR_SAVES) {
		return !strncasecmp(base, ctx->id->save_name, kl) && !strcasecmp(base + kl, ".srm") ? 0 : -1;
	}
	if (strncasecmp(base, ctx->id->save_name, kl))
		return -1;
	const char *ext = base + kl;
	if (dir_idx == PS1_DIR_STATES) {
		if (!strcasecmp(ext, BBP_LOOSE_AUTO_EXT))
			return 1;
		if (!strcasecmp(ext, BBP_LOOSE_AUTO_EXT ".thm"))
			return 2;
		if (!strncasecmp(ext, ".st", 3) && ext[3] >= '0' && ext[3] <= '9') {
			const char *p = ext + 3;
			unsigned slot = (unsigned)(*p++ - '0');
			if (slot && *p >= '0' && *p <= '9')
				slot = slot * 10u + (unsigned)(*p++ - '0');
			if (slot < BB_SLOTS) {
				if (!*p)
					return (int)(3 + slot * 2);
				if (!strcasecmp(p, ".thm"))
					return (int)(3 + slot * 2 + 1);
			}
		}
		return -1;
	}
	if (dir_idx == PS1_DIR_GAMES)
		return !strcasecmp(ext, ".ini") ? (int)(3 + BB_SLOTS * 2) : -1;
	if (dir_idx == PS1_DIR_CHEATS) {
		if (!strcasecmp(ext, ".cht")) return (int)(4 + BB_SLOTS * 2);
		if (!strcasecmp(ext, ".txt")) return (int)(5 + BB_SLOTS * 2);
		if (!strcasecmp(ext, ".codes")) return (int)(6 + BB_SLOTS * 2);
		if (!strcasecmp(ext, ".on")) return (int)(7 + BB_SLOTS * 2);
	}
	return -1;
}

/* An item seen on the card: any of its names (present_mask), and which exact file it was (the file itself, or its
 * .bak), so the move can check each file it was told about. Other recovery names (.tmp, .bad, .rep) defer the move. */
static void mark_item(ps1_legacy_ctx_t *ctx, int idx, const char *name)
{
	if (idx < 0 || idx >= 64)
		return;
	uint64_t bit = UINT64_C(1) << (unsigned)idx;
	char base[512];
	strip_recovery_sfx(name, base, sizeof base);
	size_t nl = strlen(name), bl = strlen(base);
	ctx->present_mask |= bit;
	if (nl == bl)
		ctx->seen_primary |= bit;
	else if (!strcasecmp(name + bl, ".bak"))
		ctx->seen_bak |= bit;
}

/* The save name's own files ("<name>" or "<name>.<ext>"): another name's files are another game's, as in 0.9.5. */
static void eval_legacy_entry(ps1_legacy_ctx_t *ctx, unsigned dir_idx, const char *name)
{
	if (!exact_family_entry(name, ctx->id->save_name))
		return;
	/* saveid's owner record (<name>.id, its .bak or .tmp) names the game; it is no progress (a fresh game's first
	 * launch writes it before the route: the game is still one with nothing on the card) */
	size_t nl = strlen(ctx->id->save_name);
	if (dir_idx == PS1_DIR_SAVES && (!strcasecmp(name + nl, ".id") || !strcasecmp(name + nl, ".id.bak") ||
	    !strcasecmp(name + nl, ".id.tmp")))
		return;
	ctx->own_present = true;
	ctx->journal |= dir_idx == PS1_DIR_STATES && ps1_toss_journal(name);
	if (dir_idx == PS1_DIR_BACKUPS)
		ctx->has_old_ring = true;
	else
		mark_item(ctx, match_item_slot(ctx, dir_idx, name), name);
}

static bbp_scan_result visit_ps1_legacy(const char *name, bbp_scan_type type, uint64_t size, void *data)
{
	ps1_legacy_ctx_t *ctx = data;
	/* Record per-slot sizes & uncertainty during fresh launch scans so resync can skip re-listing the 4 flat dirs. */
	if (ctx->target_items && !ctx->precomputed && ctx->scan_dir < PS1_DIR_BACKUPS &&
	    exact_family_entry(name, ctx->id->save_name)) {
		size_t nl = strlen(ctx->id->save_name);
		bool is_id = ctx->scan_dir == PS1_DIR_SAVES && (!strcasecmp(name + nl, ".id") ||
			!strcasecmp(name + nl, ".id.bak") || !strcasecmp(name + nl, ".id.tmp"));
		if (!is_id) {
			if (type != BBP_SCAN_FILE) {
				ctx->scan_uncertain = true;
			} else {
#if !defined(__3DS__) && !(defined(BB_RESIDENT_MODULE_BUILD) && defined(__arm__))
				if (strncmp(name, ctx->id->save_name, nl) != 0) ctx->scan_uncertain = true;
				size = UINT64_MAX;
#endif
				int idx = match_item_slot(ctx, ctx->scan_dir, name);
				char base[512];
				strip_recovery_sfx(name, base, sizeof base);
				size_t fl = strlen(name), bl = strlen(base);
				if (idx < 0 || idx >= PS1_ITEMS) {
					ctx->scan_uncertain = true;
				} else {
					uint64_t bit = UINT64_C(1) << (unsigned)idx;
					if (fl == bl) {
						if (ctx->seen_primary & bit) ctx->scan_uncertain = true;
						else ctx->target_items->primary_size[idx] = size;
					} else if (!strcasecmp(name + bl, ".bak")) {
						if (ctx->seen_bak & bit) ctx->scan_uncertain = true;
						else ctx->target_items->bak_size[idx] = size;
					} else {
						ctx->scan_uncertain = true;   /* .tmp / .bad* / .rep: fall back to full recovery check */
					}
				}
			}
		}
	}
	/* Old progress is files, except the backup rings. On a FAT card "saves" is also the folder layout's "Saves":
	 * its system and Backups folders are listed here and are no old file (as in the inventory's own scan). */
	if (type == BBP_SCAN_DIRECTORY && ctx->scan_dir != PS1_DIR_BACKUPS &&
	    (ctx->scan_dir != PS1_DIR_STATES || !ps1_toss_journal(name)))
		return BBP_SCAN_COMPLETE;
	eval_legacy_entry(ctx, ctx->scan_dir, name);
	return BBP_SCAN_COMPLETE;
}

static void init_legacy_ctx(ps1_legacy_ctx_t *ctx, const ps1_identity_t *id)
{
	memset(ctx, 0, sizeof *ctx);
	ctx->id = id;
}

static void eval_legacy_from_inv(ps1_legacy_ctx_t *ctx, const ps1_legacy_inv_t *inv)
{
	ctx->own_present = ctx->unreadable = ctx->journal = ctx->has_old_ring = false;
	ctx->present_mask = ctx->seen_primary = ctx->seen_bak = 0;
	if (!loose_key_valid(ctx->id->save_name) || inv->unreadable) {
		ctx->unreadable = true;
		return;
	}
	for (unsigned i = 0; i < inv->nfiles; i++)
		eval_legacy_entry(ctx, inv->files[i].dir, inv->files[i].name);
	ctx->precomputed = true;
}

static bbp_legacy_result ps1_check_legacy(void *context)
{
	ps1_legacy_ctx_t *ctx = context;
	if (!ctx->precomputed) {
		ctx->own_present = ctx->unreadable = ctx->journal = ctx->has_old_ring = ctx->scan_uncertain = false;
		ctx->present_mask = ctx->seen_primary = ctx->seen_bak = 0;
		if (ctx->target_items) ctx->target_items->scan_valid = ctx->target_items->scan_uncertain = false;
		if (!loose_key_valid(ctx->id->save_name)) {
			ctx->unreadable = true;
			return BBP_LEGACY_UNREADABLE;
		}
		static const char *const dirs[PS1_DIR_COUNT] = {
			BBP_SAVES_DIR, BBP_STATES_DIR, BBP_GAMES_DIR, BBP_CHEATS_DIR, BBP_BACKUPS_DIR
		};
		for (unsigned i = 0; i < PS1_DIR_COUNT; i++) {
			ctx->scan_dir = i;
			if (bbp_scan_directory(dirs[i], visit_ps1_legacy, ctx, 32, NULL) == BBP_SCAN_UNREADABLE) {
				ctx->unreadable = true;
				return BBP_LEGACY_UNREADABLE;
			}
		}
	}
	if (ctx->target_mask)
		*ctx->target_mask = ctx->present_mask;
	if (ctx->target_primary)
		*ctx->target_primary = ctx->seen_primary;
	if (ctx->target_bak)
		*ctx->target_bak = ctx->seen_bak;
	if (ctx->target_filter && !ctx->unreadable)
		*ctx->target_filter = true;
	if (!ctx->precomputed && !ctx->unreadable && ctx->target_items) {
		ctx->target_items->scan_valid = true;
		ctx->target_items->scan_uncertain = ctx->scan_uncertain;
	}
	if (ctx->unreadable)
		return BBP_LEGACY_UNREADABLE;
	return ctx->own_present ? BBP_LEGACY_PRESENT : BBP_LEGACY_CLEAR;
}

/* The first move waits (the game plays its 0.9.5 files) while a 0.9.5 Start over or postcard Toss of the game is
 * unfinished: their journals hold Continue or postcard bytes the copy cannot carry as they are. */
static bool ps1_move_ok(void *context)
{
	const ps1_legacy_ctx_t *ctx = context;
	char record[SAFE_PATH_CAP];
	struct stat st;
	if (ctx->unreadable || ctx->journal)
		return false;
	if (!ctx->has_old_ring)
		return true;
	if (snprintf(record, sizeof record, "%s/%s/.start-over", BBP_BACKUPS_DIR, ctx->id->save_name) >= (int)sizeof record)
		return false;
	return stat(record, &st) && errno == ENOENT;
}

/* ---- PlayStation mover file list (deterministic, fixed order, optional present-mask filter) ----------------- */

static bool ps1_raw_move_item(unsigned raw, char *from, size_t from_cap, char *rel, size_t rel_cap,
	const ps1_item_ctx_t *ctx)
{
	/* Keep the fixed paths in inventory-bit order. Only postcards need a slot number. */
	static const struct { const char *source, *dest; } fixed[] = {
		{BBP_SAVES_DIR "/%s.srm", "Slot 1/Memory card 1.mcr"},
		{BBP_STATES_DIR "/%s" BBP_LOOSE_AUTO_EXT, "Slot 1/Continue.state"},
		{BBP_STATES_DIR "/%s" BBP_LOOSE_AUTO_EXT ".thm", "Slot 1/Continue.state.thm"},
		{BBP_LOOSE_SETTINGS_FMT, "Settings.ini"},
		{BBP_CHEATS_DIR "/%s.cht", "Cheats.cht"},
		{BBP_CHEATS_DIR "/%s.txt", "Cheats.txt"},
		{BBP_CHEATS_DIR "/%s.codes", "Slot 1/Cheats on.ini"},
		{BBP_CHEATS_DIR "/%s.on", "Slot 1/Cheats on.legacy"},
	};
	if (raw >= PS1_ITEMS) return false;
	int a, b;
	if (raw >= 3 && raw < 3 + BB_SLOTS * 2) {
		unsigned slot = (raw - 3) / 2;
		const char *suffix = (raw - 3) & 1u ? ".thm" : "";
		a = snprintf(from, from_cap, BBP_STATES_DIR "/%s.st%u%s", ctx->save_name, slot, suffix);
		b = snprintf(rel, rel_cap, "Slot 1/Postcard %u.state%s", slot + 1u, suffix);
	} else {
		unsigned i = raw < 3 ? raw : raw - BB_SLOTS * 2;
		a = snprintf(from, from_cap, fixed[i].source, ctx->save_name);
		b = snprintf(rel, rel_cap, "%s", fixed[i].dest);
	}
	return a >= 0 && (size_t)a < from_cap && b >= 0 && (size_t)b < rel_cap;
}

/* Every old path of the game (each item, its .bak, its backup ring's entries) fits a receipt line and the save
 * name was not cut: otherwise the game is never moved and keeps its 0.9.5 files. The Setup owner
 * scan and the launch reader hold names of the same size (ps1_inv_id_t, ps1_identity_t). */
static bool ps1_names_fit(const char *save_name)
{
	ps1_item_ctx_t ctx = {0};
	char from[SAFE_PATH_CAP], rel[160];
	size_t n = strlen(save_name);
	if (n + 1 >= sizeof ctx.save_name) return false;
	memcpy(ctx.save_name, save_name, n + 1);
	for (unsigned raw = 0; raw < PS1_ITEMS; raw++)
		if (!ps1_raw_move_item(raw, from, sizeof from, rel, sizeof rel, &ctx) || strlen(from) + 5 > SAFE_PATH_CAP)
			return false;
	/* a ring entry: backups/<name>/<sequence kind time ext>.thm (BBP_BACKUP_NAME_FMT) */
	return strlen(BBP_BACKUPS_DIR) + n + 96 < SAFE_PATH_CAP;
}

/* The list index -> the fixed item number (the first move lists only the items its inventory saw). */
static bool item_raw(const ps1_item_ctx_t *ctx, unsigned index, unsigned *raw)
{
	*raw = index;
	if (!ctx->filter_present)
		return true;
	unsigned total = PS1_ITEMS, seen = 0;
	for (unsigned r = 0; r < total && r < 64; r++) {
		if (!(ctx->present_mask & (UINT64_C(1) << r)))
			continue;
		if (seen++ == index) {
			*raw = r;
			return true;
		}
	}
	return false;
}

/* bbm_game.item_seen: on the first move, whether the inventory saw item index's file itself (bak false) or its .bak
 * (bak true): each such file must be carried, or nothing is published. */
static bool ps1_item_seen(unsigned index, bool bak, const void *context)
{
	const ps1_item_ctx_t *ctx = context;
	unsigned raw;
	if (!ctx->filter_present || !item_raw(ctx, index, &raw) || raw >= 64)
		return false;
	return ((bak ? ctx->seen_bak : ctx->seen_primary) >> raw) & 1u;
}

static int ps1_item_scanned(unsigned index, bool bak, uint64_t *size_out, const void *context)
{
	const ps1_item_ctx_t *ctx = context;
	unsigned raw;
	if (!ctx->scan_valid || ctx->scan_uncertain)
		return -1;
	if (!item_raw(ctx, index, &raw) || raw >= PS1_ITEMS) {
		if (size_out) *size_out = 0;
		return 0;
	}
	bool here = (((bak ? ctx->seen_bak : ctx->seen_primary) >> raw) & 1u) != 0;
	if (size_out) *size_out = here ? (bak ? ctx->bak_size[raw] : ctx->primary_size[raw]) : 0;
	return here ? 1 : 0;
}

/* bbm_game.fresh_item: this game's files in its four old folders as one listing
 * of each gives them now (never the batch cache), whether the inventory saw them or not, so a postcard or card that came
 * after the inventory stops the first move before its receipt. Index 0 lists; each file once, a lone .bak under its
 * primary's name, the name spelled as the move's own list spells it. One listing per folder, no probe per name. */
static char (*fresh_files)[SAFE_PATH_CAP] BB_LATE_BSS;
static unsigned fresh_count BB_LATE_BSS;

static bool fresh_list(const ps1_item_ctx_t *ctx)
{
	free(fresh_files);
	fresh_files = NULL;
	fresh_count = 0;
	enum { MAX = PS1_ITEMS };
	char (*names)[SAFE_PATH_CAP] = malloc(MAX * SAFE_PATH_CAP);
	char rel[160];
	fresh_files = malloc(MAX * SAFE_PATH_CAP);
	unsigned n = 0;
	while (names && n < MAX && ps1_raw_move_item(n, names[n], SAFE_PATH_CAP, rel, sizeof rel, ctx))
		n++;
	static const char *const dirs[] = {BBP_SAVES_DIR, BBP_STATES_DIR, BBP_GAMES_DIR, BBP_CHEATS_DIR};
	bool ok = names && fresh_files;
	for (unsigned d = 0; ok && d < sizeof dirs / sizeof *dirs; d++) {
		DIR *dir = opendir(dirs[d]);
		if (!dir) {
			ok = errno == ENOENT;
			continue;
		}
		size_t dl = strlen(dirs[d]);
		for (struct dirent *e;;) {
			errno = 0;
			if (!(e = readdir(dir))) {
				ok = !errno;
				break;
			}
			size_t el = strlen(e->d_name), bl = el > 4 && !strcasecmp(e->d_name + el - 4, ".bak") ? el - 4 : el;
			for (unsigned i = 0; i < n; i++) {
				const char *c = names[i];
				if (strncmp(c, dirs[d], dl) || c[dl] != '/' || strlen(c + dl + 1) != bl || strncasecmp(c + dl + 1, e->d_name, bl))
					continue;
				unsigned k = 0;
				while (k < fresh_count && strcmp(fresh_files[k], c)) k++;
				if (k == fresh_count)
					memcpy(fresh_files[fresh_count++], c, strlen(c) + 1);
				break;
			}
		}
		if (closedir(dir))
			ok = false;
	}
	free(names);
	return ok;
}

static bool ps1_fresh_item(unsigned index, char *from, size_t from_cap, char *rel, size_t rel_cap, void *context)
{
	if (!index && !fresh_list(context))
		fresh_count = 0;   /* a listing that failed lists nothing: every carried file then differs, the move stops */
	if (index >= fresh_count || strlen(fresh_files[index]) >= from_cap) {
		free(fresh_files);
		fresh_files = NULL;
		fresh_count = 0;
		return false;
	}
	memcpy(from, fresh_files[index], strlen(fresh_files[index]) + 1);
	if (rel_cap)
		rel[0] = 0;
	return true;
}

bool ps1_move_item(unsigned index, char *from, size_t from_cap, char *rel, size_t rel_cap, void *context)
{
	const ps1_item_ctx_t *ctx = context;
	unsigned raw;
	return item_raw(ctx, index, &raw) && ps1_raw_move_item(raw, from, from_cap, rel, rel_cap, ctx);
}

/* The game's one 0.9.5 backup ring (backups/<save name>), its card copies carried under the name the moved card's
 * reader looks for (ps1_card_backup_ext: ".srm" -> ".Memory card 1"). */
static bool ps1_ring_source(unsigned index, char *dir, size_t cap, bbm_ring_rename *rename, const void *context)
{
	const ps1_item_ctx_t *items = context;
	if (index)
		return false;
	int n = snprintf(dir, cap, "%s/%s", BBP_BACKUPS_DIR, items->save_name);
	if (n < 0 || (size_t)n >= cap) dir[0] = 0;
	snprintf(rename->from, sizeof rename->from, ".srm");
	ps1_card_backup_ext(rename->to, "Memory card 1.mcr");
	return true;
}

/* ---- the game's owner: its released save name ------------------------------------- */

#define PS1_RECORD_PREFIX "ps1:"

/* A save name the folder layout can hold: one game.id the generations keep whole (BBG_STRONG_MAX bytes) and old
 * paths that fit a receipt line. Any other name keeps its 0.9.5 files (the route says LEGACY). */
bool ps1_identity_for_name(const char *save_name, ps1_identity_t *id)
{
	memset(id, 0, sizeof *id);
	size_t n = save_name ? strlen(save_name) : 0;
	if (!n || n >= sizeof id->save_name)
		return false;
	memcpy(id->save_name, save_name, n + 1);
	snprintf(id->title, sizeof id->title, "%.255s", save_name);
	if (sizeof PS1_RECORD_PREFIX - 1 + n > BBG_STRONG_MAX || !loose_key_valid(save_name) || !ps1_names_fit(save_name))
		return true;   /* no tag: never moved */
	uint32_t a = ps1_save_name_hash(save_name), b = name_hash_b(save_name);
	snprintf(id->tag, sizeof id->tag, PS1_FOLDER_TAG_FMT, (unsigned)a);
	snprintf(id->backup_key, sizeof id->backup_key, "PS1-%08X-%08X", (unsigned)a, (unsigned)b);
	if (ps1_backup_group_path(id->backup_group, sizeof id->backup_group, id->backup_key) <= 0) {
		id->tag[0] = id->backup_key[0] = id->backup_group[0] = 0;
		return false;
	}
	return true;
}

int ps1_owner_record_format(const ps1_identity_t *id, char *out, size_t cap)
{
	int n = id && id->save_name[0] ? snprintf(out, cap, PS1_RECORD_PREFIX "%s", id->save_name) : -1;
	return n > 0 && (size_t)n < cap && n <= BBG_STRONG_MAX ? n : -1;
}

typedef struct {
	char record[BBG_STRONG_MAX + 1];
	int record_len;
	ps1_identity_t *id;
	ps1_legacy_ctx_t legacy;
	ps1_item_ctx_t items;
	bbp_game old_ring;
	bbm_game move;
	bbp_folder_owner owner;
} ps1_route_ctx_t;

/* A folder is this game's when its game.id holds exactly this game's record: another length or other bytes are
 * another game's (two files with one save name are one game, as their 0.9.5 saves were). */
static bbp_owner_result record_check(const char *path, const char *record, int len)
{
	char got[BBG_STRONG_MAX + 2];
	FILE *f = path && !safe_read_cancelled(NULL) ? fopen(path, "rb") : NULL;
	if (!f)
		return BBP_OWNER_UNREADABLE;
	size_t n = safe_read_cancelled(NULL) ? 0 : fread(got, 1, sizeof got, f);
	bool error = ferror(f) != 0;
	if (fclose(f) || error)
		return BBP_OWNER_UNREADABLE;
	return n == (size_t)len && !memcmp(got, record, n) ? BBP_OWNER_MATCH : BBP_OWNER_OTHER;
}

bbp_owner_result ps1_owner_verify(const char *path, void *context)
{
	const ps1_route_ctx_t *rc = context;
	return record_check(path, rc->record, rc->record_len);
}

#ifndef __3DS__
/* Host fixtures: one game.id against an identity's record. */
bbp_owner_result ps1_owner_check(const char *path, ps1_identity_t *id)
{
	char record[BBG_STRONG_MAX + 1];
	int len = ps1_owner_record_format(id, record, sizeof record);
	return len > 0 ? record_check(path, record, len) : BBP_OWNER_UNREADABLE;
}
#endif

static bool ps1_init_route_ctx(ps1_route_ctx_t *rc, ps1_identity_t *id,
	uint64_t (*free_bytes)(void),
	void (*progress)(unsigned done, unsigned total, void *ctx), void *progress_ctx)
{
	rc->record_len = ps1_owner_record_format(id, rc->record, sizeof rc->record);
	if (rc->record_len <= 0 || !id->tag[0])
		return false;
	rc->id = id;
	init_legacy_ctx(&rc->legacy, id);
	rc->legacy.target_mask = &rc->items.present_mask;
	rc->legacy.target_primary = &rc->items.seen_primary;
	rc->legacy.target_bak = &rc->items.seen_bak;
	rc->legacy.target_filter = &rc->items.filter_present;
	rc->legacy.target_items = &rc->items;
	snprintf(rc->items.save_name, sizeof rc->items.save_name, "%s", id->save_name);
	/* the base's backup group needs a generated key: the old ring itself is found by the save name (ps1_ring_source) */
	rc->old_ring = (bbp_game){.system = "ps1", .key = id->backup_key};
	rc->move = (bbm_game){
		.old = &rc->old_ring,
		.free_bytes = free_bytes,
		.progress = progress,
		.progress_context = progress_ctx,
		.item = ps1_move_item,
		.item_scanned = ps1_item_scanned,
		.resync_fast_cache = true,
		.ring_source = ps1_ring_source,
		.item_seen = ps1_item_seen,
		.fresh_item = ps1_fresh_item,
		.item_context = &rc->items,
		.item_context_bytes = sizeof rc->items,
	};
	rc->owner = (bbp_folder_owner){
		.system_folder = "PlayStation",
		.title = id->title,
		.tag = id->tag,
		.owner_record = rc->record,
		.owner_bytes = (size_t)rc->record_len,
		.verify = ps1_owner_verify,
		.context = rc,
		.move = &rc->move,
		.move_ok = ps1_move_ok,
		.settled_plays = true,
	};
	return true;
}

static ps1_legacy_inv_t *g_plan_inv BB_LATE_BSS;
/* Setup's planning inventory and run cache belong to the thread that opened the plan scope (the batch's worker): any
 * other thread (Settings, a launch on the menu) reads the card instead and never touches them. */
static uintptr_t plan_owner BB_LATE_BSS;   /* that thread's id + 1 (0: none) */
bool ps1_plan_mine(void) { return __atomic_load_n(&plan_owner, __ATOMIC_ACQUIRE) == bbm_thread_id(); }
static ps1_legacy_inv_t *plan_inv(void) { return ps1_plan_mine() ? g_plan_inv : NULL; }

/* A launch's preview found and settled this name's folder; its confirm, under the same name, looks there first
 * (bbp_folder_owner.known_live). Taken by the next launch route of any name; heap-allocated so it uses 4 B in .bss. */
typedef struct { char name[512], folder[512]; } ps1_carried_t;
static ps1_carried_t *carried_live BB_LATE_BSS;

/* saveid_begin already validated the base. A byte-identical "[SERIAL]" record for its one
 * first-disc serial cannot be selected instead: the sizes match each other, and decide() takes
 * the base for this serial before trying its tag. Any other serial gets a different tag. Keep
 * the alias's files separate, even when both names have a postcard with the same number. */
static bool duplicate_serial_record(const char *name, const char *entry)
{
	size_t n = strlen(name);
	if (strlen(entry + n) != sizeof " [SCUS00000].id" - 1 || strcmp(entry + n + 11, "].id"))
		return false;
	char path[SAFE_PATH_CAP], proof[64];
	long len;
	int k = snprintf(path, sizeof path, BBP_SAVES_DIR "/%s.id", name);
	if (k < 0 || k >= (int)sizeof path || safe_name(path, &len) != SAFE_NAME_PRESENT || len <= 0 || len > 1024)
		return false;
	char *data = malloc(2 * len + 1);
	if (!data) return false;
	const char *tag = entry + n + 2;
	snprintf(proof, sizeof proof, "\nfirst=%.9s\nserial=%.9s\ndisc=/", tag, tag);
	data[len] = 0;
	bool ok = safe_read_exact(path, data, len) == SAFE_NAME_PRESENT && strstr(data, proof);
	k = snprintf(path, sizeof path, BBP_SAVES_DIR "/%s", entry);
	ok = ok && k > 0 && k < (int)sizeof path && safe_read_exact(path, data + len + 1, len) == SAFE_NAME_PRESENT &&
		!memcmp(data, data + len + 1, len);
	free(data);
	return ok;
}

/* A distinct alias, or a listing that could not be checked, waits for the serial from the core. */
static bool has_alias_record(const char *name)
{
	size_t n = strlen(name);
	bool found = false;
	ps1_legacy_inv_t *inv = plan_inv();
	if (safe_read_cancelled(NULL)) return true;
	DIR *d = inv ? NULL : opendir(BBP_SAVES_DIR);
	if (!inv && !d)
		return errno != ENOENT;
	for (unsigned i = 0; !found && !safe_read_cancelled(NULL); i++) {
		const char *e;
		if (inv) {
			if (i >= inv->nfiles) break;
			e = inv->files[i].dir == PS1_DIR_SAVES ? inv->files[i].name : "";
		} else {
			errno = 0;
			struct dirent *de = readdir(d);
			if (!de) { found = errno != 0; break; }
			e = de->d_name;
		}
		size_t l = strlen(e);
		found = l > n + 5 && !strncasecmp(e, name, n) && !strncmp(e + n, " [", 2) && !strcasecmp(e + l - 3, ".id") &&
			!duplicate_serial_record(name, e);
	}
	if (d && closedir(d)) return true;
	return found || safe_read_cancelled(NULL);
}

/* Only the plan worker can use its snapshot. Let the card decide about names whose
 * case folding or path spelling might differ, and about either copy of a record. */
static bool plan_owner_absent(const char *base)
{
	const ps1_legacy_inv_t *inv = plan_inv();
	if (!inv || inv->unreadable || inv->owner_uncertain || !*base || !MENU_CLEAR(inv->menu_generation))
		return false;
	for (const unsigned char *c = (const unsigned char *)base; *c; c++)
		if (*c >= 128 || *c == '/' || *c == '\\' || *c == '~') return false;
	char leaf[PATH_LEN];
	int n = snprintf(leaf, sizeof leaf, "%s.id", base);
	if (n < 0 || (size_t)n + sizeof BBP_SAVES_DIR >= PATH_LEN || ps1_inv_has_file(inv, PS1_DIR_SAVES, leaf))
		return false;
	memcpy(leaf + n, ".bak", sizeof ".bak");
	return !ps1_inv_has_file(inv, PS1_DIR_SAVES, leaf);
}

/* The released save name of a file started from the folder browser, Setup's list or the game's options
 * (saveid_begin with no cover key: the library's game when the file is one of its discs or playlists). false: refused
 * (a record unreadable), not known before loading (provisional), or ambiguous (another game of that file name has its
 * own name): the game plays its own saves after the core confirms the name by its serial. */
static bool released_name_of(const char *path, ps1_identity_t *id, bool planning)
{
	char name[512];
	if (planning) saveid_plan_begin(path, name, sizeof name, plan_owner_absent);
	else saveid_begin(path, NULL, name, sizeof name);
	if (saveid_unreadable || saveid_provisional || has_alias_record(name))
		return false;
	return ps1_identity_for_name(name, id);
}

bool ps1_name_ambiguous(const char *save_name)
{
	return save_name && has_alias_record(save_name);
}

bool ps1_has_legacy(void)
{
	ps1_legacy_inv_t *mine = plan_inv();
	if (mine)
		return mine->has_any || mine->unreadable;
	ps1_legacy_inv_t *inv = ps1_inv_build(false);
	if (!inv)
		return true;
	bool any = inv->has_any || inv->unreadable;
	ps1_inv_free(inv);
	return any;
}

void ps1_plan_scope(bool open)
{
	if (g_plan_inv && !ps1_plan_mine()) return;   /* another thread's scope: never freed here */
	ps1_inv_free(g_plan_inv);
	g_plan_inv = NULL;
	if (open) {
		__atomic_store_n(&plan_owner, bbm_thread_id(), __ATOMIC_RELEASE);
		ps1_cache_clear();
		unsigned generation = MENU_GENERATION();
		bool clear = MENU_CLEAR(generation);
		g_plan_inv = ps1_inv_build(true);
		if (g_plan_inv) {
			g_plan_inv->menu_generation = generation;
			g_plan_inv->owner_uncertain |= !clear;
		}
	}
}

static void plan_add_kind_local(bb_move_plan *plan, bb_plan_kind kind)
{
	if (!plan || (unsigned)kind >= BB_PLAN_KIND_COUNT)
		return;
	plan->files++;
	plan->kinds_mask |= (1u << (unsigned)kind);
	plan->by_kind[kind]++;
}

/* Count pending movable files straight from the in-memory flat inventory (zero stat/open calls). */
static bool count_plan_from_inv(const ps1_legacy_inv_t *inv, const ps1_item_ctx_t *items, bb_move_plan *out)
{
	static const char *const defer_sfx[] = {".tmp", ".bad", ".bad2", ".bad3", ".rep"};
	static const char *const dir_pfx[4] = {
		BBP_SAVES_DIR "/", BBP_STATES_DIR "/", BBP_GAMES_DIR "/", BBP_CHEATS_DIR "/"
	};
	memset(out, 0, sizeof *out);
	unsigned total = PS1_ITEMS;
	for (unsigned r = 0; r < total && r < 64; r++) {
		if (!(items->present_mask & (UINT64_C(1) << r)))
			continue;
		char from[SAFE_PATH_CAP], rel[128];
		if (!ps1_raw_move_item(r, from, sizeof from, rel, sizeof rel, items))
			return false;
		unsigned dir_idx = 0;
		const char *leaf = NULL;
		for (unsigned d = 0; d < 4; d++) {
			size_t pl = strlen(dir_pfx[d]);
			if (!strncmp(from, dir_pfx[d], pl)) {
				dir_idx = d;
				leaf = from + pl;
				break;
			}
		}
		if (!leaf)
			return false;
		char check[300];
		for (unsigned d = 0; d < sizeof defer_sfx / sizeof defer_sfx[0]; d++) {
			if (snprintf(check, sizeof check, "%s%s", leaf, defer_sfx[d]) < (int)sizeof check &&
			    ps1_inv_has_file(inv, dir_idx, check)) {
				memset(out, 0, sizeof *out);
				return false;
			}
		}
		bb_plan_kind kind = bbm_file_kind(rel);
		if (ps1_inv_has_file(inv, dir_idx, leaf))
			plan_add_kind_local(out, kind);
		if (snprintf(check, sizeof check, "%s.bak", leaf) < (int)sizeof check &&
		    ps1_inv_has_file(inv, dir_idx, check))
			plan_add_kind_local(out, kind);
	}
	return true;
}

static bool plan_inventory_rings(const ps1_legacy_inv_t *inv, const ps1_item_ctx_t *items, bb_move_plan *out)
{
	ps1_item_ctx_t list = *items;
	if (!ps1_inv_has_file(inv, PS1_DIR_BACKUPS, list.save_name)) return false;
	bbp_game old = {.system = "ps1", .key = list.save_name};
	bbm_game move = {.old = &old, .ring_source = ps1_ring_source, .item_context = &list};
	return bbm_plan_backup_rings(&move, out);
}

/* Keep what planning learned for the move of the same game (no second lookup or listing). */
static void cache_plan(const char *path, const ps1_identity_t *id, const ps1_legacy_ctx_t *leg)
{
	ps1_cache_entry_t *ce = ps1_cache_put(path);
	if (!ce)
		return;
	ce->id = *id;
	ce->menu_generation = plan_inv() ? plan_inv()->menu_generation : MENU_GENERATION();
	ce->legacy_ready = true;
	ce->own_present = leg->own_present;
	ce->unreadable = leg->unreadable;
	ce->journal = leg->journal;
	ce->has_old_ring = leg->has_old_ring;
	ce->present_mask = leg->present_mask;
	ce->seen_primary = leg->seen_primary;
	ce->seen_bak = leg->seen_bak;
}

/* Setup's count for one library file: its save name (saveid_begin), then its files in the flat inventory (no
 * listing of its own); a game with a folder already is counted by the route. */
static bool plan_path_with_inv(const char *path, const ps1_legacy_inv_t *inv, bb_move_plan *out)
{
	if (!inv->has_any && !inv->unreadable)
		return true;
	ps1_identity_t *id = calloc(1, sizeof *id);
	ps1_route_ctx_t *rc = calloc(1, sizeof *rc);
	bool ok = id && rc && released_name_of(path, id, true);
	if (ok && id->tag[0] && ps1_inv_mark_seen((ps1_legacy_inv_t *)inv, id->save_name) &&
	    (ok = ps1_init_route_ctx(rc, id, NULL, NULL, NULL))) {
		eval_legacy_from_inv(&rc->legacy, inv);
		rc->items.present_mask = rc->legacy.present_mask;
		rc->items.seen_primary = rc->legacy.seen_primary;
		rc->items.seen_bak = rc->legacy.seen_bak;
		if (rc->legacy.unreadable) {
			ok = false;
		} else if (!ps1_inv_has_moved_tag(inv, id->tag)) {
			if (rc->legacy.own_present) {
				rc->items.filter_present = true;
				ok = count_plan_from_inv(inv, &rc->items, out);
				if (ok && rc->legacy.has_old_ring) ok = plan_inventory_rings(inv, &rc->items, out);
			}
		} else {
			ok = bbm_plan_route(&rc->owner, ps1_check_legacy, &rc->legacy, out);
		}
		if (ok && out->files > out->receipted)
			cache_plan(path, id, &rc->legacy);
	}
	free(rc);
	free(id);
	return ok;
}

bool ps1_plan_path(const char *path, bb_move_plan *out)
{
	if (out)
		memset(out, 0, sizeof *out);
	if (!path || !*path || !out)
		return false;
	if (plan_inv())
		return plan_path_with_inv(path, g_plan_inv, out);
	ps1_legacy_inv_t *tmp = ps1_inv_build(true);
	if (!tmp)
		return false;
	bool ok = plan_path_with_inv(path, tmp, out);
	ps1_inv_free(tmp);
	return ok;
}

static bbp_route_result ps1_progress_route_ex(ps1_identity_t *id, char *folder, size_t cap,
	bool create, uint64_t (*free_bytes)(void),
	void (*progress)(unsigned done, unsigned total, void *ctx), void *progress_ctx,
	const ps1_cache_entry_t *cached, bool batch)
{
	if (cap)
		folder[0] = 0;
	if (!id || !id->tag[0] || !id->backup_key[0]) {
		if (id && id->save_name[0])
			log_printf("ps1: %.60s stays in the 0.9.5 layout: its save name is too long to move\n", id->save_name);
		return BBP_ROUTE_LEGACY;
	}
	ps1_route_ctx_t *rc = calloc(1, sizeof *rc);
	if (!rc)
		return BBP_ROUTE_BLOCKED;
	if (!ps1_init_route_ctx(rc, id, free_bytes, progress, progress_ctx)) {
		free(rc);
		return BBP_ROUTE_BLOCKED;
	}
	rc->owner.batch = batch;
	if (cached && cached->legacy_ready) {
		rc->legacy.precomputed = true;
		rc->legacy.own_present = cached->own_present;
		rc->legacy.unreadable = cached->unreadable;
		rc->legacy.journal = cached->journal;
		rc->legacy.has_old_ring = cached->has_old_ring;
		rc->legacy.present_mask = cached->present_mask;
		rc->legacy.seen_primary = cached->seen_primary;
		rc->legacy.seen_bak = cached->seen_bak;
		rc->items.present_mask = cached->present_mask;
		rc->items.seen_primary = cached->seen_primary;
		rc->items.seen_bak = cached->seen_bak;
		rc->items.filter_present = true;
	}
	/* No card check of its own here: the move verified each copy byte for byte, and a damaged card is the card
	 * loader's to ask about (cards.c), at no file call per launch. */
	bbp_route_result result = bbp_route_game_folder(folder, cap, &rc->owner, ps1_check_legacy, &rc->legacy, create);
	free(rc);
	return result;
}

bbp_route_result ps1_progress_route(ps1_identity_t *id, char *folder, size_t cap,
	bool create, uint64_t (*free_bytes)(void),
	void (*progress)(unsigned done, unsigned total, void *ctx), void *progress_ctx)
{
	return ps1_progress_route_ex(id, folder, cap, create, free_bytes, progress, progress_ctx, NULL, false);
}

/* The identity of a confirmed save name (the launch, Continue, settings: the name saveid gave this start). */
static ps1_identity_t *identity_of(const char *save_name)
{
	ps1_identity_t *id = save_name && *save_name ? calloc(1, sizeof *id) : NULL;
	if (id && !ps1_identity_for_name(save_name, id)) {
		free(id);
		id = NULL;
	}
	return id;
}

bbp_route_result ps1_launch_folder_for_save(const char *path, const char *save_name, ps1_launch_folder *out)
{
	(void)path;
	memset(out, 0, sizeof *out);
	ps1_identity_t *id = identity_of(save_name);
	ps1_route_ctx_t *rc = id ? calloc(1, sizeof *rc) : NULL;
	bbp_route_result route = BBP_ROUTE_BLOCKED;
	ps1_carried_t *held = carried_live;
	carried_live = NULL;
	bool carried = held && save_name && !strcmp(held->name, save_name);
	if (rc && !id->tag[0]) {
		route = BBP_ROUTE_LEGACY;
	} else if (rc && ps1_init_route_ctx(rc, id, NULL, NULL, NULL)) {
		rc->owner.known_live = carried ? held->folder : NULL;
#if defined(__3DS__) || defined(BB_RESIDENT_MODULE_BUILD)
		rc->owner.launch_publish = bbm_publish_empty_wait;   /* a first folder behind the moving loading card, as the cartridges */
#endif
		route = bbp_route_game_folder(out->folder, sizeof out->folder, &rc->owner, ps1_check_legacy, &rc->legacy, true);
		/* the session's backup ring: the bound playthrough's (Save Slots: Slot 2 never writes Slot 1's history), named
		 * as the slot engine names it (bbp_slot_game: the move's destination) */
		bbp_game slot_game;
		bbp_playthrough slot = {&slot_game, BBP_FIRST_PLAYTHROUGH, BBP_INITIAL_GENERATION};
		if (route == BBP_ROUTE_NEW && bbp_bound_playthrough(out->folder, &slot.number, &slot.generation)) {
			int n = bbp_slot_game(&rc->owner, out->folder, &slot_game) ?
				bbp_playthrough_path(out->backup_group, sizeof out->backup_group, BBP_BACKUP_GROUP, &slot, 0, NULL) : -1;
			if (n <= 0 || n >= (int)sizeof out->backup_group)
				route = BBP_ROUTE_BLOCKED;
		}
	}
	free(held);
	free(rc);
	if (route == BBP_ROUTE_NEW && !out->backup_group[0] &&
	    snprintf(out->backup_group, sizeof out->backup_group, "%s", id->backup_group) >= (int)sizeof out->backup_group)
		route = BBP_ROUTE_BLOCKED;
	free(id);
	return route;
}

bbp_route_result ps1_route_for_save(const char *path, const char *save_name, char *folder, size_t cap)
{
	(void)path;
	if (cap) folder[0] = 0;
	ps1_identity_t *id = identity_of(save_name);
	bbp_route_result result = id ? ps1_progress_route(id, folder, cap, false, NULL, NULL, NULL) : BBP_ROUTE_BLOCKED;
	free(id);
	return result;
}

static bbp_route_result bind_launch(bbp_route_result route, const char *key, const ps1_launch_folder *f)
{
	if (route == BBP_ROUTE_NEW && !ps1_progress_activate(key, f->folder, f->backup_group))
		return BBP_ROUTE_BLOCKED;
	return route;
}

BB_MENU_CODE bbp_route_result ps1_launch_progress_for_save(const char *path, const char *save_name)
{
	ps1_progress_clear();
	ps1_launch_folder *f = malloc(sizeof *f);
	bbp_route_result route = f ? bind_launch(ps1_launch_folder_for_save(path, save_name, f), save_name, f) : BBP_ROUTE_BLOCKED;
	free(f);
	return route;
}

bbp_route_result ps1_settled_route_for_save(const char *path, const char *save_name, char *folder, size_t cap)
{
	if (cap) folder[0] = 0;
	if (save_name && ps1_name_ambiguous(save_name))
		return BBP_ROUTE_LEGACY;   /* the name before loading may be another game's: no folder before the serial */
	ps1_identity_t *id = identity_of(save_name);
	ps1_route_ctx_t *rc = id ? calloc(1, sizeof *rc) : NULL;
	bbp_route_result result = BBP_ROUTE_BLOCKED;
	if (rc) {
		/* a power cut inside a launch's move or receipt work: finished under the game's lease, never a
		 * new move; a folder not settled and moved gets the read-only look of ps1_route_for_save */
		bool moved;
		free(carried_live);
		carried_live = NULL;
		if (ps1_init_route_ctx(rc, id, NULL, NULL, NULL) && bbp_settle_owner(&rc->owner, folder, cap, &moved) == 1 && moved) {
			/* a moved folder, settled and verified: the preview's; the old folders are compared at the confirm */
			size_t nl = strlen(save_name), fl = strlen(folder);
			if (nl < sizeof carried_live->name && fl < sizeof carried_live->folder &&
			    (carried_live = malloc(sizeof *carried_live))) {
				memcpy(carried_live->name, save_name, nl + 1);
				memcpy(carried_live->folder, folder, fl + 1);
			}
			result = BBP_ROUTE_NEW;
		} else {
			result = ps1_route_for_save(path, save_name, folder, cap);
		}
	}
	free(rc);
	free(id);
	return result;
}

/* Earlier saves from the game's options before play (the Whole copy that Use older set aside, any earlier
 * generation): the owner-bound restore every system uses. 1 restored, 0 none chosen, -1 not. */
/* A launch's look (bbp_visit_owner, menu thread) at a file whose save name before loading another game of the same
 * file name shares: every owner the file can be (the name, and each "<name> [...]" saveid recorded) is looked at, read
 * only, and kept by its folder; the route binds the one the disc's serial confirms (bbp_launch_candidates), never
 * another. Nothing is decided from the file name. */
static int visit_each_owner(const char *name, ps1_identity_t *id, ps1_route_ctx_t *rc)
{
	typedef char owner_name[512];
	size_t nl = strlen(name);
	unsigned n = 0, cap = 4;
	owner_name *names = nl < sizeof(owner_name) ? malloc(cap * sizeof *names) : NULL;
	if (!names)
		return -1;   /* no owner looked at: a slot folder is refused at the route, never guessed */
	memcpy(names[n++], name, nl + 1);
	errno = 0;
	DIR *d = opendir(BBP_SAVES_DIR);
	bool listed = d != NULL;
	for (struct dirent *e; d;) {
		errno = 0;
		if (!(e = readdir(d))) {
			listed = !errno;
			break;
		}
		size_t l = strlen(e->d_name);
		if (l <= nl + 5 || l - 3 >= sizeof(owner_name) || strncasecmp(e->d_name, name, nl) || strncmp(e->d_name + nl, " [", 2) ||
		    strcasecmp(e->d_name + l - 3, ".id"))
			continue;
		if (n == cap) {
			owner_name *grown = realloc(names, 2 * cap * sizeof *names);
			if (!grown) {
				listed = false;
				break;
			}
			names = grown, cap *= 2;
		}
		memcpy(names[n], e->d_name, l - 3);
		names[n++][l - 3] = 0;
	}
	if (d)
		closedir(d);
	if (!listed) {   /* an owner not known: none looked at (the route refuses a slot folder it was not told about) */
		free(names);
		return -1;
	}
	bbp_owner_job_each(true);
	bbp_launch_candidates(true);
	for (unsigned i = 0; i < n; i++) {
		memset(rc, 0, sizeof *rc);
		if (ps1_identity_for_name(names[i], id) && ps1_init_route_ctx(rc, id, NULL, NULL, NULL))
			(void)bbp_earlier_saves(&rc->owner);
	}
	bbp_launch_candidates(false);
	bbp_owner_job_each(false);
	free(names);
	return 1;
}

/* A grouped card has already resolved the launch name. Never try disc 1's
 * other family. Only the slot opener needs to distinguish flat from fresh. */
int ps1_card_owner(const char *name)
{
	if (has_alias_record(name)) return BBP_EARLIER_BUSY;
	ps1_identity_t *id = calloc(1, sizeof *id);
	ps1_route_ctx_t *rc = calloc(1, sizeof *rc);
	int result = -1;
	if (id && rc && ps1_identity_for_name(name, id) && ps1_init_route_ctx(rc, id, NULL, NULL, NULL)) {
		rc->owner.peek_only = true;
		result = bbp_earlier_saves(&rc->owner);
		if (result == BBP_EARLIER_ABSENT) {
			bbp_legacy_result flat = ps1_check_legacy(&rc->legacy);
			if (flat == BBP_LEGACY_PRESENT) result = BBP_EARLIER_FLAT;
			if (flat == BBP_LEGACY_UNREADABLE) result = -1;
		}
	}
	free(rc);
	free(id);
	return result;
}

int ps1_earlier_saves(const char *path)
{
	ps1_identity_t *id = calloc(1, sizeof *id);
	ps1_route_ctx_t *rc = calloc(1, sizeof *rc);
	int result = -1;
	char name[512];
	if (id && rc && released_name_of(path, id, false) && ps1_init_route_ctx(rc, id, NULL, NULL, NULL))
		result = bbp_earlier_saves(&rc->owner);
	else if (id && rc && !saveid_unreadable && id->tag[0] == 0 && !id->save_name[0]) {
		result = BBP_EARLIER_BUSY;   /* the name is known only after loading: not ready, as a game not moved yet */
		/* a launch's look: every owner the file can be, the serial decides at the route */
		if (bbp_launch_armed() && bbp_owner_job_each(false)) {
			saveid_begin(path, NULL, name, sizeof name);
			/* A new dump can differ in size while its serial still owns the original slots. */
			if (!saveid_unreadable && (saveid_provisional || has_alias_record(name)))
				result = visit_each_owner(name, id, rc);
		}
	}
	free(rc);
	free(id);
	return result;
}

bool ps1_readonly_route_for_save(const char *path, const char *save_name, char *folder, size_t cap)
{
	return ps1_route_for_save(path, save_name, folder, cap) == BBP_ROUTE_NEW;
}

/* bb_shell_ops.move_path: Setup's move of one file's game, under the name its plan found. */
int ps1_move_path(const char *path)
{
	ps1_cache_entry_t *ce = ps1_cache_find(path);
	if (ce && ce->menu_generation != MENU_GENERATION())
		ce = NULL;   /* Settings or Save Slots were open since the plan: looked up again */
	ps1_identity_t *id = calloc(1, sizeof *id);
	int rc = 3;
	if (id && (ce ? (*id = ce->id, true) : released_name_of(path, id, false))) {
		char folder[512];
		switch (ps1_progress_route_ex(id, folder, sizeof folder, true, NULL, NULL, NULL, ce, true)) {
		case BBP_ROUTE_NEW: rc = 0; break;
		case BBP_ROUTE_LEGACY: rc = 2; break;
		default: rc = 3; break;
		}
	} else if (id && !saveid_unreadable) {
		rc = 2;   /* not known before loading: the launch uses the confirmed name */
	}
	ps1_cache_remove(path);
	free(id);
	return rc;
}
#endif
