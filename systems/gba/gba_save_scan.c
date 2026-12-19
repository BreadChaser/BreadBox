#if defined(BB_RESIDENT_MODULE_BUILD) && defined(__arm__)
#define __3DS__ 1
#endif
#if !defined(BB_USE_FOLDERS_MODULE) || !BB_NEW_GAME_FOLDERS
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "gba_save_scan.h"
#include "bb_paths.h"
#include "bb_progress_files.h"
#if BB_PROGRESS_PATHS
#include "bb_progress_owner.h"
#endif
#include "gba_system_id.h"
#include "app_policy.h"
#include "cold_code.h"
#include "safefile.h"
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#ifdef __3DS__
#include <3ds.h>
#ifndef BB_RESIDENT_MODULE_BUILD
BB_MENU_OBJECT_TEXT_CONST;
#endif
#endif

#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#endif

static const char *const folders[GBA_SAVE_FOLDERS] = {
    BBP_OLD_SAVES(GBA_SYSTEM_ID), BBP_OLD_STATES(GBA_SYSTEM_ID), BBP_CONFIG_DIR, BBP_OLD_GAMES(GBA_SYSTEM_ID), BBP_OLD_CHEATS(GBA_SYSTEM_ID)
};

#ifdef __3DS__
static void *owner BB_LATE_BSS;
#else
static _Thread_local char owner;
#endif

typedef struct {
    const char *name;
    uint32_t size;
} save_entry;

typedef struct {
    size_t start, count;
    bool checked, complete, overflow, present;
} save_folder;

#define CHANGE_SLOTS 256u
typedef struct {
    save_folder folders[GBA_SAVE_FOLDERS];
    uint64_t changes[CHANGE_SLOTS];
    size_t count;
    char *strings;
    bool overflow, changes_full;
    save_entry entries[];
} save_scan;

#define SCAN_BYTES (256 * 1024)
#ifdef __3DS__
static save_scan *scan BB_LATE_BSS;
#else
static _Thread_local save_scan *scan;
#endif

bool gba_save_scan_active(void)
{
#ifdef __3DS__
    return __atomic_load_n(&owner, __ATOMIC_ACQUIRE) == getThreadLocalStorage();
#else
    return owner != 0;
#endif
}

void gba_save_scan_end(void)
{
    if (!gba_save_scan_active()) return;
#ifdef __3DS__
    __atomic_store_n(&owner, NULL, __ATOMIC_RELEASE);
    linearFree(scan);
#else
    owner = 0;
    free(scan);
#endif
    scan = NULL;
}

void gba_save_scan_begin(void)
{
    gba_save_scan_end();
#ifdef __3DS__
    scan = linearAlloc(SCAN_BYTES);
#else
    scan = malloc(SCAN_BYTES);
#endif
    if (!scan) return;
    *scan = (save_scan){.strings = (char *)scan + SCAN_BYTES};
#ifdef __3DS__
    __atomic_store_n(&owner, getThreadLocalStorage(), __ATOMIC_RELEASE);
#else
    owner = 1;
#endif
}

#if BB_PROGRESS_PATHS
typedef struct {
    gba_save_visit visit;
    void *context;
    bool stopped;
} listing;

static bbp_scan_result visit_listing(const char *name, bbp_scan_type type, uint64_t bytes, void *arg)
{
    listing *scan = arg;
#ifdef __3DS__
    if (type == BBP_SCAN_DIRECTORY) bytes = UINT64_MAX;
#else
    (void)type;
#endif
    return scan->visit(name, bytes, scan->context) ? BBP_SCAN_COMPLETE : BBP_SCAN_STOPPED;
}
#endif

#if BB_PROGRESS_PATHS
/* An entry of Setup's batch listing, as visit_listing passes one of a listing made now. */
static bool from_batch_listing(const char *name, bool is_dir, uint64_t size, void *arg)
{
    listing *scan = arg;
#ifdef __3DS__
    uint64_t bytes = is_dir ? UINT64_MAX : size;
#else
    uint64_t bytes = 0;   /* the host listing gives no size (bbp_scan_directory) */
    (void)is_dir; (void)size;
#endif
    if (!scan->visit(name, bytes, scan->context)) scan->stopped = true;
    return !scan->stopped;
}
#endif

/* *present: the folder was opened (a complete read of a missing folder is an empty one). In Setup's batch the folder's
 * one listing is the batch's (bb_progress_owner.c): saves/gba is not listed again for GBA's own inventory. */
static bool read_folder(unsigned folder, gba_save_visit visit, void *arg, bool *present)
{
#if BB_PROGRESS_PATHS
    listing scan = {visit, arg, false};
    if (bbm_batch_cache_active()) {
        int exists = bbm_cache_dir_exists(folders[folder]);
        if (present) *present = exists == 1;
        return exists >= 0 && bbm_cache_visit(folders[folder], from_batch_listing, &scan) && !scan.stopped;
    }
    return bbp_scan_directory(folders[folder], visit_listing, &scan, 32, present) == BBP_SCAN_COMPLETE;
#elif defined(__3DS__)
    FS_Archive archive;
    if (R_FAILED(FSUSER_OpenArchive(&archive, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, "")))) return false;
    Handle dir;
    Result result = FSUSER_OpenDirectory(&dir, archive, fsMakePath(PATH_ASCII, folders[folder] + 5));
    bool ok = false;
    if (present) *present = R_SUCCEEDED(result);
    if (R_SUCCEEDED(result)) {
        FS_DirectoryEntry *entries = calloc(32, sizeof(*entries));
        ok = entries != NULL;
        while (ok) {
            u32 count = 0;
            ok = R_SUCCEEDED(FSDIR_Read(dir, &count, 32, entries)) && count <= 32;
            if (!ok || !count) break;
            for (unsigned i = 0; ok && i < count; i++) {
                char name[768];
                ssize_t bytes = utf16_to_utf8((uint8_t *)name, entries[i].name, sizeof(name) - 1);
                if (bytes < 0 || bytes >= (ssize_t)sizeof(name)) { ok = false; break; }
                name[bytes] = 0;
                uint64_t size = entries[i].attributes & FS_ATTRIBUTE_DIRECTORY ? UINT64_MAX : entries[i].fileSize;
                ok = visit(name, size, arg);
            }
        }
        free(entries);
        if (R_FAILED(FSDIR_Close(dir))) ok = false;
    } else if ((u32)result == 0xc8804478 || (u32)result == 0xc92044fa) {
        struct stat st;
        ok = stat(folders[folder], &st) != 0 && errno == ENOENT;
    }
    return R_SUCCEEDED(FSUSER_CloseArchive(archive)) && ok;
#else
    DIR *dir = opendir(folders[folder]);
    if (present) *present = dir != NULL;
    if (!dir) {
        if (errno != ENOENT) return false;
        struct stat st;
        return stat(folders[folder], &st) != 0 && errno == ENOENT;
    }
    bool ok = true;
    struct dirent *entry;
    for (errno = 0; (entry = readdir(dir)); errno = 0) {
        if (!visit(entry->d_name, 0, arg)) { ok = false; break; }
    }
    if (errno) ok = false;
    return closedir(dir) == 0 && ok;
#endif
}

static bool append(const char *name, uint64_t size, void *arg)
{
    save_scan *snapshot = arg;
    size_t bytes = strlen(name) + 1;
    char *next_entry = (char *)(snapshot->entries + snapshot->count);
    if ((size_t)(snapshot->strings - next_entry) < sizeof(save_entry) + bytes) {
        snapshot->overflow = true;
        return false;
    }
    snapshot->strings -= bytes;
    memcpy(snapshot->strings, name, bytes);
    snapshot->entries[snapshot->count++] = (save_entry){
        .name = snapshot->strings, .size = size > UINT32_MAX ? UINT32_MAX : (uint32_t)size,
    };
    return true;
}

static int filename_order(const void *left, const void *right)
{
    const save_entry *a = left, *b = right;
    return strcasecmp(a->name, b->name);
}

static const save_folder *inventory(unsigned folder)
{
    save_folder *snapshot = &scan->folders[folder];
    if (!snapshot->checked) {
        snapshot->checked = true;
        snapshot->start = scan->count;
        char *strings = scan->strings;
        scan->overflow = false;
        snapshot->complete = read_folder(folder, append, scan, &snapshot->present);
        snapshot->overflow = scan->overflow;
        if (!snapshot->complete) {
            scan->count = snapshot->start;
            scan->strings = strings;
        }
        snapshot->count = scan->count - snapshot->start;
        qsort(scan->entries + snapshot->start, snapshot->count, sizeof(save_entry), filename_order);
    }
    return snapshot->complete ? snapshot : NULL;
}

typedef struct {
    const char *prefix;
    size_t length;
    gba_save_visit visit;
    void *arg;
} visit_prefix;

static bool matching(const char *name, uint64_t size, void *arg)
{
    const visit_prefix *query = arg;
    return strncasecmp(name, query->prefix, query->length) ||
        query->visit(name, size, query->arg);
}

static size_t first_match(const save_entry *entries, size_t count, const char *prefix, size_t len)
{
    size_t low = 0, high = count;
    while (low < high) {
        size_t mid = low + (high - low) / 2;
        if (strncasecmp(entries[mid].name, prefix, len) < 0) low = mid + 1;
        else high = mid;
    }
    return low;
}

bool gba_save_scan_visit(unsigned folder, const char *prefix, gba_save_visit visit, void *arg)
{
    size_t len = strlen(prefix);
    const save_folder *table = gba_save_scan_active() ? inventory(folder) : NULL;
    if (!table) {
        if (gba_save_scan_active() && !scan->folders[folder].overflow) return false;
        visit_prefix query = {prefix, len, visit, arg};
        return read_folder(folder, matching, &query, NULL);
    }
    const save_entry *entries = scan->entries + table->start;
    for (size_t i = first_match(entries, table->count, prefix, len); i < table->count; i++) {
        if (strncasecmp(entries[i].name, prefix, len)) break;
        if (!visit(entries[i].name, entries[i].size, arg)) return false;
    }
    return true;
}

static unsigned folder_for(const char *path, const char **name)
{
    const char *slash = strrchr(path, '/');
    if (!slash) return GBA_SAVE_FOLDERS;
    size_t len = (size_t)(slash - path);
    for (unsigned i = 0; i < GBA_SAVE_FOLDERS; i++) {
        if (strlen(folders[i]) == len && !strncasecmp(folders[i], path, len)) {
            *name = slash + 1;
            return i;
        }
    }
    return GBA_SAVE_FOLDERS;
}

/* A change entry makes the startup reader take the ordinary live path.
 * Collisions can only add a live probe. */
static uint64_t change_key(unsigned folder,const char *name)
{
    uint64_t hash = UINT64_C(14695981039346656037) ^ folder;
    for (const unsigned char *p = (const void *)name; *p; p++) {
        unsigned char c = *p >= 'A' && *p <= 'Z' ? *p + 'a' - 'A' : *p;
        hash = (hash ^ c) * UINT64_C(1099511628211);
    }
    return hash ? hash : 1;
}

static uint64_t *change_slot(uint64_t key)
{
    unsigned at = (unsigned)(key >> 32) & (CHANGE_SLOTS - 1);
    for (unsigned i = 0; i < CHANGE_SLOTS; i++, at = (at + 1) & (CHANGE_SLOTS - 1)) {
        uint64_t *slot = &scan->changes[at];
        if (!*slot || *slot == key) return slot;
    }
    return NULL;
}

void gba_save_scan_changed(const char *path)
{
    if (!gba_save_scan_active() || scan->changes_full) return;
    const char *name;
    unsigned folder = folder_for(path, &name);
    if (folder == GBA_SAVE_FOLDERS) return;
    uint64_t key = change_key(folder, name);
    uint64_t *slot = change_slot(key);
    if (slot) *slot = key;
    else scan->changes_full = true;
}

/* The listing answers "absent" only for names this app makes itself from ids and hashes: ASCII letters, digits,
 * '.', '-' and '_'. Anything else (a name made from a player's file name, with a space, a non-ASCII letter or a '~')
 * is asked of the card: FAT matches non-ASCII letters in any case, and a long name's 8.3 alias (NAME~1.EXT) is not
 * in the listing. Callers do not ask about names made from a player's file name at all. */
static bool app_name(const char *name)
{
    if (!*name) return false;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') ||
              *p == '.' || *p == '-' || *p == '_')) return false;
    return true;
}

bool gba_save_scan_absent(const char *path)
{
    if (!gba_save_scan_active() || scan->changes_full) return false;
    const char *name;
    unsigned folder = folder_for(path, &name);
    if (folder == GBA_SAVE_FOLDERS || !app_name(name)) return false;
    const save_folder *table = inventory(folder);
    if (!table) return false;
    const save_entry *entries = scan->entries + table->start;
    for (safe_source_t from = SAFE_CURRENT; from <= SAFE_TEMP; from++) {
        char candidate[SAFE_PATH_CAP];
        if (!safe_candidate_path(candidate, name, from)) return false;
        const uint64_t *changed = change_slot(change_key(folder, candidate));
        if (!changed || *changed) return false;
        size_t at = first_match(entries, table->count, candidate, strlen(candidate));
        if (at < table->count && !strcasecmp(entries[at].name, candidate)) return false;
    }
    return true;
}

/* The launch's complete listing opened this folder: it exists, no mkdir needed. */
bool gba_save_scan_folder_listed(const char *folder)
{
    if (!gba_save_scan_active()) return false;
    for (unsigned i = 0; i < GBA_SAVE_FOLDERS; i++) {
        if (strcasecmp(folders[i], folder)) continue;
        const save_folder *table = inventory(i);
        return table && table->present;
    }
    return false;
}
#endif
