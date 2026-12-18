#include "import_refusals.h"

bb_sc_refusal bb_sc_import_refusal(bb_sc_status status, size_t input_bytes)
{
    switch (status) {
    case BB_SC_OK:
        return BB_SC_REFUSAL_NONE;
    case BB_SC_SIZE:
        return input_bytes > BB_SC_MAX_INPUT_BYTES ? BB_SC_REFUSAL_TOO_LARGE :
                                                     BB_SC_REFUSAL_WRONG_SIZE;
    case BB_SC_OUTPUT_TOO_SMALL:
        return BB_SC_REFUSAL_TOO_LARGE;
    case BB_SC_WRONG_CHIP:
    case BB_SC_WRONG_CLOCK:
        return BB_SC_REFUSAL_WRONG_CHIP;
    case BB_SC_HEADER:
    case BB_SC_CHECKSUM:
    case BB_SC_PADDING:
    case BB_SC_CLOCK_DATA:
    case BB_SC_PS1_DAMAGED:
        return BB_SC_REFUSAL_DAMAGED;
    case BB_SC_PS1_ONLY_OTHER_GAMES:
    case BB_SC_PS1_NO_RECOGNIZABLE_SAVES:
        return BB_SC_REFUSAL_CARD_OWNER;
    case BB_SC_NO_BATTERY:
        return BB_SC_REFUSAL_NO_BATTERY;
    case BB_SC_AMBIGUOUS:
    case BB_SC_ARGUMENT:
    case BB_SC_UNSUPPORTED:
    case BB_SC_CLOCK_UNREPRESENTABLE:
    case BB_SC_NEED_UTC_OFFSET:
    case BB_SC_NEED_REFERENCE_TIME:
    case BB_SC_OVERLAP:
    case BB_SC_STATUS_COUNT:
        return BB_SC_REFUSAL_UNSUPPORTED;
    }
    return BB_SC_REFUSAL_UNSUPPORTED;
}
