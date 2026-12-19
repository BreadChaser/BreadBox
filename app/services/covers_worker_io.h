/* App-owned state and I/O borrowed by the boot-loaded cover worker. */
#pragma once
#include "covers_activity.h"
#include "box_fallback.h"

#undef curl_easy_setopt
#undef curl_easy_getinfo

typedef struct bb_cover_worker_io {
#define COVER_PORT(fn) __typeof__(&fn) fn;
#include "covers_worker_io.inc"
#undef COVER_PORT
} bb_cover_worker_io;

void covers_worker_bind(void);
