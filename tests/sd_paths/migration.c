#include "../common/sd_mkdir.h"
#include "../common/fat_card.h"
#include "bb_paths.h"
#include "bb_registry.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define TEXTURE "Pokémon.cv2"
#define OLD_TEXTURE BBP_COVERS_DIR "/gba/" TEXTURE
#define NEW_TEXTURE BBP_COVER_CACHE_DIR "/gba/" TEXTURE
#define LEGACY_TEXTURE BBP_COVERS_DIR "/shape.cv2"
#define NEW_LEGACY_TEXTURE BBP_COVER_CACHE_DIR "/shape.cv2"

static bool fail_once, trace_io, count_all, fail_realloc;
static int open_dirs;
static unsigned source_stats, target_stats, opens, reads, closes, moves;
static unsigned total_stats, total_failed_stats, total_opendirs, total_readdirs, total_opens, total_renames, total_mkdirs;
static size_t max_realloc_bytes;
static unsigned stop_after_renames;
static unsigned readdir_fail_after, readdir_seen;
static DIR *readdir_fail_dir;
static const char *readdir_fail_path;
static const char *race_open_trigger, *race_create_path, *race_create_data;
static FILE *traced;
static const char *vanish_dir;       /* a legacy folder whose first candidate (a "b_" name) is removed when it is opened the second time */
static unsigned vanish_opens;
static char vanish_name[300];
static DIR *vanish_scan;

static void reset_counts(void)
{
	total_stats = total_failed_stats = total_opendirs = total_readdirs = total_opens = total_renames = total_mkdirs = 0;
	max_realloc_bytes = 0;
}

void *__real_realloc(void *ptr, size_t size);
void *__wrap_realloc(void *ptr, size_t size)
{
	if (count_all && size > max_realloc_bytes) max_realloc_bytes = size;
	if (fail_realloc) {
		errno = ENOMEM;
		return NULL;
	}
	return __real_realloc(ptr, size);
}

DIR *__real_opendir(const char *path);
DIR *__wrap_opendir(const char *path)
{
	DIR *d = __real_opendir(path);
	if (d && vanish_dir && !strcmp(path, vanish_dir)) {
		vanish_scan = d;
		if (++vanish_opens == 2 && vanish_name[0]) {   /* between two batches an already counted file goes away */
			char gone[512];
			snprintf(gone, sizeof gone, "%s/%s", vanish_dir, vanish_name);
			assert(!unlink(gone));
		}
	}
	if (d) {
		open_dirs++;
		if (readdir_fail_path && !strcmp(path, readdir_fail_path)) {
			readdir_fail_dir = d;
			readdir_seen = 0;
		}
	}
	if (count_all) total_opendirs++;
	return d;
}

int __real_closedir(DIR *dir);
int __wrap_closedir(DIR *dir)
{
	assert(open_dirs > 0);
	open_dirs--;
	if (dir == readdir_fail_dir) readdir_fail_dir = NULL;
	return __real_closedir(dir);
}

int __real_stat(const char *path, struct stat *st);
int __wrap_stat(const char *path, struct stat *st)
{
	if (count_all) total_stats++;
	if (trace_io && !strcmp(path, OLD_TEXTURE)) source_stats++;
	if (trace_io && !strcmp(path, NEW_TEXTURE)) target_stats++;
	int rc = __real_stat(path, st);
	if (count_all && rc) total_failed_stats++;
	return rc;
}

int __wrap_mkdir(const char *path, mode_t mode)
{
	if (count_all) total_mkdirs++;
	return test_sd_mkdir(path, mode);
}

struct dirent *__real_readdir(DIR *dir);
struct dirent *__wrap_readdir(DIR *dir)
{
	if (count_all) total_readdirs++;
	if (dir == readdir_fail_dir && readdir_fail_after && ++readdir_seen > readdir_fail_after) {
		errno = EIO;
		return NULL;
	}
	struct dirent *entry = __real_readdir(dir);
	if (entry && dir == vanish_scan && vanish_opens == 1 && !vanish_name[0] && !strncmp(entry->d_name, "b_", 2))
		snprintf(vanish_name, sizeof vanish_name, "%s", entry->d_name);
	if (entry && !strcmp(entry->d_name, "shape.cv2")) entry->d_type = DT_UNKNOWN;
	return entry;
}

FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode)
{
	if (count_all) total_opens++;
	if (race_open_trigger && !strcmp(path, race_open_trigger)) {
		const char *dst = race_create_path, *body = race_create_data;
		race_open_trigger = NULL;
		FILE *w = __real_fopen(dst, "wb");
		assert(w && fputs(body, w) >= 0 && !fclose(w));
	}
	FILE *f = __real_fopen(path, mode);
	if (trace_io && !strcmp(path, OLD_TEXTURE)) {
		opens++;
		traced = f;
	}
	return f;
}

size_t __real_fread(void *buf, size_t size, size_t count, FILE *f);
size_t __wrap_fread(void *buf, size_t size, size_t count, FILE *f)
{
	if (f == traced) reads++;
	return __real_fread(buf, size, count, f);
}

int __real_fclose(FILE *f);
int __wrap_fclose(FILE *f)
{
	if (f == traced) {
		closes++;
		traced = NULL;
	}
	return __real_fclose(f);
}

int __real_rename(const char *from, const char *to);
int __wrap_rename(const char *from, const char *to)
{
	/* Never mutate a directory while iterating readdir() on any open directory. */
	assert(open_dirs == 0);
	if (count_all) total_renames++;
	if (trace_io && !strcmp(to, NEW_TEXTURE)) moves++;
	if (fail_once && !strcmp(to, BBP_LIBRARY_TXT_FILE)) {
		fail_once = false;
		errno = EIO;
		return -1;
	}
	return __real_rename(from, to);
}

static bool stop_after_budget(void)
{
	return stop_after_renames && total_renames >= stop_after_renames;
}

static const char *const extensions[] = {".gba", NULL};
static const bb_system_t gba = {.id="gba", .extensions=extensions};
const bb_system_t *const bb_systems[] = {&gba};
const unsigned bb_system_count = 1;

bool bb_system_extension(const bb_system_t *system, const char *path)
{
	assert(system == &gba);
	const char *ext = strrchr(path, '.');
	return ext && !strcmp(ext, extensions[0]);
}

static void put(const char *path, const char *data)
{
	FILE *f = fopen(path, "wb");
	assert(f && fputs(data, f) >= 0 && !fclose(f));
}

static void check(const char *path, const char *expected)
{
	FILE *f = fopen(path, "rb");
	char bytes[64];
	assert(f);
	size_t n = fread(bytes, 1, sizeof bytes, f);
	assert(!ferror(f) && !fclose(f));
	assert(n == strlen(expected) && !memcmp(bytes, expected, n));
}

static void card_root(void)
{
	assert(!__real_mkdir("sdmc:", 0700) && !test_mkdir("sdmc:/3ds", 0700) && !test_mkdir(BBP_ROOT, 0700));
}

static void fixture(void)
{
	card_root();
	assert(!test_mkdir(BBP_SAVES_DIR, 0700) && !test_mkdir(BBP_STATES_DIR, 0700) && !test_mkdir(BBP_CHEATS_DIR, 0700));
	assert(!test_mkdir(BBP_BIOS_DIR, 0700) && !test_mkdir(BBP_PRESETS_DIR, 0700));
	assert(!test_mkdir(BBP_ROOT "/m3u", 0700) && !test_mkdir(BBP_LEGACY_LOGOS_DIR, 0700));
	assert(!test_mkdir(BBP_COVERS_DIR, 0700) && !test_mkdir(BBP_COVERS_DIR "/gba", 0700));
	assert(!test_mkdir(BBP_LEGACY_CACHE_DIR, 0700) && !test_mkdir(BBP_LEGACY_CACHE_DIR "/gba", 0700));
	assert(!test_mkdir(BBP_LEGACY_CACHE_DIR "/gba-id", 0700));
	assert(!test_mkdir(BBP_CACHE_DIR, 0700));
	put(BBP_LEGACY_LIBRARY_INDEX, "old index");
	put(BBP_LIBRARY_INDEX_FILE, "newer index");
	put(BBP_LEGACY_LIBRARY_INDEX ".bak", "stale index");
	put(BBP_LEGACY_LIBRARY_TXT, "old list");
	put(BBP_LEGACY_LAST_PICTURE, "user picture file");
	put(BBP_LEGACY_LAST_PICTURE ".bak", "BBLP last picture backup");
	put(BBP_LEGACY_SHELF_GRAIN, "shelf grain");
	put(BBP_LEGACY_SHELF_BOXES, "shelf boxes");
	put(BBP_LEGACY_COVERS_STATE, "user cover state");
	put(BBP_LEGACY_COVERS_STATE ".tmp", "#boxart 9");
	put(BBP_LEGACY_COVERS_THUMBS, "user thumb pack");
	put(BBP_LEGACY_COVERS_THUMBS ".bak", "PTH1 thumb pack");
	put(BBP_COVERS_DIR "/Pokémon.png", "own cover");
	put(BBP_COVERS_DIR "/gba/Pokémon.png", "own cartridge cover");
	put(OLD_TEXTURE, "PCV2 cached texture");
	assert(!test_mkdir(LEGACY_TEXTURE, 0700));
	assert(!test_mkdir(BBP_COVERS_DIR "/dir.cv2", 0700));
	put(BBP_COVERS_DIR "/mix.cv2.BAK", "PCV2 recovery texture");
	put(BBP_COVERS_DIR "/handmade.cv2", "unexpected format");
	put(BBP_COVERS_DIR "/gba/old.bin", "unmarked texture kept");
	put(BBP_COVERS_DIR "/gba/spines.pk.bak", "SPK2 shelf backup");
	put(BBP_COVERS_DIR "/gba/1234567890abcdef.slg2-none", "SLG2 marker");
	put(BBP_LEGACY_CACHE_DIR "/gba/ef8e392481e339f7.gba", "cached cartridge");
	put(BBP_LEGACY_CACHE_DIR "/gba/ef8e392481e339f7.gba.meta", "cartridge metadata");
	put(BBP_LEGACY_CACHE_DIR "/gba/abcdef0123456789.gba", "my cartridge");
	put(BBP_LEGACY_CACHE_DIR "/gba/1234567890abcdef.gba", "another cartridge");
	put(BBP_LEGACY_CACHE_DIR "/gba/1234567890abcdef.gba.meta", "unrelated metadata");
	put(BBP_LEGACY_CACHE_DIR "/gba-id/1234567890abcdef.hint-v2", "hint");
	put(BBP_SAVES_DIR "/Pokémon.sav", "battery");
	put(BBP_STATES_DIR "/Pokémon.sta", "continue");
	put(BBP_CHEATS_DIR "/Pokémon.cht", "own cheats");
	put(BBP_BIOS_DIR "/gba_bios.bin", "own BIOS");
	put(BBP_PRESETS_DIR "/own.ini", "own preset");
	put(BBP_SWITCHES_FILE, "nonet");
	put(BBP_ROOT "/m3u/Old.m3u", "/roms/one.chd\n/roms/two.chd\n");
	put(BBP_LEGACY_LOGOS_DIR "/gba.png", "local mark");
	put(BBP_LEGACY_LOG_FILE, "old log");
}

static void populated_card(void)
{
	fixture();
	/* Boot pass moves only singletons + spines.pk and leaves per-file covers for background. */
	fail_once = trace_io = true;
	assert(!bbp_storage_prepare());
	trace_io = false;
	assert(!fail_once && bbp_storage_migration_pending() && access(BBP_STORAGE_STAMP_DIR, F_OK));
	assert(!source_stats && !target_stats && !opens && !reads && !closes && !moves);
	check(BBP_LEGACY_LIBRARY_TXT, "old list");
	assert(access(BBP_LIBRARY_TXT_FILE, F_OK));
	check(BBP_SHELF_DIR "/gba/spines.pk.bak", "SPK2 shelf backup");

	/* First background pass hits a singleton failure, always stats destination before and after magic check. */
	fail_once = trace_io = true;
	assert(bbp_storage_finish_background(NULL) == BB_STORAGE_ERROR);
	trace_io = false;
	assert(!fail_once && bbp_storage_migration_pending() && access(BBP_STORAGE_STAMP_DIR, F_OK));
	assert(!source_stats && target_stats == 2 && opens == 1 && reads == 1 && closes == 1 && moves == 1);
	check(BBP_LEGACY_LIBRARY_TXT, "old list");
	assert(access(BBP_LIBRARY_TXT_FILE, F_OK));

	/* Second background pass sees existing NEW_TEXTURE via stat(to) and keeps it without opening OLD_TEXTURE. */
	put(OLD_TEXTURE, "PCV2 stale replacement");
	trace_io = true;
	assert(bbp_storage_finish_background(NULL) == BB_STORAGE_DONE);
	trace_io = false;
	/* (the final check before the stamp looks at the destination once more: one more stat, nothing opened) */
	assert(!source_stats && target_stats == 4 && opens == 1 && reads == 1 && closes == 1 && moves == 1);
	assert(!bbp_storage_migration_pending() && !access(BBP_STORAGE_STAMP_DIR, F_OK));
	check(BBP_LIBRARY_INDEX_FILE, "newer index");
	check(BBP_LEGACY_LIBRARY_INDEX, "old index");
	check(BBP_LEGACY_LIBRARY_INDEX ".bak", "stale index");
	assert(access(BBP_LIBRARY_INDEX_FILE ".bak", F_OK));
	check(BBP_LIBRARY_TXT_FILE, "old list");
	check(BBP_LAST_PICTURE_FILE ".bak", "BBLP last picture backup");
	check(BBP_SHELF_GRAIN_FILE, "shelf grain");
	check(BBP_SHELF_BOXES_FILE, "shelf boxes");
	check(BBP_COVERS_THUMBS_FILE ".bak", "PTH1 thumb pack");
	check(BBP_LEGACY_LAST_PICTURE, "user picture file");
	check(BBP_LEGACY_COVERS_STATE, "user cover state");
	check(BBP_COVERS_STATE_FILE ".tmp", "#boxart 9");
	check(BBP_LEGACY_COVERS_THUMBS, "user thumb pack");
	assert(access(BBP_LAST_PICTURE_FILE, F_OK) && access(BBP_COVERS_STATE_FILE, F_OK) &&
		access(BBP_COVERS_THUMBS_FILE, F_OK));
	check(NEW_TEXTURE, "PCV2 cached texture");
	check(OLD_TEXTURE, "PCV2 stale replacement");
	check(BBP_COVER_CACHE_DIR "/mix.cv2.BAK", "PCV2 recovery texture");
	assert(!access(LEGACY_TEXTURE, F_OK) && access(NEW_LEGACY_TEXTURE, F_OK));
	assert(!access(BBP_COVERS_DIR "/dir.cv2", F_OK) && access(BBP_COVER_CACHE_DIR "/dir.cv2", F_OK));
	check(BBP_SHELF_DIR "/gba/spines.pk.bak", "SPK2 shelf backup");
	check(BBP_SHELF_DIR "/gba/1234567890abcdef.slg2-none", "SLG2 marker");
	check(BBP_CACHE_DIR "/gba/ef8e392481e339f7.gba", "cached cartridge");
	check(BBP_CACHE_DIR "/gba/ef8e392481e339f7.gba.meta", "cartridge metadata");
	check(BBP_CACHE_DIR "/gba-id/1234567890abcdef.hint-v2", "hint");
	assert(access(BBP_LEGACY_LAST_PICTURE ".bak", F_OK));
	assert(access(BBP_LEGACY_LIBRARY_TXT, F_OK) && access(BBP_DEV_DIR, F_OK));
	assert(!access(BBP_LOGS_DIR, F_OK));
	check(BBP_COVERS_DIR "/Pokémon.png", "own cover");
	check(BBP_COVERS_DIR "/gba/Pokémon.png", "own cartridge cover");
	check(BBP_COVERS_DIR "/handmade.cv2", "unexpected format");
	check(BBP_COVERS_DIR "/gba/old.bin", "unmarked texture kept");
	check(BBP_LEGACY_CACHE_DIR "/gba/abcdef0123456789.gba", "my cartridge");
	check(BBP_LEGACY_CACHE_DIR "/gba/1234567890abcdef.gba", "another cartridge");
	check(BBP_LEGACY_CACHE_DIR "/gba/1234567890abcdef.gba.meta", "unrelated metadata");
	/* Not adopted into the new cache on a case-sensitive card. On FAT "cache" and "Cache" are one folder, so the file
	 * is seen under both names and the cache reader's metadata check is what keeps it from being used. */
	struct stat legacy_cache, new_cache;
	bool one_cache_folder = !stat(BBP_LEGACY_CACHE_DIR, &legacy_cache) && !stat(BBP_CACHE_DIR, &new_cache) &&
		legacy_cache.st_ino == new_cache.st_ino && legacy_cache.st_dev == new_cache.st_dev;
	assert(one_cache_folder || access(BBP_CACHE_DIR "/gba/1234567890abcdef.gba", F_OK));
	check(BBP_SAVES_DIR "/Pokémon.sav", "battery");
	check(BBP_STATES_DIR "/Pokémon.sta", "continue");
	check(BBP_CHEATS_DIR "/Pokémon.cht", "own cheats");
	check(BBP_BIOS_DIR "/gba_bios.bin", "own BIOS");
	check(BBP_PRESETS_DIR "/own.ini", "own preset");
	check(BBP_SWITCHES_FILE, "nonet");
	check(BBP_ROOT "/m3u/Old.m3u", "/roms/one.chd\n/roms/two.chd\n");
	check(BBP_LEGACY_LOGOS_DIR "/gba.png", "local mark");
	check(BBP_LEGACY_LOG_FILE, "old log");
	put(BBP_LEGACY_LIBRARY_TXT, "later downgrade cache");
	bbp_storage_prepare();
	assert(!bbp_storage_migration_pending());
	check(BBP_LEGACY_LIBRARY_TXT, "later downgrade cache");
	check(BBP_LIBRARY_TXT_FILE, "old list");
}

/* The first-boot benchmark: 74 failed stat() calls, one per old file name that is not there, before the first picture.
 * A card that never had the old layout needs the stamp's one probe and one listing of the app folder, nothing opened
 * or renamed; a second start the same, and no folder made. */
static void fresh_counts(bool made_by_prepare)
{
	reset_counts();
	count_all = true;
	assert(bbp_storage_prepare());
	count_all = false;
	assert(total_failed_stats == 1 && total_stats == 1);   /* the stamp's */
	assert(total_opendirs == (made_by_prepare ? 2u : 1u));   /* the app folder (before it exists, and after) */
	assert(total_opens == 0 && total_renames == 0);
	assert(total_mkdirs <= 12);   /* the folders a start needs and the stamp, each made once */
	assert(!bbp_storage_migration_pending());
	assert(!access(BBP_STORAGE_STAMP_DIR, F_OK));
	assert(!access(BBP_SHELF_DIR, F_OK) && !access(BBP_COVER_CACHE_DIR, F_OK) && !access(BBP_LOGOS_DIR, F_OK));
	assert(!access(BBP_LOGS_DIR, F_OK) && !access(BBP_BIOS_DIR, F_OK) && !access(BBP_SAVES_DIR, F_OK) &&
		!access(BBP_STATES_DIR, F_OK));
	reset_counts();
	count_all = true;
	assert(!bbp_storage_prepare());
	count_all = false;
	assert(!bbp_storage_migration_pending());
	assert(total_stats == 1 && total_failed_stats == 0 && total_opendirs == 1 && total_mkdirs == 0 &&
		total_opens == 0 && total_renames == 0);
}

static void fresh_card(void)
{
	card_root();   /* an app folder with nothing in it */
	fresh_counts(false);
}

static void bare_card(void)
{
	assert(!__real_mkdir("sdmc:", 0700) && !mkdir("sdmc:/3ds", 0700));   /* the 3ds folder and nothing of the app's */
	fresh_counts(true);
}

/* A root listing that fails must never lead to the migration stamp: a card with an old cache and a new Cache (two folders
 * on a case-sensitive card) and no old covers. The unreadable root hides the split, so neither the boot pass nor the
 * background pass may call the migration finished; the next clean start still moves the cartridge records. */
static void unreadable_root_card(void)
{
	card_root();
	assert(!mkdir(BBP_SAVES_DIR, 0700) && !mkdir(BBP_STATES_DIR, 0700) && !mkdir(BBP_BIOS_DIR, 0700));
	assert(!mkdir(BBP_LEGACY_CACHE_DIR, 0700) && !mkdir(BBP_LEGACY_CACHE_DIR "/gba", 0700));
	if (mkdir(BBP_CACHE_DIR, 0700)) {   /* FAT: "cache" and "Cache" are one folder, so this split cannot exist */
		assert(errno == EEXIST && test_one_folder(BBP_LEGACY_CACHE_DIR, BBP_CACHE_DIR));
		return;
	}
	put(BBP_LEGACY_CACHE_DIR "/gba/ef8e392481e339f7.gba", "cached cartridge");
	put(BBP_LEGACY_CACHE_DIR "/gba/ef8e392481e339f7.gba.meta", "cartridge metadata");
	readdir_fail_path = BBP_ROOT;
	readdir_fail_after = 1;
	assert(!bbp_storage_prepare());   /* the root cannot be listed at boot */
	assert(bbp_storage_migration_pending() && access(BBP_STORAGE_STAMP_DIR, F_OK));
	assert(bbp_storage_finish_background(NULL) != BB_STORAGE_DONE);   /* nor in the background */
	assert(bbp_storage_migration_pending() && access(BBP_STORAGE_STAMP_DIR, F_OK));
	assert(access(BBP_CACHE_DIR "/gba/ef8e392481e339f7.gba", F_OK));
	readdir_fail_path = NULL;
	readdir_fail_after = 0;
	bbp_storage_prepare();   /* the next clean start finds the split and still does the move */
	assert(bbp_storage_migration_pending());
	assert(bbp_storage_finish_background(NULL) == BB_STORAGE_DONE && !bbp_storage_migration_pending());
	check(BBP_CACHE_DIR "/gba/ef8e392481e339f7.gba", "cached cartridge");
	assert(!access(BBP_STORAGE_STAMP_DIR, F_OK));
}

/* A folder the app root has under another spelling (`logs` for `Logs`): on a case-sensitive card the later open needs
 * the canonical one, so it is made as before; the console's FAT answers "exists". */
static void other_spelling_card(void)
{
	card_root();
	assert(!mkdir(BBP_ROOT "/logs", 0700) && !mkdir(BBP_ROOT "/SAVES", 0700) && !mkdir(BBP_BIOS_DIR, 0700));
	bbp_storage_prepare();
	assert(!access(BBP_LOGS_DIR, F_OK) && !access(BBP_SAVES_DIR, F_OK) && !access(BBP_STATES_DIR, F_OK));
	assert(!access(BBP_ROOT "/logs", F_OK) && !access(BBP_ROOT "/SAVES", F_OK));   /* the other spellings stay as they were */
}

/* An old card that has only some of the old names (here the last picture among many saves, and a library list): each
 * is still found and adopted, however many entries the folder it sits in has. */
static void sparse_old_card(void)
{
	char path[512];
	card_root();
	assert(!mkdir(BBP_SAVES_DIR, 0700) && !mkdir(BBP_STATES_DIR, 0700));
	put(BBP_LEGACY_LIBRARY_TXT, "old list");
	for (unsigned i = 0; i < 100; i++) {
		snprintf(path, sizeof path, BBP_SAVES_DIR "/Game %03u.sav", i);
		put(path, "battery");
	}
	put(BBP_LEGACY_LAST_PICTURE, "BBLP last picture");
	bbp_storage_prepare();
	assert(!bbp_storage_migration_pending() && !access(BBP_STORAGE_STAMP_DIR, F_OK));
	check(BBP_LIBRARY_TXT_FILE, "old list");
	check(BBP_LAST_PICTURE_FILE, "BBLP last picture");
	assert(access(BBP_LEGACY_LAST_PICTURE, F_OK) && access(BBP_LEGACY_LIBRARY_TXT, F_OK));
}

/* Regression for the 627-cover 10-minute cold-boot stall: 700+ mixed files in covers/
 * and covers/gba/ must cost bounded O(1) boot syscalls, bound batch heap <= 8 KiB,
 * never mutate user PNGs, never rename while a directory handle is open, pause/resume cleanly. */
static void large_mixed_card(void)
{
	card_root();
	assert(!test_mkdir(BBP_COVERS_DIR, 0700) && !test_mkdir(BBP_COVERS_DIR "/gba", 0700));
	put(BBP_LEGACY_COVERS_THUMBS, "PTH1 thumbs");
	put(BBP_LEGACY_COVERS_STATE, "#boxart 9");
	put(BBP_COVERS_DIR "/gba/spines.pk", "SPK2 shelf");
	put(BBP_COVERS_DIR "/handmade.cv2", "not a cover");
	put(BBP_COVERS_DIR "/gba/old.bin", "legacy raw");

	char path[512], data[64];
	for (unsigned i = 0; i < 450; i++) {
		snprintf(path, sizeof path, BBP_COVERS_DIR "/ps1_%03u.cv2", i);
		snprintf(data, sizeof data, "PCV2 ps1-%03u", i);
		put(path, data);
	}
	for (unsigned i = 0; i < 150; i++) {
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/gba_%03u.cv2", i);
		snprintf(data, sizeof data, "PCV2 gba-%03u", i);
		put(path, data);
	}
	for (unsigned i = 0; i < 60; i++) {
		const char *ext = i < 20 ? ".slg3" : i < 40 ? ".slg2" : ".slg2-none";
		const char *sig = i < 20 ? "SLG3" : i < 40 ? "SLG2" : "SLG2 ";
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/%016x%s", 0x1000u + i, ext);
		snprintf(data, sizeof data, "%s logo-%02u", sig, i);
		put(path, data);
	}
	for (unsigned i = 0; i < 25; i++) {
		snprintf(path, sizeof path, BBP_COVERS_DIR "/user_ps1_%02u.png", i);
		snprintf(data, sizeof data, "PNG ps1-%02u", i);
		put(path, data);
	}
	for (unsigned i = 0; i < 15; i++) {
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/user_gba_%02u.png", i);
		snprintf(data, sizeof data, "PNG gba-%02u", i);
		put(path, data);
	}

	reset_counts();
	count_all = true;
	bbp_storage_prepare();
	count_all = false;

	unsigned boot_syscalls = total_stats + total_opens + total_renames + total_opendirs + total_readdirs;
	assert(bbp_storage_migration_pending() && access(BBP_STORAGE_STAMP_DIR, F_OK));
	assert(total_opendirs <= 2);
	assert(total_renames == 3); /* thumbs.pk, state.txt, gba/spines.pk */
	assert(boot_syscalls < 120);
	check(BBP_COVERS_THUMBS_FILE, "PTH1 thumbs");
	check(BBP_COVERS_STATE_FILE, "#boxart 9");
	check(BBP_SHELF_DIR "/gba/spines.pk", "SPK2 shelf");

	/* Cooperative pause after 15 renames must leave stamp absent and allow clean resume. */
	reset_counts();
	stop_after_renames = 15;
	count_all = true;
	assert(bbp_storage_finish_background(stop_after_budget) == BB_STORAGE_PAUSED);
	count_all = false;
	stop_after_renames = 0;
	assert(bbp_storage_migration_pending() && access(BBP_STORAGE_STAMP_DIR, F_OK));
	assert(total_renames == 15 && open_dirs == 0 && max_realloc_bytes <= 8192);

	/* Finish the remaining ~645 files in bounded <=8 KiB batches. */
	reset_counts();
	count_all = true;
	assert(bbp_storage_finish_background(NULL) == BB_STORAGE_DONE);
	count_all = false;
	assert(!bbp_storage_migration_pending() && !access(BBP_STORAGE_STAMP_DIR, F_OK));
	assert(open_dirs == 0 && max_realloc_bytes <= 8192);

	for (unsigned i = 0; i < 450; i++) {
		snprintf(path, sizeof path, BBP_COVER_CACHE_DIR "/ps1_%03u.cv2", i);
		snprintf(data, sizeof data, "PCV2 ps1-%03u", i);
		check(path, data);
	}
	for (unsigned i = 0; i < 150; i++) {
		snprintf(path, sizeof path, BBP_COVER_CACHE_DIR "/gba/gba_%03u.cv2", i);
		snprintf(data, sizeof data, "PCV2 gba-%03u", i);
		check(path, data);
	}
	for (unsigned i = 0; i < 60; i++) {
		const char *ext = i < 20 ? ".slg3" : i < 40 ? ".slg2" : ".slg2-none";
		const char *sig = i < 20 ? "SLG3" : i < 40 ? "SLG2" : "SLG2 ";
		snprintf(path, sizeof path, BBP_SHELF_DIR "/gba/%016x%s", 0x1000u + i, ext);
		snprintf(data, sizeof data, "%s logo-%02u", sig, i);
		check(path, data);
	}
	for (unsigned i = 0; i < 25; i++) {
		snprintf(path, sizeof path, BBP_COVERS_DIR "/user_ps1_%02u.png", i);
		snprintf(data, sizeof data, "PNG ps1-%02u", i);
		check(path, data);
		snprintf(path, sizeof path, BBP_COVER_CACHE_DIR "/user_ps1_%02u.png", i);
		assert(access(path, F_OK));
	}
	for (unsigned i = 0; i < 15; i++) {
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/user_gba_%02u.png", i);
		snprintf(data, sizeof data, "PNG gba-%02u", i);
		check(path, data);
		snprintf(path, sizeof path, BBP_COVER_CACHE_DIR "/gba/user_gba_%02u.png", i);
		assert(access(path, F_OK));
	}
	check(BBP_COVERS_DIR "/handmade.cv2", "not a cover");
	check(BBP_COVERS_DIR "/gba/old.bin", "legacy raw");
	printf("SD storage 700-file mixed card: boot_syscalls=%u (O(1)), max_batch_alloc=%zu B, background complete, 40 user PNGs untouched\n",
		boot_syscalls, max_realloc_bytes);
}

/* Destination written mid-migration (both before batch start and during fopen magic read)
 * must never be overwritten by a stale legacy file. */
static void concurrent_dest_no_clobber(void)
{
	card_root();
	assert(!test_mkdir(BBP_COVERS_DIR, 0700) && !test_mkdir(BBP_COVERS_DIR "/gba", 0700));
	put(BBP_COVERS_DIR "/gba/pre_written.cv2", "PCV2 stale pre");
	put(BBP_COVERS_DIR "/gba/mid_race.cv2", "PCV2 stale mid");
	put(BBP_COVERS_DIR "/gba/normal.cv2", "PCV2 normal move");

	bbp_storage_prepare();
	assert(bbp_storage_migration_pending());

	/* Simulate concurrent cover worker creating destination folder + files before and during migration. */
	assert(!test_mkdir(BBP_COVER_CACHE_DIR "/gba", 0700));
	put(BBP_COVER_CACHE_DIR "/gba/pre_written.cv2", "PCV2 fresh pre");
	race_open_trigger = BBP_COVERS_DIR "/gba/mid_race.cv2";
	race_create_path = BBP_COVER_CACHE_DIR "/gba/mid_race.cv2";
	race_create_data = "PCV2 fresh concurrent";

	assert(bbp_storage_finish_background(NULL) == BB_STORAGE_DONE);
	assert(!race_open_trigger && !bbp_storage_migration_pending() && !access(BBP_STORAGE_STAMP_DIR, F_OK));
	check(BBP_COVER_CACHE_DIR "/gba/pre_written.cv2", "PCV2 fresh pre");
	check(BBP_COVERS_DIR "/gba/pre_written.cv2", "PCV2 stale pre");
	check(BBP_COVER_CACHE_DIR "/gba/mid_race.cv2", "PCV2 fresh concurrent");
	check(BBP_COVERS_DIR "/gba/mid_race.cv2", "PCV2 stale mid");
	check(BBP_COVER_CACHE_DIR "/gba/normal.cv2", "PCV2 normal move");
	assert(access(BBP_COVERS_DIR "/gba/normal.cv2", F_OK));
}

/* readdir I/O error and realloc OOM mid-scan must never sweep user PNGs or write the layout stamp. */
static void error_and_oom_safety(void)
{
	card_root();
	assert(!test_mkdir(BBP_COVERS_DIR, 0700) && !test_mkdir(BBP_COVERS_DIR "/gba", 0700));
	char path[512], data[64];
	for (unsigned i = 0; i < 20; i++) {
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/ok_%02u.cv2", i);
		snprintf(data, sizeof data, "PCV2 ok-%02u", i);
		put(path, data);
	}
	for (unsigned i = 0; i < 10; i++) {
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/keep_%02u.png", i);
		snprintf(data, sizeof data, "PNG keep-%02u", i);
		put(path, data);
	}

	bbp_storage_prepare();
	assert(bbp_storage_migration_pending());

	/* Inject readdir error mid-directory. */
	readdir_fail_path = BBP_COVERS_DIR "/gba";
	readdir_fail_after = 5;
	assert(bbp_storage_finish_background(NULL) == BB_STORAGE_ERROR);
	readdir_fail_path = NULL;
	readdir_fail_after = 0;
	assert(bbp_storage_migration_pending() && access(BBP_STORAGE_STAMP_DIR, F_OK));
	for (unsigned i = 0; i < 10; i++) {
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/keep_%02u.png", i);
		snprintf(data, sizeof data, "PNG keep-%02u", i);
		check(path, data);
		snprintf(path, sizeof path, BBP_COVER_CACHE_DIR "/gba/keep_%02u.png", i);
		assert(access(path, F_OK));
	}

	/* Inject realloc OOM mid-scan. */
	fail_realloc = true;
	assert(bbp_storage_finish_background(NULL) == BB_STORAGE_ERROR);
	fail_realloc = false;
	assert(bbp_storage_migration_pending() && access(BBP_STORAGE_STAMP_DIR, F_OK));
	for (unsigned i = 0; i < 10; i++) {
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/keep_%02u.png", i);
		snprintf(data, sizeof data, "PNG keep-%02u", i);
		check(path, data);
	}

	/* Retry after transient errors clears everything and stamps. */
	assert(bbp_storage_finish_background(NULL) == BB_STORAGE_DONE);
	assert(!bbp_storage_migration_pending() && !access(BBP_STORAGE_STAMP_DIR, F_OK));
	for (unsigned i = 0; i < 20; i++) {
		snprintf(path, sizeof path, BBP_COVER_CACHE_DIR "/gba/ok_%02u.cv2", i);
		snprintf(data, sizeof data, "PCV2 ok-%02u", i);
		check(path, data);
	}
	for (unsigned i = 0; i < 10; i++) {
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/keep_%02u.png", i);
		snprintf(data, sizeof data, "PNG keep-%02u", i);
		check(path, data);
		snprintf(path, sizeof path, BBP_COVER_CACHE_DIR "/gba/keep_%02u.png", i);
		assert(access(path, F_OK));
	}
}

/* >64-file batched migration with 100 bad-magic .cv2 + 100 valid .cv2 + 40 user .png:
 * must terminate cleanly with bounded heap, move all 100 valid files, and keep all bad-magic and PNGs untouched. */
static void batched_bad_magic_card(void)
{
	card_root();
	assert(!test_mkdir(BBP_COVERS_DIR, 0700) && !test_mkdir(BBP_COVERS_DIR "/gba", 0700));
	char path[512], data[64];
	for (unsigned i = 0; i < 100; i++) {
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/bad_%03u.cv2", i);
		snprintf(data, sizeof data, "NOPE bad-%03u", i);
		put(path, data);
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/good_%03u.cv2", i);
		snprintf(data, sizeof data, "PCV2 good-%03u", i);
		put(path, data);
	}
	for (unsigned i = 0; i < 40; i++) {
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/art_%02u.png", i);
		snprintf(data, sizeof data, "PNG art-%02u", i);
		put(path, data);
	}

	bbp_storage_prepare();
	assert(bbp_storage_migration_pending());
	reset_counts();
	count_all = true;
	assert(bbp_storage_finish_background(NULL) == BB_STORAGE_DONE);
	count_all = false;
	assert(!bbp_storage_migration_pending() && !access(BBP_STORAGE_STAMP_DIR, F_OK));
	assert(open_dirs == 0 && max_realloc_bytes <= 8192 && total_renames == 100);

	for (unsigned i = 0; i < 100; i++) {
		snprintf(path, sizeof path, BBP_COVER_CACHE_DIR "/gba/good_%03u.cv2", i);
		snprintf(data, sizeof data, "PCV2 good-%03u", i);
		check(path, data);
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/bad_%03u.cv2", i);
		snprintf(data, sizeof data, "NOPE bad-%03u", i);
		check(path, data);
		snprintf(path, sizeof path, BBP_COVER_CACHE_DIR "/gba/bad_%03u.cv2", i);
		assert(access(path, F_OK));
	}
	for (unsigned i = 0; i < 40; i++) {
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/art_%02u.png", i);
		snprintf(data, sizeof data, "PNG art-%02u", i);
		check(path, data);
		snprintf(path, sizeof path, BBP_COVER_CACHE_DIR "/gba/art_%02u.png", i);
		assert(access(path, F_OK));
	}
}

/* More than 512 legacy names whose destination already exists (the old skip list was capped there): the migration
 * must still finish and write the stamp, move the few files that can move, and leave the occupied ones alone. */
static void many_occupied_card(void)
{
	card_root();
	assert(!mkdir(BBP_COVERS_DIR, 0700) && !mkdir(BBP_COVERS_DIR "/gba", 0700));
	char path[512], data[64];
	for (unsigned i = 0; i < 700; i++) {
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/occ_%04u.cv2", i);
		snprintf(data, sizeof data, "PCV2 old-%04u", i);
		put(path, data);
		if (i % 233 == 0) {
			snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/free_%04u.cv2", i);
			snprintf(data, sizeof data, "PCV2 free-%04u", i);
			put(path, data);
		}
	}
	bbp_storage_prepare();
	assert(bbp_storage_migration_pending());
	assert(!mkdir(BBP_COVER_CACHE_DIR "/gba", 0700));   /* the cover worker already wrote these names */
	for (unsigned i = 0; i < 700; i++) {
		snprintf(path, sizeof path, BBP_COVER_CACHE_DIR "/gba/occ_%04u.cv2", i);
		snprintf(data, sizeof data, "PCV2 new-%04u", i);
		put(path, data);
	}
	reset_counts();
	count_all = true;
	assert(bbp_storage_finish_background(NULL) == BB_STORAGE_DONE);
	count_all = false;
	assert(!bbp_storage_migration_pending() && !access(BBP_STORAGE_STAMP_DIR, F_OK));
	assert(open_dirs == 0 && max_realloc_bytes <= 8192 && total_renames == 4);
	for (unsigned i = 0; i < 700; i++) {
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/occ_%04u.cv2", i);
		snprintf(data, sizeof data, "PCV2 old-%04u", i);
		check(path, data);
		snprintf(path, sizeof path, BBP_COVER_CACHE_DIR "/gba/occ_%04u.cv2", i);
		snprintf(data, sizeof data, "PCV2 new-%04u", i);
		check(path, data);
		if (i % 233 == 0) {
			snprintf(path, sizeof path, BBP_COVER_CACHE_DIR "/gba/free_%04u.cv2", i);
			snprintf(data, sizeof data, "PCV2 free-%04u", i);
			check(path, data);
		}
	}
	/* A second start has nothing pending: no scan of the old folder again. */
	bbp_storage_prepare();
	assert(!bbp_storage_migration_pending());
}

/* A file that vanishes from the legacy folder between two batches throws the batches' positional skip off by one. The
 * migration may then miss a movable cover; it must not stamp itself finished while one is left. */
static void vanished_entry_card(unsigned trial)
{
	char path[512], data[64];
	card_root();
	assert(!mkdir(BBP_COVERS_DIR, 0700) && !mkdir(BBP_COVERS_DIR "/gba", 0700));
	for (unsigned i = 0; i < 120 + trial; i++) {
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/b_%03u.cv2", i);   /* blocked: the cache already has the name */
		put(path, "PCV2 old");
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/m_%03u.cv2", i);   /* movable */
		snprintf(data, sizeof data, "PCV2 m-%03u", i);
		put(path, data);
	}
	bbp_storage_prepare();
	assert(!mkdir(BBP_COVER_CACHE_DIR "/gba", 0700));   /* the cover worker already wrote the blocked names */
	for (unsigned i = 0; i < 120 + trial; i++) {
		snprintf(path, sizeof path, BBP_COVER_CACHE_DIR "/gba/b_%03u.cv2", i);
		put(path, "PCV2 new");
	}
	vanish_dir = BBP_COVERS_DIR "/gba";
	vanish_opens = 0;
	vanish_name[0] = 0;
	bb_storage_result res = bbp_storage_finish_background(NULL);
	vanish_dir = NULL;
	assert(vanish_opens >= 2);
	unsigned left = 0;
	for (unsigned i = 0; i < 120 + trial; i++) {
		snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/m_%03u.cv2", i);
		left += !access(path, F_OK);
	}
	/* stamped means nothing movable is left; a leftover means no stamp (and a later start finishes it) */
	assert((res == BB_STORAGE_DONE) == !access(BBP_STORAGE_STAMP_DIR, F_OK));
	assert(res != BB_STORAGE_DONE || left == 0);
	if (res != BB_STORAGE_DONE) {
		assert(left > 0 && bbp_storage_migration_pending());
		assert(bbp_storage_finish_background(NULL) == BB_STORAGE_DONE);   /* the next start: nothing vanishes, all moved */
		for (unsigned i = 0; i < 120 + trial; i++) {
			snprintf(path, sizeof path, BBP_COVERS_DIR "/gba/m_%03u.cv2", i);
			assert(access(path, F_OK));
		}
	}
}

int main(void)
{
	assert(!test_mkdir("populated", 0700) && !test_mkdir("fresh", 0700) && !mkdir("bare", 0700) && !mkdir("sparse", 0700) && !mkdir("unreadable", 0700) && !mkdir("spelling", 0700) &&
	       !mkdir("large_mixed", 0700) && !mkdir("race_dest", 0700) &&
	       !mkdir("err_oom", 0700) && !mkdir("bad_magic", 0700) && !mkdir("many_occupied", 0700));
	assert(!chdir("populated"));
	populated_card();
	assert(!chdir("../fresh"));
	fresh_card();
	assert(!chdir("../bare"));
	bare_card();
	assert(!chdir("../sparse"));
	sparse_old_card();
	assert(!chdir("../unreadable"));
	unreadable_root_card();
	assert(!chdir("../spelling"));
	other_spelling_card();
	assert(!chdir("../large_mixed"));
	large_mixed_card();
	assert(!chdir("../race_dest"));
	concurrent_dest_no_clobber();
	assert(!chdir("../err_oom"));
	error_and_oom_safety();
	assert(!chdir("../bad_magic"));
	batched_bad_magic_card();
	assert(!chdir("../many_occupied"));
	many_occupied_card();
	for (unsigned trial = 0; trial < 12; trial++) {
		char dir[32];
		snprintf(dir, sizeof dir, "../vanish_%u", trial);
		assert(!mkdir(dir, 0700) && !chdir(dir));
		vanished_entry_card(trial);
	}
	puts("SD storage: O(1) boot, no-clobber bounded-batch background migration, error/OOM & bad-magic safety PASS");
}
