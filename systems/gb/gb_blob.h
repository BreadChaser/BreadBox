/* The Game Boy core's loadable image (gb_blob.c). GPL-2.0-or-later. */
#ifndef BB_GB_BLOB_H
#define BB_GB_BLOB_H
#include <stdbool.h>
#include <stddef.h>
#include "core_blob.h"

/* The loaded image's header, NULL when none is loaded (the generated entry wrappers call nothing then). */
extern const bb_core_blob_header *bb_gb_blob;
/* Inside a claimed session: copies the image into the arena and checks it; false with the reason in error. */
bool bb_gb_blob_load(char *error, size_t cap);
/* After the runner has closed the core (its destructors have run). */
void bb_gb_blob_unload(void);
#endif
