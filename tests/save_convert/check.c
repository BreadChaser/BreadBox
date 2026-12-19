#include "save_convert.h"

#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>

enum { MAX_INPUT = 0x30000, BANK = 8192, CARD = BB_SC_CARD_BYTES, GBA = BB_SC_GBA_BYTES };

static uint8_t input[BB_SC_MAX_INPUT_BYTES + 1], output[GBA], rtc[BB_SC_GB_RTC_BYTES];
static uint8_t original[GBA], expected[GBA];

static void pattern(uint8_t *buffer, size_t count)
{
    for (size_t i = 0; i < count; ++i)
        buffer[i] = (uint8_t)(i * 11 + i / 256);
}

static void filled(const uint8_t *buffer, size_t count, uint8_t byte)
{
    for (size_t i = 0; i < count; ++i) assert(buffer[i] == byte);
}

static void put_le(uint8_t *dst, uint64_t value, unsigned length)
{
    for (unsigned i = 0; i < length; ++i, value >>= 8) dst[i] = (uint8_t)value;
}

static uint64_t get_le(const uint8_t *src, unsigned length)
{
    uint64_t value = 0;
    while (length) value = value * 256 + src[--length];
    return value;
}

static bb_sc_result run(bb_sc_options options, size_t size, bb_sc_format format)
{
    return bb_save_convert(&options, input, size, format, output, sizeof(output), rtc, sizeof(rtc));
}

static void check_result(bb_sc_result result, bb_sc_format format, size_t bytes, size_t clock)
{
    assert(result.status == BB_SC_OK && result.format == format);
    assert(result.candidates == BB_SC_CANDIDATE(format));
    assert(result.battery_bytes == bytes && result.rtc_bytes == clock);
}

static void check_clock(const char *magic, size_t crc_at)
{
    assert(!memcmp(rtc, magic, 8));
    assert(get_le(rtc + crc_at, 4) == crc32(0, rtc, (uInt)crc_at));
}

static void ps1_cards(void)
{
    const bb_sc_options ps1 = {.target = BB_SC_PS1};
    const struct {bb_sc_format format; size_t prefix; const char *magic; size_t magic_len;} formats[] = {
        {BB_SC_PS1_RAW, 0, "", 0}, {BB_SC_PS1_GME, 3904, "123-456-STD", 11},
        {BB_SC_PS1_VGS, 64, "VgsM", 4}, {BB_SC_PS1_VMP, 128, "\0PMV", 4}
    };
    memset(original, 0, CARD);
    original[0] = 'M';
    original[1] = 'C';
    original[127] = 'M' ^ 'C';
    for (size_t frame = 1; frame < 16; ++frame) {
        size_t base = frame * 128;
        original[base] = frame == 1 ? 0x51 : 0xa0;
        original[base + 8] = original[base + 9] = 0xff;
        original[base + 127] = original[base];
    }
    pattern(original + BANK, CARD - BANK);

    for (size_t i = 0; i < sizeof(formats) / sizeof(formats[0]); ++i) {
        size_t prefix = formats[i].prefix, length = prefix + CARD;
        memset(input, 0, prefix);
        memcpy(input, formats[i].magic, formats[i].magic_len);
        if (formats[i].format == BB_SC_PS1_VMP) put_le(input + 4, prefix, 4);
        memcpy(input + prefix, original, CARD);

        check_result(bb_save_convert_detect(&ps1, input, length), formats[i].format, CARD, 0);
        check_result(run(ps1, length, BB_SC_AUTO), formats[i].format, CARD, 0);
        assert(!memcmp(output, original, CARD));
        check_result(bb_save_convert_detect(&ps1, output, CARD), BB_SC_PS1_RAW, CARD, 0);
        input[prefix + 255] ^= 1;
        assert(run(ps1, length, BB_SC_AUTO).status == BB_SC_CHECKSUM);
        input[0] ^= 1;
        assert(run(ps1, length, BB_SC_AUTO).status == BB_SC_HEADER);
        assert(run(ps1, length - 1, BB_SC_AUTO).status == BB_SC_SIZE);
        assert(run(ps1, length + 1, BB_SC_AUTO).status == BB_SC_SIZE);
    }
}

static void make_vc(size_t chip)
{
    memset(input, 0xff, sizeof(input));
    memcpy(input, ".SAV", 4);
    put_le(input + 0x30, 1, 4);
    put_le(input + 0x50, 512, 4);
    put_le(input + 0x54, chip, 4);
    if (chip == 512 || chip == BANK) {
        uint8_t *payload = input + 512;
        for (size_t i = 0; i < chip; i += 8)
            for (size_t j = 0; j < 8; ++j)
                payload[i + j] = original[i + 7 - j];
    } else {
        memcpy(input + 512, original, chip);
    }
}

static void gba_batteries(void)
{
    const size_t chips[] = {512, BANK, 32768, 65536, GBA};
    for (size_t i = 0; i < sizeof(chips) / sizeof(chips[0]); ++i) {
        size_t chip = chips[i];
        bool eeprom = i < 2;
        const bb_sc_options gba = {.target = BB_SC_GBA, .ram_bytes = chip};
        pattern(original, chip);
        memset(expected, 0xff, sizeof(expected));
        memcpy(expected, original, chip);
        memcpy(input, original, chip);
        bb_sc_result detect = bb_save_convert_detect(&gba, input, chip);
        if (eeprom) {
            assert(detect.status == BB_SC_AMBIGUOUS);
            assert(detect.candidates == (BB_SC_CANDIDATE(BB_SC_GBA_RAW) |
                                         BB_SC_CANDIDATE(BB_SC_GBA_EEPROM_SWAPPED)));
            memset(output, 0xab, sizeof(output));
            assert(run(gba, chip, BB_SC_AUTO).status == BB_SC_AMBIGUOUS);
            filled(output, sizeof(output), 0xab);
            for (size_t j = 0; j < chip; ++j) input[j] = original[j ^ 7];
            check_result(run(gba, chip, BB_SC_GBA_EEPROM_SWAPPED), BB_SC_GBA_EEPROM_SWAPPED, GBA, 0);
            assert(!memcmp(output, expected, GBA));

            memset(input + chip, 0xff, GBA - chip);
            detect = bb_save_convert_detect(&gba, input, GBA);
            assert(detect.status == BB_SC_AMBIGUOUS);
            assert(detect.candidates == (BB_SC_CANDIDATE(BB_SC_GBA_PADDED) |
                                         BB_SC_CANDIDATE(BB_SC_GBA_PADDED_SWAPPED)));
            check_result(run(gba, GBA, BB_SC_GBA_PADDED_SWAPPED), BB_SC_GBA_PADDED_SWAPPED, GBA, 0);
            assert(!memcmp(output, expected, GBA));
            memcpy(input, original, chip);
        } else {
            check_result(detect, BB_SC_GBA_RAW, GBA, 0);
        }
        check_result(run(gba, chip, BB_SC_GBA_RAW), BB_SC_GBA_RAW, GBA, 0);
        assert(!memcmp(output, expected, GBA));

        memcpy(input, output, GBA);
        bb_sc_format normalized = chip == GBA ? BB_SC_GBA_RAW : BB_SC_GBA_PADDED;
        check_result(run(gba, GBA, normalized), normalized, GBA, 0);
        assert(!memcmp(output, expected, GBA));
        if (chip != GBA) {
            input[GBA - 1] = 0x76;
            assert(run(gba, GBA, BB_SC_AUTO).status == BB_SC_PADDING);
        }

        memset(input, 0xff, GBA + BANK);
        memcpy(input + (eeprom ? GBA : 0), original, chip);
        check_result(run(gba, GBA + BANK, BB_SC_AUTO), BB_SC_GBA_VBA_SRM, GBA, 0);
        assert(!memcmp(output, expected, GBA));
        input[eeprom ? 0 : GBA + BANK - 1] = 0x8d;
        assert(run(gba, GBA + BANK, BB_SC_AUTO).status == BB_SC_PADDING);

        make_vc(chip);
        check_result(run(gba, chip + 512, BB_SC_AUTO), BB_SC_GBA_VC, GBA, 0);
        assert(!memcmp(output, expected, GBA));
        check_result(run(gba, MAX_INPUT, BB_SC_AUTO), BB_SC_GBA_VC, GBA, 0);
        assert(!memcmp(output, expected, GBA));
        input[MAX_INPUT - 1] = 1;
        assert(run(gba, MAX_INPUT, BB_SC_AUTO).status == BB_SC_PADDING);
        assert(run(gba, chip + 511, BB_SC_AUTO).status == BB_SC_SIZE);
        put_le(input + 0x54, chip == 512 ? BANK : 512, 4);
        size_t other = chip == 512 ? BANK : 512;
        assert(run(gba, other + 512, BB_SC_AUTO).status == BB_SC_WRONG_CHIP);
        input[0x50] = 1;
        assert(run(gba, chip + 512, BB_SC_AUTO).status == BB_SC_HEADER);
    }
}

static void gba_vc_slots(void)
{
    enum { CHIP = 512, RECORD = CHIP + 512 };
    const bb_sc_options gba = {.target = BB_SC_GBA, .ram_bytes = CHIP};
    pattern(original, CHIP);
    make_vc(CHIP);
    memcpy(input + RECORD, input, RECORD);
    put_le(input + 0x34, 9, 4);
    put_le(input + 0x38, UINT64_C(0x0004000000100000), 8);
    put_le(input + RECORD + 0x34, 11, 4);
    put_le(input + RECORD + 0x38, UINT64_C(0x0004000000100000), 8);
    input[RECORD + 512 + 7] ^= 0xa5;

    bb_sc_result result = bb_save_convert_detect(&gba, input, 2 * RECORD);
    assert(result.status == BB_SC_AMBIGUOUS);
    assert(result.candidates == (BB_SC_CANDIDATE(BB_SC_GBA_VC) |
                                 BB_SC_CANDIDATE(BB_SC_GBA_VC_SECOND)));
    assert(result.vc[0].save_count == 9 && result.vc[1].save_count == 11);
    assert(result.vc[0].title_id == UINT64_C(0x0004000000100000));
    assert(result.vc[1].title_id == result.vc[0].title_id);
    assert(run(gba, 2 * RECORD, BB_SC_AUTO).status == BB_SC_AMBIGUOUS);
    check_result(run(gba, 2 * RECORD, BB_SC_GBA_VC), BB_SC_GBA_VC, GBA, 0);
    assert(!memcmp(output, original, CHIP));
    check_result(run(gba, 2 * RECORD, BB_SC_GBA_VC_SECOND), BB_SC_GBA_VC_SECOND, GBA, 0);
    assert(output[0] == (uint8_t)(original[0] ^ 0xa5));
    assert(!memcmp(output + 1, original + 1, CHIP - 1));

    assert(run(gba, CHIP, BB_SC_AUTO).status == BB_SC_SIZE); /* Truncated to a raw chip length. */
    input[0x50] = 1; /* A damaged header still identifies the input as a container. */
    assert(run(gba, CHIP, BB_SC_AUTO).status == BB_SC_HEADER);
    assert(run(gba, CHIP, BB_SC_GBA_RAW).status == BB_SC_HEADER);
    memset(input, 0, RECORD);
    check_result(run(gba, 2 * RECORD, BB_SC_AUTO), BB_SC_GBA_VC_SECOND, GBA, 0);
    assert(output[0] == (uint8_t)(original[0] ^ 0xa5));
    input[16] = 1;
    assert(run(gba, 2 * RECORD, BB_SC_AUTO).status == BB_SC_HEADER);
}

static void gba_vc_mismatched_records(void)
{
    const bb_sc_options gba = {.target = BB_SC_GBA, .ram_bytes = 512};
    make_vc(BANK);
    size_t second = BANK + 512;
    memcpy(input + second, input, 512);
    put_le(input + second + 0x54, 512, 4);
    assert(run(gba, MAX_INPUT, BB_SC_AUTO).status == BB_SC_WRONG_CHIP);
    assert(run(gba, MAX_INPUT, BB_SC_GBA_VC_SECOND).status == BB_SC_WRONG_CHIP);
}

static void largest_container(void)
{
    const bb_sc_options gba = {.target = BB_SC_GBA, .ram_bytes = GBA};
    size_t record = GBA + 512;
    _Static_assert(BB_SC_MAX_INPUT_BYTES == 0x40400, "two 128 KiB VC records");
    make_vc(GBA);
    memcpy(input + record, input, record);
    assert(bb_save_convert_detect(&gba, input, BB_SC_MAX_INPUT_BYTES).status == BB_SC_AMBIGUOUS);
    check_result(run(gba, BB_SC_MAX_INPUT_BYTES, BB_SC_GBA_VC_SECOND),
                 BB_SC_GBA_VC_SECOND, GBA, 0);

    memset(output, 0xab, sizeof(output));
    assert(bb_save_convert_detect(&gba, input, BB_SC_MAX_INPUT_BYTES + 1).status == BB_SC_SIZE);
    assert(run(gba, BB_SC_MAX_INPUT_BYTES + 1, BB_SC_GBA_VC).status == BB_SC_SIZE);
    assert(bb_save_convert_detect(&gba, input, SIZE_MAX).status == BB_SC_SIZE);
    filled(output, sizeof(output), 0xab);
}

static void gba_clock(void)
{
    bb_sc_options gba = {.target = BB_SC_GBA, .ram_bytes = 65536, .gba_has_rtc = true};
    const uint8_t feb29[] = {0x24, 0x02, 0x29, 0x04, 0x12, 0x34, 0x56, 0x40};
    const uint64_t encoded = UINT64_C(1709235296); /* 2024-02-29 12:34:56 at UTC-07:00 */
    pattern(input, gba.ram_bytes);
    uint8_t *footer = input + gba.ram_bytes;
    size_t length = gba.ram_bytes + 16;
    memcpy(footer, feb29, sizeof(feb29));
    put_le(footer + 8, encoded + 123456, 8);
    bb_sc_result detect = bb_save_convert_detect(&gba, input, length);
    assert(detect.status == BB_SC_NEED_UTC_OFFSET && detect.format == BB_SC_GBA_MGBA_RTC);
    assert(detect.candidates == BB_SC_CANDIDATE(BB_SC_GBA_MGBA_RTC));
    gba.have_utc_offset = true;
    gba.utc_offset_minutes = -420;
    check_result(run(gba, length, BB_SC_AUTO), BB_SC_GBA_MGBA_RTC, GBA, BB_SC_GBA_RTC_BYTES);
    assert(!memcmp(input, output, gba.ram_bytes));
    filled(output + gba.ram_bytes, GBA - gba.ram_bytes, 0xff);
    check_clock("BBGBART1", 20);
    assert(get_le(rtc + 8, 8) == (uint64_t)-123456);
    assert(encoded - get_le(rtc + 8, 8) == get_le(footer + 8, 8));
    assert(get_le(rtc + 16, 4) == 0x40);

    put_le(footer + 8, encoded - 123456, 8);
    assert(run(gba, length, BB_SC_AUTO).status == BB_SC_OK);
    assert(get_le(rtc + 8, 8) == 123456);
    footer[0] = 0x23;
    assert(run(gba, length, BB_SC_AUTO).status == BB_SC_CLOCK_DATA);
    footer[0] = 0x24;
    footer[4] = 0x1a;
    assert(run(gba, length, BB_SC_AUTO).status == BB_SC_CLOCK_DATA);
    footer[4] = 0x12;
    footer[7] = 0;
    assert(run(gba, length, BB_SC_AUTO).status == BB_SC_CLOCK_UNREPRESENTABLE);
    gba.gba_has_rtc = false;
    assert(run(gba, length, BB_SC_AUTO).status == BB_SC_WRONG_CLOCK);
}

static void gb_batteries(void)
{
    const size_t sizes[] = {2048, BANK, 32768, 65536, 131072};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
        size_t size = sizes[i], storage = size == 2048 ? BANK : size == 65536 ? 131072 : size;
        bb_sc_options gb = {.target = BB_SC_GB, .ram_bytes = size};
        pattern(input, size);
        check_result(run(gb, size, BB_SC_AUTO), size == storage ? BB_SC_GB_RAW : BB_SC_GB_SHORT, storage, 0);
        assert(!memcmp(input, output, size));
        filled(output + size, storage - size, 0xff);
        memcpy(input, output, storage);
        check_result(run(gb, storage, BB_SC_AUTO), BB_SC_GB_RAW, storage, 0);
        assert(!memcmp(input, output, storage));
    }

    bb_sc_options gb = {.target = BB_SC_GB_MBC2, .ram_bytes = 512};
    pattern(original, 256);
    for (size_t i = 0; i < 256; ++i) {
        input[2 * i] = original[i] & 15;
        input[2 * i + 1] = original[i] >> 4;
    }
    check_result(run(gb, 512, BB_SC_AUTO), BB_SC_GB_MBC2_UNPACKED, BANK, 0);
    memcpy(expected, output, BANK);
    filled(expected + 512, BANK - 512, 0xff);
    for (size_t i = 0; i < 256; ++i)
        assert((expected[2 * i] & 15) + 16 * (expected[2 * i + 1] & 15) == original[i]);

    memcpy(input, original, 256);
    check_result(run(gb, 256, BB_SC_AUTO), BB_SC_GB_MBC2_PACKED, BANK, 0);
    assert(!memcmp(expected, output, BANK));
    memcpy(input, output, BANK);
    check_result(run(gb, BANK, BB_SC_AUTO), BB_SC_GB_MBC2_UNPACKED, BANK, 0);
    assert(!memcmp(input, output, BANK));
    memset(input + 512, 0, BANK - 512);
    check_result(run(gb, BANK, BB_SC_AUTO), BB_SC_GB_MBC2_UNPACKED, BANK, 0);
    assert(!memcmp(input, output, BANK));
    for (size_t offset = 512; offset < BANK; offset += 512)
        memcpy(input + offset, input, 512);
    check_result(run(gb, BANK, BB_SC_AUTO), BB_SC_GB_MBC2_UNPACKED, BANK, 0);
    assert(!memcmp(input, output, BANK));
    input[BANK - 1] ^= 1;
    assert(run(gb, BANK, BB_SC_AUTO).status == BB_SC_PADDING);
    assert(run(gb, BANK, BB_SC_GB_MBC2_UNPACKED).status == BB_SC_PADDING);
    assert(memcmp(input, output, BANK));
    gb.target = BB_SC_GB;
    gb.ram_bytes = BANK;
    check_result(run(gb, BANK, BB_SC_AUTO), BB_SC_GB_RAW, BANK, 0);
    assert(run(gb, 512, BB_SC_AUTO).status == BB_SC_SIZE);
}

static void gb_clocks(void)
{
    const uint64_t stamp = UINT64_C(1720000000);
    const uint64_t elapsed = (256 + 7) * UINT64_C(86400) + 12 * 3600 + 34 * 60 + 56;
    uint8_t live[] = {56, 34, 12, 7, 0xc1}, latched[] = {45, 33, 12, 8, 0xc0};
    bb_sc_options gb = {.target = BB_SC_GB_MBC3, .ram_bytes = BANK, .reference_time = stamp + 60};
    pattern(input, BANK);

    for (size_t bytes = 44; bytes <= 48; bytes += 4) {
        uint8_t *footer = input + BANK;
        for (unsigned i = 0; i < 5; ++i) {
            put_le(footer + 4 * i, live[i], 4);
            put_le(footer + 20 + 4 * i, latched[i], 4);
        }
        put_le(footer + 40, stamp, (unsigned)bytes - 40);
        bb_sc_format format = bytes == 44 ? BB_SC_GB_RTC44 : BB_SC_GB_RTC48;
        check_result(run(gb, BANK + bytes, BB_SC_AUTO), format, BANK, BB_SC_GB_RTC_BYTES);
        assert(!memcmp(input, output, BANK));
        check_clock("BBRTC001", 32);
        assert(get_le(rtc + 8, 8) == stamp - elapsed && get_le(rtc + 16, 8) == stamp);
        for (unsigned i = 0; i < 5; ++i) assert(rtc[24 + i] == latched[4 - i]);
        filled(rtc + 29, 3, 0);
        footer[13] = 1; /* VBA-M also writes the ninth live day bit here. */
        check_result(run(gb, BANK + bytes, BB_SC_AUTO), format, BANK, BB_SC_GB_RTC_BYTES);
        assert(get_le(rtc + 8, 8) == stamp - elapsed);
        footer[16] ^= 1;
        assert(run(gb, BANK + bytes, BB_SC_AUTO).status == BB_SC_CLOCK_DATA);
        footer[16] ^= 1;
        footer[13] = 0;
        footer[37] = 1;
        assert(run(gb, BANK + bytes, BB_SC_AUTO).status == BB_SC_CLOCK_DATA);
        footer[37] = 0;
        footer[36] ^= 0x40;
        assert(run(gb, BANK + bytes, BB_SC_AUTO).status == BB_SC_CLOCK_UNREPRESENTABLE);
        footer[36] ^= 0x40;
        gb.target = BB_SC_GB;
        assert(run(gb, BANK + bytes, BB_SC_AUTO).status == BB_SC_WRONG_CLOCK);
        gb.target = BB_SC_GB_MBC3;
    }

    memcpy(input, input + BANK, 48); /* MBC3 with RTC plus zero RAM. */
    gb.ram_bytes = 0;
    check_result(run(gb, 48, BB_SC_AUTO), BB_SC_GB_RTC48, 0, BB_SC_GB_RTC_BYTES);
    put_le(input + 40, UINT64_C(0x7fffffff7fffffff), 8);
    gb.reference_time = 0;
    assert(run(gb, 48, BB_SC_AUTO).status == BB_SC_NEED_REFERENCE_TIME);
    gb.reference_time = stamp + 60;
    check_result(run(gb, 48, BB_SC_AUTO), BB_SC_GB_RTC48, 0, BB_SC_GB_RTC_BYTES);
    assert(get_le(rtc + 8, 8) == stamp + 60 - elapsed);
    put_le(input + 40, stamp + 61, 8);
    assert(run(gb, 48, BB_SC_AUTO).status == BB_SC_CLOCK_UNREPRESENTABLE);

    gb.clock_only = true;
    put_le(input + 1, stamp - elapsed, 8);
    check_result(bb_save_convert(&gb, input + 1, 8, BB_SC_AUTO, NULL, 0, rtc, sizeof(rtc)),
                 BB_SC_GB_GAMBATTE_RTC, 0, BB_SC_GB_RTC_BYTES);
    check_clock("BBRTC001", 32);
    assert(get_le(rtc + 8, 8) == stamp - elapsed);
    filled(rtc + 16, 16, 0);

    memset(input, 0, 8);
    assert(run(gb, 8, BB_SC_AUTO).status == BB_SC_CLOCK_DATA);
    put_le(input, stamp + 61, 8);
    assert(run(gb, 8, BB_SC_AUTO).status == BB_SC_CLOCK_UNREPRESENTABLE);
    const uint8_t other_order[] = {0, 0, 0, 0, 0x66, 0x85, 0x26, 0};
    memcpy(input, other_order, sizeof(other_order));
    assert(run(gb, 8, BB_SC_AUTO).status == BB_SC_CLOCK_UNREPRESENTABLE);
    gb.reference_time = INT64_MAX;
    assert(run(gb, 8, BB_SC_GB_GAMBATTE_RTC).status == BB_SC_CLOCK_UNREPRESENTABLE);
    gb.reference_time = 0;
    put_le(input, stamp - elapsed, 8);
    assert(run(gb, 8, BB_SC_AUTO).status == BB_SC_NEED_REFERENCE_TIME);
    gb.reference_time = stamp + 60;

    for (unsigned offset = 12; offset <= 16; offset += 4) {
        memset(input, 0, 32);
        live[4] &= ~0x40;
        latched[4] &= ~0x40;
        memcpy(input, live, 5);
        memcpy(input + 5, latched, 5);
        put_le(input + offset, stamp, 8);
        put_le(input + offset + 8, 1234, 4); /* Subsecond phase from source core. */
        bb_sc_format format = offset == 12 ? BB_SC_GB_SAMEBOY_RTC_X86 : BB_SC_GB_SAMEBOY_RTC;
        check_result(run(gb, 32, BB_SC_AUTO), format, 0, BB_SC_GB_RTC_BYTES);
        check_clock("BBRTC001", 32);
        assert(get_le(rtc + 8, 8) == stamp - elapsed && !get_le(rtc + 16, 8));
        for (unsigned i = 0; i < 5; ++i) assert(rtc[24 + i] == latched[4 - i]);
    }

    memset(input, 0, 32);
    put_le(input + 16, 1, 8);
    gb.reference_time = UINT64_C(5000000000);
    bb_sc_result both = run(gb, 32, BB_SC_AUTO);
    assert(both.status == BB_SC_AMBIGUOUS);
    assert(both.candidates == (BB_SC_CANDIDATE(BB_SC_GB_SAMEBOY_RTC) |
                               BB_SC_CANDIDATE(BB_SC_GB_SAMEBOY_RTC_X86)));
}

static void refusals(void)
{
    bb_sc_options gb = {.target = BB_SC_GB_MBC3, .ram_bytes = BANK, .reference_time = 1700000000};
    size_t length = BANK + 48;
    memset(input, 0, length);
    put_le(input + BANK + 40, 1600000000, 8);
    memset(output, 0x7f, sizeof(output));
    memset(rtc, 0x7f, sizeof(rtc));
    assert(bb_save_convert(&gb, input, length, BB_SC_AUTO, output, sizeof(output),
                           rtc, sizeof(rtc) - 1).status == BB_SC_OUTPUT_TOO_SMALL);
    assert(bb_save_convert(&gb, input, length, BB_SC_AUTO, output, BANK - 1,
                           rtc, sizeof(rtc)).status == BB_SC_OUTPUT_TOO_SMALL);
    assert(bb_save_convert(&gb, input, length, BB_SC_AUTO, NULL, BANK,
                           rtc, sizeof(rtc)).status == BB_SC_OUTPUT_TOO_SMALL);
    assert(bb_save_convert(&gb, input, length, BB_SC_AUTO, input + 1, BANK,
                           rtc, sizeof(rtc)).status == BB_SC_OVERLAP);
    assert(bb_save_convert(&gb, input, length, BB_SC_AUTO, output, sizeof(output),
                           input + BANK, sizeof(rtc)).status == BB_SC_OVERLAP);
    assert(bb_save_convert(&gb, input, length, BB_SC_AUTO, output, BANK,
                           output + BANK - 1, sizeof(rtc)).status == BB_SC_OVERLAP);
    filled(output, sizeof(output), 0x7f);
    filled(rtc, sizeof(rtc), 0x7f);
    filled(input, BANK + 40, 0);
    assert(get_le(input + BANK + 40, 8) == 1600000000);

    assert(bb_save_convert_detect(NULL, input, length).status == BB_SC_ARGUMENT);
    assert(bb_save_convert_detect(&gb, NULL, length).status == BB_SC_ARGUMENT);
    assert(run(gb, length, BB_SC_FORMAT_COUNT).status == BB_SC_ARGUMENT);
    assert(run(gb, length, BB_SC_PS1_RAW).status == BB_SC_UNSUPPORTED);
    gb.ram_bytes = 2;
    assert(run(gb, length, BB_SC_AUTO).status == BB_SC_ARGUMENT);
}

static void nes_battery(void)
{
    bb_sc_options nes = {.target = BB_SC_NES, .ram_bytes = BANK};
    pattern(input, BANK);
    check_result(run(nes, BANK, BB_SC_AUTO), BB_SC_NES_RAW, BANK, 0);
    assert(!memcmp(input, output, BANK));
    memset(output, 0x73, sizeof output);
    assert(run(nes, 0, BB_SC_AUTO).status == BB_SC_SIZE);
    assert(run(nes, BANK - 1, BB_SC_AUTO).status == BB_SC_SIZE);
    assert(run(nes, BANK + 1, BB_SC_NES_RAW).status == BB_SC_SIZE);
    nes.ram_bytes = 0;
    assert(run(nes, BANK, BB_SC_AUTO).status == BB_SC_ARGUMENT);
    filled(output, sizeof output, 0x73);
}

int main(void)
{
    nes_battery();
    ps1_cards();
    gba_batteries();
    gba_vc_slots();
    gba_vc_mismatched_records();
    largest_container();
    gba_clock();
    gb_batteries();
    gb_clocks();
    refusals();
    puts("Save conversion fixtures passed");
    return 0;
}
