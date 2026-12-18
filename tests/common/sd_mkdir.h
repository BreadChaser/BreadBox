#pragma once
#include <errno.h>
#include <string.h>
#include <sys/stat.h>

/* Linux uses a directory to stand in for the mounted volume. Only fixture setup
 * may create that directory. libctru does not report EEXIST for the bare device. */
int __real_mkdir(const char *, mode_t);
static inline int test_sd_mkdir(const char *path, mode_t mode)
{
	if (!strcmp(path, "sdmc:")) {
		errno = EINVAL;
		return -1;
	}
	return __real_mkdir(path, mode);
}
