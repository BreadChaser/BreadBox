/* Regression test: sidecar metadata writes (.time, .thm) overwrite directly
 * in one open without .tmp/.bak stat/rename/remove storms, while readers
 * reject truncated or mismatched sidecars cleanly. */
#define _GNU_SOURCE
#include "bb_save.h"
#include "bb_state_disk.h"
#include "safefile.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../common/test_tmpdir.h"

static struct {
	unsigned opens, stats, renames, removes, unbuf;
} io;
static bool counting;

FILE *__real_fopen(const char *, const char *);
FILE *__wrap_fopen(const char *p, const char *m)
{
	if (counting) io.opens++;
	return __real_fopen(p, m);
}

int __real_stat(const char *, struct stat *);
int __wrap_stat(const char *p, struct stat *st)
{
	if (counting) io.stats++;
	return __real_stat(p, st);
}

int __real_rename(const char *, const char *);
int __wrap_rename(const char *a, const char *b)
{
	if (counting) io.renames++;
	return __real_rename(a, b);
}

int __real_remove(const char *);
int __wrap_remove(const char *p)
{
	if (counting) io.removes++;
	return __real_remove(p);
}

int __real_setvbuf(FILE *, char *, int, size_t);
int __wrap_setvbuf(FILE *f, char *buf, int mode, size_t size)
{
	if (counting && !buf && mode == _IONBF && size == 0) io.unbuf++;
	return __real_setvbuf(f, buf, mode, size);
}

void log_printf(const char *fmt, ...) { (void)fmt; }
void bb_save_settle(void) {}

int main(void)
{
	char tmp[4096];
	assert(test_mkdtemp(tmp, sizeof tmp, "sf-sidecar") && !chdir(tmp));

	/* 1. Initial and overwrite .time writes: 1 fopen, 0 stat, 0 rename, 0 remove. */
	assert(bb_save_time_write("game.state10", 0x11223344u, 1797000100u));
	assert(bb_state_read_stamp("game.state10", 0x11223344u) == 1797000100u);
	memset(&io, 0, sizeof io);
	counting = true;
	assert(bb_save_time_write("game.state10", 0x55667788u, 1797000200u));
	counting = false;
	assert(io.opens == 1 && io.stats == 0 && io.renames == 0 && io.removes == 0);
	assert(bb_state_read_stamp("game.state10", 0x55667788u) == 1797000200u);
	assert(bb_state_read_stamp("game.state10", 0x11223344u) == 0);
	assert(access("game.state10.time.bak", F_OK) != 0);
	assert(access("game.state10.time.tmp", F_OK) != 0);

	/* Truncated or overlong .time (simulated power cut) is ignored cleanly. */
	FILE *f = fopen("game.state10.time", "wb");
	assert(f && fwrite("1234", 1, 4, f) == 4 && !fclose(f));
	assert(bb_state_read_stamp("game.state10", 0x55667788u) == 0);
	uint32_t over[3] = { 0x55667788u, 1797000200u, 99u };
	f = fopen("game.state10.time", "wb");
	assert(f && fwrite(over, 1, sizeof over, f) == sizeof over && !fclose(f));
	assert(bb_state_read_stamp("game.state10", 0x55667788u) == 0);

	/* 2. Overwriting a 77 KiB .thm sidecar: 1 fopen, 0 stat, 0 rename, 0 remove, 1 unbuffered stream. */
	enum { THM_BYTES = 24 + 240 * 160 * 2 };
	unsigned char *thm = malloc(THM_BYTES);
	assert(thm);
	for (unsigned i = 0; i < THM_BYTES; i++) thm[i] = (unsigned char)(i * 17 + 3);
	assert(safe_write_sidecar("game.state10.thm", thm, THM_BYTES));
	for (unsigned i = 0; i < THM_BYTES; i++) thm[i] ^= 0x5a;
	memset(&io, 0, sizeof io);
	counting = true;
	assert(safe_write_sidecar("game.state10.thm", thm, THM_BYTES));
	counting = false;
	assert(io.opens == 1 && io.stats == 0 && io.renames == 0 && io.removes == 0 && io.unbuf == 1);
	assert(safe_verify("game.state10.thm", thm, THM_BYTES));
	assert(access("game.state10.thm.bak", F_OK) != 0);
	assert(access("game.state10.thm.tmp", F_OK) != 0);
	free(thm);

	puts("sidecar_requests: PASS");
	return 0;
}
