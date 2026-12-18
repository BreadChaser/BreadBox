/* Find and publish per-game ownership outside the active save path. */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS && defined(__linux__)
#define _GNU_SOURCE
#endif
/* A first-use or one-time object (the tail): built for size. */
#pragma GCC optimize("Oz")
#include "bb_progress_owner.h"
#include "bb_progress_files.h"
#include "bb_timing.h"
#include "question_text.h"
#include "bb_move.h"
#include "cold_code.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_move_internal.h"
#include "bb_owner_readers.h"
#include "bb_gen_internal.h"
#include "app_log.h"
#include "safefile.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stddef.h>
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
#include <fcntl.h>
#include <pthread.h>
#endif

#include "bb_folders_shared.h"

#ifndef BB_USE_FOLDERS_MODULE
enum { GAME_NAME_MAX = 100, GAME_TAG_MAX = 31 };

#if defined(BB_RESIDENT_MODULE_BUILD)
/* Strong in the folders resident module so dropping postcard_files fails the link instead of failing open. */
bool postcard_recover_toss_folder(const char *game_folder);
bool postcard_has_pending_toss(const char *game_folder);
#define TOSS_PENDING(dir) postcard_has_pending_toss(dir)
#define TOSS_RECOVER(dir) postcard_recover_toss_folder(dir)
#else
bool postcard_recover_toss_folder(const char *game_folder) __attribute__((weak));
bool postcard_has_pending_toss(const char *game_folder) __attribute__((weak));
#define TOSS_PENDING(dir) (postcard_has_pending_toss && postcard_has_pending_toss(dir))
#define TOSS_RECOVER(dir) (!postcard_recover_toss_folder || postcard_recover_toss_folder(dir))
#endif

#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#endif
#include "bb_slot_layout.h"   /* after the shim: its stat is the module's */

#ifdef __arm__
static uintptr_t continue_toss_thread BB_MENU_BSS;
static bool continue_toss_on_self(void) { uintptr_t t = __atomic_load_n(&continue_toss_thread, __ATOMIC_ACQUIRE); return t && t == (uintptr_t)threadGetCurrent(); }
void bbp_continue_toss_recover(bool on) { __atomic_store_n(&continue_toss_thread, on ? (uintptr_t)threadGetCurrent() : 0u, __ATOMIC_RELEASE); }
#else
static pthread_t continue_toss_thread;
static bool continue_toss_armed;
static bool continue_toss_on_self(void) { return __atomic_load_n(&continue_toss_armed, __ATOMIC_ACQUIRE) && pthread_equal(continue_toss_thread, pthread_self()); }
void bbp_continue_toss_recover(bool on) { if (on) continue_toss_thread = pthread_self(); __atomic_store_n(&continue_toss_armed, on, __ATOMIC_RELEASE); }
#endif

static bool tag_valid(const char *tag)
{
	size_t length = strlen(tag);
	if (!length || length > GAME_TAG_MAX) return false;
	for (const unsigned char *p = (const unsigned char *)tag; *p; p++)
		if (!((*p >= '0' && *p <= '9') || (*p >= 'A' && *p <= 'Z') ||
		      (*p >= 'a' && *p <= 'z') || *p == '-' || *p == '_'))
			return false;
	return true;
}

static bool title_character(unsigned char c)
{
	return c >= 0x20 && c < 0x7f && !strchr("\\/:*?\"<>|", c);
}

static bool system_folder_valid(const char *name)
{
	if (!*name || name[strlen(name) - 1] == ' ' || name[strlen(name) - 1] == '.') return false;
	for (const unsigned char *p = (const unsigned char *)name; *p; p++)
		if (!title_character(*p)) return false;
	return true;
}

/* The title part of a game folder's name (without its tag and without a "(2)" prefix): also the in-game save's name. */
static size_t title_part(char name[GAME_NAME_MAX + 1], const char *title, const char *tag)
{
	size_t used = 0, limit = GAME_NAME_MAX - strlen(tag) - 3;
	for (const unsigned char *p = (const unsigned char *)(title ? title : ""); *p && used < limit; p++) {
		char c = title_character(*p) ? (char)*p : ' ';
		if (!used && (c == ' ' || c == '.')) continue;
		if (c != ' ' || name[used - 1] != ' ') name[used++] = c;
	}
	while (used && (name[used - 1] == ' ' || name[used - 1] == '.')) used--;
	name[used] = 0;
	return used;
}

/* The save name a game's folder records at its first publication (bb_gen.h bbg_game.save_name): its title part, or
 * "Save" for a title that cleans to nothing. Never empty. */
bool bbp_owner_save_name(const bbp_folder_owner *owner, char out[BBG_SAVE_NAME])
{
	out[0] = 0;
	if (!owner || !owner->tag || !tag_valid(owner->tag)) return false;
	char name[GAME_NAME_MAX + 1];
	if (!title_part(name, owner->title, owner->tag) || !bbg_save_name_valid(name)) snprintf(name, sizeof name, "Save");
	memcpy(out, name, strlen(name) + 1);
	return true;
}

/* The save name recorded in a game folder's generation (bb_paths.h): the only reader the path builder uses. */
bool bbp_recorded_save_name(const char *progress_dir, char *out, size_t cap)
{
	char name[BBG_SAVE_NAME];
	if (!out || !cap || !bbg_folder_save_name(progress_dir, name) || strlen(name) >= cap) return false;
	memcpy(out, name, strlen(name) + 1);
	return true;
}

int bbm_join_path(char *out, size_t cap, const char *dir, const char *name)
{
	return snprintf(out, cap, "%s/%s", dir, name);
}

bool bbp_game_folder_path(char *out, size_t cap, const char *system_folder,
	const char *title, const char *tag)
{
	if (cap) out[0] = 0;
	if (!tag_valid(tag) || !system_folder_valid(system_folder)) return false;

	char name[GAME_NAME_MAX + 1];
	size_t used = title_part(name, title, tag);
	if (used) name[used++] = ' ';
	snprintf(name + used, sizeof name - used, "[%s]", tag);

	int n = snprintf(out, cap, "%s/%s/%s", BB_PROGRESS_ROOT, system_folder, name);
	if (n >= 0 && (size_t)n < cap) return true;
	if (cap) out[0] = 0;
	return false;
}

static bool has_tag(const char *name, const char *tag)
{
	size_t n = strlen(name), length = strlen(tag);
	if (n < length + 2 || name[n - 1] != ']') return false;
	size_t at = n - length - 2;
	return name[at] == '[' && (!at || name[at - 1] == ' ') &&
		!strncasecmp(name + at + 1, tag, length);
}

typedef struct {
	char *out;
	size_t cap;
	const char *parent, *tag;
	bbp_owner_result (*verify)(const char *, void *);
	void *context;
	bool found;
} owner_lookup;

static bbp_scan_result find_owner(const char *name, bbp_scan_type type, uint64_t size, void *data)
{
	(void)size;
	owner_lookup *lookup = data;
	if (type == BBP_SCAN_FILE || !has_tag(name, lookup->tag)) return BBP_SCAN_COMPLETE;
	char path[512], owner[512];
	if (bbm_join_path(path, sizeof path, lookup->parent, name) >= (int)sizeof path) return BBP_SCAN_UNREADABLE;
	if (type == BBP_SCAN_UNKNOWN) {
		struct stat info;
		if (stat(path, &info)) return BBP_SCAN_UNREADABLE;
		if (!S_ISDIR(info.st_mode)) return BBP_SCAN_COMPLETE;
	}
	int n = bbp_progress_owner_path(owner, sizeof owner, path, "");
	if (n < 0 || n >= (int)sizeof owner) return BBP_SCAN_UNREADABLE;
	bbp_owner_result match = lookup->verify(owner, lookup->context);
	if (match == BBP_OWNER_OTHER) return BBP_SCAN_COMPLETE;
	if (match != BBP_OWNER_MATCH || lookup->found || strlen(path) >= lookup->cap) return BBP_SCAN_UNREADABLE;
	/* A matching owner is this game's folder even when its shape is wrong (no Slot 1): the route recovers it
	 * first and holds it if the shape is still wrong, rather than losing the folder to a scan refusal. */
	memcpy(lookup->out, path, strlen(path) + 1);
	lookup->found = true;
	return BBP_SCAN_COMPLETE;
}

typedef struct {
	owner_lookup *lookup;
	bool unreadable;
} cached_owner_ctx;

static bool find_owner_cached(const char *name, bool is_dir, uint64_t size, void *ctx)
{
	cached_owner_ctx *c = ctx;
	bbp_scan_type t = is_dir ? BBP_SCAN_DIRECTORY : BBP_SCAN_UNKNOWN;
	if (find_owner(name, t, size, c->lookup) == BBP_SCAN_UNREADABLE) {
		c->unreadable = true;
		return false;
	}
	return true;
}

static bbp_folder_result find_game_folder(char *out, size_t cap, const char *system_folder,
	const char *tag, bbp_owner_result (*verify)(const char *, void *), void *context, bool cached);

/* For counting and lookups: a batch's cached listing when one is open. Decisions to change the card use the card
 * itself (owner_state). */
bbp_folder_result bbp_find_game_folder(char *out, size_t cap, const char *system_folder,
	const char *tag, bbp_owner_result (*verify)(const char *, void *), void *context)
{
	return find_game_folder(out, cap, system_folder, tag, verify, context, true);
}

static bbp_folder_result find_game_folder(char *out, size_t cap, const char *system_folder,
	const char *tag, bbp_owner_result (*verify)(const char *, void *), void *context, bool cached)
{
	if (cap) out[0] = 0;
	if (!tag_valid(tag) || !system_folder_valid(system_folder) || !verify) return BBP_FOLDER_UNREADABLE;
	char parent[512];
	int n = bbm_join_path(parent, sizeof parent, BB_PROGRESS_ROOT, system_folder);
	if (n < 0 || n >= (int)sizeof parent) return BBP_FOLDER_UNREADABLE;
	owner_lookup lookup = {out, cap, parent, tag, verify, context, false};
	if (cached && bbm_batch_cache_active()) {
		cached_owner_ctx c = {.lookup = &lookup};
		if (bbm_cache_visit(parent, find_owner_cached, &c) && !c.unreadable)
			return lookup.found ? BBP_FOLDER_FOUND : BBP_FOLDER_ABSENT;
		if (cap) out[0] = 0;
		return BBP_FOLDER_UNREADABLE;
	}
	if (bbp_scan_directory(parent, find_owner, &lookup, 16, NULL) != BBP_SCAN_UNREADABLE)
		return lookup.found ? BBP_FOLDER_FOUND : BBP_FOLDER_ABSENT;
	if (cap) out[0] = 0;
	return BBP_FOLDER_UNREADABLE;
}

static bool family_entry(const char *name, const char *key, bool profile)
{
	size_t length = strlen(key);
	return !strncasecmp(name, key, length) &&
		(!name[length] || name[length] == '.' || (profile && name[length] == '-'));
}

static bool history_entry(const char *name, const bbp_game *game)
{
	if (game->history_key) return family_entry(name, game->history_key, false);
	if (game->system) {
		size_t length = strlen(game->system);
		if (strncasecmp(name, game->system, length) || name[length] != '-') return false;
		name += length + 1;
	}
	return family_entry(name, game->key, false);
}

bool bbp_legacy_name_matches(const char *name, const bbp_legacy_names *names)
{
	if (names->unresolved_prefixes) {
		for (const char *const *p = names->unresolved_prefixes; *p; ++p)
			if (!strncasecmp(name, *p, strlen(*p))) return true;
	}
	if (names->record_names) {
		for (const char *const *p = names->record_names; *p; ++p)
			if (family_entry(name, *p, false)) return true;
	}
	for (size_t i = 0; i < names->count; ++i) {
		const bbp_game *game = &names->games[i];
		if (names->history ? history_entry(name, game) : family_entry(name, game->key, names->profile))
			return true;
	}
	return false;
}

static bbp_scan_result find_legacy(const char *name, bbp_scan_type type, uint64_t size, void *data)
{
	(void)size;
	(void)type;
	return bbp_legacy_name_matches(name, data) ? BBP_SCAN_STOPPED : BBP_SCAN_COMPLETE;
}

typedef struct {
	const bbp_legacy_names *names;
	bool found;
} cached_legacy_ctx;

static bool find_legacy_cached(const char *name, bool is_dir, uint64_t size, void *ctx)
{
	(void)is_dir;
	(void)size;
	cached_legacy_ctx *c = ctx;
	if (bbp_legacy_name_matches(name, c->names)) {
		c->found = true;
		return false;
	}
	return true;
}

static bbp_legacy_result visit_legacy_root(const char *path, bbp_legacy_names *lookup)
{
	if (bbm_batch_cache_active()) {
		cached_legacy_ctx c = {.names = lookup};
		if (!bbm_cache_visit(path, find_legacy_cached, &c)) return BBP_LEGACY_UNREADABLE;
		return c.found ? BBP_LEGACY_PRESENT : BBP_LEGACY_CLEAR;
	}
	bbp_scan_result result = bbp_scan_directory(path, find_legacy, lookup, 16, NULL);
	if (result == BBP_SCAN_UNREADABLE) return BBP_LEGACY_UNREADABLE;
	return result == BBP_SCAN_STOPPED ? BBP_LEGACY_PRESENT : BBP_LEGACY_CLEAR;
}

/* preferences: also the files that only hold settings (config, games: button mappings and per-game settings) count.
 * Without them it is the player's progress alone: batteries, states, cheats, backups. */
static bbp_legacy_result legacy_progress(const bbp_game *games, size_t count, bool preferences)
{
	if (!count || !games) return BBP_LEGACY_UNREADABLE;
	const bbp_game *first = &games[0];
	for (size_t i = 0; i < count; ++i) {
		const bbp_game *game = &games[i];
		if (!bbp_generated_key(game->key) || (game->history_key && !bbp_generated_key(game->history_key)) ||
		    game->progress_dir ||
		    (!!first->system != !!game->system) ||
		    (game->system && strcmp(first->system, game->system)) ||
		    (!!first->save_dir != !!game->save_dir) ||
		    (game->save_dir && strcmp(first->save_dir, game->save_dir)))
			return BBP_LEGACY_UNREADABLE;
	}
	enum { PROFILE_NAMES = 1, UNDER_DEFAULT_SAVE_ROOT = 2 };
	static const struct { uint8_t kind, flags; } roots[] = {
		{BBP_FOLDER_SAVES, 0}, {BBP_FOLDER_STATES, 0}, {BBP_FOLDER_GAMES, PROFILE_NAMES},
		{BBP_FOLDER_CHEATS, 0}, {BBP_FOLDER_CONFIG, 0}, {BBP_FOLDER_SAVES, UNDER_DEFAULT_SAVE_ROOT},
	};
	bbp_legacy_names lookup = {.games = games, .count = count};
	bbp_game default_save = *first;
	default_save.save_dir = NULL;
	for (size_t i = 0; i < sizeof roots / sizeof *roots; ++i) {
		bool default_root = roots[i].flags & UNDER_DEFAULT_SAVE_ROOT;
		if (default_root && !first->save_dir) continue;
		if (!preferences && (roots[i].kind == BBP_FOLDER_GAMES || roots[i].kind == BBP_FOLDER_CONFIG)) continue;
		char path[512];
		int n = bbp_path(path, sizeof path, roots[i].kind, default_root ? &default_save : first, 0, NULL);
		if (n < 0 || n >= (int)sizeof path) return BBP_LEGACY_UNREADABLE;
		if (default_root && !strcmp(path, first->save_dir)) continue;
		lookup.profile = roots[i].flags & PROFILE_NAMES;
		bbp_legacy_result found = visit_legacy_root(path, &lookup);
		if (found != BBP_LEGACY_CLEAR) return found;
	}
	return bbp_legacy_backups(games, count, NULL);
}

bbp_legacy_result bbp_legacy_progress(const bbp_game *games, size_t count) { return legacy_progress(games, count, true); }
bbp_legacy_result bbp_legacy_saves(const bbp_game *games, size_t count) { return legacy_progress(games, count, false); }

bbp_legacy_result bbp_legacy_backups(const bbp_game *games, size_t count, const char *const *unresolved_prefixes)
{
	bbp_legacy_names lookup = {.games = games, .count = count, .history = true,
		.unresolved_prefixes = unresolved_prefixes};
	return visit_legacy_root(BBP_BACKUPS_DIR, &lookup);
}

static bool ensure_folder(const char *path)
{
	return !mkdir(path, 0777) || errno == EEXIST;
}

/* The generation description of an owner's folder (its lease key from the owner record) and its Backups group. */
bool bbp_route_spec(bbg_game *g, const bbp_folder_owner *owner, const char *folder)
{
	char tag[64], group[SAFE_PATH_CAP];
	if (!bbm_game_owner_tag_mem(owner->owner_record, owner->owner_bytes, tag)) return false;
	if ((!owner->move || !bbm_backup_group_for(owner->move, folder, group, sizeof group)) &&
	    snprintf(group, sizeof group, "%s/%s-%s", BBP_PROGRESS_BACKUPS_DIR, owner->system_folder, tag) >= (int)sizeof group)
		return false;
	return bbm_gen_game_address(g, folder, tag, group) && bbg_set_strong(g, owner->owner_record, owner->owner_bytes) &&
		bbp_owner_save_name(owner, g->save_name);       /* recorded only where none is recorded yet */
}

/* The builder has made Slot 1. Put the verified owner record and the mover's copies or a clean receipt in it. */
static bbg_result publish_fill(const char *build, void *context)
{
	const bbp_folder_owner *spec = context;
	char owner[512];
	int n = bbp_progress_owner_path(owner, sizeof owner, build, "");
	if (n < 0 || n >= (int)sizeof owner)
		return BBG_UNKNOWN;
	if (!bbm_write_stage_verified(owner, spec->owner_record, spec->owner_bytes) ||
	    spec->verify(owner, spec->context) != BBP_OWNER_MATCH)
		return BBG_UNKNOWN;
	if (spec->fill) return spec->fill(build, spec->fill_context) ? BBG_OK : BBG_FAILED;
	return !spec->move || bbm_write_clean_receipt(build) ? BBG_OK : BBG_UNKNOWN;
}

/* Candidate i of an owner's folder name: the title, then "(i) title". */
static bool candidate_name(const bbp_folder_owner *spec, unsigned i, char *path, size_t cap)
{
	if (i == 1) return bbp_game_folder_path(path, cap, spec->system_folder, spec->title, spec->tag);
	char alternative[112];
	snprintf(alternative, sizeof alternative, "(%u) %.96s", i, spec->title);
	return bbp_game_folder_path(path, cap, spec->system_folder, alternative, spec->tag);
}

/* The first candidate with no entry on the card (the swap itself refuses one another owner's transaction installs
 * to, under its names lock). */
static bool fresh_game_name(const bbp_folder_owner *spec, char *path, size_t cap)
{
	for (unsigned i = 1; i <= 32; i++) {
		struct stat st;
		if (!candidate_name(spec, i, path, cap)) return false;
		if (!stat(path, &st)) continue;
		return errno == ENOENT;
	}
	return false;
}

/* where holds a folder whose owner record is not this owner's (or cannot be shown to be). */
static bool name_occupied_by_other(const bbp_folder_owner *owner, const char *where)
{
	char record[600];
	struct stat st;
	if (stat(where, &st)) return false;
	if (bbp_progress_owner_path(record, sizeof record, where, "") >= (int)sizeof record) return true;
	return owner->verify(record, owner->context) != BBP_OWNER_MATCH;
}

/* A first generation: the free name (title, then "(n) title") is chosen, built beside it and installed whole
 * (bb_gen.h: a cut finishes it or leaves nothing; the route finds a committed one by its owner). */
bool bbp_publish_game_folder(char *out, size_t cap, const bbp_folder_owner *spec)
{
	char path[512], parent[512];
	if (!spec->owner_record || !spec->owner_bytes ||
	    !bbp_game_folder_path(path, sizeof path, spec->system_folder, spec->title, spec->tag) ||
	    strlen(path) >= cap)
		return false;
	const char *leaf = strrchr(path, '/');
	int n = snprintf(parent, sizeof parent, "%.*s", (int)(leaf - path), path);
	if (n < 0 || n >= (int)sizeof parent) return false;
	if (bbm_cache_dir_exists(BB_PROGRESS_ROOT) != 1) {
		if (!ensure_folder(BB_PROGRESS_ROOT)) return false;
		bbm_cache_note_made(BB_PROGRESS_ROOT);
	}
	if (bbm_cache_dir_exists(parent) != 1) {
		if (!ensure_folder(parent)) return false;
		bbm_cache_note_made(parent);
	}
	bbg_game g;
	if (!bbp_route_spec(&g, spec, path)) return false;
	uint32_t own = spec->lease && bbg_lease_valid(g.owner, spec->lease) ? 0 : bbg_lease_take(g.owner);
	uint32_t lease = own ? own : spec->lease;
	if (!own && !spec->lease) return false;                       /* busy: another owner of this game */
	if (own) {              /* not from the route (which found it absent under its lease): confirm on the card */
		char existing[512];
		if (find_game_folder(existing, sizeof existing, spec->system_folder, spec->tag, spec->verify, spec->context,
		    false) != BBP_FOLDER_ABSENT) {
			bbg_lease_drop(g.owner, own);
			return false;
		}
	}
	/* The title, then "(n) title": a name with a folder is skipped here; one another game's transaction installs to
	 * is refused by the swap itself (bb_gen.h, BBG_TAKEN), checked and committed under its names lock. */
	bbg_result r = BBG_TAKEN;
	for (unsigned i = 1; r == BBG_TAKEN && i <= 32; ++i) {
		if (i > 1 && !candidate_name(spec, i, path, sizeof path)) break;
		const char *cand_leaf = strrchr(path, '/');
		int cached_hit = cand_leaf ? bbm_cache_lookup(parent, cand_leaf + 1, NULL, NULL) : -1;
		if (cached_hit == 1) continue;
		if (cached_hit < 0) {
			struct stat info;
			if (!stat(path, &info)) continue;
			if (errno != ENOENT) break;
		}
		if (strlen(path) >= cap || (i > 1 && !bbp_route_spec(&g, spec, path))) break;
		g.lease = lease;
		bbg_source src = {.kind = BBG_KIND_MOVE, .fill = publish_fill, .context = (void *)spec,
			.reports_files = !spec->fill || spec->fill_reports_files};   /* game.id and the receipt: verified writers */
		r = bbg_swap(&g, &src);
		if (r == BBG_FOREIGN) r = BBG_TAKEN;   /* another game's folder took this name since it was looked at: the next */
	}
	if (own) bbg_lease_drop(g.owner, own);
	if (r != BBG_OK) return false;
	memcpy(out, path, strlen(path) + 1);
	bbm_cache_note_added(parent, strrchr(path, '/') + 1, true, 0);
	return true;
}

/* The dated list of this game's whole backups, then the put-back question (the cards), then the chosen one restored
 * whole by one swap (bb_gen.h): from the hold card (the held folder set aside by the same transaction) or from the
 * game's options. 1 restored, 0 nothing chosen (Back, or no backup), -1 it could not be done. */
/* 1 restored, 0 nothing chosen (Back, or no backup), -1 it could not be done (the SD error), -2 the card is full (the
 * card-full notice was shown). A list that could not be read is the SD error, never "Nothing kept yet." */
uint32_t bbp_session_lease(void)
{
	launch_memory *m = bbp_launch_memory();
	return __atomic_load_n(&m->lease, __ATOMIC_ACQUIRE);
}

static int pick_and_restore(const bbg_game *g, bbm_pick_reason why)
{
	const bbm_cards *c = bbm_get_cards();
	enum { MAX = 8 };
	bbg_whole w[MAX];
	bbm_whole_backup list[MAX];
	if (!c || !c->pick_whole) return -1;
	int n = bbg_whole_list(g, w, MAX);
	if (n < 0) return -1;
	for (int i = 0; i < n; i++) {
		memset(&list[i], 0, sizeof list[i]);
		snprintf(list[i].path, sizeof list[i].path, "%.*s", (int)sizeof list[i].path - 1, w[i].dir);   /* shown only */
		list[i].when = (time_t)w[i].when;
		list[i].file_count = w[i].members;
	}
	int pick = c->pick_whole(list, n, why, c->ctx);
	if (pick < 0 || pick >= n) return 0;
	bbg_result r = why != BBM_PICK_OPTIONS ? bbg_hold_restore(g, w[pick].dir) : bbg_restore(g, w[pick].dir);
	if (r == BBG_NO_SPACE) {
		if (c->notice) c->notice(BBM_NOTICE_CARD_FULL, c->ctx);
		return -2;
	}
	return r == BBG_OK ? 1 : -1;
}

/* The last launch route ended by the player's own Back (a card answered Back, or the card-full notice): the system
 * quits quietly to the menu instead of showing the SD error. Set and read on the launch thread. */
static bool route_declined;
bool bbp_route_declined(void) { return route_declined; }
/* The batch's worker alone sets and reads these: the menu generation its wait ended on, and whether its last route
 * stood back (a menu held saves or wrote since, or another owner had the game's lease: transient, come back). */
static bool route_menu_held;
static unsigned route_generation;
#ifndef BB_RESIDENT_MODULE_BUILD
bool bb_menu_saves_clear(unsigned generation) __attribute__((weak));   /* bb_setup.c; host suites without Setup */
#define MENU_SAVES_CLEAR() (!bb_menu_saves_clear || bb_menu_saves_clear(route_generation))
#else
#define MENU_SAVES_CLEAR() bb_menu_saves_clear(route_generation)
#endif
void bbp_route_batch_generation(unsigned generation) { route_generation = generation; }
bool bbp_route_menu_held(bool clear) { bool was = route_menu_held; if (clear) route_menu_held = false; return was; }
/* The app takes the lease. Keep the retry decision with the batch's
 * generation and retry flag in the resident module. */
bool bbp_route_stand_back(bool has_lease)
{
	route_menu_held = !has_lease || !MENU_SAVES_CLEAR();
	return route_menu_held;
}
void bbp_route_clear_declined(void) { route_declined = false; }

/* The hold card's way out. Nothing to pick, or Back: the game stays held, every byte kept. */
static bool route_hold(const bbg_game *g, bool name_used)
{
	int r = pick_and_restore(g, name_used ? BBM_PICK_HOLD_NAME_USED : BBM_PICK_HOLD);
	if (r == 0 || r == -2) route_declined = true;      /* Back, or told the card is full: a quiet return */
	return r == 1;
}

/* "Older saves couldn't be read" once per run and owner (nothing changed; the current copy plays). */
static bool first_told(char what, const char *owner)
{
	launch_memory *m = bbp_launch_memory();
	char key[BBG_OWNER + 1];
	snprintf(key, sizeof key, "%c%.16s", what, owner);
	for (unsigned i = 0; i < m->ntold; i++) if (!strcmp(m->told[i], key)) return false;
	char (*more)[BBG_OWNER + 1] = realloc(m->told, (m->ntold + 1) * sizeof *more);
	if (!more) return true;
	m->told = more;
	memcpy(m->told[m->ntold++], key, sizeof key);
	return true;
}
static bool first_unreadable(const char *owner) { return first_told('u', owner); }

/* Exactly one in-game save per slot: another .sav in a slot of the game's folder (one dropped in by hand) is not
 * picked; it is left as it is and the player is told once per run. */
static bool other_save_in(const char *folder, const bbm_folder_probe *fp)
{
	char name[BBG_SAVE_NAME], want[BBG_SAVE_NAME + 8], slot[600];
	if (!bbg_folder_save_name(folder, name)) return false;
	if (!name[0]) return false;                     /* no recorded name: nothing to compare with */
	snprintf(want, sizeof want, "%s" BBP_BATTERY_EXT, name);
	bool other = false;
	if (fp && fp->ok && !fp->has_other_slot) {
		if (!fp->has_slot1 || snprintf(slot, sizeof slot, "%s/Slot 1", folder) >= (int)sizeof slot) return false;
		DIR *s = opendir(slot);
		for (struct dirent *f; s && !other && (f = readdir(s));) {
			size_t n = strlen(f->d_name);
			other = n > 4 && !strcasecmp(f->d_name + n - 4, ".sav") && strcmp(f->d_name, want);
		}
		if (s) closedir(s);
		return other;
	}
	DIR *d = opendir(folder);
	for (struct dirent *e; d && !other && (e = readdir(d));) {
		if (strncmp(e->d_name, "Slot ", 5) || bbm_join_path(slot, sizeof slot, folder, e->d_name) >= (int)sizeof slot)
			continue;
		DIR *s = opendir(slot);
		for (struct dirent *f; s && !other && (f = readdir(s));) {
			size_t n = strlen(f->d_name);
			other = n > 4 && !strcasecmp(f->d_name + n - 4, ".sav") && strcmp(f->d_name, want);
		}
		if (s) closedir(s);
	}
	if (d) closedir(d);
	return other;
}
static void tell_other_save(const char *folder, const route_lease *rl, const bbm_folder_probe *fp)
{
	const bbm_cards *c = bbm_get_cards();
	if (c && c->notice && other_save_in(folder, fp) && first_told('s', rl->key)) c->notice(BBM_NOTICE_OTHER_SAVE, c->ctx);
}

static void tell_unreadable(const route_lease *rl)
{
	const bbm_cards *c = bbm_get_cards();
	if (c && c->notice && first_unreadable(rl->key)) c->notice(BBM_NOTICE_UNREADABLE, c->ctx);
}



static bbp_route_result route_found(char *out, const bbp_folder_owner *owner, const bbg_game *g, bbp_legacy_result legacy,
	void *legacy_context, bool create, route_lease *rl, bbm_folder_probe *fp)
{
	bbm_receipt_data pre_rd = {0};
	bool pre_fb = false;
	int receipt = owner->move ? bbm_receipt_state_load(out, create ? &pre_rd : NULL, &pre_fb) : 0;
	bbp_route_result ret = BBP_ROUTE_BLOCKED;
	if (receipt < 0) { rl->held = create; goto done; }       /* damaged or unknown: never "not moved" */
	bool moved = receipt > 0;
	if (moved && owner->folder_authoritative) { ret = BBP_ROUTE_NEW; goto done; }   /* through done: the loaded receipt is freed */
	bool may_move = !owner->move_ok || owner->move_ok(legacy_context);
	const bbm_cards *c = owner->batch ? NULL : bbm_get_cards();   /* a batch never asks: the launch will */
	if (legacy == BBP_LEGACY_UNREADABLE) {                    /* the old folders could not be read: told, current plays */
		if (moved && create && c) tell_unreadable(rl);
		ret = moved ? BBP_ROUTE_NEW : BBP_ROUTE_BLOCKED;
		goto done;
	}
	if (!moved) { ret = legacy == BBP_LEGACY_CLEAR ? BBP_ROUTE_NEW : BBP_ROUTE_BLOCKED; goto done; }
	if (legacy == BBP_LEGACY_CLEAR && owner->old_save_taken && *owner->old_save_taken) { ret = BBP_ROUTE_NEW; goto done; }
	if (legacy == BBP_LEGACY_PRESENT && !may_move) { ret = owner->settled_plays ? BBP_ROUTE_NEW : BBP_ROUTE_BLOCKED; goto done; }
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
	if (fp && fp->ok ? fp->has_slot_layout : bbp_slot_layout(out)) { ret = BBP_ROUTE_NEW; goto done; }
#endif
	if (!create) {
		ret = !owner->settled_plays && legacy == BBP_LEGACY_PRESENT && bbm_legacy_deferred(owner->move) ?
			BBP_ROUTE_BLOCKED : BBP_ROUTE_NEW;
		goto done;
	}
	bbm_job job = {.lease = rl->lease, .answer = BBM_CHOICE_HOLD};
	snprintf(job.owner, sizeof job.owner, "%s", rl->key);
	for (unsigned round = 0; round < 4; round++) {
		bbm_question q;
		bbm_sync r = bbm_resync_bounded_pre(out, owner->move, NULL, &job, &rl->handed, &q,
			round == 0 ? &pre_rd : NULL, round == 0 && pre_fb, round == 0 && fp && fp->ok && !fp->has_pending);
		if (r != BBM_SYNC_CLEAN && fp) fp->ok = false;       /* a swap or update may have changed folder entries */
		if (rl->handed) goto done;
		switch (r) {
		case BBM_SYNC_CLEAN: case BBM_SYNC_UPDATED:
			ret = BBP_ROUTE_NEW; goto done;
		case BBM_SYNC_NO_SPACE:
			if (bbg_peek(g) != BBG_OK) goto done;
			if (c && c->notice) c->notice(BBM_NOTICE_CARD_FULL, c->ctx);
			ret = BBP_ROUTE_NEW; goto done;
		case BBM_SYNC_UNREADABLE:
			if (bbg_peek(g) != BBG_OK) goto done;
			if (c) tell_unreadable(rl);
			ret = BBP_ROUTE_NEW; goto done;
		case BBM_SYNC_DEFERRED:
			if (owner->settled_plays && job.answer == BBM_CHOICE_HOLD) {
				ret = bbg_peek(g) == BBG_OK ? BBP_ROUTE_NEW : BBP_ROUTE_BLOCKED;
				goto done;
			}
			job.answer = BBM_CHOICE_HOLD;
			continue;
		case BBM_SYNC_ASK: {
			if (!c || !c->ask) goto done;
			job.snapshot = q.info.snapshot;
			job.answer = c->ask(&q.info, c->ctx);
			if (job.answer == BBM_CHOICE_HOLD) { route_declined = true; goto done; }
			continue;
		}
		case BBM_SYNC_HOLD:
			(void)g; rl->held = true; goto done;
		default:
			goto done;
		}
	}
done:
	bbm_receipt_free(&pre_rd);
	return ret;
}

static bool route_game_leased(bbg_game *g, const bbp_folder_owner *owner, const char *folder, uint32_t lease)
{
	if (!bbp_route_spec(g, owner, folder)) return false;
	g->lease = lease;
	return true;
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
static bbp_owner_job owner_job BB_LATE_BSS;
static void *owner_job_context BB_LATE_BSS;
static bool owner_job_each BB_LATE_BSS, owner_job_read_only BB_LATE_BSS;
bool bbp_owner_job_each(bool on)
{
	owner_job_each = on && owner_job;
	return owner_job != NULL;
}
bool bbp_launch_armed(void) __attribute__((weak));
void bbp_launch_end(void) __attribute__((weak));
int bbp_visit_owner(int (*shell_op)(const char *path), const char *path, bbp_owner_job job, void *context, bool read_only)
{
	if (!shell_op || !path || !job || owner_job) return -1;
	owner_job = job, owner_job_context = context, owner_job_read_only = read_only;
	int r = shell_op(path);
	owner_job = NULL, owner_job_each = owner_job_read_only = false;
	if (!read_only && bbp_launch_armed && !bbp_launch_armed() && bbp_launch_end) bbp_launch_end();
	return r;
}

bool bbp_launch_skips_look(const bbp_folder_owner *owner) __attribute__((weak));   /* bb_slot_launch.c (host: absent) */
bool bbp_slot_game(const bbp_folder_owner *owner, const char *folder, bbp_game *out)
{
	const bbm_game *move = owner ? owner->move : NULL;
	if (!move || !move->old || !move->old->system || !move->old->system[0] || !folder) return false;
	*out = *move->old;
	if (move->dest_history_key) out->history_key = move->dest_history_key;
	out->progress_dir = folder;
	return true;
}

/* A slot-managed game as the slot engine opens it (it may have no Slot 1: the bound slot is checked at play). */
bbg_game bbm_slot_managed(const bbg_game *g)
{
	bbg_game managed = *g;
	managed.slot_management = true, managed.dirs = NULL;
	return managed;
}

/* BUSY from the generation engine: a slot action's journal or layout marker. Only the slot engine opens such a folder,
 * recovering its journal first; without one registered it stays BUSY: the launch is refused, nothing is written. */
#ifndef BB_RESIDENT_MODULE_BUILD
bbg_result bbp_slot_recover(const bbg_game *managed, const bbp_game *game) __attribute__((weak));
#endif
static bbg_result slot_recover(const bbp_folder_owner *owner, const bbg_game *g, const char *folder)
{
#ifndef BB_RESIDENT_MODULE_BUILD
	if (!bbp_slot_recover) return BBG_BUSY;   /* no slot engine in this build */
#endif
	/* never on the batch's worker (its flag, or its listing scope): the slot engine shares the menu's overlay; the
	 * game stays for the player's own start, where the engine recovers it */
	if (owner->batch || bbm_batch_cache_active()) return BBG_BUSY;
	bbp_game game;
	if (!bbp_slot_game(owner, folder, &game)) return BBG_BUSY;   /* no slot descriptor: the journal stays */
	bbg_game managed = bbm_slot_managed(g);
	bbg_result r = bbp_slot_recover(&managed, &game);
	return r == BBG_OK ? bbg_recover(&managed) : r;
}

/* A read-only look at a slot-managed folder: the layout marker alone does not stop it, a slot action's journal does. */
static bbg_result slot_peek(const bbg_game *g, const char *folder)
{
	bbg_result r = bbg_peek(g);
	char journal[BBG_PATH];
	bool is_dir = false;
	if (r != BBG_BUSY || snprintf(journal, sizeof journal, "%s/" BBP_SLOT_JOURNAL, folder) >= (int)sizeof journal ||
	    bbfs_stat(journal, &is_dir, NULL) != BBFS_ABSENT)
		return r;
	bbg_game managed = bbm_slot_managed(g);
	return bbg_peek(&managed);
}
#else
#define slot_recover(owner, g, folder) BBG_BUSY
#define slot_peek(g, folder) bbg_peek(g)
#endif

/* HOLD_NAME_USED: held because another game's folder uses its live name; the way out installs under a fresh one. */
typedef enum { OWNER_SETTLED, OWNER_ABSENT, OWNER_HOLD, OWNER_BLOCKED, OWNER_HOLD_NAME_USED } owner_kind;

/* A known live name (found on the card, installed by recovery, or put back by the hold card): its owner record is
 * confirmed there, then (settle) its generation, its interrupted receipt work and Toss are finished, or (read-only)
 * found finished. HOLD leaves g->game_dir on it. */
static owner_kind owner_state_at(char *out, size_t cap, const bbp_folder_owner *owner, bbg_game *g, uint32_t lease,
	const char *live, bool settle, bbm_folder_probe *fp)
{
	if (fp) memset(fp, 0, sizeof *fp);
	char record[512];
	int n = bbp_progress_owner_path(record, sizeof record, live, "");
	if (n < 0 || n >= (int)sizeof record || strlen(live) >= cap || owner->verify(record, owner->context) != BBP_OWNER_MATCH)
		return OWNER_BLOCKED;
	if (out != live) memmove(out, live, strlen(live) + 1);
	if (!route_game_leased(g, owner, out, lease)) return OWNER_BLOCKED;
	if (!settle) {
		if (slot_peek(g, out) != BBG_OK || bbm_probe_folder(g, out, fp)) return OWNER_BLOCKED;
		if (!TOSS_PENDING(out)) return OWNER_SETTLED;
		return continue_toss_on_self() && !owner->peek_only && !bbp_session_lease() && !bbg_names_held() &&
			TOSS_RECOVER(out) ? OWNER_SETTLED : OWNER_BLOCKED;
	}
	bbg_result r = bbg_recover(g);
	if (r == BBG_BUSY) r = slot_recover(owner, g, out);   /* a slot-managed folder: the slot engine's own recovery */
	if (r == BBG_OK) r = bbm_recover_pending_probe(g, out, g->backup_dir, fp);
	if (r == BBG_HOLD) return OWNER_HOLD;
	if (r != BBG_OK) return OWNER_BLOCKED;
	return TOSS_RECOVER(out) ? OWNER_SETTLED : OWNER_BLOCKED;
}

static owner_kind owner_state(char *out, size_t cap, const bbp_folder_owner *owner, bbg_game *g, uint32_t lease,
	bool settle, bool visiting, bbm_folder_probe *fp)
{
	if (fp) memset(fp, 0, sizeof *fp);
	if (owner->known_live && *owner->known_live && strlen(owner->known_live) < BBG_PATH) {
		char live[BBG_PATH];
		memcpy(live, owner->known_live, strlen(owner->known_live) + 1);
		if (owner_state_at(out, cap, owner, g, lease, live, false, fp) == OWNER_SETTLED) return OWNER_SETTLED;
	}
	/* in a batch, its listing of the system folder: kept current through the journal's names (cache_name_hook) */
	bbp_folder_result found = find_game_folder(out, cap, owner->system_folder, owner->tag, owner->verify,
		owner->context, true);
	if (found == BBP_FOLDER_UNREADABLE) return OWNER_BLOCKED;
	if (found == BBP_FOLDER_FOUND) return owner_state_at(out, cap, owner, g, lease, out, settle, fp);
	char probe[600], where[BBG_PATH];
	if (snprintf(probe, sizeof probe, "%s/%s/x", BB_PROGRESS_ROOT, owner->system_folder) >= (int)sizeof probe ||
	    !route_game_leased(g, owner, probe, lease))
		return OWNER_BLOCKED;
	g->game_dir[0] = 0;
	if (settle && visiting) {   /* A first visit needs no fence file. Recover only an interrupted operation. */
		bbg_result peek = bbg_peek(g);
		if (peek == BBG_ABSENT) return OWNER_ABSENT;
		if (peek == BBG_UNKNOWN) return OWNER_BLOCKED;
	}
	if (settle && !bbg_ensure_boot()) return bbg_peek(g) == BBG_ABSENT ? OWNER_ABSENT : OWNER_BLOCKED;
	bbg_result r = settle ? bbg_recover_find(g, where) : bbg_peek(g);
	if (r == BBG_ABSENT) return OWNER_ABSENT;
	if ((r == BBG_HOLD || r == BBG_FOREIGN) && settle && where[0]) {
		bool used = r == BBG_FOREIGN || name_occupied_by_other(owner, where);
		if (used) {
			char fresh[512];
			if (!fresh_game_name(owner, fresh, sizeof fresh) || strlen(fresh) >= sizeof g->game_dir) return OWNER_BLOCKED;
			memcpy(where, fresh, strlen(fresh) + 1);
		}
		snprintf(g->game_dir, sizeof g->game_dir, "%s", where);
		return used ? OWNER_HOLD_NAME_USED : OWNER_HOLD;
	}
	if (r != BBG_OK || !settle || !where[0]) return OWNER_BLOCKED;
	return owner_state_at(out, cap, owner, g, lease, where, settle, fp);   /* a committed first move, now installed */
}

/* ---- counting (the batch planner): the same classification, read from the batch's cached listings ------------ */
typedef struct { const bbg_game *g; bool seen; } tx_seen;
static bool tx_seen_visit(const char *name, bool is_dir, uint64_t size, void *ctx)
{
	(void)is_dir; (void)size;
	tx_seen *t = ctx;
	if (bbg_tx_name(t->g, name)) t->seen = true;
	return !t->seen;
}

/* A batch reads each system folder once: a game's transactions are looked for in that listing (true outside a
 * batch: one game, one listing). The listing is dropped when a transaction changes it (bbg_changes). */
static bool tx_may_exist(const bbg_game *g)
{
	if (!bbm_batch_cache_active()) return true;
	tx_seen t = {.g = g};
	return !bbm_cache_visit(g->system_dir, tx_seen_visit, &t) || t.seen;
}

/* Whether the owner's backup group exists at all, from the batch's listing of Backups (true: look, or unknown). */
static bool group_may_exist(const bbg_game *g)
{
	const char *leaf = strrchr(g->backup_dir, '/');
	char parent[SAFE_PATH_CAP];
	if (!leaf || !bbm_batch_cache_active() || snprintf(parent, sizeof parent, "%.*s", (int)(leaf - g->backup_dir),
	    g->backup_dir) >= (int)sizeof parent)
		return true;
	return bbm_cache_lookup(parent, leaf + 1, NULL, NULL) != 0;
}

int bbp_count_owner(const bbp_folder_owner *owner, char receipts[BBG_PATH], bool *pending)
{
	char out[512], probe[512];
	bbg_game g;
	*pending = false;
	receipts[0] = 0;
	if (!owner) return -1;
	bbp_folder_result found = find_game_folder(out, sizeof out, owner->system_folder, owner->tag, owner->verify,
		owner->context, true);
	if (found == BBP_FOLDER_UNREADABLE) return -1;
	if (found == BBP_FOLDER_FOUND) {
		if (!bbp_route_spec(&g, owner, out)) return -1;
		bbg_result pr = slot_peek(&g, out);                   /* a slot layout alone is settled, its journal is not */
		if (pr != BBG_OK && pr != BBG_BUSY) return -1;        /* held, foreign or unknown: not counted */
		*pending = pr == BBG_BUSY || bbm_pending_files(&g, out) || TOSS_PENDING(out);
		if (strlen(out) >= BBG_PATH) return -1;
		memcpy(receipts, out, strlen(out) + 1);
		return 1;
	}
	if (snprintf(probe, sizeof probe, "%s/%s/x", BB_PROGRESS_ROOT, owner->system_folder) >= (int)sizeof probe ||
	    !bbp_route_spec(&g, owner, probe))
		return -1;
	g.game_dir[0] = 0;
	if (tx_may_exist(&g)) {
		if (bbg_committed_next(&g, receipts)) { *pending = true; return 1; }   /* the next start installs it */
		bbg_result pr = bbg_peek(&g);
		return pr == BBG_ABSENT ? 0 : -1;
	}
	if (!group_may_exist(&g)) return 0;                        /* no backups at all: a first move */
	bbg_result vr = bbg_vacant_state(&g);
	return vr == BBG_ABSENT ? 0 : -1;
}

/* Drawings and Settings: their folder's generation state, from the same readers. */
bbg_result bbp_family_state(const bbg_game *g) { return bbg_peek(g); }

/* A launch never moves a game: it plays the released layout at once, and the batch moves the game behind the menu
 * when it is idle. Host suites written for launch-time moves keep them (on by default, a case can turn it off). */
#if !defined(__3DS__) && !defined(BB_RESIDENT_MODULE_BUILD)
bool bbp_host_launch_moves = true;
#define LAUNCH_MOVES bbp_host_launch_moves
#else
#define LAUNCH_MOVES false
#endif

/* Setup's batch has finished on this card (its receipt): from then on a game with nothing on the card gets its folder
 * at its first launch. Before that a launch makes no folder at all: the game plays the released layout and the batch,
 * which plans again after every launch, picks up what it wrote. Once seen, never looked for again. */
static bool setup_moved(void)
{
	static bool seen BB_LATE_BSS;
	struct stat st;
	if (!seen) seen = !stat(BBP_SETUP_MOVE_RECEIPT, &st);
	return seen;
}

bbp_route_result bbp_route_locked(char *out, size_t cap, const bbp_folder_owner *owner,
	bbp_legacy_result (*check_legacy)(void *), void *legacy_context, bool create, route_lease *rl)
{
	bbg_game g;
	bbm_folder_probe fp = {0};
	BB_TIMING("route begin %s\n", owner->title);
	owner_kind k = owner_state(out, cap, owner, &g, rl->lease, create, false, &fp);
	BB_TIMING("route owner %d\n", (int)k);
	for (unsigned round = 0; round < 3; round++) {
		if (k == OWNER_HOLD || k == OWNER_HOLD_NAME_USED) {      /* the hold card; Back keeps every byte */
			if (!create || owner->batch || !route_hold(&g, k == OWNER_HOLD_NAME_USED)) return BBP_ROUTE_BLOCKED;
			char live[BBG_PATH];
			snprintf(live, sizeof live, "%s", g.game_dir);          /* the name it installed to: kept, never looked up */
			k = owner_state_at(out, cap, owner, &g, rl->lease, live, true, &fp);
			continue;
		}
		if (k == OWNER_BLOCKED) return BBP_ROUTE_BLOCKED;
		if (k == OWNER_ABSENT && !create) return BBP_ROUTE_LEGACY;
		bbp_legacy_result legacy = check_legacy(legacy_context);
		BB_TIMING("route legacy %d\n", (int)legacy);
		if (k == OWNER_SETTLED) {
			rl->held = false;
			if (!fp.ok && create) (void)bbm_probe_folder(&g, out, &fp);
			if (owner->move && (!fp.ok || fp.has_ring)) bbm_ring_publish(out, owner->move);
			bbp_route_result r = route_found(out, owner, &g, legacy, legacy_context, create, rl, &fp);
			if (r == BBP_ROUTE_NEW && create && !owner->batch) tell_other_save(out, rl, &fp);
			if (!rl->held) return r;
			k = OWNER_HOLD;                                         /* held by its own check: g.game_dir is out */
			continue;
		}
		/* Absent on the card, under the lease: the only place a live name is made for this owner. */
		bbp_folder_owner staged = *owner;
		staged.lease = rl->lease;
		if (legacy == BBP_LEGACY_CLEAR) {
			bool taken = owner->old_save_taken && *owner->old_save_taken;   /* another game's files: never played */
			if (create && !owner->batch && !taken && !LAUNCH_MOVES && !setup_moved()) return BBP_ROUTE_LEGACY;
			int published = !owner->batch && !staged.fill && staged.launch_publish ?
				staged.launch_publish(out, cap, &staged) : bbp_publish_game_folder(out, cap, &staged);
			if (published <= 0) {
				if (published < 0) route_declined = true;
				return BBP_ROUTE_BLOCKED;
			}
			const bbm_cards *c = bbm_get_cards();          /* the old save was another game's: started without it */
			if (owner->old_save_taken && *owner->old_save_taken && !owner->batch && c && c->notice)
				c->notice(BBM_NOTICE_OLD_SAVE_TAKEN, c->ctx);
			return BBP_ROUTE_NEW;
		}
		if (cap) out[0] = 0;
		/* the batch's worker (its flag, or a route inside its listing scope; never the player's thread). The old-file
		 * proof (move_ok) reads receipts, records and files: only where a move can follow, never in an ordinary launch. */
		bool may_act = legacy == BBP_LEGACY_PRESENT && owner->move &&
			(owner->batch || (bbm_batch_cache_active() && !bbm_get_cards()) || LAUNCH_MOVES);
		bool may_move = may_act && (!owner->move_ok || owner->move_ok(legacy_context));
		if (may_move) {
			bbm_result moved = bbm_move_cartridge(out, cap, &staged, owner->move, legacy_context);
			if (moved == BBM_MOVED) return BBP_ROUTE_NEW;
			if (cap) out[0] = 0;
			/* the old layout is writable only before the move's commit: anything of this owner's on the card now
			 * (a committed move, an installed or held folder, or unknown) holds the launch instead */
			char probe_out[512];
			if (owner_state(probe_out, sizeof probe_out, owner, &g, rl->lease, true, false, NULL) != OWNER_ABSENT) return BBP_ROUTE_BLOCKED;
		}
		return legacy == BBP_LEGACY_PRESENT ? BBP_ROUTE_LEGACY : BBP_ROUTE_BLOCKED;
	}
	return BBP_ROUTE_BLOCKED;
}

int bbp_slot_receipt_state(const char *folder) { return bbm_receipt_state(folder); }

bool bbp_first_move_complete(const char *folder) { return folder && bbm_receipt_first_move_only(folder); }

typedef struct {
	const char *sys_dir, *tag;
	bbp_owner_result (*verify)(const char *, void *);
	void *context;
	int found;
} moved_scan;

/* One entry of the system folder: false stops (found is decided: 1 taken, -1 unknown). */
static bool moved_visit(const char *name, bool is_dir, uint64_t size, void *ctx)
{
	(void)is_dir; (void)size;
	moved_scan *m = ctx;
	size_t nl = strlen(name);
	bool pending = !strncmp(name, ".gen-", 5) && nl > 6 &&
		(!strcmp(name + nl - 5, "-next") || !strcmp(name + nl - 6, "-build"));
	if (pending) {
		/* another game's transaction installing to a folder of this tag claims the old files too (read
		 * through its manifest's destination only; one without a readable destination claims nothing yet) */
		char tx[768], live[BBG_PATH], gid[800];
		if (bbm_join_path(tx, sizeof tx, m->sys_dir, name) >= (int)sizeof tx || strlen(tx) >= BBG_PATH) {
			m->found = -1;
			return false;
		}
		bbfs_rc dr = bbg_tx_destination(tx, live);
		if (dr == BBFS_ABSENT || dr == BBFS_BAD) return true;   /* no destination yet (an early build): claims nothing */
		if (dr != BBFS_OK) { m->found = -1; return false; }      /* not readable: unknown, never skipped */
		const char *leaf = strrchr(live, '/');
		if (!has_tag(leaf ? leaf + 1 : live, m->tag)) return true;
		if (bbp_progress_owner_path(gid, sizeof gid, tx, "") >= (int)sizeof gid) { m->found = -1; return false; }
		bbp_owner_result ov = m->verify(gid, m->context);
		if (ov == BBP_OWNER_UNREADABLE) { m->found = -1; return false; }   /* unknown, never "taken" */
		if (ov != BBP_OWNER_MATCH) { m->found = 1; return false; }
		return true;
	}
	if (name[0] == '.' || !has_tag(name, m->tag)) return true;
	char sub[768], gid[800];
	unsigned moved_files = 0;
	if (bbm_join_path(sub, sizeof sub, m->sys_dir, name) >= (int)sizeof sub ||
	    bbp_progress_owner_path(gid, sizeof gid, sub, "") >= (int)sizeof gid) { m->found = -1; return false; }
	bbp_owner_result ov = m->verify(gid, m->context);
	if (ov == BBP_OWNER_UNREADABLE) { m->found = -1; return false; }
	if (ov != BBP_OWNER_OTHER) return true;
	if (!bbm_count_receipt(sub, false, &moved_files)) { m->found = -1; return false; }
	if (moved_files > 0) { m->found = 1; return false; }
	return true;
}

int bbp_tag_moved_by_other(const char *system_folder, const char *tag,
	bbp_owner_result (*verify)(const char *, void *), void *context)
{
	char sys_dir[512];
	if (!system_folder || !tag || !verify ||
	    bbm_join_path(sys_dir, sizeof sys_dir, BB_PROGRESS_ROOT, system_folder) >= (int)sizeof sys_dir)
		return -1;
	moved_scan m = {.sys_dir = sys_dir, .tag = tag, .verify = verify, .context = context};
	if (bbm_batch_cache_active()) {                       /* Setup's batch: its listing, kept current */
		int exists = bbm_cache_dir_exists(sys_dir);
		if (exists == 0) return 0;
		if (exists == 1 && bbm_cache_visit(sys_dir, moved_visit, &m)) return m.found;
	}
	DIR *d = opendir(sys_dir);
	if (!d) return errno == ENOENT ? 0 : -1;
	for (;;) {
		errno = 0;
		struct dirent *e = readdir(d);
		if (!e) { if (errno) m.found = -1; break; }
		if (!moved_visit(e->d_name, false, 0, &m)) break;
	}
	closedir(d);
	return m.found;
}

int bbp_settle_owner(const bbp_folder_owner *owner, char *out, size_t cap, bool *moved)
{
	bbg_game g;
	char probe[512];
	if (moved) *moved = false;
	if (cap) out[0] = 0;
	if (!owner || snprintf(probe, sizeof probe, "%s/%s/x", BB_PROGRESS_ROOT, owner->system_folder) >= (int)sizeof probe ||
	    !bbp_route_spec(&g, owner, probe))
		return -1;
	uint32_t lease = bbg_lease_take(g.owner);
	if (!lease) return -1;                                        /* busy: the game's session or a launch */
	owner_kind k = owner_state(out, cap, owner, &g, lease, true, false, NULL);
	int receipt = k == OWNER_SETTLED ? bbm_receipt_state(out) : 0;
	bbg_lease_drop(g.owner, lease);
	if (k == OWNER_SETTLED && receipt < 0) return -1;
	if (moved) *moved = receipt > 0;
	return k == OWNER_SETTLED ? 1 : k == OWNER_ABSENT ? 0 : -1;
}

/* Earlier saves from the game's options, before play: the owner classified like a launch (a held game gets the hold
 * card's way out), then its list and put-back question, under the game's reservation. One entry for every system's
 * row, so the row can move. 1 restored, 0 nothing chosen, BUSY reserved, FLAT on the old layout, -1 not done.
 * The menu drains the inventory worker before visiting. */
int bbp_earlier_saves(const bbp_folder_owner *owner)
{
	bbg_game g;
	char probe[512], out[512];
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
	bool visiting = owner_job != NULL, read_only = visiting && owner_job_read_only;
	if (!read_only && owner && owner_job && bbp_launch_skips_look && bbp_launch_skips_look(owner)) return 0;
#else
	const bool visiting = false, read_only = false;
#endif
	if (!owner || snprintf(probe, sizeof probe, "%s/%s/x", BB_PROGRESS_ROOT, owner->system_folder) >= (int)sizeof probe ||
	    !bbp_route_spec(&g, owner, probe))
		return -1;
	uint32_t lease = bbg_lease_take(g.owner);
	if (!lease || bbg_names_held()) {                   /* busy: the game's session, a launch, or a move (never waited for) */
		if (lease) bbg_lease_drop(g.owner, lease);
		return BBP_EARLIER_BUSY;
	}
	owner_kind k = owner_state(out, sizeof out, owner, &g, lease, !read_only && !owner->peek_only, visiting, NULL);
	bbp_legacy_result legacy = !read_only && k == OWNER_ABSENT && owner->move && owner->move->old ?
		bbp_legacy_saves(owner->move->old, 1) : BBP_LEGACY_UNREADABLE;
	if (legacy == BBP_LEGACY_PRESENT) {
		bbg_lease_drop(g.owner, lease);
		return owner->keeps_flat ? BBP_EARLIER_FLAT : BBP_EARLIER_BUSY;
	}
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
	bbp_owner_job job = owner_job;
	if (job && !owner_job_each && !read_only) owner_job = NULL;   /* nested Earlier saves shows the list */
	if (job) {
		bbp_game game;
		int jr = read_only && k == OWNER_ABSENT ? 0 : legacy == BBP_LEGACY_CLEAR ? BBP_EARLIER_ABSENT :
			k == OWNER_SETTLED && bbp_slot_game(owner, out, &game) ? job(&g, &game, owner_job_context) : -1;
		bbg_lease_drop(g.owner, lease);
		return jr;
	}
#endif
	int r = k == OWNER_BLOCKED ? -1 : pick_and_restore(&g, k == OWNER_HOLD ? BBM_PICK_HOLD :   /* absent: "none" */
		k == OWNER_HOLD_NAME_USED ? BBM_PICK_HOLD_NAME_USED : BBM_PICK_OPTIONS);
	if (r == -2) r = 0;                                      /* told the card is full: nothing more to say */
	bbg_lease_drop(g.owner, lease);
	return r;
}

bbp_owner_result bbp_verify_cartridge_owner(const char *path, void *context)
{
	const bbp_cartridge_owner *owner = context;
	unsigned marker = owner->marker_bytes;
	if (marker != 0 && marker != BBP_OWNER_MARKER_BYTES) return BBP_OWNER_UNREADABLE;
	unsigned char record[BBP_OWNER_MARKER_BYTES + BBP_OWNER_ID_BYTES + sizeof(uint32_t)];
	size_t bytes = marker + BBP_OWNER_ID_BYTES + sizeof(uint32_t);
	if (safe_read_exact(path, record, bytes) != SAFE_NAME_PRESENT ||
	    memcmp(record, owner->record, marker)) return BBP_OWNER_UNREADABLE;
	uint32_t crc;
	memcpy(&crc, record + bytes - sizeof crc, sizeof crc);
	if (crc != crc32(0, record + marker, BBP_OWNER_ID_BYTES)) return BBP_OWNER_UNREADABLE;
	return memcmp(record, owner->record, bytes) ? BBP_OWNER_OTHER : BBP_OWNER_MATCH;
}

static bbp_legacy_result check_two_keys(void *aliases)
{
	return bbp_legacy_progress(aliases, 2);
}

bbp_route_result bbp_route_key_family(char *out, size_t cap, const bbp_folder_owner *owner,
	const bbp_game *game, const char *legacy_key, bool create)
{
	bbp_game aliases[] = {*game, *game};
	aliases[1].key = legacy_key;
	return bbp_route_game_folder(out, cap, owner, check_two_keys, aliases, create);
}

#endif

#ifndef BB_RESIDENT_MODULE_BUILD

static launch_memory launch_mem BB_MENU_BSS;
launch_memory *bbp_launch_memory(void)
{
	return &launch_mem;
}

/* A launch keeps the game's reservation through its session: the saves write to the folder it routed. It is given
 * back when the session's saves are drained (bbp_session_end), or by the next launch, which drains them first. */
bool bb_save_background_idle(void) __attribute__((weak));
bool bb_save_final_failed(void) __attribute__((weak));
static uint32_t quitting BB_MENU_BSS;

/* Its playthrough is unbound with it: a binding lives only in a session holding its reservation. */
static uint32_t session_token(void)
{
	return __atomic_load_n(&launch_mem.lease, __ATOMIC_ACQUIRE);
}

static void session_release(uint32_t lease)
{
	if (!lease || !__atomic_compare_exchange_n(&launch_mem.lease, &lease, 0, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
	__atomic_store_n(&quitting, 0, __ATOMIC_RELEASE);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
	bbp_bind_playthrough(NULL, 0, 0);
#endif
	bbg_lease_drop(launch_mem.key, lease);
}

/* The session's saves are written (bb_save's end job, on its own thread): its reservation ends now, so Earlier saves
 * and a batch work again without waiting for the next launch. A save that failed to write keeps it (its retry). */
void bbp_session_saves_done(void) { session_release(session_token()); }

/* A core with its own auto-save has no battery end job. Only a quit arms this
 * notification. A pause-time drain cannot release a playing game's lease. */
void bbp_session_drained(void)
{
	uint32_t lease = __atomic_load_n(&quitting, __ATOMIC_ACQUIRE);
	if (lease && (!bb_save_final_failed || !bb_save_final_failed())) session_release(lease);
}

void bbp_session_end(void)
{
	uint32_t lease = session_token();
	if (!lease) return;
	/* Arm before checking the queue under its lock. Either it is idle already
	 * or the writer will see our token when it publishes idle. */
	__atomic_store_n(&quitting, lease, __ATOMIC_RELEASE);
	if (!bb_save_background_idle || bb_save_background_idle()) bbp_session_drained();
}

bbp_route_result bbp_route_game_folder(char *out, size_t cap, const bbp_folder_owner *owner,
	bbp_legacy_result (*check_legacy)(void *), void *legacy_context, bool create)
{
	if (cap) out[0] = 0;
	if (!owner || !owner->system_folder || !owner->title || !owner->tag || !check_legacy) return BBP_ROUTE_BLOCKED;
	bbg_game g;
	char probe[512];
	if (snprintf(probe, sizeof probe, "%s/%s/x", BB_PROGRESS_ROOT, owner->system_folder) >= (int)sizeof probe ||
	    !bbp_route_spec(&g, owner, probe))
		return BBP_ROUTE_BLOCKED;
	/* A launch (the caller says whether it is a batch move): the previous session's saves were drained by it, so its
	 * reservation ends here, and this launch's is kept for its session. A batch only takes and drops its own. */
	bool launch = create && !owner->batch;
	if (launch) bbp_route_clear_declined();
	if (launch) session_release(session_token());
	/* One owner per game, taken before any file call (read-only lookups too: they see no swap in flight). */
	route_lease rl = {.lease = bbg_lease_take(g.owner)};
	snprintf(rl.key, sizeof rl.key, "%s", g.owner);
	bool borrowed = false;
	uint32_t active = session_token();
	if (!rl.lease && !create && active && !strcmp(launch_mem.key, g.owner)) {
		rl.lease = active;                 /* the game's own session reads its folder (pause, preview) */
		borrowed = true;
	}
	/* the batch's route: another owner has the game (Save Slots, a comparison), or, under the lease, a menu holds saves,
	 * opened since the batch's wait (and may have queued a write), or a settings write is pending: it stands back and
	 * comes again (bbp_route_menu_held), never a failure */
	if (owner->batch && bbp_route_stand_back(rl.lease != 0)) {
		if (rl.lease) bbg_lease_drop(rl.key, rl.lease);
		return BBP_ROUTE_BLOCKED;
	}
	if (!rl.lease) return BBP_ROUTE_BLOCKED;
	bbp_route_result r = bbp_route_locked(out, cap, owner, check_legacy, legacy_context, create, &rl);
	if (launch && r == BBP_ROUTE_NEW) {
		if (rl.handed || !bind_launch_slot(owner, out, rl.lease) || !bbg_lease_valid(rl.key, rl.lease)) {
			bbp_bind_playthrough(NULL, 0, 0);
			r = BBP_ROUTE_BLOCKED;
		} else {
			memcpy(launch_mem.key, rl.key, sizeof launch_mem.key);
			__atomic_store_n(&launch_mem.lease, rl.lease, __ATOMIC_RELEASE);
			return r;
		}
	}
	if (!rl.handed && !borrowed) bbg_lease_drop(rl.key, rl.lease);
	if (r != BBP_ROUTE_NEW && cap) out[0] = 0;
	return r;
}

/* ---- bounded, close-aware cancellable launch resync worker (Case G + Trace 8) ------------------------------ */

static const bbm_resync_policy *launch_policy BB_MENU_BSS;
static int resync_worker_active BB_MENU_BSS;

void bbm_set_launch_resync_policy(const bbm_resync_policy *policy)
{
	launch_policy = policy;
}

bool bbm_resync_worker_busy(void)
{
	return __atomic_load_n(&resync_worker_active, __ATOMIC_ACQUIRE) != 0;
}

typedef struct {
	char folder[SAFE_PATH_CAP];
	bbp_game old_copy;
	char old_sys[32], old_key[128], old_hist[128], old_save[SAFE_PATH_CAP];
	char old_progress[SAFE_PATH_CAP], old_name[SAFE_PATH_CAP];
	char prof_key[128], dest_hist[128];
	bbm_game game_copy;
	int cancel_flag;
	int done_flag;
	int detached_flag;
	bbm_job job;             /* this launch's lease, answer and snapshot; the lease is dropped here if the waiter gave up */
	bbm_question ask;        /* this job's question, copied to its waiter by value */
	bbm_receipt_data pre_rd;
	bool has_pre_rd, pre_from_fallback, pre_no_pending;
	bbm_sync result;
#ifdef __3DS__
	LightEvent done_ev;
#endif
	max_align_t inventory[];
} resync_job;

static bool job_cancelled(void *ctx)
{
	resync_job *j = ctx;
	return __atomic_load_n(&j->cancel_flag, __ATOMIC_ACQUIRE) != 0;
}

static void run_resync_job(resync_job *j)
{
	bbm_cancel_guard cg;
	bbm_cancel_push(&cg, job_cancelled, j);
	safe_track_job(SAFE_WRITER_POSTCARD, true);
	j->result = bbm_resync_ex_pre(j->folder, &j->game_copy, &j->job, &j->ask,
		j->has_pre_rd ? &j->pre_rd : NULL, j->pre_from_fallback, j->pre_no_pending);
	bbm_receipt_free(&j->pre_rd);
	safe_track_job(SAFE_WRITER_POSTCARD, false);
	bbm_cancel_pop(&cg);
	__atomic_store_n(&j->done_flag, 1, __ATOMIC_RELEASE);
#ifdef __3DS__
	LightEvent_Signal(&j->done_ev);
#endif
	if (__atomic_exchange_n(&j->detached_flag, 2, __ATOMIC_ACQ_REL) == 1) {
		if (j->job.lease) bbg_lease_drop(j->job.owner, j->job.lease);
		__atomic_sub_fetch(&resync_worker_active, 1, __ATOMIC_ACQ_REL);
		free(j);
	}
}

static resync_job *alloc_resync_job(const char *folder, const bbm_game *game)
{
	size_t inventory_bytes = game->item ? game->item_context_bytes : 0;
	if ((game->item && game->item_context && !inventory_bytes) ||
	    (inventory_bytes && !game->item_context) || inventory_bytes > SIZE_MAX - sizeof(resync_job))
		return NULL;
	resync_job *j = calloc(1, sizeof *j + inventory_bytes);
	if (!j) return NULL;
	snprintf(j->folder, sizeof j->folder, "%s", folder);
	j->game_copy = *game;
	j->game_copy.progress = NULL;
	j->game_copy.progress_context = NULL;
	if (inventory_bytes) {
		memcpy(j->inventory, game->item_context, inventory_bytes);
		j->game_copy.item_context = j->inventory;
	}
	if (game->old) {
		j->old_copy = *game->old;
		if (game->old->system) { snprintf(j->old_sys, sizeof j->old_sys, "%s", game->old->system); j->old_copy.system = j->old_sys; }
		if (game->old->key) { snprintf(j->old_key, sizeof j->old_key, "%s", game->old->key); j->old_copy.key = j->old_key; }
		if (game->old->history_key) { snprintf(j->old_hist, sizeof j->old_hist, "%s", game->old->history_key); j->old_copy.history_key = j->old_hist; }
		if (game->old->save_dir) { snprintf(j->old_save, sizeof j->old_save, "%s", game->old->save_dir); j->old_copy.save_dir = j->old_save; }
		if (game->old->progress_dir) { snprintf(j->old_progress, sizeof j->old_progress, "%s", game->old->progress_dir); j->old_copy.progress_dir = j->old_progress; }
		if (game->old->save_name) { snprintf(j->old_name, sizeof j->old_name, "%s", game->old->save_name); j->old_copy.save_name = j->old_name; }
		j->game_copy.old = &j->old_copy;
	}
	if (game->profile_key) { snprintf(j->prof_key, sizeof j->prof_key, "%s", game->profile_key); j->game_copy.profile_key = j->prof_key; }
	if (game->dest_history_key) { snprintf(j->dest_hist, sizeof j->dest_hist, "%s", game->dest_history_key); j->game_copy.dest_history_key = j->dest_hist; }
	j->result = BBM_SYNC_FAILED;
	return j;
}

#ifdef __3DS__
static void resync_thread_entry(void *arg) { run_resync_job((resync_job *)arg); }
#else
static void *resync_thread_entry(void *arg) { run_resync_job((resync_job *)arg); return NULL; }
static uint64_t mono_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}
#endif

bbm_sync bbm_resync_bounded_pre(const char *folder, const bbm_game *game, const bbm_resync_policy *policy,
	const bbm_job *job, bool *lease_handed, bbm_question *ask, bbm_receipt_data *pre_rd, bool pre_from_fallback,
	bool pre_no_pending)
{
	if (lease_handed) *lease_handed = false;
	if (!folder || !game) { if (pre_rd) bbm_receipt_free(pre_rd); return BBM_SYNC_FAILED; }
	const bbm_resync_policy *pol = policy ? policy : launch_policy;
#ifdef __3DS__
	if (threadGetCurrent() != NULL) return bbm_resync_ex_pre(folder, game, job, ask, pre_rd, pre_from_fallback, pre_no_pending);
#else
	if (!pol) return bbm_resync_ex_pre(folder, game, job, ask, pre_rd, pre_from_fallback, pre_no_pending);
#endif
	/* Each launch gets its own worker: a stuck one keeps only its own game's lease. */
	__atomic_add_fetch(&resync_worker_active, 1, __ATOMIC_ACQ_REL);
	resync_job *j = alloc_resync_job(folder, game);
	if (!j) {
		if (pre_rd) bbm_receipt_free(pre_rd);
		__atomic_sub_fetch(&resync_worker_active, 1, __ATOMIC_ACQ_REL);
		return BBM_SYNC_FAILED;
	}
	if (pre_rd) { j->pre_rd = *pre_rd; memset(pre_rd, 0, sizeof *pre_rd); j->has_pre_rd = true; }
	j->pre_from_fallback = pre_from_fallback;
	j->pre_no_pending = pre_no_pending;
	if (job) j->job = *job;
	unsigned idle_ms = (pol && pol->idle_ms) ? pol->idle_ms : 10000u;
	unsigned max_ms = (pol && pol->max_ms) ? pol->max_ms : 60000u;
	bool completed = false;
#ifdef __3DS__
	LightEvent_Init(&j->done_ev, RESET_ONESHOT);
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	Thread th = threadCreate(resync_thread_entry, j, 32 * 1024, prio + 1, -2, true);
	if (!th) {
		bbm_receipt_free(&j->pre_rd);
		free(j);
		__atomic_sub_fetch(&resync_worker_active, 1, __ATOMIC_ACQ_REL);
		return BBM_SYNC_FAILED;
	}
	u64 active = 0, idle = 0;
	unsigned progress = safe_worker_progress();
	for (;;) {
		u64 t0 = svcGetSystemTick();
		if (LightEvent_WaitTimeout(&j->done_ev, 50000000LL) == 0 || __atomic_load_n(&j->done_flag, __ATOMIC_ACQUIRE)) {
			completed = true;
			break;
		}
		u64 waited = svcGetSystemTick() - t0;
		active += waited;
		unsigned cur = safe_worker_progress();
		idle = (cur == progress) ? idle + waited : 0;
		progress = cur;
		bool closing = aptShouldClose() || !aptMainLoop() || (pol && pol->cancel && pol->cancel(pol->ctx));
		if (closing || idle >= (u64)idle_ms * (SYSCLOCK_ARM11 / 1000u) ||
		    active >= (u64)max_ms * (SYSCLOCK_ARM11 / 1000u)) {
			__atomic_store_n(&j->cancel_flag, 1, __ATOMIC_RELEASE);
			if (LightEvent_WaitTimeout(&j->done_ev, 250000000LL) == 0 || __atomic_load_n(&j->done_flag, __ATOMIC_ACQUIRE))
				completed = true;
			break;
		}
		if (pol && pol->pump) pol->pump(pol->ctx);
	}
#else
	pthread_t th;
	if (pthread_create(&th, NULL, resync_thread_entry, j) != 0) {
		bbm_receipt_free(&j->pre_rd);
		free(j);
		__atomic_sub_fetch(&resync_worker_active, 1, __ATOMIC_ACQ_REL);
		return BBM_SYNC_FAILED;
	}
	pthread_detach(th);
	uint64_t t_start = mono_ms(), t_last = t_start;
	unsigned progress = safe_worker_progress();
	for (;;) {
		if (__atomic_load_n(&j->done_flag, __ATOMIC_ACQUIRE)) { completed = true; break; }
		struct timespec nap = {.tv_nsec = 10000000};
		nanosleep(&nap, NULL);
		if (__atomic_load_n(&j->done_flag, __ATOMIC_ACQUIRE)) { completed = true; break; }
		uint64_t now = mono_ms();
		unsigned cur = safe_worker_progress();
		if (cur != progress) { progress = cur; t_last = now; }
		bool closing = pol && pol->cancel && pol->cancel(pol->ctx);
		if (closing || (now - t_last) >= idle_ms || (now - t_start) >= max_ms) {
			__atomic_store_n(&j->cancel_flag, 1, __ATOMIC_RELEASE);
			for (unsigned w = 0; w < 5; w++) {
				if (__atomic_load_n(&j->done_flag, __ATOMIC_ACQUIRE)) { completed = true; break; }
				nanosleep(&nap, NULL);
			}
			break;
		}
		if (pol && pol->pump) pol->pump(pol->ctx);
	}
#endif
	bbm_sync res = BBM_SYNC_FAILED;
	if (completed) {
		res = j->result;
		if (ask && res == BBM_SYNC_ASK) { *ask = j->ask; bbm_question_take(ask); }
		j->job.lease = 0;                                     /* the waiter still owns the lease */
	}
	if (__atomic_exchange_n(&j->detached_flag, 1, __ATOMIC_ACQ_REL) == 2) {
		__atomic_sub_fetch(&resync_worker_active, 1, __ATOMIC_ACQ_REL);
		free(j);
	} else if (!completed && lease_handed && job && job->lease) {
		*lease_handed = true;                                 /* the worker drops it when it ends */
	}
	return res;
}

bbm_sync bbm_resync_bounded(const char *folder, const bbm_game *game, const bbm_resync_policy *policy,
	const bbm_job *job, bool *lease_handed, bbm_question *ask)
{
	return bbm_resync_bounded_pre(folder, game, policy, job, lease_handed, ask, NULL, false, false);
}
#endif
#endif
