// Platform save moments and the waited GPU texture copy (bb_platform.c)
#pragma once
#include <3ds.h>

// The last game's saves at launch, on exit and in the menu.
enum { BB_SAVES_MENU, BB_SAVES_START, BB_SAVES_EXIT };
enum { BB_SAVES_GO, BB_SAVES_ASKED, BB_SAVES_SUSPENDED, BB_SAVES_WAITING, BB_SAVES_BUSY, BB_SAVES_CANCELED, BB_SAVES_CLOSE = -1 };   // CLOSE: the app is closing, stop now
int bb_platform_saves(int moment);
/* One launch owns its answer until it can settle or returns to the menu. */
typedef struct {
 u64 question_ticks;
 int answer;
 bool answered;
} bb_launch_save_choice;
int bb_platform_start_saves(bb_launch_save_choice *choice);
bool bb_platform_menu_running(void);
/* The settings file before the app ends: bounded, applet loop serviced, not started after an abandoned exit (true: on the card) */
bool bb_platform_settings_exit(void);
bool bb_launch_drain(const char *path);
bool bb_launch_take_prepared(void);
void bb_launch_cancel_prepared(void);
const char *bb_launch_wait_error(void);

void bb_sync_texture_copy(u32 *in, u32 indim, u32 *out, u32 outdim, u32 size, u32 flags);   // BreadBox: a GPU copy really waited for
