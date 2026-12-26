// Rewind (per game on the New 3DS). Once per second the game state is
// captured; the difference from the previous capture is compressed and kept
// in a history of about REWIND_MB megabytes. Stepping back applies those
// differences in reverse. The comparing and compressing run on a worker on
// the New 3DS's spare core, so the game only pays for the capture itself.
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include "libretro.h"
#include "app_log.h"
#include "rewind.h"
#include "cheat_codes.h"
#include "presets.h"
#include "app_main.h"
#include "bb_platform.h"
#include "statefile.h"
#include "cold_code.h"
#include "rewind_vram.h"
#include "../../core/plugins/gpu_pica/gpu_pica_thread.h"
#include "../../core/plugins/gpulib/psx3d_frameskip.h"

#define REWIND_MB  24
#define CAPTURE_SLACK 3     // prefer a held picture, even in a 15 fps game
#define MAX_STEPS  1024
// The core's one-byte HLE flag leaves its large memory records at offset 1 mod 4.
#define CAPTURE_PREFIX 3

static u32 *cur, *next;      // newest state, and the capture being added
static u32 *scratch;         // worst-case compressed delta
static size_t words;         // state size in words
static void *steps[MAX_STEPS];
static size_t step_bytes[MAX_STEPS];
static int first, count;     // ring of compressed deltas, oldest at first
static size_t total;
static bool have_cur, active;
// busy: the worker owns cur/next/the ring until it clears it (release), the
// game thread reads it with acquire; quit only stops the worker
static bool busy;
static bool quit;
BB_LATE_BSS static rewind_vram *vram;
BB_LATE_BSS static bool discard_capture;
static Thread worker;
static LightEvent job;
static int frame_ctr;
BB_LATE_BSS static struct {
	uint64_t start, last, due;
	bool held, ended;
} repeat;
BB_LATE_BSS static int interval;
BB_LATE_BSS static unsigned last_picture;
static unsigned failed_steps;   // history dropped for lack of memory

// delta = a XOR b as runs: [zero words][literal words][literals...]
BB_FRONTEND_COLD static size_t encode(const u32 *a, const u32 *b, u32 *out)
{
	// Keep the prefix in both snapshots. The last word contains state bytes.
	const size_t end = words + 1;
	size_t i = 0, o = 0;
	while (i < end) {
		u32 z = 0, l = 0;
		while (i + z < end && a[i + z] == b[i + z])
			z++;
		size_t s = i + z;
		while (s + l < end && a[s + l] != b[s + l])
			l++;
		out[o++] = z;
		out[o++] = l;
		for (u32 k = 0; k < l; k++)
			out[o++] = a[s + k] ^ b[s + k];
		i = s + l;
	}
	return o * 4;
}

BB_FRONTEND_COLD static void apply(u32 *state, const u32 *d, size_t bytes)
{
	size_t n = bytes / 4, o = 0, i = 0;
	while (o < n) {
		u32 z = d[o++], l = d[o++];
		i += z;
		for (u32 k = 0; k < l; k++)
			state[i++] ^= d[o++];
	}
}

static void drop_oldest(void)
{
	free(steps[first]);
	total -= step_bytes[first];
	first = (first + 1) % MAX_STEPS;
	count--;
}

BB_FRONTEND_COLD PS1_REWIND_CONTROL static void worker_main(void *arg)
{
	(void)arg;
	while (!__atomic_load_n(&quit, __ATOMIC_ACQUIRE)) {
		LightEvent_WaitTimeout(&job, 100000000LL);
		if (!__atomic_load_n(&busy, __ATOMIC_ACQUIRE))
			continue;
		while (rewind_vram_pending(vram) && !__atomic_load_n(&quit, __ATOMIC_ACQUIRE) &&
		       !__atomic_load_n(&discard_capture, __ATOMIC_ACQUIRE))
			svcSleepThread(1000000LL);
		if (__atomic_load_n(&quit, __ATOMIC_ACQUIRE))
			return;
		void *captured = (char *)next + CAPTURE_PREFIX;
		if (!__atomic_load_n(&discard_capture, __ATOMIC_ACQUIRE) &&
		    rewind_vram_finish(vram, captured)) {
			if (have_cur) {
				size_t bytes = encode(cur, next, scratch);
				void *d = malloc(bytes);
				if (d) {
					memcpy(d, scratch, bytes);
					while (count && (count == MAX_STEPS || total + bytes > REWIND_MB * 1024 * 1024))
						drop_oldest();
					int at = (first + count) % MAX_STEPS;
					steps[at] = d;
					step_bytes[at] = bytes;
					count++;
					total += bytes;
				} else {
					// Without this link, older steps lead to the wrong state.
					while (count)
						drop_oldest();
					failed_steps++;
				}
			}
			u32 *t = cur; cur = next; next = t;
			have_cur = true;
		}
		__atomic_store_n(&busy, false, __ATOMIC_RELEASE);
	}
}

BB_FRONTEND_COLD PS1_REWIND_CONTROL static bool wait_worker(void)
{
	if (!__atomic_load_n(&busy, __ATOMIC_ACQUIRE))
		return true;
	if (!rewind_vram_submit(vram))
		return false;
	while (__atomic_load_n(&busy, __ATOMIC_ACQUIRE))
		svcSleepThread(1000000LL);
	return true;
}

static void free_all(void)
{
	while (count)
		drop_oldest();
	free(cur); free(next); free(scratch);
	cur = next = scratch = NULL;
}

BB_FRONTEND_COLD PS1_REWIND_CONTROL bool rewind_start(void)
{
	rewind_stop();
	// Old 3DS lacks both the memory budget and a spare worker core. Check
	// the console before serialization/allocation, even if a preset changes.
	if (!g_new3ds || !game_capabilities().rewind) return false;
	size_t size = retro_serialize_size();
	if (!size)
		return false;
	words = (size + 3) / 4;
	cur = calloc(words + 1, 4);
	next = calloc(words + 1, 4);
	scratch = malloc((words + 1) * 8 + 64);   // worst case: alternating runs
	if (!cur || !next || !scratch) {
		free_all();
		log_printf("rewind: not enough memory\n");
		return false;
	}
	LightEvent_Init(&job, RESET_ONESHOT);
	quit = busy = have_cur = discard_capture = false;
	failed_steps = 0;
	first = count = 0;
	total = 0;
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	worker = threadCreate(worker_main, NULL, 16 * 1024, prio + 1, 2, false);
	if (!worker) {
		free_all();
		log_printf("rewind: no spare core\n");
		return false;
	}
	vram = rewind_vram_alloc();
	struct retro_system_av_info av;
	retro_get_system_av_info(&av);
	interval = av.timing.fps < 55.0 ? 50 : 60;
	repeat.held = false;
	active = true;
	frame_ctr = 0;
	log_printf("rewind: on, state %u KB, history %d MB\n", (unsigned)(size / 1024), REWIND_MB);
	return true;
}

BB_FRONTEND_COLD PS1_REWIND_CONTROL void rewind_stop(void)
{
	if (!active)
		return;
	__atomic_store_n(&quit, true, __ATOMIC_RELEASE);
	LightEvent_Signal(&job);
	bb_platform_join_save(worker);
	threadFree(worker);
	rewind_vram_free(vram);
	vram = NULL;
	free_all();
	log_printf("rewind: off\n");
	active = false;
}

bool rewind_active(void) { return active; }

BB_FRONTEND_COLD static void capture_state(void)
{
	if (failed_steps) {
		log_printf("rewind: not enough memory, history dropped (%u)\n", failed_steps);
		failed_steps = 0;
	}
	// Keep the one-second phase, but never catch up a missed interval in a burst.
	frame_ctr = frame_ctr <= interval + CAPTURE_SLACK ? frame_ctr - interval : 0;
	rewind_vram_begin(vram);
	bool saved = retro_serialize((char *)next + CAPTURE_PREFIX, words * 4);
	rewind_vram_end();
	if (saved) {
		__atomic_store_n(&busy, true, __ATOMIC_RELEASE);
		LightEvent_Signal(&job);
	}
}

// after each emulated frame
void rewind_capture(void)
{
	if (!active)
		return;
	// Forward play also detects a release too short for the time gap.
	repeat.held = false;
	if (++frame_ctr < interval - 1)
		return;
	if (frame_ctr <= interval + CAPTURE_SLACK) {
		// The GPU owner increments pictures on a drawn flip. Never consume
		// video_display_changed here: presentation still needs that edge.
		pica_thread_sync();
		unsigned now = psx3d_skip.pictures;
		bool changed = now != last_picture;
		last_picture = now;
		if (frame_ctr < interval || (changed && frame_ctr < interval + CAPTURE_SLACK))
			return;
	}
	if (!__atomic_load_n(&busy, __ATOMIC_ACQUIRE) && !rewind_vram_pending(vram))
		capture_state();
}

// one step back in time: 1 done, 0 the history is used up, -1 the step
// could not be loaded (the history is dropped; the caller restarts the game
// if it was left half-restored, state_last_result STATE_PARTLY)
BB_FRONTEND_COLD PS1_REWIND_CONTROL int rewind_step_direct(void)
{
	if (!active)
		return 0;
	if (!wait_worker() || !have_cur || !count)
		return 0;
	int last = (first + count - 1) % MAX_STEPS;
	apply(cur, steps[last], step_bytes[last]);
	free(steps[last]);
	total -= step_bytes[last];
	count--;
	frame_ctr = 0;
	// Only a restore needs an aligned stream. The encoder is idle here.
	memcpy(scratch, (char *)cur + CAPTURE_PREFIX, words * 4);
	if (retro_unserialize(scratch, words * 4))
		return 1;
	log_printf("rewind: a step could not be loaded (%d), history dropped\n", state_last_result);
	while (count)
		drop_oldest();
	have_cur = false;
	return -1;
}

// The hotkey calls here every third loop. Keep phase across polls so a
// 50 or 60 Hz caller does not round each repeat up to a whole poll.
BB_FRONTEND_COLD PS1_REWIND_CONTROL int rewind_step(void)
{
	if (!active)
		return 0;
	uint64_t now = svcGetSystemTick();
	const uint64_t hz = SYSCLOCK_ARM11;
	if (!repeat.held || now - repeat.last > hz * 3 / 20) {
		repeat.held = true;
		repeat.ended = false;
		repeat.start = repeat.due = now;
	}
	repeat.last = now;
	if (repeat.ended || now < repeat.due)
		return 1;   // still held, no end-of-history notice

	int result = rewind_step_direct();
	repeat.last = svcGetSystemTick();   // loading time is not a release
	repeat.ended = result <= 0;
	uint64_t fast = repeat.start + hz * 5 / 2;
	uint64_t period = now < fast ? hz / 3 : hz / 8;
	repeat.due += period;
	if (now < fast && repeat.due > fast)
		repeat.due = fast;
	if (repeat.due <= repeat.last)
		repeat.due = repeat.last + period;   // never burst after a slow load
	return result;
}

// A state was loaded or the game reset: the history no longer leads here.
BB_FRONTEND_COLD PS1_REWIND_CONTROL void rewind_reset(void)
{
	cheats_game_reset();
	repeat.held = false;
	frame_ctr = 0;
	if (!active)
		return;
	if (!wait_worker()) {
		// A suspend can leave the GPU owning staging. Drop this capture and
		// the old history, and let the frame loop reuse staging after retirement.
		__atomic_store_n(&discard_capture, true, __ATOMIC_RELEASE);
		while (__atomic_load_n(&busy, __ATOMIC_ACQUIRE))
			svcSleepThread(1000000LL);
		__atomic_store_n(&discard_capture, false, __ATOMIC_RELAXED);
	}
	while (count)
		drop_oldest();
	have_cur = false;
}
