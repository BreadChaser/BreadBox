/* Host proof for PlayStation per-game folder move and resync:
 * - formatter byte-for-byte agreement with ps1_move_item()
 * - loose-name legacy proof (title-family aliases, per-disc card recovery,
 *   backup-only Continue, rings, incomplete listings, FAT short-name ambiguity, non-ASCII)
 * - owner verification (exact match, same-tag foreign game, corrupt/truncated)
 * - power cut and full card injected at every write of a PlayStation move and resync
 * - 0.9.5 plays on after move for every file kind (newer wins, moved copy to Backups)
 * - multi-disc (Disc 1 + Disc 2 sharing one folder), shared cards left unmoved
 * - ps1_move_path, ps1_readonly_route_for_save, routed slot listing, history alias */
#define _GNU_SOURCE
#include "../common/sd_mkdir.h"
#include "ps1_move.h"
#include "bb_postcard_launch.h"
#include "r15_screens.h"
#include "gamecfg.h"
#include "app_paths.h"
#include "bb_save.h"
#include "bb_writers.h"
#include "ps1_progress_paths.h"
#include "bb_slots.h"
#include "bb_progress_owner.h"
#include "bb_slot_store.h"
#include "../../app/services/bb_folders_shared.h"
#include "bb_slot_wire.h"
#include "save_slots_overlay.h"
#include "../../app/services/bb_move_internal.h"
#include "history.h"
#include "safefile.h"
#include "../common/fat_card.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <time.h>

void log_printf(const char *format, ...) { (void)format; }

static void (*queued_settings)(void *);
bool bb_later_try(bb_later_kind kind, void (*fn)(void *), void *arg)
{
	assert(kind == BB_JOB_SETTINGS && !queued_settings && !arg);
	queued_settings = fn;
	return true;
}
static void drain_settings(void)
{
	assert(queued_settings);
	void (*fn)(void *) = queued_settings;
	queued_settings = NULL;
	fn(NULL);
}

static unsigned ops, fault_at;
static enum { OFF, CUT, FULL } fault_mode;
static bool fail_listing;

static bool tick(void)
{
	if (fault_mode == OFF || ++ops < fault_at)
		return false;
	if (fault_mode == CUT)
		_exit(42);
	return true;
}

size_t __real_fwrite(const void *, size_t, size_t, FILE *);
ssize_t __real_write(int, const void *, size_t);
int __real_rename(const char *, const char *);
int __real_renameat2(int, const char *, int, const char *, unsigned);
int __real_link(const char *, const char *);
struct dirent *__real_readdir(DIR *);

size_t __wrap_fwrite(const void *p, size_t s, size_t n, FILE *f)
{
	if (tick()) { errno = ENOSPC; return 0; }
	return __real_fwrite(p, s, n, f);
}
ssize_t __wrap_write(int fd, const void *p, size_t n)
{
	if (tick()) { errno = ENOSPC; return -1; }
	return __real_write(fd, p, n);
}
int __wrap_rename(const char *a, const char *b)
{
	if (tick()) { errno = EIO; return -1; }
	return __real_rename(a, b);
}
int __wrap_renameat2(int fa, const char *a, int fb, const char *b, unsigned flags)
{
	if (tick()) { errno = EIO; return -1; }
	return __real_renameat2(fa, a, fb, b, flags);
}
int __wrap_mkdir(const char *path, mode_t m)
{
	if (tick()) { errno = EIO; return -1; }
	return test_sd_mkdir(path, m);
}
int __wrap_link(const char *a, const char *b)
{
	if (tick()) { errno = EIO; return -1; }
	return __real_link(a, b);
}
struct dirent *__wrap_readdir(DIR *dir)
{
	if (fail_listing) { errno = EIO; return NULL; }
	return __real_readdir(dir);
}

typedef struct {
	char path[320];
	unsigned char *data;
	size_t size;
} fixture_t;

static fixture_t fixtures[128];
static unsigned fixture_count;
static unsigned clock_ticks;

static void mkparents(const char *path)
{
	char dir[320];
	snprintf(dir, sizeof dir, "%s", path);
	for (char *p = dir + 1; *p; p++) {
		if (*p == '/') {
			*p = 0;
			(void)__real_mkdir(dir, 0700);
			*p = '/';
		}
	}
}

static void write_bytes(const char *path, const void *data, size_t size)
{
	mkparents(path);
	FILE *f = fopen(path, "wb");
	assert(f && __real_fwrite(data, 1, size, f) == size && !fclose(f));
}

static void put(const char *path, size_t size, unsigned seed)
{
	mkparents(path);
	assert(fixture_count < sizeof fixtures / sizeof *fixtures);
	fixture_t *f = &fixtures[fixture_count++];
	snprintf(f->path, sizeof f->path, "%s", path);
	f->data = malloc(size);
	f->size = size;
	for (size_t i = 0; i < size; i++)
		f->data[i] = (unsigned char)(seed * 31u + i * 7u + (i >> 8));
	FILE *file = fopen(path, "wb");
	assert(file && __real_fwrite(f->data, 1, size, file) == size && !fclose(file));
}

static fixture_t *fixture_of(const char *path)
{
	for (unsigned i = 0; i < fixture_count; i++)
		if (!strcmp(fixtures[i].path, path))
			return &fixtures[i];
	return NULL;
}

static void touch_newer(const char *path)
{
	struct timespec times[2] = {
		{.tv_sec = 1700000000 + 100 * (long)++clock_ticks},
		{.tv_sec = 1700000000 + 100 * (long)clock_ticks}
	};
	assert(!utimensat(AT_FDCWD, path, times, 0));
}

static void put_card(const char *path, unsigned seed)
{
	mkparents(path);
	assert(fixture_count < sizeof fixtures / sizeof *fixtures);
	fixture_t *f = &fixtures[fixture_count++];
	snprintf(f->path, sizeof f->path, "%s", path);
	f->size = 131072;
	f->data = calloc(1, f->size);
	assert(f->data);
	f->data[0] = 'M';
	f->data[1] = 'C';
	f->data[127] = 'M' ^ 'C';
	for (size_t i = 8192; i < 16384; i++)
		f->data[i] = (unsigned char)(seed * 31u + i * 7u + (i >> 8));
	FILE *file = fopen(path, "wb");
	assert(file && __real_fwrite(f->data, 1, f->size, file) == f->size && !fclose(file));
}

static void write_valid_card(const char *path, unsigned seed)
{
	unsigned char *buf = calloc(1, 131072);
	assert(buf);
	buf[0] = 'M';
	buf[1] = 'C';
	buf[127] = 'M' ^ 'C';
	for (size_t i = 8192; i < 16384; i++)
		buf[i] = (unsigned char)(seed * 31u + i * 7u + (i >> 8));
	write_bytes(path, buf, 131072);
	free(buf);
}

static void played_on(const char *path, size_t size, unsigned seed)
{
	bool is_card = size == 131072 && (strstr(path, ".srm") || strstr(path, ".mcd"));
	fixture_t *f = fixture_of(path);
	if (!f) {
		if (is_card)
			put_card(path, seed);
		else
			put(path, size, seed);
		touch_newer(path);
		return;
	}
	free(f->data);
	f->data = calloc(1, size);
	f->size = size;
	if (is_card) {
		f->data[0] = 'M';
		f->data[1] = 'C';
		f->data[127] = 'M' ^ 'C';
		for (size_t i = 8192; i < 16384; i++)
			f->data[i] = (unsigned char)(seed * 31u + i * 7u + (i >> 8));
	} else {
		for (size_t i = 0; i < size; i++)
			f->data[i] = (unsigned char)(seed * 31u + i * 7u + (i >> 8));
	}
	FILE *file = fopen(path, "wb");
	assert(file && __real_fwrite(f->data, 1, size, file) == size && !fclose(file));
	touch_newer(path);
}



static unsigned char *copy_of(const char *path, size_t size)
{
	unsigned char *data = malloc(size);
	FILE *f = fopen(path, "rb");
	assert(f && fread(data, 1, size, f) == size && !fclose(f));
	return data;
}

static void check_old_unchanged(void)
{
	for (unsigned i = 0; i < fixture_count; i++) {
		FILE *f = fopen(fixtures[i].path, "rb");
		assert(f);
		unsigned char *got = malloc(fixtures[i].size + 1);
		size_t n = fread(got, 1, fixtures[i].size + 1, f);
		fclose(f);
		assert(n == fixtures[i].size && !memcmp(got, fixtures[i].data, n));
		free(got);
	}
}

static unsigned stage_dirs(const char *parent)
{
	unsigned count = 0;
	DIR *dir = opendir(parent);
	struct dirent *entry;
	while (dir && (entry = __real_readdir(dir)))
		if (!strncmp(entry->d_name, ".new-game-", 10))
			count++;
	if (dir)
		closedir(dir);
	return count;
}

static void assert_file_matches(const char *path, const void *data, size_t size)
{
	FILE *f = fopen(path, "rb");
	assert(f);
	unsigned char *got = malloc(size + 1);
	size_t n = fread(got, 1, size + 1, f);
	fclose(f);
	assert(n == size && !memcmp(got, data, size));
	free(got);
}

static unsigned backups_holding(const char *group, const char *ext, const void *bytes, size_t size)
{
	DIR *dir = opendir(group);
	if (!dir)
		return 0;
	size_t ext_len = strlen(ext);
	unsigned found = 0;
	struct dirent *e;
	while ((e = __real_readdir(dir))) {
		size_t nl = strlen(e->d_name);
		if (e->d_name[0] == '.' || nl < ext_len || strcmp(e->d_name + nl - ext_len, ext))
			continue;
		char path[640];
		struct stat st;
		if (snprintf(path, sizeof path, "%s/%s", group, e->d_name) >= (int)sizeof path ||
		    stat(path, &st) || !S_ISREG(st.st_mode) || (size_t)st.st_size != size)
			continue;
		FILE *f = fopen(path, "rb");
		unsigned char *got = malloc(size + 1);
		bool same = f && got && fread(got, 1, size + 1, f) == size && !memcmp(got, bytes, size);
		if (f)
			fclose(f);
		free(got);
		found += same;
	}
	closedir(dir);
	return found;
}

/* ---- 1. Formatter, slot helpers & history alias ------------------------------------------------------------- */

static void test_formatter_and_paths(void)
{
	const char *folder = BB_PROGRESS_ROOT "/PlayStation/Final Fantasy VII [SCUS-94163]";
	const char *key = "Final Fantasy VII (Disc 1)";
	const char *bg = BBP_PROGRESS_BACKUPS_DIR "/ps1-SCUS-94163-11223344-1";
	char out[512], ext_buf[16];

	assert(ps1_progress_activate(key, folder, bg));
	assert(ps1_format_progress(out, sizeof out, "%s/%s%s", BBP_SAVES_DIR, key, ".srm") > 0);
	assert(!strcmp(out, BB_PROGRESS_ROOT "/PlayStation/Final Fantasy VII [SCUS-94163]/Slot 1/Memory card 1.mcr"));

	assert(ps1_format_progress(out, sizeof out, "%s/%s%s", BBP_STATES_DIR, key, "") > 0);
	assert(!strcmp(out, BB_PROGRESS_ROOT "/PlayStation/Final Fantasy VII [SCUS-94163]/Slot 1"));

	assert(ps1_format_progress(out, sizeof out, "%s/%s%s", BBP_STATES_DIR, key, ".sta") > 0);
	assert(!strcmp(out, BB_PROGRESS_ROOT "/PlayStation/Final Fantasy VII [SCUS-94163]/Slot 1/Continue.state"));

	for (unsigned s = 0; s < BB_SLOTS; s++) {
		char ext[16], expect[512];
		snprintf(ext, sizeof ext, ".st%u", s);
		snprintf(expect, sizeof expect, "%s/Slot 1/Postcard %u.state", folder, s + 1u);
		assert(ps1_format_progress(out, sizeof out, "%s/%s%s", BBP_STATES_DIR, key, ext) > 0);
		assert(!strcmp(out, expect));
		assert(!strcmp(ps1_progress_slot_ring_ext(out, ext_buf), ext));
		assert(ps1_progress_slot_path(out, sizeof out, BB_PROGRESS_ROOT "/PlayStation/Final Fantasy VII [SCUS-94163]/Slot 1", (int)s, false) > 0);
		assert(!strcmp(out, expect));
		snprintf(expect, sizeof expect, "%s/Slot 1/Postcard %u.state.thm", folder, s + 1u);
		assert(ps1_progress_slot_path(out, sizeof out, BB_PROGRESS_ROOT "/PlayStation/Final Fantasy VII [SCUS-94163]/Slot 1", (int)s, true) > 0);
		assert(!strcmp(out, expect));
	}
	assert(!strcmp(ps1_progress_ring_group(BB_PROGRESS_ROOT "/PlayStation/Final Fantasy VII [SCUS-94163]/Slot 1"), bg));
	assert(ps1_format_progress(out, sizeof out, "%s/%s%s", BBP_SAVES_DIR, "Other Game", ".srm") > 0);
	assert(!strcmp(out, BBP_SAVES_DIR "/Other Game.srm"));

	/* Game Code (per-disc) and shared cards are no game's: they stay at their 0.9.5 paths. */
	assert(!ps1_progress_card_path(out, sizeof out, BBP_SAVES_DIR "/SCUS-94163_1.mcd"));
	assert(!ps1_progress_card_path(out, sizeof out, BBP_SAVES_DIR "/SCUS-94164_2.mcd"));
	assert(!ps1_progress_card_path(out, sizeof out, BBP_SAVES_DIR "/pcsx-card1.mcd"));
	assert(!ps1_progress_card_path(out, sizeof out, BBP_SAVES_DIR "/pcsx-card2.mcd"));

	/* Cheat paths: codes in game folder, current switches in Slot 1. */
	assert(ps1_progress_cheat_path(out, sizeof out, key, ".cht") && !strcmp(out, BB_PROGRESS_ROOT "/PlayStation/Final Fantasy VII [SCUS-94163]/Cheats.cht"));
	assert(ps1_progress_cheat_path(out, sizeof out, key, ".txt") && !strcmp(out, BB_PROGRESS_ROOT "/PlayStation/Final Fantasy VII [SCUS-94163]/Cheats.txt"));
	assert(ps1_progress_cheat_path(out, sizeof out, key, ".codes") && !strcmp(out, BB_PROGRESS_ROOT "/PlayStation/Final Fantasy VII [SCUS-94163]/Slot 1/Cheats on.ini"));
	assert(ps1_progress_cheat_path(out, sizeof out, key, ".on") && !strcmp(out, BB_PROGRESS_ROOT "/PlayStation/Final Fantasy VII [SCUS-94163]/Slot 1/Cheats on.legacy"));

	/* History alias redirects legacy group calls from pinned emu.c into Saves/Backups/. */
	mkparents(BBP_PROGRESS_BACKUPS_DIR "/x");
	assert(history_add(key, HIST_TIMER, ".sta", "STATE-BODY", 10));
	assert(backups_holding(bg, ".sta", "STATE-BODY", 10) == 1);

	/* Cold state path converter. */
	const bbp_game game = {.key = "Crash", .progress_dir = BB_PROGRESS_ROOT "/PlayStation/Renamed [SCUS-94900]"};
	const char *prefix = BBP_STATES_DIR "/Crash";
	const char *other = BBP_STATES_DIR "/Crash Two.st0";
	const char *ring = BBP_BACKUPS_DIR "/Crash/00000001-save-1.st10";
	assert(ps1_progress_state_path(out, sizeof out, &game, prefix) == out);
	assert(!strcmp(out, BB_PROGRESS_ROOT "/PlayStation/Renamed [SCUS-94900]/Slot 1"));
	assert(ps1_progress_state_path(out, sizeof out, &game, BBP_STATES_DIR "/Crash.sta") == out);
	assert(!strcmp(out, BB_PROGRESS_ROOT "/PlayStation/Renamed [SCUS-94900]/Slot 1/Continue.state"));
	assert(ps1_progress_state_path(out, sizeof out, &game, BBP_STATES_DIR "/Crash.st11") == out);
	assert(!strcmp(out, BB_PROGRESS_ROOT "/PlayStation/Renamed [SCUS-94900]/Slot 1/Postcard 12.state"));
	assert(ps1_progress_state_path(out, sizeof out, &game, other) == other);
	assert(ps1_progress_state_path(out, sizeof out, &game, ring) == ring);
	assert(ps1_progress_state_path(out, sizeof out, &game, BBP_STATES_DIR "/Crash.st12") == out);
	assert(strstr(out, "/Slot 1/Quick.state"));
	assert(!ps1_progress_state_path(out, sizeof out, &game, BBP_STATES_DIR "/Crash.st13"));
	assert(!ps1_progress_state_path(out, 2, &game, prefix));
	ps1_progress_clear();
	puts("ps1-move: formatter, cold state paths, and history alias agree");
}

/* ---- 2. Loose-name legacy proof & owner record verification ------------------------------------------------- */

static void test_loose_names_and_owner_verify(void)
{
	/* The owner is the save name: game.id = "ps1:" + the name, compared byte for byte (any other length or bytes is
	 * another game's; a file that cannot be read is unreadable). */
	ps1_identity_t a, b, c;
	assert(ps1_identity_for_name("Demo", &a) && ps1_identity_for_name("Demo [SLUS00594]", &b));
	assert(ps1_identity_for_name("demo", &c));
	assert(!strncmp(a.tag, "PS1-", 4) && strlen(a.tag) == 12 && strcmp(a.tag, b.tag) && strcmp(a.tag, c.tag));
	assert(!strcmp(a.title, "Demo") && !strncmp(a.backup_key, a.tag, 12) && strstr(a.backup_group, a.backup_key));
	char rec[128];
	int rlen = ps1_owner_record_format(&a, rec, sizeof rec);
	assert(rlen == 8 && !memcmp(rec, "ps1:Demo", 8));
	const char *op = "sdmc:/owner_test.id";
	write_bytes(op, rec, (size_t)rlen);
	assert(ps1_owner_check(op, &a) == BBP_OWNER_MATCH);
	assert(ps1_owner_check(op, &b) == BBP_OWNER_OTHER);   /* a longer name */
	assert(ps1_owner_check(op, &c) == BBP_OWNER_OTHER);   /* the same letters in another case: 0.9.5's other name */
	write_bytes(op, rec, (size_t)rlen - 2);
	assert(ps1_owner_check(op, &a) == BBP_OWNER_OTHER);
	write_bytes(op, "BBPS1 1\nowner=Demo\n", 19);
	assert(ps1_owner_check(op, &a) == BBP_OWNER_OTHER);
	assert(!unlink(op));
	assert(ps1_owner_check(op, &a) == BBP_OWNER_UNREADABLE);

	/* Names no game.id can hold whole (the base keeps 64 bytes) or no receipt line can hold stay on the 0.9.5 layout. */
	char long_name[80];
	memset(long_name, 'L', 60);
	long_name[60] = 0;
	assert(ps1_identity_for_name(long_name, &a) && a.tag[0]);
	long_name[60] = 'L';
	long_name[61] = 0;
	assert(ps1_identity_for_name(long_name, &a) && !a.tag[0]);
	assert(ps1_identity_for_name("Bad?Name", &a) && !a.tag[0]);
	assert(!ps1_identity_for_name("", &a));
	puts("ps1-move: loose-name proof and owner verification pass");
}

/* ---- 3. PlayStation move + fault injection + resync + multi-disc + shared cards ----------------------------- */

static uint64_t tiny_card(void) { return 100000; }

static ps1_identity_t make_ff7_identity(const char *disc1_file)
{
	(void)disc1_file;
	ps1_identity_t id;
	assert(ps1_identity_for_name("Final Fantasy VII (Disc 1)", &id) && id.tag[0]);
	return id;
}

static void check_ff7_complete(const char *folder, const ps1_identity_t *id)
{
	char dst[640];
	const char *key = id->save_name;
	struct { const char *old_fmt; const char *rel; } checks[] = {
		{BBP_SAVES_DIR "/%s.srm", "Slot 1/Memory card 1.mcr"},
		{BBP_SAVES_DIR "/%s.srm.bak", "Slot 1/Memory card 1.mcr.bak"},
		{BBP_STATES_DIR "/%s.sta", "Slot 1/Continue.state"},
		{BBP_STATES_DIR "/%s.sta.thm", "Slot 1/Continue.state.thm"},
		{BBP_GAMES_DIR "/%s.ini", "Settings.ini"},
		{BBP_CHEATS_DIR "/%s.cht", "Cheats.cht"},
		{BBP_CHEATS_DIR "/%s.txt", "Cheats.txt"},
		{BBP_CHEATS_DIR "/%s.codes", "Slot 1/Cheats on.ini"},
		{BBP_CHEATS_DIR "/%s.on", "Slot 1/Cheats on.legacy"},
	};
	for (unsigned i = 0; i < sizeof checks / sizeof *checks; i++) {
		char old_path[640];
		snprintf(old_path, sizeof old_path, checks[i].old_fmt, key);
		fixture_t *f = fixture_of(old_path);
		if (!f)
			continue;
		snprintf(dst, sizeof dst, "%s/%s", folder, checks[i].rel);
		assert_file_matches(dst, f->data, f->size);
	}
	for (unsigned s = 0; s < BB_SLOTS; s++) {
		char old_path[640];
		snprintf(old_path, sizeof old_path, "%s/%s.st%u", BBP_STATES_DIR, key, s);
		fixture_t *f = fixture_of(old_path);
		if (f) {
			snprintf(dst, sizeof dst, "%s/Slot 1/Postcard %u.state", folder, s + 1u);
			assert_file_matches(dst, f->data, f->size);
		}
		snprintf(old_path, sizeof old_path, "%s/%s.st%u.thm", BBP_STATES_DIR, key, s);
		f = fixture_of(old_path);
		if (f) {
			snprintf(dst, sizeof dst, "%s/Slot 1/Postcard %u.state.thm", folder, s + 1u);
			assert_file_matches(dst, f->data, f->size);
		}
	}
	/* Game Code cards (named after a disc's serial) are no game's: they stay at their 0.9.5 paths, copied nowhere */
	const char *per_disc[] = {"SCUS-94163_1.mcd", "SCUS-94164_1.mcd", "SCUS-94163_2.mcd"};
	for (unsigned i = 0; i < 3; i++) {
		snprintf(dst, sizeof dst, "%s/Slot 1/%s", folder, per_disc[i]);
		assert(access(dst, F_OK) != 0);
	}
	snprintf(dst, sizeof dst, "%s/Slot 1/pcsx-card1.mcd", folder);
	assert(access(dst, F_OK) != 0);
	snprintf(dst, sizeof dst, "%s/Slot 1/pcsx-card2.mcd", folder);
	assert(access(dst, F_OK) != 0);
}

static atomic_bool release_resync_item;
static atomic_bool resync_item_entered;

static bool stalled_resync_item(unsigned index, char *from, size_t from_cap,
	char *rel, size_t rel_cap, void *context)
{
	(void)index; (void)from; (void)from_cap; (void)rel; (void)rel_cap;
	atomic_store(&resync_item_entered, true);
	while (!atomic_load(&release_resync_item)) usleep(1000);
	assert(strcmp(context, "PlayStation inventory") == 0);
	return false;
}

static bool cancel_stalled_resync(void *context)
{
	(void)context;
	return atomic_load(&resync_item_entered);
}

static bbp_owner_result verify_resync_owner(const char *path, void *context)
{
	return ps1_owner_check(path, context);
}

static bbp_legacy_result resync_legacy(void *context)
{
	(void)context;
	return BBP_LEGACY_PRESENT;
}

static void test_detached_resync(const char *folder, ps1_identity_t *id)
{
	bbg_game owner;
	char tag[64];
	bbp_session_saves_done();
	assert(bbm_game_owner_tag(folder, tag));
	assert(bbm_gen_game(&owner, folder, tag, id->backup_group));
	bbm_job job = {.lease = bbg_lease_take(owner.owner)};
	assert(job.lease);
	strcpy(job.owner, owner.owner);
	char *inventory = strdup("PlayStation inventory");
	assert(inventory);
	bbp_game old = {.system = "ps1", .key = id->backup_key};
	bbm_game game = {.old = &old, .item = stalled_resync_item, .item_context = inventory};
	bbm_resync_policy policy = {.max_ms = 2000, .cancel = cancel_stalled_resync};
	bool handed;
	assert(bbm_resync_bounded(folder, &game, &policy, &job, &handed, NULL) == BBM_SYNC_FAILED);
	assert(!handed && !bbm_resync_worker_busy() && !atomic_load(&resync_item_entered));
	game.item_context_bytes = strlen(inventory) + 1;
	char record[512], out[512];
	int len = ps1_owner_record_format(id, record, sizeof record);
	assert(len > 0);
	bbp_folder_owner spec = {.system_folder = "PlayStation", .title = id->title, .tag = id->tag,
		.owner_record = record, .owner_bytes = (size_t)len, .verify = verify_resync_owner, .context = id, .move = &game};
	route_lease rl = {.lease = job.lease};
	strcpy(rl.key, job.owner);
	bbm_set_launch_resync_policy(&policy);
	bbp_launch_begin(0);
	assert(bbp_route_locked(out, sizeof out, &spec, resync_legacy, NULL, true, &rl) == BBP_ROUTE_BLOCKED);
	bbp_launch_end();
	bbm_set_launch_resync_policy(NULL);
	assert(rl.handed && !rl.held && atomic_load(&resync_item_entered));
	assert(bbg_lease_valid(owner.owner, job.lease) && !bbg_lease_take(owner.owner));
	memset(inventory, '?', game.item_context_bytes);
	free(inventory);
	atomic_store(&release_resync_item, true);
	for (unsigned i = 0; i < 2000 && bbm_resync_worker_busy(); i++) usleep(1000);
	assert(!bbm_resync_worker_busy() && !bbg_lease_valid(owner.owner, job.lease));
}

static void check_backup_ring(const ps1_identity_t *id)
{
	/* the game's own ring, its card copies under the moved card's name (".Memory card 1"); a Game Code
	 * card's ring stays where 0.9.5 keeps it, with its card */
	const char *name[] = {"00000001-save-1700000001.sta", "00000001-save-1700000001.sta.thm",
	                     "00000003-session-1700000003.srm"};
	const char *moved[] = {"00000001-save-1700000001.sta", "00000001-save-1700000001.sta.thm",
	                      "00000003-session-1700000003.Memory card 1"};
	for (unsigned i = 0; i < sizeof name / sizeof *name; i++) {
		char src[640], dest[640];
		snprintf(src, sizeof src, "%s/%s/%s", BBP_BACKUPS_DIR, id->save_name, name[i]);
		snprintf(dest, sizeof dest, "%s/%s", id->backup_group, moved[i]);
		fixture_t *f = fixture_of(src);
		assert(f);
		assert_file_matches(dest, f->data, f->size);
	}
	char stays[640];
	snprintf(stays, sizeof stays, "%s/00000002-card-1700000002.SCUS-94163_1", id->backup_group);
	assert(access(stays, F_OK) != 0);
}

#include "picker-path.inc"

static void test_move_faults_and_resync(void)
{
	const char *disc1 = "sdmc:/roms/ff7_d1.bin";
	write_bytes(disc1, "DISC1-PLAYSTATION-HEADER-DATA", 29);
	ps1_identity_t id = make_ff7_identity(disc1);
	const char *key = id.save_name;
	char p[640];

	/* Seed full 0.9.5 PlayStation card for FF7 + shared cards. */
	snprintf(p, sizeof p, "%s/%s.srm", BBP_SAVES_DIR, key); put_card(p, 1);
	snprintf(p, sizeof p, "%s/%s.srm.bak", BBP_SAVES_DIR, key); put_card(p, 2);
	snprintf(p, sizeof p, "%s/SCUS-94163_1.mcd", BBP_SAVES_DIR); put_card(p, 3);
	snprintf(p, sizeof p, "%s/SCUS-94164_1.mcd", BBP_SAVES_DIR); put_card(p, 4);
	snprintf(p, sizeof p, "%s/SCUS-94163_2.mcd", BBP_SAVES_DIR); put_card(p, 5);
	snprintf(p, sizeof p, "%s/pcsx-card1.mcd", BBP_SAVES_DIR); put_card(p, 6);
	snprintf(p, sizeof p, "%s/pcsx-card2.mcd", BBP_SAVES_DIR); put_card(p, 7);
	snprintf(p, sizeof p, "%s/%s.sta", BBP_STATES_DIR, key); put(p, 12000, 8);
	snprintf(p, sizeof p, "%s/%s.sta.thm", BBP_STATES_DIR, key); put(p, 1024, 9);
	for (unsigned s = 0; s < 4; s++) {
		snprintf(p, sizeof p, "%s/%s.st%u", BBP_STATES_DIR, key, s); put(p, 10000 + s * 7, 10 + s);
		snprintf(p, sizeof p, "%s/%s.st%u.thm", BBP_STATES_DIR, key, s); put(p, 1024, 20 + s);
	}
	snprintf(p, sizeof p, "%s/%s.st11", BBP_STATES_DIR, key); put(p, 10099, 30);
	snprintf(p, sizeof p, "%s/%s.st11.thm", BBP_STATES_DIR, key); put(p, 1024, 31);
	snprintf(p, sizeof p, BBP_LOOSE_SETTINGS_FMT, key); put(p, 120, 40);
	snprintf(p, sizeof p, "%s/%s.cht", BBP_CHEATS_DIR, key); put(p, 240, 41);
	snprintf(p, sizeof p, "%s/%s.txt", BBP_CHEATS_DIR, key); put(p, 90, 42);
	snprintf(p, sizeof p, "%s/%s.codes", BBP_CHEATS_DIR, key); put(p, 34, 43);
	snprintf(p, sizeof p, "%s/%s.on", BBP_CHEATS_DIR, key); put(p, 28, 44);
	snprintf(p, sizeof p, "%s/%s/00000001-save-1700000001.sta", BBP_BACKUPS_DIR, key); put(p, 5000, 45);
	snprintf(p, sizeof p, "%s/%s/00000001-save-1700000001.sta.thm", BBP_BACKUPS_DIR, key); put(p, 800, 46);
	put(BBP_BACKUPS_DIR "/SCUS-94163_1/00000002-card-1700000002.mcd", 5000, 47);
	snprintf(p, sizeof p, "%s/%s/00000003-session-1700000003.srm", BBP_BACKUPS_DIR, key); put(p, 131072, 48);
	put(BBP_BACKUPS_DIR "/SCUS-94163_1/00000004-session-1700000004.mcd", 131072, 49);
	put(BBP_BACKUPS_DIR "/SCUS-94163_2/00000004-session-1700000004.mcd", 131072, 50);

	const char *parent = BB_PROGRESS_ROOT "/PlayStation";
	char folder[512];

	/* 1. Too little space: stays on old route, nothing left. */
	assert(ps1_progress_route(&id, folder, sizeof folder, true, tiny_card, NULL, NULL) == BBP_ROUTE_LEGACY && !folder[0]);
	assert(!stage_dirs(parent));
	check_old_unchanged();

	/* A different payload at the destination cannot be overwritten or claimed. */
	char conflict[640];
	snprintf(conflict, sizeof conflict, "%s/00000001-save-1700000001.sta", id.backup_group);
	write_bytes(conflict, "other", 5);
	assert(ps1_progress_route(&id, folder, sizeof folder, true, NULL, NULL, NULL) != BBP_ROUTE_NEW);
	assert_file_matches(conflict, (const unsigned char *)"other", 5);
	assert(!unlink(conflict));

	/* Power cut and full card at every write, including both backup sources. */
	unsigned points = 0;
	for (int kind = CUT; kind <= FULL; kind++) {
		for (unsigned at = 1;; at++) {
			pid_t pid = fork();
			assert(pid >= 0);
			if (!pid) {
				fault_mode = (typeof(fault_mode))kind;
				fault_at = at;
				bbp_route_result r = ps1_progress_route(&id, folder, sizeof folder, true, NULL, NULL, NULL);
				_exit(r == BBP_ROUTE_NEW ? 10 : 11);
			}
			int status;
			assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status));
			int code = WEXITSTATUS(status);
			assert(code == 42 || code == 10 || code == 11);
			points++;
			check_old_unchanged();
			if (ps1_progress_route(&id, folder, sizeof folder, false, NULL, NULL, NULL) == BBP_ROUTE_NEW)
				check_backup_ring(&id);
			assert(ps1_progress_route(&id, folder, sizeof folder, true, NULL, NULL, NULL) == BBP_ROUTE_NEW);
			check_ff7_complete(folder, &id);
			check_backup_ring(&id);
			assert(!stage_dirs(parent));
			check_old_unchanged();
			char parked[64];
			snprintf(parked, sizeof parked, "sdmc:/ps1-park-%u", points);
			assert(!__real_rename(folder, parked));
			snprintf(parked, sizeof parked, "sdmc:/ps1-ring-%u", points);
			assert(!__real_rename(id.backup_group, parked));
			if (code == 10) break;
		}
	}
	printf("ps1-move: %u move fault points (power cut + full card); all old files and backup rings intact\n", points);

	/* 3. Cut-off write (.tmp) defers the move safely. */
	char tmp_mark[640];
	snprintf(tmp_mark, sizeof tmp_mark, "%s/%s.srm.tmp", BBP_SAVES_DIR, key);
	write_bytes(tmp_mark, "half", 4);
	assert(ps1_progress_route(&id, folder, sizeof folder, true, NULL, NULL, NULL) == BBP_ROUTE_LEGACY && !folder[0]);
	assert(!stage_dirs(parent));
	assert(!unlink(tmp_mark));

	/* 4. Real move completes + old backup ring copied + routed slot list sees slots 0..3 & 11. */
	assert(ps1_progress_route(&id, folder, sizeof folder, true, NULL, NULL, NULL) == BBP_ROUTE_NEW);
	{
		bb_postcard_launch picked={.ps1=true,.loose_upgrade=true,.card=1};
		const char *source=BBP_STATES_DIR "/Final Fantasy VII (Disc 1).st1";
		fixture_t *old=fixture_of(source);
		assert(old);
		snprintf(picked.state,sizeof(picked.state),"%s",source);
		char moved[640],wrong[640];
		snprintf(moved,sizeof moved,"%s/Slot 1/Postcard 2.state",folder);
		snprintf(wrong,sizeof wrong,"%s/Slot 2/Postcard 2.state",folder);
		assert(bb_card_postcards_match(&picked,moved));
		assert(!bb_card_postcards_match(&picked,wrong));
		assert_file_matches(moved,old->data,old->size);
	}
	check_ff7_complete(folder, &id);
	test_detached_resync(folder, &id);
	{
		char slot_dir[560];
		snprintf(slot_dir, sizeof slot_dir, "%s/Slot 1", folder);
		unsigned mask = 0;
		unsigned char present[BB_SLOTS] = {0};
		assert(ps1_progress_list_slots(slot_dir, &mask, present));
		assert(mask == ((1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 11)));
		assert(present[0] == (1u << SAFE_CURRENT) && present[11] == (1u << SAFE_CURRENT));
		char ring_copy[420];
		snprintf(ring_copy, sizeof ring_copy, "%s/00000001-save-1700000001.sta", id.backup_group);
		fixture_t *rf = fixture_of(BBP_BACKUPS_DIR "/Final Fantasy VII (Disc 1)/00000001-save-1700000001.sta");
		assert(rf);
		assert_file_matches(ring_copy, rf->data, rf->size);
	}

	/* 5. Multi-disc: Disc 2 launch finds the exact same folder. */
	ps1_identity_t d2 = make_ff7_identity(disc1);
	char folder_d2[512];
	assert(ps1_progress_route(&d2, folder_d2, sizeof folder_d2, true, NULL, NULL, NULL) == BBP_ROUTE_NEW);
	assert(!strcmp(folder, folder_d2));

	/* The release transaction holds an unanswered conflict without changing either side. */
	char old_card[640], new_card[640];
	snprintf(old_card, sizeof old_card, "%s/%s.srm", BBP_SAVES_DIR, key);
	snprintf(new_card, sizeof new_card, "%s/Slot 1/Memory card 1.mcr", folder);
	size_t card_size = fixture_of(old_card)->size;
	unsigned char *kept = copy_of(new_card, card_size);
	played_on(old_card, card_size, 70);
	assert(ps1_progress_route(&id, folder_d2, sizeof folder_d2, true, NULL, NULL, NULL) == BBP_ROUTE_BLOCKED);
	assert_file_matches(new_card, kept, card_size);
	check_old_unchanged();
	free(kept);

	/* 8. Two save names (0.9.5 gave the second game its own name): two folders, each with its own files. */
	const char *disc_a = "sdmc:/roms/clash_a.bin", *disc_b = "sdmc:/roms/clash_b.bin";
	write_bytes(disc_a, "CLASH-GAME-ALPHA-ORIGINAL", 25);
	write_bytes(disc_b, "CLASH-GAME-BETA-MODIFIED-TRANSLATION", 36);
	ps1_identity_t ia, ib;
	assert(ps1_identity_for_name("Clash", &ia) && ps1_identity_for_name("Clash [SLUS00594]", &ib));

	const char *cid_a = "# BreadBox: the game these saves belong to\nversion=1\nsize=25\nfirst=SLUS00594\nserial=SLUS00594\ndisc=/roms/clash_a.bin\n";
	const char *cid_b = "# BreadBox: the game these saves belong to\nversion=1\nsize=36\nfirst=SLUS00594\nserial=SLUS00594\ndisc=/roms/clash_b.bin\n";
	write_bytes(BBP_SAVES_DIR "/Clash.id", cid_a, strlen(cid_a));
	write_bytes(BBP_SAVES_DIR "/Clash [SLUS00594].id", cid_b, strlen(cid_b));
	put_card(BBP_SAVES_DIR "/Clash.srm", 240);
	put_card(BBP_SAVES_DIR "/Clash [SLUS00594].srm", 241);

	char fa[512], fb[512];
	assert(ps1_progress_route(&ia, fa, sizeof fa, true, NULL, NULL, NULL) == BBP_ROUTE_NEW);
	assert(ps1_progress_route(&ib, fb, sizeof fb, true, NULL, NULL, NULL) == BBP_ROUTE_NEW);
	assert(strcmp(fa, fb) != 0);
	char ma[560], mb[560];
	snprintf(ma, sizeof ma, "%s/Slot 1/Memory card 1.mcr", fa);
	snprintf(mb, sizeof mb, "%s/Slot 1/Memory card 1.mcr", fb);
	assert_file_matches(ma, fixture_of(BBP_SAVES_DIR "/Clash.srm")->data, 131072);
	assert_file_matches(mb, fixture_of(BBP_SAVES_DIR "/Clash [SLUS00594].srm")->data, 131072);

	/* 9. ps1_move_path (bb_shell_ops.move_path) and ps1_readonly_route_for_save (Continue). */
	const char *solo = "sdmc:/roms/Ridge Racer.bin";
	const char *rr_id = "# BreadBox: the game these saves belong to\nversion=1\nsize=24\nfirst=SLUS00001\nserial=SLUS00001\ndisc=/roms/ridge racer.bin\n";
	write_bytes(solo, "RIDGE-RACER-DISC-1-BYTES", 24);
	write_bytes(BBP_SAVES_DIR "/Ridge Racer.id", rr_id, strlen(rr_id));
	put_card(BBP_SAVES_DIR "/Ridge Racer.srm", 250);
	char ro_folder[512];
	assert(!ps1_readonly_route_for_save(solo, "Ridge Racer", ro_folder, sizeof ro_folder));
	/* .tmp defers ps1_move_path -> returns 2. */
	write_bytes(BBP_SAVES_DIR "/Ridge Racer.srm.tmp", "cut", 3);
	assert(ps1_move_path(solo) == 2);
	assert(!unlink(BBP_SAVES_DIR "/Ridge Racer.srm.tmp"));
	/* Clean ps1_move_path moves -> returns 0; repeat -> returns 0; readonly finds it. */
	assert(ps1_move_path(solo) == 0);
	assert(ps1_move_path(solo) == 0);
	assert(ps1_readonly_route_for_save(solo, "Ridge Racer", ro_folder, sizeof ro_folder));
	assert(strstr(ro_folder, "Ridge Racer [PS1-") != NULL);   /* the tag comes from the save name */
	/* An owner record saveid cannot read blocks ps1_move_path -> returns 3. */
	const char *bad_disc = "sdmc:/roms/Broken.bin";
	write_bytes(bad_disc, "BROKEN-DISC-BYTES", 17);
	write_bytes(BBP_SAVES_DIR "/Broken.id", "# BreadBox: cut off", 19);
	assert(ps1_move_path(bad_disc) == 3);
	puts("ps1-move: clash separation, ps1_move_path, and readonly Continue lookup pass");
}

static unsigned sum_by_kind(const bb_move_plan *p)
{
	unsigned s = 0;
	for (unsigned k = 0; k < BB_PLAN_KIND_COUNT; k++) {
		if (p->by_kind[k])
			assert(p->kinds_mask & (1u << k));
		else
			assert(!(p->kinds_mask & (1u << k)));
		s += p->by_kind[k];
	}
	return s;
}

static void init_fresh_card_dir(const char *sub)
{
	assert(!__real_mkdir(sub, 0700));
	assert(!chdir(sub));
	assert(!__real_mkdir("sdmc:", 0700));
	assert(!__real_mkdir("sdmc:/3ds", 0700));
	assert(!__real_mkdir(BBP_ROOT, 0700));
	/* The console sees one FAT directory for both spellings: a link stands in for that here, unless the file
	 * system already compares names without case (tools/build/host-tests-fat.sh). */
	assert(!__real_mkdir(BBP_SAVES_DIR, 0700));
	if (!test_one_folder(BBP_SAVES_DIR, BB_PROGRESS_ROOT))
		assert(!symlink("saves", BB_PROGRESS_ROOT));
	assert(test_one_folder(BBP_SAVES_DIR, BB_PROGRESS_ROOT));
}

static void test_clean_card_has_legacy_and_plan(void)
{
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		init_fresh_card_dir("clean-card");
		/* Bounded try-read returns false without spinning when seq is odd. */
		bbm_progress_store st;
		bbm_progress snap;
		bbm_progress_init(&st);
		assert(bbm_progress_read(&st, &snap) && snap.phase == BBM_PHASE_PLANNING);
		st.seq = 1;
		assert(!bbm_progress_read(&st, &snap));

		/* Empty card: has_legacy is false, plan_path skips disc opens completely. */
		assert(!ps1_has_legacy());
		write_bytes("sdmc:/roms/Locked.bin", "LOCKED-DISC-BYTES", 17);
		assert(!chmod("sdmc:/roms/Locked.bin", 0000));
		ps1_plan_scope(true);
		assert(!ps1_has_legacy());
		bb_move_plan p;
		assert(ps1_plan_path("sdmc:/roms/DoesNotExist.cue", &p) && p.files == 0 && p.receipted == 0 && p.kinds_mask == 0);
		assert(ps1_plan_path("sdmc:/roms/Locked.bin", &p) && p.files == 0 && p.receipted == 0 && p.kinds_mask == 0);
		ps1_plan_scope(false);

		/* Cartridge subdirs + cartridge backup dirs still count as clean for PlayStation. */
		write_bytes(BBP_SAVES_DIR "/gba/gb3-deadbeef.sav", "gba", 3);
		write_bytes(BBP_STATES_DIR "/gb/gb-1.state1", "gb", 2);
		write_bytes(BBP_GAMES_DIR "/nes/nes-1.ini", "a=1\n", 4);
		write_bytes(BBP_CHEATS_DIR "/gba/gb3-deadbeef.cht", "c", 1);
		write_bytes(BBP_BACKUPS_DIR "/gba-deadbeef/00000001-save-1.sav", "b", 1);
		assert(!ps1_has_legacy());
		ps1_plan_scope(true);
		assert(ps1_plan_path("sdmc:/roms/Locked.bin", &p) && p.files == 0 && p.receipted == 0);
		ps1_plan_scope(false);

		/* Shared PS1 memory cards are no game's progress: they stay at their 0.9.5 paths and leave the SD clean. */
		write_valid_card(BBP_SAVES_DIR "/pcsx-card1.mcd", 91);
		write_valid_card(BBP_SAVES_DIR "/pcsx-card2.mcd", 92);
		assert(!ps1_has_legacy());
		ps1_plan_scope(true);
		assert(ps1_plan_path("sdmc:/roms/Locked.bin", &p) && p.files == 0 && p.receipted == 0);
		ps1_plan_scope(false);
		assert(!unlink(BBP_SAVES_DIR "/pcsx-card1.mcd"));
		assert(!unlink(BBP_SAVES_DIR "/pcsx-card2.mcd"));
		assert(!ps1_has_legacy());
		assert(!chmod("sdmc:/roms/Locked.bin", 0644));

		/* Fail-closed when a flat legacy directory cannot be read (non-root host). */
		if (geteuid() != 0) {
			assert(!chmod(BBP_SAVES_DIR, 0000));
			assert(ps1_has_legacy());
			assert(!chmod(BBP_SAVES_DIR, 0755));
		}

		/* One flat file in each of saves/, states/, games/, cheats/ flips has_legacy true. */
		static const char *const probes[4] = {
			BBP_SAVES_DIR "/Solo.srm", BBP_STATES_DIR "/Solo.sta",
			BBP_GAMES_DIR "/Solo.ini", BBP_CHEATS_DIR "/Solo.cht"
		};
		for (unsigned i = 0; i < 4; i++) {
			write_bytes(probes[i], "x", 1);
			assert(ps1_has_legacy());
			assert(!unlink(probes[i]));
			assert(!ps1_has_legacy());
		}
		_exit(0);
	}
	int status;
	assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
	puts("ps1-move: has_legacy clean-card check skips disc opens and fails closed");
}

typedef struct {
	const char *paths[4];
	const char *titles[4];
	unsigned count;
	unsigned plan_calls;
	unsigned move_calls;
	unsigned cancel_after_plans;
	bb_move_plan plans[4];
} ps1_batch_ctx_t;

static bool batch_plan_cb(unsigned index, char *title, size_t cap, unsigned *planned, unsigned *receipted, void *arg)
{
	ps1_batch_ctx_t *b = arg;
	b->plan_calls++;
	if (!ps1_plan_path(b->paths[index], &b->plans[index]))
		return false;
	snprintf(title, cap, "%s", b->titles[index]);
	*planned = b->plans[index].files;
	*receipted = b->plans[index].receipted;
	return true;
}

static bbm_one batch_move_cb(unsigned index, void *arg)
{
	ps1_batch_ctx_t *b = arg;
	b->move_calls++;
	switch (ps1_move_path(b->paths[index])) {
	case 0: return BBM_ONE_MOVED;
	case 2: return BBM_ONE_DEFERRED;
	default: return BBM_ONE_FAILED;
	}
}

static bool batch_cancel_cb(void *arg)
{
	ps1_batch_ctx_t *b = arg;
	return b->cancel_after_plans && b->plan_calls >= b->cancel_after_plans;
}

static void seed_three_ps1_games(ps1_batch_ctx_t *b)
{
	memset(b, 0, sizeof *b);
	b->count = 4;
	b->paths[0] = "sdmc:/roms/Alpha.bin";          b->titles[0] = "Alpha";
	b->paths[1] = "sdmc:/roms/Beta.bin";           b->titles[1] = "Beta";
	b->paths[2] = "sdmc:/roms/Gamma (Disc 1).bin"; b->titles[2] = "Gamma (Disc 1)";
	b->paths[3] = "sdmc:/roms/Delta.bin";          b->titles[3] = "Delta";

	write_bytes(b->paths[0], "ALPHA-DISC-ONE-IMAGE-BYTES", 26);
	write_bytes(b->paths[1], "BETA-DISC-ONE-IMAGE-BYTES!", 26);
	write_bytes(b->paths[2], "GAMMA-DISC-ONE-IMAGE-BYTES", 26);
	write_bytes(b->paths[3], "DELTA-UNPLAYED-DISC-BYTES!", 26);

	const char *id_a = "# BreadBox: the game these saves belong to\nversion=1\nsize=26\nfirst=SLUS00101\nserial=SLUS00101\ndisc=/roms/alpha.bin\n";
	const char *id_b = "# BreadBox: the game these saves belong to\nversion=1\nsize=26\nfirst=SLUS00102\nserial=SLUS00102\ndisc=/roms/beta.bin\n";
	const char *id_g = "# BreadBox: the game these saves belong to\nversion=1\nsize=26\nfirst=SLUS00103\nserial=SLUS00103\nserial=SLUS00104\ndisc=/roms/gamma (disc 1).bin\n";
	write_bytes(BBP_SAVES_DIR "/Alpha.id", id_a, strlen(id_a));
	write_bytes(BBP_SAVES_DIR "/Beta.id", id_b, strlen(id_b));
	write_bytes(BBP_SAVES_DIR "/Gamma (Disc 1).id", id_g, strlen(id_g));

	/* Alpha: 8 files (memory card, Continue + pic, Postcard 1 + pic, settings, Cheats.cht, Cheats on.ini). */
	write_valid_card(BBP_SAVES_DIR "/Alpha.srm", 11);
	write_bytes(BBP_STATES_DIR "/Alpha.sta", "CONT-ALPHA", 10);
	write_bytes(BBP_STATES_DIR "/Alpha.sta.thm", "THM-CA", 6);
	write_bytes(BBP_STATES_DIR "/Alpha.st0", "PC1-ALPHA", 9);
	write_bytes(BBP_STATES_DIR "/Alpha.st0.thm", "THM-P1", 6);
	write_bytes(BBP_GAMES_DIR "/Alpha.ini", "smooth=1\n", 9);
	write_bytes(BBP_CHEATS_DIR "/Alpha.cht", "cheats = 0\n", 11);
	write_bytes(BBP_CHEATS_DIR "/Alpha.codes", "deadbeef\n", 9);

	/* Beta: 4 files (memory card + .bak companion, Continue, settings). */
	write_valid_card(BBP_SAVES_DIR "/Beta.srm", 12);
	write_valid_card(BBP_SAVES_DIR "/Beta.srm.bak", 13);
	write_bytes(BBP_STATES_DIR "/Beta.sta", "CONT-BETA", 9);
	write_bytes(BBP_GAMES_DIR "/Beta.ini", "smooth=0\n", 9);

	/* Gamma: 3 files (card, Postcard 2 + pic); its two Game Code cards stay where 0.9.5 keeps them. */
	write_valid_card(BBP_SAVES_DIR "/Gamma (Disc 1).srm", 14);
	write_valid_card(BBP_SAVES_DIR "/SLUS-00103_1.mcd", 15);
	write_valid_card(BBP_SAVES_DIR "/SLUS-00104_1.mcd", 16);
	write_bytes(BBP_STATES_DIR "/Gamma (Disc 1).st1", "PC2-GAMMA", 9);
	write_bytes(BBP_STATES_DIR "/Gamma (Disc 1).st1.thm", "THM-G2", 6);

	/* Shared cards belong to no game: never counted or moved (they stay at their 0.9.5 paths). */
	write_valid_card(BBP_SAVES_DIR "/pcsx-card1.mcd", 17);
	write_valid_card(BBP_SAVES_DIR "/pcsx-card2.mcd", 18);
}

static void run_stage_cut_resume(const char *sub, unsigned cut_stage)
{
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		init_fresh_card_dir(sub);
		ps1_batch_ctx_t b;
		seed_three_ps1_games(&b);
		assert(ps1_has_legacy());

		/* Verify initial count-only plan before any move writes zero files. */
		bb_move_plan initial[4];
		ps1_plan_scope(true);
		for (unsigned i = 0; i < 4; i++)
			assert(ps1_plan_path(b.paths[i], &initial[i]));
		ps1_plan_scope(false);
		assert(access(BB_PROGRESS_ROOT "/PlayStation", F_OK) != 0);
		assert(initial[0].files == 8 && initial[0].receipted == 0 && sum_by_kind(&initial[0]) == 8);
		assert(initial[0].by_kind[BB_PLAN_MEMORY_CARD] == 1 && initial[0].by_kind[BB_PLAN_CONTINUE] == 1 &&
		       initial[0].by_kind[BB_PLAN_STATE] == 1 && initial[0].by_kind[BB_PLAN_POSTCARD_PIC] == 2 &&
		       initial[0].by_kind[BB_PLAN_SETTINGS] == 1 && initial[0].by_kind[BB_PLAN_CHEATS] == 2);
		assert(initial[1].files == 4 && initial[1].receipted == 0 && sum_by_kind(&initial[1]) == 4);
		assert(initial[1].by_kind[BB_PLAN_MEMORY_CARD] == 2 && initial[1].by_kind[BB_PLAN_CONTINUE] == 1 &&
		       initial[1].by_kind[BB_PLAN_SETTINGS] == 1);
		assert(initial[2].files == 3 && initial[2].receipted == 0 && sum_by_kind(&initial[2]) == 3);
		assert(initial[3].files == 0 && initial[3].receipted == 0 && initial[3].kinds_mask == 0);

		/* Stage 0: cancel mid-plan after planning Game 0 -> zero partial state. */
		if (cut_stage == 0) {
			bbm_progress_store st;
		bbm_progress_init(&st);
			b.cancel_after_plans = 1;
			bbm_plan_batch batch = {.count = b.count, .plan = batch_plan_cb, .move = batch_move_cb,
				.cancel = batch_cancel_cb, .context = &b};
			bbm_totals t = bbm_move_all_planned(&st, &batch);
			assert(t.stopped && t.moved == 0 && b.plan_calls == 1 && b.move_calls == 0);
			assert(access(BB_PROGRESS_ROOT "/PlayStation", F_OK) != 0);
			_exit(0);
		}

		/* Pre-move cut_stage-1 games cleanly, then inject a power cut mid-copy on game cut_stage-1 (if <=3). */
		unsigned done_before = cut_stage <= 3 ? cut_stage - 1 : 3;
		for (unsigned i = 0; i < done_before; i++)
			assert(ps1_move_path(b.paths[i]) == 0);
		if (cut_stage <= 3) {
			pid_t cut = fork();
			assert(cut >= 0);
			if (!cut) {
				fault_mode = CUT;
				fault_at = 3;
				_exit(ps1_move_path(b.paths[done_before]));
			}
			int cs;
			assert(waitpid(cut, &cs, 0) == cut && WIFEXITED(cs) && WEXITSTATUS(cs) == 42);
		}

		/* Resume with bbm_move_all_planned: already-receipted games count as done and are skipped. */
		bbm_progress_store st;
		bbm_progress_init(&st);
		bbm_plan_batch batch = {.count = b.count, .plan = batch_plan_cb, .move = batch_move_cb, .context = &b};
		ps1_plan_scope(true);
		bbm_totals t = bbm_move_all_planned(&st, &batch);
		ps1_plan_scope(false);
		bbm_progress snap;
		assert(bbm_progress_read(&st, &snap));
		if (snap.phase != BBM_PHASE_DONE || snap.files_total != 17 || snap.files_done != 17)
			fprintf(stderr, "%s: phase=%d total=%u done=%u failed=%u plan=%u deferred=%u\n",
				sub, snap.phase, snap.files_total, snap.files_done, t.failed, t.plan_failed, t.deferred);
		assert(snap.phase == BBM_PHASE_DONE && snap.files_total == 15 && snap.files_done == 15);
		assert(snap.failed_files == 0 && snap.failed_games == 0);
		assert(!t.stopped && t.failed == 0 && t.deferred == 0);
		assert(t.nothing == done_before && t.moved == 3 - done_before);
		assert(b.move_calls == 3 - done_before);
		assert(!stage_dirs(BB_PROGRESS_ROOT "/PlayStation"));

		/* Post-move plan matches pre-move plan file-for-file and kind-for-kind, all receipted. */
		for (unsigned i = 0; i < 3; i++) {
			bb_move_plan after;
			assert(ps1_plan_path(b.paths[i], &after));
			assert(after.files == initial[i].files && after.receipted == initial[i].files);
			assert(after.kinds_mask == initial[i].kinds_mask);
			assert(!memcmp(after.by_kind, initial[i].by_kind, sizeof after.by_kind));
		}
		_exit(0);
	}
	int status;
	assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

static void test_plan_batch_and_cut_resume(void)
{
	run_stage_cut_resume("plan-cancel", 0);
	run_stage_cut_resume("plan-cut-g0", 1);
	run_stage_cut_resume("plan-cut-g1", 2);
	run_stage_cut_resume("plan-cut-g2", 3);
	run_stage_cut_resume("plan-all-done", 4);
	puts("ps1-move: plan_path == move, cancel mid-plan, and cut-at-every-stage resume pass");
}

/* The shipping rule (folder base 2c172cab0): a launch never moves a game. A PlayStation game not moved yet starts on its
 * released files, the batch behind the menu moves it; a batch cut at any step and a launch in between leave every byte
 * where a start finds it (the released files, or the committed folder), and the next batch finishes the move. */
extern bool bbp_host_launch_moves;

static bool file_is_text(const char *path, const char *want)
{
	FILE *f = fopen(path, "rb");
	char got[64];
	size_t n = f ? fread(got, 1, sizeof got, f) : 0;
	if (f) fclose(f);
	return f && n == strlen(want) && !memcmp(got, want, n);
}

static int ship_cut_case(unsigned at)
{
	char sub[48], folder[600];
	snprintf(sub, sizeof sub, "ship-cut-%u", at);
	init_fresh_card_dir(sub);
	ps1_batch_ctx_t b;
	seed_three_ps1_games(&b);
	assert(bbg_boot(BB_PROGRESS_ROOT));
	bbp_host_launch_moves = false;
	/* not moved yet: the start plays the released files and makes no folder (Delta has nothing on the card) */
	assert(ps1_launch_progress_for_save(b.paths[0], "Alpha") == BBP_ROUTE_LEGACY && !ps1_progress_active_dir());
	bbp_session_end();
	assert(ps1_launch_progress_for_save(b.paths[3], "Delta") == BBP_ROUTE_LEGACY && !ps1_progress_active_dir());
	bbp_session_end();
	assert(access(BB_PROGRESS_ROOT "/PlayStation", F_OK) != 0);
	/* the batch, cut at step `at` of the first game's move */
	pid_t cut = fork();
	assert(cut >= 0);
	if (!cut) {
		ops = 0;
		fault_mode = CUT;
		fault_at = at;
		_exit(ps1_move_path(b.paths[0]) == 0 ? 0 : 43);
	}
	int cs;
	assert(waitpid(cut, &cs, 0) == cut && WIFEXITED(cs) && (WEXITSTATUS(cs) == 0 || WEXITSTATUS(cs) == 42));
	/* a start between the cut and the next batch: the released files, or the committed folder, every byte; it plays and
	 * writes newer progress where its session puts it */
	bbp_route_result r = ps1_launch_progress_for_save(b.paths[0], "Alpha");
	assert(r == BBP_ROUTE_LEGACY || r == BBP_ROUTE_NEW);
	if (r == BBP_ROUTE_NEW) {
		snprintf(folder, sizeof folder, "%s/Slot 1/Continue.state", ps1_progress_active_dir());
		assert(file_is_text(folder, "CONT-ALPHA"));
	} else {
		assert(file_is_text(BBP_STATES_DIR "/Alpha.sta", "CONT-ALPHA") && file_is_text(BBP_GAMES_DIR "/Alpha.ini", "smooth=1\n"));
	}
	char session[600];
	assert(ps1_route_progress(session, sizeof session, BBP_STATES_DIR, "Alpha", BBP_LOOSE_AUTO_EXT) > 0);
	assert(r == BBP_ROUTE_NEW ? strstr(session, "/Slot 1/Continue.state") != NULL : !strcmp(session, BBP_STATES_DIR "/Alpha.sta"));
	write_bytes(session, "CONT-NEWER", 10);
	struct timespec later[2] = {{.tv_sec = time(NULL) + 3600}, {.tv_sec = time(NULL) + 3600}};
	assert(!utimensat(AT_FDCWD, session, later, 0));
	bbp_session_end();
	ps1_progress_clear();
	/* the next batch behind the menu finishes it; the start then plays the folder */
	bbm_progress_store st;
	bbm_progress_init(&st);
	bbm_plan_batch batch = {.count = b.count, .plan = batch_plan_cb, .move = batch_move_cb, .context = &b};
	ps1_plan_scope(true);
	bbm_totals t = bbm_move_all_planned(&st, &batch);
	ps1_plan_scope(false);
	assert(!t.failed && !t.deferred && !t.stopped);
	assert(ps1_launch_progress_for_save(b.paths[0], "Alpha") == BBP_ROUTE_NEW);
	snprintf(folder, sizeof folder, "%s/Slot 1/Continue.state", ps1_progress_active_dir());
	assert(file_is_text(folder, "CONT-NEWER"));   /* the newest progress, carried forward */
	snprintf(folder, sizeof folder, "%s/Settings.ini", ps1_progress_active_dir());
	assert(file_is_text(folder, "smooth=1\n"));
	bbp_session_end();
	ps1_progress_clear();
	assert(!stage_dirs(BB_PROGRESS_ROOT "/PlayStation"));
	return WEXITSTATUS(cs) == 0;
}

static void test_shipping_launch_never_moves(void)
{
	unsigned cuts = 0;
	for (unsigned at = 1;; at++) {
		pid_t pid = fork();
		assert(pid >= 0);
		if (!pid)
			_exit(ship_cut_case(at) ? 10 : 0);
		int st;
		assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && (WEXITSTATUS(st) == 0 || WEXITSTATUS(st) == 10));
		if (WEXITSTATUS(st) == 10)
			break;
		cuts++;
	}
	printf("ps1-move: shipping rule: a start plays the released files, the batch moves the game; a batch cut at each of %u "
		"steps with a start in between keeps every byte, the newest progress that start wrote is carried forward\n", cuts);
}

static void cut_settings_write(const char *name, const char *folder, const char *settings)
{
	for (unsigned at = 1;; at++) {
		write_bytes(settings, "smooth=1\n", 9);
		pid_t pid = fork();
		assert(pid >= 0);
		if (!pid) {
			assert(ps1_settings_bind(name, folder));
			gamecfg_open(name);
			gamecfg_set_int("smooth", 0);
			fault_mode = CUT;
			fault_at = at;
			drain_settings();
			_exit(0);
		}
		int st;
		assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st));
		int code = WEXITSTATUS(st);
		assert(code == 0 || code == 42);
		assert(ps1_settings_bind(name, folder));
		gamecfg_load(name);
		int value = gamecfg_int("smooth", -1);
		assert(!gamecfg_read_failed() && (value == 0 || value == 1));
		if (value == 1) {
			gamecfg_set_int("smooth", 0);
			drain_settings();
		}
		assert_file_matches(settings, (const unsigned char *)"smooth=0\n", 9);
		gamecfg_end();
		if (!code) break;
	}
}

static void test_routed_settings(void)
{
	const char *name = "Settings audit";
	const char *disc = "sdmc:/roms/Settings audit.bin";
	const char *loose = BBP_GAMES_DIR "/Settings audit.ini";
	const unsigned char old[] = "smooth=1\n";
	const unsigned char updated[] = "smooth=0\n";
	char folder[PATH_LEN], settings[PATH_LEN + 16];
	write_bytes(disc, "settings disc", 13);
	write_bytes(loose, old, sizeof old - 1);
	assert(ps1_route_for_save(disc, name, folder, sizeof folder) == BBP_ROUTE_LEGACY);
	assert(!folder[0]);
	assert(ps1_move_path(disc) == 0);
	assert(ps1_route_for_save(disc, name, folder, sizeof folder) == BBP_ROUTE_NEW);
	snprintf(settings, sizeof settings, "%s/Settings.ini", folder);
	assert_file_matches(settings, old, sizeof old - 1);

	/* A queued write survives closing the scope and reopening the same game. */
	assert(ps1_settings_bind(name, folder));
	gamecfg_open(name);
	assert(!gamecfg_read_failed() && gamecfg_int("smooth", -1) == 1);
	gamecfg_set_int("smooth", 0);
	gamecfg_end();
	assert(ps1_settings_bind(NULL, NULL));
	gamecfg_open(name);
	assert(gamecfg_int("smooth", -1) == 1);
	/* Another game's name never reads the bound folder. */
	assert(ps1_settings_bind(name, folder) && !ps1_settings_folder("Settings audit 2"));
	gamecfg_open(name);
	assert(gamecfg_int("smooth", -1) == 0);
	gamecfg_end();
	drain_settings();
	assert_file_matches(loose, old, sizeof old - 1);
	assert_file_matches(settings, updated, sizeof updated - 1);

	cut_settings_write(name, folder, settings);
	assert(ps1_launch_progress_for_save(disc, name) == BBP_ROUTE_NEW);
	assert(ps1_settings_bind(name, ps1_progress_active_dir()));
	gamecfg_load(name);
	assert(gamecfg_int("smooth", -1) == 0);
	assert(gamecfg_reset());
	gamecfg_end();
	/* Reset's queued path remains valid after launch tears down its route. */
	ps1_progress_clear();
	bbp_session_end();
	drain_settings();
	assert(access(settings, F_OK) != 0 && errno == ENOENT);
	assert_file_matches(loose, old, sizeof old - 1);
	assert(ps1_route_for_save(disc, name, folder, sizeof folder) == BBP_ROUTE_NEW);
	assert(ps1_settings_bind(name, folder));
	gamecfg_load(name);
	assert(!gamecfg_read_failed() && gamecfg_get("smooth") == NULL);
	gamecfg_end();

	/* A destination that is not a game folder binds nothing (the caller refuses). */
	assert(!ps1_settings_bind(name, BBP_GAMES_DIR) && !ps1_settings_folder(name));
	assert(ps1_settings_bind(NULL, NULL));
	assert_file_matches(loose, old, sizeof old - 1);
	puts("ps1-move: verified Settings route, queued edit, launch read and reset preserve legacy Settings");
}

/* Before the first receipt the old files are listed again on the card, every
 * kind and slot the move knows plus its backup rings. A postcard that came, or a ring copy that went, between the
 * measure and the copy stops the move (no folder); the next move takes the files as they are then. */
static const char *fresh_change;   /* what the first copied file's progress does to the card */
static unsigned fresh_steps;
static void fresh_progress(unsigned done, unsigned total, void *ctx)
{
	(void)done; (void)total; (void)ctx;
	if (fresh_steps++ || !fresh_change) return;
	if (fresh_change[0] == '+') write_bytes(fresh_change + 1, "NEW-POSTCARD", 12);
	else assert(!unlink(fresh_change + 1));
}

static void test_fresh_look_before_receipt(void)
{
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		init_fresh_card_dir("fresh-look");
		const char *disc1 = "sdmc:/roms/ff7_d1.bin";
		write_bytes(disc1, "DISC1-PLAYSTATION-HEADER-DATA", 29);
		ps1_identity_t id = make_ff7_identity(disc1);
		char p[640], folder[512];
		snprintf(p, sizeof p, "%s/%s.srm", BBP_SAVES_DIR, id.save_name); put_card(p, 1);
		snprintf(p, sizeof p, "%s/%s.sta", BBP_STATES_DIR, id.save_name); put(p, 12000, 8);
		snprintf(p, sizeof p, "%s/%s/00000001-session-1700000001.srm", BBP_BACKUPS_DIR, id.save_name); put(p, 131072, 9);
		char postcard[700], ring[700];
		snprintf(postcard, sizeof postcard, "+%s/%s.st4", BBP_STATES_DIR, id.save_name);
		snprintf(ring, sizeof ring, "-%s", p);
		char card_bak[700];
		snprintf(card_bak, sizeof card_bak, "+%s/%s.srm.bak", BBP_SAVES_DIR, id.save_name);
		const char *changes[] = {postcard, card_bak, ring};
		assert(bbg_boot(BB_PROGRESS_ROOT));   /* this card's own fence, as the app boots it */
		for (unsigned c = 0; c < 3; c++) {
			fresh_change = changes[c];
			fresh_steps = 0;
			assert(ps1_progress_route(&id, folder, sizeof folder, true, NULL, fresh_progress, NULL) == BBP_ROUTE_LEGACY);
			assert(fresh_steps > 0 && !folder[0]);
			assert(ps1_progress_route(&id, folder, sizeof folder, false, NULL, NULL, NULL) == BBP_ROUTE_LEGACY);
		}
		fresh_change = NULL;
		/* a folder named after the game (0.9.5's Toss journal after a cut) is no old file: skipped by its type */
		snprintf(p, sizeof p, "%s/%s.st2.toss-journal.init1", BBP_STATES_DIR, id.save_name);
		assert(!__real_mkdir(p, 0700));
		assert(ps1_progress_route(&id, folder, sizeof folder, true, NULL, fresh_progress, NULL) == BBP_ROUTE_NEW);
		snprintf(p, sizeof p, "%s/Slot 1/Memory card 1.mcr.bak", folder);
		assert(!access(p, F_OK));   /* the card copy that came is in the folder */
		snprintf(p, sizeof p, "%s/Slot 1/Postcard 5.state", folder);
		assert(!access(p, F_OK));   /* the postcard that came is in the folder */
		_exit(0);
	}
	int st;
	assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
	puts("ps1-move: a postcard or card that came, or a ring copy that went, after the measure stops the first move; the next takes all; a Toss folder is skipped");
}

/* A 0.9.5 Start over cut after its record was written, or a postcard Toss journal
 * boot could not finish, holds the first move: the game plays its 0.9.5 files; once the archive is finished the move
 * takes the ring with the archived Continue, so the Older list of the new session shows it. */
static int start_over_case(unsigned at)
{
	char sub[48], folder[512];
	snprintf(sub, sizeof sub, "start-over-%u", at);
	init_fresh_card_dir(sub);
	ps1_identity_t id;
	assert(ps1_identity_for_name("Juliet", &id) && id.tag[0]);
	put_card(BBP_SAVES_DIR "/Juliet.srm", 30);
	put(BBP_STATES_DIR "/Juliet.sta", 12000, 31);
	put(BBP_STATES_DIR "/Juliet.sta.bak", 12000, 32);
	put(BBP_BACKUPS_DIR "/Juliet/00000001-exit-1700000001.sta", 12000, 33);
	assert(bbg_boot(BB_PROGRESS_ROOT));
	hist_copy copies[] = {{BBP_STATES_DIR "/Juliet.sta.bak", NULL, HIST_EXIT, 1700000100},
	                      {BBP_STATES_DIR "/Juliet.sta.tmp", NULL, HIST_EXIT, 1700000100},
	                      {BBP_STATES_DIR "/Juliet.sta", NULL, HIST_START, 1700000100}};
	pid_t g = fork();
	assert(g >= 0);
	if (!g) {
		ops = 0;
		fault_at = at;
		fault_mode = CUT;
		_exit(history_adopt_copies("Juliet", ".sta", copies, 3, NULL) ? 0 : 43);
	}
	int st;
	assert(waitpid(g, &st, 0) == g && WIFEXITED(st) && (WEXITSTATUS(st) == 0 || WEXITSTATUS(st) == 42));
	struct stat sb;
	if (!stat(BBP_BACKUPS_DIR "/Juliet/.start-over", &sb)) {
		/* the upgrade's start: nothing moves, nothing of the ring or the old files changes */
		assert(ps1_progress_route(&id, folder, sizeof folder, true, NULL, NULL, NULL) == BBP_ROUTE_LEGACY && !folder[0]);
		assert(ps1_progress_route(&id, folder, sizeof folder, true, NULL, NULL, NULL) == BBP_ROUTE_LEGACY);
		assert(history_archive_pending("Juliet"));
	}
	if (WEXITSTATUS(st))   /* cut: 0.9.5's next Start over resumes it (or makes it, cut before its record) */
		assert(history_adopt_copies("Juliet", ".sta", copies, 3, NULL));
	assert(stat(BBP_BACKUPS_DIR "/Juliet/.start-over", &sb) && errno == ENOENT);
	assert(ps1_progress_route(&id, folder, sizeof folder, true, NULL, NULL, NULL) == BBP_ROUTE_NEW);
	hist_entry_t e[4];
	/* the old ring's entry and the archived Continue with its backup copy, listed in the new session's Older */
	assert(history_list(id.backup_group, false, e, 4) == 3);
	return WEXITSTATUS(st) == 0;
}

static void test_unfinished_journals_defer(void)
{
	unsigned cuts = 0;
	for (unsigned at = 1;; at++) {
		pid_t pid = fork();
		assert(pid >= 0);
		if (!pid)
			_exit(start_over_case(at) ? 10 : 0);
		int st;
		assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && (WEXITSTATUS(st) == 0 || WEXITSTATUS(st) == 10));
		if (WEXITSTATUS(st) == 10)
			break;
		cuts++;
	}
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		init_fresh_card_dir("toss-journal");
		ps1_identity_t id;
		char folder[512];
		assert(ps1_identity_for_name("Kilo", &id));
		put_card(BBP_SAVES_DIR "/Kilo.srm", 40);
		put(BBP_STATES_DIR "/Kilo.st3", 12000, 41);
		assert(!__real_mkdir(BBP_STATES_DIR "/Kilo.st3.toss-journal", 0700));
		assert(bbg_boot(BB_PROGRESS_ROOT));
		assert(ps1_progress_route(&id, folder, sizeof folder, true, NULL, NULL, NULL) == BBP_ROUTE_LEGACY && !folder[0]);
		assert(!rmdir(BBP_STATES_DIR "/Kilo.st3.toss-journal"));   /* boot finished it */
		assert(ps1_progress_route(&id, folder, sizeof folder, true, NULL, NULL, NULL) == BBP_ROUTE_NEW);
		_exit(0);
	}
	int st;
	assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
	printf("ps1-move: a 0.9.5 Start over cut at each of %u steps, or an unfinished Toss journal, holds the first move; "
		"once finished, the archived Continue is in the moved ring\n", cuts);
}

#include "ps1_slot_paths.h"

int main(void)
{
	(void)__real_mkdir("sdmc:", 0700);
	(void)__real_mkdir("sdmc:/3ds", 0700);
	(void)__real_mkdir(BBP_ROOT, 0700);
	test_clean_card_has_legacy_and_plan();
	test_plan_batch_and_cut_resume();
	test_shipping_launch_never_moves();
	test_save_slot_paths();
	test_formatter_and_paths();
	test_loose_names_and_owner_verify();
	test_move_faults_and_resync();
	test_routed_settings();
	test_fresh_look_before_receipt();
	test_unfinished_journals_defer();
	return 0;
}
