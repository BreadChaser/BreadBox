#pragma once
#include <stdbool.h>

/* One foreground launch. Only the UI thread may report, outside a frame,
 * after dropping locks. A worker must be joined before leaving its phase.
 * Absolute permille milestones, clamped to 30..960. For unknown work give
 * its ceiling and expected active milliseconds. For measured work pass
 * the current milestone twice, and 0 ms. All calls are inert outside Play.
 * These calls present directly and never scan keys or run APT. */
void bb_loading_begin(const char *title, const char *path);
bool bb_loading_active(void);
bool bb_loading_visible(void);
void bb_loading_report(unsigned at, unsigned ceiling, unsigned expected_ms, bool cancel);
void bb_loading_tick(bool cancel);
void bb_loading_pause(bool paused);
void bb_loading_end(void);
void bb_loading_bottom(void *unused);
