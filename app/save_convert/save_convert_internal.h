#ifndef BB_SAVE_CONVERT_INTERNAL_H
#define BB_SAVE_CONVERT_INTERNAL_H

#include "save_convert.h"

typedef struct {
    const uint8_t *ram;
    size_t ram_bytes;
    size_t battery_bytes;
    uint8_t clock[BB_SC_GB_RTC_BYTES];
    size_t rtc_bytes;
    bb_sc_vc_record vc;
} bb_sc_plan;

uint32_t bb_sc_read32(const uint8_t *bytes);
uint64_t bb_sc_read64(const uint8_t *bytes);
void bb_sc_write32(uint8_t *bytes, uint32_t value);
void bb_sc_write64(uint8_t *bytes, uint64_t value);
void bb_sc_finish_clock(bb_sc_plan *plan, const char magic[8], size_t payload_bytes);
bool bb_sc_is_filled(const uint8_t *bytes, size_t length, uint8_t value);
bb_sc_status bb_sc_ps1_plan(const uint8_t *input, size_t length, bb_sc_format format, bb_sc_plan *plan);
bb_sc_status bb_sc_gba_plan(const bb_sc_options *options, const uint8_t *input,
                           size_t length, bb_sc_format format, bb_sc_plan *plan);
bb_sc_status bb_sc_gb_plan(const bb_sc_options *options, const uint8_t *input,
                          size_t length, bb_sc_format format, bb_sc_plan *plan);

#endif
