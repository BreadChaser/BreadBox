#include "save_convert_internal.h"
#include "nes_battery.h"

#include <string.h>
#ifdef BB_SAVE_SLOTS_IMAGE
#include "save_slots_overlay.h"
#else
#include <zlib.h>
#endif

_Static_assert(BB_SC_FORMAT_COUNT <= 32, "candidate mask must fit");

uint32_t bb_sc_read32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
           (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
}

uint64_t bb_sc_read64(const uint8_t *bytes)
{
    return bb_sc_read32(bytes) | (uint64_t)bb_sc_read32(bytes + 4) << 32;
}

void bb_sc_write32(uint8_t *bytes, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i)
        bytes[i] = (uint8_t)(value >> (8 * i));
}

void bb_sc_write64(uint8_t *bytes, uint64_t value)
{
    bb_sc_write32(bytes, (uint32_t)value);
    bb_sc_write32(bytes + 4, (uint32_t)(value >> 32));
}

void bb_sc_finish_clock(bb_sc_plan *plan, const char magic[8], size_t payload_bytes)
{
    memcpy(plan->clock, magic, 8);
    size_t crc_offset = 8 + payload_bytes;
#ifdef BB_SAVE_SLOTS_IMAGE
    uint32_t crc;
    uint64_t fnv;
    bb_save_slots_io->hash_mem(plan->clock, crc_offset, &crc, &fnv);
#else
    uint32_t crc = (uint32_t)crc32(0, plan->clock, (uInt)crc_offset);
#endif
    bb_sc_write32(plan->clock + crc_offset, crc);
    plan->rtc_bytes = crc_offset + 4;
}

bool bb_sc_is_filled(const uint8_t *bytes, size_t length, uint8_t value)
{
    for (size_t i = 0; i < length; ++i)
        if (bytes[i] != value) return false;
    return true;
}

static bool valid_options(const bb_sc_options *options)
{
    size_t bytes = options->ram_bytes;
    if (options->target != BB_SC_GBA && (options->gba_has_rtc || options->have_utc_offset))
        return false;
    if (options->clock_only && options->target != BB_SC_GB_MBC3)
        return false;
    if (options->have_utc_offset && (options->utc_offset_minutes < -14 * 60 ||
                                     options->utc_offset_minutes > 14 * 60))
        return false;
    if (options->reference_time > INT64_MAX) return false;
    switch (options->target) {
    case BB_SC_NES:
        return bytes == BB_SC_NES_BYTES;
    case BB_SC_PS1:
        return bytes == 0;
    case BB_SC_GBA:
        return bytes == 512 || bytes == 8192 || bytes == 32768 ||
               bytes == 65536 || bytes == BB_SC_GBA_BYTES;
    case BB_SC_GB_MBC2:
        return bytes == 512;
    case BB_SC_GB_MBC3:
        if (!bytes) return true;
        /* Fall through to the supported Gambatte bank counts. */
        /* fall through */
    case BB_SC_GB:
        return bytes == 2048 || bytes == 8192 || bytes == 32768 || bytes == 65536 || bytes == 131072;
    default:
        return false;
    }
}

static bb_sc_status plan_format(const bb_sc_options *options, const uint8_t *input,
                                size_t length, bb_sc_format format, bb_sc_plan *plan)
{
    if (format >= BB_SC_PS1_RAW && format <= BB_SC_PS1_VMP)
        return options->target == BB_SC_PS1 ?
               bb_sc_ps1_plan(input, length, format, plan) : BB_SC_UNSUPPORTED;
    if (format >= BB_SC_GBA_RAW && format <= BB_SC_GBA_VC_SECOND)
        return options->target == BB_SC_GBA ?
               bb_sc_gba_plan(options, input, length, format, plan) : BB_SC_UNSUPPORTED;
    if (format == BB_SC_NES_RAW)
        return options->target == BB_SC_NES ?
               bb_sc_nes_plan(input, length, plan) : BB_SC_UNSUPPORTED;
    if (format >= BB_SC_GB_RAW && format <= BB_SC_GB_SAMEBOY_RTC_X86 &&
        options->target >= BB_SC_GB && options->target <= BB_SC_GB_MBC3)
        return bb_sc_gb_plan(options, input, length, format, plan);
    return BB_SC_UNSUPPORTED;
}

static bool needs_context(bb_sc_status status)
{
    return status == BB_SC_NEED_UTC_OFFSET || status == BB_SC_NEED_REFERENCE_TIME;
}

static bb_sc_result inspect(const bb_sc_options *options, const void *input, size_t length,
                            bb_sc_format requested, bb_sc_plan *plan)
{
    bb_sc_result result = {.status = BB_SC_ARGUMENT};
    if (!options || !input || !valid_options(options) ||
        (unsigned)requested >= BB_SC_FORMAT_COUNT)
        return result;
    if (length > BB_SC_MAX_INPUT_BYTES) {
        result.status = BB_SC_SIZE;
        return result;
    }

    if (requested != BB_SC_AUTO) {
        result.status = plan_format(options, input, length, requested, plan);
        result.format = requested;
        if (result.status == BB_SC_OK || needs_context(result.status)) {
            result.candidates = BB_SC_CANDIDATE(requested);
            if (requested == BB_SC_GBA_VC || requested == BB_SC_GBA_VC_SECOND)
                result.vc[requested - BB_SC_GBA_VC] = plan->vc;
        }
    } else {
        result.status = BB_SC_SIZE;
        for (bb_sc_format f = BB_SC_PS1_RAW; f < BB_SC_FORMAT_COUNT; ++f) {
            bb_sc_plan candidate = {0};
            bb_sc_status status = plan_format(options, input, length, f, &candidate);
            if (status == BB_SC_OK || needs_context(status)) {
                result.candidates |= BB_SC_CANDIDATE(f);
                if (f == BB_SC_GBA_VC || f == BB_SC_GBA_VC_SECOND)
                    result.vc[f - BB_SC_GBA_VC] = candidate.vc;
                if (!result.format) {
                    result.format = f;
                    result.status = status;
                    *plan = candidate;
                }
            } else if (!result.candidates && status > BB_SC_SIZE && status > result.status) {
                result.status = status;
            }
        }
        if (result.candidates & (result.candidates - 1)) {
            result.format = BB_SC_AUTO;
            result.status = BB_SC_AMBIGUOUS;
        }
    }
    if (result.status == BB_SC_OK || needs_context(result.status)) {
        result.battery_bytes = plan->battery_bytes;
        result.rtc_bytes = plan->rtc_bytes;
    }
    return result;
}

bb_sc_result bb_save_convert_detect(const bb_sc_options *options, const void *input, size_t input_bytes)
{
    bb_sc_plan plan = {0};
    return inspect(options, input, input_bytes, BB_SC_AUTO, &plan);
}

static bool overlaps(const void *a, size_t n, const void *b, size_t m)
{
    if (!n || !m) return false;
    uintptr_t x = (uintptr_t)a, y = (uintptr_t)b;
    return x <= y ? y - x < n : x - y < m;
}

static void emit_battery(const bb_sc_plan *plan, bb_sc_format format, uint8_t *out)
{
    if (!plan->battery_bytes) return;
    size_t copied = plan->ram_bytes;
    if (format == BB_SC_GB_MBC2_PACKED) {
        for (size_t i = 0; i < copied; ++i) {
            out[2 * i] = (uint8_t)(0xf0 | (plan->ram[i] & 15));
            out[2 * i + 1] = (uint8_t)(0xf0 | (plan->ram[i] >> 4));
        }
        copied *= 2;
    } else if (format == BB_SC_GB_MBC2_UNPACKED && copied == 512) {
        for (size_t i = 0; i < copied; ++i)
            out[i] = (uint8_t)(0xf0 | plan->ram[i]);
    } else if (format == BB_SC_GBA_EEPROM_SWAPPED || format == BB_SC_GBA_PADDED_SWAPPED ||
               ((format == BB_SC_GBA_VC || format == BB_SC_GBA_VC_SECOND) &&
                (copied == 512 || copied == 8192))) {
        for (size_t i = 0; i < copied; ++i)
            out[i] = plan->ram[i ^ 7];
    } else {
        memcpy(out, plan->ram, copied);
    }
    memset(out + copied, 0xff, plan->battery_bytes - copied);
}

bb_sc_result bb_save_convert(const bb_sc_options *options,
                             const void *input, size_t input_bytes,
                             bb_sc_format format, void *battery, size_t battery_capacity,
                             void *rtc, size_t rtc_capacity)
{
    bb_sc_plan plan = {0};
    bb_sc_result result = inspect(options, input, input_bytes, format, &plan);
    if (result.status != BB_SC_OK) return result;
    if (result.battery_bytes > battery_capacity || result.rtc_bytes > rtc_capacity ||
        (result.battery_bytes && !battery) || (result.rtc_bytes && !rtc)) {
        result.status = BB_SC_OUTPUT_TOO_SMALL;
        return result;
    }
    if (overlaps(input, input_bytes, battery, result.battery_bytes) ||
        overlaps(input, input_bytes, rtc, result.rtc_bytes) ||
        overlaps(battery, result.battery_bytes, rtc, result.rtc_bytes)) {
        result.status = BB_SC_OVERLAP;
        return result;
    }

    emit_battery(&plan, result.format, battery);
    if (result.rtc_bytes) memcpy(rtc, plan.clock, result.rtc_bytes);
    return result;
}
