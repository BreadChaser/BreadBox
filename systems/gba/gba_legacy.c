#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
/* Versioned, copy-only import of 0.9.4 GBA progress. */
#include "gba_cart.h"
#include "gba_saveid.h"
#include "gba_save_scan.h"
#include "app_policy.h"
#include "bb_slots.h"
#include "bb_state_disk.h"
#include "safefile.h"
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <zlib.h>
#include "gba_sd_stamp.h"
#include "cold_code.h"

#ifndef __3DS__
extern int gba_legacy_choose(const char *, const char *, bool) __attribute__((weak));
extern int gba_legacy_library(const char *, unsigned, gba_legacy_game *) __attribute__((weak));
extern bool gba_legacy_progress(unsigned, unsigned) __attribute__((weak));
extern bool gba_legacy_copy_progress(unsigned, unsigned) __attribute__((weak));
#endif

#define ROOT APP_SD_ROOT
#define SAVES ROOT "/saves/gba"
#define MAX_LEGACY_BYTES (33u * 1024 * 1024 + sizeof(bb_state_header))
#define CURRENT_ONLY ((1u << SAFE_BACKUP) | (1u << SAFE_TEMP))
static const char *const folders[] = { SAVES, ROOT "/states/gba", ROOT "/config", ROOT "/games/gba", ROOT "/cheats/gba" };

typedef struct {
    char source[256];
    unsigned char folder, family, suffix, state;
    bool known, copied;
    bool unhashed;   /* in memory only: crc not read yet (the copy reads it); a receipt stores such a file as not known */
    uint64_t stamp;
    uint32_t bytes, crc;
} legacy_file;
/* The receipt layout on the SD card: unhashed sits in what was padding. */
_Static_assert(sizeof(legacy_file) == 280 && offsetof(legacy_file, stamp) == 264, "legacy receipt layout");
typedef struct {
    char name[GBA_LEGACY_NEW][256];
    legacy_file *files;
    size_t count, capacity;
    unsigned choices;
} legacy_family;
typedef struct {
    unsigned char digest[GBA_DIGEST_BYTES];
    char source[256];
    uint32_t crc;
} legacy_claim;

/* Each receipt names the exact originals copied from 0.9.4. The file list
 * is sorted by folder/name; the CRC covers the entire serialized receipt. */
#define LEGACY_MAX_FILES 4096u
typedef struct {
    char magic[8], preferred[GBA_ID_LEN];
    char names[GBA_LEGACY_NEW][256];
    uint32_t selected, count, generation, checksum;
    legacy_file files[];
} legacy_receipt;

typedef struct {
    const char *receipt, *plan;
    unsigned receipts, plans;
    bool scan_failed;
} receipt_names;

static bool scan_folder(legacy_family *family, unsigned folder, receipt_names *records);

#ifndef __3DS__
extern int gba_legacy_versions(time_t, time_t) __attribute__((weak));
extern bool gba_legacy_play_without_battery(void) __attribute__((weak));
#endif

static uint32_t receipt_checksum(const legacy_receipt *receipt, size_t bytes)
{
    uint32_t crc = crc32(0, (const void *)receipt, offsetof(legacy_receipt, checksum));
    return crc32(crc, (const void *)receipt->files, bytes - sizeof(*receipt));
}

static bool receipt_valid(const void *data, size_t bytes)
{
    const legacy_receipt *r = data;
    if (bytes < sizeof(*r) || memcmp(r->magic, "BBGBAIM4", 8) ||
        r->count > LEGACY_MAX_FILES || bytes != sizeof(*r) + r->count * sizeof(*r->files) ||
        r->selected >= (1u << GBA_LEGACY_NEW) ||
        !memchr(r->preferred, 0, sizeof(r->preferred)) ||
        r->checksum != receipt_checksum(r, bytes)) return false;
    for (unsigned i = 0; i < GBA_LEGACY_NEW; i++)
        if (!memchr(r->names[i], 0, sizeof(r->names[i]))) return false;
    return true;
}

static legacy_receipt *receipt_open(const char *path, safe_name_t *status)
{
    *status = SAFE_NAME_ABSENT;
    errno = 0;
    FILE *f = fopen(path, "rb");
    if (!f) {
        if (errno != ENOENT) *status = SAFE_NAME_UNREADABLE;
        return NULL;
    }
    *status = SAFE_NAME_PRESENT;
    legacy_receipt header;
    legacy_receipt *r = NULL;
    size_t size = 0;
    bool ok = fread(&header, 1, sizeof(header), f) == sizeof(header);
    if (!ok && !feof(f)) *status = SAFE_NAME_UNREADABLE;
    ok = ok && !memcmp(header.magic, "BBGBAIM4", 8) && header.count <= LEGACY_MAX_FILES;
    if (ok) {
        size_t tail = header.count * sizeof(*r->files);
        size = sizeof(header) + tail;
        r = malloc(size);
        if (r) {
            memcpy(r, &header, sizeof(header));
            ok = !tail || fread(r->files, 1, tail, f) == tail;
            if (!ok && !feof(f)) *status = SAFE_NAME_UNREADABLE;
            ok = ok && fgetc(f) == EOF;
        } else *status = SAFE_NAME_UNREADABLE;
    }
    if (ferror(f)) *status = SAFE_NAME_UNREADABLE;
    if (fclose(f)) *status = SAFE_NAME_UNREADABLE;
    if (r && ok && *status == SAFE_NAME_PRESENT && receipt_valid(r, size)) return r;
    free(r);
    return NULL;
}

static legacy_receipt *receipt_recover(const char *path, unsigned present, safe_name_t *status)
{
    for (safe_source_t from = SAFE_CURRENT; from <= SAFE_TEMP; from++) {
        if (!(present & (1u << from))) continue;
        char name[SAFE_PATH_CAP];
        if (!safe_candidate_path(name, path, from)) { *status = SAFE_NAME_UNREADABLE; break; }
        legacy_receipt *r = receipt_open(name, status);
        if (r || *status == SAFE_NAME_UNREADABLE) return r;
        /* The directory listed this entry. Its disappearance is uncertain. */
        if (*status == SAFE_NAME_ABSENT) { *status = SAFE_NAME_UNREADABLE; break; }
    }
    return NULL;
}

static legacy_receipt *receipt_read(const char *path, const char *plan, receipt_names *records, safe_name_t *status)
{
    *records = (receipt_names){.receipt = strrchr(path, '/') + 1, .plan = plan ? strrchr(plan, '/') + 1 : NULL};
    *status = SAFE_NAME_ABSENT;
    legacy_receipt *r = gba_save_scan_absent(path) ? NULL : receipt_open(path, status);
    if (r || *status == SAFE_NAME_UNREADABLE) return r;
    if (!scan_folder(NULL, BATTERIES, records)) {
        records->scan_failed = true;
        *status = SAFE_NAME_UNREADABLE;
        return NULL;
    }
    unsigned current = 1u << SAFE_CURRENT;
    if (*status == SAFE_NAME_ABSENT && (records->receipts & current)) {
        *status = SAFE_NAME_UNREADABLE;
        return NULL;
    }
    return receipt_recover(path, records->receipts & ~current, status);
}

static bool publish(const char *target, const void *data, size_t bytes);
static bool publish_listed(const char *target, const void *data, size_t bytes, void *scratch, size_t cap);

static bool receipt_write(const char *path, const legacy_family *family, unsigned selected, const char *preferred, uint32_t generation)
{
    size_t size = sizeof(legacy_receipt) + family->count * sizeof(legacy_file);
    legacy_receipt *r = calloc(1, size);
    if (!r) return false;
    memcpy(r->magic, "BBGBAIM4", 8);
    memcpy(r->names, family->name, sizeof(r->names));
    snprintf(r->preferred, sizeof(r->preferred), "%s", preferred);
    r->selected = selected;
    r->generation = generation;
    for (size_t i = 0; i < family->count; i++) {
        if (!(selected & (1u << family->files[i].family))) continue;
        legacy_file *out = &r->files[r->count++];
        *out = family->files[i];
        if (out->unhashed) out->known = false;
        out->unhashed = false;
    }
    size = sizeof(*r) + r->count * sizeof(*r->files);
    r->checksum = receipt_checksum(r, size);
    const safe_format_t fmt = {.size = size};
    bool listed = gba_save_scan_absent(path);
    safe_name_t name = listed ? SAFE_NAME_ABSENT : safe_name(path, NULL);
    bool ok = listed ? publish_listed(path, r, size, NULL, 0) : name == SAFE_NAME_ABSENT ? publish(path, r, size) :
        name == SAFE_NAME_PRESENT && safe_write(path, &fmt, r, false) && safe_verify(path, r, size);
    free(r);
    return ok;
}

static bool owned_name(const char *path, char name[256])
{
    const char *slash = strrchr(path, '/');
    const char *base = slash ? slash + 1 : path;
    const char *dot = strrchr(base, '.');
    size_t n = dot ? (size_t)(dot - base) : strlen(base);
    if (!n || n >= 256 || memchr(base, '\\', n)) return false;
    memcpy(name, base, n);
    name[n] = 0;
    return strcmp(name, ".") && strcmp(name, "..");
}

static bool reserved_name(const char *name)
{
    size_t len = strlen(name);
    if (len == GBA_ID_LEN-1 && (!strncasecmp(name, "gb2-", 4) || !strncasecmp(name, "gb3-", 4) || !strncasecmp(name, "gb4-", 4)))
        return strspn(name + 4, "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz") == len - 4;
    return len == 17 && name[8] == '-' &&
        (!strncasecmp(name, "gba-", 4) || !strncasecmp(name, "gbs-", 4)) &&
        strspn(name + 9, "0123456789abcdefABCDEF") == 8;
}

static bool recovery_suffix(const char *s)
{
    return !*s || !strcasecmp(s, ".bak") || !strcasecmp(s, ".tmp");
}
static bool extension(unsigned folder, const char *ext, bool *state)
{
    const char *tail = ext;
    *state = false;
    switch (folder) {
    case BATTERIES:
        if (strncasecmp(ext, ".sav", 4) && strncasecmp(ext, ".rtc", 4)) return false;
        return recovery_suffix(ext + 4);
    case STATES: {
        if (strncasecmp(ext, ".state", 6)) return false;
        const char *number = ext + 6;
        size_t digits = strspn(number, "0123456789");
        if (!digits || digits > 2 || (digits == 2 && number[0] == '0') || atoi(number) > BB_SLOT_LAST) return false;
        tail = number + digits;
        *state = recovery_suffix(tail);
        if (*state) return true;
        if (!strncasecmp(tail, ".time", 5)) return recovery_suffix(tail + 5);
        if (!strncasecmp(tail, ".thm", 4)) return recovery_suffix(tail + 4);
        return false;
    }
    case PROFILES:
        if (ext[0] != '-') return false;
        tail = strchr(ext, '.');
        if (!tail) return false;
        /* fall through */
    case SETTINGS:
        return !strncasecmp(tail, ".ini", 4) && recovery_suffix(tail + 4);
    case CHEATS:
        return !strncasecmp(ext, ".cht", 4) && recovery_suffix(ext + 4);
    }
    return false;
}

static bool remember(legacy_family *family, unsigned folder, const char *name, uint64_t bytes, unsigned only)
{
    if (folder == SETTINGS && (!strcasecmp(name, "gba.ini") || !strcasecmp(name, "gba.ini.bak") ||
        !strcasecmp(name, "gba.ini.tmp"))) return true;
    for (unsigned i = 0; i < GBA_LEGACY_NEW; i++) {
        if ((i == GBA_LEGACY_SETTINGS && folder != SETTINGS) || !family->name[i][0]) continue;
        size_t n = strlen(family->name[i]);
        if (strncasecmp(name, family->name[i], n)) continue;
        bool state;
        if (!extension(folder, name + n, &state)) continue;
        if (only < GBA_LEGACY_NEW && i != only) return true;
        if (family->count == family->capacity) {
            size_t capacity = family->capacity ? family->capacity * 2 : 32;
            if (capacity > LEGACY_MAX_FILES) return false;
            legacy_file *files = realloc(family->files, capacity * sizeof(*files));
            if (!files) return false;
            family->files = files;
            family->capacity = capacity;
        }
        legacy_file *file = &family->files[family->count++];
        if (strlen(name) >= sizeof(file->source)) return false;
        memset(file, 0, sizeof(*file));
        strcpy(file->source, name);
        file->bytes = bytes <= MAX_LEGACY_BYTES ? (uint32_t)bytes : UINT32_MAX;
        file->crc = 0;
        file->family = i;
        file->folder = folder;
        file->suffix = (unsigned char)n;
        file->state = state;
        family->choices |= 1u << i;
        break;
    }
    return true;
}

static void name_candidates(const char *entry, const char *base, unsigned *present)
{
    if (!base) return;
    static const char *const suffix[] = {[SAFE_CURRENT] = "", [SAFE_BACKUP] = ".bak", [SAFE_TEMP] = ".tmp"};
    size_t length = strlen(base);
    if (strncasecmp(entry, base, length)) return;
    for (safe_source_t from = SAFE_CURRENT; from <= SAFE_TEMP; from++)
        if (!strcasecmp(entry + length, suffix[from])) *present |= 1u << from;
}

typedef struct {
    legacy_family *family;
    receipt_names *records;
    unsigned folder, only;
} legacy_scan_query;

static bool scan_entry(const char *name, uint64_t bytes, void *arg)
{
    const legacy_scan_query *query = arg;
    if (query->records) {
        name_candidates(name, query->records->receipt, &query->records->receipts);
        name_candidates(name, query->records->plan, &query->records->plans);
    }
    return !query->family || remember(query->family, query->folder, name, bytes, query->only);
}

static bool scan_folder(legacy_family *family, unsigned folder, receipt_names *records)
{
    legacy_scan_query query = {family, records, folder, GBA_LEGACY_NEW};
    if (!gba_save_scan_active()) return gba_save_scan_visit(folder, "", scan_entry, &query);
    if (records) {
        if (records->receipt && !gba_save_scan_visit(folder, records->receipt, scan_entry, &query)) return false;
        return !records->plan || gba_save_scan_visit(folder, records->plan, scan_entry, &query);
    }
    for (unsigned i = 0; i < GBA_LEGACY_NEW; i++) {
        if ((!family->name[i][0]) || (i == GBA_LEGACY_SETTINGS && folder != SETTINGS)) continue;
        query.only = i;
        if (!gba_save_scan_visit(folder, family->name[i], scan_entry, &query)) return false;
    }
    return true;
}

BB_MENU_CODE bool gba_legacy_save_copies_absent(const char *name)
{
    receipt_names records = {.receipt = name};
    return scan_folder(NULL, BATTERIES, &records) && !records.receipts;
}

static bool publish_with(const char *target, const void *data, size_t bytes, void *scratch, size_t cap)
{
    /* Staging has its own name so a cut can't masquerade as the legacy .tmp. */
    char stage[512];
    gba_save_scan_changed(target);
    return snprintf(stage, sizeof(stage), "%s.import-copy.tmp", target) < (int)sizeof(stage) &&
        safe_publish_new(target, stage, data, bytes, scratch, cap);
}

static bool publish(const char *target, const void *data, size_t bytes)
{
    return publish_with(target, data, bytes, NULL, 0);
}

/* publish_with for a target the launch's listing showed absent (gba_save_scan_absent, asked before this call marks
 * it changed): the same staging, read-back and rename without re-checking the target's name on the card. */
static BB_MENU_CODE bool publish_listed(const char *target, const void *data, size_t bytes, void *scratch, size_t cap)
{
    char stage[512];
    gba_save_scan_changed(target);
    return snprintf(stage, sizeof(stage), "%s.import-copy.tmp", target) < (int)sizeof(stage) &&
        safe_publish_fresh(target, stage, data, bytes, scratch, cap);
}

static size_t tag_state(void *data, size_t size, const gba_cart_id *cart, const gba_cart_id *previous)
{
    bb_state_header *h = data;
    const gba_cart_id *owner = previous ? previous : cart;
    size_t trailer = previous ? GBA_DIGEST_BYTES : 0;
    if (size < sizeof(*h) + trailer || memcmp(h->magic, "BBGBAST1", 8) ||
        h->version != (previous ? 2u : 1u) || h->content_bytes != owner->size ||
        h->identity != crc32(0, owner->header, sizeof(owner->header)) ||
        h->bytes != size - sizeof(*h) - trailer || h->crc != crc32(0, (const void *)(h + 1), h->bytes) ||
        (previous && memcmp((char *)data + size - trailer, owner->digest, trailer))) return size;
    h->version = 2;
    h->identity = crc32(0, cart->header, sizeof(cart->header));
    h->content_bytes = cart->size;
    memcpy((char *)data + size - trailer, cart->digest, GBA_DIGEST_BYTES);
    return size + GBA_DIGEST_BYTES - trailer;
}

static bool source_path(char path[512], const legacy_file *file)
{
    return snprintf(path, 512, "%s/%s", folders[file->folder], file->source) < 512;
}

/* Size and SD time only. The contents are read once, by the copy, or by
 * hash_source for a file that is not copied. */
static BB_MENU_CODE bool stat_source(legacy_file *file)
{
    char path[512];
    struct stat st = {0};
    if (!source_path(path, file)) return false;
#ifdef __3DS__
    if (file->bytes > MAX_LEGACY_BYTES) return false;   /* the directory entry's size */
#else
    if (stat(path, &st) || !S_ISREG(st.st_mode) || st.st_size < 0 || (uint64_t)st.st_size > MAX_LEGACY_BYTES) return false;
    file->bytes = (uint32_t)st.st_size;
#endif
    file->stamp = gba_sd_stamp(path, &st);
    return true;
}

static BB_MENU_CODE bool hash_source(legacy_file *file)
{
    char path[512];
    unsigned char scratch[16384];
    if (!source_path(path, file)) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint32_t crc = 0;
    bool ok = true;
    for (size_t left = file->bytes; left && ok;) {
        size_t bytes = left < sizeof(scratch) ? left : sizeof(scratch);
        ok = fread(scratch, 1, bytes, f) == bytes;
        if (ok) crc = crc32(crc, scratch, bytes);
        left -= bytes;
    }
    ok = ok && fgetc(f) == EOF && !ferror(f);
    ok = fclose(f) == 0 && ok;
    if (ok) { file->crc = crc; file->unhashed = false; }
    return ok;
}

static int sort_files(const void *a, const void *b)
{
    const legacy_file *x = a, *y = b;
    return x->folder == y->folder ? strcmp(x->source, y->source) : (int)x->folder - (int)y->folder;
}

static const legacy_file *prior_file(const legacy_receipt *receipt, const legacy_file *file)
{
    return receipt && receipt->count ?
        bsearch(file, receipt->files, receipt->count, sizeof(*file), sort_files) : NULL;
}

static bool original_matches(const legacy_file *file, const legacy_file *old)
{
    return file->known && old && old->known && file->bytes == old->bytes && file->crc == old->crc;
}

static bool copy_progress(unsigned done, unsigned total);
/* The loading card moves every PLAN_FRAME_FILES files while the old family is listed, so HOME and Close come through. */
#define PLAN_FRAME_FILES 8u

/* Lists the selected files by size and SD time; a file unchanged since the
 * receipt keeps its checksum (and copied mark), the rest are hashed by the copy.
 * False when a file can't be listed or the app is closing (legacy_closing). */
static BB_MENU_CODE bool plan_inventory(legacy_family *family, unsigned selected, const legacy_receipt *old, bool card)
{
    bool complete = true;
    if (family->count > 1) qsort(family->files, family->count, sizeof(*family->files), sort_files);
    for (size_t i = 0, listed = 0; i < family->count; i++) {
        legacy_file *file = &family->files[i];
        if (!(selected & (1u << file->family))) continue;
        if (card && !(listed++ % PLAN_FRAME_FILES) && !copy_progress(0, (unsigned)family->count)) return false;
        const legacy_file *previous = prior_file(old, file);
        const legacy_file *known = previous && (previous->known || previous->copied) ? previous : NULL;
        file->known = stat_source(file);
        file->unhashed = file->known && !(known && file->stamp && known->stamp == file->stamp && known->bytes == file->bytes);
        file->crc = file->unhashed || !file->known ? 0 : known->crc;
        file->copied = file->known && !file->unhashed && known->copied;
        if (!file->known) {
            if (known) {
                file->stamp = known->stamp;
                file->bytes = known->bytes;
                file->crc = known->crc;
                file->copied = known->copied;
            }
            complete = false;
        }
    }
    return complete;
}

/* Every selected file's checksum, read now for any the copy did not read
 * (a file another family's copy won, or a failed copy): what the receipt and
 * a version fork are keyed on. False when a file is unreadable or the app closes. */
static BB_MENU_CODE bool plan_settle(legacy_family *family, unsigned selected, uint32_t *count, uint32_t *checksum)
{
    bool complete = true;
    *count = *checksum = 0;
    for (size_t i = 0; i < family->count; i++) {
        legacy_file *file = &family->files[i];
        if (!(selected & (1u << file->family))) continue;
        if (file->known && file->unhashed) {
            if (!copy_progress((unsigned)i, (unsigned)family->count)) return false;
            file->known = hash_source(file);
        }
        if (!file->known) { complete = false; continue; }
        *checksum = crc32(*checksum, &file->folder, 1);
        *checksum = crc32(*checksum, (const void *)file->source, strlen(file->source) + 1);
        uint32_t values[] = {file->bytes, file->crc};
        *checksum = crc32(*checksum, (const void *)values, sizeof(values));
        ++*count;
    }
    return complete;
}

/* Recovery candidates and a postcard's picture/time belong to its winning
 * source. A different legacy family can still contribute other slots or settings. */
static size_t group_length(const legacy_file *file)
{
    const char *suffix = file->source + file->suffix;
    if (file->folder == STATES) return 6 + strspn(suffix + 6, "0123456789");
    const char *end = strchr(suffix + 1, '.');
    if (file->folder == PROFILES && end) end = strchr(end + 1, '.');
    return end ? (size_t)(end - suffix) : strlen(suffix);
}

static bool wins_group(const legacy_family *family, const legacy_file *file, unsigned selected)
{
    static const unsigned priority[] = {1, 0, 2, 3}; /* 0.9.4 uses sampled before full CRC. */
    size_t len = group_length(file);
    for (size_t i = 0; i < family->count; i++) {
        const legacy_file *other = &family->files[i];
        if (other->folder == file->folder && (selected & (1u << other->family)) &&
            priority[other->family] < priority[file->family] && group_length(other) == len &&
            !strncasecmp(file->source + file->suffix, other->source + other->suffix, len)) return false;
    }
    return true;
}

/* One read of the original: its checksum (kept when the plan had none,
 * else compared), then the copy is written and read back, or an existing
 * copy compared, in VERIFY_CHUNK reads. */
#define VERIFY_CHUNK (64u * 1024)
static bool copy_one(legacy_file *file, const char *id, const gba_cart_id *cart, const gba_cart_id *previous, bool *conflict)
{
    char source[512], target[512];
    if (!source_path(source, file) || snprintf(target, sizeof(target), "%s/%s%s", folders[file->folder], id,
        file->source + file->suffix) >= (int)sizeof(target)) return false;
    size_t size = file->bytes;
    /* The read-back buffer shares the heap block, freed with it: no stack or static room. */
    unsigned char *data = malloc(size + GBA_DIGEST_BYTES + VERIFY_CHUNK);
    if (!data) return false;
    unsigned char *scratch = data + size + GBA_DIGEST_BYTES;
    FILE *f = fopen(source, "rb");
    bool ok = f && fread(data, 1, size, f) == size && fgetc(f) == EOF && !ferror(f);
    if (f && fclose(f)) ok = false;
    if (ok) {
        uint32_t crc = crc32(0, data, size);
        if (file->unhashed) { file->crc = crc; file->unhashed = false; }
        else ok = crc == file->crc;
    }
    if (ok && file->state) size = tag_state(data, size, cart, previous);
    /* A profile's name comes from the player's file: asked of the card (gba_save_scan_absent's rule). */
    if (ok && file->folder != PROFILES && gba_save_scan_absent(target))
        ok = publish_listed(target, data, size, scratch, VERIFY_CHUNK);
    else if (ok) {
        safe_name_t existing = safe_name(target, NULL);
        ok = existing == SAFE_NAME_PRESENT ? safe_verify_in(target, data, size, scratch, VERIFY_CHUNK) :
            existing == SAFE_NAME_ABSENT && publish_with(target, data, size, scratch, VERIFY_CHUNK);
        if (!ok && existing == SAFE_NAME_PRESENT && safe_read_candidate(target) == SAFE_NAME_PRESENT) {
            ok = safe_verify_in(target, data, size, scratch, VERIFY_CHUNK);
            *conflict |= !ok;
        }
    }
    free(data);
    return ok;
}

static bool find_legacy(const char *path, const gba_cart_id *cart, legacy_family *family)
{
    gba_saveid_header(cart->header, cart->crc, family->name[GBA_LEGACY_FULL]);
    gba_saveid_header(cart->header, cart->sample, family->name[GBA_LEGACY_SAMPLE]);
    memcpy(family->name[GBA_LEGACY_SAMPLE], "gbs", 3);
    if (!owned_name(path, family->name[GBA_LEGACY_NAME])) return false;
    if (reserved_name(family->name[GBA_LEGACY_NAME])) family->name[GBA_LEGACY_NAME][0] = 0;
    snprintf(family->name[GBA_LEGACY_SETTINGS], sizeof(family->name[0]), "gba-%08x", gba_peer_path_key(path));
    return true;
}

static bool valid_claim(const void *p, size_t size)
{
    const legacy_claim *claim = p;
    return size == sizeof(*claim) && memchr(claim->source, 0, sizeof(claim->source)) &&
        claim->crc == crc32(0, p, offsetof(legacy_claim, crc));
}

typedef enum { CLAIM_FREE, CLAIM_OURS, CLAIM_OTHER, CLAIM_DAMAGED, CLAIM_ERROR } claim_result;

static claim_result claim_family(const char *source, const gba_cart_id *cart, bool write)
{
    legacy_claim claim = {0};
    memcpy(claim.digest, cart->digest, sizeof(claim.digest));
    for (size_t i = 0; source[i]; i++) {
        unsigned char c = source[i];
        claim.source[i] = c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c;
    }
    /* The name hash locates the record. The complete name and digest authorize it. */
    uint32_t key = crc32(0, (const void *)claim.source, strlen(claim.source));
    char path[512];
    snprintf(path, sizeof(path), SAVES "/%08lx.legacy-claim", (unsigned long)key);
    const safe_format_t fmt = {.size = sizeof(claim), .deep = valid_claim};
    /* The launch's listing showed no claim under this name: nothing to open. */
    bool listed = gba_save_scan_absent(path);
    safe_info_t info = {.outcome = SAFE_ABSENT};
    legacy_claim *old = listed ? NULL : safe_load(path, &fmt, CURRENT_ONLY, &info);
    if (old && !info.weak) {
        claim_result result = strcmp(claim.source, old->source) ? CLAIM_ERROR :
            memcmp(claim.digest, old->digest, sizeof(claim.digest)) ? CLAIM_OTHER : CLAIM_OURS;
        free(old);
        return result;
    }
    free(old);
    if (info.outcome == SAFE_DAMAGED || info.weak) {
        if (!write) return CLAIM_DAMAGED;
        if (!safe_park(path)) return CLAIM_ERROR;
        info.outcome = SAFE_ABSENT;
    }
    if (info.outcome != SAFE_ABSENT) return CLAIM_ERROR;
    if (!write) return CLAIM_FREE;
    claim.crc = crc32(0, (const void *)&claim, offsetof(legacy_claim, crc));
    bool published = listed ? publish_listed(path, &claim, sizeof(claim), NULL, 0) : publish(path, &claim, sizeof(claim));
    return published ? CLAIM_OURS : CLAIM_ERROR;
}

/* 0.9.4 published either a claim or the same claim followed by a newline. */
static claim_result basename_claim(const legacy_family *family, unsigned *match)
{
    char base[512];
    snprintf(base, sizeof(base), SAVES "/%s.id", family->name[GBA_LEGACY_NAME]);
    for (safe_source_t which = SAFE_CURRENT; which <= SAFE_TEMP; which++) {
        char path[SAFE_PATH_CAP], owner[GBA_ID_LEN + 1] = {0};
        long size;
        if (!safe_candidate_path(path, base, which)) return CLAIM_ERROR;
        safe_name_t name = safe_name(path, &size);
        if (name == SAFE_NAME_ABSENT) continue;
        if (name != SAFE_NAME_PRESENT) return CLAIM_ERROR;
        if (size != 17 && size != 18) return CLAIM_DAMAGED;
        FILE *f = fopen(path, "rb");
        if (!f) return CLAIM_ERROR;
        bool ok = fread(owner, 1, size, f) == (size_t)size && fgetc(f) == EOF && !ferror(f);
        if (fclose(f) || !ok) return CLAIM_ERROR;
        if ((size == 18 && owner[17] != '\n') || (strncmp(owner, "gba-", 4) && strncmp(owner, "gbs-", 4)) ||
            strspn(owner + 4, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != 4 || owner[8] != '-' ||
            strspn(owner + 9, "0123456789abcdef") != 8) return CLAIM_DAMAGED;
        owner[17] = 0;
        if (!strcmp(owner, family->name[GBA_LEGACY_SAMPLE])) *match = 1u << GBA_LEGACY_SAMPLE;
        else if (!strcmp(owner, family->name[GBA_LEGACY_FULL])) *match = 1u << GBA_LEGACY_FULL;
        else return CLAIM_OTHER;
        return CLAIM_FREE;
    }
    return CLAIM_FREE;
}

/* Settling old saves can read other library cartridges in full: show the
 * loading card by count, let HOME and Close through between cartridges, and
 * read at most PEER_FULL_CHECKS per launch. A cartridge left unread keeps its
 * claim, so the player is asked instead of BreadBox guessing. */
#define PEER_FULL_CHECKS 8u
typedef enum { PEER_UNCHECKED, PEER_KNOWN, PEER_FAILED, PEER_CLOSING } peer_result;
typedef struct { unsigned done, total, budget; } peer_work;
static bool legacy_closing;
#ifndef __3DS__
extern bool gba_launch_step(unsigned) __attribute__((weak));
#endif
/* One step of the launch's "Preparing" figure (gba_launch_progress.c); false: Close/HOME, the import stops. */
static BB_MENU_CODE bool launch_step(unsigned at)
{
#ifndef __3DS__
    if (!gba_launch_step) return true;
#endif
    if (gba_launch_step(at)) return true;
    legacy_closing = true;
    return false;
}

static PSX3D_COLD bool peer_progress(const peer_work *work)
{
#ifndef __3DS__
    if (!gba_legacy_progress) return true;
#endif
    if (gba_legacy_progress(work->done, work->total ? work->total : 1)) return true;
    legacy_closing = true;
    return false;
}

/* Every entry here that can hand old files to a cartridge, ask about them or count another cartridge as their claimant
 * consults gba_cart_loose_header (gba_cart.c): the first-launch import, the same-path replacement, Home's Continue
 * preview, and every walk over the library's peers, where a loose-header file is skipped before any counting or
 * check budget (tools/architecture/loose-header-guard.py). */
/* A library row that is a loose-header file: never a peer. Read from its own header, which costs no peer check;
 * an unreadable header keeps the row a peer (it may be anyone's). */
static PSX3D_COLD bool loose_peer(const gba_legacy_game *peer)
{
    unsigned char header[192];
    return gba_cart_catalog_header(peer->path, header) && gba_cart_loose_header(header);
}

static PSX3D_COLD peer_result peer_identity(const char *path, peer_work *work, gba_cart_id *id)
{
    work->done++;
    if (gba_cart_cached_for_launch(path, id)) return peer_progress(work) ? PEER_KNOWN : PEER_CLOSING;
    if (!work->budget) return peer_progress(work) ? PEER_UNCHECKED : PEER_CLOSING;
    work->budget--;
    bool ok = gba_cart_identify(path, id);
    if (ok) gba_cart_remember(path, id);
    if (!peer_progress(work)) return PEER_CLOSING;
    return ok ? PEER_KNOWN : PEER_FAILED;
}

static PSX3D_COLD unsigned cheap_claims(const char *path, const gba_legacy_game *peer, const legacy_family *family, unsigned kinds)
{
    unsigned claims = 0;
    if (kinds & (1u << GBA_LEGACY_NAME)) {
        char name[256];
        if (owned_name(peer->path, name) && !strcasecmp(name, family->name[GBA_LEGACY_NAME]))
            claims |= 1u << GBA_LEGACY_NAME;
    }
    if ((kinds & (1u << GBA_LEGACY_SETTINGS)) && gba_peer_path_key(path) == gba_peer_path_key(peer->path))
        claims |= 1u << GBA_LEGACY_SETTINGS;
    unsigned fingerprint = kinds & ((1u << GBA_LEGACY_SAMPLE) | (1u << GBA_LEGACY_FULL));
    if (fingerprint && !memcmp(peer->code, family->name[GBA_LEGACY_FULL] + 4, 4)) claims |= fingerprint;
    return claims;
}

static peer_result candidate(const gba_legacy_game *peer, const legacy_family *family,
    const gba_cart_id *cart, unsigned basename_match, unsigned *claims, peer_work *work)
{
    gba_cart_id other;
    peer_result known = peer_identity(peer->path, work, &other);
    if (known != PEER_KNOWN) return known;
    if (!memcmp(other.digest, cart->digest, sizeof(other.digest))) *claims = 0;
    if (other.sample != cart->sample) *claims &= ~(1u << GBA_LEGACY_SAMPLE);
    if (other.crc != cart->crc) *claims &= ~(1u << GBA_LEGACY_FULL);
    if (basename_match && (memcmp(peer->code, family->name[GBA_LEGACY_FULL] + 4, 4) ||
        (basename_match == (1u << GBA_LEGACY_SAMPLE) ? other.sample != cart->sample : other.crc != cart->crc)))
        *claims &= ~(1u << GBA_LEGACY_NAME);
    return PEER_KNOWN;
}

static int library_entry(const char *path, const gba_peer_filter *filter, gba_peer_cursor *cursor, gba_legacy_game *entry)
{
#ifdef __3DS__
    return gba_legacy_find_peer(path, filter, cursor, entry);
#else
    (void)filter;
    return gba_legacy_library ? gba_legacy_library(path, cursor->next++, entry) : 0;
#endif
}

static void peer_title(char out[96], const gba_legacy_game *peer, const char *name)
{
    if (strcasecmp(peer->title, name)) {
        snprintf(out, 96, "%s", peer->title);
        return;
    }
    const char *end = strrchr(peer->path, '/');
    const char *start = end;
    while (start && start > peer->path && start[-1] != '/') start--;
    if (start && start < end) snprintf(out, 96, "%.44s (%.*s)", name, (int)(end - start) < 44 ? (int)(end - start) : 44, start);
    else snprintf(out, 96, "%.90s", peer->path);
}

typedef enum { FAMILY_RETRY, FAMILY_BACK, FAMILY_SELECTED, FAMILY_CLOSING } family_selection;

/* The other cartridges' claims, remembered per cartridge set: while a family
 * stays unsettled (the player chose Start empty), an unchanged library is not
 * checked again. Same rules as the quick check: each cartridge's path, size
 * and SD time, and a fresh check after a week. */
#define PEER_CACHE_SECONDS (7 * 24 * 60 * 60)
typedef struct {
    char magic[8];
    uint32_t key, unsettled;
    uint64_t checked;
    char titles[GBA_LEGACY_NEW][96];
    uint32_t crc;
} peer_cache;

static PSX3D_COLD bool peer_cache_path(char out[512], const gba_cart_id *cart)
{
    int n = snprintf(out, 512, ROOT "/cache/gba-id/");
    for (unsigned i = 0; i < 8 && n < 480; i++) n += snprintf(out + n, 512 - n, "%02x", cart->digest[i]);
    return n < 480 && snprintf(out + n, 512 - n, ".peers-v1") < 512 - n;
}

static PSX3D_COLD bool peer_cache_key(uint32_t *key, const gba_legacy_game *peer, unsigned claims)
{
    struct stat st;
    if (stat(peer->path, &st)) return false;
    uint64_t facts[3] = {(uint64_t)st.st_size, gba_sd_stamp(peer->path, &st), claims};
    *key = crc32(*key, (const void *)peer->path, strlen(peer->path) + 1);
    *key = crc32(*key, (const void *)facts, sizeof(facts));
    return true;
}

static PSX3D_COLD bool peer_cache_use(const gba_cart_id *cart, uint32_t key, unsigned unsettled,
    char titles[GBA_LEGACY_NEW][96], bool write)
{
    char path[512];
    peer_cache c = {.key = key, .unsettled = unsettled};
    time_t now = time(NULL);
    if (now == (time_t)-1 || !peer_cache_path(path, cart)) return false;
    if (write) {
        memcpy(c.magic, "BBGBAPR1", 8);
        c.checked = (uint64_t)now;
        memcpy(c.titles, titles, sizeof(c.titles));
        c.crc = (uint32_t)crc32(0, (const void *)&c, offsetof(peer_cache, crc));
        char tmp[520];
        snprintf(tmp, sizeof(tmp), "%s.tmp", path);
        const char *dirs[] = {ROOT "/cache", ROOT "/cache/gba-id"};
        for (unsigned i = 0; i < 2; i++) if (mkdir(dirs[i], 0777) && errno != EEXIST) return false;
        FILE *f = fopen(tmp, "wb");
        bool ok = f && fwrite(&c, 1, sizeof(c), f) == sizeof(c);
        if (f && fclose(f)) ok = false;
        remove(path);
        if (!ok || rename(tmp, path)) { remove(tmp); return false; }
        return true;
    }
    peer_cache d;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = fread(&d, 1, sizeof(d), f) == sizeof(d) && fgetc(f) == EOF;
    if (fclose(f)) ok = false;
    if (!ok || memcmp(d.magic, "BBGBAPR1", 8) || d.key != key || d.unsettled != unsettled ||
        d.crc != (uint32_t)crc32(0, (const void *)&d, offsetof(peer_cache, crc)) ||
        (uint64_t)now < d.checked || (uint64_t)now - d.checked > PEER_CACHE_SECONDS) return false;
    for (unsigned i = 0; i < GBA_LEGACY_NEW; i++) if (!memchr(d.titles[i], 0, sizeof(d.titles[i]))) return false;
    memcpy(titles, d.titles, sizeof(d.titles));
    return true;
}

static PSX3D_COLD family_selection peer_titles(const char *path, const gba_cart_id *cart, const legacy_family *family,
    unsigned unsettled, unsigned basename_match, const char *name, char titles[GBA_LEGACY_NEW][96])
{
    peer_work work = {.budget = PEER_FULL_CHECKS};
    const unsigned crc_families = (1u << GBA_LEGACY_FULL) | (1u << GBA_LEGACY_SAMPLE);
    const gba_peer_filter filter = {
        .code = unsettled & crc_families ? family->name[GBA_LEGACY_FULL] + 4 : NULL,
        .basename = unsettled & (1u << GBA_LEGACY_NAME) ? family->name[GBA_LEGACY_NAME] : NULL,
        .settings = (unsettled & (1u << GBA_LEGACY_SETTINGS)) != 0,
    };
    uint32_t key = (uint32_t)crc32(0, cart->digest, sizeof(cart->digest));
    /* The old layout is part of the key: a downgrade that writes old progress
     * or a 0.9.4 ownership file (.id) asks again instead of reusing claims. */
    key = (uint32_t)crc32(key, (const void *)family->name, sizeof(family->name));
    key = (uint32_t)crc32(key, (const void *)&basename_match, sizeof(basename_match));
    bool keyed = true;
    for (size_t i = 0; keyed && i < family->count; i++) {
        const legacy_file *file = &family->files[i];
        char source[512];
        struct stat st;
        keyed = snprintf(source, sizeof(source), "%s/%s", folders[file->folder], file->source) < (int)sizeof(source) &&
            !stat(source, &st);
        uint64_t facts[2] = {keyed ? (uint64_t)st.st_size : 0, keyed ? gba_sd_stamp(source, &st) : 0};
        key = (uint32_t)crc32(key, (const void *)source, strlen(source) + 1);
        key = (uint32_t)crc32(key, (const void *)facts, sizeof(facts));
    }
    for (safe_source_t from = SAFE_CURRENT; from <= SAFE_TEMP; from++) {
        char base[512], id_path[SAFE_PATH_CAP];
        struct stat st;
        snprintf(base, sizeof(base), SAVES "/%s.id", family->name[GBA_LEGACY_NAME]);
        if (!safe_candidate_path(id_path, base, from)) { keyed = false; break; }
        uint64_t facts[2] = {0, 0};
        if (!stat(id_path, &st)) { facts[0] = (uint64_t)st.st_size; facts[1] = gba_sd_stamp(id_path, &st); }
        else if (errno != ENOENT) { keyed = false; break; }
        key = (uint32_t)crc32(key, (const void *)facts, sizeof(facts));
    }
    for (gba_peer_cursor cursor = {0};;) {
        gba_legacy_game peer;
        int found = library_entry(path, &filter, &cursor, &peer);
        if (found < 0) return FAMILY_RETRY;
        if (!found) break;
        unsigned claims = strcmp(path, peer.path) ? cheap_claims(path, &peer, family, unsettled) : 0;
        if (!claims || loose_peer(&peer)) continue;
        work.total++;
        keyed = keyed && peer_cache_key(&key, &peer, claims);
    }
    if (keyed && peer_cache_use(cart, key, unsettled, titles, false)) return FAMILY_SELECTED;
    bool complete = true;
    for (gba_peer_cursor cursor = {0};;) {
        gba_legacy_game peer;
        int found = library_entry(path, &filter, &cursor, &peer);
        if (found < 0) return FAMILY_RETRY;
        if (!found) break;
        unsigned claims = strcmp(path, peer.path) ? cheap_claims(path, &peer, family, unsettled) : 0;
        if (!claims) continue;
        if (loose_peer(&peer)) continue;
        peer_result checked = candidate(&peer, family, cart, basename_match, &claims, &work);
        if (checked == PEER_CLOSING) return FAMILY_CLOSING;
        if (checked == PEER_FAILED) return FAMILY_RETRY;
        complete = complete && checked == PEER_KNOWN;
        for (unsigned i = 0; i < GBA_LEGACY_NEW; i++)
            if ((claims & (1u << i)) && !titles[i][0]) peer_title(titles[i], &peer, name);
    }
    if (keyed && complete) peer_cache_use(cart, key, unsettled, titles, true);
    return FAMILY_SELECTED;
}

/* peer_titles finds no other cartridge when none in the library claims these families by name, settings key or game
 * code (the same cheap_claims test and filter, before the loose-header check): it would return no titles, and its
 * remembered answer (a .peers-v1 file: stats of the old files and .id names, a read, then a write in cache/gba-id)
 * would only remember that. An unreadable library answers yes, so peer_titles reports it as before. */
static BB_MENU_CODE bool peers_may_claim(const char *path, const legacy_family *family, unsigned unsettled)
{
    const unsigned crc_families = (1u << GBA_LEGACY_FULL) | (1u << GBA_LEGACY_SAMPLE);
    const gba_peer_filter filter = {
        .code = unsettled & crc_families ? family->name[GBA_LEGACY_FULL] + 4 : NULL,
        .basename = unsettled & (1u << GBA_LEGACY_NAME) ? family->name[GBA_LEGACY_NAME] : NULL,
        .settings = (unsettled & (1u << GBA_LEGACY_SETTINGS)) != 0,
    };
    for (gba_peer_cursor cursor = {0};;) {
        gba_legacy_game peer;
        int found = library_entry(path, &filter, &cursor, &peer);
        if (found < 0) return true;
        if (!found) return false;
        if (strcmp(path, peer.path) && cheap_claims(path, &peer, family, unsettled)) return true;
    }
}

static family_selection select_families(const char *path, const gba_cart_id *cart, const legacy_family *family,
    unsigned *selected, bool *deferred)
{
    unsigned kinds = family->choices, damaged = 0, unsettled = 0, basename_match = 0;
    char titles[GBA_LEGACY_NEW][96] = {{0}}, name[256];
    if (!owned_name(path, name)) return FAMILY_RETRY;
    *selected = 0;
    for (unsigned i = 0; i < GBA_LEGACY_NEW; i++) if (kinds & (1u << i)) {
        claim_result claim = claim_family(family->name[i], cart, false);
        if (claim == CLAIM_ERROR) return FAMILY_RETRY;
        if (claim == CLAIM_OTHER) continue;
        if (claim == CLAIM_OURS) { *selected |= 1u << i; continue; }
        if (i == GBA_LEGACY_NAME && claim == CLAIM_FREE) {
            claim = basename_claim(family, &basename_match);
            if (claim == CLAIM_ERROR) return FAMILY_RETRY;
            if (claim == CLAIM_OTHER) continue;
        }
        if (claim == CLAIM_DAMAGED) damaged |= 1u << i;
        unsettled |= 1u << i;
    }
    if (unsettled && peers_may_claim(path, family, unsettled)) {
        family_selection peers = peer_titles(path, cart, family, unsettled, basename_match, name, titles);
        if (peers != FAMILY_SELECTED) return peers;
    }
    for (unsigned i = 0; i < GBA_LEGACY_NEW; i++) if (unsettled & (1u << i)) {
        bool broken = damaged & (1u << i);
        int answer = 1;
        if (broken || titles[i][0]) {
#ifndef __3DS__
            if (!gba_legacy_choose) return FAMILY_RETRY;
#endif
            answer = gba_legacy_choose(name, titles[i], broken);
        }
        if (answer < 0) return FAMILY_BACK;
        if (answer > 0) *selected |= 1u << i;
        if (answer == 0) *deferred = true;
    }
    return FAMILY_SELECTED;
}

static void receipt_path(char out[512], const char *id)
{
    snprintf(out, 512, SAVES "/%s.imported", id);
}

static bool same_contents(const legacy_family *family, const legacy_receipt *old, uint32_t count)
{
    if (count != old->count) return false;
    size_t at = 0;
    for (size_t i = 0; i < family->count; i++) {
        const legacy_file *file = &family->files[i];
        if (!(old->selected & (1u << file->family))) continue;
        const legacy_file *previous = &old->files[at++];
        if (sort_files(file, previous) || !original_matches(file, previous))
            return false;
    }
    return true;
}

static time_t progress_date(const legacy_family *family, const char *id, unsigned selected)
{
    time_t latest = 0;
    for (size_t i = 0; i < family->count; i++) {
        const legacy_file *file = &family->files[i];
        if (!(selected & (1u << file->family)) || (file->folder != BATTERIES && file->folder != STATES)) continue;
        char path[512];
        if (!source_path(path, file)) continue;
        time_t date = file->state ? (time_t)gba_state_time(path) : 0;
        if (!date) date = gba_sd_date(file->stamp);
        if (date > latest) latest = date;
    }
    if (!id) return latest;
    for (unsigned slot = 0; slot <= BB_SLOT_LAST; slot++) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s.state%u", folders[STATES], id, slot);
        time_t date = gba_state_time(path);
        if (date > latest) latest = date;
    }
    char path[512];
    struct stat st;
    snprintf(path, sizeof(path), SAVES "/%s.sav", id);
    if (!stat(path, &st)) {
        time_t date = gba_sd_date(gba_sd_stamp(path, &st));
        if (date > latest) latest = date;
    }
    return latest;
}

static bool scan_families(legacy_family *family, bool *battery_unreadable)
{
    for (unsigned i = 0; i < sizeof(folders) / sizeof(*folders); i++) {
        if (scan_folder(family, i, NULL)) continue;
        *battery_unreadable = i == BATTERIES;
        return false;
    }
    return true;
}

static int pick_versions(const legacy_family *family, const char *id, unsigned selected)
{
#ifndef __3DS__
    if (!gba_legacy_versions) return -1;
#endif
    return gba_legacy_versions(progress_date(family, id, 0), progress_date(family, NULL, selected));
}

static bool copy_progress(unsigned done, unsigned total)
{
#ifndef __3DS__
    if (!gba_legacy_copy_progress) return true;
#endif
    if (gba_legacy_copy_progress(done, total)) return true;
    legacy_closing = true;
    return false;
}

static bool copy_family(legacy_family *family, unsigned selected, const char *id, const gba_cart_id *cart,
    const gba_cart_id *previous, bool *battery_unreadable, bool *conflict)
{
    bool complete = true;
    for (size_t i = 0; i < family->count; i++) {
        legacy_file *file = &family->files[i];
        if (!(selected & (1u << file->family)) || !wins_group(family, file, selected)) continue;
        /* A family can be dozens of files, each several SD operations (the White took 117 s for one): the loading card
         * moves between files, and HOME and Close come through. A file copied is recorded, so a closed copy resumes. */
        if (!copy_progress((unsigned)i, (unsigned)family->count)) return false;
        bool differs = false;
        if (file->known && (file->copied || copy_one(file, id, cart, previous, &differs))) {
            file->copied = true;
            continue;
        }
        *conflict |= differs;
        complete = false;
        /* Any part of the old progress that could not be read or copied (SD
         * full, write error: the battery, a Continue point, a postcard) would
         * start the game without it: ask first. A differing copy is a version choice. */
        if (!differs)
            *battery_unreadable = true;

    }
    return complete;
}

static bool play_without_battery(void);
static bool choose_version(const char *complete, const char *current, const gba_cart_id *cart,
    legacy_family *family, unsigned selected, uint32_t checksum, uint32_t generation, char preferred[GBA_ID_LEN])
{
    int choice = pick_versions(family, current, selected);
    if (choice < 0) return true;
    if (choice == 0) {
        receipt_write(complete, family, selected, current, generation);
        return true;
    }
    char fork[GBA_ID_LEN];
    if (!gba_saveid_fork(cart, checksum, generation + 1, fork)) return play_without_battery();
    for (size_t i = 0; i < family->count; i++) family->files[i].copied = false;
    bool unreadable = false, conflict = false;
    if (copy_family(family, selected, fork, cart, NULL, &unreadable, &conflict) &&
        receipt_write(complete, family, selected, fork, generation + 1)) {
        strcpy(preferred, fork);
        return true;
    }
    /* The chosen earlier progress could not be copied: the current one stays. */
    return !legacy_closing && play_without_battery();
}

static bool play_without_battery(void)
{
#ifndef __3DS__
    if (!gba_legacy_play_without_battery) return true;
#endif
    return gba_legacy_play_without_battery();
}

static bool run_import(const char *path, const char *id, const gba_cart_id *cart, const char *decision,
    const char *complete, unsigned plans, legacy_family *family, char preferred[GBA_ID_LEN])
{
    bool unreadable = false;
    safe_name_t status = SAFE_NAME_ABSENT;
    legacy_receipt *pending = receipt_recover(decision, plans, &status);
    /* Every path below that starts the game without the earlier progress
     * (an unreadable record, a full SD card) asks first. */
    if (!pending && status != SAFE_NAME_ABSENT) return play_without_battery();
    if (pending) memcpy(family->name, pending->names, sizeof(family->name));
    bool named = pending || find_legacy(path, cart, family);
    if (!named) {
        free(pending);
        return true;
    }
    if (!scan_families(family, &unreadable)) {
        /* Any unreadable folder can hide part of the earlier progress. */
        free(pending);
        return play_without_battery();
    }
    if (!launch_step(GBA_STEP_FOLDERS)) { free(pending); return false; }
    unsigned selected;
    bool deferred = false;
    family_selection choice = select_families(path, cart, family, &selected, &deferred);
    if (choice != FAMILY_SELECTED) {
        free(pending);
        return choice == FAMILY_RETRY && play_without_battery();
    }
    if (!launch_step(GBA_STEP_CLAIMS)) { free(pending); return false; }
    if (pending) selected |= pending->selected;
    for (unsigned i = 0; i < GBA_LEGACY_NEW; i++) {
        claim_result claim = selected & (1u << i) ? claim_family(family->name[i], cart, true) : CLAIM_OURS;
        if (claim != CLAIM_OURS) {
            free(pending);
            /* Another cartridge owns it: not this game's save. */
            return claim == CLAIM_OTHER || play_without_battery();
        }
    }
    uint32_t count, checksum;
    bool listed = plan_inventory(family, selected, pending, true);
    if (legacy_closing) { free(pending); return false; }
    /* A receipt written before any copy lets a retry identify a source edit
     * even if power failed immediately after the destination was published:
     * a file whose size or SD time moved since is read now, only when its copy exists. */
    bool changed = false;
    if (pending) {
        for (size_t i = 0; i < family->count; i++) {
            legacy_file *file = &family->files[i];
            const legacy_file *old = prior_file(pending, file);
            if (!(selected & (1u << file->family)) || !file->known || !old || !old->known ||
                (!file->unhashed && original_matches(file, old))) continue;
            char target[512];
            snprintf(target, sizeof(target), "%s/%s%s", folders[file->folder], id, file->source + file->suffix);
            if (safe_name(target, NULL) == SAFE_NAME_ABSENT) continue;
            if (file->unhashed) {
                if (!copy_progress((unsigned)i, (unsigned)family->count)) { free(pending); return false; }
                file->known = hash_source(file);
                if (!file->known) { listed = false; continue; }
                if (original_matches(file, old)) continue;
            }
            changed = true;
        }
    }
    free(pending);
    if (changed) {
        if (listed && plan_settle(family, selected, &count, &checksum))
            return choose_version(complete, id, cart, family, selected, checksum, 0, preferred);
        return !legacy_closing;
    }
    if (selected && !receipt_write(decision, family, selected, id, 0)) return play_without_battery();
    if (!launch_step(GBA_STEP_PLAN)) return false;
    bool conflict = false;
    bool copied = copy_family(family, selected, id, cart, NULL, &unreadable, &conflict);
    /* The checksums the copy did not read: only when a receipt or a fork needs them. */
    bool verified = !legacy_closing && listed && (conflict || (copied && !deferred)) &&
        plan_settle(family, selected, &count, &checksum);
    if (legacy_closing) {
        /* Closed: what was copied is recorded, so the next launch resumes; nothing is asked. */
        if (selected) receipt_write(decision, family, selected, id, 0);
        return false;
    }
    if (verified && conflict)
        return choose_version(complete, id, cart, family, selected, checksum, 0, preferred);
    if (verified && copied && !deferred) {
        receipt_write(complete, family, selected, id, 0);
    } else if (selected) {
        receipt_write(decision, family, selected, id, 0);
    }
    return !unreadable || play_without_battery();
}

static bool revisit(const char *path, const char *complete, const gba_cart_id *cart, legacy_family *family,
    const legacy_receipt *old, char preferred[GBA_ID_LEN])
{
    strcpy(preferred, old->preferred);
    memcpy(family->name, old->names, sizeof(family->name));
    /* The adopted save is in place; part of the old progress may not be.
     * Every way of starting without it asks first. */
    for (unsigned i = 0; i < sizeof(folders) / sizeof(*folders); i++)
        if (!scan_folder(family, i, NULL)) return play_without_battery();
    if (!launch_step(GBA_STEP_FOLDERS)) return false;
    /* The older app may create a naming family that was absent when the
     * receipt was written. Apply the same ownership check to those files. */
    family->choices &= ~old->selected;
    unsigned added = 0;
    bool deferred = false;
    if (family->choices) {
        family_selection choice = select_families(path, cart, family, &added, &deferred);
        if (choice != FAMILY_SELECTED) return choice == FAMILY_RETRY && play_without_battery();
        for (unsigned i = 0; i < GBA_LEGACY_NEW; i++) {
            claim_result claim = added & (1u << i) ? claim_family(family->name[i], cart, true) : CLAIM_OURS;
            if (claim != CLAIM_OURS) return claim == CLAIM_OTHER || play_without_battery();
        }
    }
    unsigned selected = old->selected | added;
    if (!selected) return true;
    uint32_t count, checksum;
    if (!plan_inventory(family, selected, old, false) || !plan_settle(family, selected, &count, &checksum)) return true;
    if (!added && same_contents(family, old, count)) {
        /* Keep a newer timestamp only after verifying the digest. */
        for (size_t i = 0; i < family->count; i++) {
            const legacy_file *file = &family->files[i];
            const legacy_file *before = prior_file(old, file);
            if (before && file->stamp != before->stamp) {
                receipt_write(complete, family, old->selected, preferred, old->generation);
                break;
            }
        }
        return true;
    }
    return choose_version(complete, preferred, cart, family, selected, checksum, old->generation, preferred);
}


bool gba_legacy_import(const char *path, const char *id, const gba_cart_id *cart, char preferred[GBA_ID_LEN])
{
    if (gba_cart_loose_header(cart->header)) { strcpy(preferred, id); return true; }
    char decision[512], complete[512];
    legacy_closing = false;
    snprintf(decision, sizeof(decision), SAVES "/%s.import-plan", id);
    receipt_path(complete, id);
    strcpy(preferred, id);
    legacy_family family = {0};
    receipt_names records;
    safe_name_t status;
    legacy_receipt *old = receipt_read(complete, decision, &records, &status);
    bool ok = launch_step(GBA_STEP_RECEIPT) &&
        (records.scan_failed ? play_without_battery() : old ? revisit(path, complete, cart, &family, old, preferred) :
        status != SAFE_NAME_ABSENT ||
        run_import(path, id, cart, decision, complete, records.plans, &family, preferred));
    free(old);
    free(family.files);
    return ok && !legacy_closing && launch_step(GBA_STEP_IMPORTED);
}

/* Home's Continue card before the first launch after an update from 0.9.4.
 * Read-only and cheap: a 0.9.4 Continue point whose header names this
 * cartridge (and, for a raw file, its size). It may belong to a cartridge
 * with the same header; the launch still verifies the cartridge, adopts the
 * old family and asks whose it is when it is shared. */
static PSX3D_COLD bool legacy_continue_at(const char *base, const unsigned char header[192],
    uint64_t rom_bytes, uint32_t *saved)
{
    uint32_t identity = (uint32_t)crc32(0, header, 192);
    for (safe_source_t from = SAFE_CURRENT; from <= SAFE_TEMP; from++) {
        char path[SAFE_PATH_CAP];
        bb_state_header h;
        if (!safe_candidate_path(path, base, from)) return false;
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        bool ok = fread(&h, 1, sizeof(h), f) == sizeof(h);
        if (fclose(f)) ok = false;
        if (!ok || memcmp(h.magic, "BBGBAST1", 8) || h.version != 1 || !h.bytes || h.identity != identity ||
            (rom_bytes && h.content_bytes != rom_bytes)) continue;
        if (saved) {
            struct stat st;
            *saved = gba_state_time(path);
            if (!*saved && !stat(path, &st)) *saved = (uint32_t)gba_sd_date(gba_sd_stamp(path, &st));
        }
        return true;
    }
    return false;
}

/* An old family another cartridge has already claimed is that cartridge's
 * Continue, not this one's: Home skips it. (A cartridge without a remembered
 * identity has not claimed anything itself.) */
static PSX3D_COLD bool claimed_elsewhere(const char *family)
{
    const gba_cart_id nobody = {0};
    return claim_family(family, &nobody, false) == CLAIM_OTHER;
}

static PSX3D_COLD bool family_continue(const char *family, const unsigned char header[192],
    uint64_t rom_bytes, uint32_t *saved)
{
    char base[512];
    return snprintf(base, sizeof(base), "%s/%s.state10", folders[STATES], family) < (int)sizeof(base) &&
        legacy_continue_at(base, header, rom_bytes, saved) && !claimed_elsewhere(family);
}

/* Home asks on every visit until the game is launched: keep the answer for
 * the session. Any GBA launch can claim or adopt an old family, so it starts
 * a new epoch; a changed cartridge file changes the key. */
static unsigned peek_epoch;
static struct { char path[512]; uint64_t size, stamp; unsigned epoch; bool valid, found; uint32_t saved; } peek;

void gba_legacy_continue_forget(void)
{
    __atomic_add_fetch(&peek_epoch, 1, __ATOMIC_RELEASE);
}

static PSX3D_COLD bool continue_search(const char *path, const struct stat *st, uint32_t *saved,
    bool (*cancel)(void *), void *arg)
{
    unsigned char header[192];
    char name[256], key[GBA_ID_LEN];
    if (!gba_cart_header(path, header) || gba_cart_loose_header(header) || !owned_name(path, name)) return false;
    const char *dot = strrchr(path, '.');
    uint64_t rom_bytes = dot && !strcasecmp(dot, ".gba") ? (uint64_t)st->st_size : 0;
    if (!reserved_name(name) && family_continue(name, header, rom_bytes, saved)) return true;
    /* The sampled and full-CRC families: gbs-CODE-xxxxxxxx and gba-CODE-xxxxxxxx. */
    gba_saveid_header(header, 0, key);
    DIR *dir = opendir(folders[STATES]);
    if (!dir) return false;
    bool found = false;
    for (struct dirent *e; !found && (e = readdir(dir));) {
        if (cancel && cancel(arg)) break;
        size_t n = strlen(e->d_name);
        if (n != 17 + 8 || (strncmp(e->d_name, "gba-", 4) && strncmp(e->d_name, "gbs-", 4)) ||
            memcmp(e->d_name + 4, key + 4, 5) || strcmp(e->d_name + 17, ".state10")) continue;
        char family[18];
        memcpy(family, e->d_name, 17);
        family[17] = 0;
        found = family_continue(family, header, rom_bytes, saved);
    }
    closedir(dir);
    return found;
}

PSX3D_COLD bool gba_legacy_continue_peek(const char *path, uint32_t *saved, bool (*cancel)(void *), void *arg)
{
    struct stat st;
    if (stat(path, &st) || strlen(path) >= sizeof(peek.path)) return false;
    uint64_t stamp = gba_sd_stamp(path, &st);
    unsigned epoch = __atomic_load_n(&peek_epoch, __ATOMIC_ACQUIRE);
    if (peek.valid && peek.epoch == epoch && peek.size == (uint64_t)st.st_size && peek.stamp == stamp &&
        !strcmp(peek.path, path)) {
        if (peek.found && saved) *saved = peek.saved;
        return peek.found;
    }
    uint32_t when = 0;
    bool found = continue_search(path, &st, &when, cancel, arg);
    if (cancel && cancel(arg)) return false;   /* an interrupted search is not an answer */
    peek.valid = false;
    snprintf(peek.path, sizeof(peek.path), "%s", path);
    peek.size = (uint64_t)st.st_size;
    peek.stamp = stamp;
    peek.epoch = epoch;
    peek.found = found;
    peek.saved = when;
    peek.valid = true;
    if (found && saved) *saved = when;
    return found;
}

bool gba_legacy_complete(const char *id)
{
    char path[512];
    receipt_path(path, id);
    receipt_names records;
    safe_name_t status;
    legacy_receipt *r = receipt_read(path, NULL, &records, &status);
    bool ok = r != NULL;
    free(r);
    return ok;
}

bool gba_legacy_preferred(const char *id, char preferred[GBA_ID_LEN])
{
    char path[512];
    receipt_path(path, id);
    receipt_names records;
    safe_name_t status;
    legacy_receipt *r = receipt_read(path, NULL, &records, &status);
    if (!r) return false;
    strcpy(preferred, r->preferred);
    free(r);
    return true;
}

/* 1 when the replaced cartridge may still be in the library (an unread one
 * counts: its progress then stays where it is), 0 when it is gone, -1 on error. */
static int previous_in_library(const char *path, const gba_cart_id *previous)
{
    char key[GBA_ID_LEN];
    gba_saveid_header(previous->header, 0, key);
    peer_work work = {.budget = PEER_FULL_CHECKS};
    const gba_peer_filter filter = {.code = key + 4};
    for (unsigned pass = 0; pass < 2; pass++) {
        for (gba_peer_cursor cursor = {0};;) {
            gba_legacy_game peer;
            int found = library_entry(path, &filter, &cursor, &peer);
            if (found < 0) return found;
            if (!found) break;
            if (!strcasecmp(path, peer.path) || memcmp(peer.code, key + 4, 4) || loose_peer(&peer)) continue;
            if (!pass) { work.total++; continue; }
            gba_cart_id cart;
            peer_result known = peer_identity(peer.path, &work, &cart);
            if (known == PEER_CLOSING || known == PEER_FAILED) return -1;
            if (known == PEER_UNCHECKED || !memcmp(cart.digest, previous->digest, sizeof(cart.digest))) return 1;
        }
    }
    return 0;
}

bool gba_legacy_replace(const char *path, const char *id, const gba_cart_id *cart, const gba_cart_id *previous)
{
    if (gba_cart_loose_header(cart->header) || gba_cart_loose_header(previous->header)) return true;   /* nothing carried over */
    char owner[GBA_ID_LEN];
    unsigned char digest[GBA_DIGEST_BYTES];
    if (gba_legacy_complete(id)) return true;
    if (!gba_saveid_preferred(previous, owner) || !gba_saveid_owner(owner, digest) ||
        memcmp(digest, previous->digest, sizeof(digest))) return false;
    int found = previous_in_library(path, previous);
    if (found) return found > 0;
    legacy_family family = {0};
    unsigned selected = 1u << GBA_LEGACY_FULL;
    strcpy(family.name[GBA_LEGACY_FULL], owner);
    bool unreadable = false, conflict = false;
    bool ok = scan_families(&family, &unreadable) &&
        plan_inventory(&family, selected, NULL, true) &&
        copy_family(&family, selected, id, cart, previous, &unreadable, &conflict);
    free(family.files);
    return ok;
}
