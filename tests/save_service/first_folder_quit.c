/* The end of a game's session while its first Play's folder is still being made (app/services/bb_first_folder.c), on
 * the real save service. The pause's Quit waits for the folder behind its card first (bb_pause.c); a close or a
 * stopped game reaches bb_save_end with the folder job still running: the session must not end (its reservation
 * released, its Continue point written) before the folder exists. Nothing is lost. */
#define main legacy_check_main
#include "check.c"
#undef main
#include <pthread.h>
#include <stdatomic.h>

static atomic_uint pending;
unsigned bbp_first_folder_pending(void) { return atomic_load(&pending); }
static atomic_int ended_with_pending = -1;   /* the folder jobs pending when the session's end ran */
void bbp_session_saves_done(void) { atomic_store(&ended_with_pending, (int)atomic_load(&pending)); }
static atomic_bool hold, returned;
static void folder_job(void *unused)
{
	(void)unused;
	while (atomic_load(&hold)) usleep(1000);
	atomic_store(&pending, 0);
}
static void *quit(void *unused)
{
	(void)unused;
	bool ok = bb_save_end(true);
	assert(ok);
	atomic_store(&returned, true);
	return NULL;
}

int main(int argc, char **argv)
{
	assert(argc == 2 && !chdir(argv[1]));
	begin();
	memset(ram, 0x42, 128);
	position = 77;
	atomic_store(&pending, 1);
	atomic_store(&hold, true);
	bb_later(BB_JOB_STATE, folder_job, NULL);   /* the folder job, on the queue ahead of everything the end writes */
	pthread_t t;
	assert(!pthread_create(&t, NULL, quit, NULL));
	usleep(300000);
	struct stat st;
	bool written_early = !stat("game.state10", &st);
	int ended = atomic_load(&ended_with_pending);
	if (atomic_load(&returned) || written_early || ended >= 0) {
		fprintf(stderr, "first_folder_quit: the session %s while its folder was being made (Continue %s)\n",
		        ended >= 0 ? "ended" : atomic_load(&returned) ? "returned" : "went on",
		        written_early ? "written" : "not written");
		return 1;
	}
	atomic_store(&hold, false);
	pthread_join(t, NULL);
	bb_save_settle();
	FILE *f = fopen("game.state10", "rb");
	assert(f);
	fclose(f);
	assert(!bb_save_final_failed() && atomic_load(&ended_with_pending) == 0);
	puts("first_folder_quit: ok");
	return 0;
}
