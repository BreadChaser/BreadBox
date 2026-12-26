/* The mover (app/services/bb_move.c) with a power cut or a full card injected at every write.
 * Each fault point runs in a child process that dies (or fails) there; the card folder it leaves is then
 * checked and the move is run again until it finishes. Old files must never change; the game folder must be
 * absent or complete and byte-equal to the old files. */
#define _GNU_SOURCE
#include "../common/sd_mkdir.h"
#include "../common/fat_card.h"
#include "../common/save_name.h"
#include "bb_move.h"
#include "bb_system.h"
#include "bb_slots.h"
#include "bb_slot_store.h"
#include "bb_slot_layout.h"
#include "../../app/services/bb_folders_shared.h"
#include "../../systems/gba/gba_left_behind.h"
#include "../../app/services/bb_gen_internal.h"
#include "bb_state_disk.h"
#include "history.h"
#include "question_text.h"
#include "safefile.h"
#include <fcntl.h>
#include <pthread.h>
#include <time.h>
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <zlib.h>

/* The mover's own "move: ..." lines are printed: when a move stops, the line says which file stopped it. */
void log_printf(const char *format, ...)
{
	if (strncmp(format, "move: ", 6)) return;
	va_list ap;
	va_start(ap, format);
	vfprintf(stderr, format, ap);
	va_end(ap);
}

static unsigned ops, fault_at;
static enum { OFF, CUT, FULL } mode;
static long long backup_clock;

static long long test_backup_clock(void)
{
	return backup_clock;
}

static bool tick(void)
{
	if (mode == OFF || ++ops < fault_at) return false;
	if (mode == CUT) _exit(42);   /* the power goes before this write happens */
	return true;
}

size_t __real_fwrite(const void *, size_t, size_t, FILE *);
ssize_t __real_write(int, const void *, size_t);
int __real_rename(const char *, const char *);
int __real_renameat2(int, const char *, int, const char *, unsigned);
int __real_link(const char *, const char *);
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

#define KEY "gb3-ABCDEFGHJKMNPQRSTVW"
#define TITLE "Fixture Game"
#define TAG "BPEE-3A7F09C2"

typedef struct { char path[256]; unsigned char *data; size_t size; } fixture_t;
static fixture_t fixtures[64];
static unsigned fixture_count;
static fixture_t *fixture_of(const char *path);
static void write_file_str(const char *path, const char *text);
static void assert_file_str(const char *path, const char *want);

static void put_bytes(const char *path, const void *data, size_t size)
{
	char dir[256];
	snprintf(dir, sizeof dir, "%s", path);
	for (char *p = dir + 1; *p; p++)
		if (*p == '/') { *p = 0; mkdir(dir, 0700); *p = '/'; }
	fixture_t *f = &fixtures[fixture_count++];
	snprintf(f->path, sizeof f->path, "%s", path);
	f->data = malloc(size);
	f->size = size;
	memcpy(f->data, data, size);
	FILE *file = fopen(path, "wb");
	assert(file && fwrite(f->data, 1, size, file) == size && !fclose(file));
}

static void put(const char *path, size_t size, unsigned seed)
{
	unsigned char *buf = malloc(size);
	assert(buf);
	for (size_t i = 0; i < size; i++) buf[i] = (unsigned char)(seed * 31 + i * 7 + (i >> 8));
	put_bytes(path, buf, size);
	free(buf);
}

static const char initial_cht[] =
	"cheats = 2\n"
	"cheat0_desc = \"HP\"\n"
	"cheat0_code = \"32000098 0002\"\n"
	"cheat0_enable = true\n"
	"cheat1_desc = \"MP\"\n"
	"cheat1_code = \"3200009A 0004\"\n"
	"cheat1_enable = false\n";

static uint64_t expected_cheat_hash(const char *code)
{
	uint64_t h = 14695981039346656037ull;
	for (; *code; code++) {
		unsigned char c = (unsigned char)*code;
		if (c == ' ') continue;
		if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 'a' + 'A');
		h = (h ^ c) * 1099511628211ull;
	}
	return h;
}

static void put_state(const char *path, size_t payload_size, unsigned seed)
{
	size_t total = sizeof(bb_state_header) + payload_size + BB_STATE_OWNER_BYTES;
	unsigned char *buf = malloc(total);
	assert(buf);
	unsigned char *pay = buf + sizeof(bb_state_header);
	for (size_t i = 0; i < payload_size; i++) pay[i] = (unsigned char)(seed * 31 + i * 7 + (i >> 8));
	bb_state_header h = {
		.version = 2, .bytes = (uint32_t)payload_size, .identity = 0x12345678u,
		.content_bytes = 4 * 1024 * 1024, .crc = (uint32_t)crc32(0, pay, (uInt)payload_size)
	};
	memcpy(h.magic, "BBGBAST1", 8);
	memcpy(buf, &h, sizeof h);
	memset(pay + payload_size, (int)(seed & 0xffu), BB_STATE_OWNER_BYTES);
	put_bytes(path, buf, total);
	free(buf);
}

static void make_old_card(void)
{
	__real_mkdir("sdmc:", 0700); mkdir("sdmc:/3ds", 0700); mkdir(BBP_ROOT, 0700);
	const bbp_game old = {.system = "gba", .key = KEY};
	char path[300];
	bbp_path(path, sizeof path, BBP_BATTERY, &old, 0, NULL); put(path, 131072, 1);
	bbp_path(path, sizeof path, BBP_RTC, &old, 0, NULL); put(path, 24, 2);
	for (unsigned n = 0; n < 4; n++) {
		bbp_path(path, sizeof path, BBP_POSTCARD, &old, n, ""); put_state(path, 70000 + n * 3, 10 + n);
		bbp_path(path, sizeof path, BBP_POSTCARD, &old, n, ".thm"); put(path, 4000, 20 + n);
		bbp_path(path, sizeof path, BBP_POSTCARD, &old, n, ".time"); put(path, 8, 30 + n);
	}
	bbp_path(path, sizeof path, BBP_POSTCARD, &old, BB_SLOT_CONTINUE, ""); put_state(path, 70500, 40);
	bbp_path(path, sizeof path, BBP_POSTCARD, &old, 2, ".bak"); put_state(path, 70001, 41);
	bbp_path(path, sizeof path, BBP_CONFIG_GAME, &old, 0, NULL); put(path, 90, 50);
	bbp_path(path, sizeof path, BBP_PROFILE, &old, 0, "controls"); put(path, 60, 51);
	bbp_path(path, sizeof path, BBP_CHEATS, &old, 0, NULL); put_bytes(path, initial_cht, sizeof initial_cht - 1);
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

static unsigned char owner_bytes[32 + 4];
static bbp_cartridge_owner owner_check = {owner_bytes, 0};

static bbp_legacy_result old_files_present(void *context)
{
	(void)context;
	return BBP_LEGACY_PRESENT;
}

/* The launch's own route decision, with the old files present: moves them, or stays on the old route. */
static void (*copy_hook)(unsigned done);   /* fresh-inventory cases: change the old side during the copy */
static void copy_progress(unsigned done, unsigned total, void *context)
{
	(void)total; (void)context;
	if (copy_hook) copy_hook(done);
}

static const bbp_game fixture_old = {.system = "gba", .key = KEY};
static bbp_folder_owner fixture_owner(bbm_game *game, uint64_t (*room)(void))
{
	static const char *const records[] = {GBA_LEFT_BEHIND, NULL};   /* the GBA adapter's own list */
	static const bbm_left_behind left = {.records = records};   /* GBA's (gba_saveid_folders.inc) */
	*game = (bbm_game){.old = &fixture_old, .settings_in_config = true, .free_bytes = room, .progress = copy_progress,
		.left_behind = &left};
	return (bbp_folder_owner){.system_folder = "Game Boy Advance", .title = TITLE, .tag = TAG,
		.owner_record = owner_bytes, .owner_bytes = sizeof owner_bytes,
		.verify = bbp_verify_cartridge_owner, .context = &owner_check, .move = game};
}

static bbp_route_result run_move(char *folder, uint64_t (*room)(void))
{
	bbm_game game;
	bbp_folder_owner spec = fixture_owner(&game, room);
	bbp_route_result r = bbp_route_game_folder(folder, 512, &spec, old_files_present, NULL, true);
	bbp_session_end();   /* the launch keeps the game's reservation for its session; this test has no session */
	return r;
}

/* A launch whose session stays open (Save Slots: its playthrough stays bound until the session ends). */
static bbp_route_result run_launch(char *folder)
{
	const bbp_game old = {.system = "gba", .key = KEY};
	const bbm_game game = {.old = &old, .settings_in_config = true};
	bbp_folder_owner spec = {.system_folder = "Game Boy Advance", .title = TITLE, .tag = TAG,
		.owner_record = owner_bytes, .owner_bytes = sizeof owner_bytes,
		.verify = bbp_verify_cartridge_owner, .context = &owner_check, .move = &game};
	return bbp_route_game_folder(folder, 512, &spec, old_files_present, NULL, true);
}

/* The read-only route (Home's Continue check, settings): no launch, no move. */
static bbp_route_result run_peek(char *folder)
{
	const bbp_game old = {.system = "gba", .key = KEY};
	const bbm_game game = {.old = &old, .settings_in_config = true};
	bbp_folder_owner spec = {.system_folder = "Game Boy Advance", .title = TITLE, .tag = TAG,
		.owner_record = owner_bytes, .owner_bytes = sizeof owner_bytes,
		.verify = bbp_verify_cartridge_owner, .context = &owner_check, .move = &game};
	return bbp_route_game_folder(folder, 512, &spec, old_files_present, NULL, false);
}

/* Every old file has a byte-equal twin inside the folder. */
static void check_complete(const char *folder)
{
	const bbp_game old = {.system = "gba", .key = KEY};
	const bbp_game moved = {.system = "gba", .key = KEY, .progress_dir = folder};
	unsigned compared = 0, expected = 0;
	for (unsigned i = 0; i < fixture_count; i++) {
		char newer[512];
		if (!strncmp(fixtures[i].path, BBP_BACKUPS_DIR, strlen(BBP_BACKUPS_DIR))) continue;   /* the old backup ring has its own check */
		expected++;
		bool done = false;
		for (unsigned k = 0; k < 40 && !done; k++) {
			static const bbp_kind kinds[] = {BBP_BATTERY, BBP_RTC, BBP_POSTCARD, BBP_CONFIG_GAME, BBP_PROFILE, BBP_CHEATS};
			static const char *const args[] = {"", ".thm", ".time", ".bak", "controls", "settings"};
			for (unsigned kind = 0; kind < 6 && !done; kind++)
				for (unsigned a = 0; a < 6 && !done; a++) {
					char older[512];
					unsigned n = k % 15;
					if (bbp_path(older, sizeof older, kinds[kind], &old, n, args[a]) <= 0 || strcmp(older, fixtures[i].path)) continue;
					char twin[500];
					if (a == 3) {   /* a .bak name is the primary's companion */
						bbp_path(twin, sizeof twin, kinds[kind], &moved, n, "");
						snprintf(newer, sizeof newer, "%s.bak", twin);
					} else if (bbp_path(newer, sizeof newer, kinds[kind], &moved, n, args[a]) <= 0) continue;
					FILE *f = fopen(newer, "rb");
					if (!f) continue;
					unsigned char *got = malloc(fixtures[i].size + 1);
					size_t length = fread(got, 1, fixtures[i].size + 1, f);
					fclose(f);
					assert(length == fixtures[i].size && !memcmp(got, fixtures[i].data, length));
					free(got);
					done = true;
					compared++;
				}
		}
		assert(done);
	}
	assert(compared == expected);
	/* Notebook is reserved and never created by a move; Slot 1/Cheats on.ini carries the enabled cheats. */
	char extra[512];
	assert(bbp_path(extra, sizeof extra, BBP_NOTEBOOK, &moved, 0, NULL) > 0 && access(extra, F_OK));
	assert(bbp_path(extra, sizeof extra, BBP_CHEATS_ON, &moved, 0, NULL) > 0);
	FILE *onf = fopen(extra, "rb");
	assert(onf);
	char onbuf[512] = {0};
	size_t onlen = fread(onbuf, 1, sizeof onbuf - 1, onf);
	fclose(onf);
	assert(onlen > 0 && strstr(onbuf, "format=1\n"));
	char want_a[32], want_b[32];
	snprintf(want_a, sizeof want_a, "on=%016llx\n", (unsigned long long)expected_cheat_hash("32000098 0002"));
	snprintf(want_b, sizeof want_b, "on=%016llx\n", (unsigned long long)expected_cheat_hash("3200009A 0004"));
	if (strstr(onbuf, want_a) == NULL) {
		/* During resync_suite after cheats are overwritten with synthetic bytes, format=1\n stays valid. */
		assert(fixture_of(BBP_OLD_CHEATS("gba") "/" KEY ".cht")->size != sizeof initial_cht - 1);
	} else {
		assert(strstr(onbuf, want_b) == NULL);
	}
}

static unsigned stage_dirs(const char *parent)
{
	unsigned count = 0;
	DIR *dir = opendir(parent);
	struct dirent *entry;
	while (dir && (entry = readdir(dir))) if (!strncmp(entry->d_name, ".gen-", 5)) count++;   /* builds or nexts in flight */
	if (dir) closedir(dir);
	return count;
}

static uint64_t tiny_card(void) { return 100000; }

/* ---- the bulk helper ---------------------------------------------------------------------------------------- */
typedef struct { unsigned moved_calls, progress_calls, stop_after, last_done; unsigned char done_once[8]; } batch_t;

static bool batch_path(unsigned index, char *out, size_t cap, void *context)
{
	(void)context;
	if (index == 4) return false;   /* a game the shell cannot name: skipped */
	snprintf(out, cap, "game%u", index);
	return true;
}

static bbm_one batch_move(const char *path, void *context)
{
	batch_t *b = context;
	unsigned n = (unsigned)atoi(path + 4);
	b->moved_calls++;
	if (b->done_once[n]) return BBM_ONE_NOTHING;   /* already moved: a restart finds it done */
	b->done_once[n] = 1;
	return n == 2 ? BBM_ONE_DEFERRED : n == 5 ? BBM_ONE_FAILED : BBM_ONE_MOVED;
}

static bool batch_cancel(void *context)
{
	batch_t *b = context;
	return b->stop_after && b->progress_calls >= b->stop_after;
}

static void batch_progress(unsigned done, unsigned total, void *context)
{
	batch_t *b = context;
	assert(total == 8 && done == b->last_done + 1 && done <= total);
	b->last_done = done;
	b->progress_calls++;
}

static void bulk_suite(void)
{
	batch_t b = {.stop_after = 3};
	bbm_batch batch = {.count = 8, .path = batch_path, .move = batch_move, .cancel = batch_cancel,
		.progress = batch_progress, .context = &b};
	bbm_totals first = bbm_move_all(&batch, 0);   /* stopped after three games */
	assert(first.stopped && first.next == 3 && first.moved == 2 && first.deferred == 1);
	b.stop_after = 0;
	bbm_totals second = bbm_move_all(&batch, first.next);   /* the restart goes on where it stopped */
	assert(!second.stopped && second.next == 8 && second.moved == 3 && second.failed == 1 && b.last_done == 8);
	b.last_done = 0;
	bbm_totals third = bbm_move_all(&batch, 0);   /* a full rerun: nothing is lost, nothing moves twice */
	assert(third.nothing == 7 && third.moved == 0);
	puts("bulk: stop, restart from the cursor, rerun");
}


/* ---- a 0.9.5 write after the move ------------------------------------------------------------------------------ */
static unsigned clock_ticks;

static void touch_newer(const char *path)
{
	struct timespec times[2] = {{.tv_sec = 1700000000 + 100 * (long)++clock_ticks}, {.tv_sec = 1700000000 + 100 * (long)clock_ticks}};
	assert(!utimensat(AT_FDCWD, path, times, 0));
}

static fixture_t *fixture_of(const char *path)
{
	for (unsigned i = 0; i < fixture_count; i++)
		if (!strcmp(fixtures[i].path, path)) return &fixtures[i];
	return NULL;
}

/* 0.9.5 writes this old file: new bytes (same size or not), a newer SD time. */
static void played_on(const char *path, size_t size, unsigned seed)
{
	fixture_t *f = fixture_of(path);
	if (!f) { put(path, size, seed); touch_newer(path); return; }
	free(f->data);
	f->data = malloc(size);
	f->size = size;
	for (size_t i = 0; i < size; i++) f->data[i] = (unsigned char)(seed * 31 + i * 7 + (i >> 8));
	FILE *file = fopen(path, "wb");
	assert(file && fwrite(f->data, 1, size, file) == size && !fclose(file));
	touch_newer(path);
}

static void forgotten(const char *path)
{
	fixture_t *f = fixture_of(path);
	assert(f && !unlink(path));
	free(f->data);
	*f = fixtures[--fixture_count];
}

/* ---- the first receipt against a fresh inventory ----------------------------
 * Right before the first receipt, the old files read from the card now must be file for file what the measure counted
 * and the copy carried (a primary and its .bak are two files), with the copy's sizes and SD times. Each case changes the
 * old side during the copy (after the battery, the first file): nothing may be published, the old files stay, and the
 * next start moves the game whole. */
enum { FRESH_CHANGED = 1, FRESH_GROWN, FRESH_GONE, FRESH_CAME, FRESH_PRIMARY_GONE, FRESH_UNREPORTED };
static int fresh_case;
static char fresh_path[300];
static unsigned char *fresh_saved;
static size_t fresh_saved_size;

static void fresh_change(unsigned done)
{
	if (done != 1 || !fresh_case) return;
	int c = fresh_case;
	fresh_case = 0;
	FILE *f;
	switch (c) {
	case FRESH_CHANGED:      /* the battery, already copied: same size, new bytes and time */
		assert((f = fopen(fresh_path, "r+b")) && fputc('Z', f) != EOF && !fclose(f));
		touch_newer(fresh_path);
		break;
	case FRESH_GROWN:        /* a postcard time, not copied yet: a byte longer than measured */
		assert((f = fopen(fresh_path, "ab")) && fputc('Z', f) != EOF && !fclose(f));
		break;
	case FRESH_GONE: case FRESH_PRIMARY_GONE:
		assert(!unlink(fresh_path));
		break;
	case FRESH_UNREPORTED: { /* a file in the build no verified writer reported: the manifest refuses it */
		DIR *d = opendir(BB_PROGRESS_ROOT "/Game Boy Advance");
		struct dirent *e;
		char stray[700] = "";
		while (d && (e = readdir(d)))
			if (strstr(e->d_name, "-build")) snprintf(stray, sizeof stray, "%s/%s/Slot 1/stray.dat", BB_PROGRESS_ROOT "/Game Boy Advance", e->d_name);
		if (d) closedir(d);
		assert(stray[0] && (f = fopen(stray, "wb")) && fputc('x', f) != EOF && !fclose(f));
		break;
	}
	case FRESH_CAME:         /* a postcard 0.9.5 makes in an empty slot */
		assert((f = fopen(fresh_path, "wb")) && fwrite("new postcard", 1, 12, f) == 12 && !fclose(f));
		break;
	}
}

static void fresh_keep(const char *path)
{
	snprintf(fresh_path, sizeof fresh_path, "%s", path);
	FILE *f = fopen(path, "rb");
	fresh_saved = NULL;
	fresh_saved_size = 0;
	if (!f) return;
	fresh_saved = malloc(1 << 18);
	assert(fresh_saved);
	fresh_saved_size = fread(fresh_saved, 1, 1 << 18, f);
	fclose(f);
}

static void fresh_restore(void)
{
	if (fresh_saved) {
		FILE *f = fopen(fresh_path, "wb");
		assert(f && fwrite(fresh_saved, 1, fresh_saved_size, f) == fresh_saved_size && !fclose(f));
		free(fresh_saved);
		fresh_saved = NULL;
	} else {
		assert(!unlink(fresh_path));
	}
}

/* Every file under dir (recursive): their count and total size. */
static void tree_walk(const char *dir, unsigned *files, unsigned long long *bytes)
{
	DIR *d = opendir(dir);
	struct dirent *e;
	while (d && (e = readdir(d))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		char p[1024];
		struct stat st;
		snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
		if (lstat(p, &st)) continue;
		if (S_ISDIR(st.st_mode)) tree_walk(p, files, bytes);
		else { ++*files; *bytes += (unsigned long long)st.st_size; }
	}
	if (d) closedir(d);
}
static unsigned tree_files(const char *dir) { unsigned n = 0; unsigned long long b = 0; tree_walk(dir, &n, &b); return n; }
static unsigned long long tree_bytes(const char *dir) { unsigned n = 0; unsigned long long b = 0; tree_walk(dir, &n, &b); return b; }

static bool same_bytes(const char *a, const char *b)
{
	FILE *x = fopen(a, "rb"), *y = fopen(b, "rb");
	bool same = x && y;
	while (same) {
		int c = fgetc(x), d = fgetc(y);
		same = c == d;
		if (c == EOF || d == EOF) break;
	}
	if (x) fclose(x);
	if (y) fclose(y);
	return same;
}

static bool fresh_plan(unsigned i, char *t, size_t c, unsigned *files, unsigned *receipted, void *context)
{
	(void)i; (void)context;
	snprintf(t, c, "G");
	*files = 1;
	*receipted = 0;
	return true;
}

static bbm_one fresh_move(unsigned i, void *context)
{
	(void)i;
	return run_move(context, NULL) == BBP_ROUTE_NEW ? BBM_ONE_MOVED : BBM_ONE_DEFERRED;
}

static void fresh_inventory_cases(const char *parent)
{
	const bbp_game old = {.system = "gba", .key = KEY};
	char path[300], folder[512];
	struct { int c; bbp_kind kind; unsigned n; const char *arg; bool batch; const char *what; } cases[] = {
		{FRESH_CHANGED, BBP_BATTERY, 0, NULL, false, "a copied battery changed before the receipt"},
		{FRESH_GROWN, BBP_POSTCARD, 3, ".time", false, "a file grew after the measure"},
		{FRESH_GONE, BBP_POSTCARD, 1, ".thm", false, "a measured file went before its copy"},
		{FRESH_CAME, BBP_POSTCARD, 9, "", false, "a file came after the measure"},
		{FRESH_PRIMARY_GONE, BBP_POSTCARD, 2, "", false, "a primary went while its .bak stays"},
		{FRESH_UNREPORTED, BBP_POSTCARD, 3, ".time", false, "a staged file no verified writer reported"},
	};
	copy_hook = fresh_change;
	for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
		assert(bbp_path(path, sizeof path, cases[i].kind, &old, cases[i].n, cases[i].arg) > 0);
		fresh_keep(path);
		fresh_case = cases[i].c;
		folder[0] = 0;
		if (cases[i].batch) {
			bbm_progress_store st;
			bbm_progress_init(&st);
			bbm_plan_batch b = {.count = 1, .plan = fresh_plan, .move = fresh_move, .context = folder};
			bbm_totals t = bbm_move_all_planned(&st, &b);
			assert(!t.moved);
		} else {
			assert(run_move(folder, NULL) != BBP_ROUTE_NEW);
		}
		assert(!fresh_case);                       /* the change was made during the copy */
		assert(!stage_dirs(parent));               /* nothing published, no build left */
		assert(access(BB_PROGRESS_ROOT "/Game Boy Advance/" TITLE " [" TAG "]", F_OK));
		fresh_restore();
		check_old_unchanged();
		printf("move: fresh inventory stops the first receipt: %s\n", cases[i].what);
	}
	/* A move that fails before its commit leaves nothing behind: three failed attempts in a row, and the Saves tree
	 * holds exactly what it held before (no build parked under Backups/.../Set aside per attempt). */
	{
		unsigned long long before = tree_bytes(BB_PROGRESS_ROOT);
		unsigned before_files = tree_files(BB_PROGRESS_ROOT);
		assert(bbp_path(path, sizeof path, BBP_BATTERY, &old, 0, NULL) > 0);
		for (unsigned attempt = 0; attempt < 3; attempt++) {
			copy_hook = fresh_change;
			fresh_keep(path);
			fresh_case = FRESH_CHANGED;
			folder[0] = 0;
			assert(run_move(folder, NULL) != BBP_ROUTE_NEW && !fresh_case);
			fresh_restore();
		}
		assert(tree_bytes(BB_PROGRESS_ROOT) == before && tree_files(BB_PROGRESS_ROOT) == before_files);
		printf("move: three failed attempts before the commit leave the Saves tree as it was\n");
	}
	/* Setup's batch lists each old folder once: a postcard that appears after that listing is not part of this move
	 * (nothing of it is read or recorded); it stays in the old folder, and the next launch asks about it (bbm_resync). */
	assert(bbp_path(path, sizeof path, BBP_POSTCARD, &old, 9, "") > 0);
	fresh_keep(path);
	fresh_case = FRESH_CAME;
	folder[0] = 0;
	{
		bbm_progress_store st;
		bbm_progress_init(&st);
		bbm_plan_batch b = {.count = 1, .plan = fresh_plan, .move = fresh_move, .context = folder};
		assert(bbm_move_all_planned(&st, &b).moved == 1 && !fresh_case);
		char late[700];
		snprintf(late, sizeof late, "%s/Slot 1/Postcard 10.state", folder);
		assert(access(late, F_OK) && !access(path, F_OK));
		assert(!rename(folder, "sdmc:/parked-came"));
	}
	fresh_restore();
	printf("move: Setup's batch moves what its one listing saw; a postcard made after it stays for the launch to ask\n");
	copy_hook = NULL;
	/* A file named after the game that is no kind the move carries and no record it leaves: the move stops (a wrong
	 * list costs a move, never a save); a record the adapter leaves on purpose (.owner) is not in the way. */
	assert(bbp_path(path, sizeof path, BBP_BATTERY, &old, 0, NULL) > 0);
	char stray[320], record[320];
	snprintf(stray, sizeof stray, "%.*s.weird", (int)(strlen(path) - 4), path);
	snprintf(record, sizeof record, "%.*s.owner", (int)(strlen(path) - 4), path);
	FILE *f = fopen(stray, "wb");
	assert(f && fputs("?", f) != EOF && !fclose(f));
	assert(run_move(folder, NULL) != BBP_ROUTE_NEW && !stage_dirs(parent));
	assert(!unlink(stray));
	printf("move: an unknown file named after the game stops the move\n");
	/* 0.9.5's postcard Toss: its scratch folder "<file>.toss-journal.initN" (a cut before the journal was published) is
	 * inert and skipped; a published "<file>.toss-journal" that boot could not finish stops the move. */
	{
		char state[300], scratch[360], journal[360];
		assert(bbp_path(state, sizeof state, BBP_POSTCARD, &old, 2, "") > 0);
		snprintf(scratch, sizeof scratch, "%s.toss-journal.init0", state);
		snprintf(journal, sizeof journal, "%s.toss-journal", state);
		assert(!mkdir(journal, 0700));
		assert(run_move(folder, NULL) != BBP_ROUTE_NEW && !stage_dirs(parent));
		assert(!rmdir(journal));
		assert(!mkdir(scratch, 0700));
		printf("move: a published Toss journal left by 0.9.5 stops the move; its inert scratch folder does not\n");
	}
	/* The records the writers leave beside the saves on purpose: the owner record and the identity claim 0.9.4 and
	 * 0.9.5 wrote (<key>.id). */
	char claim[320];
	snprintf(claim, sizeof claim, "%.*s.id", (int)(strlen(path) - 4), path);
	f = fopen(record, "wb");
	assert(f && fputs("owner", f) != EOF && !fclose(f));
	f = fopen(claim, "wb");
	assert(f && fputs(KEY "\n", f) != EOF && !fclose(f));
	/* Setup's batch measures from its cached listing: a file rewritten after that listing and before its copy is
	 * carried as the card has it now, and the move completes (the cached size decides nothing). */
	assert(bbp_path(path, sizeof path, BBP_POSTCARD, &old, 3, ".time") > 0);
	fresh_keep(path);
	copy_hook = fresh_change;
	fresh_case = FRESH_GROWN;
	folder[0] = 0;
	bbm_progress_store st;
	bbm_progress_init(&st);
	bbm_plan_batch b = {.count = 1, .plan = fresh_plan, .move = fresh_move, .context = folder};
	assert(bbm_move_all_planned(&st, &b).moved == 1);   /* the next start moves the game whole */
	copy_hook = NULL;
	assert(!fresh_case);
	char moved_time[700];
	snprintf(moved_time, sizeof moved_time, "%s/Slot 1/Postcard 4.state.time", folder);
	assert(same_bytes(moved_time, path));               /* the grown file, as the card has it now */
	assert(!rename(folder, "sdmc:/parked-fresh"));
	fresh_restore();
	assert(!unlink(record) && !unlink(claim));
	{
		char state[300], scratch[360];
		assert(bbp_path(state, sizeof state, BBP_POSTCARD, &old, 2, "") > 0);
		snprintf(scratch, sizeof scratch, "%s.toss-journal.init0", state);
		assert(!rmdir(scratch));   /* the move went ahead beside it and left it where it was */
	}
	printf("move: owner record and identity claim stay behind; a size the cached listing had wrong decides nothing\n");
}

static bbm_sync resync_now(const char *folder)
{
	const bbp_game old = {.system = "gba", .key = KEY};
	const bbm_game game = {.old = &old, .settings_in_config = true};
	return bbm_resync(folder, &game);
}

static void played_on_state(const char *path, size_t payload_size, unsigned seed)
{
	size_t total = sizeof(bb_state_header) + payload_size + BB_STATE_OWNER_BYTES;
	unsigned char *buf = malloc(total);
	assert(buf);
	unsigned char *pay = buf + sizeof(bb_state_header);
	for (size_t i = 0; i < payload_size; i++) pay[i] = (unsigned char)(seed * 31 + i * 7 + (i >> 8));
	bb_state_header h = {
		.version = 2, .bytes = (uint32_t)payload_size, .identity = 0x12345678u,
		.content_bytes = 4 * 1024 * 1024, .crc = (uint32_t)crc32(0, pay, (uInt)payload_size)
	};
	memcpy(h.magic, "BBGBAST1", 8);
	memcpy(buf, &h, sizeof h);
	memset(pay + payload_size, (int)(seed & 0xffu), BB_STATE_OWNER_BYTES);
	fixture_t *f = fixture_of(path);
	if (!f) { put_bytes(path, buf, total); free(buf); touch_newer(path); return; }
	free(f->data);
	f->data = buf;
	f->size = total;
	FILE *file = fopen(path, "wb");
	assert(file && fwrite(f->data, 1, total, file) == total && !fclose(file));
	touch_newer(path);
}

static bbm_legacy_choice test_choice_answer;
static unsigned test_choice_calls;
static bbm_legacy_choice test_choice_cb(const bbm_legacy_choice_info *info, void *ctx)
{
	(void)ctx;
	assert(info && info->folder && info->folder[0]);
	test_choice_calls++;
	return test_choice_answer;
}

static unsigned char *copy_of(const char *path, size_t size)
{
	unsigned char *data = malloc(size);
	FILE *f = fopen(path, "rb");
	assert(f && fread(data, 1, size, f) == size);
	fclose(f);
	return data;
}

static bool whole_backup_contains(const char *folder, const char *rel, const void *bytes, size_t size)
{
	const bbp_game old = {.system = "gba", .key = KEY};
	const bbm_game game = {.old = &old, .settings_in_config = true};
	bbm_whole_backup list[16];
	int n = bbm_whole_backup_list(folder, &game, list, 16);
	for (int i = 0; i < n; i++) {
		char p[640];
		snprintf(p, sizeof p, "%s/%s", list[i].path, rel);
		FILE *f = fopen(p, "rb");
		if (!f) continue;
		unsigned char *got = malloc(size + 1);
		bool ok = got && fread(got, 1, size + 1, f) == size && !memcmp(got, bytes, size);
		fclose(f);
		free(got);
		if (ok) return true;
	}
	return false;
}

static void resync_suite(char *folder)
{
	const bbp_game old = {.system = "gba", .key = KEY};
	char path[512], twin[512], group[300];
	(void)group;
	assert(run_move(folder, NULL) == BBP_ROUTE_NEW);
	const bbp_game moved = {.system = "gba", .key = KEY, .progress_dir = folder};
	assert(bbp_path(group, sizeof group, BBP_BACKUP_GROUP, &moved, 0, NULL) < (int)sizeof group);
	assert(resync_now(folder) == BBM_SYNC_CLEAN);   /* nothing played since */
	check_complete(folder);

	/* 1. Old side edited with NO handler (or BBM_CHOICE_HOLD): MUST hold (no automatic merge, nothing mutated). */
	assert(bbp_path(path, sizeof path, BBP_BATTERY, &old, 0, NULL) > 0);
	assert(bbp_path(twin, sizeof twin, BBP_BATTERY, &moved, 0, NULL) > 0);
	size_t orig_sz = fixture_of(path)->size;
	unsigned char *orig_bat = copy_of(twin, orig_sz);
	played_on(path, 131072, 71);
	bbm_set_legacy_choice_handler(NULL, NULL);
	assert(resync_now(folder) == BBM_SYNC_ASK);
	{ unsigned char *cur = copy_of(twin, orig_sz); assert(!memcmp(cur, orig_bat, orig_sz)); free(cur); }
	test_choice_calls = 0; test_choice_answer = BBM_CHOICE_HOLD;
	bbm_set_legacy_choice_handler(test_choice_cb, NULL);
	assert(resync_now(folder) == BBM_SYNC_ASK && test_choice_calls == 1);

	/* 2. Player chooses KEEP_CURRENT: 0.9.6 stays intact, the older files stay where they are (only the receipt learns
	 * them), NOT re-asked. */
	test_choice_calls = 0; test_choice_answer = BBM_CHOICE_KEEP_CURRENT;
	assert(resync_now(folder) == BBM_SYNC_UPDATED && test_choice_calls == 1);
	{ unsigned char *cur = copy_of(twin, orig_sz); assert(!memcmp(cur, orig_bat, orig_sz)); free(cur); }
	{ unsigned char *old_now = copy_of(path, fixture_of(path)->size);
	  assert(!memcmp(old_now, fixture_of(path)->data, fixture_of(path)->size)); free(old_now); }
	assert(resync_now(folder) == BBM_SYNC_CLEAN && test_choice_calls == 1);

	/* 3. Player edits older side again (battery + state + new postcard + deleted postcard) and chooses USE_OLDER:
	 * entire older generation swaps in via .bb-tx, previous 0.9.6 generation goes to Backups as ONE dated group! */
	played_on(path, 131072, 72);
	char st0_old[512], st7_old[512], st3_old[512], st3_new[512];
	assert(bbp_path(st0_old, sizeof st0_old, BBP_POSTCARD, &old, 0, "") > 0);
	played_on_state(st0_old, 70000, 73);
	assert(bbp_path(st7_old, sizeof st7_old, BBP_POSTCARD, &old, 7, "") > 0);
	played_on_state(st7_old, 70123, 74);
	assert(bbp_path(st3_old, sizeof st3_old, BBP_POSTCARD, &old, 3, "") > 0);
	assert(bbp_path(st3_new, sizeof st3_new, BBP_POSTCARD, &moved, 3, "") > 0);
	forgotten(st3_old);
	test_choice_calls = 0; test_choice_answer = BBM_CHOICE_USE_OLDER;
	assert(resync_now(folder) == BBM_SYNC_UPDATED && test_choice_calls == 1);
	check_complete(folder);
	assert(access(st3_new, F_OK) != 0); /* stale 0.9.6 postcard removed so generations never mix! */
	char save_rel[160];
	bbt_save_rel(save_rel, sizeof save_rel, folder);
	assert(whole_backup_contains(folder, save_rel, orig_bat, orig_sz));
	assert(resync_now(folder) == BBM_SYNC_CLEAN && test_choice_calls == 1);

	/* 4. Whole-game restore from Backups brings back the archived 0.9.6 generation cleanly as a unit! */
	bbm_whole_backup wlist[8];
	const bbm_game rgame = {.old = &old, .settings_in_config = true};
	int wn = bbm_whole_backup_list(folder, &rgame, wlist, 8);
	assert(wn >= 1);
	assert(bbm_whole_backup_restore(folder, &rgame, wlist[0].path, false) == BBM_SYNC_UPDATED);
	assert(resync_now(folder) == BBM_SYNC_CLEAN);     /* the receipt came with it: no question */
	{ unsigned char *cur = copy_of(twin, orig_sz); assert(!memcmp(cur, orig_bat, orig_sz)); free(cur); }
	assert(access(st3_new, F_OK) == 0);
	free(orig_bat);

	/* 5. Time-only change on old side (identical bytes): refreshes receipt without asking! */
	test_choice_calls = 0;
	touch_newer(path);
	assert(resync_now(folder) == BBM_SYNC_UPDATED && test_choice_calls == 0);
	assert(resync_now(folder) == BBM_SYNC_CLEAN && test_choice_calls == 0);
	puts("resync: whole-game ask-once (hold, keep-current, use-older, whole-restore, time-only)");

	/* 6. Power cut at every write of a whole-generation USE_OLDER swap: restart finishes cleanly, nothing lost! */
	test_choice_answer = BBM_CHOICE_USE_OLDER;
	unsigned points = 0;
	for (unsigned at = 1;; at++) {
		/* Each failed-swap generation gets its own timestamp. The production listing is newest-first,
		 * with path order as the tie-breaker; real-time seconds let this tight fault loop create more
		 * than 16 same-second backups, making the just-created generation fall outside the test's
		 * bounded listing under parallel load. */
		backup_clock++;
		assert(bbp_path(path, sizeof path, BBP_BATTERY, &old, 0, NULL) > 0);
		assert(bbp_path(twin, sizeof twin, BBP_BATTERY, &moved, 0, NULL) > 0);
		size_t before = fixture_of(path)->size;
		unsigned char *kept = copy_of(twin, before);
		played_on(path, 131072, 200 + at);
		assert(bbp_path(st0_old, sizeof st0_old, BBP_POSTCARD, &old, 1, "") > 0);
		played_on_state(st0_old, 70001, 300 + at);
		pid_t pid = fork();
		assert(pid >= 0);
		if (!pid) {
			mode = CUT;
			fault_at = at;
			bbm_sync r = resync_now(folder);
			_exit(r == BBM_SYNC_UPDATED ? 10 : 11);
		}
		int status;
		assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status));
		int code = WEXITSTATUS(status);
		assert(code == 42 || code == 10);
		points++;
		check_old_unchanged();
		char relaunched[512];                          /* the launch route recovers, then asks again if uncommitted */
		bbp_route_result again = run_move(relaunched, NULL);
		if (again != BBP_ROUTE_NEW) fprintf(stderr, "swap after cut at write %u: route %d\n", at, (int)again);
		assert(again == BBP_ROUTE_NEW && !strcmp(relaunched, folder));
		check_complete(folder);
		assert(resync_now(folder) == BBM_SYNC_CLEAN);
		char kept_rel[160];
		bbt_save_rel(kept_rel, sizeof kept_rel, folder);
		assert(whole_backup_contains(folder, kept_rel, kept, before));
		free(kept);
		if (code == 10) break;
	}
	/* 4. An old file added after the move (a postcard 0.9.5 made in an empty slot, nothing at its place in the folder)
	 * is a change like any other: asked once, never copied in without the answer; Keep leaves
	 * both sides as they are. */
	{
		char added[512], added_new[512];
		assert(bbp_path(added, sizeof added, BBP_POSTCARD, &old, 11, "") > 0);
		assert(bbp_path(added_new, sizeof added_new, BBP_POSTCARD, &moved, 11, "") > 0);
		assert(access(added, F_OK) && access(added_new, F_OK));
		played_on_state(added, 4096, 91);
		test_choice_calls = 0; test_choice_answer = BBM_CHOICE_HOLD;
		bbm_set_legacy_choice_handler(test_choice_cb, NULL);
		assert(resync_now(folder) == BBM_SYNC_ASK && test_choice_calls == 1);
		assert(access(added_new, F_OK));
		test_choice_answer = BBM_CHOICE_KEEP_CURRENT;
		assert(resync_now(folder) == BBM_SYNC_UPDATED && test_choice_calls == 2);
		assert(access(added_new, F_OK) && !access(added, F_OK));
		assert(resync_now(folder) == BBM_SYNC_CLEAN && test_choice_calls == 2);
	}
	bbm_set_legacy_choice_handler(NULL, NULL);
	printf("resync: %u whole-swap fault points; chosen generation installed, unchosen archived as one group; an old "
	       "file added after the move is asked about once\n", points);
}


/* ---- a global family (drawings) ------------------------------------------------------------------------------ */
#define FAMILY_OLD BBP_ROOT "/doodles"
#define FAMILY_NEW BBP_ROOT "/Drawings"
static const char *const family_names[] = {"page-a.bbd", "page-b.bbd", "page-c.bbd", "board.dat"};

static bool family_item(unsigned index, char *from, size_t from_cap, char *rel, size_t rel_cap, void *context)
{
	(void)context;
	if (index >= sizeof family_names / sizeof *family_names) return false;
	snprintf(from, from_cap, "%s/%s", FAMILY_OLD, family_names[index]);
	snprintf(rel, rel_cap, "%s", family_names[index]);
	return true;
}

static bbm_family the_family(void)
{
	return (bbm_family){.dest = FAMILY_NEW, .backup_group = BBP_PROGRESS_BACKUPS_DIR "/drawings", .item = family_item};
}

static void family_equal(void)
{
	for (unsigned i = 0; i < sizeof family_names / sizeof *family_names; i++) {
		char old[300], now[300];
		snprintf(old, sizeof old, "%s/%s", FAMILY_OLD, family_names[i]);
		snprintf(now, sizeof now, "%s/%s", FAMILY_NEW, family_names[i]);
		fixture_t *f = fixture_of(old);
		if (!f) continue;
		unsigned char *got = copy_of(now, f->size);
		assert(!memcmp(got, f->data, f->size));
		free(got);
	}
}

static void family_suite(void)
{
	mkdir(FAMILY_OLD, 0700);
	char path[300];
	snprintf(path, sizeof path, "%s/page-a.bbd", FAMILY_OLD); put(path, 3000, 130);
	snprintf(path, sizeof path, "%s/page-b.bbd", FAMILY_OLD); put(path, 500, 131);
	snprintf(path, sizeof path, "%s/board.dat", FAMILY_OLD); put(path, 2048, 132);
	bbm_family family = the_family();
	assert(!bbm_family_moved(&family));

	/* the move: power cut or full card at every write; the new folder only counts once its receipt is in */
	unsigned points = 0;
	for (int kind = CUT; kind <= FULL; kind++)
		for (unsigned at = 1;; at++) {
			pid_t pid = fork();
			assert(pid >= 0);
			if (!pid) {
				mode = (typeof(mode))kind;
				fault_at = at;
				_exit(bbm_family_move(&family) == BBM_MOVED ? 10 : 11);
			}
			int status;
			assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status));
			int code = WEXITSTATUS(status);
			assert(code == 42 || code == 10 || code == 11);
			points++;
			check_old_unchanged();
			if (code == 10) break;
			/* a recoverable receipt means every file was copied before it: the folder must already be whole */
			if (bbm_family_moved(&family)) family_equal();
			else {                       /* not yet: the restart moves it, or finishes a move that had committed */
				bbm_result again = bbm_family_move(&family);
				assert(again == BBM_MOVED || again == BBM_NOTHING);
			}
			family_equal();
			/* start the next point from an unmoved state: park the new folder */
			char parked[64];
			snprintf(parked, sizeof parked, "sdmc:/family-parked%u", points);
			assert(!rename(FAMILY_NEW, parked));
		}
	if (!bbm_family_moved(&family)) assert(bbm_family_move(&family) == BBM_MOVED);
	family_equal();
	assert(bbm_family_move(&family) == BBM_NOTHING);
	assert(bbm_family_resync(&family) == BBM_SYNC_CLEAN);

	/* 0.9.5 plays on: a rewritten page, a new page, a removed page */
	char old_copy[300];
	snprintf(path, sizeof path, "%s/page-a.bbd", FAMILY_OLD);
	snprintf(old_copy, sizeof old_copy, "%s/page-a.bbd", FAMILY_NEW);
	unsigned char *kept = copy_of(old_copy, 3000);
	played_on(path, 3000, 140);
	snprintf(path, sizeof path, "%s/page-c.bbd", FAMILY_OLD);
	played_on(path, 777, 141);
	assert(bbm_family_resync(&family) == BBM_SYNC_UPDATED);
	family_equal();
	{
		hist_entry_t entries[HIST_RING + 4];
		int n = history_list(BBP_PROGRESS_BACKUPS_DIR "/drawings", false, entries, HIST_RING + 4);
		assert(n >= 1);
		bool found = false;
		for (int i = 0; i < n; i++) {
			unsigned char *got = malloc(3001);
			FILE *f = fopen(entries[i].path, "rb");
			found |= f && entries[i].size == 3000 && fread(got, 1, 3001, f) == 3000 && !memcmp(got, kept, 3000);
			if (f) fclose(f);
			free(got);
		}
		assert(found);
	}
	free(kept);
	snprintf(path, sizeof path, "%s/page-b.bbd", FAMILY_OLD);
	snprintf(old_copy, sizeof old_copy, "%s/page-b.bbd", FAMILY_NEW);
	unsigned char *kept_b = copy_of(old_copy, 500);
	forgotten(path);
	assert(bbm_family_resync(&family) == BBM_SYNC_UPDATED);
	/* Old deletion in 0.9.5 must NEVER delete the 0.9.6 copy. */
	unsigned char *still_b = copy_of(old_copy, 500);
	assert(!memcmp(still_b, kept_b, 500));
	free(still_b);
	free(kept_b);
	assert(bbm_family_resync(&family) == BBM_SYNC_CLEAN);
	/* a power cut at every write of a resync */
	unsigned resync_points = 0;
	for (unsigned at = 1;; at++) {
		snprintf(path, sizeof path, "%s/page-a.bbd", FAMILY_OLD);
		played_on(path, 3000, 150 + at);
		pid_t pid = fork();
		assert(pid >= 0);
		if (!pid) { mode = CUT; fault_at = at; _exit(bbm_family_resync(&family) == BBM_SYNC_UPDATED ? 10 : 11); }
		int status;
		assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status));
		int code = WEXITSTATUS(status);
		assert(code == 42 || code == 10);
		resync_points++;
		bbm_sync again = bbm_family_resync(&family);
		assert(again == BBM_SYNC_UPDATED || again == BBM_SYNC_CLEAN);
		family_equal();
		assert(bbm_family_resync(&family) == BBM_SYNC_CLEAN);
		if (code == 10) break;
	}
	printf("family: move %u fault points, resync %u fault points; new pages, rewritten pages and removed pages follow 0.9.5\n",
		points, resync_points);
}

/* ---- Drawings and Settings families through bb_families.c + bb_paths.c --------------------------------------- */
static const bb_setting_desc mock_desc[1] = {{.key = "rewind"}};
static const int mock_model_sentinel = 1;
static const bb_system_t sys_gba_m = {.id = "gba", .name = "Game Boy Advance",
	.settings_model = (const struct bb_settings_ops *)&mock_model_sentinel, .controls = true};
static const bb_system_t sys_gb_m = {.id = "gb", .name = "Game Boy / Color (beta)",
	.settings = mock_desc, .nsettings = 1, .controls = true};
static const bb_system_t sys_nes_m = {.id = "nes", .name = "Nintendo Entertainment System",
	.settings = mock_desc, .nsettings = 1, .controls = true};
const bb_system_t *const bb_systems[] = {&sys_gba_m, &sys_gb_m, &sys_nes_m};
const unsigned bb_system_count = 3;
const bb_system_t *bb_system_by_id(const char *id)
{
	for (unsigned i = 0; i < bb_system_count; i++)
		if (id && !strcmp(bb_systems[i]->id, id)) return bb_systems[i];
	return NULL;
}

static void write_file_str(const char *path, const char *text)
{
	char dir[256];
	snprintf(dir, sizeof dir, "%s", path);
	for (char *p = dir + 1; *p; p++)
		if (*p == '/') { *p = 0; mkdir(dir, 0700); *p = '/'; }
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(text, 1, strlen(text), f) == strlen(text) && !fclose(f));
}

static void assert_file_str(const char *path, const char *want)
{
	FILE *f = fopen(path, "rb");
	if (!f) fprintf(stderr, "missing: %s\n", path);
	assert(f);
	char got[256] = {0};
	size_t n = fread(got, 1, sizeof got - 1, f);
	fclose(f);
	assert(n == strlen(want) && !memcmp(got, want, n));
}

static void app_families_suite(void)
{
	/* Park the earlier family_suite Drawings/ folder so we test bb_families.c from scratch. */
	assert(!rename(BBP_DRAWINGS_NEW_DIR, "sdmc:/drawings-suite-parked"));
	write_file_str(BBP_DOODLES_DIR "/1a2b3c4d.bbd", "doodle-1");
	write_file_str(BBP_DOODLES_DIR "/deadbeef.bbd", "doodle-2");
	write_file_str(BBP_BOARD_FILE, "board-v1");
	write_file_str(BBP_CONFIG_FILE, "theme=night\n");
	write_file_str(BBP_CONFIG_DIR "/gba.ini", "screen_size=1\n");
	write_file_str(BBP_CONFIG_DIR "/gba-controls.ini", "a=1\n");
	write_file_str(BBP_CONFIG_DIR "/gb-settings.ini", "rewind=1\n");
	write_file_str(BBP_CONFIG_DIR "/gb-controls.ini", "b=2\n");
	write_file_str(BBP_CONFIG_DIR "/nes-settings.ini", "region=0\n");
	write_file_str(BBP_TOUCH_SIDE_MARKER, "1\n");
	write_file_str(BBP_UNIFIED_SIDE_MARKER, "1\n");
	write_file_str(BBP_TOUCH_INTRO_MARKER, "1\n");

	/* Before move: boot sees no receipts, helpers answer old paths. */
	bbp_families_start();
	assert(!strcmp(bbp_drawings_dir(), BBP_DOODLES_DIR));
	assert(!strcmp(bbp_board_file(), BBP_BOARD_FILE));
	assert(!strcmp(bbp_settings_dir(), BBP_CONFIG_DIR));
	assert(!strcmp(bbp_config_file(), BBP_CONFIG_FILE));

	/* A cut-off .bbd.tmp defers Drawings while Settings still moves cleanly. */
	write_file_str(BBP_DOODLES_DIR "/cafebabe.bbd.tmp", "partial");
	assert(bbp_families_move(NULL, NULL) == 1);
	assert(!strcmp(bbp_drawings_dir(), BBP_DOODLES_DIR));
	assert(!strcmp(bbp_settings_dir(), BBP_SETTINGS_NEW_DIR));
	assert(!strcmp(bbp_config_file(), BBP_SETTINGS_NEW_DIR "/BreadBox.ini"));
	assert_file_str(BBP_SETTINGS_NEW_DIR "/BreadBox.ini", "theme=night\n");
	assert_file_str(BBP_SETTINGS_NEW_DIR "/Game Boy Advance.ini", "screen_size=1\n");
	assert_file_str(BBP_SETTINGS_NEW_DIR "/Game Boy Advance Controls.ini", "a=1\n");
	assert_file_str(BBP_SETTINGS_NEW_DIR "/Game Boy.ini", "rewind=1\n");
	assert_file_str(BBP_SETTINGS_NEW_DIR "/Game Boy Controls.ini", "b=2\n");
	assert_file_str(BBP_SETTINGS_NEW_DIR "/Nintendo Entertainment System.ini", "region=0\n");
	assert_file_str(BBP_SETTINGS_NEW_DIR "/touch-side-migrated-v1", "1\n");
	assert_file_str(bbp_touch_side_marker(), "1\n");
	assert_file_str(BBP_SETTINGS_NEW_DIR "/touch-controls-seen-v2", "1\n");
	assert(!unlink(BBP_DOODLES_DIR "/cafebabe.bbd.tmp"));

	/* Now both families complete and switch immediately. */
	assert(bbp_families_move(NULL, NULL) == 0);
	assert(!strcmp(bbp_drawings_dir(), BBP_DRAWINGS_NEW_DIR));
	assert(!strcmp(bbp_board_file(), BBP_DRAWINGS_NEW_DIR "/board.dat"));
	assert_file_str(BBP_DRAWINGS_NEW_DIR "/1a2b3c4d.bbd", "doodle-1");
	assert_file_str(BBP_DRAWINGS_NEW_DIR "/deadbeef.bbd", "doodle-2");
	assert_file_str(BBP_DRAWINGS_NEW_DIR "/board.dat", "board-v1");

	/* A fresh boot reads both receipts (including a .bak receipt left by a resync power cut). */
	assert(!rename(BBP_SETTINGS_NEW_DIR "/" BBM_RECEIPT, BBP_SETTINGS_NEW_DIR "/" BBM_RECEIPT ".bak"));
	bbp_families_use(false, false);
	bbp_families_start();
	assert(!strcmp(bbp_drawings_dir(), BBP_DRAWINGS_NEW_DIR));
	assert(!strcmp(bbp_settings_dir(), BBP_SETTINGS_NEW_DIR));
	assert(!rename(BBP_SETTINGS_NEW_DIR "/" BBM_RECEIPT ".bak", BBP_SETTINGS_NEW_DIR "/" BBM_RECEIPT));

	/* 0.9.5 edits config.ini and adds a new drawing -> resync brings both in. */
	write_file_str(BBP_CONFIG_FILE, "theme=day\n");
	write_file_str(BBP_DOODLES_DIR "/00112233.bbd", "doodle-3");
	assert(bbp_families_move(NULL, NULL) == 0);
	assert_file_str(BBP_SETTINGS_NEW_DIR "/BreadBox.ini", "theme=day\n");
	assert_file_str(BBP_DRAWINGS_NEW_DIR "/00112233.bbd", "doodle-3");
	puts("families: Drawings and Settings move, defer, receipt recovery and resync verified");
}

/* ---- held first-boot live file-level progress + plan_path + cancel-during-plan + cut-at-every-stage resume --- */
typedef struct {
	const char *title, *key, *profile_key, *tag;
	unsigned char owner[36];
	bbp_cartridge_owner check;
	bbp_game old;
	bbm_game move_spec;
	bbp_folder_owner owner_spec;
	bool use_key_family;
	bool force_fail;
} planned_game_t;

typedef struct {
	planned_game_t games[2];
	bbm_progress_store *store;
	unsigned polls, copied, max_done, saw_titles, saw_kinds;
	unsigned plan_calls, cancel_at;
	bool cancel_on;
} planned_batch_ctx;

static void poll_during_copy(unsigned done, unsigned total, void *ctx)
{
	(void)done; (void)total;
	planned_batch_ctx *p = ctx;
	bbm_progress snap;
	assert(bbm_progress_read(p->store, &snap));
	assert(snap.phase == BBM_PHASE_MOVING);
	assert(snap.files_done <= snap.files_total);
	assert(snap.files_total > 0);
	if (snap.title[0]) p->saw_titles++;
	if (snap.kind[0]) p->saw_kinds++;
	if (snap.files_done > p->max_done) p->max_done = snap.files_done;
	p->copied++;
	p->polls++;
}

static bbp_legacy_result planned_legacy_present(void *ctx) { (void)ctx; return BBP_LEGACY_PRESENT; }
static bool planned_move_forbidden(void *ctx) { (void)ctx; return false; }

static bool plan_one_game(planned_game_t *g, bb_move_plan *out)
{
	if (g->use_key_family)
		return bbm_plan_key_family(&g->owner_spec, &g->old, g->profile_key, out);
	return bbm_plan_route(&g->owner_spec, planned_legacy_present, NULL, out);
}

static bool planned_item_plan(unsigned index, char *title, size_t cap, unsigned *planned, unsigned *receipted, void *ctx)
{
	planned_batch_ctx *p = ctx;
	p->plan_calls++;
	if (index < 2) {
		planned_game_t *g = &p->games[index];
		bb_move_plan info;
		snprintf(title, cap, "%s", g->title);
		if (!plan_one_game(g, &info)) return false;
		*planned = info.files;
		*receipted = info.receipted - info.pending;
		return true;
	}
	return false;
}

static bool planned_cancel_check(void *ctx)
{
	planned_batch_ctx *p = ctx;
	return p->cancel_on && p->plan_calls >= p->cancel_at;
}

static bbm_one planned_item_move(unsigned index, void *ctx)
{
	planned_batch_ctx *p = ctx;
	planned_game_t *g = &p->games[index];
	if (g->force_fail) return BBM_ONE_FAILED;
	char folder[512];
	bbp_route_result r = g->use_key_family
		? bbp_route_key_family(folder, sizeof folder, &g->owner_spec, &g->old, g->profile_key, true)
		: bbp_route_game_folder(folder, sizeof folder, &g->owner_spec, planned_legacy_present, NULL, true);
	return r == BBP_ROUTE_NEW ? BBM_ONE_MOVED : BBM_ONE_DEFERRED;
}

static void write_planned_state(const char *path, const char *system, unsigned seed)
{
	char dir[300];
	snprintf(dir, sizeof dir, "%s", path);
	for (char *p = dir + 1; *p; p++)
		if (*p == '/') { *p = 0; mkdir(dir, 0700); *p = '/'; }
	size_t payload = 512;
	size_t total = sizeof(bb_state_header) + payload + BB_STATE_OWNER_BYTES;
	unsigned char *buf = malloc(total);
	assert(buf);
	unsigned char *pay = buf + sizeof(bb_state_header);
	for (size_t i = 0; i < payload; i++) pay[i] = (unsigned char)(seed * 19 + i * 5);
	bb_state_header h = {
		.version = 2, .bytes = (uint32_t)payload, .identity = seed + 1u,
		.content_bytes = 1024 * 1024, .crc = (uint32_t)crc32(0, pay, (uInt)payload)
	};
	memcpy(h.magic, !strcmp(system, "gba") ? "BBGBAST1" : "BBSTATE1", 8);
	memcpy(buf, &h, sizeof h);
	memset(pay + payload, (int)(seed & 0xffu), BB_STATE_OWNER_BYTES);
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(buf, 1, total, f) == total && !fclose(f));
	free(buf);
}

static void init_planned_game(planned_game_t *g, const char *system, const char *sys_folder,
                              const char *title, const char *key, const char *profile_key, const char *tag,
                              unsigned seed, bool use_key_family, planned_batch_ctx *p)
{
	memset(g, 0, sizeof *g);
	g->title = title; g->key = key; g->profile_key = profile_key; g->tag = tag;
	g->use_key_family = use_key_family;
	for (unsigned i = 0; i < 32; i++) g->owner[i] = (unsigned char)(seed + i);
	uint32_t crc = (uint32_t)crc32(0, g->owner, 32);
	memcpy(g->owner + 32, &crc, 4);
	g->check = (bbp_cartridge_owner){g->owner, 0};
	g->old = (bbp_game){.system = system, .key = key};
	g->move_spec = (bbm_game){.old = &g->old, .profile_key = profile_key,
		.settings_in_config = !use_key_family,
		.progress = poll_during_copy, .progress_context = p};
	g->owner_spec = (bbp_folder_owner){.system_folder = sys_folder, .title = title, .tag = tag,
		.owner_record = g->owner, .owner_bytes = sizeof g->owner,
		.verify = bbp_verify_cartridge_owner, .context = &g->check, .move = &g->move_spec};

	char path[300];
	bbp_path(path, sizeof path, BBP_BATTERY, &g->old, 0, NULL); write_file_str(path, "battery-data-123456");
	bbp_path(path, sizeof path, BBP_RTC, &g->old, 0, NULL); write_file_str(path, "rtc-data");
	bbp_path(path, sizeof path, BBP_POSTCARD, &g->old, BB_SLOT_CONTINUE, ""); write_planned_state(path, system, seed + 1);
	bbp_path(path, sizeof path, BBP_POSTCARD, &g->old, 0, ""); write_planned_state(path, system, seed + 2);
	bbp_path(path, sizeof path, BBP_POSTCARD, &g->old, 0, ".thm"); write_file_str(path, "thumb-0");
	if (use_key_family) {
		bbp_game prof = {.system = system, .key = profile_key};
		bbp_path(path, sizeof path, BBP_PROFILE, &prof, 0, "settings"); write_file_str(path, "rewind=1\n");
	} else {
		bbp_path(path, sizeof path, BBP_CONFIG_GAME, &g->old, 0, NULL); write_file_str(path, "screen_size=1\n");
	}
}

static unsigned sum_kinds(const bb_move_plan *plan)
{
	unsigned s = 0;
	for (unsigned k = 0; k < BB_PLAN_KIND_COUNT; k++) {
		assert(((plan->kinds_mask >> k) & 1u) == (plan->by_kind[k] > 0 ? 1u : 0u));
		s += plan->by_kind[k];
	}
	return s;
}

static void park_if_present(const char *path, unsigned tag)
{
	struct stat st;
	if (!stat(path, &st)) {
		char dst[128];
		snprintf(dst, sizeof dst, "sdmc:/plan-parked-%u-%u", tag, (unsigned)(st.st_ino & 0xffffu));
		assert(!rename(path, dst));
	}
}

static void planned_progress_suite(void)
{
	bbm_progress_store store;
	planned_batch_ctx ctx = {.store = &store};
	init_planned_game(&ctx.games[0], "gba", "Game Boy Advance",
		"First Adventure", "gb3-FIRSTGAME1111111111", NULL, "FIRS-11111111", 0x10, false, &ctx);
	init_planned_game(&ctx.games[1], "gb", "Game Boy",
		"Second Quest", "GB3-SECONDGAME2222222222222222", "GB-SECOND01", "SECO-22222222", 0x50, true, &ctx);

	/* Plan before any copy with zero-write enforcement (any SD write aborts with exit 42):
	 * 6 files per game (battery, clock, Continue, postcard state + picture, settings) = 12 total, 0 receipted. */
	bb_move_plan plan0, plan1;
	ops = 0; mode = CUT; fault_at = 1;
	assert(plan_one_game(&ctx.games[0], &plan0));
	assert(plan_one_game(&ctx.games[1], &plan1));
	mode = OFF;
	assert(plan0.files == 6 && plan0.receipted == 0 && sum_kinds(&plan0) == 6);
	assert(plan1.files == 6 && plan1.receipted == 0 && sum_kinds(&plan1) == 6);
	assert(plan0.by_kind[BB_PLAN_BATTERY] == 1 && plan0.by_kind[BB_PLAN_CLOCK] == 1 &&
	       plan0.by_kind[BB_PLAN_CONTINUE] == 1 && plan0.by_kind[BB_PLAN_STATE] == 1 &&
	       plan0.by_kind[BB_PLAN_POSTCARD_PIC] == 1 && plan0.by_kind[BB_PLAN_SETTINGS] == 1);
	assert(memcmp(plan0.by_kind, plan1.by_kind, sizeof plan0.by_kind) == 0);

	/* A game blocked from moving by move_ok (foreign legacy family) plans as 0 files and moves 0 files. */
	bbp_folder_owner blocked_spec = ctx.games[0].owner_spec;
	blocked_spec.move_ok = planned_move_forbidden;
	bb_move_plan blocked_plan;
	ops = 0; mode = CUT; fault_at = 1;
	assert(bbm_plan_route(&blocked_spec, planned_legacy_present, NULL, &blocked_plan));
	mode = OFF;
	assert(blocked_plan.files == 0 && blocked_plan.receipted == 0 && blocked_plan.kinds_mask == 0);
	char blocked_out[512];
	assert(bbp_route_game_folder(blocked_out, sizeof blocked_out, &blocked_spec, planned_legacy_present, NULL, true) == BBP_ROUTE_LEGACY);

	const unsigned full_plan = plan0.files + plan1.files;
	const bbm_plan_batch batch = {.count = 2, .plan = planned_item_plan, .move = planned_item_move,
		.cancel = planned_cancel_check, .context = &ctx};

	/* Bounded try-read: a writer parked mid-update (odd sequence forever) must never spin or clobber *out. */
	bbm_progress_init(&store);
	bbm_progress pub = {.phase = BBM_PHASE_MOVING, .files_done = 3, .files_total = 10};
	bbm_progress_write(&store, &pub);
	bbm_progress kept = {0};
	assert(bbm_progress_read(&store, &kept) && kept.files_done == 3 && kept.files_total == 10);
	__atomic_store_n(&store.seq, store.seq | 1u, __ATOMIC_RELEASE);
	assert(!bbm_progress_read(&store, &kept));
	assert(kept.files_done == 3 && kept.files_total == 10);
	pub.files_done = 4;
	__atomic_store_n(&store.seq, store.seq + 1u, __ATOMIC_RELEASE);
	bbm_progress_write(&store, &pub);
	assert(bbm_progress_read(&store, &kept) && kept.files_done == 4 && kept.files_total == 10);

	/* Cheap legacy pre-check: empty system returns CLEAR (ignores system-level config files). */
	assert(bbm_system_has_legacy("nes", false) == BBP_LEGACY_CLEAR);
	assert(bbm_system_has_legacy("gba", true) == BBP_LEGACY_PRESENT);

	/* Cancel at every planning step (0 and 1): stops promptly with zero writes, leaves no partial state,
	 * and next boot re-plans to the exact same total. */
	for (unsigned step = 0; step < batch.count; step++) {
		ctx.plan_calls = 0;
		ctx.cancel_at = step;
		ctx.cancel_on = true;
		ops = 0; mode = CUT; fault_at = 1;
		bbm_totals stopped = bbm_move_all_planned(&store, &batch);
		mode = OFF;
		ctx.cancel_on = false;
		bbm_progress csnap;
		assert(bbm_progress_read(&store, &csnap));
		assert(stopped.stopped && stopped.moved == 0 && stopped.next == 0);
		assert(ctx.plan_calls == step);
		assert(csnap.phase == BBM_PHASE_STOPPED && csnap.files_total == 0 && csnap.files_done == 0);
		assert(csnap.failed_files == 0 && csnap.failed_games == 0);
		bb_move_plan rp0, rp1;
		assert(plan_one_game(&ctx.games[0], &rp0) && plan_one_game(&ctx.games[1], &rp1));
		assert(rp0.files == plan0.files && rp1.files == plan1.files && rp0.receipted == 0 && rp1.receipted == 0);
	}

	/* Check kind labels match plain player-facing terms. */
	assert(!strcmp(bbm_file_kind_label("Slot 1/Some Game.sav"), "battery save"));
	assert(!strcmp(bbm_file_kind_label("Slot 1/Some Game.rtc"), "clock"));
	assert(!strcmp(bbm_file_kind_label("Slot 1/Memory card 1.mcr"), "memory card"));
	assert(!strcmp(bbm_file_kind_label("Slot 1/Continue.state"), "Continue point"));
	assert(!strcmp(bbm_file_kind_label("Slot 1/Postcard 3.state"), "postcard"));
	assert(!strcmp(bbm_file_kind_label("Slot 1/Postcard 3.state.thm"), "postcard picture"));
	assert(!strcmp(bbm_file_kind_label("Settings.ini"), "settings"));
	assert(!strcmp(bbm_file_kind_label("Controls.ini"), "controls"));
	assert(!strcmp(bbm_file_kind_label("Cheats.cht"), "cheats"));
	assert(!strcmp(bbm_file_kind_label("1a2b3c4d.bbd"), "drawing"));
	assert(!strcmp(bbm_file_kind_label("board.dat"), "pin board"));

	/* Inject a power cut at every write stage across the whole 2-game batch: after every cut,
	 * re-planning (with zero-write guard) must report total == full_plan, identical per-kind counts,
	 * receipted == exact completed files (0, 5 or 10), and resuming copies exactly full_plan - receipted. */
	const char *dir0 = BB_PROGRESS_ROOT "/Game Boy Advance/First Adventure [FIRS-11111111]";
	const char *dir1 = BB_PROGRESS_ROOT "/Game Boy/Second Quest [SECO-22222222]";
	unsigned cut_points = 0;
	for (unsigned at = 1;; at++) {
		pid_t pid = fork();
		assert(pid >= 0);
		if (!pid) {
			mode = CUT;
			fault_at = at;
			bbm_totals t = bbm_move_all_planned(&store, &batch);
			bbm_progress snap;
			assert(bbm_progress_read(&store, &snap));
			assert(snap.files_done <= snap.files_total);
			_exit(t.moved == 2 && snap.phase == BBM_PHASE_DONE && snap.files_done == full_plan ? 10 : 11);
		}
		int status;
		assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status));
		int code = WEXITSTATUS(status);
		assert(code == 42 || code == 10);
		cut_points++;

		/* Simulated next boot: re-plan with zero-write guard and check plan == receipted + remaining. */
		bb_move_plan np0, np1;
		ops = 0; mode = CUT; fault_at = 1;
		assert(plan_one_game(&ctx.games[0], &np0));
		assert(plan_one_game(&ctx.games[1], &np1));
		mode = OFF;
		assert(np0.files == plan0.files && np1.files == plan1.files);
		assert(memcmp(np0.by_kind, plan0.by_kind, sizeof np0.by_kind) == 0);
		assert(memcmp(np1.by_kind, plan1.by_kind, sizeof np1.by_kind) == 0);
		assert((np0.receipted == 0 || np0.receipted == plan0.files) &&
		       (np1.receipted == 0 || np1.receipted == plan1.files));
		unsigned got_receipted = np0.receipted + np1.receipted;
		assert(got_receipted <= full_plan);

		/* Resume finishes the rest and actual copied files equal full_plan - got_receipted. */
		ctx.polls = ctx.copied = ctx.max_done = ctx.saw_titles = ctx.saw_kinds = 0;
		bbm_totals resumed = bbm_move_all_planned(&store, &batch);
		bbm_progress snap;
		assert(bbm_progress_read(&store, &snap));
		assert(snap.phase == BBM_PHASE_DONE);
		assert(snap.files_total == full_plan && snap.files_done == full_plan);
		assert(snap.failed_files == 0 && snap.failed_games == 0);
		assert(got_receipted + ctx.copied == full_plan);
		if (got_receipted < full_plan) assert(ctx.polls > 0 && ctx.saw_titles > 0 && ctx.saw_kinds > 0);
		assert(resumed.moved + resumed.nothing == 2);

		if (code == 10) break;
		park_if_present(dir0, cut_points * 2);
		park_if_present(dir1, cut_points * 2 + 1);
	}

	/* Failure path: when one game fails, failed_files + files_done == files_total and phase == BBM_PHASE_FAILED. */
	park_if_present(dir0, 9998);
	park_if_present(dir1, 9999);
	ctx.games[1].force_fail = true;
	bbm_totals failed_run = bbm_move_all_planned(&store, &batch);
	bbm_progress fsnap;
	assert(bbm_progress_read(&store, &fsnap));
	assert(failed_run.moved == 1 && failed_run.failed == 1);
	assert(fsnap.phase == BBM_PHASE_FAILED);
	assert(fsnap.files_total == full_plan && fsnap.files_done == plan0.files);
	assert(fsnap.failed_files == plan1.files && fsnap.failed_games == 1);
	assert(fsnap.files_done + fsnap.failed_files == fsnap.files_total);
	assert(fsnap.files_done <= fsnap.files_total);

	/* Family plan check: Drawings + Settings receipts report exact receipted counts. */
	unsigned dp = 0, dr = 0, sp = 0, sr = 0;
	assert(bbp_families_plan(&dp, &dr, &sp, &sr) && dp == dr && sp == sr && dp > 0 && sp > 0);
	printf("planned progress: %u cut points across GBA+GB batch; zero-write plan==move, kinds, phase-1 cancel and resume verified\n",
		cut_points);
}

static void slot_manifest_suite(const char *folder)
{
	const bbp_game moved = {.system = "gba", .key = KEY, .progress_dir = folder};
	const bbm_game move = {.old = &moved};
	const bbp_folder_owner owner = {.system_folder = "Game Boy Advance", .title = TITLE, .tag = TAG,
		.owner_record = owner_bytes, .owner_bytes = sizeof owner_bytes,
		.verify = bbp_verify_cartridge_owner, .context = &owner_check, .move = &move};
	bbg_game store;
	assert(bbp_route_spec(&store, &owner, folder));
	store.lease = bbg_lease_take(store.owner);
	assert(store.lease);
	bbp_playthrough slot;
	assert(bb_slot_bind(&store, &moved, BBP_FIRST_PLAYTHROUGH, &slot) == BBG_OK);
	assert(slot.generation == BBP_INITIAL_GENERATION);
	bb_slot_manifest manifest;
	assert(bb_slot_load(&store, &manifest) == BBG_OK && !manifest.revision);
	char path[512];
	assert(bbp_path(path, sizeof path, BBP_SLOTS_FILE, &moved, 0, NULL) > 0);
	assert(access(path, F_OK) && errno == ENOENT);
	bb_slot_manifest peeked;
	assert(!bbp_slot_peek(folder, &peeked));                     /* no Slots.ini: the implicit Slot 1 */
	assert(bb_slot_rename(&store, slot.number, slot.generation, manifest.revision, "Test run") == BBG_OK);
	assert(bb_slot_load(&store, &manifest) == BBG_OK && manifest.revision == 1);
	assert(!strcmp(manifest.slot[0].name, "Test run"));
	/* The resident read-only peek reads what the store wrote, without the reservation; a damaged file is none. */
	assert(bbp_slot_peek(folder, &peeked) && !memcmp(&peeked, &manifest, sizeof peeked) && bb_slot_active(&peeked) == 1);
	FILE *ini = fopen(path, "r+b");
	assert(ini && !fseek(ini, 40, SEEK_SET) && fputc(0x5a, ini) != EOF && !fclose(ini));
	assert(!bbp_slot_peek(folder, &peeked));
	assert(bb_slot_rename(&store, slot.number, slot.generation, manifest.revision, "Test run") == BBG_HOLD ||
	       bb_slot_load(&store, &manifest) == BBG_HOLD);           /* the store refuses the damaged file too */
	assert(!unlink(path));                                        /* the later suites start without one */
	bbg_lease_drop(store.owner, store.lease);
	check_old_unchanged();
	puts("slot manifest: verified move derives Slot 1 without writing metadata");
}

/* ---- RECHECK4: the launch's first move on a worker, the names lock, the batch cache across threads ---------- */
#define LIVE BB_PROGRESS_ROOT "/Game Boy Advance/" TITLE " [" TAG "]"
/* A launch never moves a game: an unmoved game plays its released layout at once and
 * Earlier saves says it is not ready; the batch moves it later; the next launch plays the folder. */
/* The menu hold (bb_setup.c's in the app; here the test's own): the batch's route checks it under the game's lease. */
static bool menu_held, writes_pending;
static unsigned menu_generation;
bool bb_menu_saves_clear(unsigned generation) { return !menu_held && generation == menu_generation && !writes_pending; }

/* The exact pre-lease interleaving: the batch found no hold between its items; then game Settings
 * took the hold and resolved the game (released layout: its own route took and gave back the lease); then the batch's
 * route takes the lease. It must stand back (no folder, the lease given back) and move once the menu has closed. */
extern bool bbp_host_launch_moves;
static void batch_stands_back(char *folder)
{
	bbm_game game;
	bbp_folder_owner spec = fixture_owner(&game, NULL);
	bbp_host_launch_moves = false;
	assert(!menu_held);                                   /* the batch's wait saw nothing held */
	menu_held = true;                                     /* Settings opens: the hold first ... */
	char settings[512];
	bool loose = bbp_route_game_folder(settings, sizeof settings, &spec, old_files_present, NULL, false) ==
		BBP_ROUTE_LEGACY;                                  /* ... then its route: the released files, lease returned */
	spec.batch = true;
	bbp_route_batch_generation(menu_generation);
	bool back = bbp_route_game_folder(folder, 512, &spec, old_files_present, NULL, true) == BBP_ROUTE_BLOCKED &&
		bbp_route_menu_held(true) && !folder[0] && access(LIVE, F_OK) != 0;
	char again[512];
	spec.batch = false;
	bool lease_free = bbp_route_game_folder(again, sizeof again, &spec, old_files_present, NULL, false) ==
		BBP_ROUTE_LEGACY;                                  /* the batch gave the lease back */
	menu_held = false;                                    /* Settings closed (its writes landed: bb_menu_saves_wait) */
	spec.batch = true;
	bool moved = bbp_route_game_folder(folder, 512, &spec, old_files_present, NULL, true) == BBP_ROUTE_NEW &&
		!bbp_route_menu_held(true) && access(LIVE, F_OK) == 0;
	bbp_host_launch_moves = true;
	check_old_unchanged();
	printf("%s move: a menu that took the hold before the batch's lease wins; the batch moves after it closes\n",
		loose && back && lease_free && moved ? "PASS" : "FAIL");
	assert(loose && back && lease_free && moved);
	assert(!rename(folder, "sdmc:/parked-held"));
}

/* The other two timings: (a) after the batch's wait ended (its generation taken), Settings opened, queued an edit of
 * the released files and closed before the batch's lease: the route stands back on the newer generation and the
 * pending write; once the edit is on the card, the move carries the edited bytes. (b) Save Slots (or another owner)
 * has the game's lease when the batch comes: transient, the route stands back instead of failing. */
static void batch_generation_and_lease(char *folder)
{
	bbm_game game;
	bbp_folder_owner spec = fixture_owner(&game, NULL);
	spec.batch = true;
	bbp_host_launch_moves = false;
	unsigned waited = menu_generation;                   /* the batch's wait ended here */
	menu_generation++;                                   /* Settings opened (and closed again) ... */
	writes_pending = true;                               /* ... its edit still queued */
	bbp_route_batch_generation(waited);
	bool back_a = bbp_route_game_folder(folder, 512, &spec, old_files_present, NULL, true) == BBP_ROUTE_BLOCKED &&
		bbp_route_menu_held(true) && access(LIVE, F_OK) != 0;
	char battery[512];
	assert(bbp_path(battery, sizeof battery, BBP_BATTERY, &fixture_old, 0, NULL) > 0);
	fixture_t *f = fixture_of(battery);
	assert(f && f->size > 8);
	unsigned char *edited = malloc(f->size), *original = malloc(f->size);
	memcpy(original, f->data, f->size);
	memcpy(edited, f->data, f->size);
	memcpy(edited, "EDITED!!", 8);
	FILE *w = fopen(battery, "wb");                      /* the queued edit lands */
	assert(w && fwrite(edited, 1, f->size, w) == f->size && !fclose(w));
	memcpy(f->data, edited, f->size);                    /* the old files' expected bytes from here */
	writes_pending = false;
	bbg_game g;
	char probe[600];
	snprintf(probe, sizeof probe, "%s/Game Boy Advance/x", BB_PROGRESS_ROOT);
	assert(bbp_route_spec(&g, &spec, probe));
	uint32_t slots = bbg_lease_take(g.owner);            /* (b) Save Slots has the game */
	assert(slots);
	bbp_route_batch_generation(menu_generation);
	bool back_b = bbp_route_game_folder(folder, 512, &spec, old_files_present, NULL, true) == BBP_ROUTE_BLOCKED &&
		bbp_route_menu_held(true) && access(LIVE, F_OK) != 0;
	bbg_lease_drop(g.owner, slots);
	bool moved = bbp_route_game_folder(folder, 512, &spec, old_files_present, NULL, true) == BBP_ROUTE_NEW &&
		!bbp_route_menu_held(true);
	char moved_battery[600];
	const bbp_game moved_game = {.system = "gba", .key = KEY, .progress_dir = folder};
	if (moved) assert(bbp_path(moved_battery, sizeof moved_battery, BBP_BATTERY, &moved_game, 0, NULL) > 0);
	FILE *in = moved ? fopen(moved_battery, "rb") : NULL;
	unsigned char head[8] = {0};
	bool survived = in && fread(head, 1, 8, in) == 8 && !memcmp(head, "EDITED!!", 8);
	if (in) fclose(in);
	bbp_host_launch_moves = true;
	check_old_unchanged();
	printf("%s move: a menu opened and closed after the batch's wait, or another owner's lease, makes the batch stand "
		"back; the queued edit is in the moved game\n", back_a && back_b && moved && survived ? "PASS" : "FAIL");
	assert(back_a && back_b && moved && survived);
	assert(!rename(folder, "sdmc:/parked-generation"));
	free(edited);
	w = fopen(battery, "wb");                             /* the later cases start from the fixture's own bytes */
	assert(w && fwrite(original, 1, f->size, w) == f->size && !fclose(w));
	memcpy(f->data, original, f->size);
	free(original);
}

static void launch_never_moves(char *folder)
{
	const char *parent = BB_PROGRESS_ROOT "/Game Boy Advance";
	bbp_host_launch_moves = false;
	bbm_game game;
	bbp_folder_owner spec = fixture_owner(&game, NULL);
	bool legacy = run_move(folder, NULL) == BBP_ROUTE_LEGACY && !folder[0] && access(LIVE, F_OK) != 0 && !stage_dirs(parent);
	bool not_ready = bbp_earlier_saves(&spec) == BBP_EARLIER_BUSY;
	check_old_unchanged();
	spec.batch = true;                                  /* the batch's own route (its worker) */
	bool moved = bbp_route_game_folder(folder, 512, &spec, old_files_present, NULL, true) == BBP_ROUTE_NEW;
	if (moved) check_complete(folder);
	bool plays_folder = run_move(folder, NULL) == BBP_ROUTE_NEW && access(LIVE, F_OK) == 0;
	bbp_host_launch_moves = true;
	check_old_unchanged();
	printf("%s move: a launch plays the released layout (Earlier saves: not ready); the batch moves; the next launch "
		"plays the folder\n", legacy && not_ready && moved && plays_folder ? "PASS" : "FAIL");
	assert(legacy && not_ready && moved && plays_folder);
	assert(!rename(folder, "sdmc:/parked-launch"));
}

/* A game with nothing on the card: before Setup's batch has finished (no receipt) a launch makes no folder either (the
 * released layout plays; the batch plans again after the launch); after it, the first launch makes the folder. */
static bbp_legacy_result nothing_old(void *context) { (void)context; return BBP_LEGACY_CLEAR; }
static void launch_new_game(char *folder)
{
	bbp_host_launch_moves = false;
	bbm_game game;
	bbp_folder_owner spec = fixture_owner(&game, NULL);
	bool legacy = bbp_route_game_folder(folder, 512, &spec, nothing_old, NULL, true) == BBP_ROUTE_LEGACY && !folder[0] &&
		access(LIVE, F_OK) != 0;
	bbp_session_end();
	FILE *receipt = fopen(BBP_SETUP_MOVE_RECEIPT, "wb");
	assert(receipt && fputc(1, receipt) != EOF && !fclose(receipt));
	bool made = bbp_route_game_folder(folder, 512, &spec, nothing_old, NULL, true) == BBP_ROUTE_NEW && access(LIVE, F_OK) == 0;
	bbp_session_end();
	bbp_host_launch_moves = true;
	check_old_unchanged();
	printf("%s move: a new game's launch makes no folder until Setup's batch has finished; then it does\n",
		legacy && made ? "PASS" : "FAIL");
	assert(legacy && made);
	assert(!rename(folder, "sdmc:/parked-new-game") && !unlink(BBP_SETUP_MOVE_RECEIPT));
}

/* The menu thread never waits on the names lock: with a move holding it (another thread), Earlier saves says busy and
 * a launch returns at once. */
bool bbg_names_lock(void);
void bbg_names_unlock(void);
static int names_step;
static void *hold_names(void *arg)
{
	(void)arg;
	assert(bbg_names_lock());
	__atomic_store_n(&names_step, 1, __ATOMIC_SEQ_CST);
	while (__atomic_load_n(&names_step, __ATOMIC_SEQ_CST) != 2) usleep(1000);
	bbg_names_unlock();
	return NULL;
}
static void names_busy_case(char *folder)
{
	pthread_t th;
	names_step = 0;
	assert(!pthread_create(&th, NULL, hold_names, NULL));
	while (__atomic_load_n(&names_step, __ATOMIC_SEQ_CST) != 1) usleep(1000);
	struct timespec t0, t1;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	bbm_game game;
	bbp_folder_owner spec = fixture_owner(&game, NULL);
	int earlier = bbp_earlier_saves(&spec);
	bbp_route_result r = run_move(folder, NULL);
	clock_gettime(CLOCK_MONOTONIC, &t1);
	__atomic_store_n(&names_step, 2, __ATOMIC_SEQ_CST);
	assert(!pthread_join(th, NULL));
	long ms = (t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
	bool ok = earlier == BBP_EARLIER_BUSY && r != BBP_ROUTE_NEW && access(LIVE, F_OK) != 0 && ms < 2000;
	check_old_unchanged();
	printf("%s move: with a move holding the names, Earlier saves says busy and a launch returns at once (%ld ms)\n",
		ok ? "PASS" : "FAIL", ms);
	assert(ok);
}

/* The batch cache is its opening thread's alone: another thread reads none of it, opens none beside it, and a name it
 * makes sends the owner's listing back to the card. */
static void *foreign_cache_use(void *arg)
{
	const char *made = arg;
	bool ok = !bbm_batch_cache_active() && bbm_cache_path_lookup(made, NULL, NULL) == -1;
	bbm_batch_cache_begin();
	ok = ok && !bbm_batch_cache_active();
	bbm_batch_cache_end();
	ok = ok && !mkdir(made, 0777);
	bbm_cache_note_made(made);
	return ok ? arg : NULL;
}
static void cache_threads_case(void)
{
	const char *parent = BB_PROGRESS_ROOT "/Game Boy Advance";
	char made[256];
	snprintf(made, sizeof made, "%s/Foreign Made", parent);
	assert(!mkdir(BB_PROGRESS_ROOT, 0777) || errno == EEXIST);
	assert(!mkdir(parent, 0777) || errno == EEXIST);
	bbm_batch_cache_begin();
	bool before = bbm_batch_cache_active() && bbm_cache_lookup(parent, "Foreign Made", NULL, NULL) == 0;
	pthread_t th;
	void *res = NULL;
	assert(!pthread_create(&th, NULL, foreign_cache_use, made) && !pthread_join(th, &res));
	bool after = bbm_cache_lookup(parent, "Foreign Made", NULL, NULL) == 1;
	bbm_batch_cache_end();
	assert(!rmdir(made));
	printf("%s move: another thread never reads the batch cache; its change sends the owner back to the card\n",
		before && res && after ? "PASS" : "FAIL");
	assert(before && res && after);
}

/* Save Slots on the shared launch route: the pre-launch's verified answer is what the session writes. */
static unsigned fake_recovers;
/* The descriptor every slot call gets: the move's destination (system "gba", the owner's history key). */
static void check_slot_game(const bbp_game *game, const char *folder)
{
	assert(game && !strcmp(game->progress_dir, folder) && !strcmp(game->system, "gba") && !strcmp(game->key, KEY));
}
static bbg_result fake_recover(const bbg_game *owner, const bbp_game *game)
{
	const char *folder = game->progress_dir;
	assert(owner->slot_management && !owner->dirs && bbg_lease_valid(owner->owner, owner->lease));
	assert(!strcmp(folder, owner->game_dir));
	check_slot_game(game, folder);
	fake_recovers++;
	return BBG_OK;
}
static const bbp_slot_ops fake_ops = {.recover = fake_recover};

static void slot_route_suite(char *folder)
{
	unsigned n;
	uint32_t g;
	char path[512];
	const bbp_game moved = {.system = "gba", .key = KEY, .progress_dir = folder, .save_name = "Game"};
	char at[512];   /* the game's folder (a refused route clears its output) */
	snprintf(at, sizeof at, "%s", folder);
	/* no slot engine: Slot 1, and a request for another slot is refused (never guessed) */
	assert(run_launch(folder) == BBP_ROUTE_NEW && !bbp_bound_playthrough(folder, &n, &g));
	bbp_launch_begin(2);
	assert(run_launch(folder) == BBP_ROUTE_BLOCKED);
	bbp_launch_end();
	assert(run_launch(folder) == BBP_ROUTE_NEW);           /* the request was for one launch only */

	bbp_set_slot_ops(&fake_ops);
	/* the pre-launch's one look verified Slot 2: the route binds it, asking the engine nothing */
	unsigned recovers = fake_recovers;
	bbp_launch_begin(0);
	assert(bbp_launch_verified(at, BBG_OK, 2, 7) == 0 && !bbp_bound_playthrough(folder, &n, &g));
	assert(run_launch(folder) == BBP_ROUTE_NEW && fake_recovers == recovers);
	bbp_launch_end();
	assert(bbp_bound_playthrough(folder, &n, &g) && n == 2 && g == 7);
	assert(bbp_path(path, sizeof path, BBP_CONTINUE, &moved, 0, NULL) > 0 && strstr(path, "/Slot 2/Continue.state"));
	bbp_launch_begin(3);                                   /* the card's Slot 3 */
	assert(bbp_launch_verified(at, BBG_OK, 3, 9) == 0 && run_launch(folder) == BBP_ROUTE_NEW);
	bbp_launch_end();
	assert(bbp_bound_playthrough(folder, &n, &g) && n == 3 && g == 9);
	/* the look refused (an empty or damaged slot): why nothing starts */
	bbp_launch_begin(0);
	assert(bbp_launch_verified(at, BBG_HOLD, 0, 0) == BBG_HOLD);
	bbp_launch_end();
	/* no slot record in a folder the slot engine does not manage (or no engine to ask): the implicit Slot 1; another
	 * slot is refused */
	bbp_launch_begin(0);
	assert(bbp_launch_verified(at, BBG_ABSENT, 0, 0) == 0 && run_launch(folder) == BBP_ROUTE_NEW);
	assert(!bbp_bound_playthrough(folder, &n, &g));
	bbp_launch_end();
	bbp_launch_begin(0);
	assert(bbp_launch_verified(at, BBG_UNKNOWN, 0, 0) == 0 && run_launch(folder) == BBP_ROUTE_NEW);
	bbp_launch_end();
	bbp_launch_begin(2);
	assert(bbp_launch_verified(at, BBG_ABSENT, 0, 0) == BBG_HOLD);
	bbp_launch_end();
	/* Home's Continue: the Active slot, only while it is the one Home showed (else dropped: Home looks again) */
	bbp_launch_begin(BBP_LAUNCH_SHOWN | 2);
	assert(bbp_launch_verified(at, BBG_OK, 2, 7) == 0 && run_launch(folder) == BBP_ROUTE_NEW);
	bbp_launch_end();
	bbp_launch_begin(BBP_LAUNCH_SHOWN | 1);
	assert(bbp_launch_verified(at, BBG_OK, 2, 7) == BBG_CHANGED);
	bbp_launch_end();
	assert(run_launch(folder) == BBP_ROUTE_NEW);           /* a refused route clears the folder: route again */

	/* a folder the slot engine manages */
	char marker[600];
	snprintf(marker, sizeof marker, "%s/" BBP_SLOT_MANAGED, folder);
	FILE *f = fopen(marker, "wb");
	assert(f && fputs("1", f) >= 0 && !fclose(f));
	/* a read-only look (Home's Continue check) sees the managed folder; an interrupted slot action stops it */
	char looked[512];
	assert(run_peek(looked) == BBP_ROUTE_NEW && !strcmp(looked, folder));
	char journal[600];
	snprintf(journal, sizeof journal, "%s/" BBP_SLOT_JOURNAL, folder);
	FILE *jf = fopen(journal, "wb");
	assert(jf && fputs("journal", jf) >= 0 && !fclose(jf));
	assert(run_peek(looked) == BBP_ROUTE_BLOCKED);
	assert(!unlink(journal));
	bbp_set_slot_ops(NULL);
	assert(run_launch(folder) == BBP_ROUTE_BLOCKED);      /* outside a launch, no engine: held */
	bbp_set_slot_ops(&fake_ops);
	/* in a launch the engine is never asked: unverified, the managed folder is refused (never an implicit Slot 1), and
	 * the look's failures are "not ready" */
	recovers = fake_recovers;
	bbp_launch_begin(0);
	assert(run_launch(folder) == BBP_ROUTE_BLOCKED && fake_recovers == recovers);
	assert(bbp_launch_verified(at, BBG_UNKNOWN, 0, 0) == BBG_BUSY);
	assert(bbp_launch_verified(at, BBG_ABSENT, 0, 0) == BBG_BUSY);
	assert(bbp_launch_verified(at, BBG_OK, 1, 1) == 0);
	assert(run_launch(folder) == BBP_ROUTE_NEW && fake_recovers == recovers);
	bbp_launch_end();
	assert(bbp_bound_playthrough(folder, &n, &g) && n == 1 && g == 1);
	/* the launch ended before its route (a refused start): its verified slot is gone with it */
	bbp_launch_begin(0);
	assert(bbp_launch_verified(at, BBG_OK, 2, 7) == 0);
	bbp_launch_end();
	bbp_launch_begin(0);
	assert(run_launch(folder) == BBP_ROUTE_BLOCKED);
	bbp_launch_end();
	/* a pre-launch for another folder is not taken */
	bbp_launch_begin(0);
	assert(run_launch(folder) == BBP_ROUTE_BLOCKED);
	assert(bbp_launch_verified(BB_PROGRESS_ROOT "/Game Boy Advance/Other [X]", BBG_OK, 2, 7) == 0);
	assert(run_launch(folder) == BBP_ROUTE_BLOCKED);
	bbp_launch_end();
	/* outside launches (the Save Slots screen settles the owner) the engine's recovery runs */
	recovers = fake_recovers;
	assert(run_launch(folder) == BBP_ROUTE_BLOCKED && fake_recovers == recovers + 1);
	bbp_session_end();
	/* the session's end (its saves written) unbinds it: nothing outside a session sees a slot the card may drop */
	bbp_launch_begin(0);
	assert(run_launch(folder) == BBP_ROUTE_BLOCKED);
	assert(bbp_launch_verified(at, BBG_OK, 1, 1) == 0 && run_launch(folder) == BBP_ROUTE_NEW);
	bbp_launch_end();
	assert(bbp_bound_playthrough(folder, &n, &g) && n == 1 && g == 1);
	bbp_session_saves_done();
	assert(!bbp_bound_playthrough(folder, &n, &g));
	bbp_session_end();
	assert(!unlink(marker));
	bbp_set_slot_ops(NULL);
	assert(run_launch(folder) == BBP_ROUTE_NEW && !bbp_bound_playthrough(folder, &n, &g));
	bbp_session_end();
	check_old_unchanged();
	puts("slot route: the launch writes the pre-launch's verified playthrough; managed folders are never guessed");
}

/* Rename is the first slot action (Slots.ini, no layout marker yet), then 0.9.5 plays the loose copy again: the launch
 * never asks about the older copy and nothing replaces the folder. */
static void slot_rename_suite(char *folder)
{
	const bbp_game old = {.system = "gba", .key = KEY};
	const bbp_game moved = {.system = "gba", .key = KEY, .progress_dir = folder};
	const bbm_game move = {.old = &moved};
	const bbp_folder_owner owner = {.system_folder = "Game Boy Advance", .title = TITLE, .tag = TAG,
		.owner_record = owner_bytes, .owner_bytes = sizeof owner_bytes,
		.verify = bbp_verify_cartridge_owner, .context = &owner_check, .move = &move};
	char battery[512], twin[512], ini[512];
	assert(bbp_path(battery, sizeof battery, BBP_BATTERY, &old, 0, NULL) > 0);
	assert(bbp_path(twin, sizeof twin, BBP_BATTERY, &moved, 0, NULL) > 0);
	assert(bbp_path(ini, sizeof ini, BBP_SLOTS_FILE, &moved, 0, NULL) > 0);
	bbg_game store;
	assert(bbp_route_spec(&store, &owner, folder));
	store.lease = bbg_lease_take(store.owner);
	assert(store.lease);
	assert(bb_slot_rename(&store, BBP_FIRST_PLAYTHROUGH, BBP_INITIAL_GENERATION, 0, "Renamed") == BBG_OK);
	bbg_lease_drop(store.owner, store.lease);
	assert(!access(ini, F_OK) && !bbp_slot_layout(BB_PROGRESS_ROOT "/Game Boy Advance") && bbp_slot_layout(folder));
	struct stat st;
	assert(!stat(twin, &st));
	unsigned char *before = copy_of(twin, (size_t)st.st_size);
	played_on(battery, 131072, 91);                               /* the older copy changed since the move */
	test_choice_calls = 0, test_choice_answer = BBM_CHOICE_USE_OLDER;
	bbm_set_legacy_choice_handler(test_choice_cb, NULL);
	bbp_set_slot_ops(&fake_ops);
	bbp_launch_begin(0);
	assert(!bbp_launch_verified(folder, BBG_OK, BBP_FIRST_PLAYTHROUGH, BBP_INITIAL_GENERATION));
	assert(run_move(folder, NULL) == BBP_ROUTE_NEW && test_choice_calls == 0);
	bbp_launch_end();
	{ unsigned char *now = copy_of(twin, (size_t)st.st_size); assert(!memcmp(now, before, (size_t)st.st_size)); free(now); }
	/* the suites after this one start on a folder without slots whose older copy's change was answered */
	assert(!access(ini, F_OK) && !unlink(ini));
	test_choice_answer = BBM_CHOICE_KEEP_CURRENT;
	assert(resync_now(folder) == BBM_SYNC_UPDATED);
	free(before);
	bbp_set_slot_ops(NULL);
	bbm_set_legacy_choice_handler(NULL, NULL);
	puts("slot rename: a renamed first slot keeps its folder; the older loose copy is never offered");
}

int main(void)
{
	bbg_set_hooks(NULL, test_backup_clock);
	for (unsigned i = 0; i < 32; i++) owner_bytes[i] = (unsigned char)(0x40 + i);
	uint32_t crc = (uint32_t)crc32(0, owner_bytes, 32);
	memcpy(owner_bytes + 32, &crc, 4);
	make_old_card();
	const char *parent = BB_PROGRESS_ROOT "/Game Boy Advance";
	char folder[512];

	/* A card with too little room: nothing remains, the old route keeps the game. */
	assert(run_move(folder, tiny_card) == BBP_ROUTE_LEGACY && !folder[0]);
	assert(!stage_dirs(parent));
	check_old_unchanged();

	/* A card too full for even the journal's fence (RECHECK3 R5): Saves/.bb-fence cannot be made (a file holds its
	 * name here). The verified loose progress still plays: read only, nothing of the owner's is on the card. */
	assert(!mkdir(BB_PROGRESS_ROOT, 0777) || errno == EEXIST);
	bool had_fence = !rename(BB_PROGRESS_ROOT "/.bb-fence", "sdmc:/fence-kept");
	FILE *fence = fopen(BB_PROGRESS_ROOT "/.bb-fence", "wb");
	assert(fence && !fclose(fence));
	bbg_test_reboot();
	assert(run_move(folder, NULL) == BBP_ROUTE_LEGACY && !folder[0]);
	check_old_unchanged();
	assert(!unlink(BB_PROGRESS_ROOT "/.bb-fence"));
	assert(!had_fence || !rename("sdmc:/fence-kept", BB_PROGRESS_ROOT "/.bb-fence"));
	bbg_test_reboot();
	printf("move: a card too full for the fence plays the verified loose progress\n");

	cache_threads_case();
	names_busy_case(folder);
	launch_never_moves(folder);
	batch_stands_back(folder);
	batch_generation_and_lease(folder);
	launch_new_game(folder);

	fresh_inventory_cases(parent);

	/* Cut the power (CUT) or fill the card (FULL) at every write of the move. */
	unsigned points = 0;
	for (int kind = CUT; kind <= FULL; kind++)
		for (unsigned at = 1;; at++) {
			pid_t pid = fork();
			assert(pid >= 0);
			if (!pid) {
				mode = (typeof(mode))kind;
				fault_at = at;
				bbp_route_result r = run_move(folder, NULL);
				_exit(r == BBP_ROUTE_NEW ? 10 : 11);   /* 11: it noticed the fault and cleaned up */
			}
			int status;
			assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status));
			int code = WEXITSTATUS(status);
			assert(code == 42 || code == 10 || code == 11);
			points++;
			check_old_unchanged();
			if (code == 10) {   /* the whole move finished before this fault point */
				assert(run_move(folder, NULL) == BBP_ROUTE_NEW);
				check_complete(folder);
				char parked[64];
				snprintf(parked, sizeof parked, "sdmc:/parked-end%d", kind);
				assert(!rename(folder, parked));
				break;
			}
			/* After the fault: the game's name holds nothing, or a whole generation (installed by one folder rename,
			 * verified and settled by the next start). */
			char found[512];
			bbp_owner_result owner = bbp_verify_cartridge_owner(BB_PROGRESS_ROOT "/Game Boy Advance/" TITLE " [" TAG "]/game.id", &owner_check);
			assert(owner == BBP_OWNER_MISSING || owner == BBP_OWNER_UNREADABLE || owner == BBP_OWNER_MATCH);
			(void)found;
			/* The restart finishes the move, once, and the next start finds it done. */
			assert(run_move(folder, NULL) == BBP_ROUTE_NEW);
			check_complete(folder);
			assert(!stage_dirs(parent));
			assert(run_move(folder, NULL) == BBP_ROUTE_NEW);
			check_old_unchanged();
			/* Next fault point on a card without the folder (parked beside the card, test only). */
			char parked[64];
			snprintf(parked, sizeof parked, "sdmc:/parked%u", points);
			assert(!rename(folder, parked));
		}
	printf("move: %u fault points (power cut and full card); old files unchanged, folder absent or complete\n", points);

	/* A cut-off write in the old files defers the move: the game stays on the old route and nothing is left. */
	const bbp_game old = {.system = "gba", .key = KEY};
	char path[512], tmp[560];
	bbp_path(path, sizeof path, BBP_BATTERY, &old, 0, NULL);
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	FILE *f = fopen(tmp, "wb");
	assert(f && !fclose(f));
	assert(run_move(folder, NULL) == BBP_ROUTE_LEGACY && !folder[0]);
	assert(!stage_dirs(parent));
	check_old_unchanged();
	puts("move: cut-off write defers the move");
	bulk_suite();
	(void)unlink(tmp);
	resync_suite(folder);
	/* Use older after a 0.9.5 cheat edit: Slot 1/Cheats on.ini from the older list; the current Slot 2 leaves whole. */
	{
		const bbp_game old_g = {.system = "gba", .key = KEY};
		const bbp_game moved = {.system = "gba", .key = KEY, .progress_dir = folder};
		const bbp_playthrough slot2 = {&moved, 2, 2};
		char old_cht[512], slot1_on[512], slot2_on[512];
		assert(bbp_path(old_cht, sizeof old_cht, BBP_CHEATS, &old_g, 0, NULL) > 0);
		assert(bbp_path(slot1_on, sizeof slot1_on, BBP_CHEATS_ON, &moved, 0, NULL) > 0);
		assert(bbp_playthrough_path(slot2_on, sizeof slot2_on, BBP_CHEATS_ON, &slot2, 0, NULL) > 0);
		write_file_str(slot2_on, "# BreadBox slot cheat switches\nformat=1\n");
		const char updated_cht[] =
			"cheats = 2\n"
			"cheat0_desc = \"HP\"\n"
			"cheat0_code = \"32000098 0002\"\n"
			"cheat0_enable = false\n"
			"cheat1_desc = \"MP\"\n"
			"cheat1_code = \"3200009A 0004\"\n"
			"cheat1_enable = true\n";
		fixture_t *cf = fixture_of(old_cht);
		assert(cf);
		free(cf->data);
		cf->size = sizeof updated_cht - 1;
		cf->data = malloc(cf->size);
		assert(cf->data);
		memcpy(cf->data, updated_cht, cf->size);
		write_file_str(old_cht, updated_cht);
		test_choice_answer = BBM_CHOICE_USE_OLDER;
		bbm_set_legacy_choice_handler(test_choice_cb, NULL);
		assert(resync_now(folder) == BBM_SYNC_UPDATED);
		bbm_set_legacy_choice_handler(NULL, NULL);
		char want_on[128];
		snprintf(want_on, sizeof want_on, "# BreadBox slot cheat switches\nformat=1\non=%016llx\n",
			(unsigned long long)expected_cheat_hash("3200009A 0004"));
		assert_file_str(slot1_on, want_on);
		/* The whole generation was replaced: Slot 2's switches left with the current copy, whole, into Backups. */
		static const char slot2_text[] = "# BreadBox slot cheat switches\nformat=1\n";
		assert(access(slot2_on, F_OK) != 0);
		assert(whole_backup_contains(folder, "Slot 2/Cheats on.ini", slot2_text, sizeof slot2_text - 1));
		assert(resync_now(folder) == BBM_SYNC_CLEAN);
	}
	/* Verify Notebook/ inside a moved game folder is left untouched by resync. */
	{
		char nb[512], note[560];
		const bbp_game moved = {.system = "gba", .key = KEY, .progress_dir = folder};
		assert(bbp_path(nb, sizeof nb, BBP_NOTEBOOK, &moved, 0, NULL) > 0);
		assert(!test_mkdir(nb, 0700));
		snprintf(note, sizeof note, "%s/first.txt", nb);
		write_file_str(note, "keep me");
		assert(resync_now(folder) == BBM_SYNC_CLEAN);
		assert_file_str(note, "keep me");
	}
	slot_manifest_suite(folder);
	slot_route_suite(folder);
	slot_rename_suite(folder);
	family_suite();
	app_families_suite();
	planned_progress_suite();

	/* Loose 0.9.5 files deleted to free room are not an older copy's play (an omission is not a change): one postcard
	 * gone, then every old file gone; neither asks, and the current copy stays as it is. */
	{
		const bbp_game old = {.system = "gba", .key = KEY};
		char card[300];
		unsigned files = tree_files(folder);
		test_choice_calls = 0;
		test_choice_answer = BBM_CHOICE_USE_OLDER;
		bbm_set_legacy_choice_handler(test_choice_cb, NULL);
		assert(bbp_path(card, sizeof card, BBP_POSTCARD, &old, 1, "") > 0 && !unlink(card));
		bbm_sync r = resync_now(folder);
		assert(r != BBM_SYNC_ASK && r != BBM_SYNC_FAILED && !test_choice_calls && tree_files(folder) == files);
		for (unsigned i = 0; i < fixture_count; i++) (void)unlink(fixtures[i].path);
		r = resync_now(folder);
		assert(r != BBM_SYNC_ASK && r != BBM_SYNC_FAILED && !test_choice_calls && tree_files(folder) == files);
		bbm_set_legacy_choice_handler(NULL, NULL);
		printf("move: deleted loose files (one postcard, then all) ask nothing; the current copy stays\n");
	}
	return 0;
}
