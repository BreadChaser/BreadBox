/* A first Play's folder job still on the save worker (app/services/bb_first_folder.c), on the real queue and the real
 * session reservation:
 *  1. bb_later_finish never returns while its task is queued behind the folder job (it runs it on the caller, as
 *     always: no waited task writes into the folder), also when the folder job ends (pending 1 -> 0) before the
 *     worker reaches the task (the Room's hands and a second pause free or reuse it next).
 *  2. the session of the game that queued the folder job may begin behind it (bb_save_begin asks
 *     bb_later_first_folders_only), also in the moment after the job ended (pending 0) while the worker thread is
 *     still ending; never while any other job is queued. */
#include <assert.h>
#include <stdatomic.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "bb_save.h"
#include "bb_folders_shared.h"

void log_printf(const char *fmt, ...) { (void)fmt; }
bool bbg_folder_save_name(const char *dir, char out[BBG_SAVE_NAME]) { (void)dir; (void)out; return false; }
void bbg_lease_drop(const char *owner, uint32_t token) { (void)owner; (void)token; }

static atomic_uint pending;
unsigned bbp_first_folder_pending(void) { return atomic_load(&pending); }
static atomic_bool hold, in_gap, gap;
/* The folder job: held until released; it ends (pending 0) and then the worker takes a moment before the next job,
 * or (gap) stays inside the job's last instant until released. */
static void folder_job(void *wait_in_gap)
{
	while (atomic_load(&hold)) usleep(1000);
	atomic_store(&pending, 0);
	if (!wait_in_gap) { usleep(300000); return; }
	atomic_store(&in_gap, true);
	while (atomic_load(&gap)) usleep(1000);
}
static void other_job(void *unused) { (void)unused; }

static atomic_int ran;
static void task_body(void *arg) { (void)arg; usleep(1000); atomic_fetch_add(&ran, 1); }
static bb_later_task task;
static atomic_int state_at_return = -1;
static void *finisher(void *unused)
{
	(void)unused;
	bb_later_finish(&task);
	atomic_store(&state_at_return, __atomic_load_n(&task.state, __ATOMIC_ACQUIRE));
	return NULL;
}

int main(void)
{
	/* 1: the folder ends while the waited task is still queued behind it */
	atomic_store(&pending, 1);
	atomic_store(&hold, true);
	bb_later(BB_JOB_FOLDER, folder_job, NULL);
	task = (bb_later_task){task_body, NULL, 0};
	bb_later_do(BB_JOB_PAUSE, &task);
	pthread_t t;
	assert(!pthread_create(&t, NULL, finisher, NULL));
	usleep(100000);
	atomic_store(&hold, false);
	pthread_join(t, NULL);
	if (atomic_load(&state_at_return) != BB_LATER_DONE || atomic_load(&ran) != 1) {
		fprintf(stderr, "first_folder_queue: bb_later_finish returned with its task in state %d (run %d times)\n",
		        atomic_load(&state_at_return), atomic_load(&ran));
		return 1;
	}
	bb_save_settle();

	/* 2: the session may begin behind the folder job only */
	atomic_store(&pending, 1);
	atomic_store(&hold, true);
	atomic_store(&gap, true);
	bb_later(BB_JOB_FOLDER, folder_job, (void *)1);
	assert(bb_later_first_folders_only());
	bb_later(BB_JOB_PLAYLOG, other_job, NULL);
	assert(!bb_later_first_folders_only());   /* any other work queued: "Still saving" */
	atomic_store(&hold, false);
	while (!atomic_load(&in_gap)) usleep(1000);
	assert(!atomic_load(&pending) && !bb_save_settle_timeout(0));
	assert(!bb_later_first_folders_only());   /* the other job is still queued */
	atomic_store(&gap, false);
	bb_save_settle();
	atomic_store(&pending, 1);
	atomic_store(&hold, false);
	atomic_store(&in_gap, false);
	atomic_store(&gap, true);
	bb_later(BB_JOB_FOLDER, folder_job, (void *)1);
	while (!atomic_load(&in_gap)) usleep(1000);
	if (bb_save_settle_timeout(0) || !bb_later_first_folders_only()) {   /* the job ended, its thread has not */
		fprintf(stderr, "first_folder_queue: a session could not begin right after its folder job ended\n");
		return 1;
	}
	atomic_store(&gap, false);
	bb_save_settle();
	puts("first_folder_queue: ok");
	return 0;
}
