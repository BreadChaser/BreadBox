// Host test for history.c, the save backups (run.sh: ASan/UBSan, small
// HIST_BUDGET, a fake clock: on the 3DS file times can't be read, so an
// entry's time is in its name): entries are only ever renamed in or written crash-safe, the
// ring keeps a game's newest HIST_RING, card copies their own counts (one
// session, one per day for HIST_CARD_DAYS days, pins), the budget drops
// long-unplayed games' older entries first and never the newest, thumbnails
// travel with their state, and nothing but entries is listed.
#define _GNU_SOURCE
#include "history.h"
#include "history_budget.h"
#include "bb_paths.h"
#include "fs_path.h"
#include "safefile.h"
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>
#include "../../common/test_tmpdir.h"

extern bool mod_history_quick(const bb_budget_io *io, bool folders, unsigned long long *bytes);

static unsigned eq_posix_stats;
static int eq_err(void) { return errno; }
static DIR *eq_open(const char *p) { return opendir(p); }
static struct dirent *eq_next(DIR *d, const char *p) { (void)p; errno = 0; return readdir(d); }
static int eq_close(DIR *d, const char *p) { (void)p; return closedir(d); }
static int eq_stat(const char *p, struct stat *st) { eq_posix_stats++; return stat(p, st); }
static int eq_list(const char *p, bb_budget_entry visit, void *vctx)
{
	DIR *d = opendir(p);
	if (!d) return errno == ENOENT ? 0 : -1;
	char child[SAFE_PATH_CAP];
	struct dirent *de;
	bool ok = true;
	while ((de = readdir(d))) {
		struct stat st;
		if (!fs_path_join(child, sizeof(child), p, de->d_name) || stat(child, &st)) { ok = false; break; }
		if (!visit(de->d_name, S_ISDIR(st.st_mode), S_ISREG(st.st_mode) ? (unsigned long long)st.st_size : 0ULL, vctx)) {
			ok = false; break;
		}
	}
	return !closedir(d) && ok ? 1 : -1;
}

static int failures, checks;
static char ctx[120];
#define CHECK(c) do { checks++; if (!(c)) { failures++; fprintf(stderr, "%s:%d: %s (%s)\n", __FILE__, __LINE__, #c, ctx); } } while (0)
void log_printf(const char *fmt, ...) { (void)fmt; }
size_t safe_test_fwrite(const void *p, size_t size, size_t n, FILE *f) { return fwrite(p, size, n, f); }
size_t safe_test_fread(void *p, size_t size, size_t n, FILE *f) { return fread(p, size, n, f); }
int safe_test_fclose(FILE *f) { return fclose(f); }
int safe_test_rename(const char *from, const char *to) { return access(to, F_OK) == 0 ? -1 : rename(from, to); }

static void put(const char *path, int seed, size_t n)
{
	FILE *f = fopen(path, "wb");
	for (size_t i = 0; i < n; i++) fputc((int)(i * seed + seed) & 0xff, f);
	fclose(f);
}
static int seed_of(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f) return -1;
	int c = fgetc(f);
	fclose(f);
	return c;
}
static bool exists(const char *p) { return access(p, F_OK) == 0; }
static int count(const char *group, bool cards, int kind)
{
	hist_entry_t e[64];
	int n = history_list(group, cards, e, 64), k = 0;
	for (int i = 0; i < n; i++) k += kind < 0 || (int)e[i].kind == kind;
	return k;
}
static long ring_total(void)
{
	long t = 0;
	DIR *d = opendir("h");
	struct dirent *de;
	while (d && (de = readdir(d))) {
		if (de->d_name[0] == '.') continue;
		hist_entry_t e[64];
		int n = history_list(de->d_name, false, e, 64);
		for (int i = 0; i < n; i++) t += e[i].size;
	}
	if (d) closedir(d);
	return t;
}

int main(void)
{
	char dir[4096];
	if (!test_mkdtemp(dir, sizeof(dir), "psx3d-history") || chdir(dir)) return 2;
	history_set_root("h");
	hist_entry_t e[64], got;

	const time_t T = 1792000000;   // the fake clock
	history_fake_now = T;
	snprintf(ctx, sizeof(ctx), "adopt");
	put("Game.st3", 3, 1000);
	put("Game.st3.thm", 4, 100);
	CHECK(history_adopt("Game", HIST_SAVE, ".st3", "Game.st3", "Game.st3.thm", T - 50, &got));
	CHECK(!exists("Game.st3") && !exists("Game.st3.thm") && got.size == 1000 && got.when == T - 50);
	CHECK(!strcmp(got.path, "h/Game/00000001-save-1791999950.st3"));
	CHECK(history_list("Game", false, e, 64) == 1 && e[0].seq == 1 && e[0].kind == HIST_SAVE && !strcmp(e[0].ext, ".st3"));
	CHECK(e[0].thumb && e[0].size == 1000 && seed_of(e[0].path) == 3 && e[0].when == T - 50);
	CHECK(!history_adopt("Game", HIST_SAVE, ".st3", "missing", NULL, 0, NULL));
	CHECK(!history_adopt("../x", HIST_SAVE, ".st3", "Game.st3", NULL, 0, NULL) && !history_add("", HIST_TIMER, ".sta", "a", 1));

    history_session_begin(true,"Game");
    // taking an entry back (Undo delete / save): a rename, thumbnail too
	snprintf(ctx, sizeof(ctx), "take");
	CHECK(history_take(&got, "Game.st3") && seed_of("Game.st3") == 3 && seed_of("Game.st3.thm") == 4);
	CHECK(count("Game", false, -1) == 0);
	put("Game.st3", 9, 10);
	CHECK(history_adopt("Game", HIST_DELETE, ".st3", "Game.st3", "Game.st3.thm", 0, &got) && got.when == T);
	put("Game.st3", 8, 10);
	CHECK(!history_take(&got, "Game.st3") && exists(got.path));   // never over a file (FAT)

    history_session_begin(true,"Game");
    // the ring: ten safety points plus four automatic ones, the oldest dropped with
	// its thumbnail; card copies counted apart
	snprintf(ctx, sizeof(ctx), "ring");
	for (int i = 0; i < HIST_RING + 5; i++) {
		put("x", 10 + i, 500);
		put("x.thm", 1, 10);
		CHECK(history_adopt("Game", (hist_kind_t)(i % (HIST_RESTORE + 1)), ".sta", "x", "x.thm", 0, NULL));
	}
	CHECK(history_add("Game", HIST_CARD_PIN, ".srm", "card", 4));
	int n = history_list("Game", false, e, 64);
	CHECK(n == HIST_RING + 4 && seed_of(e[0].path) == 10 + HIST_RING + 4 && count("Game", true, -1) == 1);
	for (int i = 1; i < n; i++) CHECK(e[i - 1].seq > e[i].seq);
	{
		DIR *d = opendir("h/Game");
		struct dirent *de;
		int thm = 0;
		while ((de = readdir(d))) thm += strstr(de->d_name, ".thm") != NULL;
		closedir(d);
		CHECK(thm == HIST_RING + 4);
	}

	// strangers in the folder are never listed or counted
	snprintf(ctx, sizeof(ctx), "parse");
	const char *odd[] = { "h/Game/00000099-save-5.st1.tmp", "h/Game/99-save-5.st1", "h/Game/00000099-sav-5.st1",
		"h/Game/00000099-pin-5", "h/Game/readme.txt", "h/Game/00000099xsave-5.st1", "h/Game/00000099-save-5.",
		"h/Game/00000099-save.st1", "h/Game/00000099-save-.st1", "h/Game/00000099-save-5x.st1" };
	for (size_t i = 0; i < sizeof(odd) / sizeof(odd[0]); i++) put(odd[i], 1, 1);
	CHECK(history_list("Game", false, e, 64) == HIST_RING + 4 && count("Game", true, -1) == 1);

	// card copies: one session copy, one day copy per day (HIST_CARD_DAYS)
	snprintf(ctx, sizeof(ctx), "cards");
	for (int i = 0; i < 3; i++) CHECK(history_add("Card", HIST_CARD_SESSION, ".mcd", "abcd", 4));
	CHECK(count("Card", true, HIST_CARD_SESSION) == 1);
	CHECK(history_add("Card", HIST_CARD_DAY, ".mcd", "d0", 2) && history_add("Card", HIST_CARD_DAY, ".mcd", "d1", 2));
	CHECK(count("Card", true, HIST_CARD_DAY) == 1);   // the same day: the first one stays
	history_list("Card", true, e, 64);
	for (int k = 0; k < 4; k++) if (e[k].kind == HIST_CARD_DAY) CHECK(seed_of(e[k].path) == 'd' && e[k].size == 2);
	{
		FILE *f = fopen(e[0].kind == HIST_CARD_DAY ? e[0].path : e[1].path, "rb");
		char b[3] = { 0 };
		CHECK(f && fread(b, 1, 2, f) == 2 && !strcmp(b, "d0"));
		if (f) fclose(f);
	}
	for (int i = 1; i <= HIST_CARD_DAYS + 3; i++) {   // one a day
		history_fake_now = T + i * 86400L;
		CHECK(history_add("Card", HIST_CARD_DAY, ".mcd", "dd", 2));
	}
	history_fake_now = T + (HIST_CARD_DAYS + 3) * 86400L;
	CHECK(count("Card", true, HIST_CARD_DAY) == HIST_CARD_DAYS);
	CHECK(history_add("Card", HIST_CARD_DAY, ".srm", "dd", 2) && count("Card", true, HIST_CARD_DAY) == HIST_CARD_DAYS + 1);
	for (int i = 0; i < HIST_CARD_PINS + 4; i++) CHECK(history_add("Card", HIST_CARD_PIN, ".mcd", "p", 1));
	CHECK(count("Card", true, HIST_CARD_PIN) == HIST_CARD_PINS);
	CHECK(count("Card", false, -1) == 0);

	// budget (test: HIST_BUDGET bytes) over all games' ring entries: an
	// unplayed game keeps its newest HIST_IDLE_KEEP first, the newest entry
	// is never dropped, cards never count
	snprintf(ctx, sizeof(ctx), "budget");
	CHECK(ring_total() <= HIST_BUDGET);
	for (int i = 0; i < 6; i++) {   // a game last played 35 days ago
		put("old", 60 + i, 400);
		CHECK(history_adopt("Idle", HIST_EXIT, ".sta", "old", NULL, T - 86400L * (HIST_IDLE_DAYS + 5) + i, NULL));
	}
	long before_game = count("Game", false, -1);
	put("big", 90, HIST_BUDGET - ring_total() + 1);   // exactly one idle copy must go
	CHECK(history_adopt("Third", HIST_LOAD, ".sta", "big", NULL, 0, NULL));
	CHECK(ring_total() <= HIST_BUDGET);
	CHECK(count("Third", false, -1) == 1);
	CHECK(count("Idle", false, -1) == 5 && count("Game", false, -1) == before_game);   // only as much as needed, idle game first
	for (int i = 0; i < 8; i++) {
		put("big", 100 + i, 5000);
		CHECK(history_adopt("Third", HIST_LOAD, ".sta", "big", NULL, 0, NULL));
		CHECK(ring_total() <= HIST_BUDGET || count("Third", false, -1) == 1);
		if (count("Game", false, -1) < before_game) CHECK(count("Idle", false, -1) == 0);   // then the oldest
	}
	history_list("Third", false, e, 64);
	CHECK(seed_of(e[0].path) == 107);   // the newest survives
	CHECK(count("Card", true, HIST_CARD_PIN) == HIST_CARD_PINS);   // cards untouched
	// an entry that is the oldest by time but was just added (an old Continue
	// point renamed in at Start game) is never the one the budget drops
	put("big", 77, 5000);
	CHECK(history_adopt("Fourth", HIST_START, ".sta", "big", NULL, T - 86400L * 400, NULL));
	CHECK(count("Fourth", false, -1) == 1 && ring_total() <= HIST_BUDGET);

	// history_add writes crash-safe: no .tmp left, exact size
	snprintf(ctx, sizeof(ctx), "add");
	char data[300];
	memset(data, 7, sizeof(data));
	CHECK(history_add("Other", HIST_RESTORE, ".sta", data, sizeof(data)));
	CHECK(history_list("Other", false, e, 64) == 1 && e[0].size == 300 && e[0].when == history_fake_now);
	DIR *od = opendir("h/Other");
	struct dirent *ode;
	int tmps = 0;
	while (od && (ode = readdir(od))) tmps += strstr(ode->d_name, ".tmp") != NULL;
	if (od) closedir(od);
	CHECK(tmps == 0);

	// the same ring bound outside a game session (no session cache): trim() keeps the newest HIST_RING
	snprintf(ctx, sizeof(ctx), "ring, no session");
	if (system("rm -rf h")) {}
	history_budget_invalidate();
	history_session_begin(false, "Loose");
	for (int i = 0; i < HIST_RING + 3; i++) {
		put("x", 60 + i, 10);
		CHECK(history_adopt("Loose", HIST_SAVE, ".sta", "x", NULL, 0, NULL));
	}
	CHECK(history_list("Loose", false, e, 64) == HIST_RING && seed_of(e[0].path) == 60 + HIST_RING + 2);

	// a game's first backup inside a session: its group folder does not exist yet; without it every
	// battery write of a first-played game fails and no Continue point is made
	snprintf(ctx, sizeof(ctx), "first backup in a session");
	history_session_begin(true, "Fresh");
	CHECK(history_add_quiet("Fresh", HIST_SAVE, ".sav", "save", 4));
	CHECK(history_add_quiet("Fresh", HIST_SAVE, ".sav", "save", 4));
	CHECK(history_list("Fresh", false, e, 64) == 2);
	history_session_begin(false, NULL);

	// a restore's safety copy joins a full ring and spares the entry it is about to read; the sparing belongs to that one
	// addition (the next addition can rotate the former spare), and the budget keeps a spared file's bytes in its total
	if (system("rm -rf h")) {}
	history_budget_invalidate();
	history_session_begin(false, NULL);
	snprintf(ctx, sizeof(ctx), "spare");
	for (int i = 0; i < HIST_RING; i++) CHECK(history_add("Ring", HIST_SAVE, ".sta", "ring", 4));
	hist_entry_t re[64], kept_one;
	int rn = history_list("Ring", false, re, 64);
	CHECK(rn == HIST_RING);
	hist_entry_t chosen = re[rn - 1];
	put("sx", 5, 4);
	CHECK(history_adopt_sparing("Ring", HIST_RESTORE, ".sta", "sx", NULL, 0, &kept_one, chosen.path));
	CHECK(exists(chosen.path) && history_list("Ring", false, re, 64) == HIST_RING + 1);   // the oldest is still there: eleven
	CHECK(history_add("Ring", HIST_RESTORE, ".sta", "next", 4));   // nothing is spared, but only one entry can go
	CHECK(!exists(chosen.path) && history_list("Ring", false, re, 64) == HIST_RING + 1);
	hist_entry_t b1, b2, b3;
	put("bx", 1, 5000);
	CHECK(history_adopt("Bud", HIST_TIMER, ".sta", "bx", NULL, T - 300, &b1));
	put("bx", 2, 5000);
	CHECK(history_adopt("Bud", HIST_TIMER, ".sta", "bx", NULL, T - 200, &b2));
	put("bx", 3, 5000);
	CHECK(history_adopt_sparing("Bud", HIST_RESTORE, ".sta", "bx", NULL, T - 100, &b3, b1.path));   // over the budget: the oldest is spared
	CHECK(exists(b1.path) && !exists(b2.path) && exists(b3.path) && ring_total() <= HIST_BUDGET);   // the next oldest goes; the spared bytes stay counted
	put("bx", 4, 5000);
	CHECK(history_adopt("Bud", HIST_TIMER, ".sta", "bx", NULL, T - 50, NULL));
	CHECK(!exists(b1.path) && ring_total() <= HIST_BUDGET);   // an ordinary addition spares nothing

	// A newer automatic point makes room before an older safety copy.
	history_set_root("priority");
	CHECK(history_add("Safety", HIST_SAVE, ".st0", data, sizeof(data)));
	history_fake_now = T + 1;
	CHECK(history_add("Automatic", HIST_EXIT, ".sta", data, sizeof(data)));
	put("priority-fill", 6, HIST_BUDGET - sizeof(data));
	CHECK(history_adopt("New", HIST_RESTORE, ".sta", "priority-fill", NULL, 0, NULL));
	CHECK(count("Safety", false, HIST_SAVE) == 1 && count("Automatic", false, HIST_EXIT) == 0);
	history_fake_now = T;

	history_set_root("h");
	// Exercise the transition from a full cached state ring to a mixed folder.
	snprintf(ctx, sizeof(ctx), "battery retention");
	history_session_begin(true, "Mixed");
	for (int i = 0; i < HIST_RING; i++)
		CHECK(history_add("Mixed", HIST_EXIT, ".state10", &i, sizeof i));
	for (int i = 0; i < HIST_RING + 4; i++) {
		if (i == 2) history_session_begin(true, "Mixed");
		CHECK(history_add("Mixed", HIST_SAVE, ".sav", &i, sizeof i));
	}
	CHECK(history_list("Mixed", false, e, 64) == 2 * HIST_RING);
	CHECK(count("Mixed", false, HIST_EXIT) == HIST_RING);
	CHECK(count("Mixed", false, HIST_SAVE) == HIST_RING);
	CHECK(e[HIST_RING - 1].seq == HIST_RING + 5);
	CHECK(history_add("Mixed", HIST_TIMER, ".state10", "timer", 5));
	CHECK(count("Mixed", false, HIST_EXIT) == HIST_RING - 1);
	CHECK(count("Mixed", false, HIST_SAVE) == HIST_RING);
	CHECK(ring_total() <= HIST_BUDGET);

	snprintf(ctx,sizeof(ctx),"protected saves under state pressure");
	for(int cart=0;cart<2;cart++){
		const char *group=cart?"Battery":"Memory";
		const char *ext=cart?".sav":".mcd";
		history_card_start(group,ext,"card",4);
		CHECK(history_add(group,HIST_CARD_PIN,ext,"pin",3));
		for(int i=0;i<18;i++){
			put("x",i+1,5000);
			CHECK(history_adopt(group,HIST_EXIT,cart?".state10":".sta","x",NULL,T+10000000+cart*100+i,NULL));
		}
		int n=history_list(group,false,e,64);
		CHECK(n>=1 && n<=HIST_BUDGET/5000 && seed_of(e[0].path)==18 &&
		      (n==1 || seed_of(e[1].path)==17));
		CHECK(ring_total()<=HIST_BUDGET);
	}
	for(int cart=0;cart<2;cart++){
		const char *group=cart?"Battery":"Memory";
		CHECK(count(group,true,HIST_CARD_SESSION)==1);
		CHECK(count(group,true,HIST_CARD_DAY)==1);
		CHECK(count(group,true,HIST_CARD_PIN)==1);
		CHECK(history_game_saves(group,cart?".sav":".mcd",e,64)==3);
		CHECK(e[0].kind==HIST_CARD_PIN);
	}
	// A live Quick is charged only when ordinary history is next budgeted.
	snprintf(ctx, sizeof(ctx), "Quick files outside the ring");
	CHECK(!system("rm -rf h && mkdir -p states/gba"));
	history_budget_invalidate();
	put("bx", 1, 5000);
	CHECK(history_adopt("Bud", HIST_TIMER, ".sta", "bx", NULL, T - 300, &b1));
	put("states/Game.st12", 2, 1500);
	put("states/gba/Game.state12", 3, 1500);
	put("states/Game.st11", 4, 8000);
	put("states/gba/Game.state12.bak", 5, 8000);
	history_budget_invalidate();
	CHECK(history_list("Bud", false, e, 64) == 1);
	put("bx", 6, 4000);
	CHECK(history_adopt("Bud", HIST_TIMER, ".sta", "bx", NULL, T - 200, &b2));
	CHECK(exists(b1.path) && exists(b2.path));
	put("bx", 7, 1);
	CHECK(history_adopt("Bud", HIST_TIMER, ".sta", "bx", NULL, T - 100, NULL));
	CHECK(!exists(b1.path) && exists(b2.path));
	CHECK(seed_of("states/Game.st12") == 2 && seed_of("states/gba/Game.state12") == 3);
	CHECK(!system("rm -rf states"));

	/* Host equivalence: POSIX walk (list_dir=NULL) vs batched list_dir walk
	 * agree on multi-system, multi-game, multi-slot, empty and missing trees. */
	snprintf(ctx, sizeof(ctx), "Quick walk POSIX vs batched equivalence");
	{
		const bb_budget_io old_io = { .open_dir = eq_open, .next = eq_next, .close_dir = eq_close,
		                              .info = eq_stat, .error = eq_err, .join = fs_path_join, .list_dir = NULL };
		const bb_budget_io new_io = { .join = fs_path_join, .list_dir = eq_list };

		unsigned long long a = 0, b = 0;
		CHECK(!system("rm -rf Saves states"));
		CHECK(mod_history_quick(&old_io, true, &a) && mod_history_quick(&new_io, true, &b) && a == 0 && b == 0);
		CHECK(mod_history_quick(&old_io, false, &a) && mod_history_quick(&new_io, false, &b) && a == 0 && b == 0);

		CHECK(!system("mkdir -p 'Saves/PlayStation/CTR/Slot 1' 'Saves/PlayStation/CTR/Slot 2' "
		              "'Saves/PlayStation/CTR/Slot 3' 'Saves/PlayStation/CTR/Extra' "
		              "'Saves/Game Boy Advance/Metroid/Slot 1' 'Saves/NES/EmptyGame' "
		              "'Saves/Super Nintendo/Yoshi/Slot 2' 'Saves/Backups/ps1-1/Slot 1' "
		              "'Saves/Import/Drop/Slot 1' 'Saves/.hidden/Game/Slot 1' 'Saves/gba'"));
		put("Saves/PlayStation/CTR/Slot 1/Quick.state", 1, 1111);
		put("Saves/PlayStation/CTR/Slot 2/Quick.state", 2, 2222);
		put("Saves/PlayStation/CTR/Slot 1/Continue.state", 3, 9999);
		put("Saves/PlayStation/CTR/Extra/Quick.state", 4, 8888);
		put("Saves/Game Boy Advance/Metroid/Slot 1/Quick.state", 5, 3333);
		put("Saves/Super Nintendo/Yoshi/Slot 2/Quick.state", 6, 4444);
		put("Saves/Backups/ps1-1/Slot 1/Quick.state", 7, 7777);
		put("Saves/Import/Drop/Slot 1/Quick.state", 8, 6666);
		put("Saves/.hidden/Game/Slot 1/Quick.state", 9, 5555);
		put("Saves/gba/Game.sav", 10, 4096);
		put("Saves/loose.srm", 11, 8192);
		a = b = 0;
		eq_posix_stats = 0;
		CHECK(mod_history_quick(&old_io, true, &a) && mod_history_quick(&new_io, true, &b));
		CHECK(a == 1111 + 2222 + 3333 && a == b && eq_posix_stats > 0);   /* not Super Nintendo: only the system folders count */
		eq_posix_stats = 0;
		b = 0;
		CHECK(mod_history_quick(&new_io, true, &b) && b == a && eq_posix_stats == 0);

		CHECK(!system("mkdir -p states/gba states/gb states/nes states/snes states/empty"));
		put("states/CTR.st12", 12, 1200);
		put("states/CTR.st11", 13, 9000);
		put("states/gba/Fusion.state12", 14, 1300);
		put("states/gba/Fusion.state12.bak", 15, 9000);
		put("states/gb/Link.state12", 16, 1400);
		put("states/snes/Yoshi.state12", 17, 1500);
		a = b = 0;
		CHECK(mod_history_quick(&old_io, false, &a) && mod_history_quick(&new_io, false, &b));
		CHECK(a == 1200 + 1300 + 1400 && a == b);   /* not states/snes */
		CHECK(!system("rm -rf Saves states"));
	}

	if (system("rm -rf h x x.thm big old Game.st3 sx bx")) {}
	if (chdir("/")) {}
	rmdir(dir);
	printf("backups: %d checks, %d failed\n", checks, failures);
	return failures != 0;
}
