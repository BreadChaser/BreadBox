#ifndef BB_IMPORT_METADATA_GB_H
#define BB_IMPORT_METADATA_GB_H

#include "save_convert.h"

typedef struct {
    bb_sc_options options;
    bool has_battery;
    bool has_rtc; /* Cartridge hardware. HuC3 clock conversion is unsupported. */
} bb_sc_gb_metadata;

/* Pass ROM header bytes 0x147 and 0x149. On failure, metadata is untouched. */
bb_sc_status bb_sc_gb_import_metadata(uint8_t cartridge_type, uint8_t ram_size_code,
                                     bb_sc_gb_metadata *metadata);

#endif
