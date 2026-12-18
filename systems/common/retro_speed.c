/* Fast forward and rewind frame policy for the shared libretro runner. GPL-2.0-or-later.
 * The same behaviour the player knows from GBA and PS1: the pair of FF keys toggles fast forward, the pair of
 * rewind keys steps back while held (about six history steps a second of game time, one every three shown frames),
 * rewind wins over fast forward, and a button that was still held when a menu closed must be let go first.
 * The pair's buttons never reach the game. The history itself is retro_rewind.c. */
#include "retro_speed.h"
#ifdef BB_RETRO_SPEED
#if defined(__3DS__)
#include "cold_code.h"
BB_MENU_OBJECT;
#endif
#ifdef BB_CORE_MEMORY_RULES
#define SPEED_SESSION BB_SESSION_BSS
#else
#define SPEED_SESSION
#endif
#include "retro_rewind.h"
#include "control_actions.h"

static bool ff_on SPEED_SESSION, rw_hold SPEED_SESSION, previous_toggle SPEED_SESSION, ff_arm SPEED_SESSION;
static uint32_t blocked SPEED_SESSION;
static unsigned step_phase SPEED_SESSION, step_frames SPEED_SESSION, pause_steps SPEED_SESSION;

void bb_speed_begin(uint32_t held, bool slow_capture)
{
	ff_on = rw_hold = previous_toggle = ff_arm = false;
	blocked = held;   /* buttons still held from the menu must be released first */
	step_phase = 0;
	unsigned interval = slow_capture ? BB_REWIND_OLD_INTERVAL : BB_REWIND_INTERVAL;
	step_frames = 3 * interval / BB_REWIND_INTERVAL;
	pause_steps = 180 / interval;   /* about three seconds of game time */
}

void bb_speed_pause(uint32_t held)
{
	ff_on = ff_arm;   /* the menu ends fast forward (unless its Fast forward row asked for it) */
	rw_hold = previous_toggle = ff_arm = false;
	blocked = held;
	step_phase = 0;
}

uint32_t bb_speed_input(uint32_t held, uint32_t ff, uint32_t rw)
{
	blocked &= held;
	uint32_t consumed = 0;
	bool toggle = ff && !(ff & blocked) && (held & ff) == ff;
	if (toggle)
		consumed |= ff;
	rw_hold = rw && !(rw & blocked) && (held & rw) == rw;
	if (rw_hold)
		consumed |= rw;
	if ((toggle && !previous_toggle) || control_mapped_speed.toggle)
		ff_on = !ff_on;
	previous_toggle = toggle;
	rw_hold |= control_mapped_speed.rewind;
	if (rw_hold)
		ff_on = false;   /* rewind takes priority over fast forward */
	return held & ~consumed;
}

bool bb_speed_ff(void) { return (ff_on || control_mapped_speed.hold) && !rw_hold; }
bool bb_speed_rewinding(void) { return rw_hold; }
void bb_speed_ff_next(void) { ff_arm = true; }

int bb_speed_rewind_frame(bool *restart)
{
	*restart = false;
	if (!bb_rewind_active())
		return BB_SPEED_REWIND_OFF;
	if (++step_phase < step_frames)
		return BB_SPEED_REWIND_STEPPED;
	step_phase = 0;
	bb_state_result r;
	int step = bb_rewind_step(&r);
	if (step > 0)
		return BB_SPEED_REWIND_STEPPED;
	if (!step)
		return BB_SPEED_REWIND_END;
	if (step == BB_REWIND_REFUSED)
		return BB_SPEED_REWIND_REFUSED;
	*restart = r == BB_STATE_PARTLY;   /* never play on in a half-restored game */
	return BB_SPEED_REWIND_FAILED;
}

int bb_speed_back(void)
{
	unsigned done = 0;
	bb_state_result r = BB_STATE_OK;
	while (done < pause_steps && bb_rewind_active()) {
		int step = bb_rewind_step(&r);
		if (step == BB_REWIND_REFUSED)   // the card did not take the game's save: no second try for the other steps
			return done ? (int)done : BB_SPEED_BACK_REFUSED;
		if (step < 0)
			return r == BB_STATE_PARTLY ? BB_SPEED_RESTART : -1;
		if (!step)
			break;
		done++;
	}
	step_phase = 0;
	return (int)done;
}

void bb_speed_capture(void) { bb_rewind_capture(); }
void bb_speed_reset(void) { bb_rewind_reset(); step_phase = 0; }
unsigned bb_speed_history_kib(void) { return (unsigned)(bb_rewind_bytes() / 1024); }
#endif
