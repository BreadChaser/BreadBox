/* The pause's battery flush drawn through (bb_save_pause_flush_begin / _finish), on the real save service, writer thread,
 * safe files and history, under ASan/UBSan. A Game Boy cartridge that writes its battery every frame kept the White's
 * pause card away for 16 s while bb_save_flush waited for the write under way and the one it queued (2026-12-12).
 *  1 blocked writer + a second write waiting: frames run until both are written, in order, then the drain and the pause point;
 *  2 idle writer: no frame, the same as bb_save_flush() && bb_save_pause_take();
 *  3 a failed write: the frames end, the drain says false (bb_save_flush's notice), no pause point; the retry writes it;
 *  4 HOME / sleep in a frame: the suspend checkpoint (bb_save_flush + Continue) drains the writer inside it and commits
 *    this pause's Continue point; a second HOME in the same wait commits nothing more; the pause takes no second point
 *    (one commit: the previous point's bytes stay in the backup) and reports it saved; after the resume a new pause takes
 *    its own point again. 4b: the first HOME's Continue write fails, the second HOME's commits: one rotation, no
 *    pause point.
 *    4c: a battery-only checkpoint in the wait: the pause takes its own point;
 *  5 closing in a frame: the flush ends synchronously (all written), no pause point;
 *  6 the card never opened (ui_pause_open failed: closing, no GPU) with a write waiting: drain only, no pause point,
 *    even though the writer is idle by then. */
#define main legacy_check_main
#include "check.c"
#undef main
#include <errno.h>
#include <pthread.h>
static pthread_t main_thread;
/* The next `hold` battery writes on the writer thread wait at their temporary file until `released` reaches their number. */
static int hold, held, released, battery_writes;
/* Continue point commits (game.state10.tmp opened for writing, any thread); fail_continue: the next one fails */
static int continue_writes, fail_continue;
FILE *__real_fopen(const char *, const char *);
FILE *__wrap_fopen(const char *p, const char *m)
{
	if (!pthread_equal(pthread_self(), main_thread) && m[0] == 'w' && !strcmp(p, "battery.sav.tmp")) {
		__atomic_add_fetch(&battery_writes, 1, __ATOMIC_ACQ_REL);
		if (__atomic_load_n(&hold, __ATOMIC_ACQUIRE) > 0) {
			__atomic_sub_fetch(&hold, 1, __ATOMIC_ACQ_REL);
			int mine = __atomic_add_fetch(&held, 1, __ATOMIC_ACQ_REL);
			while (__atomic_load_n(&released, __ATOMIC_ACQUIRE) < mine) usleep(1000);
		}
	}
	if (m[0] == 'w' && !strcmp(p, "game.state10.tmp")) {
		__atomic_add_fetch(&continue_writes, 1, __ATOMIC_ACQ_REL);
		if (__atomic_exchange_n(&fail_continue, 0, __ATOMIC_ACQ_REL)) { errno = EIO; return NULL; }
	}
	return __real_fopen(p, m);
}
static void wait_held(int n) { for (int i = 0; i < 5000 && __atomic_load_n(&held, __ATOMIC_ACQUIRE) < n; i++) usleep(1000); assert(held >= n); }
static void release_one(void) { __atomic_add_fetch(&released, 1, __ATOMIC_ACQ_REL); }
static void *release_later(void *unused) { (void)unused; usleep(50000); release_one(); return NULL; }
static int state_position(const char *path)
{
	FILE *f = __real_fopen(path, "rb");
	if (!f) return -1;
	int p = fseek(f, 28, SEEK_SET) ? -1 : fgetc(f);
	fclose(f);
	return p;
}
static int newest_history_value(void)
{
	hist_entry_t e[8];
	int k = history_list("test-test-unique", false, e, 8);
	for (int i = 0; i < k; i++) {
		if (e[i].kind != HIST_SAVE) continue;
		safe_format_t fmt = { .size = 128 };
		safe_info_t info;
		unsigned char *d = safe_load(e[i].path, &fmt, 0, &info);
		if (!d) return -1;
		int v = d[0];
		free(d);
		return v;
	}
	return -1;
}
static void fresh(const char *name)
{
	hold = held = released = 0;
	assert(!mkdir(name, 0700) && !chdir(name));
	history_set_root("history");
	begin();
	memset(ram, 1, 128); position = 1;
	assert(bb_save_flush());   /* battery value 1 is on the card */
	battery_writes = 0;
}
static void finish_session(void) { assert(bb_save_end(false)); bb_save_settle(); assert(!chdir("..")); }

/* frames: count them; on frame `release_at` the held write(s) go on, one per frame from there */
static int frames, release_from;
static bool frame_releasing(void *unused)
{
	(void)unused;
	frames++;
	if (frames >= release_from && released < held) release_one();
	usleep(2000);
	return true;
}
static bool home_continue = true;   /* false: a battery-only checkpoint (make_continue false) */
static bool frame_home(void *unused)
{
	(void)unused;
	if (frames++ == 0) {   /* HOME pressed while the card waits: the systems' suspend hook (bb_pause_suspend) */
		pthread_t t;
		assert(!pthread_create(&t, NULL, release_later, NULL));
		(void)bb_save_checkpoint(home_continue);   /* drains the held write, then (make_continue) the Continue point */
		pthread_join(t, NULL);
		bb_save_settle();
		(void)bb_save_checkpoint(home_continue);   /* HOME again in the same wait */
		bb_save_settle();
	}
	return true;
}
static bool frame_closing(void *unused) { (void)unused; frames++; return false; }

int main(int argc, char **argv)
{
	assert(argc == 2 && !chdir(argv[1]));
	main_thread = pthread_self();
	bool left;

	/* 1 */
	fresh("blocked-second");
	hold = 2;
	memset(ram, 2, 128); assert(bb_save_queue());
	wait_held(1);   /* write 2 is under way */
	memset(ram, 3, 128); position = 33;
	assert(bb_save_pause_flush_begin());   /* write 3 waits behind it */
	frames = 0; release_from = 3;
	assert((left = false, bb_save_pause_flush_finish(frame_releasing, NULL, &left)) && !left);
	assert(frames >= 3 && held == 2 && battery_writes == 2);
	disk(3);
	assert(newest_history_value() == 2);   /* 2 was on the card before 3: written in order */
	bb_save_pause_put(); bb_save_settle();
	assert(state_position("game.state10") == 33);
	finish_session();

	/* 2 */
	fresh("idle");
	assert(!bb_save_pause_flush_begin());   /* nothing new, nothing under way */
	assert((left = false, bb_save_pause_flush_finish(NULL, NULL, &left)) && !left && battery_writes == 0);
	bb_save_pause_put(); bb_save_settle();
	assert(state_position("game.state10") == 1);
	finish_session();

	/* 3 */
	fresh("failed");
	block_tmp(true);
	memset(ram, 6, 128); position = 66;
	(void)bb_save_pause_flush_begin();   /* the write fails at once or is still waiting: both end the same */
	frames = 0; release_from = 1;
	assert(!(left = false, bb_save_pause_flush_finish(frame_releasing, NULL, &left)) && !left);
	assert(bb_save_failed() && state_position("game.state10") != 66);
	block_tmp(false);
	assert(bb_save_flush());   /* the retry writes the same bytes */
	disk(6);
	finish_session();

	/* 4 */
	fresh("home");
	position = 55; assert(bb_save_checkpoint(true)); bb_save_settle();   /* the Continue point from before this pause */
	assert(state_position("game.state10") == 55);
	hold = 1;
	memset(ram, 7, 128); position = 77;
	assert(bb_save_pause_flush_begin());
	wait_held(1);
	frames = 0; continue_writes = 0;
	assert(!(left = false, bb_save_pause_flush_finish(frame_home, NULL, &left)) && !left && frames >= 1);
	position = 78;
	bb_save_pause_put(); bb_save_settle();
	disk(7);
	assert(continue_writes == 1);   /* one commit in this pause */
	assert(state_position("game.state10") == 77 && state_position("game.state10.bak") == 55);
	assert(bb_save_pause_outcome() == BB_PAUSE_POINT_SAVED);
	bb_save_pause_over();   /* resumed: the next pause takes its own point */
	position = 79;
	assert(!bb_save_pause_flush_begin());
	assert((left = false, bb_save_pause_flush_finish(NULL, NULL, &left)));
	bb_save_pause_put(); bb_save_settle();
	assert(state_position("game.state10") == 79 && state_position("game.state10.bak") == 77);
	finish_session();

	/* 4b */
	fresh("home-continue-fails");
	position = 55; assert(bb_save_checkpoint(true)); bb_save_settle();
	hold = 1;
	memset(ram, 7, 128); position = 77;
	assert(bb_save_pause_flush_begin());
	wait_held(1);
	frames = 0; continue_writes = 0; fail_continue = 1;
	bool took = (left = false, bb_save_pause_flush_finish(frame_home, NULL, &left));
	assert(!took && !left);   /* the first HOME's write failed, the second HOME committed: no point from the pause */
	bb_save_pause_put(); bb_save_settle();
	assert(continue_writes == 2);   /* one failed attempt, one commit */
	assert(state_position("game.state10") == 77 && state_position("game.state10.bak") == 55);   /* rotated once */
	finish_session();

	/* 4c */
	fresh("home-battery-only");
	position = 55; assert(bb_save_checkpoint(true)); bb_save_settle();
	hold = 1; home_continue = false;
	memset(ram, 7, 128); position = 77;
	assert(bb_save_pause_flush_begin());
	wait_held(1);
	frames = 0; continue_writes = 0;
	assert((left = false, bb_save_pause_flush_finish(frame_home, NULL, &left)) && !left);
	bb_save_pause_put(); bb_save_settle();
	assert(continue_writes == 1 && state_position("game.state10") == 77 && state_position("game.state10.bak") == 55);
	home_continue = true;
	finish_session();

	/* 5 */
	fresh("closing");
	hold = 1;
	memset(ram, 8, 128); position = 88;
	assert(bb_save_pause_flush_begin());
	wait_held(1);
	pthread_t t;
	assert(!pthread_create(&t, NULL, release_later, NULL));
	frames = 0;
	assert(!(left = false, bb_save_pause_flush_finish(frame_closing, NULL, &left)) && left && frames == 1);
	pthread_join(t, NULL);
	disk(8);   /* drained synchronously */
	bb_save_settle();
	assert(state_position("game.state10") != 88);   /* no pause point */
	finish_session();

	/* 6 */
	fresh("never-opened");
	hold = 1;
	memset(ram, 9, 128); position = 99;
	assert(bb_save_pause_flush_begin());
	wait_held(1);
	assert(!pthread_create(&t, NULL, release_later, NULL));
	left = true;   /* the caller's card did not open */
	assert(!bb_save_pause_flush_finish(NULL, NULL, &left) && left);
	pthread_join(t, NULL);
	disk(9);
	bb_save_settle();
	assert(state_position("game.state10") != 99);
	finish_session();

	puts("Pause flush drawn through: blocked writer + waiting write, idle, failure + retry, HOME, closing, card never opened PASS");
	return 0;
}
