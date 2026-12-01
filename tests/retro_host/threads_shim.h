/* Host stand-ins for the 3DS thread calls the rewind engine uses (LightEvent, threads on pthreads). */
#ifndef BB_TEST_THREADS_SHIM_H
#define BB_TEST_THREADS_SHIM_H
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <3ds.h>
typedef int s32;
typedef struct { pthread_mutex_t m; pthread_cond_t c; bool set; } LightEvent;
typedef pthread_t *Thread;
#define RESET_ONESHOT 0
#define CUR_THREAD_HANDLE 0
#define U64_MAX UINT64_MAX
static void LightEvent_Init(LightEvent *e, int mode)
{
	(void)mode;
	pthread_mutex_init(&e->m, NULL);
	pthread_cond_init(&e->c, NULL);
	e->set = false;
}
static void LightEvent_Signal(LightEvent *e)
{
	pthread_mutex_lock(&e->m);
	e->set = true;
	pthread_cond_signal(&e->c);
	pthread_mutex_unlock(&e->m);
}
static void LightEvent_WaitTimeout(LightEvent *e, long long ns)
{
	struct timespec t;
	clock_gettime(CLOCK_REALTIME, &t);
	t.tv_nsec += ns % 1000000000LL;
	t.tv_sec += ns / 1000000000LL + t.tv_nsec / 1000000000LL;
	t.tv_nsec %= 1000000000LL;
	pthread_mutex_lock(&e->m);
	while (!e->set && pthread_cond_timedwait(&e->c, &e->m, &t) == 0)
		;
	e->set = false;   // one-shot
	pthread_mutex_unlock(&e->m);
}
static void svcGetThreadPriority(s32 *p, int handle) { (void)handle; *p = 0x30; }
static void svcSleepThread(long long ns) { usleep(ns / 1000); }
struct start { void (*fn)(void *); void *arg; };
static void *trampoline(void *p)
{
	struct start s = *(struct start *)p;
	free(p);
	s.fn(s.arg);
	return NULL;
}
static Thread threadCreate(void (*fn)(void *), void *arg, size_t stack, int prio, int cpu, bool detached)
{
	(void)stack; (void)prio; (void)cpu; (void)detached;
	Thread t = malloc(sizeof(*t));
	struct start *s = malloc(sizeof(*s));
	*s = (struct start){ fn, arg };
	if (pthread_create(t, NULL, trampoline, s)) { free(t); free(s); return NULL; }
	return t;
}
static void threadJoin(Thread t, u64 timeout) { (void)timeout; pthread_join(*t, NULL); }
static void threadFree(Thread t) { free(t); }
#endif
