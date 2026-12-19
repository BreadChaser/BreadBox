/* Raw user entries for adapters with their own list limits. GPL-2.0-or-later. */
#ifndef BB_CHEAT_FILE_H
#define BB_CHEAT_FILE_H
#include <stddef.h>
#include "bb_cheats.h"

const char *bb_cheat_file_limit_message(void);

/* Open the user's file in a configured, empty cheat view. */
bool bb_cheat_file_open(bb_cheats *, const char *system, const char *key);
/* Rows exclude bundled entries. Returns -1 if the view is unavailable. */
int bb_cheat_file_rows(bb_cheats *);
/* The span is valid until the view is edited or closed. It need not be NUL-terminated. */
const char *bb_cheat_file_code(bb_cheats *, unsigned row, size_t *size, bool *enabled);
bool bb_cheat_file_enable(bb_cheats *, unsigned row, bool enabled);
#endif
