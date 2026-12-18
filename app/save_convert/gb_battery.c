#include "save_convert_internal.h"

#include <string.h>

enum { SINGLE_BANK = 8192, MBC2_CELLS = 512 };

static bool mbc2_padding(const uint8_t *input)
{
    const uint8_t *tail = input + MBC2_CELLS;
    const size_t tail_bytes = SINGLE_BANK - MBC2_CELLS;
    if (bb_sc_is_filled(tail, tail_bytes, 0xff) || bb_sc_is_filled(tail, tail_bytes, 0))
        return true;
    for (size_t offset = MBC2_CELLS; offset < SINGLE_BANK; offset += MBC2_CELLS)
        if (memcmp(input, input + offset, MBC2_CELLS)) return false;
    return true;
}

static bb_sc_status mbc2_ram(const uint8_t *input, size_t length, bb_sc_format format, bb_sc_plan *plan)
{
    if (format == BB_SC_GB_MBC2_PACKED) {
        if (length != MBC2_CELLS / 2) return BB_SC_SIZE;
        plan->ram_bytes = length;
        return BB_SC_OK;
    }
    if (length != MBC2_CELLS && length != SINGLE_BANK) return BB_SC_SIZE;
    /* The high nibble is unused and different emulators initialize it differently.
     * Keep a padded dump byte for byte once its tail is verified. */
    if (length == SINGLE_BANK && !mbc2_padding(input)) return BB_SC_PADDING;
    plan->ram_bytes = length;
    return BB_SC_OK;
}

static bool valid_registers(const uint8_t *registers)
{
    return registers[0] < 60 && registers[1] < 60 && registers[2] < 24 &&
           !(registers[4] & ~0xc1);
}

static uint64_t elapsed_seconds(const uint8_t *registers)
{
    unsigned days = registers[3] + ((registers[4] & 1) << 8);
    return (uint64_t)days * 86400 + registers[2] * 3600 + registers[1] * 60 + registers[0];
}

static bb_sc_status mbc3_clock(const bb_sc_options *options, const uint8_t *live,
                              const uint8_t *latched, uint64_t stamp, bb_sc_plan *plan)
{
    if (!valid_registers(live) || !valid_registers(latched) || !stamp || stamp > INT64_MAX)
        return BB_SC_CLOCK_DATA;
    if (options->discard_footer_clock && !options->clock_only) return BB_SC_OK;
    /* Gambatte uses one halt/carry pair for both its live and latched clock. */
    if ((live[4] ^ latched[4]) & 0xc0) return BB_SC_CLOCK_UNREPRESENTABLE;
    plan->rtc_bytes = BB_SC_GB_RTC_BYTES;
    if (!options->reference_time) return BB_SC_NEED_REFERENCE_TIME;
    /* BGB defines this marker for files without a real host timestamp.
     * Emulators handle other future timestamps differently. */
    if (stamp == UINT64_C(0x7fffffff7fffffff)) stamp = options->reference_time;
    if (stamp > options->reference_time) return BB_SC_CLOCK_UNREPRESENTABLE;
    uint64_t elapsed = elapsed_seconds(live);
    if (stamp < elapsed) return BB_SC_CLOCK_UNREPRESENTABLE;

    uint8_t *payload = plan->clock + 8;
    bb_sc_write64(payload, stamp - elapsed);
    if (live[4] & 0x40) bb_sc_write64(payload + 8, stamp);
    for (unsigned i = 0; i < 5; ++i)
        payload[16 + i] = latched[4 - i];
    bb_sc_finish_clock(plan, "BBRTC001", 24);
    return BB_SC_OK;
}

static bb_sc_status gb_footer(const bb_sc_options *options, const uint8_t *footer,
                             size_t bytes, bb_sc_plan *plan)
{
    uint8_t registers[10];
    for (unsigned i = 0; i < sizeof(registers); ++i) {
        uint32_t word = bb_sc_read32(footer + 4 * i);
        /* VBA-M stores the live day as a nine-bit int. When present, its
         * high bit must agree with the same bit in the control register. */
        if (word > 255 && (i != 3 || word > 511 || !(bb_sc_read32(footer + 16) & 1)))
            return BB_SC_CLOCK_DATA;
        registers[i] = (uint8_t)word;
    }
    uint64_t stamp = bytes == 44 ? bb_sc_read32(footer + 40) : bb_sc_read64(footer + 40);
    return mbc3_clock(options, registers, registers + 5, stamp, plan);
}

static bb_sc_status gambatte_clock(const bb_sc_options *options, const uint8_t *input, bb_sc_plan *plan)
{
    uint64_t base = bb_sc_read64(input);
    if (!base || base > INT64_MAX) return BB_SC_CLOCK_DATA;
    plan->rtc_bytes = BB_SC_GB_RTC_BYTES;
    if (!options->reference_time) return BB_SC_NEED_REFERENCE_TIME;
    if (base > options->reference_time) return BB_SC_CLOCK_UNREPRESENTABLE;

    /* This raw native-endian format has no marker. If both interpretations
     * are plausible and differ, there is no safe way to choose one. */
    uint64_t reversed = 0;
    for (size_t i = 0; i < 8; ++i)
        reversed = (reversed << 8) | input[i];
    if (reversed != base && reversed <= options->reference_time)
        return BB_SC_CLOCK_UNREPRESENTABLE;

    /* Old Gambatte saves only the base. Its other fields start at zero. */
    bb_sc_write64(plan->clock + 8, base);
    bb_sc_finish_clock(plan, "BBRTC001", 24);
    return BB_SC_OK;
}

static bb_sc_status separate_clock(const bb_sc_options *options, const uint8_t *input,
                                  size_t length, bb_sc_format format, bb_sc_plan *plan)
{
    if (!options->clock_only) return BB_SC_UNSUPPORTED;
    plan->battery_bytes = plan->ram_bytes = 0;
    if (format == BB_SC_GB_GAMBATTE_RTC)
        return length == 8 ? gambatte_clock(options, input, plan) : BB_SC_SIZE;

    /* SameBoy libretro dumps its native RTC section, not its battery footer.
     * A 32-bit x86 build aligns uint64_t at 4; ARM EABI and x64 align it at 8.
     * Both sections occupy 32 bytes. Native big-endian dumps are out of scope. */
    if (length != 32) return BB_SC_SIZE;
    size_t stamp_offset = format == BB_SC_GB_SAMEBOY_RTC_X86 ? 12 : 16;
    size_t unused = stamp_offset + 12;  /* TPP1-only register and end padding. */
    for (size_t i = 10; i < stamp_offset; ++i)
        if (input[i]) return BB_SC_CLOCK_DATA;
    for (size_t i = unused; i < length; ++i)
        if (input[i]) return BB_SC_CLOCK_DATA;
    return mbc3_clock(options, input, input + 5, bb_sc_read64(input + stamp_offset), plan);
}

bb_sc_status bb_sc_gb_plan(const bb_sc_options *options, const uint8_t *input, size_t length,
                          bb_sc_format format, bb_sc_plan *plan)
{
    if (format >= BB_SC_GB_GAMBATTE_RTC)
        return separate_clock(options, input, length, format, plan);
    if (options->clock_only) return BB_SC_UNSUPPORTED;
    size_t ram = options->ram_bytes;
    plan->ram = input;
    plan->ram_bytes = ram;
    plan->battery_bytes = ram == 2048 || ram == MBC2_CELLS ? SINGLE_BANK :
                          ram == 65536 ? 131072 : ram;
    switch (format) {
    case BB_SC_GB_RAW:
        if (!length || length != plan->battery_bytes || options->target == BB_SC_GB_MBC2)
            return BB_SC_SIZE;
        plan->ram_bytes = length;
        return BB_SC_OK;
    case BB_SC_GB_SHORT:
        return (ram == 2048 || ram == 65536) && length == ram ? BB_SC_OK : BB_SC_SIZE;
    case BB_SC_GB_MBC2_PACKED:
    case BB_SC_GB_MBC2_UNPACKED:
        if (options->target != BB_SC_GB_MBC2) return BB_SC_UNSUPPORTED;
        return mbc2_ram(input, length, format, plan);
    case BB_SC_GB_RTC44:
    case BB_SC_GB_RTC48: {
        size_t footer_bytes = format == BB_SC_GB_RTC44 ? 44 : 48;
        if (options->target == BB_SC_GB_MBC2 || length < footer_bytes)
            return BB_SC_SIZE;
        size_t source_ram = length - footer_bytes;
        if (source_ram != ram && source_ram != plan->battery_bytes) return BB_SC_SIZE;
        if (options->target != BB_SC_GB_MBC3) return BB_SC_WRONG_CLOCK;
        plan->ram_bytes = source_ram;
        return gb_footer(options, input + source_ram, footer_bytes, plan);
    }
    default:
        return BB_SC_UNSUPPORTED;
    }
}
