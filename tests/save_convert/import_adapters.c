#include "import_metadata_gb.h"
#include "import_metadata_nes.h"
#include "import_refusals.h"
#include "ps1_card_owner.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t input[BB_SC_MAX_INPUT_BYTES + 1], snapshot[sizeof(input)];
static uint8_t battery[BB_SC_GBA_BYTES], rtc[BB_SC_GB_RTC_BYTES];

static void filled(const void *buffer, size_t length, uint8_t expected)
{
    const uint8_t *bytes = buffer;
    for (size_t i = 0; i < length; ++i) assert(bytes[i] == expected);
}

static void convert_refusal(bb_sc_options options, size_t length, bb_sc_format format,
                            void *out, size_t capacity, bb_sc_status expected)
{
    memcpy(snapshot, input, sizeof(input));
    memset(battery, 0xa5, sizeof(battery));
    memset(rtc, 0x5a, sizeof(rtc));
    assert(bb_save_convert(&options, input, length, format, out, capacity,
                           rtc, sizeof(rtc)).status == expected);
    assert(!memcmp(snapshot, input, sizeof(input)));
    filled(battery, sizeof(battery), 0xa5);
    filled(rtc, sizeof(rtc), 0x5a);
}

static void nes_battery(void)
{
    uint8_t header[16] = {'N', 'E', 'S', 0x1a, 1, 0, 0x06};
    bb_sc_options options;
    assert(bb_sc_nes_import_options(header, sizeof(header), &options) == BB_SC_OK);
    assert(options.target == BB_SC_NES && options.ram_bytes == BB_SC_NES_BYTES);
    assert(!options.clock_only && !options.gba_has_rtc);

    const size_t sizes[] = {0, 1, BB_SC_NES_BYTES - 1, BB_SC_NES_BYTES + 1,
                            2 * BB_SC_NES_BYTES, sizeof(input)};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
        assert(bb_save_convert_detect(&options, input, sizes[i]).status == BB_SC_SIZE);
        convert_refusal(options, sizes[i], BB_SC_AUTO, battery, sizeof(battery), BB_SC_SIZE);
        convert_refusal(options, sizes[i], BB_SC_NES_RAW, battery, sizeof(battery), BB_SC_SIZE);
    }
    for (size_t i = 0; i < BB_SC_NES_BYTES; ++i) input[i] = (uint8_t)(i / 47);
    bb_sc_result found = bb_save_convert_detect(&options, input, BB_SC_NES_BYTES);
    assert(found.status == BB_SC_OK && found.format == BB_SC_NES_RAW);
    assert(found.candidates == BB_SC_CANDIDATE(BB_SC_NES_RAW));
    assert(found.battery_bytes == BB_SC_NES_BYTES && found.rtc_bytes == 0);
    assert(bb_save_convert(&options, input, BB_SC_NES_BYTES, BB_SC_AUTO, battery,
                           sizeof(battery), NULL, 0).status == BB_SC_OK);
    assert(!memcmp(input, battery, BB_SC_NES_BYTES));
    filled(battery + BB_SC_NES_BYTES, sizeof(battery) - BB_SC_NES_BYTES, 0xa5);
    filled(rtc, sizeof(rtc), 0x5a);

    memset(&options, 0xa5, sizeof(options));
    header[6] = 4;
    assert(bb_sc_nes_import_options(header, sizeof(header), &options) == BB_SC_NO_BATTERY);
    assert(bb_sc_nes_import_options(header, 15, &options) == BB_SC_HEADER);
    assert(bb_sc_nes_import_options(NULL, sizeof(header), &options) == BB_SC_HEADER);
    header[6] = 2;
    header[4] = 0;
    assert(bb_sc_nes_import_options(header, sizeof(header), &options) == BB_SC_HEADER);
    header[4] = 1;
    header[3] = 0;
    assert(bb_sc_nes_import_options(header, sizeof(header), &options) == BB_SC_HEADER);
    filled(&options, sizeof(options), 0xa5);
}

static void import_metadata_gb(void)
{
    const struct {
        uint8_t type, ram_code;
        bb_sc_target target;
        size_t ram_bytes;
        bool has_rtc;
    } carts[] = {
        {0x03, 1, BB_SC_GB, 2048, false},
        {0x03, 2, BB_SC_GB, 8192, false},
        {0x06, 0, BB_SC_GB_MBC2, 512, false},
        {0x09, 0, BB_SC_GB, 8192, false},
        {0x0f, 0, BB_SC_GB_MBC3, 0, true},
        {0x10, 3, BB_SC_GB_MBC3, 32768, true},
        {0x13, 3, BB_SC_GB_MBC3, 32768, false},
        {0x1b, 4, BB_SC_GB, 131072, false},
        {0x1e, 5, BB_SC_GB, 65536, false},
        {0xfe, 2, BB_SC_GB, 8192, true},
        {0xff, 3, BB_SC_GB, 32768, false}
    };
    bb_sc_gb_metadata metadata;
    for (size_t i = 0; i < sizeof(carts) / sizeof(carts[0]); ++i) {
        assert(bb_sc_gb_import_metadata(carts[i].type, carts[i].ram_code, &metadata) == BB_SC_OK);
        assert(metadata.options.target == carts[i].target);
        assert(metadata.options.ram_bytes == carts[i].ram_bytes);
        assert(metadata.has_battery && metadata.has_rtc == carts[i].has_rtc);
        assert(!metadata.options.clock_only && !metadata.options.reference_time);
    }
    assert(bb_sc_gb_import_metadata(0xfe, 2, &metadata) == BB_SC_OK);
    assert(bb_save_convert_detect(&metadata.options, input, 8192).format == BB_SC_GB_RAW);
    convert_refusal(metadata.options, 8192 + 48, BB_SC_GB_RTC48,
                    battery, sizeof(battery), BB_SC_WRONG_CLOCK);

    const uint8_t no_battery[] = {0, 1, 2, 5, 8, 0x11, 0x12, 0x19, 0x1a, 0x1c, 0x1d, 0xea};
    const uint8_t unsupported[] = {0x04, 0x0b, 0x0c, 0x0d, 0x15, 0x16, 0x17, 0x20,
                                   0x22, 0xfc, 0xfd};
    memset(&metadata, 0x5a, sizeof(metadata));
    for (size_t i = 0; i < sizeof(no_battery); ++i)
        assert(bb_sc_gb_import_metadata(no_battery[i], 2, &metadata) == BB_SC_NO_BATTERY);
    for (size_t i = 0; i < sizeof(unsupported); ++i)
        assert(bb_sc_gb_import_metadata(unsupported[i], 2, &metadata) == BB_SC_UNSUPPORTED);
    assert(bb_sc_gb_import_metadata(0x03, 6, &metadata) == BB_SC_HEADER);
    assert(bb_sc_gb_import_metadata(0x13, 0, &metadata) == BB_SC_WRONG_CHIP);
    assert(bb_sc_gb_import_metadata(0x03, 2, NULL) == BB_SC_ARGUMENT);
    filled(&metadata, sizeof(metadata), 0x5a);
}

static void card_frame(unsigned number, unsigned state, unsigned next, const char *name)
{
    uint8_t *frame = input + number * 128;
    memset(frame, 0, 128);
    frame[0] = (uint8_t)state;
    frame[8] = (uint8_t)next;
    frame[9] = (uint8_t)(next >> 8);
    if (name) memcpy(frame + 10, name, strlen(name));
    for (unsigned j = 0; j < 127; ++j) frame[127] ^= frame[j];
}

static void empty_card(void)
{
    memset(input, 0, BB_SC_CARD_BYTES);
    input[0] = 'M';
    input[1] = 'C';
    input[127] = 'M' ^ 'C';
    for (unsigned i = 1; i <= 15; ++i) card_frame(i, 0xa0, 0xffff, NULL);
}

static bb_sc_status owner(void)
{
    static const char *const serials[] = {"SLUS00594", "SLES-12345"};
    memcpy(snapshot, input, BB_SC_CARD_BYTES);
    bb_sc_status result = bb_sc_ps1_card_owner(input, BB_SC_CARD_BYTES, serials, 2);
    assert(!memcmp(snapshot, input, BB_SC_CARD_BYTES));
    return result;
}

static void ps1_card_owner(void)
{
    empty_card();
    assert(owner() == BB_SC_PS1_NO_RECOGNIZABLE_SAVES);
    card_frame(1, 0xa1, 0xffff, "BASLUS-00594s1");
    assert(owner() == BB_SC_PS1_NO_RECOGNIZABLE_SAVES);
    card_frame(1, 0x51, 0xffff, "BASLUS-00594s1");
    assert(owner() == BB_SC_PS1_HAS_THIS_GAME);
    card_frame(2, 0x51, 0xffff, "BISLPS-01234");
    assert(owner() == BB_SC_PS1_HAS_THIS_GAME);
    card_frame(1, 0xa1, 0xffff, "BASLUS-00594s1");
    assert(owner() == BB_SC_PS1_ONLY_OTHER_GAMES);
    card_frame(15, 0x51, 0xffff, "BESLES-12345");
    assert(owner() == BB_SC_PS1_HAS_THIS_GAME);

    empty_card();
    card_frame(4, 0x51, 0, "BISLPS-01234");
    card_frame(1, 0x52, 1, "BASLUS-00594");
    card_frame(2, 0x53, 0xffff, "BESLES-12345");
    assert(owner() == BB_SC_PS1_ONLY_OTHER_GAMES);
    card_frame(4, 0x51, 0, "BASLUS-00594");
    assert(owner() == BB_SC_PS1_HAS_THIS_GAME);
    card_frame(5, 0x51, 0, "BISLPS-01234"); /* Shared link. */
    assert(owner() == BB_SC_PS1_DAMAGED);
    card_frame(5, 0xa0, 0xffff, NULL);
    card_frame(2, 0x52, 0, NULL); /* Cycle. */
    assert(owner() == BB_SC_PS1_DAMAGED);
    card_frame(2, 0x53, 0xffff, NULL);
    card_frame(4, 0x51, 15, "BASLUS-00594");
    assert(owner() == BB_SC_PS1_DAMAGED);
    card_frame(4, 0xa1, 0, "BASLUS-00594"); /* Orphaned live links. */
    assert(owner() == BB_SC_PS1_DAMAGED);

    empty_card();
    card_frame(1, 0x51, 0xffff, "BASLUS-00X94");
    card_frame(2, 0x51, 0xffff, "BASLUS-99999");
    assert(owner() == BB_SC_PS1_NO_RECOGNIZABLE_SAVES);
    input[255] ^= 1;
    assert(owner() == BB_SC_PS1_DAMAGED);
    input[255] ^= 1;
    card_frame(3, 0x54, 0xffff, NULL);
    assert(owner() == BB_SC_PS1_DAMAGED);
    const char *const serials[] = {"SLUS00594"};
    assert(bb_sc_ps1_card_owner(input, BB_SC_CARD_BYTES - 1, serials, 1) == BB_SC_PS1_DAMAGED);
}

static void import_refusals(void)
{
    const bb_sc_refusal mapping[] = {
        [BB_SC_OK] = BB_SC_REFUSAL_NONE,
        [BB_SC_AMBIGUOUS] = BB_SC_REFUSAL_UNSUPPORTED,
        [BB_SC_ARGUMENT] = BB_SC_REFUSAL_UNSUPPORTED,
        [BB_SC_UNSUPPORTED] = BB_SC_REFUSAL_UNSUPPORTED,
        [BB_SC_SIZE] = BB_SC_REFUSAL_WRONG_SIZE,
        [BB_SC_HEADER] = BB_SC_REFUSAL_DAMAGED,
        [BB_SC_CHECKSUM] = BB_SC_REFUSAL_DAMAGED,
        [BB_SC_WRONG_CHIP] = BB_SC_REFUSAL_WRONG_CHIP,
        [BB_SC_PADDING] = BB_SC_REFUSAL_DAMAGED,
        [BB_SC_WRONG_CLOCK] = BB_SC_REFUSAL_WRONG_CHIP,
        [BB_SC_CLOCK_DATA] = BB_SC_REFUSAL_DAMAGED,
        [BB_SC_CLOCK_UNREPRESENTABLE] = BB_SC_REFUSAL_UNSUPPORTED,
        [BB_SC_NEED_UTC_OFFSET] = BB_SC_REFUSAL_UNSUPPORTED,
        [BB_SC_NEED_REFERENCE_TIME] = BB_SC_REFUSAL_UNSUPPORTED,
        [BB_SC_OUTPUT_TOO_SMALL] = BB_SC_REFUSAL_TOO_LARGE,
        [BB_SC_OVERLAP] = BB_SC_REFUSAL_UNSUPPORTED,
        [BB_SC_NO_BATTERY] = BB_SC_REFUSAL_NO_BATTERY,
        [BB_SC_PS1_ONLY_OTHER_GAMES] = BB_SC_REFUSAL_CARD_OWNER,
        [BB_SC_PS1_NO_RECOGNIZABLE_SAVES] = BB_SC_REFUSAL_CARD_OWNER,
        [BB_SC_PS1_DAMAGED] = BB_SC_REFUSAL_DAMAGED
    };
    _Static_assert(sizeof(mapping) / sizeof(mapping[0]) == BB_SC_STATUS_COUNT, "map all statuses");
    for (bb_sc_status status = BB_SC_OK; status < BB_SC_STATUS_COUNT; ++status)
        assert(bb_sc_import_refusal(status, 0) == mapping[status]);
    assert(bb_sc_import_refusal(BB_SC_SIZE, BB_SC_MAX_INPUT_BYTES) == BB_SC_REFUSAL_WRONG_SIZE);
    assert(bb_sc_import_refusal(BB_SC_SIZE, sizeof(input)) == BB_SC_REFUSAL_TOO_LARGE);
    assert(bb_sc_import_refusal(BB_SC_STATUS_COUNT, 0) == BB_SC_REFUSAL_UNSUPPORTED);

    const bb_sc_options ps1 = {.target = BB_SC_PS1};
    bb_sc_options gba = {.target = BB_SC_GBA, .ram_bytes = 512};
    const bb_sc_options gb = {.target = BB_SC_GB_MBC3, .clock_only = true};
    empty_card();
    input[127] ^= 1;
    convert_refusal(ps1, BB_SC_CARD_BYTES, BB_SC_PS1_RAW, battery, sizeof(battery), BB_SC_CHECKSUM);
    input[0] = 0;
    convert_refusal(ps1, BB_SC_CARD_BYTES, BB_SC_PS1_RAW, battery, sizeof(battery), BB_SC_HEADER);

    memset(input, 0, sizeof(input));
    convert_refusal(gba, 512, BB_SC_FORMAT_COUNT, battery, sizeof(battery), BB_SC_ARGUMENT);
    convert_refusal(gba, 512, BB_SC_PS1_RAW, battery, sizeof(battery), BB_SC_UNSUPPORTED);
    convert_refusal(gba, 512, BB_SC_AUTO, battery, sizeof(battery), BB_SC_AMBIGUOUS);
    convert_refusal(gba, 8192, BB_SC_GBA_RAW, battery, sizeof(battery), BB_SC_WRONG_CHIP);
    convert_refusal(gba, BB_SC_GBA_BYTES, BB_SC_GBA_PADDED, battery, sizeof(battery), BB_SC_PADDING);
    convert_refusal(gba, sizeof(input), BB_SC_AUTO, battery, sizeof(battery), BB_SC_SIZE);
    convert_refusal(gba, 512, BB_SC_GBA_RAW, battery, sizeof(battery) - 1, BB_SC_OUTPUT_TOO_SMALL);
    convert_refusal(gba, 512, BB_SC_GBA_RAW, input, sizeof(input), BB_SC_OVERLAP);

    convert_refusal(gba, 528, BB_SC_GBA_MGBA_RTC, battery, sizeof(battery), BB_SC_WRONG_CLOCK);
    gba.gba_has_rtc = true;
    convert_refusal(gba, 528, BB_SC_GBA_MGBA_RTC, battery, sizeof(battery), BB_SC_CLOCK_DATA);
    input[513] = input[514] = input[520] = 1;
    convert_refusal(gba, 528, BB_SC_GBA_MGBA_RTC, battery, sizeof(battery), BB_SC_CLOCK_UNREPRESENTABLE);
    input[519] = 0x40;
    convert_refusal(gba, 528, BB_SC_GBA_MGBA_RTC, battery, sizeof(battery), BB_SC_NEED_UTC_OFFSET);
    input[0] = 1;
    convert_refusal(gb, 8, BB_SC_GB_GAMBATTE_RTC, battery, sizeof(battery), BB_SC_NEED_REFERENCE_TIME);
}

int main(void)
{
    nes_battery();
    import_metadata_gb();
    ps1_card_owner();
    import_refusals();
    puts("nes_battery, import_metadata_gb, ps1_card_owner, import_refusals passed");
    return 0;
}
