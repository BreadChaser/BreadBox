/* Suites with their own I/O counters call the same stand-in after counting. */
#include "sd_mkdir.h"

int __wrap_mkdir(const char *path, mode_t mode)
{
	return test_sd_mkdir(path, mode);
}
