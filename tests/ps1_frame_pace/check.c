/* Runs systems/ps1/frame_pace.c in the frame loop's order on a simulated console: a system tick, an LCD that shows
 * the last finished picture at each refresh, and a GPU that needs a few milliseconds. Counts pictures that never
 * reached the LCD and refreshes that repeated one. `clock` paces as the loop did before, by its clock alone. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <3ds.h>
#include "platform_video.h"
#include "frame_pace.h"

#define MS(x) ((uint64_t)((x) * 268111.856))
#define LCD 4481227u                    /* as measured: 90 ticks longer than the nominal value the pacer knows */

double ps1_frame_rate;
void ps1_frame_sleep(s64 ns);
bool ps1_frame_changed(void);
u32 video_top_swaps, video_top_swap_tick;

static uint64_t now, ready_at;          /* ready_at: the GPU's picture in flight, 0 for none */
static bool picture, queued;
static unsigned lost, held, shown, gap_wanted;
static uint64_t last_shown;

static void finish(void)                /* the GPU is done: hand the picture to the LCD */
{
	if (!ready_at || ready_at > now) return;
	uint64_t refresh = last_shown;
	(void)refresh;
	video_top_swap_tick = (u32)ready_at;
	video_top_swaps++;
	ready_at = 0;
	queued = true;
}
/* advance, showing the queued picture at each refresh on the way */
static void advance(uint64_t to)
{
	while (now < to) {
		uint64_t edge = (now / LCD + 1) * LCD, next = to < edge ? to : edge;
		if (ready_at && ready_at <= next) { now = ready_at; if (queued) lost++; finish(); }
		now = next;
		if (now == edge && queued) {
			uint64_t n = now / LCD;
			if (last_shown && n - last_shown > gap_wanted) held++;
			last_shown = n; queued = false; shown++;
		}
	}
}
u64 svcGetSystemTick(void) { return now; }
void svcSleepThread(s64 ns) { if (ns > 0) advance(now + (uint64_t)(ns * 0.268111856)); }
static uint64_t frozen;                 /* the refresh callback was lost at this time, 0: it runs */
u32 video_refresh_tick(void) { return (u32)((frozen ? frozen : now) / LCD * LCD) | 1; }
bool gspIsPresentPending(unsigned screen) { assert(!screen); return queued; }
bool video_display_changed(void) { return picture; }

/* `work`: emulation time of a frame, `gpu`: from its end to the finished picture, in ms */
typedef struct { const char *name; double fps, base, spread, spike, gpu; unsigned every, spike_every; double odd_work, odd_gpu; } scene;

static bool lose_refresh;
static void play(const scene *s, bool clock, unsigned start, unsigned frames)
{
	frozen = 0;
	now = MS(100) + start * (uint64_t)LCD / 8; ready_at = 0; queued = false; last_shown = 0;
	lost = held = shown = 0; gap_wanted = s->every;
	ps1_frame_rate = s->fps;
	srand(7);
	uint64_t due = now;
	for (unsigned i = 0; i < frames; i++) {
		if (i == 600) { lost = held = shown = 0; if (lose_refresh) frozen = now; }   /* ten seconds to settle */
		uint64_t step = (uint64_t)(SYSCLOCK_ARM11 / ps1_frame_rate);
		if (now < due) {
			s64 ns = (due - now) * 1000000000ULL / SYSCLOCK_ARM11;
			if (clock) svcSleepThread(ns); else ps1_frame_sleep(ns);
		} else if (now > due + 3 * step) due = now - 3 * step;
		due += step;
		double work = s->base + s->spread * (rand() % 1000) / 1000;
		if (s->spike_every && i % s->spike_every == 0) work = s->spike;
		double gpu = s->gpu;
		if (s->odd_work && i & 1) { work = s->odd_work; gpu = s->odd_gpu; }
		advance(now + MS(work));
		picture = i % s->every == 0;
		if (clock ? picture : ps1_frame_changed()) {
			if (ready_at) advance(ready_at);     /* presenting waits for the GPU's last frame */
			ready_at = now + MS(gpu);
		}
		advance(now + MS(.3));
	}
}

int main(void)
{
	static const scene light = { "light 60", 59.8173, 3.4, 1.8, 0, 4.4, 1, 0, 0, 0 };
	static const scene heavy = { "heavy 60", 59.8173, 7, 3, 17, 5.9, 1, 12, 0, 0 };
	static const scene half = { "30 a second", 59.8173, 5, 3, 0, 3.8, 2, 0, 0, 0 };
	static const scene *const all[] = { &light, &heavy, &half };
	for (unsigned k = 0; k < 3; k++) {
		unsigned was = 0, is = 0;
		for (unsigned start = 0; start < 8; start++) {
			play(all[k], true, start, 5000);  was += lost + held;
			play(all[k], false, start, 5000); is += lost + held;
			assert(ps1_frame_rate > 59.5 && ps1_frame_rate < 60.1);   /* the sound can follow */
		}
		printf("%-12s uneven pictures in 8 x 73 s: by the clock %u, on the LCD %u\n", all[k]->name, was, is);
		assert(was > 100);                   /* the fault is really in the scene */
		assert(is * 10 < was);
	}
	/* A 50 Hz game cannot follow this LCD. Its rate is left alone. */
	static const scene pal = { "50 Hz", 49.7614, 4, 2, 0, 4, 1, 0, 0, 0 };
	play(&pal, false, 3, 2000);
	assert(ps1_frame_rate == 49.7614 && !lost);

	/* Games that do not follow the LCD: too heavy to wait, or 50 Hz. Nothing may be held back there, however the GPU's time
	 * varies: every picture that reached the LCD by the clock still does. */
	static const scene slow = { "too heavy", 59.81733, 22, 0, 0, 2, 1, 0, 13, 6 };
	static const scene uneven_pal = { "50 Hz, uneven", 49.74682, 22, 0, 0, 2, 1, 0, 12, 6 };
	static const scene *const free_running[] = { &slow, &uneven_pal };
	for (unsigned k = 0; k < 2; k++)
		for (unsigned start = 0; start < 8; start++) {
			play(free_running[k], true, start, 5100);  unsigned clock = shown;
			play(free_running[k], false, start, 5100); if (!start) printf("%-12s pictures shown: by the clock %u, now %u\n", free_running[k]->name, clock, shown);
			assert(shown + 2 >= clock);
		}

	/* The refresh is no longer heard of (it was, once, after the HOME Menu): pace by the clock, not by an old refresh. */
	{
		unsigned was = 0, is = 0;
		for (unsigned start = 0; start < 8; start++) {
			play(&light, true, start, 5000);  was += lost + held;
			lose_refresh = true; play(&light, false, start, 5000); lose_refresh = false; is += lost + held;
			assert(ps1_frame_rate == 59.8173);
		}
		printf("refresh lost uneven pictures: by the clock %u, now %u\n", was, is);
		assert(is * 10 < was * 12);
	}

	/* The loop choosing a rate of its own (video mode, self-check) starts over from it. */
	ps1_pace p = {0};
	ps1_pace_rate(&p, 59.8173);
	double locked = ps1_pace_sleep(&p, 1000000, 5);
	assert(locked != 59.8173);
	ps1_pace_rate(&p, locked); assert(p.native == 59.8173);
	ps1_pace_rate(&p, 49.7614); assert(p.native == 49.7614 && ps1_pace_sleep(&p, 9, 5) == 49.7614);
	/* Fast forward never waits. What it does must not teach the pacer. */
	memset(&p, 0, sizeof(p)); ps1_pace_rate(&p, 59.8173);
	for (unsigned i = 0; i < 100; i++) { ps1_pace_late(&p, i * 1000); ps1_pace_ready(&p, p.due, p.due + 5); }
	assert(p.all <= 8);
	return 0;
}
