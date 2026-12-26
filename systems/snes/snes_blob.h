/* Runtime loader for the experimental SNES core. GPL-2.0-or-later. */
#ifndef BB_SNES_BLOB_H
#define BB_SNES_BLOB_H

#include <stdbool.h>
#include <stddef.h>

bool bb_snes_emulator_test(void);
bool bb_snes_blob_load(char *error, size_t cap);
void bb_snes_blob_unload(void);
void *bb_snes_linear_alloc(size_t bytes);
void bb_snes_linear_free(void *ptr);

#endif
