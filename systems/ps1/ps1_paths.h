#pragma once
#include "bb_paths.h"

#define BBP_M3U_DIR        BBP_CACHE_DIR "/m3u"
#define BBP_M3U_FMT             BBP_M3U_DIR "/%s.m3u"
#define BBP_M3U_HASH_FMT        BBP_M3U_DIR "/%s %08lx.m3u"
#define BBP_VRAM_FILE           BBP_DEV_FILE("vram.bin")

int ps1_format_progress(char *out, size_t cap, const char *fmt, ...)
	__attribute__((format(printf, 3, 4)));
