/* One-pass flat PlayStation legacy inventory, per-run identity cache,
 * shared memory card family, and moved memory card integrity verification.
 * Cold menu-tail code: built for size. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#pragma GCC optimize("Oz")
#include "ps1_move_inv.h"
#if BB_PS1_FOLDERS && !defined(BB_USE_FOLDERS_MODULE)
#include "ps1_progress_paths.h"
#include "cold_code.h"
#include "safefile.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#if defined(__3DS__) && !defined(BB_RESIDENT_MODULE_BUILD)
BB_MENU_OBJECT_TEXT_CONST;
#endif
#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#endif

const char *ps1_casestr(const char *haystack, const char *needle)
{
	size_t n = strlen(needle);
	for (; *haystack; haystack++)
		if (!strncasecmp(haystack, needle, n))
			return haystack;
	return n ? NULL : haystack;
}

enum {
	PS1_CACHE_CAP = 64
};

static bool is_shared_card_leaf(const char *name)
{
	return !strcasecmp(name, "pcsx-card1.mcd") ||
	       !strcasecmp(name, "pcsx-card2.mcd") ||
	       !strcasecmp(name, "pcsx-card1.mcd.bak") ||
	       !strcasecmp(name, "pcsx-card2.mcd.bak") ||
	       !strcasecmp(name, "pcsx-card1.mcd.tmp") ||
	       !strcasecmp(name, "pcsx-card2.mcd.tmp");
}

static bool is_cartridge_backup_dir(const char *name)
{
	return !strncasecmp(name, "gba-", 4) ||
	       !strncasecmp(name, "gb-", 3) ||
	       !strncasecmp(name, "nes-", 4) ||
	       !strncasecmp(name, "snes-", 5) ||
	       !strncasecmp(name, "ps1-", 4);
}

static bool inv_push_file(ps1_legacy_inv_t *inv, unsigned dir, const char *name)
{
	if (inv->nfiles == inv->cap_files) {
		unsigned ncap = inv->cap_files ? inv->cap_files * 2 : 32;
		ps1_inv_file_t *nf = realloc(inv->files, ncap * sizeof *nf);
		if (!nf)
			return false;
		inv->files = nf;
		inv->cap_files = ncap;
	}
	char *copy = strdup(name);
	if (!copy)
		return false;
	inv->files[inv->nfiles].dir = (unsigned char)dir;
	inv->files[inv->nfiles].name = copy;
	inv->nfiles++;
	return true;
}

static bool inv_push_str(char ***arr, unsigned *count, unsigned *cap, const char *s)
{
	if (*count == *cap) {
		unsigned ncap = *cap ? *cap * 2 : 16;
		char **na = realloc(*arr, ncap * sizeof *na);
		if (!na)
			return false;
		*arr = na;
		*cap = ncap;
	}
	char *copy = strdup(s);
	if (!copy)
		return false;
	(*arr)[(*count)++] = copy;
	return true;
}

static bool entry_is_dir(const char *dir_path, const struct dirent *e, bool *err_out)
{
#ifdef DT_DIR
	if (e->d_type == DT_DIR)
		return true;
	if (e->d_type != DT_UNKNOWN)
		return false;
#endif
	char full[SAFE_PATH_CAP];
	if (snprintf(full, sizeof full, "%s/%s", dir_path, e->d_name) >= (int)sizeof full) {
		*err_out = true;
		return false;
	}
	struct stat st;
	if (stat(full, &st)) {
		if (errno != ENOENT)
			*err_out = true;
		return false;
	}
	return S_ISDIR(st.st_mode);
}

static void inv_scan_flat(ps1_legacy_inv_t *inv, unsigned dir_idx, const char *path)
{
	DIR *d = opendir(path);
	if (!d) {
		if (errno != ENOENT)
			inv->unreadable = true;
		return;
	}
	for (;;) {
		errno = 0;
		struct dirent *e = readdir(d);
		if (!e) {
			if (errno)
				inv->unreadable = true;
			break;
		}
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		bool stat_err = false;
		bool is_dir = entry_is_dir(path, e, &stat_err);
		if (stat_err) {
			inv->unreadable = true;
			continue;
		}
		/* A directory occupying an owner path is an error, never evidence of absence. */
		if (is_dir && dir_idx == PS1_DIR_SAVES && ps1_casestr(e->d_name, ".id"))
			inv->owner_uncertain = true;
		if (dir_idx == PS1_DIR_BACKUPS) {
			if (!is_dir || is_cartridge_backup_dir(e->d_name))
				continue;
			inv->has_any = true;
			if (!inv_push_file(inv, dir_idx, e->d_name))
				inv->unreadable = true;
			continue;
		}
		if (is_dir && (dir_idx != PS1_DIR_STATES || !ps1_toss_journal(e->d_name)))
			continue;   /* a postcard Toss journal is kept: it holds a game's first move (ps1_move_ok) */
		if (dir_idx == PS1_DIR_SAVES && is_shared_card_leaf(e->d_name))
			continue; /* shared by every game: stays where 0.9.5 keeps it */
		inv->has_any = true;
		if (!inv_push_file(inv, dir_idx, e->d_name))
			inv->unreadable = true;
	}
	if (closedir(d)) inv->unreadable = true;
}

static void inv_scan_moved_folders(ps1_legacy_inv_t *inv)
{
	char parent[SAFE_PATH_CAP];
	if (snprintf(parent, sizeof parent, "%s/PlayStation", BB_PROGRESS_ROOT) >= (int)sizeof parent)
		return;
	DIR *d = opendir(parent);
	if (!d) {
		if (errno != ENOENT)
			inv->unreadable = true;
		return;
	}
	for (;;) {
		errno = 0;
		struct dirent *e = readdir(d);
		if (!e) {
			if (errno)
				inv->unreadable = true;
			break;
		}
		if (e->d_name[0] == '.')
			continue;
		if (!inv_push_str(&inv->moved_folders, &inv->nmoved, &inv->cap_moved, e->d_name))
			inv->unreadable = true;
	}
	closedir(d);
}

ps1_legacy_inv_t *ps1_inv_build(bool with_moved_folders)
{
	ps1_legacy_inv_t *inv = calloc(1, sizeof *inv);
	if (!inv)
		return NULL;
	static const char *const dirs[PS1_DIR_COUNT] = {
		BBP_SAVES_DIR, BBP_STATES_DIR, BBP_GAMES_DIR, BBP_CHEATS_DIR, BBP_BACKUPS_DIR
	};
	for (unsigned i = 0; i < PS1_DIR_COUNT; i++)
		inv_scan_flat(inv, i, dirs[i]);
	if (with_moved_folders)
		inv_scan_moved_folders(inv);
	return inv;
}

void ps1_inv_free(ps1_legacy_inv_t *inv)
{
	if (!inv)
		return;
	for (unsigned i = 0; i < inv->nfiles; i++)
		free(inv->files[i].name);
	free(inv->files);
	for (unsigned i = 0; i < inv->nmoved; i++)
		free(inv->moved_folders[i]);
	free(inv->moved_folders);
	for (unsigned i = 0; i < inv->nseen; i++)
		free(inv->seen_keys[i]);
	free(inv->seen_keys);
	free(inv);
}

bool ps1_inv_has_file(const ps1_legacy_inv_t *inv, unsigned dir, const char *leaf)
{
	if (!inv || !leaf)
		return false;
	for (unsigned i = 0; i < inv->nfiles; i++)
		if (inv->files[i].dir == dir && !strcasecmp(inv->files[i].name, leaf))
			return true;
	return false;
}

bool ps1_inv_has_moved_tag(const ps1_legacy_inv_t *inv, const char *tag)
{
	if (!inv || !tag || !*tag)
		return false;
	char needle[40];
	if (snprintf(needle, sizeof needle, "[%s]", tag) >= (int)sizeof needle)
		return false;
	for (unsigned i = 0; i < inv->nmoved; i++)
		if (ps1_casestr(inv->moved_folders[i], needle))
			return true;
	return false;
}

bool ps1_inv_mark_seen(ps1_legacy_inv_t *inv, const char *save_name)
{
	if (!inv || !save_name || !*save_name)
		return false;
	for (unsigned i = 0; i < inv->nseen; i++)
		if (!strcasecmp(inv->seen_keys[i], save_name))
			return false;
	return inv_push_str(&inv->seen_keys, &inv->nseen, &inv->cap_seen, save_name);
}

/* ---- per-run identity cache (Phase 1 -> Phase 2 reuse, capped at 64 entries) ------------------------------- */

typedef struct {
	ps1_cache_entry_t *entries[PS1_CACHE_CAP];
	unsigned count;
} ps1_run_cache_t;

static ps1_run_cache_t *g_run_cache BB_LATE_BSS;

void ps1_cache_clear(void)
{
	if (!g_run_cache)
		return;
	for (unsigned i = 0; i < g_run_cache->count; i++)
		free(g_run_cache->entries[i]);
	free(g_run_cache);
	g_run_cache = NULL;
}

/* Like the planning inventory, the run cache is the batch worker's alone (other threads find nothing, keep nothing). */
ps1_cache_entry_t *ps1_cache_find(const char *path)
{
	if (!g_run_cache || !path || !*path || !ps1_plan_mine())
		return NULL;
	for (unsigned i = 0; i < g_run_cache->count; i++)
		if (!strcasecmp(g_run_cache->entries[i]->path, path))
			return g_run_cache->entries[i];
	return NULL;
}

ps1_cache_entry_t *ps1_cache_put(const char *path)
{
	if (!path || !*path || !ps1_plan_mine())
		return NULL;
	ps1_cache_entry_t *e = ps1_cache_find(path);
	if (e)
		return e;
	if (!g_run_cache) {
		g_run_cache = calloc(1, sizeof *g_run_cache);
		if (!g_run_cache)
			return NULL;
	}
	if (g_run_cache->count >= PS1_CACHE_CAP)
		return NULL;
	e = calloc(1, sizeof *e);
	if (!e)
		return NULL;
	snprintf(e->path, sizeof e->path, "%s", path);
	g_run_cache->entries[g_run_cache->count++] = e;
	return e;
}

void ps1_cache_remove(const char *path)
{
	if (!g_run_cache || !path || !ps1_plan_mine())
		return;
	for (unsigned i = 0; i < g_run_cache->count; i++) {
		if (!strcasecmp(g_run_cache->entries[i]->path, path)) {
			free(g_run_cache->entries[i]);
			g_run_cache->entries[i] = g_run_cache->entries[--g_run_cache->count];
			break;
		}
	}
	if (g_run_cache->count == 0) {
		free(g_run_cache);
		g_run_cache = NULL;
	}
}

#endif
