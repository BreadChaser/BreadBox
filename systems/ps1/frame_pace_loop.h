/* For the frame loop in emu.c only, after its other includes: it waits and asks for a new picture through frame_pace.c,
 * which steers the loop's rate (ps1_frame_rate) to the LCD. */
#ifndef PS1_FRAME_PACE_LOOP_H
#define PS1_FRAME_PACE_LOOP_H
#include <3ds.h>
#include <stdbool.h>
void ps1_frame_sleep(s64 ns);
bool ps1_frame_changed(void);
#define svcSleepThread ps1_frame_sleep
#define video_display_changed ps1_frame_changed
#endif
