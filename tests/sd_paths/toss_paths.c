/* The released Toss journal on the 0.9.6 folder paths (Slot 1 inside the game folder, the game's Backups group), through
 * the production save service: a power cut before the commit rolls the postcard back, a cut after it finishes the Toss,
 * and Undo puts the tossed postcard back. Recovery is the route's (postcard_recover_toss_folder). */
#include "../common/sd_mkdir.h"
#include "../common/fat_card.h"
#include "../common/save_name.h"
#include "app_policy.h"
#include "bb_paths.h"
#include "bb_save.h"
#include "postcard_files.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static unsigned char core[4096];
static size_t state_size(void) { return sizeof core; }
static bool state_save(void *data, size_t n, size_t *used) { memcpy(data, core, n); *used = n; return true; }
static bb_state_result state_load(const void *d, size_t n, bool k) { (void)k; memcpy(core, d, n); return BB_STATE_OK; }
static const bb_save_ops ops = {.state_size = state_size, .state_save = state_save, .state_load = state_load};
bool breadbox_import_busy(void) { return false; }
void log_printf(const char *fmt, ...) { (void)fmt; }

#define FOLDER BB_PROGRESS_ROOT "/Game Boy Advance/Toss fixture [TOSS]"
#define POSTCARD FOLDER "/Slot 1/Postcard 11.state"
enum { SLOT = 13 };                       /* file slot 13 = "Postcard 11" */
static const char *route(const char *key) { return strcmp(key, "fixture") ? NULL : FOLDER; }
static const bb_shell_ops shell = {.progress_folder = route};
static const bb_system_t sys = {.id = "gba", .save = &ops, .shell = &shell};

enum { CUT_NONE, CUT_BEFORE_COMMIT, CUT_AFTER_COMMIT };
static int cut;
int __real_rename(const char *a, const char *b);
int __wrap_rename(const char *a, const char *b)
{
	bool commit = cut && strstr(b, ".toss-journal/committed") != NULL;
	if (commit && cut == CUT_BEFORE_COMMIT) _exit(42);
	int r = __real_rename(a, b);
	if (commit && cut == CUT_AFTER_COMMIT) _exit(42);
	return r;
}

#if BB_PROGRESS_PATHS
/* The owner-state module is not linked here: the fixture folder records the name "Fixture" (bb_paths.h hook). */
bool bbp_recorded_save_name(const char *progress_dir, char *out, size_t cap)
{
	(void)progress_dir;
	return snprintf(out, cap, "Fixture") < (int)cap;
}
#endif
static void begin(void)
{
	char error[160], bat[512], base[512] = FOLDER "/Slot 1/Postcard";
	bbt_save_path(bat, sizeof bat, FOLDER);
	const bb_save_config c = {.system = &sys, .key = "fixture", .battery_path = bat, .state_base = base,
		.identity = 1, .content_bytes = 65536};
	assert(bb_save_begin(&c, error, sizeof error));
}

static void postcard(unsigned char v)
{
	memset(core, v, sizeof core);
	begin();
	assert(bb_save_state(SLOT, true) && bb_save_exists(SLOT));
	assert(bb_save_end(false));
}

/* Toss in a child that loses power at the chosen point; then the next start recovers, as the route does. */
static void toss_cut(int where)
{
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		begin();
		cut = where;
		(void)bb_save_delete(SLOT);
		_exit(1);
	}
	int status;
	assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 42);
	assert(postcard_has_pending_toss(FOLDER));
	assert(postcard_recover_toss_folder(FOLDER));
	assert(!postcard_has_pending_toss(FOLDER));
}

static bool postcard_is(unsigned char v)
{
	memset(core, 0, sizeof core);
	begin();
	bool ok = bb_save_exists(SLOT) && bb_save_state(SLOT, false) && core[0] == v && core[sizeof core - 1] == v;
	assert(bb_save_end(false));
	return ok;
}

int main(void)
{
	assert(!__real_mkdir("sdmc:", 0700) && !test_mkdir(BBP_PARENT_DIR, 0700) && !test_mkdir(BBP_ROOT, 0700));
	assert(!test_mkdir(BB_PROGRESS_ROOT, 0700) && !test_mkdir(BB_PROGRESS_ROOT "/Game Boy Advance", 0700));
	assert(!test_mkdir(FOLDER, 0700) && !test_mkdir(FOLDER "/Slot 1", 0700));

	postcard(0x31);
	toss_cut(CUT_BEFORE_COMMIT);
	assert(postcard_is(0x31));
	puts("toss paths: a cut before the commit puts the postcard back in its slot");

	toss_cut(CUT_AFTER_COMMIT);
	begin();
	assert(!bb_save_exists(SLOT) && bb_save_deleted(false));
	assert(bb_save_end(false));
	puts("toss paths: a cut after the commit finishes the Toss; the postcard is in the game's Backups");

	begin();
	assert(bb_save_deleted(true));               /* Undo */
	assert(bb_save_end(false));
	assert(postcard_is(0x31));
	puts("toss paths: Undo puts the tossed postcard back");
	return 0;
}
