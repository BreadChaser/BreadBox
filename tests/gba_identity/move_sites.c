/* Card requests of Setup's save move, counted per call site, on a card shaped like a real 0.9.5 upgrade (the first-boot
 * benchmark's b-upgrade card): two GBA games with a battery and an identity claim, one cheat file, 436 other files in
 * saves/gba, and the Settings family (config.ini and two system files). Every file-system call of the move goes
 * through a counting wrapper that records the first frame inside the mover or an adapter, so the table says which
 * function asks the card how often. Run: tests/gba_identity/run.sh (prints the table; MOVE_SITES_BUDGET checks it). */
#define _GNU_SOURCE
#include "../common/sd_mkdir.h"
#include "gba_cart.h"
#include "gba_saveid.h"
#include "bb_gen.h"
#include "bb_move.h"
#include "bb_paths.h"
#include "bb_progress_owner.h"
#include "safefile.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { ROM_SIZE = 4 * 1024 * 1024, OPS = 11, MAX_SITES = 4096, FRAMES = 12 };
static const char *const op_name[OPS] = {"open", "stat", "list", "entry", "read", "write", "close", "rename", "mkdir",
	"delete", "sync"};
enum { OP_OPEN, OP_STAT, OP_LIST, OP_ENTRY, OP_READ, OP_WRITE, OP_CLOSE, OP_RENAME, OP_MKDIR, OP_DELETE, OP_SYNC };

typedef struct { void *pc[FRAMES]; int n; unsigned op, count; } site;
static site sites[MAX_SITES];
static unsigned nsites;
static bool counting, in_hook;
static unsigned char gba_header[192];

/* One stack per call; the same stack and op add up. Symbolized once, at the end (addr2line). */
static void note(unsigned op)
{
	if (!counting || in_hook) return;
	in_hook = true;
	void *pc[FRAMES + 2];
	int n = backtrace(pc, FRAMES + 2) - 2;
	if (n > FRAMES) n = FRAMES;
	if (n < 0) n = 0;
	unsigned i = 0;
	for (; i < nsites; i++)
		if (sites[i].op == op && sites[i].n == n && !memcmp(sites[i].pc, pc + 2, (size_t)n * sizeof *pc)) break;
	if (i == nsites && nsites < MAX_SITES) {
		sites[i] = (site){.n = n, .op = op};
		memcpy(sites[i].pc, pc + 2, (size_t)n * sizeof *pc);
		nsites++;
	}
	if (i < MAX_SITES) sites[i].count++;
	in_hook = false;
}

#define WRAP(ret, name, params, args, op) \
	ret __real_##name params; \
	ret __wrap_##name params { note(op); return __real_##name args; }
int __real_open(const char *path, int flags, ...);
int __wrap_open(const char *path, int flags, ...)
{
	mode_t mode = 0;
	if (flags & O_CREAT) { va_list ap; va_start(ap, flags); mode = (mode_t)va_arg(ap, int); va_end(ap); }
	note(OP_OPEN);
	return __real_open(path, flags, mode);
}
WRAP(FILE *, fopen, (const char *p, const char *m), (p, m), OP_OPEN)
WRAP(int, stat, (const char *p, struct stat *s), (p, s), OP_STAT)
WRAP(int, lstat, (const char *p, struct stat *s), (p, s), OP_STAT)
/* MOVE_SITES_PATHS: entries read per folder (which folders the move lists, and how often). */
enum { MAX_DIRS = 256 };
static struct { char path[256]; unsigned lists, entries; } dirs[MAX_DIRS];
static struct { DIR *d; unsigned at; } open_dirs[64];
DIR *__real_opendir(const char *p);
DIR *__wrap_opendir(const char *p)
{
	note(OP_LIST);
	DIR *d = __real_opendir(p);
	if (counting && d) {
		unsigned i = 0;
		while (i < MAX_DIRS && dirs[i].path[0] && strcmp(dirs[i].path, p)) i++;
		if (i < MAX_DIRS) {
			snprintf(dirs[i].path, sizeof dirs[i].path, "%s", p);
			dirs[i].lists++;
			for (unsigned k = 0; k < 64; k++)
				if (!open_dirs[k].d) { open_dirs[k].d = d; open_dirs[k].at = i; break; }
		}
	}
	return d;
}
static void entry_read(DIR *d)
{
	for (unsigned k = 0; k < 64; k++)
		if (open_dirs[k].d == d) { dirs[open_dirs[k].at].entries++; return; }
}
int __real_closedir(DIR *d);
int __wrap_closedir(DIR *d)
{
	for (unsigned k = 0; k < 64; k++)
		if (open_dirs[k].d == d) open_dirs[k].d = NULL;
	return __real_closedir(d);
}
struct dirent *__real_readdir(DIR *d);
struct dirent *__wrap_readdir(DIR *d)
{
	note(OP_ENTRY);
	if (counting) entry_read(d);
	return __real_readdir(d);
}
WRAP(ssize_t, read, (int fd, void *b, size_t n), (fd, b, n), OP_READ)
WRAP(size_t, fread, (void *b, size_t s, size_t n, FILE *f), (b, s, n, f), OP_READ)
WRAP(ssize_t, write, (int fd, const void *b, size_t n), (fd, b, n), OP_WRITE)
WRAP(size_t, fwrite, (const void *b, size_t s, size_t n, FILE *f), (b, s, n, f), OP_WRITE)
WRAP(int, close, (int fd), (fd), OP_CLOSE)
WRAP(int, fclose, (FILE *f), (f), OP_CLOSE)
WRAP(int, rename, (const char *a, const char *b), (a, b), OP_RENAME)
WRAP(int, renameat2, (int fa, const char *a, int fb, const char *b, unsigned fl), (fa, a, fb, b, fl), OP_RENAME)
int __wrap_mkdir(const char *p, mode_t m) { note(OP_MKDIR); return test_sd_mkdir(p, m); }
WRAP(int, unlink, (const char *p), (p), OP_DELETE)
WRAP(int, remove, (const char *p), (p), OP_DELETE)
WRAP(int, rmdir, (const char *p), (p), OP_DELETE)
WRAP(int, fsync, (int fd), (fd), OP_SYNC)

int gba_legacy_choose(const char *game, const char *other, bool damaged) { (void)game; (void)other; (void)damaged; return 1; }
int gba_legacy_library(const char *path, unsigned row, gba_legacy_game *game) { (void)path; (void)row; (void)game; return 0; }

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
	FILE *f = __real_fopen(path, "wb");
	assert(f && __real_fwrite(data, 1, n, f) == n && !__real_fclose(f));
}

static void write_rom(const char *path, unsigned id)
{
	make_parents(path);
	int fd = __real_open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	assert(fd >= 0 && !ftruncate(fd, ROM_SIZE));
	unsigned char hdr[192];
	memcpy(hdr, gba_header, sizeof hdr);
	char code[5];
	snprintf(code, sizeof code, "S%03u", id);
	memcpy(hdr + 0xac, code, 4);
	unsigned sum = 0;
	for (unsigned i = 0xa0; i <= 0xbc; i++) sum += hdr[i];
	hdr[0xbd] = (unsigned char)(-sum - 0x19);
	assert(pwrite(fd, hdr, sizeof hdr, 0) == (ssize_t)sizeof hdr);
	uint32_t tag = id + 1u;
	for (unsigned w = 0; w < 5; w++)
		assert(pwrite(fd, &tag, sizeof tag, (off_t)((uint64_t)(ROM_SIZE - 4096) * w / 4) + 256) == (ssize_t)sizeof tag);
	assert(!__real_close(fd));
}

/* The function a site is charged to: the first frame in the mover, the families, the owner routes or the adapter. */
static const char *const charged_files[] = {"bb_move.c", "bb_move_seed.c", "bb_move_tx.c", "bb_families.c", "bb_progress_owner.c",
	"bb_gen.c", "bb_gen_file.c", "bb_gen_io.c", "bb_postcard_scan.c", "gba_saveid.c", "gba_saveid_folders.inc",
	"gba_legacy.c", "gba_folder_proof.c", "gba_save_scan.c", "gba_cart.c", "bb_paths.c"};

typedef struct { char fn[96]; unsigned op, count; } tally;

static void report(void)
{
	char exe[512];
	ssize_t len = readlink("/proc/self/exe", exe, sizeof exe - 1);
	assert(len > 0);
	exe[len] = 0;
	extern char __executable_start;
	uintptr_t base = (uintptr_t)&__executable_start;
	static tally t[MAX_SITES];
	unsigned nt = 0, total[OPS] = {0}, all = 0;
	for (unsigned i = 0; i < nsites; i++) {
		char cmd[4096];
		int at = snprintf(cmd, sizeof cmd, "addr2line -f -e '%s'", exe);
		for (int f = 0; f < sites[i].n; f++)
			at += snprintf(cmd + at, sizeof cmd - (size_t)at, " %#lx", (unsigned long)((uintptr_t)sites[i].pc[f] - base - 1));
		FILE *p = popen(cmd, "r");
		char fn[256], file[512], chosen[96] = "(outside the mover)";
		unsigned levels = getenv("MOVE_SITES_CALLERS") ? 2 : 1, found = 0;
		while (p && found < levels && fgets(fn, sizeof fn, p) && fgets(file, sizeof file, p)) {
			fn[strcspn(fn, "\n")] = 0;
			bool hit = false;
			for (unsigned c = 0; c < sizeof charged_files / sizeof *charged_files && !hit; c++)
				hit = strstr(file, charged_files[c]) != NULL;
			if (!hit) continue;
			if (!found++) snprintf(chosen, sizeof chosen, "%.95s", fn);
			else snprintf(chosen + strlen(chosen), sizeof chosen - strlen(chosen), " <- %.40s", fn);
		}
		if (p) pclose(p);
		unsigned k = 0;
		while (k < nt && (t[k].op != sites[i].op || strcmp(t[k].fn, chosen))) k++;
		if (k == nt) { t[nt] = (tally){.op = sites[i].op}; snprintf(t[nt].fn, sizeof t[nt].fn, "%s", chosen); nt++; }
		t[k].count += sites[i].count;
		total[sites[i].op] += sites[i].count;
		all += sites[i].count;
	}
	for (unsigned a = 0; a < nt; a++)
		for (unsigned b = a + 1; b < nt; b++)
			if (t[b].count > t[a].count) { tally x = t[a]; t[a] = t[b]; t[b] = x; }
	/* The 3DS reads a folder in batches (32 entries a request): its requests, entries counted that way. */
	unsigned batched = 0;
	for (unsigned i = 0; i < MAX_DIRS && dirs[i].path[0]; i++)
		batched += dirs[i].entries / 32;   /* the listing itself is already one request (OP_LIST) */
	printf("MOVE-SITES card requests (3DS-shaped: listings read 32 entries a request) %u\n", all - total[OP_ENTRY] + batched);
	printf("MOVE-SITES total %u:", all);
	for (unsigned o = 0; o < OPS; o++) printf(" %s=%u", op_name[o], total[o]);
	printf("\n");
	for (unsigned a = 0; a < nt && a < 80; a++) printf("MOVE-SITES %6u %-6s %s\n", t[a].count, op_name[t[a].op], t[a].fn);
	if (getenv("MOVE_SITES_PATHS"))
		for (unsigned i = 0; i < MAX_DIRS && dirs[i].path[0]; i++)
			printf("MOVE-SITES folder %3u lists %5u entries %s\n", dirs[i].lists, dirs[i].entries, dirs[i].path);
	const char *budget = getenv("MOVE_SITES_BUDGET");
	if (budget && all > (unsigned)atoi(budget)) { printf("MOVE-SITES over budget %s\n", budget); exit(1); }
}

static bool plan_one(unsigned i, char *title, size_t cap, unsigned *planned, unsigned *receipted, void *ctx)
{
	const char *const *paths = ctx;
	if (!i) {
		unsigned dp = 0, dr = 0, sp = 0, sr = 0;
		if (!bbp_families_plan(&dp, &dr, &sp, &sr)) return false;
		snprintf(title, cap, "Settings");
		*planned = dp + sp;
		*receipted = dr + sr;
		return true;
	}
	bb_move_plan p = {0};
	if (!gba_saveid_plan_path(paths[i - 1], &p)) return false;
	snprintf(title, cap, "Game %u", i);
	*planned = p.files;
	*receipted = p.receipted - p.pending;
	return true;
}

static bbm_one move_one(unsigned i, void *ctx)
{
	const char *const *paths = ctx;
	if (!i) return bbp_families_move(NULL, NULL) ? BBM_ONE_DEFERRED : BBM_ONE_MOVED;
	int r = gba_saveid_move_path(paths[i - 1]);
	return r == 0 ? BBM_ONE_MOVED : r == 2 ? BBM_ONE_DEFERRED : BBM_ONE_FAILED;
}

int main(void)
{
	FILE *hf = __real_fopen("header", "rb");
	assert(hf && __real_fread(gba_header, 1, sizeof gba_header, hf) == sizeof gba_header && !__real_fclose(hf));
	assert(!__real_mkdir("card", 0700) && !chdir("card"));
	static const char *const paths[] = {"sdmc:/roms/GBA/Aster.gba", "sdmc:/roms/GBA/Zinc.gba"};
	static unsigned char battery[131072], filler[4096];
	memset(battery, 0x5a, sizeof battery);
	put("sdmc:/3ds/BreadBox/config.ini", "settings_format=3\nwelcome=1\nseen_version=0.9.5\n", 46);
	put("sdmc:/3ds/BreadBox/config/gba.ini", "show_fps=0\n", 11);
	put("sdmc:/3ds/BreadBox/config/gb.ini", "show_fps=0\n", 11);
	for (unsigned g = 0; g < 2; g++) {
		write_rom(paths[g], g);
		char key[GBA_ID_LEN], file[300], claim[64];
		assert(gba_saveid_open(paths[g], key));
		gba_saveid_close();
		bbp_game game = {.system = GBA_SYSTEM_ID, .key = key};
		bbp_path(file, sizeof file, BBP_BATTERY, &game, 0, NULL);
		put(file, battery, sizeof battery);
		bbp_path(file, sizeof file, BBP_IDENTITY, &game, 0, ".id");
		int n = snprintf(claim, sizeof claim, "path=%s\n", paths[g]);
		put(file, claim, (size_t)n);
		if (!g) {
			bbp_path(file, sizeof file, BBP_CHEATS, &game, 0, ".cht");
			put(file, "cheats = 1\n", 11);
		}
	}
	for (unsigned i = 0, made = 4; made < 438; i++) {   /* other games' 0.9.5 files beside them, as on a real card */
		char file[300];
		snprintf(file, sizeof file, "sdmc:/3ds/BreadBox/saves/gba/gb3-LEGACY%06uAAAA.sav", i);
		memset(filler, (int)i, sizeof filler);
		put(file, filler, sizeof filler);
		made++;
		if (i % 2 == 0 && made < 438) { snprintf(file, sizeof file, "sdmc:/3ds/BreadBox/saves/gba/gb3-LEGACY%06uAAAA.id", i); put(file, "x\n", 2); made++; }
		if (i % 3 == 0 && made < 438) { snprintf(file, sizeof file, "sdmc:/3ds/BreadBox/saves/gba/gb3-LEGACY%06uAAAA.rtc", i); put(file, filler, 16); made++; }
	}
	bbp_families_start();
	bbm_progress_store store;
	bbm_progress_init(&store);
	bbm_plan_batch batch = {.count = 3, .plan = plan_one, .move = move_one, .context = (void *)paths};
	counting = true;
	gba_saveid_plan_scope(true);
	bbm_totals t = bbm_move_all_planned(&store, &batch);
	gba_saveid_plan_scope(false);
	counting = false;
	printf("MOVE-SITES moved=%u nothing=%u deferred=%u failed=%u plan_failed=%u\n", t.moved, t.nothing, t.deferred,
		t.failed, t.plan_failed);
	report();
	assert(t.moved == 3 && !t.failed && !t.deferred && !t.plan_failed);
	return 0;
}
