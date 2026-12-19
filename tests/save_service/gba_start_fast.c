#define _POSIX_C_SOURCE 200809L
#include "config_scope.h"
#include "history.h"
#include "postcard_files.h"
#include "safefile.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

extern int __real_stat(const char *, struct stat *);
extern FILE *__real_fopen(const char *, const char *);
void log_printf(const char *fmt, ...) { (void)fmt; }
bool breadbox_import_busy(void) { return false; }

static bool count_io;
static unsigned stat_total;
static unsigned stat_preflight_extra;
static unsigned stat_sidecar_other;
static unsigned stat_backup_thm;
static unsigned stat_backup_time;
static const char *fail_fopen_suffix;
static int fail_fopen_errno;

static bool ends_with(const char *s, const char *suf)
{
	size_t n = strlen(s), m = strlen(suf);
	return n >= m && !strcmp(s + n - m, suf);
}

int __wrap_stat(const char *path, struct stat *st)
{
	if (count_io && path) {
		stat_total++;
		if (ends_with(path, ".rep") || ends_with(path, ".thm.rep") || ends_with(path, ".time.rep"))
			stat_preflight_extra++;
		if (ends_with(path, ".thm.bak") || ends_with(path, ".thm.tmp") ||
		    ends_with(path, ".time.bak") || ends_with(path, ".time.tmp"))
			stat_sidecar_other++;
		if (strstr(path, "history/") && ends_with(path, ".thm"))
			stat_backup_thm++;
		if (strstr(path, "history/") && ends_with(path, ".time"))
			stat_backup_time++;
	}
	return __real_stat(path, st);
}

FILE *__wrap_fopen(const char *path, const char *mode)
{
	if (fail_fopen_suffix && path && ends_with(path, fail_fopen_suffix)) {
		errno = fail_fopen_errno;
		return NULL;
	}
	return __real_fopen(path, mode);
}

static void fresh_dir(const char *top, const char *name)
{
	assert(!chdir(top) && !mkdir(name, 0777) && !chdir(name));
	history_set_root("history");
	history_session_begin(false, NULL);
}

static void write_bytes(const char *path, const void *buf, size_t n)
{
	FILE *f = __real_fopen(path, "wb");
	assert(f && fwrite(buf, 1, n, f) == n && !fclose(f));
}

typedef struct { uint32_t tag, when; } test_sidecar;

static safe_name_t match_sidecar(const void *state, const char *suffix, FILE *file, time_t *when)
{
	(void)suffix;
	uint32_t expected;
	memcpy(&expected, state, sizeof(expected));
	test_sidecar rec;
	if (fread(&rec, 1, sizeof(rec), file) != sizeof(rec) || fgetc(file) != EOF || ferror(file))
		return SAFE_NAME_ABSENT;
	if (rec.tag != expected) return SAFE_NAME_ABSENT;
	if (when) *when = (time_t)rec.when;
	return SAFE_NAME_PRESENT;
}

static bool state_ok(const void *p, size_t n)
{
	uint32_t tag;
	if (n != 64) return false;
	memcpy(&tag, p, sizeof(tag));
	return tag == 0x4d455452u;
}

static void test_postcard_archive_fast(const char *top)
{
	fresh_dir(top, "postcard-keep-live");
	unsigned char state[64];
	memset(state, 0x22, sizeof(state));
	uint32_t tag = 0x4d455452u;
	memcpy(state, &tag, sizeof(tag));
	test_sidecar sc_good = { .tag = tag, .when = 1797389463u };
	test_sidecar sc_old = { .tag = 0x11111111u, .when = 1797380000u };

	write_bytes("Continue.state", state, sizeof(state));
	write_bytes("Continue.state.bak", state, sizeof(state));
	write_bytes("Continue.state.thm", &sc_good, sizeof(sc_good));
	write_bytes("Continue.state.thm.bak", &sc_old, sizeof(sc_old));
	write_bytes("Continue.state.time", &sc_good, sizeof(sc_good));
	write_bytes("Continue.state.time.bak", &sc_old, sizeof(sc_old));

	const safe_format_t fmt = { .size = sizeof(state), .deep = state_ok };
	const postcard_metadata meta = { .sidecar_matches = match_sidecar };

	/* Keep-live archive path (remove_slot == false, shared by GBA/GB/NES Play-from-postcard and PS1 slots):
	 * no preflight, no safe_candidates on matching primary sidecars, <=1 stat per backup sidecar target. */
	stat_total = stat_preflight_extra = stat_sidecar_other = stat_backup_thm = stat_backup_time = 0;
	count_io = true;
	postcard_change c = postcard_archive("Continue.state", &fmt, "Metroid Fusion (USA)", ".state10", HIST_START, &meta, false);
	count_io = false;
	assert(c.result == POSTCARD_KEPT && c.entry.thumb);
	assert(stat_preflight_extra == 0);
	assert(stat_sidecar_other == 0);
	/* history_next stats .thm once + copy_bytes stats .thm once => <= 2; .time only statted once in copy_bytes! */
	assert(stat_backup_thm <= 2);
	assert(stat_backup_time == 1);
	assert(safe_verify("Continue.state", state, sizeof(state)));
	assert(safe_verify(c.entry.path, state, sizeof(state)));
	char thm[620], stamp[620];
	snprintf(thm, sizeof(thm), "%s.thm", c.entry.path);
	snprintf(stamp, sizeof(stamp), "%s.time", c.entry.path);
	assert(safe_verify(thm, &sc_good, sizeof(sc_good)));
	assert(safe_verify(stamp, &sc_good, sizeof(sc_good)));

	/* Fallback when primary .time is absent and .time.bak matches. */
	fresh_dir(top, "postcard-sidecar-fallback");
	write_bytes("Continue.state", state, sizeof(state));
	write_bytes("Continue.state.thm", &sc_good, sizeof(sc_good));
	write_bytes("Continue.state.time.bak", &sc_good, sizeof(sc_good));
	c = postcard_archive("Continue.state", &fmt, "Metroid Fusion (USA)", ".state10", HIST_START, &meta, false);
	assert(c.result == POSTCARD_KEPT && c.entry.thumb);
	snprintf(stamp, sizeof(stamp), "%s.time", c.entry.path);
	assert(safe_verify(stamp, &sc_good, sizeof(sc_good)));

	/* Non-ENOENT error opening primary .time fails closed. */
	fresh_dir(top, "postcard-sidecar-eio");
	write_bytes("Continue.state", state, sizeof(state));
	write_bytes("Continue.state.time", &sc_good, sizeof(sc_good));
	fail_fopen_suffix = "Continue.state.time";
	fail_fopen_errno = EIO;
	c = postcard_archive("Continue.state", &fmt, "Metroid Fusion (USA)", ".state10", HIST_START, &meta, false);
	fail_fopen_suffix = NULL;
	assert(c.result == POSTCARD_READ_FAILED);
}

static bool parse_kv(FILE *f, void *data)
{
	int *seen = data;
	char buf[64];
	while (fgets(buf, sizeof(buf), f))
		if (!strncmp(buf, "smoothing=1", 11)) *seen = 1;
	return true;
}

static void test_scope_no_double_stat(const char *top)
{
	fresh_dir(top, "scope-absent");
	int seen = 0;

	/* Absent Settings.ini + Settings.ini.bak: 0 stat() calls after fopen() ENOENT. */
	stat_total = 0;
	count_io = true;
	assert(bb_scope_load("Settings.ini", parse_kv, &seen) == BB_SCOPE_MISSING);
	count_io = false;
	assert(stat_total == 0 && seen == 0);

	/* Non-ENOENT fopen() failure fails closed as BB_SCOPE_UNREADABLE. */
	fail_fopen_suffix = "Settings.ini";
	fail_fopen_errno = EIO;
	assert(bb_scope_load("Settings.ini", parse_kv, &seen) == BB_SCOPE_UNREADABLE);
	fail_fopen_suffix = NULL;

	/* Backup recovery still reads Settings.ini.bak cleanly when primary is absent. */
	write_bytes("Settings.ini.bak", "smoothing=1\n", 12);
	assert(bb_scope_load("Settings.ini", parse_kv, &seen) == BB_SCOPE_READ && seen == 1);
}

int main(int argc, char **argv)
{
	assert(argc == 2);
	test_postcard_archive_fast(argv[1]);
	test_scope_no_double_stat(argv[1]);
	puts("Start/postcard cuts B+C (keep_live postcard archive fast path, absent scope no double stat): PASS");
	return 0;
}
