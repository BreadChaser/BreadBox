#include "../../app/save_convert/import_metadata_nes.h"

#include "../../systems/nes/nes_header.h"

bb_sc_status bb_sc_nes_import_options(const void *header, size_t header_bytes,
                                      bb_sc_options *options)
{
    bb_nes_header rom;
    if (!options) return BB_SC_ARGUMENT;
    /* The caller supplies the header alone. Check its fields against the
     * same ROM size ceiling used by the loader. */
    if (header_bytes != BB_NES_HEADER_BYTES ||
        !bb_nes_header_read(header, header_bytes, BB_NES_MAX_FILE_BYTES, &rom))
        return BB_SC_HEADER;
    if (!(rom.flags6 & 2)) return BB_SC_NO_BATTERY;
    *options = (bb_sc_options){.target = BB_SC_NES, .ram_bytes = BB_SC_NES_BYTES};
    return BB_SC_OK;
}
