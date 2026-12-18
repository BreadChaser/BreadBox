/* The battery seal of game-folder builds (BB_PROGRESS_PATHS): a small record beside a game's battery file that names the
 * battery before and after each write (size, FNV-1a and CRC32), so a missing or foreign battery is damage, never a blank
 * start. Used only by the save service (bb_save.c); the record's format is BBP_BATTERY_SEAL_* in bb_progress_files.h. */
#ifndef BATTERY_SEAL_H
#define BATTERY_SEAL_H
#include "bb_progress_build.h"
#include "safefile.h"
#include "history.h"
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#if BB_PROGRESS_PATHS
/* Write the seal for a battery write from prev (NULL: none) to next. true when the battery has no seal (old layout). */
bool battery_seal_write(const char *battery, const void *prev, size_t prev_len, const void *next, size_t next_len);
/* A seal under any candidate name means a save existed: its battery gone is damage, never a blank start. */
safe_name_t battery_seal_present(const char *battery);
/* data is the battery named by the seal (before or after its last write), or there is no seal to check against. */
bool battery_seal_matches(const char *battery, const void *data, size_t len);
/* The newest ring backup in history group `key` the seal names (any entry); no seal: the newest, *unproven (the player's
 * alone). *pin: the CRC32 of the chosen copy. */
bool battery_seal_backup(const char *key, const char *battery, size_t ram_bytes, hist_entry_t *e, bool *unproven, uint32_t *pin);
#endif

#endif
