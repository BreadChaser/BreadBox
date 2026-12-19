#define HIST_BUDGET 233
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include "fs_path.h"
#define BB_NEW_GAME_FOLDERS 1
#include "bb_paths.h"
#include "history_budget.h"

#define BB_MENU_CODE
#define BB_LATE_BSS
#define HIST_COLD
#define FS_ATTRIBUTE_DIRECTORY 1
#define R_SUCCEEDED(result) ((result) == 0)
#define R_FAILED(result) (!R_SUCCEEDED(result))
enum { ARCHIVE_SDMC, PATH_EMPTY, PATH_UTF16 };
typedef uint32_t u32;
typedef int Result;
typedef int FS_Archive;
typedef int Handle;
typedef struct { uint16_t name[32]; u32 attributes; uint64_t fileSize; } FS_DirectoryEntry;
typedef struct { int type; const void *data; } FS_Path;

static unsigned reads[16], opens, closes, stat_calls;
static unsigned extra;
static bool nested, removed_slots, failed_read, failed_close, failed_archive, canceled, stat_enoent;
static bool checkpoint(void) { return !canceled; }
void safe_worker_note(size_t amount) { (void)amount; }
static int sd_test_stat(const char *path, struct stat *st)
{
    (void)path;
    stat_calls++;
    if (stat_enoent) { errno = ENOENT; return -1; }
    memset(st, 0, sizeof(*st));
    return 0;
}
#define stat(p, s) sd_test_stat(p, s)
static FS_Path fsMakePath(int type, const void *data) { return (FS_Path){type, data}; }

/* Like libctru, these converters leave the output unterminated. */
static ssize_t utf8_to_utf16(uint16_t *out, const uint8_t *in, size_t limit)
{
    size_t i = 0;
    for (; in[i] && i < limit; i++) out[i] = in[i];
    return i;
}
static ssize_t utf16_to_utf8(uint8_t *out, const uint16_t *in, size_t limit)
{
    size_t i = 0;
    for (; in[i] && i < limit; i++) out[i] = in[i];
    return i;
}

static int FSUSER_OpenArchive(FS_Archive *arc, int device, FS_Path path)
{
    assert(device == ARCHIVE_SDMC && path.type == PATH_EMPTY);
    *arc = 8;
    return 0;
}

static int FSUSER_OpenDirectory(Handle *dir, FS_Archive arc, FS_Path path)
{
    assert(arc == 8 && path.type == PATH_UTF16);
    char name[128];
    ssize_t len = utf16_to_utf8((uint8_t *)name, path.data, sizeof(name)-1);
    name[len] = 0;
    const char *backups = BBP_PROGRESS_BACKUPS_DIR + 5;
    size_t bl = strlen(backups);
    if (!strncmp(name, backups, bl)) {
        const char *leaf = name + bl;
        if (!*leaf) *dir = 0;
        else if (!strcmp(leaf, "/First")) *dir = 1;
        else if (!strcmp(leaf, "/Second")) *dir = 2;
        else if (!strcmp(leaf, "/" BBP_REMOVED_SLOTS_NAME)) *dir = 3;
        else assert(false);
        opens++;
        return 0;
    }
    const char *saves = BB_PROGRESS_ROOT + 5;
    size_t sl = strlen(saves);
    if (!strncmp(name, saves, sl)) {
        const char *leaf = name + sl;
        if (!*leaf) *dir = 4;
        else if (!strcmp(leaf, "/PlayStation")) *dir = 5;
        else if (!strcmp(leaf, "/PlayStation/CTR")) *dir = 6;
        else if (!strcmp(leaf, "/PlayStation/CTR/Slot 1")) *dir = 7;
        else if (!strcmp(leaf, "/Super Nintendo")) *dir = 8;
        else if (!strcmp(leaf, "/Super Nintendo/Yoshi")) *dir = 9;
        else if (!strcmp(leaf, "/Super Nintendo/Yoshi/Slot 2")) *dir = 10;
        else if (!strcmp(leaf, "/EmptySys")) *dir = 11;
        else if (!strcmp(leaf, "/Missing")) return (int)0xc8804478u;
        else assert(false);
        opens++;
        return 0;
    }
    assert(false);
    return -1;
}

static void set_entry(FS_DirectoryEntry *e, const char *s, bool dir, uint64_t sz)
{
    memset(e, 0, sizeof(*e));
    for (size_t i = 0; s[i]; i++) e->name[i] = (uint8_t)s[i];
    e->attributes = dir ? FS_ATTRIBUTE_DIRECTORY : 0;
    e->fileSize = sz;
}

static int FSDIR_Read(Handle h, u32 *count, u32 capacity, FS_DirectoryEntry *entries)
{
    assert(h >= 0 && h < 12 && capacity == 32);
    if (reads[h]++) {
        *count = 0;
        return (h == 2 || h == 7) && failed_read ? -1 : 0;
    }
    if (h == 0) {
        entries[0] = (FS_DirectoryEntry){ .name = {'.','x'}, .fileSize = 8192 };
        entries[1] = (FS_DirectoryEntry){ .name = {'F','i','r','s','t'}, .attributes = FS_ATTRIBUTE_DIRECTORY };
        entries[2] = (FS_DirectoryEntry){ .name = {'S','e','c','o','n','d'}, .attributes = FS_ATTRIBUTE_DIRECTORY };
        entries[3] = (FS_DirectoryEntry){ .name = {'r','o','o','t'}, .fileSize = 6 };
        *count = 4;
        if (removed_slots)
            entries[(*count)++] = (FS_DirectoryEntry){
                .name = {'R','e','m','o','v','e','d',' ','s','l','o','t','s'}, .attributes = FS_ATTRIBUTE_DIRECTORY };
    } else if (h == 3) {
        entries[0] = (FS_DirectoryEntry){
            .name = {'P','l','a','y','S','t','a','t','i','o','n'}, .attributes = FS_ATTRIBUTE_DIRECTORY };
        *count = 1;
    } else if (h == 4) {
        set_entry(&entries[0], "Backups", true, 0);
        set_entry(&entries[1], "Import", true, 0);
        set_entry(&entries[2], ".rom-owners", true, 0);
        set_entry(&entries[3], "loose.srm", false, 131072);
        set_entry(&entries[4], "PlayStation", true, 0);
        set_entry(&entries[5], "Super Nintendo", true, 0);
        set_entry(&entries[6], "EmptySys", true, 0);
        *count = 7;
    } else if (h == 5) {
        set_entry(&entries[0], "CTR", true, 0);
        *count = 1;
    } else if (h == 6) {
        set_entry(&entries[0], "Slot 1", true, 0);
        set_entry(&entries[1], "Extra", true, 0);
        *count = 2;
    } else if (h == 7) {
        set_entry(&entries[0], "Quick.state", false, 4096);
        set_entry(&entries[1], "Continue.state", false, 99999);
        *count = 2;
    } else if (h == 8) {
        set_entry(&entries[0], "Yoshi", true, 0);
        *count = 1;
    } else if (h == 9) {
        set_entry(&entries[0], "Slot 2", true, 0);
        *count = 1;
    } else if (h == 10) {
        set_entry(&entries[0], "Quick.state", false, 2048);
        *count = 1;
    } else if (h == 11) {
        *count = 0;
    } else {
        entries[0] = (FS_DirectoryEntry){ .name = {'.','.'}, .attributes = FS_ATTRIBUTE_DIRECTORY };
        entries[1] = (FS_DirectoryEntry){ .name = {'.','s'}, .fileSize = 12 };
        entries[2] = (FS_DirectoryEntry){ .name = {'t','h','m'}, .attributes = nested ? FS_ATTRIBUTE_DIRECTORY : 0,
                                        .fileSize = 100 + h + extra };
        entries[3] = (FS_DirectoryEntry){ .name = {'W','h','o','l','e'}, .attributes = FS_ATTRIBUTE_DIRECTORY };
        entries[4] = (FS_DirectoryEntry){ .name = {'S','e','t',' ','a','s','i','d','e'}, .attributes = FS_ATTRIBUTE_DIRECTORY };
        entries[5] = (FS_DirectoryEntry){ .name = {'R','e','p','l','a','c','e','d'}, .attributes = FS_ATTRIBUTE_DIRECTORY };
        *count = 6;
    }
    return 0;
}

static int FSDIR_Close(Handle dir) { closes++; return (dir == 0 || dir == 7) && failed_close ? -1 : 0; }
static int FSUSER_CloseArchive(FS_Archive arc) { assert(arc == 8); return failed_archive ? -1 : 0; }

#include "history_sd_under_test.inc"
#undef stat
#include "../../../app/ui/history_retention.h"
#include "../../../modules/resident/history_budget.c"

/* The app compares the bound with the budget inline (enforce_budget); the same comparison here. */
static bool history_sd_fits(const char *parent)
{
    unsigned long long bytes = 0;
    return history_sd_bound(parent, &bytes) && bytes <= HIST_BUDGET;
}

static void check(bool expected)
{
    unsigned long long bytes = 0;
    opens = closes = 0;
    memset(reads, 0, sizeof(reads));
    assert(history_sd_bound(BBP_PROGRESS_BACKUPS_DIR, &bytes) == expected);
    assert(opens == closes);
    if (expected) assert(bytes == 6 + 12 + 101 + 12 + 102 && opens == 3u + removed_slots);
}

int main(void)
{
    /* A fresh root plus one listing per group, including the EOF reads.
     * The exact limit fits. Any excess or incomplete pass needs pruning checks. */
    assert(history_sd_fits(BBP_PROGRESS_BACKUPS_DIR));
    assert(opens == 3 && closes == opens && reads[0] + reads[1] + reads[2] == 6);
    memset(reads, 0, sizeof(reads));
    extra = 1;
    assert(!history_sd_fits(BBP_PROGRESS_BACKUPS_DIR));
    extra = 0;
    check(true);
    removed_slots = true;
    check(true);
    assert(reads[0] + reads[1] + reads[2] + reads[3] == 8);
    puts("Native inventory with a removed slot: 3 -> 4 opens, 6 -> 8 reads");
    nested = true; check(false); nested = false;
    failed_read = true; check(false); failed_read = false;
    failed_close = true; check(false); failed_close = false;
    failed_archive = true; check(false); failed_archive = false;
    canceled = true; check(false);
    assert(!history_sd_fits(BBP_PROGRESS_BACKUPS_DIR));

    /* Batched FSDIR_Read Quick walk: zero per-entry stat calls, only the system
     * folders (not Backups, Import or a stray folder), fails closed on errors. */
    canceled = false;
    opens = closes = stat_calls = 0;
    memset(reads, 0, sizeof(reads));
    const bb_budget_io qio = { .join = fs_path_join, .list_dir = history_sd_list_dir };
    unsigned long long qbytes = 0;
    assert(mod_history_quick(&qio, true, &qbytes));
    assert(qbytes == 4096 && stat_calls == 0 && opens == 4 && closes == 4);   /* Super Nintendo and EmptySys are not system folders */
    /* Missing directory returns 0 (absent) only when stat confirms ENOENT. */
    stat_calls = 0; stat_enoent = true;
    assert(history_sd_list_dir(BB_PROGRESS_ROOT "/Missing", NULL, NULL) == -1);
    assert(history_sd_list_dir(BB_PROGRESS_ROOT "/Missing", quick_visit, NULL) == 0 && stat_calls == 1);
    stat_calls = 0; stat_enoent = false;
    assert(history_sd_list_dir(BB_PROGRESS_ROOT "/Missing", quick_visit, NULL) == -1 && stat_calls == 1);
    /* Read/close/cancel errors fail closed. */
    failed_read = true; memset(reads, 0, sizeof(reads)); qbytes = 0;
    assert(!mod_history_quick(&qio, true, &qbytes));
    failed_read = false; failed_close = true; memset(reads, 0, sizeof(reads)); qbytes = 0;
    assert(!mod_history_quick(&qio, true, &qbytes));
    failed_close = false; canceled = true; memset(reads, 0, sizeof(reads)); qbytes = 0;
    assert(!mod_history_quick(&qio, true, &qbytes));
    puts("Native backup inventory and batched Quick FSDIR walk PASS");
}
