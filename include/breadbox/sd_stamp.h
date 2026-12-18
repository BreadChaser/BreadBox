/* The SD card's own modification time of a file (the FAT entry; stat's time is not reliable on the 3DS). */
#ifndef BB_SD_STAMP_H
#define BB_SD_STAMP_H
#include <stdint.h>
#include <sys/stat.h>
#ifdef __3DS__
#include <3ds.h>
#endif

static inline uint64_t sd_stamp(const char *path, const struct stat *st)
{
#ifdef __3DS__
	uint64_t stamp = 0;
	if (R_SUCCEEDED(archive_getmtime(path, &stamp)) && stamp) return stamp;
#endif
	(void)path;
#ifdef __linux__
	return (uint64_t)st->st_mtime * 1000000000 + st->st_mtim.tv_nsec;
#else
	return st->st_mtime;
#endif
}

/* Strict SD card modification stamp for resync fast-path caching: on 3DS uses archive_getmtime ONLY
 * (never falls back to newlib st_mtime); returns 0 when unavailable or zero, forcing a full hash. */
static inline uint64_t sd_stamp_strict(const char *path, const struct stat *st)
{
#ifdef __3DS__
	(void)st;
	uint64_t stamp = 0;
	return R_SUCCEEDED(archive_getmtime(path, &stamp)) ? stamp : 0;
#else
	(void)path;
#ifdef __linux__
	if (!st || (st->st_mtime <= 0 && st->st_mtim.tv_nsec == 0)) return 0;
	return (uint64_t)st->st_mtime * 1000000000ull + (uint64_t)st->st_mtim.tv_nsec;
#else
	return st && st->st_mtime > 0 ? (uint64_t)st->st_mtime : 0;
#endif
#endif
}
#endif
