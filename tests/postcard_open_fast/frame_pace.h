/* Advance frames by worker events so host scheduling cannot change a test result.
 * Every worker starts via the pthread wrapper. A frame allows started work to
 * finish or reach the file gate, where the script controls when it resumes. */
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

int __real_pthread_create(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
static int pace_threads;
static pthread_mutex_t pace_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t pace_cond = PTHREAD_COND_INITIALIZER;
static int pace_gate_held, pace_gate_done;

static void pace_thread_change(int delta)
{
	pthread_mutex_lock(&pace_lock);
	pace_threads += delta;
	pthread_cond_broadcast(&pace_cond);
	pthread_mutex_unlock(&pace_lock);
}
struct pace_start { void *(*fn)(void *); void *arg; };

static void *pace_run(void *p)
{
	struct pace_start s = *(struct pace_start *)p;
	free(p);
	void *r = s.fn(s.arg);
	pace_thread_change(-1);
	return r;
}
int __wrap_pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg)
{
	struct pace_start *s = malloc(sizeof(*s));
	if (!s) return -1;
	s->fn = fn; s->arg = arg;
	pace_thread_change(1);
	int rc = __real_pthread_create(t, a, pace_run, s);
	if (rc) { pace_thread_change(-1); free(s); }
	return rc;
}
static void pace_frame_end(void)
{
	pthread_mutex_lock(&pace_lock);
	while (pace_threads && !(pace_gate_held && !pace_gate_done))
		pthread_cond_wait(&pace_cond, &pace_lock);
	pthread_mutex_unlock(&pace_lock);
}

static void pace_normal(void)
{
	pthread_mutex_lock(&pace_lock);
	assert(!pace_gate_held || pace_gate_done);
	while (pace_threads) pthread_cond_wait(&pace_cond, &pace_lock);
	pthread_mutex_unlock(&pace_lock);
}

/* ---- forced interleavings (no sleeps) ----
 * The gate: the first read of a file whose path contains pace_gate_name, by a thread other than the board's
 * (the reader), stops inside fread until it is released. It is released when the board's thread joins a
 * thread (pthread_join: the board waits for the reader, as it must), or, as a fault, when the board's thread
 * touches a file or a suspend hook runs while the reader is held (pace_overlaps counts those). */
static pthread_t pace_main;
static const char *pace_gate_name;
static FILE *pace_gate_fp;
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
/* Returns when the active worker has reached the gate or finished. */
static void pace_wait_held(void)
{
	pace_frame_end();
}

static const char *pace_count_name;
static unsigned pace_main_lookups, pace_worker_lookups;
static void pace_count_begin(const char *name)
{
	pace_count_name = name;
	pace_main_lookups = pace_worker_lookups = 0;
}

static void pace_count_io(const char *path)
{
	if (!pace_count_name || !strstr(path, pace_count_name)) return;
	if (pace_on_main()) pace_main_lookups++;
	else __atomic_add_fetch(&pace_worker_lookups, 1, __ATOMIC_RELAXED);
}

int __real_rename(const char *, const char *);
int __wrap_rename(const char *from, const char *to)
{
	pace_count_io(from);
	if (!pace_count_name || !strstr(from, pace_count_name)) pace_count_io(to);
	return __real_rename(from, to);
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
