#ifndef GBA_SD_STAMP_H
#define GBA_SD_STAMP_H

#include <stdint.h>
#include <sys/stat.h>
#ifdef __3DS__
#include <3ds.h>
#endif

static inline uint64_t gba_sd_stamp(const char *path, const struct stat *st)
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

static inline time_t gba_sd_date(uint64_t stamp)
{
#if defined(__linux__) && !defined(__3DS__)
    return (time_t)(stamp / 1000000000);
#else
    return (time_t)stamp;
#endif
}
#endif
