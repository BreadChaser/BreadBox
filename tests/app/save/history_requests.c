/* Regression test: count history metadata syscalls for list, adopt and session bound
 * when backup groups contain thumbnails and Whole / Set aside subdirectories. */
#define _GNU_SOURCE
#include "history.h"
#include "bb_paths.h"
#include "safefile.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../common/test_tmpdir.h"

static struct {
	unsigned stats, thm_stats, kept_stats, marker_stats, dirs, other_dirs, mkdirs;
	unsigned removes, bad_card_removes;
} io;
static bool counting;
static uint32_t fake_bbg_gen;
uint32_t bbg_changes(void) { return fake_bbg_gen; }
static const char *fake_moved_key;
const char *bb_session_progress_folder(const char *key)
{
	return fake_moved_key && key && !strcmp(key, fake_moved_key) ? BB_PROGRESS_ROOT "/Game Boy Advance/Metroid Fusion (USA) [AMTE-KH3QAV42]" : NULL;
}

int __real_stat(const char *, struct stat *);
int __wrap_stat(const char *p, struct stat *st)
{
	if (counting) {
		io.stats++;
		if (strstr(p, ".thm")) io.thm_stats++;
		if (strstr(p, ".kept")) io.kept_stats++;
		if (strstr(p, ".start-over")) io.marker_stats++;
	}
	return __real_stat(p, st);
}

DIR *__real_opendir(const char *);
DIR *__wrap_opendir(const char *p)
{
	if (counting) {
		io.dirs++;
		if (strcmp(p, BBP_PROGRESS_BACKUPS_DIR "/Game")) io.other_dirs++;
	}
	return __real_opendir(p);
}

int __real_mkdir(const char *, mode_t);
int __wrap_mkdir(const char *p, mode_t m)
{
	if (counting) io.mkdirs++;
	return __real_mkdir(p, m);
}

int __real_remove(const char *);
int __wrap_remove(const char *p)
{
	if (counting) {
		io.removes++;
		if (strstr(p, ".srm.thm") || strstr(p, ".srm.time") || strstr(p, ".srm.bak")) io.bad_card_removes++;
	}
	return __real_remove(p);
}

void log_printf(const char *fmt, ...) { (void)fmt; }

static void put(const char *path, size_t n)
{
	FILE *f = fopen(path, "wb");
	assert(f);
	for (size_t i = 0; i < n; i++) assert(fputc((int)(i & 0xff), f) != EOF);
	assert(!fclose(f));
}

int main(void)
{
	char tmp[4096];
	assert(test_mkdtemp(tmp, sizeof tmp, "hist-req") && !chdir(tmp));
	assert(!mkdir(BBP_ROOT, 0700));
	assert(!mkdir(BB_PROGRESS_ROOT, 0700));
	assert(!mkdir(BBP_PROGRESS_BACKUPS_DIR, 0700));
	assert(!mkdir(BBP_PROGRESS_BACKUPS_DIR "/Game", 0700));
	assert(!mkdir(BBP_PROGRESS_BACKUPS_DIR "/Game/Whole", 0700));
	assert(!mkdir(BBP_PROGRESS_BACKUPS_DIR "/Game/Set aside", 0700));
	assert(!mkdir(BBP_PROGRESS_BACKUPS_DIR "/Game/Replaced", 0700));
	assert(!mkdir(BBP_PROGRESS_BACKUPS_DIR "/drawings", 0700));
	assert(!mkdir(BBP_PROGRESS_BACKUPS_DIR "/drawings/Whole", 0700));
	assert(!mkdir(BBP_PROGRESS_BACKUPS_DIR "/settings", 0700));
	assert(!mkdir(BBP_PROGRESS_BACKUPS_DIR "/settings/Whole", 0700));
	for (unsigned i = 1; i <= HIST_RING; i++) {
		char p[128], t[136];
		snprintf(p, sizeof p, BBP_PROGRESS_BACKUPS_DIR "/Game/%08u-timer-%u.sta", i, 1797000000u + i);
		snprintf(t, sizeof t, "%s.thm", p);
		put(p, 64);
		put(t, 16);
	}
	history_set_root(BBP_PROGRESS_BACKUPS_DIR);

	/* 1. history_list resolves all 10 thumbnails from the listing: 0 .thm stats, 0 .start-over stats. */
	hist_entry_t list[16];
	memset(&io, 0, sizeof io);
	counting = true;
	int n = history_list("Game", false, list, 16);
	counting = false;
	assert(n == HIST_RING);
	for (int i = 0; i < n; i++) assert(list[i].thumb && list[i].size == 64);
	assert(io.dirs == 1 && io.thm_stats == 0 && io.marker_stats == 0 && io.stats == HIST_RING);
	printf("history_list: dirs=%u stats=%u thm_stats=%u marker_stats=%u\n",
		io.dirs, io.stats, io.thm_stats, io.marker_stats);

	/* The archive adds a single bounded directory listing. Never enter a
	 * system's archived games or charge their files to the ring. */
	memset(&io, 0, sizeof io);
	counting = true;
	history_session_begin(true, "Game");
	counting = false;
	unsigned base_dirs = io.dirs, base_stats = io.stats;
#define REMOVED BBP_PROGRESS_BACKUPS_DIR "/" BBP_REMOVED_SLOTS_NAME
#define ARCHIVED_GAME REMOVED "/" BBP_SYSTEM_FOLDER_PS1 "/Game"
	assert(!mkdir(REMOVED, 0700));
	assert(!mkdir(REMOVED "/" BBP_SYSTEM_FOLDER_PS1, 0700));
	assert(!mkdir(ARCHIVED_GAME, 0700));
	assert(!mkdir(ARCHIVED_GAME "/1", 0700));
	put(ARCHIVED_GAME "/1/saved.sta", 100001);
	memset(&io, 0, sizeof io);
	counting = true;
	history_session_begin(true, "Game");
	counting = false;
	assert(io.dirs == base_dirs + 1 && io.stats == base_stats + 2);
	printf("With a removed slot: dirs=%u -> %u stats=%u -> %u\n", base_dirs, io.dirs, base_stats, io.stats);

	/* 2. An addition still uses the bounded path with the archive in place. */
	put("src.sta", 64);
	put("src.sta.thm", 16);
	memset(&io, 0, sizeof io);
	counting = true;
	hist_entry_t kept = {0};
	assert(history_adopt("Game", HIST_TIMER, ".sta", "src.sta", "src.sta.thm", 1797000100, &kept));
	counting = false;
	assert(kept.seq == HIST_RING + 1 && kept.thumb && io.other_dirs == 0 && io.mkdirs == 0 && io.marker_stats == 0);
	printf("history_adopt (bounded): dirs=%u other_dirs=%u stats=%u mkdirs=%u\n",
		io.dirs, io.other_dirs, io.stats, io.mkdirs);

	/* 3. Unbounded adopt (session disabled): no mkdir on existing group, no .start-over stat, no scan .thm stats. */
	history_budget_invalidate();
	history_session_begin(false, NULL);
	put("src2.sta", 64);
	put("src2.sta.thm", 16);
	memset(&io, 0, sizeof io);
	counting = true;
	assert(history_adopt("Game", HIST_TIMER, ".sta", "src2.sta", "src2.sta.thm", 1797000200, &kept));
	counting = false;
	assert(kept.seq == HIST_RING + 2 && kept.thumb && io.mkdirs == 0 && io.marker_stats == 0);
	/* Only source/dest thumb stats in adopt/available/archive_present (6), never per-entry scan .thm stats (20+). */
	assert(io.thm_stats <= 6);
	printf("history_adopt (unbounded): dirs=%u stats=%u thm_stats=%u marker_stats=%u mkdirs=%u\n",
		io.dirs, io.stats, io.thm_stats, io.marker_stats, io.mkdirs);

	/* 4. Staged Continue entry without .kept is held; with .kept is released — both resolved without stat(.kept). */
	put(BBP_PROGRESS_BACKUPS_DIR "/Game/A0000099-timer-1797000300.sta", 64);
	memset(&io, 0, sizeof io);
	counting = true;
	n = history_list("Game", false, list, 16);
	counting = false;
	assert(n == HIST_RING + 1 && list[0].seq == 99 && list[0].archive_held && io.kept_stats == 0);
	put(BBP_PROGRESS_BACKUPS_DIR "/Game/A0000099-timer-1797000300.sta.kept", 1);
	memset(&io, 0, sizeof io);
	counting = true;
	n = history_list("Game", false, list, 16);
	counting = false;
	assert(n == HIST_RING + 1 && list[0].seq == 99 && !list[0].archive_held && io.kept_stats == 0);

	/* 5. history_card_start in a group that has state .thm sidecars: dropping an old card backup
	 * skips .thm/.time removal and brand-new card publish skips remove(.bak). */
	assert(!mkdir(BBP_PROGRESS_BACKUPS_DIR "/CardGroup", 0700));
	put(BBP_PROGRESS_BACKUPS_DIR "/CardGroup/00000001-timer-1797000100.sta", 64);
	put(BBP_PROGRESS_BACKUPS_DIR "/CardGroup/00000001-timer-1797000100.sta.thm", 16);
	put(BBP_PROGRESS_BACKUPS_DIR "/CardGroup/00000002-session-1797000400.srm", 128);
	unsigned char card[128];
	memset(card, 0x5a, sizeof card);
	memset(&io, 0, sizeof io);
	counting = true;
	history_card_start("CardGroup", ".srm", card, sizeof card);
	counting = false;
	assert(io.removes == 1 && io.bad_card_removes == 0);
	printf("history_card_start: removes=%u bad_card_removes=%u\n", io.removes, io.bad_card_removes);

	/* 6. Cross-session budget bound (D1): survives history_session_end() across Quit and
	 * across a second game, keeps history_card_start single-scan, and invalidates on every
	 * external/root/gen/take/start-over/budget-overflow path. */
	assert(!mkdir(BBP_PROGRESS_BACKUPS_DIR "/Game2", 0700));
	history_budget_invalidate();
	history_session_begin(false, NULL);
	put("d1_p1.sta", 64);
	memset(&io, 0, sizeof io); counting = true;
	assert(history_adopt("Game", HIST_TIMER, ".sta", "d1_p1.sta", NULL, 1797000500, &kept));
	counting = false;
	assert(io.other_dirs > 0);   /* first Pause scans once and populates the bound */

	/* Quit ends the session; post-exit adopt reuses the bound with 0 other_dirs. */
	history_session_begin(false, NULL);
	put("d1_quit.sta", 64);
	memset(&io, 0, sizeof io); counting = true;
	assert(history_adopt("Game", HIST_EXIT, ".sta", "d1_quit.sta", NULL, 1797000510, &kept));
	counting = false;
	assert(io.other_dirs == 0);

	/* Second game starts (history_session_end) and pauses: still 0 other_dirs. */
	history_session_begin(false, "Game2");
	put("d1_g2.sta", 64);
	memset(&io, 0, sizeof io); counting = true;
	assert(history_adopt("Game2", HIST_TIMER, ".sta", "d1_g2.sta", NULL, 1797000520, &kept));
	counting = false;
	/* Game2's own dir counts in other_dirs (which tracks != Game); check dirs == 2 (next_archive_sequence + trim, no root scan). */
	assert(io.dirs == 2);

	/* history_card_start stays single-scan while bound is valid (does not bounce to ordinary:). */
	memset(&io, 0, sizeof io); counting = true;
	history_card_start("CardGroup", ".srm", card, sizeof card);
	counting = false;
	assert(io.dirs == 1);

	/* Invalidation (a): bbg_changes() bump (Save Slots / import / move / whole-backup restore). */
	fake_bbg_gen++;
	put("d1_inv_gen.sta", 64);
	memset(&io, 0, sizeof io); counting = true;
	assert(history_adopt("Game", HIST_TIMER, ".sta", "d1_inv_gen.sta", NULL, 1797000530, &kept));
	counting = false;
	assert(io.other_dirs > 0);

	/* Invalidation (b): history_take() (Earlier saves restore). */
	assert(history_take(&kept, "d1_taken.sta"));
	put("d1_inv_take.sta", 64);
	memset(&io, 0, sizeof io); counting = true;
	assert(history_adopt("Game", HIST_TIMER, ".sta", "d1_inv_take.sta", NULL, 1797000540, &kept));
	counting = false;
	assert(io.other_dirs > 0);

	/* Invalidation (c): history_adopt_copies() (Start over). */
	put("d1_so.sta", 64);
	hist_copy copies[3] = {
		{ "d1_so_absent_bak", NULL, HIST_START, 1797000545 },
		{ "d1_so_absent_tmp", NULL, HIST_START, 1797000546 },
		{ "d1_so.sta", NULL, HIST_START, 1797000547 },
	};
	assert(history_adopt_copies("Game", ".sta", copies, 3, NULL));
	put("d1_inv_so.sta", 64);
	memset(&io, 0, sizeof io); counting = true;
	assert(history_adopt("Game", HIST_TIMER, ".sta", "d1_inv_so.sta", NULL, 1797000550, &kept));
	counting = false;
	assert(io.other_dirs > 0);

	/* Invalidation (d): explicit history_budget_invalidate(). */
	history_budget_invalidate();
	put("d1_inv_exp.sta", 64);
	memset(&io, 0, sizeof io); counting = true;
	assert(history_adopt("Game", HIST_TIMER, ".sta", "d1_inv_exp.sta", NULL, 1797000560, &kept));
	counting = false;
	assert(io.other_dirs > 0);

	/* Invalidation (e): different backup root (legacy vs Saves/Backups). */
	assert(!mkdir("legacy_backups", 0700));
	assert(!mkdir("legacy_backups/LegGame", 0700));
	history_set_root("legacy_backups");
	put("d1_root_a.sta", 64);
	assert(history_adopt(BBP_PROGRESS_BACKUPS_DIR "/Game", HIST_TIMER, ".sta", "d1_root_a.sta", NULL, 1797000570, &kept));
	/* Bound now belongs to BBP_PROGRESS_BACKUPS_DIR; adopting into legacy root must scan legacy_backups. */
	put("d1_root_b.sta", 64);
	memset(&io, 0, sizeof io); counting = true;
	assert(history_adopt("LegGame", HIST_TIMER, ".sta", "d1_root_b.sta", NULL, 1797000580, &kept));
	counting = false;
	assert(io.dirs >= 3);   /* next_archive_sequence + trim + enforce_budget root scan */

	/* Invalidation (f): budget overflow (> HIST_BUDGET=100000). */
	history_set_root(BBP_PROGRESS_BACKUPS_DIR);
	put("d1_warm.sta", 64);
	assert(history_adopt("Game", HIST_TIMER, ".sta", "d1_warm.sta", NULL, 1797000590, &kept));
	put("d1_huge.sta", 100001);
	memset(&io, 0, sizeof io); counting = true;
	assert(history_adopt("Game", HIST_TIMER, ".sta", "d1_huge.sta", NULL, 1797000600, &kept));
	counting = false;
	assert(io.other_dirs > 0);
	printf("history_session_end bound & invalidations: PASS\n");

#if BB_PROGRESS_PATHS
	/* 7. Moved-session launch guard: history_session_begin(true, raw_key) on a game whose
	 * active session routes to a progress folder must not walk the legacy backups root or
	 * clobber the cross-session Saves/Backups budget bound. Unmoved keys still scan normally. */
	history_set_root("legacy_backups");
	history_budget_invalidate();
	put("d1_moved_warm.sta", 64);
	assert(history_adopt(BBP_PROGRESS_BACKUPS_DIR "/Game", HIST_TIMER, ".sta", "d1_moved_warm.sta", NULL, 1797000601, &kept));
	fake_moved_key = "gb3-KH3QAV4278MX351DXTK";
	memset(&io, 0, sizeof io); counting = true;
	history_session_begin(true, "gb3-KH3QAV4278MX351DXTK");
	counting = false;
	assert(io.dirs == 0);
	put("d1_moved_after.sta", 64);
	memset(&io, 0, sizeof io); counting = true;
	assert(history_adopt(BBP_PROGRESS_BACKUPS_DIR "/Game", HIST_TIMER, ".sta", "d1_moved_after.sta", NULL, 1797000602, &kept));
	counting = false;
	assert(io.other_dirs == 0);
	fake_moved_key = NULL;
	memset(&io, 0, sizeof io); counting = true;
	history_session_begin(true, "LegGame");
	counting = false;
	assert(io.dirs > 0);
	history_set_root(BBP_PROGRESS_BACKUPS_DIR);
	printf("history_session_begin moved-folder guard: PASS\n");
#endif

	/* The active slot and a sibling slot both count. Undo and the
	 * twelve board files are outside this budget. */
#define MACHINE BB_PROGRESS_ROOT "/" BBP_SYSTEM_FOLDER_PS1
#define GAME MACHINE "/Atlas"
	assert(!mkdir(MACHINE,0700) && !mkdir(GAME,0700));
	assert(!mkdir(GAME "/Slot 1",0700) && !mkdir(GAME "/Slot 2",0700));
	put(GAME "/Slot 1/Quick.state",10000);
	put(GAME "/Slot 2/Quick.state",10000);
	put(GAME "/Slot 1/Undo.state",50000);
	put(GAME "/Slot 2/Postcard 1.state",50000);
	history_budget_invalidate();
	hist_entry_t first;
	put("first.sta",40000);
	assert(history_adopt("Q",HIST_TIMER,".sta","first.sta",NULL,1797000610,&first));
	put("next.sta",40000);
	assert(history_adopt("Q",HIST_TIMER,".sta","next.sta",NULL,1797000620,&kept));
	assert(!access(first.path,F_OK));
	put("extra.sta",1);
	assert(history_adopt("Q",HIST_TIMER,".sta","extra.sta",NULL,1797000630,NULL));
	assert(access(first.path,F_OK) && !access(kept.path,F_OK));
	assert(!access(GAME "/Slot 1/Quick.state",F_OK) && !access(GAME "/Slot 2/Quick.state",F_OK));

	puts("history_requests: PASS");
	return 0;
}
