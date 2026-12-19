/* Host test of Setup's save move job (app/services/setup_save_move.c) with a system whose games are its library's own
 * rows (PlayStation): its games are planned only once that list is final, the other systems do not wait, the save row
 * waits meanwhile, and a list that never becomes final ends the job for the others with that system still owed (no
 * Setup receipt: the next start plans it; its launch route moves each game meanwhile). Plan and copy read the rows and
 * copied once at the start (which discs make a game is the membership resolver's answer). Cases: final early, final late, restart, never final. The rest is stubs. */
#define _GNU_SOURCE
#define TEST_TMPDIR_RMTREE
#include "bb_setup.h"
#include "bb_index.h"
#include "bb_move.h"
#include "bb_paths.h"
#include "bb_registry.h"
#include "bb_save.h"
#include "bb_writers.h"
#include "safefile.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "../common/test_tmpdir.h"

static time_t now = 1000;
time_t __wrap_time(time_t *t) { if (t) *t = now; return now; }
void log_printf(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); }

/* the systems: a cartridge system read from the index, and PlayStation from its library rows */
static bool ps1_final;
static unsigned ps1_planned, gba_planned, ps1_moved, gba_moved, stale_reads;
static bool lib_final(void) { return ps1_final; }
static bool ps1_catalog(int row, bb_catalog_item *out)
{
	stale_reads += !ps1_final;   /* a row read while the list is not final */
	snprintf(out->path, sizeof out->path, "sdmc:/roms/ps1-%d.cue", row);
	snprintf(out->title, sizeof out->title, "PS1 game %d", row);
	return true;
}
static int ps1_count(void) { return 2; }
static bool ps1_plan(const char *path, bb_move_plan *out)
{
	assert(strstr(path, "ps1-"));
	memset(out, 0, sizeof *out); out->files = 3; ps1_planned++; return true;
}
static int ps1_move(const char *path) { assert(strstr(path, "ps1-")); ps1_moved++; return 0; }
static bool gba_plan(const char *path, bb_move_plan *out) { (void)path; memset(out, 0, sizeof *out); out->retained = !gba_planned; out->files = !out->retained; gba_planned++; return true; }
static bool save_fixture;
static int gba_move(const char *path)
{
	(void)path;
	if (save_fixture && !gba_moved && access("game.sav", F_OK)) {
		FILE *f = fopen("game.sav", "wb");
		assert(f && fputs("progress", f) >= 0 && !fclose(f));
	}
	gba_moved++;
	return 0;
}
static const bb_shell_ops ps1_shell = {.catalog = ps1_catalog, .count = ps1_count, .library_final = lib_final,
	.plan_path = ps1_plan, .move_path = ps1_move, .setup_library_rows = true};
static const bb_shell_ops gba_shell = {.plan_path = gba_plan, .move_path = gba_move};
static const bb_system_t gba = {.shell = &gba_shell, .id = "gba", .name = "Game Boy Advance"};
/* no spine_art: as in a build without spine logos, the shell's own flag says its rows are library rows */
static const bb_system_t ps1 = {.shell = &ps1_shell, .id = "ps1", .name = "PlayStation"};
const bb_system_t *const bb_systems[] = {&gba, &ps1};
const unsigned bb_system_count = 2;

/* the index: complete, two games each; jobs run at once */
bb_index_status_t bb_index_status(void) { return BB_INDEX_COMPLETE; }
int bb_index_count(const bb_system_t *system) { (void)system; return 2; }
bool bb_index_get(const bb_system_t *system, int index, char *path, size_t cap, bb_entry *entry)
{
	(void)system; memset(entry, 0, sizeof *entry);
	snprintf(path, cap, "sdmc:/roms/gba-%d.gba", index);
	return true;
}
bool bb_index_cancelled(void) { return false; }
bool bb_index_move_checkpoint(void) { return false; }   /* no queued jobs between games here */
bool bb_index_background_start(void) { return true; }
/* a queued job runs at the next tick, after the UI has read the save row once (it sees the job running) */
static void (*queued)(void *);
static void *queued_arg;
bool bb_index_defer_visible(void (*fn)(void *), void *arg) { queued = fn; queued_arg = arg; return true; }
bool bb_later_idle(void) { return true; }
bool bb_save_final_failed(void) { return false; }
bool bb_writer_begin(void) { return true; }
void bb_writer_end(void) {}
bool bbp_families_plan(unsigned *a, unsigned *b, unsigned *c, unsigned *d) { *a = *b = *c = *d = 0; return true; }
unsigned bbp_families_move(void (*progress)(unsigned, unsigned, void *), void *context) { (void)progress; (void)context; return 0; }
bool bbp_route_menu_held(bool clear) { (void)clear; return false; }   /* no menu holds saves here */
void bbm_batch_cache_forget(void) {}
void bbp_route_batch_generation(unsigned generation) { (void)generation; }

static bool fail_begin, fail_finish;
FILE *safe_begin(const char *path) { if (fail_begin) return NULL; char tmp[600]; snprintf(tmp, sizeof tmp, "%s.tmp", path); return fopen(tmp, "wb"); }
bool safe_finish(FILE *f, const char *path, bool ok)
{
	char tmp[600];
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	ok = !fclose(f) && ok;
	return ok && !fail_finish && !rename(tmp, path);
}

/* the batch: plan every item, then move each (bb_move_tx.c's order) */
void bbm_progress_init(bbm_progress_store *store) { memset(store, 0, sizeof *store); }
bool bbm_progress_read(const bbm_progress_store *store, bbm_progress *out) { *out = store->shadow; return true; }
bbm_totals bbm_move_all_planned(bbm_progress_store *store, const bbm_plan_batch *batch)
{
	bbm_totals t = {0};
	unsigned total = 0;
	for (unsigned i = 0; i < batch->count; i++) {
		char title[64];
		unsigned planned = 0, receipted = 0;
		if (!batch->plan(i, title, sizeof title, &planned, &receipted, batch->context)) t.plan_failed++;
		total += planned;
	}
	for (unsigned i = 0; i < batch->count; i++) batch->move(i, batch->context);
	store->shadow = (bbm_progress){.phase = BBM_PHASE_DONE, .files_done = total, .files_total = total};
	return t;
}

static bool receipt(void) { return !access(BBP_SETUP_MOVE_RECEIPT, F_OK); }
static bool restart_during_job;   /* the list starts over (a fresh import) while the job runs */
static bb_work_state tick(void)
{
	bb_setup_saves_start();
	bb_setup_save_progress p;
	if (queued && restart_during_job) ps1_final = false;
	bb_setup_read_saves(&p);
	if (queued) {
		void (*fn)(void *) = queued;
		queued = NULL;
		fn(queued_arg);
	}
	bb_setup_read_saves(&p);
	return p.state;
}

int main(void)
{
	char dir[4096];
	assert(test_mkdtemp(dir, sizeof dir, "setup-library") && !chdir(dir));
	char root[600];
	snprintf(root, sizeof root, "%s", BBP_SETUP_MOVE_RECEIPT);
	for (char *p = strchr(root + 1, '/'); p; p = strchr(p + 1, '/')) { *p = 0; mkdir(root, 0777); *p = '/'; }
	const char *only = getenv("SETUP_CASE");
	if (only && !strncmp(only, "full-", 5)) {
		ps1_final = true;
		save_fixture = true;
		pid_t child = fork();
		assert(child >= 0);
		if (!child) {
			fail_begin = !strcmp(only, "full-begin");
			fail_finish = !fail_begin;
			assert(tick() == BB_WORK_FAILED && gba_moved == 2 && ps1_moved == 2);
			bb_setup_save_progress p;
			bb_setup_read_saves(&p);
			assert(p.state == BB_WORK_FAILED && p.receipt_failed && p.done == p.total && !p.unchecked);
			assert(!receipt() && bb_setup_needs_save_move());
			_exit(0);
		}
		int status;
		assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && !WEXITSTATUS(status));
		/* A fresh process sees the same card. The completed game's bytes survive both runs. */
		for (int i = 0; i < 2; i++) {
			FILE *f = fopen("game.sav", "rb");
			char bytes[9];
			assert(f && fread(bytes, 1, sizeof bytes, f) == 8 && !memcmp(bytes, "progress", 8) && !fclose(f));
			if (!i) assert(bb_setup_needs_save_move() && tick() == BB_WORK_DONE && receipt() && !bb_setup_needs_save_move());
		}
	}
	/* 1. final early: one job, both systems, receipt */
	if (!only || !strcmp(only, "early")) {
		ps1_final = true;
		assert(tick() == BB_WORK_DONE && gba_planned == 2 && ps1_planned == 2 && ps1_moved == 2 && receipt() && !stale_reads);
		bb_setup_save_progress result;
		bb_setup_read_saves(&result);
		assert(result.retained == 1);
		puts("setup-library: list final early: one job moves both systems");
	}
	/* 2. final late: the cartridge system moves at once, PlayStation waits ("Looking for older saves"), then moves */
	if (!strcmp(only ? only : "", "late")) {
		ps1_final = false;
		assert(tick() == BB_WORK_WAITING && gba_moved == 2 && !ps1_planned && !receipt());
		for (unsigned i = 0; i < 20; i++) { now += 5; assert(tick() == BB_WORK_WAITING && !ps1_planned); }
		ps1_final = true;
		assert(tick() == BB_WORK_DONE && ps1_planned == 2 && ps1_moved == 2 && receipt() && !stale_reads);
		puts("setup-library: list final late: Game Boy Advance moves first, PlayStation once its list is final");
	}
	/* 2b. final at the start, then a fresh import starts during the job: no receipt, planned again once final */
	if (!strcmp(only ? only : "", "restart")) {
		ps1_final = true;
		restart_during_job = true;
		/* plan and copy read the copy taken at the start, never the list mid-import; the job is planned again */
		assert(tick() == BB_WORK_WAITING && !receipt() && !stale_reads && ps1_planned == 2 && ps1_moved == 2);
		restart_during_job = false;
		now += 10;
		assert(tick() == BB_WORK_WAITING && !receipt());
		ps1_final = true;
		unsigned before = ps1_moved;
		assert(tick() == BB_WORK_DONE && ps1_moved == before + 2 && receipt() && !stale_reads);
		puts("setup-library: list starts over during the job: no receipt, PlayStation planned again once final");
	}
	/* 3. never final: after the limit the job ends for the others; PlayStation is still owed (no receipt),
	 * so the next start's Setup plans it again */
	if (!strcmp(only ? only : "", "never")) {
		ps1_final = false;
		assert(tick() == BB_WORK_WAITING && gba_moved == 2 && !receipt());
		now += 179;
		assert(tick() == BB_WORK_WAITING && !receipt());
		now += 2;
		assert(tick() == BB_WORK_DONE && !ps1_planned && !ps1_moved && !receipt() && bb_setup_needs_save_move());
		puts("setup-library: list never final: the job ends after the limit with PlayStation owed (no receipt)");
	}
	assert(!chdir("/") && !test_rmtree(dir));
	return 0;
}
