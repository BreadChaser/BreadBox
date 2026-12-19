/* GPL-2.0-or-later. What bb_save.c calls in battery_pin.c (pin the save in Backups in front of the first write an older
 * game's state makes it lose). Each call has the signature of the plain call it replaces in bb_save.c, so bb_save.c's
 * functions keep their sizes in the legacy menu placement. The app always links battery_pin.c; a host test that links
 * bb_save.c alone gets the plain calls from the weak definitions below (host builds only). */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <zlib.h>
#include "history.h"
#include "safefile.h"
bool battery_pin_history_add(const char *key, hist_kind_t kind, const char *ext, const void *data, size_t n);
void *battery_pin_image_copy(void *dst, const void *src, size_t n);   /* the state's comparison image of the battery (marked while the pin is armed) */
void *battery_pin_image_adopt(void *dst, const void *card_save, size_t n);   /* a state loaded: the card's save goes back into the core; the image is only compared */
uint32_t battery_pin_crc(uint32_t seed, const void *data, size_t n);   /* the session's first battery CRC: the pin starts */
void *battery_pin_state_file(const char *path, const safe_format_t *fmt, unsigned skip, safe_info_t *info);   /* a state file read */
#ifndef __3DS__
__attribute__((weak)) bool battery_pin_history_add(const char *k, hist_kind_t kind, const char *ext, const void *d, size_t n) { return history_add_quiet(k, kind, ext, d, n); }
__attribute__((weak)) void *battery_pin_image_copy(void *dst, const void *src, size_t n) { return memcpy(dst, src, n); }
__attribute__((weak)) void *battery_pin_image_adopt(void *dst, const void *src, size_t n) { return memcpy(dst, src, n); }
__attribute__((weak)) uint32_t battery_pin_crc(uint32_t seed, const void *d, size_t n) { return crc32(seed, d, n); }
__attribute__((weak)) void *battery_pin_state_file(const char *path, const safe_format_t *fmt, unsigned skip, safe_info_t *info) { return safe_load(path, fmt, skip, info); }
#endif
