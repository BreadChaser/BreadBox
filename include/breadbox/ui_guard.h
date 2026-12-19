// The press guard for a dialog that loses progress (Reset, Start over, Lose the progress, Restore, Put back, a
// postcard Replace or Toss): besides the release latch every dialog has (the opening button must be let go and
// pressed again), its confirm button counts only after the dialog has been visible UI_GUARD_DESTRUCTIVE_TICKS
// (UI_MOTION_CLOCK_HZ, 1000 a second). B (cancel) always passes at once. Ordinary dialogs and pages have no dead
// time at all: a press that begins while they are visible is a deliberate press. Header only, free of the SDK, so
// the tests that cut ui.c apart can include it.
//
// ui_guard_t is the one clock of such a question, for every screen that asks one (the dialogs, the pause card's Replace and
// Toss, the PlayStation board's). Its age starts at the first frame the player could see the question: `skip` polls pass
// first (1 for a screen entered with its first poll before its first frame, 0 for a question asked in the middle of a
// loop: the next poll is after the frame that drew it). A gap between two polls longer than UI_GUARD_STALL_TICKS (the HOME
// Menu, a stall) starts the age again: the player has not seen the question for that long.
#pragma once
#include <stdbool.h>
#define UI_GUARD_DESTRUCTIVE_TICKS 560
#define ui_guard_keys(keys, age, min_age) ((age) < (min_age) ? (keys) & ~(KEY_A | KEY_X | KEY_Y) : (keys))
#define UI_GUARD_STALL_TICKS 500
typedef struct { unsigned skip, since, last; bool timed; } ui_guard_t;
/* A touch counts for a button that has just come on screen only once a scan has seen no finger down with the button
 * there: a finger already resting where it appears is not a press. Call once per scan with whether a finger is down;
 * it returns whether a touch press may count now. The same release latch the question cards keep (`released`). */
static inline bool ui_touch_armed(bool *armed, bool finger_down) { if (!finger_down) *armed = true; return *armed; }
static inline void ui_guard_arm(ui_guard_t *g, unsigned skip) { g->skip = skip; g->timed = false; }
/* Once per poll while the question is up; now: ui_motion_clock() (milliseconds, 24 bits). Returns how long it has been visible. */
static inline unsigned ui_guard_age(ui_guard_t *g, unsigned now)
{
	if (g->skip) { g->skip--; g->timed = false; g->last = now; return 0; }
	if (!g->timed || ((now - g->last) & 0xffffff) > UI_GUARD_STALL_TICKS) { g->timed = true; g->since = now; }
	g->last = now;
	return (now - g->since) & 0xffffff;
}
