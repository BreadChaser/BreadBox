#include "ps1_card_owner.h"
#include "save_convert_internal.h"

#include <string.h>

enum {
    FRAME_BYTES = 128, BLOCK_COUNT = 15,
    LIVE_FIRST = 0x51, LIVE_LINK = 0x52, LIVE_LAST = 0x53,
    FREE_BLOCK = 0xa0, DELETED_LAST = 0xa3, END_OF_CHAIN = 0xffff
};

static unsigned next_block(const uint8_t *frame)
{
    return frame[8] | (unsigned)frame[9] << 8;
}

static bool live_chain(const uint8_t *directory, unsigned first, unsigned *used)
{
    unsigned block = first;
    do {
        unsigned bit = 1u << block;
        if (*used & bit) return false;
        *used |= bit;
        const uint8_t *frame = directory + block * FRAME_BYTES;
        unsigned next = next_block(frame);
        if (block != first && frame[0] != (next == END_OF_CHAIN ? LIVE_LAST : LIVE_LINK))
            return false;
        if (next == END_OF_CHAIN) return true;
        block = next;
    } while (block < BLOCK_COUNT);
    return false;
}

/* saveid.c:513-528,617-645 normalizes IDs to four uppercase letters and
 * five digits. The directory puts a region prefix before the serial. */
static bool normalize_serial(const uint8_t *serial, bool directory, char normalized[10])
{
    if (!serial) return false;
    for (unsigned i = 0; i < 9; ++i) {
        if (i == 4) {
            if (directory && *serial != '-') return false;
            if (*serial == '-') ++serial;
        }
        unsigned c = *serial++;
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        if (i < 4 ? c < 'A' || c > 'Z' : c < '0' || c > '9')
            return false;
        normalized[i] = (char)c;
    }
    normalized[9] = 0;
    return (directory || !*serial) && strcmp(normalized, "SLUS99999") != 0;
}

bb_sc_status bb_sc_ps1_card_owner(const void *card, size_t card_bytes,
                                 const char *const *serials, size_t serial_count)
{
    bb_sc_plan plan;
    if (!card || bb_sc_ps1_plan(card, card_bytes, BB_SC_PS1_RAW, &plan) != BB_SC_OK)
        return BB_SC_PS1_DAMAGED;

    const uint8_t *directory = plan.ram + FRAME_BYTES;
    unsigned used = 0, live = 0;
    bool found = false, matched = false;
    for (unsigned i = 0; i < BLOCK_COUNT; ++i) {
        const uint8_t *frame = directory + i * FRAME_BYTES;
        unsigned state = frame[0];
        if (state >= FREE_BLOCK && state <= DELETED_LAST) continue;
        if (state < LIVE_FIRST || state > LIVE_LAST) return BB_SC_PS1_DAMAGED;
        live |= 1u << i;
        if (state != LIVE_FIRST) continue;
        if (!live_chain(directory, i, &used)) return BB_SC_PS1_DAMAGED;

        char code[10];
        if (frame[10] != 'B' || (frame[11] != 'A' && frame[11] != 'E' && frame[11] != 'I') ||
            !normalize_serial(frame + 12, true, code))
            continue;
        found = true;
        for (size_t j = 0; serials && !matched && j < serial_count; ++j) {
            char wanted[10];
            if (normalize_serial((const uint8_t *)serials[j], false, wanted))
                matched = strcmp(code, wanted) == 0;
        }
    }
    if (used != live) return BB_SC_PS1_DAMAGED;
    if (matched) return BB_SC_PS1_HAS_THIS_GAME;
    return found ? BB_SC_PS1_ONLY_OTHER_GAMES : BB_SC_PS1_NO_RECOGNIZABLE_SAVES;
}
