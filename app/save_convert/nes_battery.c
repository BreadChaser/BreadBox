#include "nes_battery.h"

bb_sc_status bb_sc_nes_plan(const uint8_t *input, size_t length, bb_sc_plan *plan)
{
    if (length != BB_SC_NES_BYTES)
        return BB_SC_SIZE;
    plan->ram = input;
    plan->ram_bytes = plan->battery_bytes = BB_SC_NES_BYTES;
    return BB_SC_OK;
}
