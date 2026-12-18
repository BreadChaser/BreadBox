// Host tests: make a fresh directory under $TMPDIR (tools/build/host-tests.sh gives
// each group its own), or /tmp when TMPDIR is unset. Returns buf, or NULL.
#ifndef TEST_TMPDIR_H
#define TEST_TMPDIR_H
#include <stdio.h>
#include <stdlib.h>
static inline const char *test_tmp_base(void)
{
	const char *base = getenv("TMPDIR");
	return base && *base ? base : "/tmp";
}
static inline char *test_mkdtemp(char *buf, size_t size, const char *stem)
{
	if ((size_t)snprintf(buf, size, "%s/%s-XXXXXX", test_tmp_base(), stem) >= size)
		return NULL;
	return mkdtemp(buf);
}
/* Remove a test's own directory tree, never a shell command (a cut-off command line once removed the whole run's
 * temp folder). Only paths under the test base are removed. Define TEST_TMPDIR_RMTREE (and _GNU_SOURCE) first. */
#ifdef TEST_TMPDIR_RMTREE
#include <ftw.h>
#include <string.h>
#include <unistd.h>
static inline int test_rm_one(const char *path, const struct stat *st, int flag, struct FTW *ftw)
{
	(void)st; (void)ftw;
	return flag == FTW_DP || flag == FTW_D ? rmdir(path) : unlink(path);
}
static inline int test_rmtree(const char *dir)
{
	const char *base = test_tmp_base();
	size_t n = strlen(base);
	if (strncmp(dir, base, n) || dir[n] != '/' || strstr(dir, "/.."))
		return -1;
	return nftw(dir, test_rm_one, 16, FTW_DEPTH | FTW_PHYS);
}
#endif
#endif
