/* Red-first test: bbp_family_blocked() MUST stop real production writes to Settings (config, bb_profile,
 * gba_settings) and Drawings (doodle_model), and .native-families must not blindly clear blocked bits when
 * an unrecovered journal exists. */
#include "../common/sd_mkdir.h"
#include "bb_gen.h"
#include "bb_move.h"
#include "bb_paths.h"
#include "bb_progress_owner.h"
#include "config_write.h"
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include "sd_stamp.h"
#include "bb_profile.h"
#include "doodle.h"
#include "gba_settings.h"
#include "gba_touch.h"
#include "safefile.h"
#include <assert.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void log_printf(const char *fmt, ...) { (void)fmt; }
bool gba_saveid_open(const char *path, char *out) { (void)path; (void)out; return false; }
const char *gba_saveid_progress_folder(const char *id) { (void)id; return NULL; }


static void mk_p(const char *path)
{
	char tmp[512];
	snprintf(tmp, sizeof tmp, "%s", path);
	for (char *p = tmp + 1; *p; p++) {
		if (*p == '/') { *p = 0; (void)__real_mkdir(tmp, 0700); *p = '/'; }
	}
	(void)__real_mkdir(tmp, 0700);
}

static void write_str(const char *path, const char *s)
{
	char tmp[512];
	snprintf(tmp, sizeof tmp, "%s", path);
	char *sl = strrchr(tmp, '/');
	if (sl) { *sl = 0; mk_p(tmp); }
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(s, 1, strlen(s), f) == strlen(s) && fclose(f) == 0);
}

static unsigned flat_stats, flat_opens, requests_from_flat_stat;

int __real_stat(const char *path, struct stat *st);
int __wrap_stat(const char *path, struct stat *st)
{
	if (!strcmp(path, BBP_CONFIG_FILE)) flat_stats++;
	if (flat_stats) requests_from_flat_stat++;
	return __real_stat(path, st);
}

FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode)
{
	if (!strcmp(path, BBP_CONFIG_FILE)) flat_opens++;
	if (flat_stats) requests_from_flat_stat++;
	return __real_fopen(path, mode);
}

DIR *__real_opendir(const char *path);
DIR *__wrap_opendir(const char *path)
{
	if (flat_stats) requests_from_flat_stat++;
	return __real_opendir(path);
}

#define SETTINGS_RECEIPT BBP_SETTINGS_NEW_DIR "/moved.id"
#define SETTINGS_BACKUPS BBP_PROGRESS_BACKUPS_DIR "/settings"

static void assert_fast_boot(void)
{
	flat_stats = flat_opens = requests_from_flat_stat = 0;
	struct stat before, after;
	assert(!stat(SETTINGS_RECEIPT, &before));
	bbp_families_start();
	if (flat_stats != 1 || flat_opens || requests_from_flat_stat != 1)
		fprintf(stderr, "Fast boot requests: flat stats %u, flat opens %u, requests from flat stat %u\n",
			flat_stats, flat_opens, requests_from_flat_stat);
	assert(flat_stats == 1 && flat_opens == 0 && requests_from_flat_stat == 1);
	assert(!stat(SETTINGS_RECEIPT, &after));
	assert(sd_stamp(SETTINGS_RECEIPT, &before) == sd_stamp(SETTINGS_RECEIPT, &after));
}

static unsigned backups_in(const char *path)
{
	DIR *dir = opendir(path);
	if (!dir) return 0;
	unsigned files = 0;
	struct dirent *entry;
	while ((entry = readdir(dir))) {
		if (entry->d_name[0] == '.') continue;
		char child[512];
		assert(snprintf(child, sizeof child, "%s/%s", path, entry->d_name) < (int)sizeof child);
		struct stat st;
		assert(!stat(child, &st));
		files += S_ISDIR(st.st_mode) ? backups_in(child) : 1;
	}
	assert(!closedir(dir));
	return files;
}

static void assert_config(const char *expected)
{
	char text[256];
	FILE *f = fopen(bbp_config_file(), "rb");
	assert(f);
	size_t n = fread(text, 1, sizeof text, f);
	assert(!ferror(f) && fclose(f) == 0);
	assert(n == strlen(expected) && !memcmp(text, expected, n));
}

/* Stop the mover after its first copy until the settings writer either blocks
 * on the move or completes. No timer or scheduler order determines the result. */
static sem_t attempted;
static pthread_t writer;
static _Thread_local bool writing;
static const char updated[] = "theme=simple\nseen_version=0.9.6\n";

int __real_pthread_mutex_lock(pthread_mutex_t *);
int __wrap_pthread_mutex_lock(pthread_mutex_t *mutex)
{
	if (writing) {
		int rc = pthread_mutex_trylock(mutex);
		if (!rc) return 0;
		assert(rc == EBUSY && !sem_post(&attempted));
	}
	return __real_pthread_mutex_lock(mutex);
}

static void *write_seen(void *unused)
{
	(void)unused;
	writing = true;
	assert(config_write(updated, strlen(updated)));
	assert(!sem_post(&attempted));
	return NULL;
}

static void during_copy(unsigned done, unsigned total, void *context)
{
	(void)total;
	if (done != 1) return;
	bool *external = context;
	if (*external) {
		/* An independent writer still invalidates the snapshot. */
		assert(!rename(BBP_CONFIG_FILE, BBP_CONFIG_FILE ".bak"));
		write_str(BBP_CONFIG_FILE, updated);
	} else {
		assert(!pthread_create(&writer, NULL, write_seen, NULL));
		assert(!sem_wait(&attempted));
	}
}

static void upgrade_settings(bool external)
{
	const char *dir = external ? "external" : "whats-new";
	assert(!chdir("..") && !mkdir(dir, 0700) && !chdir(dir));
	write_str(BBP_CONFIG_FILE, "theme=simple\n");
	assert(bbg_boot(BB_PROGRESS_ROOT));
	bbp_families_start();
	assert(!sem_init(&attempted, 0, 0));
	bbm_batch_cache_begin();
	unsigned left = bbp_families_move(during_copy, &external);
	bbm_batch_cache_end();
	if (external) {
		assert(left == 1 && access(SETTINGS_RECEIPT, F_OK));
		assert(!strcmp(bbp_config_file(), BBP_CONFIG_FILE));
		assert_config(updated);
		bbp_families_start();
		assert(!bbp_families_move(NULL, NULL));
	} else {
		assert(!pthread_join(writer, NULL));
		assert(!left);
		FILE *flat = fopen(BBP_CONFIG_FILE, "rb");
		assert(flat && !fseek(flat, 0, SEEK_END) && ftell(flat) == (long)strlen("theme=simple\n") && !fclose(flat));
	}
	assert(!sem_destroy(&attempted));
	assert(!strcmp(bbp_config_file(), BBP_SETTINGS_NEW_DIR "/BreadBox.ini"));
	assert_config(updated);
	bbp_families_start();
	assert_config(updated);
	puts(external ? "PASS changed settings refused, flat config kept, next start moved it" :
	                "PASS What's new queued mid-copy writes the new settings path after publication");
}

static void write_before_move(void)
{
	assert(!chdir("..") && !mkdir("before-move", 0700) && !chdir("before-move"));
	write_str(BBP_CONFIG_FILE, "theme=simple\n");
	assert(bbg_boot(BB_PROGRESS_ROOT));
	bbp_families_start();
	bbm_batch_cache_begin();
	write_str(BBP_CONFIG_FILE ".bak", "theme=night\n");
	assert(bbm_cache_path_lookup(BBP_CONFIG_FILE ".bak", NULL, NULL) == 1);
	assert(config_write(updated, strlen(updated)));
	assert(!bbp_families_move(NULL, NULL));
	bbm_batch_cache_end();
	assert_config(updated);
	assert(access(BBP_SETTINGS_NEW_DIR "/BreadBox.ini.bak", F_OK));
	puts("PASS settings write after listing cleared its temporary backup before measurement");
}

static void continue_after_settings_move(void)
{
	const char *before = "theme=simple\n";
	const char *recent = "theme=simple\nlast_game=Atlas\nlast_game_state=Atlas\nlast_game_path=sdmc:/roms/Atlas.cue\n";
	const char *cleared = "theme=psx3d\n";
	assert(mkdir("settings-restart", 0700) == 0 && chdir("settings-restart") == 0);
	write_str(BBP_CONFIG_FILE, before);
	assert(bbg_boot(BB_PROGRESS_ROOT));
	assert(bbp_families_move(NULL, NULL) == 0);

	/* A settings move recovered on restart can have an older snapshot than the flat file. */
	write_str(BBP_CONFIG_FILE, recent);
	bbp_families_start();
	assert_config(recent);

	/* Once resynced, the same legacy bytes must never resurrect a cleared Continue. */
	write_str(bbp_config_file(), cleared);
	bbp_families_start();
	assert_config(cleared);
	puts("PASS Settings restart reconciles Continue once and preserves newer Settings writes");
}

static void unchanged_and_damaged_settings(void)
{
	const char *flat = "theme=simple\n";
	const char *current = "theme=psx3d\n";
	assert(chdir("..") == 0);
	assert(mkdir("settings-fast-path", 0700) == 0 && chdir("settings-fast-path") == 0);
	write_str(BBP_CONFIG_FILE, flat);
	assert(bbg_boot(BB_PROGRESS_ROOT));
	assert(bbp_families_move(NULL, NULL) == 0);
	write_str(bbp_config_file(), current);

	unsigned backups = backups_in(SETTINGS_BACKUPS);
	assert_fast_boot();
	assert_config(current);
	assert(backups_in(SETTINGS_BACKUPS) == backups);

	/* A different FAT timestamp alone refreshes the receipt. The newer
	 * migrated settings must survive even though they differ from the flat copy. */
	struct stat before, after;
	assert(!stat(SETTINGS_RECEIPT, &before));
	struct timespec times[2] = {{.tv_nsec = UTIME_OMIT}, {.tv_sec = 946684800}};
	assert(utimensat(AT_FDCWD, BBP_CONFIG_FILE, times, 0) == 0);
	flat_opens = 0;
	bbp_families_start();
	assert(flat_opens > 0);
	assert_config(current);
	assert(!stat(SETTINGS_RECEIPT, &after));
	assert(sd_stamp(SETTINGS_RECEIPT, &before) != sd_stamp(SETTINGS_RECEIPT, &after));
	backups = backups_in(SETTINGS_BACKUPS);
	assert_fast_boot();
	assert(backups_in(SETTINGS_BACKUPS) == backups);

	/* Use a new card for damage so even a metadata-only backup would be visible. */
	assert(chdir("..") == 0);
	assert(mkdir("settings-damage", 0700) == 0 && chdir("settings-damage") == 0);
	write_str(BBP_CONFIG_FILE, flat);
	assert(bbg_boot(BB_PROGRESS_ROOT));
	assert(bbp_families_move(NULL, NULL) == 0);
	write_str(bbp_config_file(), current);
	backups = backups_in(SETTINGS_BACKUPS);
	const char zeros[32] = {0};
	const char cut[] = "theme=night";
	const char junk[] = "unknown_key=value\n";
	const struct {const char *data; size_t size;} cases[] = {
		{"", 0}, {zeros, sizeof zeros}, {cut, sizeof cut - 1}, {junk, sizeof junk - 1}
	};
	for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
		FILE *f = fopen(BBP_CONFIG_FILE, "wb");
		assert(f && fwrite(cases[i].data, 1, cases[i].size, f) == cases[i].size && fclose(f) == 0);
		bbp_families_start();
		assert_config(current);
		assert(backups_in(SETTINGS_BACKUPS) == backups);
	}
	assert(!unlink(BBP_CONFIG_FILE));
	assert_fast_boot();
	assert_config(current);
	assert(backups_in(SETTINGS_BACKUPS) == backups);
	puts("PASS Settings boot uses one host stat and no flat-file opens or scans when unchanged or absent");
	puts("PASS Settings keeps migrated data on damage and refreshes only the receipt for a different stamp");
}

int main(void)
{
	unsigned fails = 0;
	mk_p(BBP_ROOT);

	/* 1. Populated Settings/ with NO valid receipt -> bbp_families_start() MUST mark Settings blocked,
	 * and global bb_profile_change + global gba_settings_save MUST refuse to write to legacy config/! */
	write_str(BBP_SETTINGS_NEW_DIR "/BreadBox.ini", "newer-096-settings\n");
	bbp_families_start();
	bool s_blocked = bbp_family_blocked(true);
	static const bb_setting_desc schema[] = {
		{ .key = "screen_size", .kind = BB_SET_CHOICE, .nvalues = 3 },
	};
	bb_profile prof;
	bb_profile_open(&prof, "gb", "settings", NULL, schema, 1, BB_OLD);
	bool prof_wrote = bb_profile_change(&prof, 0, 1);
	bool prof_legacy_created = (access(BBP_CONFIG_DIR "/gb-settings.ini", F_OK) == 0);

	gba_settings_for_game(NULL);
	bool gba_wrote = gba_settings_save();
	bool gba_legacy_created = (access(BBP_CONFIG_DIR "/gba.ini", F_OK) == 0);

	if (!s_blocked || prof_wrote || prof_legacy_created || gba_wrote || gba_legacy_created) {
		printf("FAIL FamiliesBlocked_Settings: blocked=%d prof_wrote=%d prof_leg=%d gba_wrote=%d gba_leg=%d\n",
			s_blocked, prof_wrote, prof_legacy_created, gba_wrote, gba_legacy_created);
		fails++;
	} else {
		printf("PASS FamiliesBlocked_Settings: blocked Settings refused bb_profile and gba_settings writes\n");
	}

	/* 1b. The GBA touch-intro marker goes through the path service's family check (bbp_family_ready): refused while
	 * Settings is blocked, written (folder made) once it is not. */
	gba_touch_intro_shown();
	bool intro_blocked_wrote = access(BBP_TOUCH_INTRO_MARKER, F_OK) == 0 ||
		access(BBP_SETTINGS_NEW_DIR "/touch-controls-seen-v2", F_OK) == 0;
	bbp_families_set_blocked(false, false);
	gba_touch_intro_shown();
	bool intro_open_wrote = access(bbp_touch_intro_marker(), F_OK) == 0;
	bbp_families_set_blocked(false, true);
	if (intro_blocked_wrote || !intro_open_wrote) {
		printf("FAIL FamiliesBlocked_TouchIntro: blocked_wrote=%d open_wrote=%d\n", intro_blocked_wrote, intro_open_wrote);
		fails++;
	} else {
		printf("PASS FamiliesBlocked_TouchIntro: the intro marker waits for Settings, then is written\n");
	}

	/* 2. Populated Drawings/ with NO valid receipt -> bbp_families_start() MUST mark Drawings blocked,
	 * and doodle_save() MUST refuse to write to legacy doodles/! */
	write_str(BBP_DRAWINGS_NEW_DIR "/00000001.bbd", "newer-096-drawing");
	bbp_families_start();
	bool d_blocked = bbp_family_blocked(false);
	doodle_t d;
	doodle_seg seg;
	doodle_init(&d, "testpage");
	doodle_pen(&d, DOODLE_SOFT, 10, 10, true, &seg);
	doodle_pen(&d, DOODLE_SOFT, 20, 20, false, &seg);
	doodle_pen_up(&d);
	bool doodle_wrote = doodle_save(&d);
	char dpath[512];
	assert(doodle_path(dpath, sizeof dpath, "testpage"));
	bool doodle_legacy_created = (access(dpath, F_OK) == 0);

	if (!d_blocked || doodle_wrote || doodle_legacy_created) {
		printf("FAIL FamiliesBlocked_Drawings: blocked=%d doodle_wrote=%d doodle_leg=%d\n",
			d_blocked, doodle_wrote, doodle_legacy_created);
		fails++;
	} else {
		printf("PASS FamiliesBlocked_Drawings: blocked Drawings refused doodle_save writes\n");
	}

	/* 3. .native-families with an old development-branch journal in Settings: recovery still runs first and holds
	 * Settings (writes refused), and the journal stays where it is (nothing deleted, nothing half-applied). */
	mk_p(BBP_NATIVE_FAMILIES_DIR);
	write_str(BBP_SETTINGS_NEW_DIR "/.bb-tx/manifest", "CORRUPT");
	write_str(BBP_SETTINGS_NEW_DIR "/.bb-tx/f0", "native-family-staged-bytes");
	bbp_families_start();
	bool held = bbp_family_blocked(true) && access(BBP_SETTINGS_NEW_DIR "/.bb-tx/f0", F_OK) == 0;
	if (!held) {
		printf("FAIL FamiliesBlocked_NativeTx: .native-families bypassed recovery or touched the old journal\n");
		fails++;
	} else {
		printf("PASS FamiliesBlocked_NativeTx: .native-families ran recovery first; the old journal holds Settings\n");
	}

	continue_after_settings_move();
	unchanged_and_damaged_settings();
	upgrade_settings(true);
	upgrade_settings(false);
	write_before_move();
	return fails ? 1 : 0;
}
