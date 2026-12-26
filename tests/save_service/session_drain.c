/* A core may queue its own final save without the shared battery end job. */
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "bb_save.h"
#include "bb_final.h"
#include "bb_folders_shared.h"

static atomic_bool blocked;
static unsigned drops;
void log_printf(const char *fmt, ...) { (void)fmt; }
bool bbg_folder_save_name(const char *dir, char out[BBG_SAVE_NAME]) { (void)dir; (void)out; return false; }
void bbg_owner_id_drop(void) {}
void bbg_lease_drop(const char *owner, uint32_t token)
{
	assert(!strcmp(owner, "0123456789abcdef") && token == drops + 1);
	drops++;
}
static void hold(void *arg)
{
	while (atomic_load(&blocked)) usleep(1000);
	if (arg) bb_final_capture_failed();
}
static void start(unsigned token)
{
	launch_memory *m = bbp_launch_memory();
	assert(m && !m->lease);
	strcpy(m->key, "0123456789abcdef");
	m->lease = token;
	assert(bbp_bind_playthrough("Atlas", 2, token));
}
static void check(unsigned token)
{
	unsigned slot;
	uint32_t gen;
	assert(bbp_session_lease() == token);
	assert(bbp_bound_playthrough("Atlas", &slot, &gen) == !!token);
	if (token) assert(slot == 2 && gen == token);
}
int main(void)
{
	start(1);
	atomic_store(&blocked, true);
	bb_later(BB_JOB_PS1_AUTO, hold, NULL);
	bbp_session_end();
	check(1);
	atomic_store(&blocked, false);
	bb_save_settle();
	check(0);
	start(2);
	bb_later(BB_JOB_PAUSE, hold, NULL);
	bb_save_settle();
	check(2); /* gameplay, no quit */
	bb_later(BB_JOB_PS1_AUTO, hold, &blocked);
	bb_save_settle();
	bbp_session_end();
	check(2); /* already failed before returning to the menu */
	bb_save_final_acknowledge();
	check(0);
	start(3);
	atomic_store(&blocked, true);
	bb_later(BB_JOB_PS1_AUTO, hold, &blocked);
	bbp_session_end();
	atomic_store(&blocked, false);
	bb_save_settle();
	check(3);
	bb_save_final_discard();
	check(0);
	start(4);
	bbp_session_saves_done();
	bbp_session_end();
	check(0);
	for (unsigned token = 5; token <= 6; token++) {
		start(token);
		char *bytes = strdup("save");
		int ticket = bb_final_take("Continue.state", &(safe_format_t){.size = 4}, bytes, token, 0);
		assert(ticket >= 0);
		bb_final_defer_failed(ticket);
		bbp_session_end();
		check(token);
		if (token == 5) assert(bb_save_final_retry());
		else {
			assert(bb_save_final_retry_async());
			bb_save_settle();
		}
		assert(!bb_save_final_failed());
		check(0);
	}
	assert(drops == 6);
	puts("session drain: ok");
}
