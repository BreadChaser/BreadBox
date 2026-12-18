#ifndef BB_IMPORT_METADATA_NES_H
#define BB_IMPORT_METADATA_NES_H

#include "save_convert.h"

/* Pass the 16-byte iNES header. On failure, options is untouched. */
bb_sc_status bb_sc_nes_import_options(const void *header, size_t header_bytes,
                                      bb_sc_options *options);

#endif
