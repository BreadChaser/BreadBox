/* The in-game bottom screen's idle dim: one timer and one decision for every system.
 *
 * Five rules.
 *  1. A touch on an awake screen does what it does awake, and every touch restarts the timer. A touch that lands on a
 *     dimmed screen only wakes it: the game sees nothing of it (no button, no Menu) until the finger lifts.
 *  2. The timer restarts in one place per cause: a bottom touch (bottom_dim_activity from the touch panel), a notice
 *     (the one function that draws notices, ui_game_notice), a game starting or coming back from the pause card
 *     (statsview_begin, retro_ctr), and anything that took the screen away: HOME, the lid and the pause card all end in
 *     playlog_pause(false), the one resume point the three runners share. Physical buttons used for play do not restart it.
 *  3. Dimmed, the bottom screen is drawn only when something on it changed (the normal dirty check), at the dim level.
 *  4. No system call per frame: the clock is read about four times a second whatever the frame rate. With the setting
 *     off every entry returns at once.
 *  5. One look: the shared black shade over what the system drew, the same one Game Boy and NES always had.
 *
 * Wiring (PlayStation and Game Boy Advance by link wraps, bottom_dim_hooks.c; the shared runner calls it directly):
 *   statsview_begin    begin       statsview_redraw   tick (and says whether a redraw is owed)
 *   statsview_draw     the veil    ui_play_poll       hide_touch: the PlayStation and Game Boy Advance panel
 *   ui_game_notice     activity    retro_ctr.c        begin, hide_touch (its one touch read), wanted, veil */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum {
	BD_IDLE_MS = 15000,    /* no touch for this long, then it dims */
	BD_BLACK = 255,        /* last fade step, before switching the backlight */
	BD_CHECK_MS = 250      /* the clock is read about this often (a loop that ticks less often reads at every tick) */
};

typedef struct {
	uint64_t deadline_ms, read_ms;
	uint16_t wait, calls;   /* ticks to skip before the next clock read; ticks since the last one */
	bool enabled;           /* Customize > Auto-dim bottom, read when a game starts */
	bool dimmed, switched;
	uint8_t shade;
	bool dirty;             /* the bottom screen is owed a redraw at the new level */
	bool restart;           /* activity since the last clock read */
	bool hidden;            /* the finger now down landed on a dimmed screen: hidden from the game until it lifts */
	bool fresh;             /* a game (re)started: the static screen is owed one draw */
} bottom_dim_t;
extern bottom_dim_t g_bottom_dim;

void bottom_dim_begin(bool enabled);   /* a game starts or comes back: awake, timer restarted */
bool bottom_dim_activity(void);        /* restarts the timer, lifts a dim; true = it was dimmed (redraw owed) */
bool bottom_dim_hide_touch(bool held, bool *woke);   /* the touch poll: true = hide this touch from the game (it woke the screen, and stays hidden until it lifts) */
/* Only developer builds carry a reason through the wake path. */
#if defined(BB_DEV_REMOTE) && BB_DEV_REMOTE && (defined(__3DS__) || defined(BB_LCD_TEST))
#define BD_LOG_SWITCHES 1
typedef enum {
 BD_IDLE, BD_TOUCH, BD_PAUSE, BD_NOTICE, BD_GAME_END, BD_SUSPEND, BD_SLEEP, BD_EXIT, BD_RESUME
} bd_reason;
void bottom_dim_resume_for(bd_reason reason);
#define bottom_dim_resume() bottom_dim_resume_for(BD_RESUME)
#else
#define BD_LOG_SWITCHES 0
#define bottom_dim_resume_for(reason) bottom_dim_resume()
void bottom_dim_resume(void);          /* HOME, the lid or the pause card gave the screen back: activity, and a static screen is owed a draw */
#endif
bool bottom_dim_tick(void);            /* once per frame (or per check): the idle clock; true = a redraw is owed */
bool bottom_dim_wanted(unsigned marks);   /* a static bottom screen (Game Boy, NES): draw now? Once after a (re)start, then only when
                                            * its marks changed or the dim level changed; the render target keeps the picture */
bool bottom_dim_paint(void);           /* the bottom screen is being drawn: clears the owed redraw; true = draw the dim */
void bottom_dim_veil(void);            /* the last bottom draw: the dim over everything */

#ifdef BB_DIM_HOST
void bottom_dim_test_clock(uint64_t now_ms);
unsigned bottom_dim_test_reads(void);   /* how many times the clock was read */
#endif
