#ifndef BB_SAVE_CONVERT_H
#define BB_SAVE_CONVERT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    BB_SC_CARD_BYTES = 128 * 1024,
    BB_SC_GBA_BYTES = 128 * 1024,
    BB_SC_NES_BYTES = 8 * 1024,
    BB_SC_MAX_INPUT_BYTES = 2 * (BB_SC_GBA_BYTES + 512), /* Two complete GBA VC records. */
    BB_SC_GB_RTC_BYTES = 36,
    BB_SC_GBA_RTC_BYTES = 24
};

typedef enum {
    BB_SC_PS1,
    BB_SC_GBA,
    BB_SC_GB,
    BB_SC_GB_MBC2,
    BB_SC_GB_MBC3,
    BB_SC_NES
} bb_sc_target;

typedef enum {
    BB_SC_AUTO,
    BB_SC_PS1_RAW,
    BB_SC_PS1_GME,
    BB_SC_PS1_VGS,
    BB_SC_PS1_VMP,
    BB_SC_GBA_RAW,
    BB_SC_GBA_EEPROM_SWAPPED,
    BB_SC_GBA_PADDED,
    BB_SC_GBA_PADDED_SWAPPED,
    BB_SC_GBA_VBA_SRM,
    BB_SC_GBA_MGBA_RTC,
    BB_SC_GBA_VC,
    BB_SC_GBA_VC_SECOND,
    BB_SC_GB_RAW,
    BB_SC_GB_SHORT,
    BB_SC_GB_MBC2_UNPACKED,
    BB_SC_GB_MBC2_PACKED,
    BB_SC_GB_RTC44,
    BB_SC_GB_RTC48,
    BB_SC_GB_GAMBATTE_RTC,
    BB_SC_GB_SAMEBOY_RTC,
    BB_SC_GB_SAMEBOY_RTC_X86,
    BB_SC_NES_RAW,
    BB_SC_FORMAT_COUNT
} bb_sc_format;

#define BB_SC_CANDIDATE(format) (UINT32_C(1) << (format))

typedef enum {
    BB_SC_OK,
    BB_SC_AMBIGUOUS,
    BB_SC_ARGUMENT,
    BB_SC_UNSUPPORTED,
    BB_SC_SIZE,
    BB_SC_HEADER,
    BB_SC_CHECKSUM,
    BB_SC_WRONG_CHIP,
    BB_SC_PADDING,
    BB_SC_WRONG_CLOCK,
    BB_SC_CLOCK_DATA,
    BB_SC_CLOCK_UNREPRESENTABLE,
    BB_SC_NEED_UTC_OFFSET,
    BB_SC_NEED_REFERENCE_TIME,
    BB_SC_OUTPUT_TOO_SMALL,
    BB_SC_OVERLAP,
    /* Import metadata and card ownership checks share these statuses. */
    BB_SC_NO_BATTERY,
    BB_SC_PS1_ONLY_OTHER_GAMES,
    BB_SC_PS1_NO_RECOGNIZABLE_SAVES,
    BB_SC_PS1_DAMAGED,
    BB_SC_STATUS_COUNT
} bb_sc_status;

#define BB_SC_PS1_HAS_THIS_GAME BB_SC_OK

typedef struct {
    bb_sc_target target;
    /* Physical RAM size, independently established from the cartridge.
     * PS1 takes zero, GB MBC2 takes 512, and an RTC-only MBC3 takes zero. */
    size_t ram_bytes;
    bool gba_has_rtc;
    bool discard_footer_clock; /* Validate an attached clock even if it cannot be represented. */
    bool clock_only;             /* Separate GB MBC3 .rtc input instead of battery file. */
    bool have_utc_offset;
    int utc_offset_minutes;      /* East of UTC at the mGBA footer's encoded local date. */
    uint64_t reference_time;     /* Current Unix seconds for GB RTC imports, zero if unknown. */
} bb_sc_options;

typedef struct {
    uint64_t title_id;
    uint32_t save_count;
} bb_sc_vc_record;

typedef struct {
    bb_sc_status status;
    bb_sc_format format;         /* Selected format or BB_SC_AUTO. */
    uint32_t candidates;         /* BB_SC_CANDIDATE values. */
    size_t battery_bytes;
    size_t rtc_bytes;
    bb_sc_vc_record vc[2];      /* Header IDs and counters for the detected VC records. */
} bb_sc_result;

/* Inspect the bytes without paths, filename extensions, or host time. The target
 * must be known independently of the save. Equivalent producer layouts share a
 * single format. Choose from candidates explicitly when detection is ambiguous.
 * Inputs larger than BB_SC_MAX_INPUT_BYTES return BB_SC_SIZE. */
bb_sc_result bb_save_convert_detect(const bb_sc_options *options,
                                   const void *input, size_t input_bytes);

/* Revalidate the input and emit BreadBox battery/RTC bytes. AUTO works only
 * with a unique candidate. Failure leaves both outputs untouched. Use separate
 * buffers for input and each output. A zero-length output can be NULL. */
bb_sc_result bb_save_convert(const bb_sc_options *options,
                             const void *input, size_t input_bytes,
                             bb_sc_format format, void *battery, size_t battery_capacity,
                             void *rtc, size_t rtc_capacity);

#endif
