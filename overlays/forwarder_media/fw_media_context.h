#pragma once

#include <stddef.h>

#ifdef BB_FORWARDER_MEDIA_OVERLAY_BUILD
#include "bb_forwarder_media_overlay.h"
extern const bb_forwarder_media_platform *bb_fw_media_io;
#define FW_ALLOC(n) (bb_fw_media_io->alloc(n))
#define FW_FREE(p) (bb_fw_media_io->dealloc(p))
#define FW_FORMAT (bb_fw_media_io->format)
#else
#include <stdio.h>
#include <stdlib.h>
#define FW_ALLOC(n) malloc(n)
#define FW_FREE(p) free(p)
#define FW_FORMAT snprintf
#endif
