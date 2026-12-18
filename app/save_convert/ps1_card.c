#include "save_convert_internal.h"

#include <string.h>

bb_sc_status bb_sc_ps1_plan(const uint8_t *input, size_t length, bb_sc_format format, bb_sc_plan *plan)
{
    static const struct {
        size_t prefix;
        const char *magic;
        size_t magic_bytes;
    } wrapper[] = {
        [BB_SC_PS1_RAW] = {0, "MC", 2},
        [BB_SC_PS1_GME] = {3904, "123-456-STD", 11},
        [BB_SC_PS1_VGS] = {64, "VgsM", 4},
        [BB_SC_PS1_VMP] = {128, "\0PMV", 4}
    };

    size_t prefix = wrapper[format].prefix;
    if (length != BB_SC_CARD_BYTES + prefix)
        return BB_SC_SIZE;
    if (memcmp(input, wrapper[format].magic, wrapper[format].magic_bytes) ||
        (format == BB_SC_PS1_VMP && bb_sc_read32(input + 4) != prefix))
        return BB_SC_HEADER;

    const uint8_t *card = input + prefix;
    if (card[0] != 'M' || card[1] != 'C') return BB_SC_HEADER;
    for (size_t frame = 0; frame < 16 * 128; frame += 128) {
        uint8_t checksum = 0;
        for (size_t i = 0; i < 127; ++i)
            checksum ^= card[frame + i];
        if (checksum != card[frame + 127]) return BB_SC_CHECKSUM;
    }
    plan->ram = card;
    plan->ram_bytes = plan->battery_bytes = BB_SC_CARD_BYTES;
    return BB_SC_OK;
}
