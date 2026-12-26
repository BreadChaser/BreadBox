// Host regression test for the sound reserve of a game that runs a little under full speed.
// The real platform/3ds/audio.c, audio_resample.c and audio_tsm.c play frame times recorded on an Old 3DS
// (frames.h) against the stand-in DSP of tests/common/fake_ndsp.h.
//
// The fault: with 2 to 15 % of the sound missing, the queue's own up and down (one frame of sound per delivery)
// crossed the level at which the wanted stretch is zero. The stretch then ended, and it could only start again
// from a half-empty average or from the nearly-empty rule at a third of the cushion. So the queue fell to that
// third again and again, and a slow frame there emptied it. A game that got faster sounded worse.
// Now the stretch is paused there (its state goes below zero) and returns as the queue comes down.
#define _GNU_SOURCE
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../common/fake_ndsp.h"
#include "frames.h"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
// Every failed expectation is shown, not only the first.
static int failed;
#define expect(what) ((what) ? (void)0 : (void)(failed++, printf("FAILED line %d: %s\n", __LINE__, #what)))

typedef struct {
	unsigned writes;      // deliveries counted
	unsigned low;         // of them, with less than a third of the cushion left to play
	unsigned ended;       // the stretch ended while more than 2 % of the sound was still missing
	unsigned stretched;   // deliveries with the stretch on
	unsigned dry;         // times the DSP had nothing left
	u32 highest;          // most that ever waited to be played
} outcome;

static double dsp_accum, owed;
static long tone_at;

// What the DSP can still play: handed over and not played yet.
static u32 reserve(void)
{
	double q = 0;
	for (u32 i = fake_q_head; i != fake_q_tail; i++)
		q += fake_q[i % 32]->nsamples;
	return (u32)(q - fake_play_pos);
}

static void start(double rate)
{
	fake_tick = 1000;
	fake_rate = rate;
	dsp_accum = owed = 0;
	bool ok = audio_init(rate);
	assert(ok);
	audio_pause(false);
}

// `seconds` pass, then one frame's sound arrives (`sound` samples; none when the caller mutes, as in fast forward).
static void deliver(double seconds, double sound, outcome *o)
{
	static int16_t pcm[1024 * 2];
	u32 dry = fake_dry_times;
	fake_tick += (u64)(seconds * (double)SYSCLOCK_ARM11);
	fake_ndsp_advance(seconds, &dsp_accum);
	u32 left = reserve();
	owed += sound;
	size_t n = (size_t)owed;
	owed -= n;
	if (!n)
		return;
	for (size_t i = 0; i < n; i++, tone_at++)
		pcm[i * 2] = pcm[i * 2 + 1] = (int16_t)(6000 * sin(2 * M_PI * 220 / 44100 * tone_at) + 5000 * sin(2 * M_PI * 331 / 44100 * tone_at));
	bool on = rs.slow != 0;
	audio_write(pcm, n);
	if (!o)
		return;
	o->writes++;
	o->low += left < TARGET_QUEUE / 3;
	o->ended += on && rs.slow == 0 && rs.deficit > 0.02f;   // paused is below zero, ended is zero
	o->stretched += rs.slow > 0;
	o->dry += fake_dry_times - dry;
	if (left + cur_fill > o->highest)
		o->highest = left + cur_fill;
}

// A recorded pass, played for `seconds`: once from its start (with the loading of its saved state), then its play
// again and again. The first three seconds after a load are not counted, as in the speed runs.
static outcome recorded(const uint16_t *steps, size_t n, double sound, double seconds)
{
	outcome o = {0};
	size_t play = 0;
	for (size_t i = 0; i < n; i++)
		if (steps[i] > 5000)
			play = i + 1;
	double t = 0, counted_from = 0;
	for (size_t i = 0; t < seconds; i = i + 1 < n ? i + 1 : play) {
		double step = steps[i] / 10000.0;
		t += step;
		if (i < play)
			counted_from = t + 3;
		deliver(step, sound, t >= counted_from ? &o : NULL);
	}
	return o;
}

// A game at a steady share of full speed.
static outcome steady(double speed, double sound, double seconds)
{
	outcome o = {0};
	double step = sound / fake_rate / speed;
	for (double t = 0; t < seconds; t += step)
		deliver(step, sound, &o);
	return o;
}

static void report(const char *name, outcome o)
{
	printf("  %-34s under a third of the cushion %5.1f %% of deliveries, stretch ended while short %3u times, DSP empty %3u times, stretched %5.1f %%, highest %u\n",
		name, o.writes ? 100.0 * o.low / o.writes : 0, o.ended, o.dry, o.writes ? 100.0 * o.stretched / o.writes : 0, (unsigned)o.highest);
}

int main(void)
{
	const double sound = 44100 / 59.82;
	outcome o;

	// 1. The four recorded games, two minutes each: the stretch never ends while sound is missing. With that the
	//    queue is under a third of its cushion, and the DSP empty, only around the games' own long frames (50 ms
	//    in Crash Team Racing, 160 ms in Crash Bandicoot) and where under 2 % is missing (Silent Hill), which no
	//    stretch covers. Before the fix the stretch ended 16, 60, 40 and 31 times, the DSP was empty 16, 4, 14
	//    and 21 times, and Klonoa and Silent Hill were under the third in 10 and 9 % of the deliveries.
	static const struct { const char *name; const uint16_t *steps; size_t n; double sound; double low; unsigned dry; } games[] = {
		{ "Crash Team Racing (88 % speed)", frames_crash_team_racing, COUNT(frames_crash_team_racing), sound_crash_team_racing, 1.5, 12 },
		{ "Klonoa (96 %)", frames_klonoa, COUNT(frames_klonoa), sound_klonoa, 1, 1 },
		{ "Silent Hill (98 %)", frames_silent_hill, COUNT(frames_silent_hill), sound_silent_hill, 7.5, 5 },
		{ "Crash Bandicoot (93 %)", frames_crash_bandicoot, COUNT(frames_crash_bandicoot), sound_crash_bandicoot, 3, 18 },
	};
	for (size_t g = 0; g < COUNT(games); g++) {
		start(44100);
		o = recorded(games[g].steps, games[g].n, games[g].sound, 120);
		report(games[g].name, o);
		expect(o.ended == 0);
		expect(o.low * 100.0 <= games[g].low * o.writes);
		expect(o.dry <= games[g].dry);
		audio_exit();
	}

	// 2. A full-speed game, and a movie in it, never stretch: the changed rule is not reached.
	start(44100);
	o = steady(1.0, sound, 60);
	report("full speed", o);
	expect(o.stretched == 0 && o.low == 0 && o.dry == 0);
	//    Also not with the slow frames a full-speed game has (one of 24 ms every two seconds, made up by the next).
	for (int i = 0; i < 3600; i++) {
		double step = sound / 44100;
		deliver(i % 120 == 60 ? step + 0.0075 : i % 120 == 61 ? step - 0.0075 : step, sound, &o);
	}
	expect(o.stretched == 0 && o.dry == 0);

	// 3. Fast forward and Rewind hand no sound over, a loaded state stalls the game: the output sees 1.4 or 3
	//    seconds of nothing, refills with the stretch, and is back to plain full speed within four seconds.
	for (int stall = 0; stall < 2; stall++) {
		deliver(stall ? 3.0 : 1.4, 0, NULL);
		outcome after = steady(1.0, sound, 4);
		expect(after.stretched > 0 && after.ended == 0);
		expect(rs.slow == 0 && !audio_tsm_busy(&tsm));
		after = steady(1.0, sound, 10);
		report(stall ? "full speed after 3 s of nothing" : "full speed after 1.4 s of nothing", after);
		expect(after.stretched == 0 && after.low == 0 && after.dry == 0);
		expect(after.highest < TARGET_QUEUE * 2);
	}
	audio_exit();

	// 4. A slow game, then pause and going on: the pause forgets the stretch, and it works again afterwards.
	start(44100);
	recorded(frames_crash_team_racing, COUNT(frames_crash_team_racing), sound_crash_team_racing, 20);
	expect(rs.slow > 0);
	audio_pause(true);
	expect(rs.slow == 0 && rs.deficit == 0);
	fake_tick += 5 * SYSCLOCK_ARM11;
	audio_pause(false);
	o = recorded(frames_crash_team_racing, COUNT(frames_crash_team_racing), sound_crash_team_racing, 60);
	report("Crash Team Racing after a pause", o);
	expect(o.ended == 0 && o.low * 100.0 <= 3 * o.writes);
	//    Then the scene gets light: at full speed the stretch ends for good within four seconds.
	steady(1.0, sound, 4);
	expect(rs.slow == 0 && !audio_tsm_busy(&tsm));
	o = steady(1.0, sound, 10);
	report("full speed after the slow game", o);
	expect(o.stretched == 0 && o.dry == 0);
	audio_exit();

	// 5. A game change to a system of 32768 Hz (GBA; Game Boy and NES use this output the same way): nothing
	//    at full speed, the same help at 93 %.
	start(32768);
	o = steady(1.0, 32768 / 59.7275, 30);
	report("32768 Hz system, full speed", o);
	expect(o.stretched == 0 && o.low == 0 && o.dry == 0);
	o = steady(0.93, 32768 / 59.7275, 60);
	report("32768 Hz system, 93 % speed", o);
	expect(o.ended == 0 && o.low * 100.0 <= 3 * o.writes);
	audio_exit();

	// 6. With the stretch setting off there is no stretch, however slow the game.
	g_cfg.audio_stretch = 0;
	start(44100);
	o = recorded(frames_crash_team_racing, COUNT(frames_crash_team_racing), sound_crash_team_racing, 30);
	expect(o.stretched == 0);
	audio_exit();
	g_cfg.audio_stretch = 1;

	puts(failed ? "audio reserve: FAILED" : "audio reserve: OK");
	return failed != 0;
}
