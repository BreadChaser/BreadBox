/* A GBA game that played in 0.9.0-0.9.5 gets its folder at Setup (or when its session ends, after its first 0.9.6
 * launch) when the 0.9.5-style import has settled its old name families, and stays on the released layout on any doubt.
 * One case a process (argv[1]); the card is the working folder. Old files are never changed, renamed or removed. */
#define _GNU_SOURCE
#include "../common/sd_mkdir.h"
#include "gba_cart.h"
#include "gba_saveid.h"
#include "gba_legacy_receipt.h"
#include "bb_gen.h"
#include "question_text.h"
#include "bb_move.h"
#include "bb_paths.h"
#include "bb_progress_owner.h"
#include "safefile.h"
#include "history.h"
#include <assert.h>
#include <stdarg.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <zlib.h>

extern bool bbp_host_launch_moves;

/* COUNT_SITES: the card requests of the plan (stat, open, list, read, write, rename, make folder) while counting is on:
 * the 3DS-shaped number (a folder is read 32 entries a request). */
#ifdef COUNT_SITES
static bool counting;
static unsigned c_open, c_stat, c_list, c_entry, c_read, c_write, c_other;
#define WRAP(ret, name, params, args, counter) ret __real_##name params; ret __wrap_##name params { if (counting) counter++; return __real_##name args; }
WRAP(FILE *, fopen, (const char *p, const char *m), (p, m), c_open)
WRAP(int, stat, (const char *p, struct stat *s), (p, s), c_stat)
WRAP(int, lstat, (const char *p, struct stat *s), (p, s), c_stat)
WRAP(DIR *, opendir, (const char *p), (p), c_list)
WRAP(struct dirent *, readdir, (DIR *d), (d), c_entry)
WRAP(size_t, fread, (void *b, size_t z, size_t n, FILE *f), (b, z, n, f), c_read)
WRAP(size_t, fwrite, (const void *b, size_t z, size_t n, FILE *f), (b, z, n, f), c_write)
WRAP(int, rename, (const char *a, const char *b), (a, b), c_other)
int __real_open(const char *path, int flags, ...);
int __wrap_open(const char *path, int flags, ...)
{
	mode_t mode = 0;
	if (flags & O_CREAT) { va_list ap; va_start(ap, flags); mode = (mode_t)va_arg(ap, int); va_end(ap); }
	if (counting) c_open++;
	return __real_open(path, flags, mode);
}
#endif
int __wrap_mkdir(const char *path, mode_t mode)
{
#ifdef COUNT_SITES
	if (counting) c_other++;
#endif
	return test_sd_mkdir(path, mode);
}
static unsigned rom_size = 1024 * 1024;
static char sampled[GBA_ID_LEN];
#define ROM "sdmc:/roms/Aster.gba"
#define ROOT "sdmc:/3ds/BreadBox"
static unsigned char gba_header[192];
static const char *rom_path = ROM;   /* the path the batch plans (a renamed ROM changes it) */
static bool final_failed;            /* the save service still holds a failed final write (the session move must wait) */
bool __real_bb_save_final_failed(void);
bool __wrap_bb_save_final_failed(void) { return final_failed || __real_bb_save_final_failed(); }
static unsigned stop_after = UINT32_MAX, stop_polls;   /* a launch is requested after the move's first stop_after polls */
static bool closing;                                    /* the app is closing (bb_launch_note_closing) */
unsigned bb_launch_requests(void)                       /* the baseline was taken with the request: 0 */
{
	return closing || stop_polls++ >= stop_after ? 1000 : 0;
}
void bb_launch_note_closing(void) { closing = true; }
bool bb_menu_saves_clear(unsigned generation) { (void)generation; return !final_failed; }   /* the batch's check under the game's lease */
static char full[GBA_ID_LEN];
static unsigned planned_files;
static uint64_t free_cap;   /* a card with this little room (0: all of it) */
uint64_t __real_bbfs_free_bytes(const char *path);
uint64_t __wrap_bbfs_free_bytes(const char *path) { uint64_t f = __real_bbfs_free_bytes(path); return free_cap && f > free_cap ? free_cap : f; }

static void make_parents(const char *path)
{
	char dir[512];
	snprintf(dir, sizeof dir, "%s", path);
	for (char *p = dir + 1; *p; p++)
		if (*p == '/') { *p = 0; (void)__real_mkdir(dir, 0700); *p = '/'; }
}

static void put(const char *path, const void *data, size_t n)
{
	make_parents(path);
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(data, 1, n, f) == n && !fclose(f));
}

static void put_pattern(const char *path, size_t n, unsigned seed)
{
	unsigned char *b = malloc(n);
	for (size_t i = 0; i < n; i++) b[i] = (unsigned char)(seed * 31 + i * 7 + (i >> 8));
	put(path, b, n);
	free(b);
}

static void write_rom(const char *path, const char *code4, unsigned tag)
{
	make_parents(path);
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	assert(fd >= 0 && !ftruncate(fd, rom_size));
	unsigned char hdr[192];
	memcpy(hdr, gba_header, sizeof hdr);
	memcpy(hdr + 0xac, code4, 4);
	unsigned sum = 0;
	for (unsigned i = 0xa0; i <= 0xbc; i++) sum += hdr[i];
	hdr[0xbd] = (unsigned char)(-sum - 0x19);
	assert(pwrite(fd, hdr, sizeof hdr, 0) == (ssize_t)sizeof hdr);
	for (unsigned w = 0; w < 5; w++)
		assert(pwrite(fd, &tag, sizeof tag, (off_t)((uint64_t)(rom_size - 4096) * w / 4) + 256) == (ssize_t)sizeof tag);
	assert(!close(fd));
}

/* What a 0.9.x player has for this game: the full-CRC family, its basename claim and a backup ring. */
static const unsigned moved_dates[] = {
 1797136904,1797136913,1797218973,1797218982,1797218991,
 1797273767,1797273845,1797273857,1797327637,1797327653
};
static void old_family(bool states, const char *test)
{
	gba_cart_id cart;
	assert(gba_cart_identify(ROM, &cart));
	gba_saveid_header(cart.header, cart.crc, full);
	char f[300];
	snprintf(f, sizeof f, ROOT "/saves/gba/%s.sav", full);
	put_pattern(f, 131072, 1);
	snprintf(f, sizeof f, ROOT "/saves/gba/%s.sav.bak", full);
	put_pattern(f, 131072, 2);
	if (states) {
		snprintf(f, sizeof f, ROOT "/states/gba/%s.state0", full);
		put_pattern(f, 90000, 3);
		snprintf(f, sizeof f, ROOT "/states/gba/%s.state0.thm", full);
		put_pattern(f, 4100, 4);
		snprintf(f, sizeof f, ROOT "/states/gba/%s.state0.time", full);
		put_pattern(f, 8, 5);
		snprintf(f, sizeof f, ROOT "/states/gba/%s.state10", full);
		put_pattern(f, 90000, 6);
	}
	{
		snprintf(f, sizeof f, ROOT "/backups/%s/00000001-save-1790000000.sav", full);
		put_pattern(f, 131072, 7);
	}
	char claim[GBA_ID_LEN + 2];
	int n = snprintf(claim, sizeof claim, "%s\n", full);
	put(ROOT "/saves/gba/Aster.id", claim, (size_t)n);
	if (!strcmp(test, "replacement-backup-title") || !strcmp(test, "replacement-backup-sample")) {
		const char *key = "Aster";
		if (!strcmp(test, "replacement-backup-sample")) {
			gba_saveid_header(cart.header, cart.sample, sampled);
			memcpy(sampled, "gbs", 3);
			key = sampled;
		}
		snprintf(f, sizeof f, ROOT "/backups/%s/00000001-save-1790000000.sav", key);
		put_pattern(f, 131072, 8);
	}
	if (!strcmp(test, "replacement-id-bad")) put(ROOT "/saves/gba/Aster.id.bad", claim, (size_t)n);
	if (!strcmp(test, "replacement-id-tmp")) put(ROOT "/saves/gba/Aster.id.tmp", claim, (size_t)n);
	put(ROOT "/config.ini", "settings_format=3\nwelcome=1\n", 28);
}

typedef struct { char path[500]; unsigned char *data; size_t size; } snap_entry;
static snap_entry snap[512];
static unsigned nsnap;

static void walk(const char *dir, bool take)
{
	DIR *d = opendir(dir);
	if (!d) return;
	struct dirent *e;
	while ((e = readdir(d))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		char p[500];
		snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
		struct stat st;
		assert(!stat(p, &st));
		if (S_ISDIR(st.st_mode)) { walk(p, take); continue; }
		if (take) {
			assert(nsnap < 512);
			snprintf(snap[nsnap].path, sizeof snap[nsnap].path, "%s", p);
			snap[nsnap].size = st.st_size;
			snap[nsnap].data = malloc(st.st_size + 1);
			assert(snap[nsnap].data && safe_read_exact(p, snap[nsnap].data, st.st_size) == SAFE_NAME_PRESENT);
			nsnap++;
		}
	}
	closedir(d);
}

static void take_snapshot(void)
{
	while (nsnap) free(snap[--nsnap].data);
	static const char *const dirs[] = {ROOT "/saves/gba", ROOT "/states/gba", ROOT "/backups", ROOT "/config", ROOT "/games",
		ROOT "/cheats"};
	for (unsigned i = 0; i < sizeof dirs / sizeof *dirs; i++) walk(dirs[i], true);
}

/* Every file that was there is there, with the same bytes. */
static void check_untouched(void)
{
	for (unsigned i = 0; i < nsnap; i++) {
		assert(safe_verify(snap[i].path, snap[i].data, snap[i].size));
	}
}

static bool plan_one(unsigned i, char *title, size_t cap, unsigned *planned, unsigned *receipted, void *ctx)
{
	(void)ctx;
	if (!i) {
		unsigned dp = 0, dr = 0, sp = 0, sr = 0;
		if (!bbp_families_plan(&dp, &dr, &sp, &sr)) return false;
		snprintf(title, cap, "Settings");
		*planned = dp + sp;
		*receipted = dr + sr;
		return true;
	}
	bb_move_plan p = {0};
	if (!gba_saveid_plan_path(rom_path, &p)) return false;
	if (strcmp(rom_path, ROM)) assert(p.retained && !p.files);
	planned_files = p.files;
	snprintf(title, cap, "Game");
	*planned = p.files;
	*receipted = p.receipted - p.pending;
	return true;
}

static bbm_one move_one(unsigned i, void *ctx)
{
	(void)ctx;
	if (!i) return bbp_families_move(NULL, NULL) ? BBM_ONE_DEFERRED : BBM_ONE_MOVED;
	int r = gba_saveid_move_path(rom_path);
	return r == 0 ? BBM_ONE_MOVED : r == 2 ? BBM_ONE_DEFERRED : BBM_ONE_FAILED;
}

static bbm_totals run_batch(void)
{
	bbp_families_start();
	bbm_progress_store store;
	bbm_progress_init(&store);
	bbm_plan_batch batch = {.count = 2, .plan = plan_one, .move = move_one};
	gba_saveid_plan_scope(true);
	bbm_totals t = bbm_move_all_planned(&store, &batch);
	gba_saveid_plan_scope(false);
	return t;
}

/* The player's first 0.9.6 launch of the game: the import settles the old families (as 0.9.5's launch did), the
 * released files play, and the launch requests a move after this session ends. */
static void first_launch(void)
{
	char folder[512];
	gba_saveid_route_scope(folder, sizeof folder);   /* the 3DS shape: the route runs with a folder buffer */
	char key[GBA_ID_LEN] = {0};
	assert(gba_saveid_open(ROM, key));
	gba_saveid_route_scope(NULL, 0);
	gba_saveid_close();
	assert(!folder[0]);
}

static bool game_folder_exists(char *slot1_sav, size_t cap)
{
	DIR *d = opendir(ROOT "/Saves/Game Boy Advance");
	if (!d) return false;
	struct dirent *e;
	bool found = false;
	while ((e = readdir(d))) {
		if (e->d_name[0] == '.') continue;
		snprintf(slot1_sav, cap, ROOT "/Saves/Game Boy Advance/%s/Slot 1", e->d_name);
		found = true;
	}
	closedir(d);
	return found;
}

static size_t same_bytes(const char *from, const char *to)
{
	struct stat st;
	assert(!stat(from, &st) && st.st_size > 0);
	unsigned char *bytes = malloc(st.st_size);
	assert(bytes && safe_read_exact(from, bytes, st.st_size) == SAFE_NAME_PRESENT);
	assert(safe_verify(to, bytes, st.st_size));
	free(bytes);
	return st.st_size;
}

static void expect_moved(void)
{
	char slot[600], f[700];
	assert(game_folder_exists(slot, sizeof slot));
	char key[GBA_ID_LEN];
	gba_cart_id cart;
	assert(gba_cart_identify(ROM, &cart));
	gba_saveid_key(&cart, key);
	char source[512];
	snprintf(f, sizeof f, "%s/Aster.sav", slot);
	snprintf(source, sizeof source, ROOT "/saves/gba/%s.sav", key);
	assert(same_bytes(source, f) == 131072);
	snprintf(f, sizeof f, "%s/Continue.state", slot);
	snprintf(source, sizeof source, ROOT "/states/gba/%s.state10", key);
	same_bytes(source, f);
	snprintf(f, sizeof f, "%s/Postcard 1.state", slot);
	snprintf(source, sizeof source, ROOT "/states/gba/%s.state0", key);
	same_bytes(source, f);
}

static void expect_flat(void)
{
	char slot[600];
	assert(!game_folder_exists(slot, sizeof slot));
	assert(planned_files == 0);
}

static void mutate_receipt_byte(void)
{
	char f[400];
	gba_cart_id cart;
	char key[GBA_ID_LEN];
	assert(gba_cart_identify(ROM, &cart));
	gba_saveid_key(&cart, key);
	snprintf(f, sizeof f, ROOT "/saves/gba/%s.imported", key);
	FILE *r = fopen(f, "r+b");
	assert(r && !fseek(r, 40, SEEK_SET) && fputc('Z', r) != EOF && !fclose(r));
}

/* One launch of a game, the 3DS way (a route folder buffer): returns whether it opened; the folder the launch plays
 * from ("" for the released files) is copied out before the session ends. */
static bool launch_at(const char *path, char *folder_out, size_t cap)
{
	char folder[512];
	gba_saveid_route_scope(folder, sizeof folder);
	char key[GBA_ID_LEN] = {0};
	bool ok = gba_saveid_open(path, key);
	const char *p = ok ? gba_saveid_progress_folder(key) : NULL;
	snprintf(folder_out, cap, "%s", p ? p : "");
	gba_saveid_route_scope(NULL, 0);
	gba_saveid_close();
	return ok;
}

static void put_old_file_same_time(const char *path, unsigned seed)
{
	struct stat st;
	assert(!stat(path, &st));
	size_t n = (size_t)st.st_size;
	struct timespec times[2] = {st.st_atim, st.st_mtim};
	put_pattern(path, n, seed);   /* the same size, other bytes ... */
	assert(!utimensat(AT_FDCWD, path, times, 0));   /* ... and the time a card copy puts back */
}

/* A game moved into its folder, old files untouched; then the cases that follow a move. */
#include "live.inc"
static bool argc_count;   /* COUNT_SITES: count the session move instead of checking it */
static int run_session_case(const char *test)
{
	char folder[600], key[GBA_ID_LEN], f[700];
	gba_cart_id cart;
	assert(gba_cart_identify(ROM, &cart));
	gba_saveid_key(&cart, key);
	if (!strcmp(test, "session-no-memory")) {
		no_move_memory(key);
		return 0;
	}
	if (!strcmp(test, "session-move") || !strcmp(test, "session-final-failed")) {
		take_snapshot();
		if (!strcmp(test, "session-final-failed")) {
			final_failed = true;                       /* the last Continue write failed: still to be retried */
			gba_saveid_session_move();
			assert(!game_folder_exists(f, sizeof f));   /* nothing moved */
			check_untouched();
			assert(launch_at(ROM, folder, sizeof folder) && !folder[0]);   /* the next launch reads the flat files */
			snprintf(f, sizeof f, ROOT "/saves/gba/%s.sav", key);
			assert(access(f, F_OK) == 0);
			final_failed = false;                       /* retried and written: the session ends settled */
		}
#ifdef COUNT_SITES
		if (argc_count) counting = true;
#endif
		gba_saveid_session_move();
#ifdef COUNT_SITES
		counting = false;
		if (argc_count) {   /* what returning to the shelf can cost: the plan, the proof, the copy and its read-back */
			printf("SESSION-COST %s: open=%u stat=%u list=%u entries=%u read=%u write=%u other=%u  3DS requests=%u\n", test, c_open, c_stat,
				c_list, c_entry, c_read, c_write, c_other, c_open + c_stat + c_list + c_entry / 32 + c_read + c_write + c_other);
			return 0;
		}
#endif
		expect_moved();
		check_untouched();
		assert(launch_at(ROM, folder, sizeof folder) && strstr(folder, "Game Boy Advance"));   /* it plays from the folder now */
		printf("%s: played from %s\n", test, folder);
		return 0;
	}
	if (!strcmp(test, "session-late-request") || !strcmp(test, "session-closing")) {
		/* a launch requested (or the close) after the move was requested but before its first card read: no card work */
		take_snapshot();
		if (!strcmp(test, "session-closing")) bb_launch_note_closing();
		else stop_after = 0;
		gba_saveid_session_move();
		assert(!game_folder_exists(f, sizeof f));
		check_untouched();
		assert(launch_at(ROM, folder, sizeof folder) && !folder[0]);
		return 0;
	}
	if (!strcmp(test, "setup-retained-retry")) {
		/* Setup interrupted, a final Continue write failed and is retained, Setup readmitted: it publishes nothing behind
		 * the failure; the retry writes the flat files; the next batch moves them; the next point goes to the folder only. */
		char state[700], slot[600];
		unsigned char retry[90000], next[90000];
		snprintf(state, sizeof state, ROOT "/states/gba/%s.state10", key);
		take_snapshot();
		final_failed = true;
		bbm_totals t = run_batch();
		(void)t;   /* its game item is refused (the lease recheck), never published */
		assert(!game_folder_exists(slot, sizeof slot));   /* nothing published behind the failure */
		check_untouched();
		put_pattern(state, 90000, 61);                               /* the retry: written to the flat files */
		assert(safe_read_exact(state, retry, sizeof retry) == SAFE_NAME_PRESENT);
		final_failed = false;
		take_snapshot();
		t = run_batch();
		assert(!t.failed && !t.plan_failed);
		expect_moved();                                               /* Slot 1 holds the retried point and the battery */
		assert(game_folder_exists(slot, sizeof slot));
		snprintf(f, sizeof f, "%s/Continue.state", slot);
		assert(safe_verify(f, retry, sizeof retry));
		check_untouched();
		assert(launch_at(ROM, folder, sizeof folder) && strstr(folder, "Game Boy Advance"));
		put_pattern(f, 90000, 62);                                   /* the next point, written where the game plays */
		assert(safe_read_exact(f, next, sizeof next) == SAFE_NAME_PRESENT);
		assert(launch_at(ROM, folder, sizeof folder) && strstr(folder, "Game Boy Advance"));
		assert(safe_verify(f, next, sizeof next));                         /* the folder keeps it ... */
		assert(safe_verify(state, retry, sizeof retry));                    /* ... and the flat copy stays the retried point */
		return 0;
	}
	if (!strncmp(test, "replacement-", 12) && strcmp(test, "replacement-own-progress"))
		return replacement(test, key);
	if (!strcmp(test, "session-committed")) {
		begin_game(key,NULL);
		assert(bb_save_state(0,true) && bb_save_state(BB_SLOT_CONTINUE,true));
		end_game();
		stop_committed = true;
		gba_saveid_session_move();
		assert(closing);
		assert(gba_saveid_progress_route(ROM, &cart, folder, sizeof folder, false) == BBP_ROUTE_NEW);
		bb_content_id id={.crc=crc32(0,cart.header,sizeof cart.header)};
		strcpy(id.key,key);
		assert(bb_save_continue_peek_at(&system_gba,&id,folder,cart.digest,cart.size,NULL,NULL,NULL));
		expect_moved();
		return 0;
	}
	if (!strcmp(test, "session-cancel")) {
		/* A launch (or Save Slots, or a close) stops the move at every poll in turn: nothing a launch could trust is left,
		 * the flat files are untouched and the game plays from them; the next session's move then completes. */
		take_snapshot();
		for (unsigned n = 0;; n++) {
			pid_t child = fork();
			assert(child >= 0);
			if (!child) { stop_after = n; stop_polls = 0; gba_saveid_session_move(); char s[600]; _exit(game_folder_exists(s, sizeof s) ? 7 : 0); }
			int status;
			assert(waitpid(child, &status, 0) == child && WIFEXITED(status));
			if (WEXITSTATUS(status) == 7) {
				printf("session-cancel: the move completes after %u polls; every earlier stop left the flat files alone\n", n);
				expect_moved();
				check_untouched();
				return 0;
			}
			assert(!WEXITSTATUS(status));
			assert(!game_folder_exists(f, sizeof f));          /* no folder a launch could trust */
			check_untouched();                                 /* the flat files are exactly as they were */
			bool opened = launch_at(ROM, folder, sizeof folder);
			assert(opened);
			if (folder[0]) {
				/* the stop came after the move's commit (its verified copy was complete): the launch finished the install
				 * (the recovery of an interrupted install, as after a power cut) and plays the complete folder. */
				fprintf(stderr, "session-cancel: after %u polls the stop came past the commit; the launch finished it\n", n);
				expect_moved();
				check_untouched();
				return 0;
			}
			/* before the commit: nothing a launch could trust was left; the game plays from the flat files */
			assert(n < 2000);
		}
	}
	if (!strcmp(test, "moved-old-file-changed")) {
		bbm_totals t = run_batch();                   /* Setup moves it (valid receipt) */
		assert(!t.failed && !t.plan_failed);
		expect_moved();
		snprintf(f, sizeof f, ROOT "/saves/gba/%s.sav", full);
		put_pattern(f, 131072, 99);                   /* an old file changed afterwards (a downgrade, a card copy) */
		snprintf(f, sizeof f, ROOT "/states/gba/%s.state0", full);
		put_old_file_same_time(f, 98);
		assert(launch_at(ROM, folder, sizeof folder) && strstr(folder, "Game Boy Advance"));   /* still launches, from its folder */
		return 0;
	}
	if (!strcmp(test, "replacement-own-progress")) {
		gba_saveid_session_move();                    /* A: moved */
		expect_moved();
		char a_slot[600], a_bat[700];
		assert(game_folder_exists(a_slot, sizeof a_slot));
		snprintf(a_bat, sizeof a_bat, "%s/Aster.sav", a_slot);
		unsigned char original[sizeof ram];
		assert(safe_read_exact(a_bat, original, sizeof original) == SAFE_NAME_PRESENT);
		write_rom("sdmc:/roms/B.gba", "S000", 9);      /* B: the same code, another revision */
		assert(launch_at("sdmc:/roms/B.gba", folder, sizeof folder) && !folder[0]);
		gba_cart_id b;
		char bkey[GBA_ID_LEN];
		assert(gba_cart_identify("sdmc:/roms/B.gba", &b));
		gba_saveid_key(&b, bkey);
		assert(strcmp(bkey, key));
		snprintf(f, sizeof f, ROOT "/saves/gba/%s.sav", bkey);
		put_pattern(f, 131072, 77);                    /* B is played and saves (flat, as a first launch plays) */
		assert(safe_read_exact(f, expected, sizeof expected) == SAFE_NAME_PRESENT);
		assert(!rename(ROM, ROOT "/trash-a.gba"));     /* A leaves the library; B takes its path */
		assert(!rename("sdmc:/roms/B.gba", ROM));
		begin_game(bkey, expected);
		assert(!session_folder[0]);
		end_game();
		assert(safe_verify(f, expected, sizeof expected));
		assert(safe_verify(a_bat, original, sizeof original));
		return 0;
	}
	assert(!"unknown session case");
	return 1;
}

/* Neither screen should start a folder operation while this game is on the flat layout. */
static int unexpected_slots(const bbg_game *owner, const bbp_game *game, void *ctx)
{
	(void)owner; (void)game; (void)ctx;
	abort();
}

static void check_flat_menus(int want, const char *text)
{
	int slots=bbp_visit_owner(gba_saveid_earlier_saves,rom_path,unexpected_slots,NULL,false);
	int earlier=gba_saveid_earlier_saves(rom_path);
	assert(slots==want && earlier==want);
	assert(!strcmp(bb_earlier_problem(slots),text) && !strcmp(bb_earlier_problem(earlier),text));
}

/* At the worker's move check the game lease is already held. */
static bool inspect_move;
bbp_legacy_result __real_gba_legacy_foreign_proof(const char *,const gba_cart_id *,const char *);
bbp_legacy_result __wrap_gba_legacy_foreign_proof(const char *path,const gba_cart_id *cart,const char *id)
{
	if (inspect_move) {
		inspect_move=false;
		check_flat_menus(BBP_EARLIER_BUSY,"Saves are still being checked. Try again in a moment.");
	}
	return __real_gba_legacy_foreign_proof(path,cart,id);
}

static void renamed_menus(const char *key)
{
	begin_game(key,NULL);
	assert(!*session_folder);
	memset(expected,63,sizeof expected);
	memcpy(ram,expected,sizeof ram);
	assert(bb_save_queue());
	end_game();
	inspect_move=true;
	gba_saveid_session_move();
	assert(!inspect_move);
	check_flat_menus(BBP_EARLIER_FLAT,"This game still uses its earlier saves. Save Slots are not available for it yet.");
	begin_game(key,expected);
	assert(!*session_folder);
	end_game();
	gba_saveid_session_move();
	expect_flat();
}

static void plan_video(void)
{
	const char *path = "sdmc:/roms/Game Boy Advance Video - Shrek 2 (USA) (Rev 6).gba";
	const char *save = ROOT "/saves/gba/Game Boy Advance Video - Shrek 2 (USA) (Rev 6).sav";
	put(save, "keep", 4);
	gba_saveid_plan_scope(true);
	bb_move_plan plan = {.files = 1};
	assert(gba_saveid_plan_candidate(path));
	assert(!gba_saveid_plan_path(path, &plan));  /* missing card file still blocks the receipt */
	rom_size = 64u << 20;
	write_rom(path, "M2SE", 7);
	assert(gba_saveid_plan_path(path, &plan));
	assert(!plan.files && !plan.pending && !plan.receipted && !plan.retained);
	gba_saveid_plan_scope(false);
	FILE *f = fopen(save, "rb");
	char data[4];
	assert(f && fread(data, 1, sizeof data, f) == sizeof data && !memcmp(data, "keep", 4));
	assert(fgetc(f) == EOF && !ferror(f) && !fclose(f));
}

int main(int argc, char **argv)
{
	assert(argc >= 2);
	argc_count = argc > 2;
	const char *test = argv[1];
	FILE *hf = fopen("../../header", "rb");
	assert(hf && fread(gba_header, 1, sizeof gba_header, hf) == sizeof gba_header && !fclose(hf));
	bbp_host_launch_moves = false;   /* the 3DS: a launch never moves */
	if (!strcmp(test, "setup-video")) { plan_video(); return 0; }
	if (!strcmp(test, "replacement-backup-sample")) rom_size *= 4;
	write_rom(ROM, "S000", 7);
	if (strcmp(test, "replacement-controls")) old_family(strcmp(test,"session-committed") && (strncmp(test,"replacement-",12) || !strcmp(test,"replacement-own-progress")), test);   /* that one: a game first played after Setup, no old files */
	bool second_game = !strcmp(test, "same-code-other-cartridge");
	if (second_game) write_rom("sdmc:/roms/Other.gba", "S000", 9);
	first_launch();                  /* 0.9.6's first launch of a game last played before 0.9.5 */
	if (!strncmp(test, "session-", 8) || !strncmp(test, "replacement-", 12) || !strcmp(test, "moved-old-file-changed") ||
	    !strcmp(test, "setup-retained-retry"))
		return run_session_case(test);
	char key[GBA_ID_LEN];
	gba_cart_id cart;
	assert(gba_cart_identify(ROM, &cart));
	gba_saveid_key(&cart, key);
	char f[400];
	snprintf(f, sizeof f, ROOT "/saves/gba/%s.imported", key);
	assert(access(f, F_OK) == 0);    /* the import settled */

	/* 0.9.5 wrote its ring after import, under the settled cartridge key. */
	if (!strcmp(test,"moved-ring")) {
		for (unsigned i=0;i<HIST_RING;i++) {
			snprintf(f,sizeof f,ROOT "/backups/%s/%08u-save-%u.sav",key,i+8,moved_dates[i]);
			put_pattern(f,131072,7+i);
		}
	}
	if (!strcmp(test, "receipt-damaged")) mutate_receipt_byte();
	if (!strcmp(test, "family-file-changed")) {
		snprintf(f, sizeof f, ROOT "/saves/gba/%s.sav", full);
		put_pattern(f, 131072, 99);   /* played in 0.9.4 after the import */
	}
	if (!strcmp(test, "family-file-added")) {
		snprintf(f, sizeof f, ROOT "/states/gba/%s.state3", full);
		put_pattern(f, 90000, 42);
	}
	if (!strcmp(test, "fork")) {
		snprintf(f, sizeof f, ROOT "/saves/gba/gb4-%.6s0000000000000.sav", key + 4);
		put_pattern(f, 131072, 55);
	}
	if (!strcmp(test, "other-claim")) {   /* the old family now claimed by another cartridge's digest */
		char normalized[256], claim_path[512];
		legacy_claim claim = {0};
		gba_legacy_claim_source(normalized, full);
		gba_legacy_claim_path(claim_path, normalized);
		for (unsigned i = 0; i < sizeof claim.digest; i++) claim.digest[i] = (unsigned char)(cart.digest[i] ^ 0x5a);
		snprintf(claim.source, sizeof claim.source, "%s", normalized);
		claim.crc = crc32(0, (const void *)&claim, offsetof(legacy_claim, crc));
		put(claim_path, &claim, sizeof claim);
	}
	if (!strcmp(test, "content-changed-same-time")) {   /* a timestamp-preserving restore of newer progress */
		snprintf(f, sizeof f, ROOT "/saves/gba/%s.sav", full);
		put_old_file_same_time(f, 99);
	}
	if (!strcmp(test, "malformed-entry") || !strcmp(test, "receipt-noncanonical")) {   /* a checksummed receipt with an entry that cannot be: a family that is not there, a flag byte that is not 0 or 1 */
		snprintf(f, sizeof f, ROOT "/saves/gba/%s.imported", key);
		FILE *r = fopen(f, "r+b");
		unsigned char buf[8192];
		assert(r);
		size_t n = fread(buf, 1, sizeof buf, r);
		legacy_receipt *rec = (legacy_receipt *)buf;
		assert(n == sizeof *rec + rec->count * sizeof(legacy_file) && rec->count);
		if (!strcmp(test, "malformed-entry")) rec->files[0].family = 9;
		else *(unsigned char *)&rec->files[0].known = 2;
		rec->checksum = receipt_checksum(rec, n);
		assert(!fseek(r, 0, SEEK_SET) && fwrite(buf, 1, n, r) == n && !fclose(r));
	}
	if (!strcmp(test, "renamed-rom")) {                 /* the ROM file renamed after the import */
		assert(!rename(ROM, "sdmc:/roms/Renamed.gba"));
		rom_path = "sdmc:/roms/Renamed.gba";
	}
	if (!strcmp(test, "no-receipt")) {   /* the import never completed: no receipt, only the plan */
		snprintf(f, sizeof f, ROOT "/saves/gba/%s.imported", key);
		assert(!rename(f, ROOT "/trash-imported"));
	}
	if (!strcmp(test, "no-space")) free_cap = 4096;   /* a full card: the copy cannot be made */
	take_snapshot();
#ifdef COUNT_SITES
	if (argc > 2) {   /* the plan alone: what a game costs the batch before any copy */
		bbp_families_start();
		gba_saveid_plan_scope(true);
		counting = true;
		bb_move_plan p = {0};
		assert(gba_saveid_plan_path(ROM, &p));
		counting = false;
		gba_saveid_plan_scope(false);
		printf("PLAN-COST %s: files=%u open=%u stat=%u list=%u entries=%u read=%u write=%u other=%u  3DS requests(32 entries a request)=%u\n",
			test, p.files, c_open, c_stat, c_list, c_entry, c_read, c_write, c_other, c_open + c_stat + c_list + c_entry / 32 + c_read + c_write + c_other);
		return 0;
	}
#endif
	bbm_totals t = run_batch();
	printf("%s: batch moved=%u failed=%u plan_failed=%u planned_files=%u\n", test, t.moved, t.failed, t.plan_failed, planned_files);
	if (!strcmp(test, "no-space")) {   /* nothing moved, nothing broken: the game keeps playing its flat files */
		char slot[600];
		assert(!game_folder_exists(slot, sizeof slot));
		check_untouched();
		return 0;
	}
	assert(!t.failed && !t.plan_failed);
	if (!strncmp(test,"old-import",10)) {
		expect_moved();
		check_untouched();
		begin_game(key,NULL);
		assert(*session_folder);
		memset(expected,87,sizeof expected);
		memcpy(ram,expected,sizeof ram);
		assert(bb_save_queue());
		end_game();
		check_untouched();
		assert(bbp_visit_owner(gba_saveid_earlier_saves,ROM,old_import_visit,(void *)test,false)==1);
		return 0;
	}
	if (!strcmp(test,"moved-ring")) {
		expect_moved();
		char digest[65],group[256];bbp_owner_hex(cart.digest,digest);
		snprintf(group,sizeof group,BBP_PROGRESS_BACKUPS_DIR "/gba-%s-1",digest);
		hist_entry_t rows[HIST_RING+2];
		assert(history_game_saves(group,".sav",rows,HIST_RING+2)==HIST_RING);
		for (unsigned i=0;i<HIST_RING;i++) {
			unsigned old=HIST_RING-1-i;
			assert(rows[i].seq==8+old && rows[i].kind==HIST_SAVE && rows[i].when==moved_dates[old]);
			snprintf(f,sizeof f,ROOT "/backups/%s/%08u-save-%u.sav",key,8+old,moved_dates[old]);
			assert(same_bytes(f,rows[i].path)==131072);
		}
		snprintf(group,sizeof group,BBP_PROGRESS_BACKUPS_DIR "/gba-%s-2",digest);
		assert(history_game_saves(group,".sav",rows,HIST_RING+2)==0);
	} else if (!strcmp(test, "valid") || !strcmp(test, "same-code-other-cartridge")) expect_moved();
	else expect_flat();
	check_untouched();
	if (!strcmp(test,"renamed-rom")) renamed_menus(key);
	return 0;
}
