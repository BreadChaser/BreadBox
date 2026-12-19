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
/* Drain the asynchronous writer during close, with the active-time watchdog. */
bool bb_platform_exit_drain_saves(void);
/* These calls may run inside an APT hook. On a stalled CIA save they end the
 * process while the worker still owns its files and buffers. */
void bb_platform_join_save(void *thread);
/* Each step waits up to the supplied nanoseconds. True means it completed. */
typedef bool (*bb_close_wait_step)(void *,uint64_t);
bool bb_platform_watch_close(bb_close_wait_step step,void *arg);
/* Run a file-only operation and wait for it on CIA Close. False leaves the
 * operation with the caller when a worker is unavailable or Close is not active. */
bool bb_platform_try_close_save(void (*run)(void *),void *arg);
void bb_platform_exit_terminal(void);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* Runs optional metadata work after a new folder settles. 0: no new folder, so the caller owns the work;
 * 1: handled, -1: the player left the launch wait. */
int bb_launch_after_folder(void (*run)(void *),void *arg);
#endif
bool bb_launch_drain(const char *path);
bool bb_launch_take_prepared(void);
void bb_launch_cancel_prepared(void);
const char *bb_launch_wait_error(void);

void bb_sync_texture_copy(u32 *in, u32 indim, u32 *out, u32 outdim, u32 size, u32 flags);   // BreadBox: a GPU copy really waited for
