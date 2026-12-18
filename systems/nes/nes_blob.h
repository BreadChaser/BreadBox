/* QuickNES's loadable image. GPL-2.0-or-later. */
#ifndef BB_NES_BLOB_H
#define BB_NES_BLOB_H
#include <stdbool.h>
#include <stddef.h>

bool bb_nes_blob_load(char *error, size_t cap);
void bb_nes_blob_unload(void);
#endif
