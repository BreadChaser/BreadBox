/* The frame loop's two calls into frame_pace.h: its sleep, and its question whether there is a new picture.
 * emu.c keeps its pinned loop. It reaches these by name only. */
#include "frame_pace.h"
#include "cold_code.h"
#include "platform_video.h"
#include <3ds.h>

extern double ps1_frame_rate;            /* the loop's own rate (emu.c) */

/* In the initialized gap: the zeroed one is nearly full. */
static BB_MENU_DATA ps1_pace pace;
static BB_MENU_DATA u32 need;
static BB_MENU_DATA u32 sent_due;
static BB_MENU_DATA u32 sent_at;
static BB_MENU_DATA u32 tail;
static BB_MENU_DATA bool slept;
static BB_MENU_DATA bool waiting;
static BB_MENU_DATA bool owed;

/* The last refresh, or 0. One more than a few refreshes old is no guide: its callback was lost or the LCD was off. */
static u32 last_refresh(u32 now)
{
	u32 refresh = video_refresh_tick();
	return refresh && now - refresh < 4 * PACE_REFRESH ? refresh : 0;
}

BB_FRONTEND_COLD void ps1_frame_sleep(s64 ns)
{
	u32 now = (u32)svcGetSystemTick();
	u32 due = now + (u32)(ns * SYSCLOCK_ARM11 / 1000000000LL);
	ps1_pace_rate(&pace, ps1_frame_rate);
	ps1_frame_rate = ps1_pace_sleep(&pace, due, last_refresh(now));
	slept = true;
	svcSleepThread(ns);
}

/* The picture sent last has reached the LCD's queue: note how long after its frame's due time. */
static void collect(void)
{
	u32 count = __atomic_load_n(&video_top_swaps, __ATOMIC_ACQUIRE);
	if (!waiting || (s32)(count - need) < 0)
		return;
	waiting = false;
	if (count != need)
		return;                          /* a menu or a notice drew in between */
	u32 at = __atomic_load_n(&video_top_swap_tick, __ATOMIC_RELAXED);
	tail = at - sent_at;
	ps1_pace_ready(&pace, sent_due, at);
}

/* A finished picture still waits for the refresh, and a new one would be ready before it too. There are two screen
 * buffers: the new one would be drawn into the one on the LCD, and the finished one never shown. A guess from the last
 * picture's time, so only where the loop keeps its pictures apart. Elsewhere it would hold back good ones. */
static bool would_tear(u32 now)
{
	if (!ps1_pace_follows(&pace))
		return false;
	u32 refresh = last_refresh(now);
	return refresh && gspIsPresentPending(GSP_SCREEN_TOP) && PACE_REFRESH - (now - refresh) % PACE_REFRESH > tail;
}

BB_FRONTEND_COLD bool ps1_frame_changed(void)
{
	u32 now = (u32)svcGetSystemTick();
	if (!slept)
		ps1_pace_late(&pace, now);
	slept = false;
	collect();
	bool changed = video_display_changed() || owed;
	owed = changed && would_tear(now);
	if (!changed || owed)
		return false;
	need = (waiting ? need : __atomic_load_n(&video_top_swaps, __ATOMIC_ACQUIRE)) + 1;
	sent_due = pace.due;
	sent_at = now;
	return waiting = true;
}
