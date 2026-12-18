#pragma once

#include "r15_screens.h"

struct bb_system;

// Optional in builds that omit the shortcut editor.
extern const char bb_forwarder_shortcut_label[] __attribute__((weak));
void bb_forwarder_ui_open(const struct bb_system *, const char *path, const char *key,
 const char *title, void (*top)(void *), void *ud) __attribute__((weak));
/* Show the "new in this version" star wherever the shortcut row appears. */
#define BB_CARD_SHORTCUT_NEW 1

static inline r15_row_view bb_forwarder_shortcut_row(bool starred)
{
 return (r15_row_view){bb_forwarder_shortcut_label, ">", false, false, starred ? R15_VALUE_NEW : 0};
}
