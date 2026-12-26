/* Directory inventory for save readers and cold ownership checks. */
#pragma GCC optimize("Oz")
#include "bb_progress_files.h"
#include "cold_code.h"
#if BB_PROGRESS_PATHS
#include "bb_slots.h"
#include "bb_system.h"
#include "safefile.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"

bbp_scan_result bbp_scan_directory(const char *path, bbp_scan_visit visit, void *context,
	unsigned batch, bool *present)
{
	return mod_folder_io->bbp_scan_directory_impl(path, visit, context, batch, present);
}

bool bbp_scan_state_slots(const char *base, uint32_t *present, uint32_t *recovery)
{
	return mod_folder_io->bbp_scan_state_slots_impl(base, present, recovery);
}
#else
#ifdef __3DS__
#include <3ds.h>
BB_MENU_OBJECT_TEXT_CONST;
#else
#include <dirent.h>
#endif

#if BB_NEW_GAME_FOLDERS
#include "bb_folders_shared.h"
#include "question_text.h"
#endif

#if defined(BB_USE_FOLDERS_MODULE) && BB_NEW_GAME_FOLDERS
#define SCAN_DIRECTORY bbp_scan_directory_impl
#define SCAN_SLOTS bbp_scan_state_slots_impl
#define LEGACY_MATCHES bbp_legacy_name_matches_impl
#else
#define SCAN_DIRECTORY bbp_scan_directory
#define SCAN_SLOTS bbp_scan_state_slots
#define LEGACY_MATCHES bbp_legacy_name_matches
#endif

/* A missing folder is empty only when both its listing and stat say so.
 * In particular a file in place of a folder is an unreadable layout. */
static bool folder_missing(const char *path)
{
	struct stat info;
	return !safe_read_cancelled(NULL) && stat(path, &info) && errno == ENOENT;
}

BB_MENU_TAIL bbp_scan_result SCAN_DIRECTORY(const char *path, bbp_scan_visit visit, void *context,
	unsigned batch, bool *present)
{
	if (present) *present = false;
	if (safe_read_cancelled(NULL) || !batch || batch > 32) return BBP_SCAN_UNREADABLE;
#ifdef __3DS__
	if (strncmp(path, "sdmc:/", 6)) return BBP_SCAN_UNREADABLE;
	uint16_t native[512];
	ssize_t units = utf8_to_utf16(native, (const uint8_t *)BBP_NO_SDMC(path), 511);
	if (units <= 0 || units >= 512) return BBP_SCAN_UNREADABLE;
	native[units] = 0;

	FS_Archive archive;
	if (R_FAILED(FSUSER_OpenArchive(&archive, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""))))
		return BBP_SCAN_UNREADABLE;
	Handle dir;
	Result opened = safe_read_cancelled(NULL) ? -1 : FSUSER_OpenDirectory(&dir, archive, fsMakePath(PATH_UTF16, native));
	if (present) *present = R_SUCCEEDED(opened);
	bbp_scan_result result = BBP_SCAN_UNREADABLE;
	if (R_SUCCEEDED(opened)) {
		FS_DirectoryEntry *entries = malloc(batch * sizeof *entries);
		if (entries) result = BBP_SCAN_COMPLETE;
		while (result == BBP_SCAN_COMPLETE) {
			u32 count = 0;
			if (safe_read_cancelled(NULL) || R_FAILED(FSDIR_Read(dir, &count, batch, entries)) || count > batch) {
				result = BBP_SCAN_UNREADABLE;
				break;
			}
			if (!count) break;
			for (u32 i = 0; i < count && result == BBP_SCAN_COMPLETE; ++i) {
				char name[768];
				ssize_t length = utf16_to_utf8((uint8_t *)name, entries[i].name, sizeof name - 1);
				if (length <= 0 || length >= (ssize_t)sizeof name) {
					result = BBP_SCAN_UNREADABLE;
					break;
				}
				name[length] = 0;
				bbp_scan_type type = entries[i].attributes & FS_ATTRIBUTE_DIRECTORY ? BBP_SCAN_DIRECTORY : BBP_SCAN_FILE;
				result = visit(name, type, entries[i].fileSize, context);
			}
		}
		free(entries);
		if (R_FAILED(FSDIR_Close(dir))) result = BBP_SCAN_UNREADABLE;
	} else if (((u32)opened == 0xc8804478 || (u32)opened == 0xc92044fa) && folder_missing(path)) {
		result = BBP_SCAN_COMPLETE;
	}
	if (R_FAILED(FSUSER_CloseArchive(archive))) result = BBP_SCAN_UNREADABLE;
	return result;
#else
	DIR *dir = opendir(path);
	if (present) *present = dir != NULL;
	if (!dir) return errno == ENOENT && folder_missing(path) ? BBP_SCAN_COMPLETE : BBP_SCAN_UNREADABLE;
	bbp_scan_result result = BBP_SCAN_COMPLETE;
	while (result == BBP_SCAN_COMPLETE) {
		if (safe_read_cancelled(NULL)) { result = BBP_SCAN_UNREADABLE; break; }
		errno = 0;
		struct dirent *entry = readdir(dir);
		if (!entry) {
			if (errno) result = BBP_SCAN_UNREADABLE;
			break;
		}
		bbp_scan_type type = entry->d_type == DT_DIR ? BBP_SCAN_DIRECTORY :
			entry->d_type == DT_UNKNOWN ? BBP_SCAN_UNKNOWN : BBP_SCAN_FILE;
		result = visit(entry->d_name, type, 0, context);
	}
	return closedir(dir) ? BBP_SCAN_UNREADABLE : result;
#endif
}

typedef struct {
	const char *loose;
	size_t loose_len;
	uint32_t present, recovery;
} shared_slots;

static bool skip_prefix(const char **name, const char *prefix, size_t length)
{
	if (strncasecmp(*name, prefix, length)) return false;
	*name += length;
	return true;
}

static int state_number(const char **name)
{
	const char *p = *name;
	if (*p < '0' || *p > '9') return -1;
	int n = *p++ - '0';
	if (n && *p >= '0' && *p <= '9') n = n * 10 + *p++ - '0';
	*name = p;
	return n;
}

static int identify_state_file(const char **name, const shared_slots *slots)
{
	if (slots->loose) {
		if (!skip_prefix(name, slots->loose, slots->loose_len) ||
		    !skip_prefix(name, BBP_STATE_FILE_STEM, sizeof BBP_STATE_FILE_STEM - 1)) return -1;
		return state_number(name);
	}
	if (skip_prefix(name, BBP_POSTCARD_PREFIX, sizeof BBP_POSTCARD_PREFIX - 1)) {
		int card = bb_slot_file(state_number(name) - 1);
		return skip_prefix(name, BBP_STATE_FILE_STEM, sizeof BBP_STATE_FILE_STEM - 1) ? card : -1;
	}
	for (int i = BB_SLOT_CONTINUE; i <= BB_SLOT_QUICK; ++i) {
		const char *special = bbp_special_state_names[i - BB_SLOT_CONTINUE];
		if (skip_prefix(name, special, strlen(special)))
			return skip_prefix(name, BBP_STATE_FILE_STEM, sizeof BBP_STATE_FILE_STEM - 1) ? i : -1;
	}
	return -1;
}

static bbp_scan_result find_shared_slot(const char *name, bbp_scan_type type, uint64_t size, void *data)
{
	(void)size;
	(void)type;
	shared_slots *slots = data;
	int slot = identify_state_file(&name, slots);
	if (slot < 0 || slot > BB_SLOT_LAST) return BBP_SCAN_COMPLETE;
	if (!*name || !strcasecmp(name, ".bak")) slots->present |= 1u << slot;
	else if (!strcasecmp(name, ".tmp")) {
		if (bb_slot_card(slot) < 0) slots->recovery |= 1u << slot;
		else slots->present |= 1u << slot;
	}
	return BBP_SCAN_COMPLETE;
}

BB_MENU_TAIL bool SCAN_SLOTS(const char *base, uint32_t *present, uint32_t *recovery)
{
	shared_slots slots = {0};
	char path[SAFE_PATH_CAP];
	const char *dir = base;
	if (!bbp_new_state_base(base)) {
		const char *slash = strrchr(base, '/');
		slots.loose = slash ? slash + 1 : base;
		slots.loose_len = strlen(slots.loose);
		int n = snprintf(path, sizeof path, "%.*s", slash ? (int)(slash - base) : 1, slash ? base : ".");
		if (n < 0 || n >= (int)sizeof path) return false;
		dir = path;
	}
	bool opened;
	if (SCAN_DIRECTORY(dir, find_shared_slot, &slots, 16, &opened) != BBP_SCAN_COMPLETE || !opened) return false;
	*present = slots.present;
	*recovery = slots.recovery;
	return true;
}

#if BB_NEW_GAME_FOLDERS
BB_MENU_TAIL bool bbp_tagged_folder_name(const char *name, const char *tag)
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
	bool found, empty;
} owner_lookup;

static bbp_scan_result find_owner(const char *name, bbp_scan_type type, uint64_t size, void *data)
{
	(void)size;
	owner_lookup *lookup = data;
	if (type == BBP_SCAN_FILE || !bbp_tagged_folder_name(name, lookup->tag)) return BBP_SCAN_COMPLETE;
	char path[512], owner[512];
	int lengths = snprintf(path, sizeof path, "%s/%s", lookup->parent, name);
	if (lengths < 0 || lengths >= (int)sizeof path) return BBP_SCAN_UNREADABLE;
	if (type == BBP_SCAN_UNKNOWN) {
		struct stat info;
		if (stat(path, &info)) return BBP_SCAN_UNREADABLE;
		if (!S_ISDIR(info.st_mode)) return BBP_SCAN_COMPLETE;
	}
	int n = bbp_progress_owner_path(owner, sizeof owner, path, "");
	if (n < 0 || n >= (int)sizeof owner) return BBP_SCAN_UNREADABLE;
	bbp_owner_result match = lookup->verify(owner, lookup->context);
	if (match == BBP_OWNER_OTHER) return BBP_SCAN_COMPLETE;
	if (match != BBP_OWNER_MATCH) {
		if (match == BBP_OWNER_MISSING && strlen(path) < BBG_PATH && bbp_empty_game_tree(path, NULL)) {
			if (!lookup->found && strlen(path) < lookup->cap &&
			    (!lookup->empty || strcmp(path, lookup->out) < 0)) {
				strcpy(lookup->out, path);
				lookup->empty = true;
			}
			return BBP_SCAN_COMPLETE;
		}
		return BBP_SCAN_UNREADABLE;
	}
	if (lookup->found || strlen(path) >= lookup->cap) return BBP_SCAN_UNREADABLE;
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

BB_MENU_TAIL bbp_folder_result bbp_scan_game_folder(char *out, size_t cap, const char *parent,
	const char *tag, bbp_owner_result (*verify)(const char *, void *), void *context, bbp_cache_walk cache_walk, bool *empty)
{
	owner_lookup lookup = {.out = out, .cap = cap, .parent = parent, .tag = tag, .verify = verify, .context = context};
	bool read;
	if (cache_walk) {
		cached_owner_ctx c = {.lookup = &lookup};
		read = cache_walk(parent, find_owner_cached, &c) && !c.unreadable;
	} else {
		read = SCAN_DIRECTORY(parent, find_owner, &lookup, 16, NULL) != BBP_SCAN_UNREADABLE;
	}
	if (read && lookup.found) return BBP_FOLDER_FOUND;
	if (read && lookup.empty && empty) { *empty = true; return BBP_FOLDER_ABSENT; }
	if (cap) out[0] = 0;
	return read ? BBP_FOLDER_ABSENT : BBP_FOLDER_UNREADABLE;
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

BB_MENU_TAIL bool LEGACY_MATCHES(const char *name, const bbp_legacy_names *names)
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

/* Verify the complete ownerless tree before calling the publisher's removal
 * operation. It receives directories only, with children before parents. */
typedef struct empty_dir {
	struct empty_dir *next;
	char path[];
} empty_dir;

static BB_MENU_TAIL bool remember_empty_dir(empty_dir **list, const char *path)
{
	size_t len = strlen(path) + 1;
	empty_dir *dir = malloc(sizeof *dir + len);
	if (!dir) return false;
	memcpy(dir->path, path, len);
	dir->next = *list;
	*list = dir;
	return true;
}

typedef struct {
	const char *parent;
	empty_dir **pending;
} empty_scan;

static BB_MENU_TAIL bbp_scan_result empty_child(const char *name, bbp_scan_type type, uint64_t size, void *context)
{
	(void)size;
	empty_scan *scan = context;
	if (!strcmp(name, ".") || !strcmp(name, "..")) return BBP_SCAN_COMPLETE;
	if (type != BBP_SCAN_DIRECTORY) return BBP_SCAN_STOPPED;
	char path[512];
	int n = snprintf(path, sizeof path, "%s/%s", scan->parent, name);
	return n >= 0 && n < (int)sizeof path && remember_empty_dir(scan->pending, path) ?
		BBP_SCAN_COMPLETE : BBP_SCAN_UNREADABLE;
}

BB_MENU_TAIL bool bbp_empty_game_tree(const char *folder, bool (*remove_directory)(const char *))
{
#ifndef __3DS__
	struct stat info;
	if (lstat(folder, &info) || !S_ISDIR(info.st_mode)) return false;
#endif
	empty_dir *pending = NULL, *visited = NULL;
	bool empty = remember_empty_dir(&pending, folder);
	while (empty && pending) {
		empty_dir *dir = pending;
		pending = dir->next;
		dir->next = visited;
		visited = dir;
		empty_scan scan = {dir->path, &pending};
		bool present;
		empty = SCAN_DIRECTORY(dir->path, empty_child, &scan, 16, &present) == BBP_SCAN_COMPLETE &&
			present;
	}
	while (pending) {
		empty_dir *dir = pending;
		pending = dir->next;
		free(dir);
	}
	while (visited) {
		empty_dir *dir = visited;
		visited = dir->next;
		if (remove_directory && empty) empty = remove_directory(dir->path);
		free(dir);
	}
	return empty;
}

static const char unknown_owner[] BB_MENU_TEXT_CONST = Q_SAVE_OWNER_UNKNOWN;
BB_MENU_TAIL const char *bbp_unknown_owner_message(void) { return unknown_owner; }
#endif
#endif
#endif
