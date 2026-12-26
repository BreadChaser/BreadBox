#pragma once
#include <stdbool.h>

bool aptMainLoop(void);
bool aptShouldClose(void);
bool gspHasGpuRight(void);

#ifdef __3DS__
void bb_settings_watch_read(int *stop);
bool bb_settings_visible(void);
bool bb_settings_turn(void);
#else
static inline bool bb_settings_visible(void)
{
 return !aptShouldClose() && gspHasGpuRight();
}

static inline bool bb_settings_turn(void)
{
 return aptMainLoop() && bb_settings_visible();
}
#endif
