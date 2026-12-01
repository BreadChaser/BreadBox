#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include "fs_path.h"

#define BB_MENU_CODE
#define FS_ATTRIBUTE_DIRECTORY 1
#define R_SUCCEEDED(result) ((result) == 0)
#define R_FAILED(result) (!R_SUCCEEDED(result))
enum { ARCHIVE_SDMC, PATH_EMPTY, PATH_UTF16 };
typedef uint32_t u32;
typedef int FS_Archive;
typedef int Handle;
typedef struct { uint16_t name[32]; u32 attributes; uint64_t fileSize; } FS_DirectoryEntry;
typedef struct { int type; const void *data; } FS_Path;

static unsigned reads[3], opens, closes;
static bool nested, failed_read, failed_close, failed_archive, canceled;
static bool checkpoint(void) { return !canceled; }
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
    char name[64];
    ssize_t len = utf16_to_utf8((uint8_t *)name, path.data, sizeof(name)-1);
    name[len] = 0;
    if (!strcmp(name, "/backups")) *dir = 0;
    else if (!strcmp(name, "/backups/First")) *dir = 1;
    else if (!strcmp(name, "/backups/Second")) *dir = 2;
    else assert(false);
    opens++;
    return 0;
}

static int FSDIR_Read(Handle h, u32 *count, u32 capacity, FS_DirectoryEntry *entries)
{
    assert(h >= 0 && h < 3 && capacity == 32);
    if (reads[h]++) {
        *count = 0;
        return h == 2 && failed_read ? -1 : 0;
    }
    if (h == 0) {
        entries[0] = (FS_DirectoryEntry){ .name = {'.','x'}, .fileSize = 8192 };
        entries[1] = (FS_DirectoryEntry){ .name = {'F','i','r','s','t'}, .attributes = FS_ATTRIBUTE_DIRECTORY };
        entries[2] = (FS_DirectoryEntry){ .name = {'S','e','c','o','n','d'}, .attributes = FS_ATTRIBUTE_DIRECTORY };
        entries[3] = (FS_DirectoryEntry){ .name = {'r','o','o','t'}, .fileSize = 6 };
        *count = 4;
    } else {
        entries[0] = (FS_DirectoryEntry){ .name = {'.','.'}, .attributes = FS_ATTRIBUTE_DIRECTORY };
        entries[1] = (FS_DirectoryEntry){ .name = {'.','s'}, .fileSize = 12 };
        entries[2] = (FS_DirectoryEntry){ .name = {'t','h','m'}, .attributes = nested ? FS_ATTRIBUTE_DIRECTORY : 0,
                                        .fileSize = 100 + h };
        *count = 3;
    }
    return 0;
}

static int FSDIR_Close(Handle dir) { closes++; return dir == 0 && failed_close ? -1 : 0; }
static int FSUSER_CloseArchive(FS_Archive arc) { assert(arc == 8); return failed_archive ? -1 : 0; }

#include "history_sd_under_test.inc"

static void check(bool expected)
{
    unsigned long long bytes = 0;
    opens = closes = 0;
    memset(reads, 0, sizeof(reads));
    assert(history_sd_bound("/backups", &bytes) == expected);
    assert(opens == closes);
    if (expected) assert(bytes == 6 + 12 + 101 + 12 + 102 && opens == 3);
}

int main(void)
{
    check(true);
    nested = true; check(false); nested = false;
    failed_read = true; check(false); failed_read = false;
    failed_close = true; check(false); failed_close = false;
    failed_archive = true; check(false); failed_archive = false;
    canceled = true; check(false);
    puts("Native backup inventory counts sidecars and disables the fast path on an incomplete scan");
}
