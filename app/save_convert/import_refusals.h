#ifndef BB_IMPORT_REFUSALS_H
#define BB_IMPORT_REFUSALS_H

#include "save_convert.h"

typedef enum {
    BB_SC_REFUSAL_NONE = 0,
    BB_SC_REFUSAL_WRONG_SIZE = 1,
    BB_SC_REFUSAL_WRONG_CHIP = 2,
    BB_SC_REFUSAL_DAMAGED = 3,
    BB_SC_REFUSAL_CARD_OWNER = 4,
    BB_SC_REFUSAL_NO_BATTERY = 5,
    BB_SC_REFUSAL_UNSUPPORTED = 6,
    BB_SC_REFUSAL_TOO_LARGE = 7
} bb_sc_refusal;

/* Pass the source length for a converter result, or zero for a metadata or
 * ownership result. The length distinguishes the converter's size limit. */
bb_sc_refusal bb_sc_import_refusal(bb_sc_status status, size_t input_bytes);

#endif
