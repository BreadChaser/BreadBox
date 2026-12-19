/* Exercise the real two-card acceptance path, without repeating the matrix
 * for every mutation of the underlying file writer. */
#define main cards_suite_main
#include "cards.c"
#undef main

static unsigned opens, outside, sidecar_deletes;
static bool unreadable, fail_delete;
int __real_remove(const char *);
int __wrap_remove(const char *path)
{
	if (fail_delete && !strcmp(path, "hist/game/00000001-session-100.srm")) {
		errno = EIO;
		return -1;
	}
	return __real_remove(path);
}

static bool permit(void *arg) { (void)arg; return true; }
static void observe(const char *op, const char *path, bool metadata)
{
	(void)metadata;
	if (!strcmp(op, "history:remove") && (strstr(path, ".time") || strstr(path, ".thm"))) sidecar_deletes++;
	if (strcmp(op, "history:opendir")) return;
	opens++;
	if (strcmp(path, "hist/game") && strcmp(path, "hist/card2")) outside++;
}

DIR *__real_opendir(const char *);
DIR *__wrap_opendir(const char *path)
{
	if (unreadable && !strcmp(path, "hist/game")) { errno = EIO; return NULL; }
	return __real_opendir(path);
}

static const time_t today = 1792000000;
static const char *const groups[] = { "game", "card2" };
static const char *const exts[] = { ".srm", ".mcd" };
static unsigned char image[2][CARD];

static void seed(int card, int sessions, int days, bool same)
{
	char path[128];
	snprintf(path, sizeof(path), "hist/%s", groups[card]);
	CHECK(!mkdir(path, 0700));
	for (int i = 1; i <= sessions + days + 11; i++) {
		int day = i - sessions;
		const char *kind = day <= 0 ? "session" : day <= days ? "day" : "pin";
		long stamp = today - (days - day + !same) * 86400L;
		snprintf(path, sizeof(path), "hist/%s/%08d-%s-%ld%s", groups[card], i, kind, stamp, exts[card]);
		CHECK(!link("older", path));
	}
}

static void inventory(int card, int sessions, int days, bool same, bool failed)
{
	hist_entry_t entries[40];
	int n = history_list(groups[card], true, entries, 40);
	int last = sessions + days + 11;
	bool daily = !failed && (!days || !same);
	int keep = days < HIST_CARD_DAYS - daily ? days : HIST_CARD_DAYS - daily;
	CHECK(n == (failed ? last : 1 + HIST_CARD_PINS + keep + daily));
	for (int i = 0; i < n; i++) {
		hist_entry_t *e = entries + i;
		CHECK(!strcmp(e->ext, exts[card]));
		if (failed) {
			CHECK(e->seq == (unsigned)(last - i) && file_is(e->path, ram));
		} else if (i <= daily) {
			CHECK(e->seq == (unsigned)(last + 1 + daily - i));
			CHECK(e->kind == (i < daily ? HIST_CARD_DAY : HIST_CARD_SESSION));
			CHECK(e->when == today && file_is(e->path, image[card]));
		} else {
			int j = i - 1 - daily;
			bool pin = j < HIST_CARD_PINS;
			CHECK(e->kind == (pin ? HIST_CARD_PIN : HIST_CARD_DAY));
			CHECK(e->seq == (unsigned)(last - j - !pin));
			CHECK(file_is(e->path, ram));
		}
	}
}

static void start(int sessions, int days, bool same, int fault)
{
	reset();
	snprintf(ctx, sizeof(ctx), "%d sessions %d days same=%d fault=%d", sessions, days, same, fault);
	put("game.srm", image[0], CARD);
	put("card2.mcd", image[1], CARD);
	seed(0, sessions, days, same);
	seed(1, sessions, days, same);
	char path[] = "card2.mcd";
	__wrap_LoadMcd(2, path);
	cards_begin("game.srm");
	blank(ram);  /* Continue may have changed the live bytes before acceptance. */
	blank(Mcd2Data);
	unreadable = fault == 1;
	open_fail = fault == 2;
	sidecar_deletes = opens = outside = 0;
	safe_set_checkpoint(permit, NULL);
	safe_set_io_observer(observe);
	cards_session_started();
	safe_set_io_observer(NULL);
	safe_set_checkpoint(NULL, NULL);
	unreadable = open_fail = false;
	CHECK(opens && !outside);
	if (!fault) CHECK(opens == 2 && sidecar_deletes == 0);
	inventory(0, sessions, days, same, fault != 0);
	inventory(1, sessions, days, same, fault == 2);
	CHECK(file_is("game.srm", image[0]) && file_is("card2.mcd", image[1]));
}

static void reused_listing(void)
{
	reset();
	CHECK(!mkdir("hist/game", 0700));
	const char *old = "hist/game/00000001-session-100.srm";
	put(old, image[0], CARD);
	put("hist/game/00000002-session-100.mcd", image[1], CARD);
	for (unsigned i = 3; i <= HIST_RING + 3; i++) {
		char path[96];
		snprintf(path, sizeof(path), "hist/game/%08u-timer-100.sta", i);
		put(path, "s", 1);
	}
	/* Failed retirement invalidates the snapshot before the day check.
	 * An unrelated card and the older state ring survive the card startup. */
	fail_delete = true;
	sidecar_deletes = opens = outside = 0;
	safe_set_checkpoint(permit, NULL);
	safe_set_io_observer(observe);
	history_card_start("game", ".srm", image[0], CARD);
	safe_set_io_observer(NULL);
	safe_set_checkpoint(NULL, NULL);
	fail_delete = false;
	CHECK(opens > 1 && !outside && file_is(old, image[0]));
	hist_entry_t entries[20];
	CHECK(history_list("game", false, entries, 20) == HIST_RING + 1);
	CHECK(entries[HIST_RING].seq == 3);
	CHECK(history_list("game", true, entries, 20) == 4);
	CHECK(entries[0].kind == HIST_CARD_DAY && entries[0].seq == 15);
	CHECK(entries[1].kind == HIST_CARD_SESSION && entries[1].seq == 14);
	CHECK(entries[2].seq == 2 && file_is(entries[2].path, image[1]));

	/* Identical bytes still advance the session, never the day's first image. */
	put("hist/game/00000001-session-100.srm.thm", "t", 1);
	put("hist/game/00000001-session-100.srm.time", "s", 1);
	history_fake_now++;
	history_card_start("game", ".srm", image[0], CARD);
	CHECK(size_of("hist/game/00000001-session-100.srm.thm") == -1);
	CHECK(size_of("hist/game/00000001-session-100.srm.time") == -1);
	CHECK(history_list("game", true, entries, 20) == 3);
	CHECK(entries[0].seq == 16 && entries[0].when == today + 1 && file_is(entries[0].path, image[0]));
	CHECK(entries[1].seq == 15 && entries[1].when == today);
	CHECK(entries[2].seq == 2 && file_is(entries[2].path, image[1]));
	history_fake_now = today;
}

int main(void)
{
	char dir[4096];
	if (!test_mkdtemp(dir, sizeof(dir), "card-start") || chdir(dir) || mkdir("hist", 0700)) return 2;
	history_set_root("hist");
	history_fake_now = today;
	blank(ram);
	put("older", ram, CARD);
	pattern(image[0], 3);
	pattern(image[1], 5);
	for (int s = 0; s <= 12; s++)
		for (int d = 0; d <= 8; d++)
			for (int same = 0; same <= 1; same++) start(s, d, same, 0);
	start(3, 8, false, 1);
	start(3, 8, false, 2);
	reused_listing();

	/* Known limitation: retention ranks names, not directory checksums.
	 * A weak session image currently displaces the sole good session. */
	reset();
	CHECK(history_add("game", HIST_CARD_SESSION, ".srm", image[0], CARD));
	weaken(image[1]);
	CHECK(history_add("game", HIST_CARD_SESSION, ".srm", image[1], CARD));
	hist_entry_t e[2];
	CHECK(history_list("game", true, e, 2) == 1 && file_is(e[0].path, image[1]));
	reset();
	CHECK(!unlink("older") && !rmdir("hist") && !chdir("/") && !rmdir(dir));
	printf("card startup: %d checks, %d failed\n", checks, failures);
	return failures != 0;
}
