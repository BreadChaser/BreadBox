#pragma once

#include <stdbool.h>
#include <stddef.h>

// The on-card startup parser is the only caller that can request Old mode.
void bb_oldmode_startup_word(const char *word);
bool bb_oldmode_requested(bool remote_authorized, bool physical_new);

bool bb_oldmode_begin(bool remote_authorized);
void bb_oldmode_finish_startup(void);
const char *bb_oldmode_console(void);
const char *bb_oldmode_batch_console(void);
size_t bb_oldmode_status(char *out, size_t size);
