/* Honest real-sized-ROM I/O counter benchmark for the GBA batch move (Planning vs Copying).
 * Uses real 4 MiB sparse ROMs, real 64 KiB legacy saves + .rom-owner files, and the real GBA adapter
 * wired through bbm_move_all_planned(), with per-phase syscall counters (no flatter-by-tiny-ROMs). */
#define _GNU_SOURCE
#include "../common/sd_mkdir.h"
#include "gba_cart.h"
#include "gba_saveid.h"
#include "bb_gen.h"
#include "bb_move.h"
#include "bb_paths.h"
#include "bb_progress_owner.h"
#include "safefile.h"
#include "app_policy.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

enum {
	ROM_SIZE = 4 * 1024 * 1024,
	SAVE_SIZE = 64 * 1024,
	MAX_FDS = 1024,
};

typedef struct {
	unsigned opens_attempted;
	unsigned opens_succeeded;
	unsigned rom_opens;
	unsigned dir_opens;
	unsigned stats_attempted;
	unsigned stats_missing;
	unsigned system_listings;   /* listings of Saves/Game Boy Advance: the folder every moved game makes bigger */
	uint64_t card_bytes_read;
	uint64_t rom_bytes_read;
} io_counts;

static bool counting;
static const char *overlap_path;
static const gba_cart_id *overlap_cart;
static unsigned stages;
static io_counts cur_counts;
static bool fd_is_rom[MAX_FDS];
static unsigned char gba_header[192];

int __real_open(const char *path, int flags, ...);
int __real_open64(const char *path, int flags, ...);
FILE *__real_fopen(const char *path, const char *mode);
ssize_t __real_read(int fd, void *buf, size_t count);
size_t __real_fread(void *ptr, size_t size, size_t nmemb, FILE *stream);
int __real_stat(const char *path, struct stat *st);
DIR *__real_opendir(const char *name);

static bool is_rom_path(const char *path)
{
	if (!path) return false;
	size_t n = strlen(path);
	return n > 4 && !strcasecmp(path + n - 4, ".gba");
}

int __wrap_open(const char *path, int flags, ...)
{
	mode_t mode = 0;
	if (flags & O_CREAT) {
		va_list ap;
		va_start(ap, flags);
		mode = (mode_t)va_arg(ap, int);
		va_end(ap);
	}
	int fd = (flags & O_CREAT) ? __real_open(path, flags, mode) : __real_open(path, flags);
	if (fd >= 0 && fd < MAX_FDS) fd_is_rom[fd] = is_rom_path(path);
	if (counting) {
		cur_counts.opens_attempted++;
		if (fd >= 0) cur_counts.opens_succeeded++;
		if (is_rom_path(path)) cur_counts.rom_opens++;
	}
	return fd;
}

int __wrap_open64(const char *path, int flags, ...)
{
	mode_t mode = 0;
	if (flags & O_CREAT) {
		va_list ap;
		va_start(ap, flags);
		mode = (mode_t)va_arg(ap, int);
		va_end(ap);
	}
	int fd = (flags & O_CREAT) ? __real_open64(path, flags, mode) : __real_open64(path, flags);
	if (fd >= 0 && fd < MAX_FDS) fd_is_rom[fd] = is_rom_path(path);
	if (counting) {
		cur_counts.opens_attempted++;
		if (fd >= 0) cur_counts.opens_succeeded++;
		if (is_rom_path(path)) cur_counts.rom_opens++;
	}
	return fd;
}

FILE *__wrap_fopen(const char *path, const char *mode)
{
	FILE *f = __real_fopen(path, mode);
	if (overlap_path && f && mode[0] == 'w' && strstr(path, ".hint-v2.tmp")) {
		assert(++stages == 1);   /* a simultaneous menu lookup must not open the same stage */
		gba_cart_remember(overlap_path, overlap_cart);
	}
	if (f) {
		int fd = fileno(f);
		if (fd >= 0 && fd < MAX_FDS) fd_is_rom[fd] = is_rom_path(path);
	}
	if (counting) {
		cur_counts.opens_attempted++;
		if (f) cur_counts.opens_succeeded++;
		if (is_rom_path(path) && mode && mode[0] == 'r') cur_counts.rom_opens++;
	}
	return f;
}

ssize_t __wrap_read(int fd, void *buf, size_t count)
{
	ssize_t n = __real_read(fd, buf, count);
	if (counting && n > 0) {
		cur_counts.card_bytes_read += (uint64_t)n;
		if (fd >= 0 && fd < MAX_FDS && fd_is_rom[fd]) cur_counts.rom_bytes_read += (uint64_t)n;
	}
	return n;
}

size_t __wrap_fread(void *ptr, size_t size, size_t nmemb, FILE *stream)
{
	size_t n = __real_fread(ptr, size, nmemb, stream);
	if (counting && n > 0 && stream) {
		uint64_t bytes = (uint64_t)n * (uint64_t)size;
		cur_counts.card_bytes_read += bytes;
		int fd = fileno(stream);
		if (fd >= 0 && fd < MAX_FDS && fd_is_rom[fd]) cur_counts.rom_bytes_read += bytes;
	}
	return n;
}

int __wrap_stat(const char *path, struct stat *st)
{
	int r = __real_stat(path, st);
	if (counting) {
		cur_counts.stats_attempted++;
		if (r != 0 && errno == ENOENT) cur_counts.stats_missing++;
	}
	return r;
}

DIR *__wrap_opendir(const char *name)
{
	if (counting) {
		cur_counts.dir_opens++;
		size_t n = name ? strlen(name) : 0, k = strlen("/Saves/Game Boy Advance");
		if (n >= k && !strcmp(name + n - k, "/Saves/Game Boy Advance")) cur_counts.system_listings++;
	}
	return __real_opendir(name);
}

/* Stubs required by gba_legacy.c */
int gba_legacy_choose(const char *game, const char *other, bool damaged)
{
	(void)game; (void)other; (void)damaged;
	return 1;
}
int gba_legacy_library(const char *path, unsigned row, gba_legacy_game *game)
{
	(void)path; (void)row; (void)game;
	return 0;
}

static void mk_p(const char *path)
{
	char tmp[512];
	snprintf(tmp, sizeof tmp, "%s", path);
	for (char *p = tmp + 1; *p; p++) {
		if (*p == '/') {
			*p = 0;
			(void)__real_mkdir(tmp, 0700);
			*p = '/';
		}
	}
	(void)__real_mkdir(tmp, 0700);
}

static void write_sparse_rom(const char *path, unsigned id, unsigned extra_byte)
{
	int fd = __real_open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	assert(fd >= 0);
	assert(ftruncate(fd, ROM_SIZE) == 0);
	unsigned char hdr[192];
	memcpy(hdr, gba_header, sizeof hdr);
	char code[5];
	snprintf(code, sizeof code, "B%03u", id % 1000u);
	memcpy(hdr + 0xac, code, 4);
	unsigned sum = 0;
	for (unsigned i = 0xa0; i <= 0xbc; i++) sum += hdr[i];
	hdr[0xbd] = (unsigned char)(-sum - 0x19);
	assert(pwrite(fd, hdr, sizeof hdr, 0) == (ssize_t)sizeof hdr);
	/* Write unique bytes at all 5 sample windows so every ROM has a distinct 5-window sample. */
	uint32_t tag[2] = {id + 1u, extra_byte};
	for (unsigned w = 0; w < 5; w++) {
		off_t at = (off_t)((uint64_t)(ROM_SIZE - 4096) * w / 4) + 256;
		assert(pwrite(fd, tag, sizeof tag, at) == (ssize_t)sizeof tag);
	}
	assert(close(fd) == 0);
}

static void write_save_64k(const char *path, unsigned seed)
{
	static unsigned char buf[SAVE_SIZE];
	for (unsigned i = 0; i < SAVE_SIZE; i++) buf[i] = (unsigned char)((seed * 37u + i) & 0xffu);
	FILE *f = __real_fopen(path, "wb");
	assert(f && fwrite(buf, 1, sizeof buf, f) == sizeof buf && fclose(f) == 0);
}

static void setup_card_root(const char *root_dir)
{
	assert(mkdir(root_dir, 0700) == 0);
	assert(chdir(root_dir) == 0);
	mk_p(BBP_OLD_SAVES(GBA_SYSTEM_ID));
	mk_p(BBP_OLD_STATES(GBA_SYSTEM_ID));
	mk_p(BBP_CONFIG_DIR);
	mk_p("sdmc:/roms/gba");
}

typedef struct {
	const char **paths;
	char (*titles)[64];
	unsigned count;
	bool in_copy;
	io_counts plan_io;
	io_counts copy_io;
} bench_ctx;

static bool bench_plan(unsigned i, char *title, size_t tcap, unsigned *planned, unsigned *receipted, void *ctx)
{
	bench_ctx *b = ctx;
	if (i >= b->count) return false;
	snprintf(title, tcap, "%s", b->titles[i]);
	bb_move_plan p = {0};
	if (!gba_saveid_plan_path(b->paths[i], &p)) return false;
	*planned = p.files;
	*receipted = p.receipted - p.pending;
	return true;
}

static bbm_one bench_move(unsigned i, void *ctx)
{
	bench_ctx *b = ctx;
	if (!b->in_copy) {
		b->plan_io = cur_counts;
		memset(&cur_counts, 0, sizeof cur_counts);
		b->in_copy = true;
	}
	int r = gba_saveid_move_path(b->paths[i]);
	if (r == 0) return BBM_ONE_MOVED;
	if (r == 1) return BBM_ONE_NOTHING;
	if (r == 2) return BBM_ONE_DEFERRED;
	return BBM_ONE_FAILED;
}

typedef struct { io_counts plan, copy; } fixture_io;

static fixture_io run_fixture(const char *work_root, const char *name, unsigned ngames, unsigned nsaves, bool check_native)
{
	char sub[512];
	snprintf(sub, sizeof sub, "%s/%s", work_root, name);
	setup_card_root(sub);
	bbg_test_reboot();   /* a new card: the fence and leases of the last fixture's card are gone */

	if (check_native) {
		/* Fresh install agreement with first-run: .native-families directory + config.ini & touch marker. */
		assert(mkdir(BBP_NATIVE_FAMILIES_DIR, 0700) == 0);
		FILE *f = __real_fopen(BBP_CONFIG_FILE, "wb");
		assert(f && fwrite("theme=1\n", 1, 8, f) == 8 && fclose(f) == 0);
		f = __real_fopen(BBP_CONFIG_DIR "/touch-side-migrated-v1", "wb");
		assert(f && fwrite("1\n", 1, 2, f) == 2 && fclose(f) == 0);
		bbp_families_start();
		assert(!strcmp(bbp_settings_dir(), BBP_SETTINGS_NEW_DIR));
		assert(!strcmp(bbp_drawings_dir(), BBP_DRAWINGS_NEW_DIR));
		unsigned dp = 99, dr = 99, sp = 99, sr = 99;
		assert(bbp_families_plan(&dp, &dr, &sp, &sr) && dp == 0 && sp == 0);
	}

	const char **paths = calloc(ngames, sizeof *paths);
	char (*path_buf)[128] = calloc(ngames, sizeof *path_buf);
	char (*titles)[64] = calloc(ngames, sizeof *titles);
	assert(paths && path_buf && titles);

	for (unsigned i = 0; i < ngames; i++) {
		snprintf(path_buf[i], sizeof path_buf[i], "sdmc:/roms/gba/Game%03u.gba", i);
		snprintf(titles[i], sizeof titles[i], "Game %03u", i);
		paths[i] = path_buf[i];
		write_sparse_rom(paths[i], i, 0);
	}
	for (unsigned k = 0; k < nsaves; k++) {
		unsigned idx = (ngames > nsaves) ? (k * (ngames / nsaves)) : k;
		char key[GBA_ID_LEN], sav[300];
		assert(gba_saveid_open(paths[idx], key));
		gba_saveid_close();
		bbp_game g = {.system = GBA_SYSTEM_ID, .key = key};
		bbp_path(sav, sizeof sav, BBP_BATTERY, &g, 0, NULL);
		write_save_64k(sav, k + 1);
	}
	/* Clear host hint cache created by gba_saveid_open so benchmark matches cold first boot! */
	char hdir[256];
	bbp_game gg = {.system = GBA_SYSTEM_ID};
	bbp_path(hdir, sizeof hdir, BBP_ID_CACHE_DIR, &gg, 0, NULL);
	DIR *hd = __real_opendir(hdir);
	if (hd) {
		struct dirent *e;
		while ((e = readdir(hd))) {
			if (e->d_name[0] == '.') continue;
			char hp[512];
			snprintf(hp, sizeof hp, "%s/%s", hdir, e->d_name);
			(void)unlink(hp);
		}
		closedir(hd);
		(void)rmdir(hdir);
	}

	bench_ctx ctx = {.paths = paths, .titles = titles, .count = ngames};
	bbm_progress_store prog;
	bbm_progress_init(&prog);
	bbm_plan_batch batch = {
		.count = ngames,
		.plan = bench_plan,
		.move = bench_move,
		.context = &ctx,
	};

	memset(&cur_counts, 0, sizeof cur_counts);
	counting = true;
	gba_saveid_plan_scope(true);
	bbm_totals tot = bbm_move_all_planned(&prog, &batch);
	gba_saveid_plan_scope(false);
	counting = false;

	if (!ctx.in_copy) {
		ctx.plan_io = cur_counts;
	} else {
		ctx.copy_io = cur_counts;
	}

	unsigned sample_hits = 0, cache_hits = 0, full_fb = 0, tie_fb = 0;
	gba_saveid_plan_stats(&sample_hits, &cache_hits, &full_fb, &tie_fb);

	printf("BENCH %-16s games=%3u saves=%2u | PLAN: opens=%u/%u rom_opens=%u rom_read=%llu B card_read=%llu B dirs=%u miss_stat=%u | "
	       "COPY: opens=%u/%u rom_opens=%u rom_read=%llu B card_read=%llu B dirs=%u miss_stat=%u | "
	       "stats(sample=%u cache=%u full=%u tie=%u)\n",
	       name, ngames, nsaves,
	       ctx.plan_io.opens_succeeded, ctx.plan_io.opens_attempted, ctx.plan_io.rom_opens,
	       (unsigned long long)ctx.plan_io.rom_bytes_read, (unsigned long long)ctx.plan_io.card_bytes_read,
	       ctx.plan_io.dir_opens, ctx.plan_io.stats_missing,
	       ctx.copy_io.opens_succeeded, ctx.copy_io.opens_attempted, ctx.copy_io.rom_opens,
	       (unsigned long long)ctx.copy_io.rom_bytes_read, (unsigned long long)ctx.copy_io.card_bytes_read,
	       ctx.copy_io.dir_opens, ctx.copy_io.stats_missing,
	       sample_hits, cache_hits, full_fb, tie_fb);
	fflush(stdout);

	assert(tot.failed == 0 && tot.plan_failed == 0 && tot.deferred == 0 && !tot.stopped);
	assert(tot.moved == nsaves);
	/* Core algorithmic invariants: */
	/* 1. Copy phase reads ONLY written ROMs once each for full SHA-256 verification before any write (Case D);
	 *    non-owning games are NEVER opened or read in either phase (0 opens on clean card!). */
	assert(ctx.copy_io.rom_opens == nsaves);
	assert(ctx.copy_io.rom_bytes_read == (uint64_t)nsaves * (uint64_t)ROM_SIZE);
	/* 2. Planning phase opens ONLY the owning games (O(L), NEVER O(N)) and reads only 20 KiB sample per owning game! */
	assert(ctx.plan_io.rom_opens == nsaves);
	assert(ctx.plan_io.rom_bytes_read <= (uint64_t)nsaves * 32768ull);
	assert(sample_hits == nsaves);
	assert(cache_hits == 0);
	assert(full_fb == nsaves && tie_fb == 0);
	/* 3. Directory opens and missing-stat probes are O(1) per folder, NEVER O(N * 350)! */
	assert(ctx.plan_io.dir_opens <= 20);
	assert(ctx.plan_io.stats_missing <= 20);
	/* Copy: each moved game is one generation swap, which lists and reads back its own folders on the card (the
	 * build before the commit, the live folder after it) and probes that its new names are free: a fixed cost per
	 * moved game (measured 21 folder listings, 16 missing-name probes, under 6 save sizes read), nothing per
	 * unmoved game. Before its receipt, a first move also lists the game's old folders once more, read from the card
	 * (bbm_fresh_old_files_same: saves, states, config, games and cheats of GBA): 5 more. */
	assert(ctx.copy_io.dir_opens <= nsaves * (21 + 5) + 15);
	assert(ctx.copy_io.stats_missing <= nsaves * 16 + 20);
	/* 4. Copy non-ROM card bytes read scales only with save bytes (6x save size + small metadata). */
	if (nsaves > 0) {
		uint64_t non_rom_read = ctx.copy_io.card_bytes_read - ctx.copy_io.rom_bytes_read;
		assert(non_rom_read < (uint64_t)nsaves * (SAVE_SIZE * 6ull + 65536ull));
	}

	/* A second batch over the same card: every moved game is fully receipted; the copy callback never runs. */
	if (nsaves > 0) {
		bench_ctx again = {.paths = paths, .titles = titles, .count = ngames};
		bbm_plan_batch second = {.count = ngames, .plan = bench_plan, .move = bench_move, .context = &again};
		bbm_progress_init(&prog);
		gba_saveid_plan_scope(true);
		bbm_totals t2 = bbm_move_all_planned(&prog, &second);
		gba_saveid_plan_scope(false);
		assert(!again.in_copy && t2.moved == 0 && t2.failed == 0 && t2.plan_failed == 0);
		/* An ordinary start of a moved game (its old side unchanged): the card requests of its route and comparison */
		gba_cart_id cart;
		char folder[512];
		assert(gba_cart_identify(paths[0], &cart));
		memset(&cur_counts, 0, sizeof cur_counts);
		counting = true;
		bbp_route_result r = gba_saveid_progress_route(paths[0], &cart, folder, sizeof folder, true);
		counting = false;
		bbp_session_end();
		assert(r == BBP_ROUTE_NEW);
		printf("BENCH %-16s START of a moved game: opens=%u/%u dirs=%u stats=%u miss_stat=%u card_read=%llu B\n", name,
		       cur_counts.opens_succeeded, cur_counts.opens_attempted, cur_counts.dir_opens, cur_counts.stats_attempted,
		       cur_counts.stats_missing, (unsigned long long)cur_counts.card_bytes_read);
		printf("BENCH %-16s per moved game: COPY dirs=%.1f opens=%.1f miss_stat=%.1f; system folder listings in the "
		       "batch: %u (plan %u)\n", name, (double)ctx.copy_io.dir_opens / nsaves,
		       (double)ctx.copy_io.opens_attempted / nsaves, (double)ctx.copy_io.stats_missing / nsaves,
		       ctx.copy_io.system_listings, ctx.plan_io.system_listings);
	}

	free(paths);
	free(path_buf);
	free(titles);
	return (fixture_io){ctx.plan_io, ctx.copy_io};
}

static void run_revision_and_tie_fallback(const char *work_root)
{
	char sub[512];
	snprintf(sub, sizeof sub, "%s/rev-and-tie", work_root);
	setup_card_root(sub);
	bbg_test_reboot();   /* a new card: the fence and leases of the last fixture's card are gone */

	/* Part A: 4 MiB Revision A played -> replaced at same path by 4 MiB Revision B (differs in sample window). */
	const char *rev_path = "sdmc:/roms/gba/Rev4M.gba";
	write_sparse_rom(rev_path, 10, 1);
	char key_a[GBA_ID_LEN], sav_a[300];
	assert(gba_saveid_open(rev_path, key_a));
	gba_saveid_close();
	bbp_game ga = {.system = GBA_SYSTEM_ID, .key = key_a};
	bbp_path(sav_a, sizeof sav_a, BBP_BATTERY, &ga, 0, NULL);
	write_save_64k(sav_a, 10);
	write_sparse_rom(rev_path, 10, 2); /* Revision B: same size + game code, different sample bytes! */

	/* Part B: Two 4 MiB ROMs at DIFFERENT paths with identical 5-window samples (like synthetic multi-ROM sets),
	 * each with its own explicit path-keyed .rom-owner: both resolve via 20 KiB sample hit without full 4 MiB hash. */
	const char *tie1 = "sdmc:/roms/gba/TieOne.gba";
	const char *tie2 = "sdmc:/roms/gba/TieTwo.gba";
	write_sparse_rom(tie1, 20, 0);
	write_sparse_rom(tie2, 20, 0);
	int fd = __real_open(tie2, O_WRONLY);
	assert(fd >= 0);
	unsigned char diff = 0x77;
	assert(pwrite(fd, &diff, 1, 0x10000) == 1 && close(fd) == 0);
	char key_t1[GBA_ID_LEN], key_t2[GBA_ID_LEN], sav_t1[300], sav_t2[300];
	assert(gba_saveid_open(tie1, key_t1)); gba_saveid_close();
	assert(gba_saveid_open(tie2, key_t2)); gba_saveid_close();
	assert(strcmp(key_t1, key_t2) != 0);
	bbp_game gt1 = {.system = GBA_SYSTEM_ID, .key = key_t1};
	bbp_game gt2 = {.system = GBA_SYSTEM_ID, .key = key_t2};
	bbp_path(sav_t1, sizeof sav_t1, BBP_BATTERY, &gt1, 0, NULL);
	bbp_path(sav_t2, sizeof sav_t2, BBP_BATTERY, &gt2, 0, NULL);
	write_save_64k(sav_t1, 21);
	write_save_64k(sav_t2, 22);

	/* Part C: Orphan gb3-* battery save with NO .rom-owner falls back to full hash and moves cleanly. */
	const char *orphan = "sdmc:/roms/gba/Orphan4M.gba";
	write_sparse_rom(orphan, 30, 0);
	gba_cart_id oc;
	char key_o[GBA_ID_LEN], sav_o[300];
	assert(gba_cart_identify(orphan, &oc));
	gba_saveid_key(&oc, key_o);
	bbp_game go = {.system = GBA_SYSTEM_ID, .key = key_o};
	bbp_path(sav_o, sizeof sav_o, BBP_BATTERY, &go, 0, NULL);
	write_save_64k(sav_o, 31);

	gba_saveid_plan_scope(true);
	bb_move_plan p_rev = {0}, p_t1 = {0}, p_t2 = {0}, p_o = {0};
	assert(gba_saveid_plan_path(rev_path, &p_rev));
	assert(p_rev.files == 0); /* Revision B must NOT plan to move Rev A's save; stays legacy for adopt_progress! */
	assert(gba_saveid_plan_path(tie1, &p_t1) && p_t1.files == 1);
	assert(gba_saveid_plan_path(tie2, &p_t2) && p_t2.files == 1);
	assert(gba_saveid_plan_path(orphan, &p_o) && p_o.files == 1);
	assert(gba_saveid_move_path(rev_path) == 2); /* BBP_ROUTE_LEGACY! */
	assert(gba_saveid_move_path(tie1) == 0);
	assert(gba_saveid_move_path(tie2) == 0);
	assert(gba_saveid_move_path(orphan) == 0);
	gba_saveid_plan_scope(false);

	unsigned sh = 0, ch = 0, ff = 0, tf = 0;
	gba_saveid_plan_stats(&sh, &ch, &ff, &tf);
	printf("BENCH rev-and-orphan  sample=%u cache=%u full_fallbacks=%u tie_fallbacks=%u\n", sh, ch, ff, tf);
	/* Planning: rev & orphan full-hashed (2); tie1 & tie2 sampled (2).
	 * Copy: rev & orphan hit full_verified cache (2); tie1 & tie2 run full verify before write (2) -> total ff=4, ch=2. */
	assert(sh == 2 && ff == 4 && ch == 2);
}

static void replacement_hint(const char *root)
{
	char dir[512], save[512], key[GBA_ID_LEN];
	snprintf(dir, sizeof dir, "%s/replacement", root);
	setup_card_root(dir);
	bbg_test_reboot();
	const char *path = "sdmc:/roms/gba/Metroid Fusion (USA) [Rev A].gba";
	const char *other = "sdmc:/roms/gba/Metroid Fusion (USA) [Rev B].gba";
	write_sparse_rom(path, 42, 1);
	assert(gba_saveid_open(path, key));
	gba_saveid_close();
	write_sparse_rom(path, 42, 2);
	gba_cart_id cart, resolved;
	assert(gba_cart_identify(path, &cart));
	gba_cart_remember(path, &cart);
	gba_saveid_key(&cart, key);
	snprintf(save, sizeof save, BBP_OLD_SAVES(GBA_SYSTEM_ID) "/%s.sav", key);
	write_save_64k(save, 42);

	/* The played path disagrees with the replacement hint. Only launch can settle ownership. */
	gba_saveid_plan_scope(true);
	bb_move_plan plan;
	assert(gba_saveid_plan_path(path, &plan) && plan.retained && !plan.files);
	unsigned sample, cached, full;
	gba_saveid_plan_stats(&sample, &cached, &full, NULL);
	assert(!sample && cached == 1 && !full);
	assert(gba_saveid_resolve_batch(path, &resolved) && !memcmp(cart.digest, resolved.digest, GBA_DIGEST_BYTES));
	assert(gba_saveid_move_path(path) == 2 && !access(save, F_OK));
	gba_saveid_plan_stats(NULL, NULL, &full, NULL);
	assert(full == 1);
	gba_saveid_plan_scope(false);

	/* A second listing of an unplayed path can replace a verified entry with a sampled one. */
	write_sparse_rom(other, 42, 1);
	assert(gba_cart_identify(other, &resolved));
	gba_cart_remember(other, &resolved);
	gba_saveid_plan_scope(true);
	assert(gba_saveid_resolve_verified(other, &resolved));
	assert(memcmp(cart.digest, resolved.digest, GBA_DIGEST_BYTES));
	write_sparse_rom(other, 42, 2);
	assert(gba_cart_identify(other, &cart));
	gba_cart_remember(other, &cart);
	assert(gba_saveid_plan_path(other, &plan) && plan.files == 1);
	assert(gba_saveid_resolve_verified(other, &resolved));
	assert(!memcmp(cart.digest, resolved.digest, GBA_DIGEST_BYTES));
	gba_saveid_plan_stats(NULL, NULL, &full, NULL);
	assert(full == 2);
	gba_saveid_plan_scope(false);
}

/* A launch cuts Setup after planning. The parent has none of the child's in-memory identities. */
static void resume_plan(const char *root)
{
	char dir[512], save[512], key[GBA_ID_LEN];
	snprintf(dir, sizeof dir, "%s/resume", root);
	setup_card_root(dir);
	bbg_test_reboot();
	const char *path = "sdmc:/roms/gba/Golden Sun (USA) [Rev A].gba";
	const char *other = "sdmc:/roms/gba/Golden Sun - The Lost Age (USA).gba";
	write_sparse_rom(path, 40, 0);
	write_sparse_rom(other, 41, 0);
	gba_cart_id cart;
	assert(gba_cart_identify(path, &cart));
	gba_saveid_key(&cart, key);
	snprintf(save, sizeof save, BBP_OLD_SAVES(GBA_SYSTEM_ID) "/%s.sav", key);
	write_save_64k(save, 40);   /* unmatched key makes both games candidates */
	bb_move_plan plan;
	unsigned full;
	pid_t child = fork();
	assert(child >= 0);
	if (!child) {
		gba_saveid_plan_scope(true);
		overlap_path = path;
		overlap_cart = &cart;
		assert(gba_saveid_plan_path(path, &plan) && plan.files == 1);
		assert(stages == 1);
		overlap_path = NULL;
		assert(gba_saveid_plan_path(other, &plan) && !plan.files);
		gba_saveid_plan_stats(NULL, NULL, &full, NULL);
		assert(full == 2);
		_exit(0);
	}
	int status;
	assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && !WEXITSTATUS(status));
	for (unsigned i = 0; i < 2; i++) {
		gba_saveid_plan_scope(true);
		cur_counts = (io_counts){0};
		counting = true;
		assert(gba_saveid_plan_path(path, &plan) && plan.files == 1);
		assert(gba_saveid_plan_path(other, &plan) && !plan.files);
		counting = false;
		gba_saveid_plan_stats(NULL, NULL, &full, NULL);
		assert(!full && cur_counts.rom_bytes_read == 2 * 5 * 4096);
		gba_saveid_plan_scope(false);
	}
	assert(gba_cart_cached_for_launch(path, &cart));
	write_sparse_rom(other, 41, 1);
	gba_saveid_plan_scope(true);
	assert(gba_saveid_plan_path(other, &plan) && !plan.files);
	assert(gba_saveid_plan_path(path, &plan) && plan.files == 1);
	gba_saveid_plan_stats(NULL, NULL, &full, NULL);
	assert(full == 1);   /* replaced ROM invalidated its hint */
	assert(gba_saveid_move_path(path) == 0);
	gba_saveid_plan_stats(NULL, NULL, &full, NULL);
	assert(full == 2);   /* the resumed plan still needs full verification for a write */
	gba_saveid_plan_scope(false);
}

int main(void)
{
	FILE *hf = __real_fopen("header", "rb");
	assert(hf && fread(gba_header, 1, sizeof gba_header, hf) == sizeof gba_header && fclose(hf) == 0);
	char work_root[512];
	assert(getcwd(work_root, sizeof work_root) != NULL);

	replacement_hint(work_root);
	resume_plan(work_root);
	run_fixture(work_root, "g030-s30", 30, 30, false);
	run_fixture(work_root, "g300-s300", 300, 300, false);
	run_fixture(work_root, "g100-s38", 100, 38, false);
	run_fixture(work_root, "g380-s02", 380, 2, false);
	run_fixture(work_root, "g380-clean", 380, 0, true);
	/* Games that are not moved cost nothing: one moved game among 300 costs exactly what it costs among 10. */
	fixture_io few = run_fixture(work_root, "g010-s01", 10, 1, false);
	fixture_io many = run_fixture(work_root, "g300-s01", 300, 1, false);
	assert(!memcmp(&few.copy, &many.copy, sizeof few.copy));
	assert(many.plan.dir_opens == few.plan.dir_opens && many.plan.stats_missing == few.plan.stats_missing);
	assert(many.plan.opens_attempted == few.plan.opens_attempted && many.plan.rom_opens == 1);
	puts("GBA one moved game among 300: copy and planning cost the same as among 10 PASS");
	run_revision_and_tie_fallback(work_root);
	puts("GBA real-sized 4 MiB move-bench PASS");
	return 0;
}
