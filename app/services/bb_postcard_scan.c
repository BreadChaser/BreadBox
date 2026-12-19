#if defined(BB_RESIDENT_MODULE_BUILD) && defined(__arm__)
#define __3DS__ 1
#endif
#if !defined(BB_USE_FOLDERS_MODULE) || !BB_NEW_GAME_FOLDERS
/* Directory inventory for save readers and cold ownership checks. */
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
#ifdef __3DS__
#include <3ds.h>
#ifndef BB_RESIDENT_MODULE_BUILD
BB_MENU_OBJECT_TEXT_CONST;
#endif
#else
#include <dirent.h>
#endif

/* A missing folder is empty only when both its listing and stat say so.
 * In particular a file in place of a folder is an unreadable layout. */
#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#endif

static bool folder_missing(const char *path)
{
	struct stat info;
	return !safe_read_cancelled(NULL) && stat(path, &info) && errno == ENOENT;
}

bbp_scan_result bbp_scan_directory(const char *path, bbp_scan_visit visit, void *context,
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

bool bbp_scan_state_slots(const char *base, uint32_t *present, uint32_t *recovery)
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
	if (bbp_scan_directory(dir, find_shared_slot, &slots, 16, &opened) != BBP_SCAN_COMPLETE || !opened) return false;
	*present = slots.present;
	*recovery = slots.recovery;
	return true;
}
#endif
#endif
