#ifndef BB_GBA_KIND_H
#define BB_GBA_KIND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    BB_GBA_KIND_UNKNOWN,
    BB_GBA_KIND_SRAM,
    BB_GBA_KIND_FLASH,
    BB_GBA_KIND_EEPROM
} bb_gba_save_kind;

typedef struct {
    bb_gba_save_kind kind;
    size_t ram_bytes[2];  /* Second entry is zero except for the two EEPROM capacities. */
    bool has_rtc;
} bb_gba_kind;

enum { BB_GBA_KIND_MIN_SCRATCH = 192 };

/* Fill the entire requested span, or return false. Offsets increase without gaps. */
typedef bool (*bb_gba_kind_reader)(void *arg, size_t offset, void *dest, size_t bytes);

/* Project gpSP's launch metadata with automatic RTC, for an already verified ROM.
 * Pass the raw four header code bytes and mapped, uncompressed byte count before
 * page rounding (at most 32 MiB). The caller owns the read buffer. UNKNOWN
 * clears both sizes and the clock flag and cannot be used to convert a save. */
bb_gba_kind bb_gba_kind_detect(const unsigned char game_code[4], size_t rom_bytes,
                              bb_gba_kind_reader read, void *arg,
                              void *scratch, size_t scratch_bytes);

/* Import only. On a clean UNKNOWN accept one unambiguous signature family
 * across the mapped ROM, except Flash 128. Same reader contract, no second pass. */
bb_gba_kind bb_gba_kind_import(const unsigned char game_code[4], size_t rom_bytes,
                              bb_gba_kind_reader read, void *arg,
                              void *scratch, size_t scratch_bytes);

#endif
