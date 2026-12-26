/* Runtime loader for the Nintendo DS image (romfs:/cores/nds.bin). GPL-2.0-or-later. */
#ifndef BB_NDS_BLOB_H
#define BB_NDS_BLOB_H
#include <stdbool.h>
#include <stddef.h>
#include "core_blob.h"

bool bb_nds_blob_load(char *error, size_t cap);
void bb_nds_blob_unload(void);
bool bb_nds_api_attach(const bb_core_blob_header *h);
void bb_nds_api_detach(void);
extern const void *const *bb_nds_core_fns;
#endif
