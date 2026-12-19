#include "save_convert_internal.h"

#include <string.h>

enum { VC_HEADER_BYTES = 512, VBA_EXTRA_BYTES = 8192, MGBA_CLOCK_BYTES = 16 };

static bool chip_size(size_t size)
{
    return size == 512 || size == 8192 || size == 32768 ||
           size == 65536 || size == BB_SC_GBA_BYTES;
}

static bool eeprom(size_t size)
{
    return size == 512 || size == 8192;
}

static int decode_bcd(uint8_t byte)
{
    if ((byte >> 4) > 9 || (byte & 15) > 9) return -1;
    return (byte >> 4) * 10 + (byte & 15);
}

static bb_sc_status mgba_clock(const bb_sc_options *options, const uint8_t *footer, bb_sc_plan *plan)
{
    static const unsigned days_before_month[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    static const int month_lengths[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int year = decode_bcd(footer[0]);
    int month = decode_bcd(footer[1]);
    int day = decode_bcd(footer[2]);
    int hour = decode_bcd(footer[4]);
    int minute = decode_bcd(footer[5]);
    int second = decode_bcd(footer[6]);
    uint8_t control = footer[7];
    uint64_t last_latch = bb_sc_read64(footer + 8);
    if (!options->gba_has_rtc) return BB_SC_WRONG_CLOCK;
    if (year < 0 || month < 1 || month > 12 || day < 1 || footer[3] > 6 ||
        hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 ||
        second > 59 || !last_latch || last_latch > INT64_MAX)
        return BB_SC_CLOCK_DATA;

    /* mGBA stores years 2000–2099, and discards AM/PM when writing in 12-hour mode. */
    bool leap = year % 4 == 0;
    if (day > month_lengths[month - 1] + (leap && month == 2))
        return BB_SC_CLOCK_DATA;
    if (options->discard_footer_clock) return BB_SC_OK;
    if (!(control & 0x40)) return BB_SC_CLOCK_UNREPRESENTABLE;
    plan->rtc_bytes = BB_SC_GBA_RTC_BYTES;
    if (!options->have_utc_offset) return BB_SC_NEED_UTC_OFFSET;

    int64_t days = 10957 + 365 * year + (year + 3) / 4 +
                   days_before_month[month - 1] + (month > 2 && leap) + day - 1;
    int64_t clock_time = days * 86400 + hour * 3600 + minute * 60 + second -
                         options->utc_offset_minutes * 60;
    /* mGBA reads host minus local clock and subtracts it. gpSP adds the offset. */
    bb_sc_write64(plan->clock + 8, (uint64_t)(clock_time - (int64_t)last_latch));
    bb_sc_write32(plan->clock + 16, control);
    bb_sc_finish_clock(plan, "BBGBART1", 12);
    return BB_SC_OK;
}

/* No CMAC key is available here. Check the structure and preserve the header's
 * identity/counter for callers that need to ask which record to use. */
static bb_sc_status vc_header(const uint8_t *input, size_t length, size_t *chip)
{
    if (length < 4 || memcmp(input, ".SAV", 4)) return BB_SC_SIZE;
    if (length < VC_HEADER_BYTES) return BB_SC_SIZE;
    *chip = bb_sc_read32(input + 0x54);
    if (bb_sc_read32(input + 0x30) != 1 || bb_sc_read32(input + 0x50) != VC_HEADER_BYTES ||
        !chip_size(*chip))
        return BB_SC_HEADER;
    return BB_SC_OK;
}

static bool blank_area(const uint8_t *input, size_t length)
{
    return bb_sc_is_filled(input, length, 0xff) || bb_sc_is_filled(input, length, 0);
}

static bool vc_container(const uint8_t *input, size_t length, size_t end, size_t record)
{
    return length == end || ((length == 0x30000 || length == 2 * record) &&
                             blank_area(input + end, length - end));
}

static bb_sc_status vc_save(const uint8_t *input, size_t length, bb_sc_format format, bb_sc_plan *plan)
{
    size_t first_chip = 0;
    bb_sc_status top = vc_header(input, length, &first_chip);
    bool second = format == BB_SC_GBA_VC_SECOND;
    size_t record = VC_HEADER_BYTES + (top == BB_SC_OK ? first_chip : plan->ram_bytes);
    size_t offset = second ? record : 0;
    if (offset > length) return BB_SC_SIZE;

    size_t chip = first_chip;
    bb_sc_status header = second ? vc_header(input + offset, length - offset, &chip) : top;
    if (header != BB_SC_OK) return header;
    size_t end = offset + VC_HEADER_BYTES + chip;
    if (end > length) return BB_SC_SIZE;
    if (chip != plan->ram_bytes || (second && top == BB_SC_OK && first_chip != chip))
        return BB_SC_WRONG_CHIP;
    if (second && top != BB_SC_OK && !blank_area(input, offset)) return BB_SC_HEADER;

    if (!vc_container(input, length, end, record)) {
        /* An intact second record is a second candidate, even if the first
         * counter is higher. Neither counter can identify the intended save. */
        size_t second_chip = 0;
        if (second || vc_header(input + end, length - end, &second_chip) != BB_SC_OK)
            return BB_SC_PADDING;
        if (second_chip != chip) return BB_SC_WRONG_CHIP;
        if (end + record > length ||
            !vc_container(input, length, end + record, record))
            return BB_SC_PADDING;
    }

    plan->ram = input + offset + VC_HEADER_BYTES;
    plan->vc.title_id = bb_sc_read64(input + offset + 0x38);
    plan->vc.save_count = bb_sc_read32(input + offset + 0x34);
    return BB_SC_OK;
}

static bb_sc_status vba_srm(const uint8_t *input, size_t length, bb_sc_plan *plan)
{
    if (length != BB_SC_GBA_BYTES + VBA_EXTRA_BYTES) return BB_SC_SIZE;
    size_t start = eeprom(plan->ram_bytes) ? BB_SC_GBA_BYTES : 0;
    size_t end = start + plan->ram_bytes;
    if (!bb_sc_is_filled(input, start, 0xff) || !bb_sc_is_filled(input + end, length - end, 0xff))
        return BB_SC_PADDING;
    plan->ram = input + start;
    return BB_SC_OK;
}

bb_sc_status bb_sc_gba_plan(const bb_sc_options *options, const uint8_t *input, size_t length,
                           bb_sc_format format, bb_sc_plan *plan)
{
    size_t chip = options->ram_bytes;
    plan->ram = input;
    plan->ram_bytes = chip;
    plan->battery_bytes = BB_SC_GBA_BYTES;
    if (format == BB_SC_GBA_VC || format == BB_SC_GBA_VC_SECOND)
        return vc_save(input, length, format, plan);

    /* A truncated container must not become a raw image just because its
     * truncated length matches the selected chip or a padded layout. */
    size_t header_chip;
    bb_sc_status header = vc_header(input, length, &header_chip);
    if (header == BB_SC_OK) return BB_SC_UNSUPPORTED;
    if (header == BB_SC_HEADER) return BB_SC_HEADER;
    switch (format) {
    case BB_SC_GBA_RAW:
    case BB_SC_GBA_EEPROM_SWAPPED:
        if (format == BB_SC_GBA_EEPROM_SWAPPED && !eeprom(chip)) return BB_SC_UNSUPPORTED;
        if (length == chip) return BB_SC_OK;
        /* Let the padded format diagnose a present but unverified tail. */
        if (chip_size(length) && length != BB_SC_GBA_BYTES) return BB_SC_WRONG_CHIP;
        return BB_SC_SIZE;
    case BB_SC_GBA_PADDED:
    case BB_SC_GBA_PADDED_SWAPPED:
        if ((format == BB_SC_GBA_PADDED_SWAPPED && !eeprom(chip)) ||
            length != BB_SC_GBA_BYTES || chip == BB_SC_GBA_BYTES)
            return BB_SC_SIZE;
        return bb_sc_is_filled(input + chip, length - chip, 0xff) ? BB_SC_OK : BB_SC_PADDING;
    case BB_SC_GBA_VBA_SRM:
        return vba_srm(input, length, plan);
    case BB_SC_GBA_MGBA_RTC:
        if (length != chip + MGBA_CLOCK_BYTES) return BB_SC_SIZE;
        return mgba_clock(options, input + chip, plan);
    default:
        return BB_SC_UNSUPPORTED;
    }
}
