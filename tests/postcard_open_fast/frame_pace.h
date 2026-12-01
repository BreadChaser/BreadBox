/* Frames and the postcard reader thread in the board harnesses (check_shared.c, check_ps1.c).
 * Every thread start goes through __wrap_pthread_create (run.sh links with --wrap=pthread_create), so a frame
 * can wait for the reads in flight: with pace_wait_reads (the default) each frame ends once they have finished,
 * as on the console where a read takes a few frames and the tests count frames. The frame-budget sections turn
 * it off and give the SD card a slow name lookup (pace_slow_ms on any path containing pace_slow_name) to show
 * that the board's own frame work stays small while a slow card is read. */
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int __real_pthread_create(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
static int pace_threads;
static bool pace_wait_reads = true;
static unsigned pace_slow_ms, pace_frame_ms;
static const char *pace_slow_name;
struct pace_start { void *(*fn)(void *); void *arg; };

static void *pace_run(void *p)
{
	struct pace_start s = *(struct pace_start *)p;
	free(p);
	void *r = s.fn(s.arg);
	__atomic_sub_fetch(&pace_threads, 1, __ATOMIC_ACQ_REL);
	return r;
}
int __wrap_pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg)
{
	struct pace_start *s = malloc(sizeof(*s));
	if (!s) return -1;
	s->fn = fn; s->arg = arg;
	__atomic_add_fetch(&pace_threads, 1, __ATOMIC_ACQ_REL);
	int rc = __real_pthread_create(t, a, pace_run, s);
	if (rc) { __atomic_sub_fetch(&pace_threads, 1, __ATOMIC_ACQ_REL); free(s); }
	return rc;
}
static void pace_sleep_us(unsigned us)
{
	struct timespec t = { us / 1000000, (long)(us % 1000000) * 1000 };
	nanosleep(&t, NULL);
}
static double pace_now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}
/* A slow SD card: every lookup or open of a matching name takes pace_slow_ms. */
static void pace_slow_io(const char *path)
{
	if (pace_slow_ms && pace_slow_name && strstr(path, pace_slow_name)) pace_sleep_us(pace_slow_ms * 1000u);
}

/* The end of a frame. Budget mode: the time from the last frame's end to here is the board's own work in this
 * frame (input, the press, putting a read card up); the frame then waits like a vsync. */
static double pace_last_end, pace_worst_ms;
static unsigned pace_frames;
static void pace_frame_end(void)
{
	if (!pace_wait_reads) {
		double now = pace_now_ms();
		if (pace_frames++ && now - pace_last_end > pace_worst_ms) pace_worst_ms = now - pace_last_end;
		if (pace_frame_ms) pace_sleep_us(pace_frame_ms * 1000u);
		pace_last_end = pace_now_ms();
		return;
	}
	for (int i = 0; i < 20000 && __atomic_load_n(&pace_threads, __ATOMIC_ACQUIRE); i++) pace_sleep_us(100);
}
static void pace_budget(unsigned slow_ms, const char *name, unsigned frame_ms)
{
	pace_wait_reads = false; pace_slow_ms = slow_ms; pace_slow_name = name; pace_frame_ms = frame_ms;
	pace_worst_ms = 0; pace_frames = 0;
}
static void pace_normal(void)
{
	for (int i = 0; i < 200000 && __atomic_load_n(&pace_threads, __ATOMIC_ACQUIRE); i++) pace_sleep_us(100);
	pace_wait_reads = true; pace_slow_ms = 0; pace_slow_name = NULL; pace_frame_ms = 0;
}

/* ---- forced interleavings (no sleeps) ----
 * The gate: the first read of a file whose path contains pace_gate_name, by a thread other than the board's
 * (the reader), stops inside fread until it is released. It is released when the board's thread joins a
 * thread (pthread_join: the board waits for the reader, as it must), or, as a fault, when the board's thread
 * touches a file or a suspend hook runs while the reader is held (pace_overlaps counts those). */
static pthread_t pace_main;
static pthread_mutex_t pace_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t pace_cond = PTHREAD_COND_INITIALIZER;
static const char *pace_gate_name;
static FILE *pace_gate_fp;
static int pace_gate_held, pace_gate_done;
static unsigned pace_overlaps;
static bool pace_on_main(void) { return pthread_equal(pthread_self(), pace_main); }
static void pace_gate(const char *name)
{
	pthread_mutex_lock(&pace_lock);
	pace_gate_name = name; pace_gate_fp = NULL; pace_gate_held = pace_gate_done = 0; pace_overlaps = 0;
	pthread_mutex_unlock(&pace_lock);
}
static void pace_release(bool fault)
{
	pthread_mutex_lock(&pace_lock);
	if (pace_gate_held && !pace_gate_done) {
		if (fault) pace_overlaps++;
		pace_gate_done = 1;
		pthread_cond_broadcast(&pace_cond);
	}
	pthread_mutex_unlock(&pace_lock);
}
static void pace_gate_open(const char *path, FILE *f)
{
	if (!f || pace_on_main()) return;
	pthread_mutex_lock(&pace_lock);
	if (pace_gate_name && !pace_gate_fp && !pace_gate_done && strstr(path, pace_gate_name)) pace_gate_fp = f;
	pthread_mutex_unlock(&pace_lock);
}
static void pace_gate_read(FILE *f)
{
	pthread_mutex_lock(&pace_lock);
	if (f == pace_gate_fp && !pace_gate_done) {
		pace_gate_held = 1;
		pthread_cond_broadcast(&pace_cond);
		while (!pace_gate_done) pthread_cond_wait(&pace_cond, &pace_lock);
		pace_gate_fp = NULL;
	}
	pthread_mutex_unlock(&pace_lock);
}
static bool pace_held(void)
{
	pthread_mutex_lock(&pace_lock);
	bool held = pace_gate_held && !pace_gate_done;
	pthread_mutex_unlock(&pace_lock);
	return held;
}
/* Until the reader is held at the gate (bounded: a test that never reaches it fails on its own checks). */
static void pace_wait_held(void)
{
	pthread_mutex_lock(&pace_lock);
	struct timespec until;
	clock_gettime(CLOCK_REALTIME, &until);
	until.tv_sec += 10;
	while (!(pace_gate_held && !pace_gate_done) && pthread_cond_timedwait(&pace_cond, &pace_lock, &until) == 0) {}
	pthread_mutex_unlock(&pace_lock);
}
/* The board's thread touching a file while the reader is held: a fault, and the reader goes on. */
static void pace_main_io(void)
{
	if (pace_on_main() && pace_held()) pace_release(true);
}
int __real_pthread_join(pthread_t, void **);
int __wrap_pthread_join(pthread_t t, void **r)
{
	if (pace_on_main()) pace_release(false);   /* the board waits for the reader: the right order */
	return __real_pthread_join(t, r);
}

/* ---- APT, as libctru: the newest hook first ---- */
static aptHookCookie pace_first_hook;
void aptHook(aptHookCookie *cookie, aptHookFn callback, void *param)
{
	*cookie = pace_first_hook;
	pace_first_hook.next = cookie; pace_first_hook.callback = callback; pace_first_hook.param = param;
}
void aptUnhook(aptHookCookie *cookie)   /* libctru's: the entry before the cookie takes the cookie's contents */
{
	for (aptHookCookie *c = &pace_first_hook; c; c = c->next)
		if (c->next == cookie) { *c = *cookie; return; }
}
static void pace_apt_fire(APT_HookType type)
{
	for (aptHookCookie *c = &pace_first_hook; c && c->callback; c = c->next) c->callback(type, c->param);
}
/* The save barrier and the systems' suspend work, registered before any board (as at startup): a reader still
 * held when it runs is a fault. */
static aptHookCookie pace_barrier_cookie;
static unsigned pace_barrier_runs;
static void (*pace_on_barrier)(APT_HookType type);
static void pace_barrier(APT_HookType type, void *unused)
{
	(void)unused;
	if (type == APTHOOK_ONSUSPEND || type == APTHOOK_ONSLEEP || type == APTHOOK_ONEXIT) {
		pace_barrier_runs++;
		if (pace_held()) pace_release(true);
		if (pace_on_barrier) pace_on_barrier(type);
	}
}
/* aptMainLoop: when pace_apt_when_held is set, the first frame that finds the reader held runs that event
 * (then the return from it), as Home, sleep or exit would. */
static int pace_apt_when_held = -1;
static bool pace_apt_loop(void)
{
	if (pace_apt_when_held >= 0 && pace_held()) {
		APT_HookType t = (APT_HookType)pace_apt_when_held;
		pace_apt_when_held = -1;
		pace_apt_fire(t);
		if (t != APTHOOK_ONEXIT) pace_apt_fire(t == APTHOOK_ONSLEEP ? APTHOOK_ONWAKEUP : APTHOOK_ONRESTORE);
	}
	return true;
}
static void pace_start(void)
{
	pace_main = pthread_self();
	aptHook(&pace_barrier_cookie, pace_barrier, NULL);
}
