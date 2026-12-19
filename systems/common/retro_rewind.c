/* Rewind history for libretro-hosted systems (GBA). GPL-2.0-or-later.
 * Every BB_REWIND_INTERVAL frames the game state is captured; the difference
 * from the previous capture is compressed and kept in a history of about
 * `budget` bytes. Stepping back applies those differences in reverse. The
 * comparing and compressing run on a worker on a spare core, so the game only
 * pays for the capture itself. Mirrors systems/ps1/rewind.c; the host
 * test checks the same history invariants. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <3ds.h>
#include <stddef.h>
#include "app_log.h"
#include "retro_rewind.h"
#include "cold_code.h"
#if defined(__3DS__) || defined(BB_REWIND_CLOSE_TEST)
#include "bb_platform.h"
#endif

#define MAX_STEPS 1024

static const bb_rewind_ops *ops;
static u32 *cur, *next;      // newest state, and the capture being added
static u32 *scratch;         // worst-case compressed delta
static size_t words, budget; // state size in words, history cap in bytes
static void *steps[MAX_STEPS];
static size_t step_bytes[MAX_STEPS];
static int first, count;     // ring of compressed deltas, oldest at first
static size_t total;
static bool have_cur, active;
// busy: the worker owns cur/next/the ring until it clears it (release), the
// game thread reads it with acquire; quit only stops the worker
static bool busy;
static volatile bool quit;
static Thread worker;
static LightEvent job;
static int frame_ctr;
static unsigned failed_steps;   // history dropped for lack of memory
#ifdef BB_RETRO_SPEED
// One-block form (bb_rewind_start_block): the ring of deltas is rbase..rbase+rcap in the caller's block
static bool block_mode BB_LATE_BSS;
static char *rbase BB_LATE_BSS;
static size_t rcap BB_LATE_BSS;
#endif

// delta = a XOR b as runs: [zero words][literal words][literals...]
static size_t encode(const u32 *a, const u32 *b, u32 *out)
{
	size_t i = 0, o = 0;
	while (i < words) {
		u32 z = 0, l = 0;
		while (i + z < words && a[i + z] == b[i + z])
			z++;
		size_t s = i + z;
		while (s + l < words && a[s + l] != b[s + l])
			l++;
		out[o++] = z;
		out[o++] = l;
		for (u32 k = 0; k < l; k++)
			out[o++] = a[s + k] ^ b[s + k];
		i = s + l;
	}
	return o * 4;
}

static void apply(u32 *state, const u32 *d, size_t bytes)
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
#ifdef BB_RETRO_SPEED
	if (!block_mode)
#endif
	free(steps[first]);
	total -= step_bytes[first];
	first = (first + 1) % MAX_STEPS;
	count--;
}

#ifdef BB_RETRO_SPEED
// Room for n bytes in the ring (the oldest steps are dropped until there is), NULL if n can never fit. The steps
// lie in address order from the oldest to the newest, wrapping once at the end of the ring: either one run
// oldest..newest, or the newest's end below the oldest's start with the free gap between them.
static void *ring_alloc(size_t n)
{
	if (n > rcap)
		return NULL;
	for (;;) {
		if (count == MAX_STEPS) {
			drop_oldest();
			continue;
		}
		if (!count)
			return rbase;
		char *oldest = steps[first];
		int last = (first + count - 1) % MAX_STEPS;
		char *end = (char *)steps[last] + step_bytes[last];
		if (oldest < end) {
			if (end + n <= rbase + rcap)
				return end;
			if (oldest >= rbase + n)   // wrap: the start of the ring is free
				return rbase;
		} else if (end + n <= oldest) {
			return end;
		}
		drop_oldest();
	}
}
#endif

/* battery_pin.c: memcpy of a captured step, which also ends the rewind session (the next step starts a new one).
 * The app always links it; a host test of the engine alone gets the plain copy. */
void *battery_pin_rewind_copy(void *dst, const void *src, size_t n) __attribute__((leaf, nothrow, nonnull));   /* (as memcpy: the call costs the caller no more) */
#ifndef __3DS__
__attribute__((weak)) void *battery_pin_rewind_copy(void *dst, const void *src, size_t n) { return memcpy(dst, src, n); }
#endif

#ifndef BB_RETRO_SPEED
__attribute__((always_inline)) static inline
#else
static
#endif
void record_step(void)
{
	size_t bytes = encode(cur, next, scratch);
#ifdef BB_RETRO_SPEED
	void *d = block_mode ? ring_alloc(bytes) : malloc(bytes);
#else
	void *d = malloc(bytes);
#endif
	if (d) {
		battery_pin_rewind_copy(d, scratch, bytes);   // memcpy, and a new rewind session may begin (battery_pin.c)
#ifdef BB_RETRO_SPEED
		while (!block_mode && count && (count == MAX_STEPS || total + bytes > budget))
#else
		while (count && (count == MAX_STEPS || total + bytes > budget))
#endif
			drop_oldest();
		int at = (first + count) % MAX_STEPS;
		steps[at] = d;
		step_bytes[at] = bytes;
		count++;
		total += bytes;
	} else {
		// The step to the capture can't be kept, and the older steps
		// lead to cur, not to it: drop them, the history starts here
		while (count)
			drop_oldest();
		failed_steps++;
	}
	u32 *t = cur; cur = next; next = t;   // the capture is the newest state now
}

static void worker_main(void *arg)
{
	(void)arg;
	while (!quit) {
		LightEvent_WaitTimeout(&job, 100000000LL);
		if (!__atomic_load_n(&busy, __ATOMIC_ACQUIRE))
			continue;
		record_step();
		__atomic_store_n(&busy, false, __ATOMIC_RELEASE);
	}
}

static void free_all(void)
{
	while (count)
		drop_oldest();
#ifdef BB_RETRO_SPEED
	if (block_mode) {   // the caller's block: nothing here to free
		block_mode = false;
		cur = next = scratch = NULL;
		return;
	}
#endif
	free(cur); free(next); free(scratch);
	cur = next = scratch = NULL;
}

bool bb_rewind_start(const bb_rewind_ops *o, size_t bytes, int core)
{
	bb_rewind_stop();
	size_t size = o && o->size ? o->size() : 0;
	if (!size || !bytes)
		return false;
	ops = o;
	budget = bytes;
	words = (size + 3) / 4;
	cur = calloc(words, 4);
	next = calloc(words, 4);
	scratch = malloc(words * 4 + words * 8 / 2 + 64);   // worst case: alternating runs
	if (!cur || !next || !scratch) {
		free_all();
		log_printf("rewind: not enough memory\n");
		return false;
	}
	LightEvent_Init(&job, RESET_ONESHOT);
	quit = busy = have_cur = false;
	failed_steps = 0;
	first = count = 0;
	total = 0;
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	worker = threadCreate(worker_main, NULL, 16 * 1024, prio + 1, core, false);
	if (!worker) {
		free_all();
		log_printf("rewind: no spare core\n");
		return false;
	}
	active = true;
	frame_ctr = 0;
	log_printf("rewind: on, state %u KB, history %u KB\n", (unsigned)(size / 1024), (unsigned)(bytes / 1024));
	return true;
}

#ifdef BB_RETRO_SPEED
#define SCRATCH_BYTES(w) ((w) * 8 + 64)   // the worst case of encode(): alternating runs (as bb_rewind_start)
size_t bb_rewind_block_need(size_t size)
{
	size_t w = (size + 3) / 4;
	return w * 4 * 2 + SCRATCH_BYTES(w) + 3;   // cur, next, scratch, alignment
}

bool bb_rewind_start_block(const bb_rewind_ops *o, void *block, size_t bytes, int core)
{
	bb_rewind_stop();
	size_t size = o && o->size ? o->size() : 0;
	if (!size || !block || bytes < bb_rewind_block_need(size) + BB_REWIND_BLOCK_RING)
		return false;
	ops = o;
	words = (size + 3) / 4;
	char *p = (char *)(((uintptr_t)block + 3) & ~(uintptr_t)3);
	cur = (u32 *)p; p += words * 4;
	next = (u32 *)p; p += words * 4;
	scratch = (u32 *)p; p += SCRATCH_BYTES(words);
	memset(cur, 0, words * 8);
	rbase = p;
	rcap = (size_t)((char *)block + bytes - p);
	budget = rcap;
	block_mode = true;
	LightEvent_Init(&job, RESET_ONESHOT);
	quit = busy = have_cur = false;
	failed_steps = 0;
	first = count = 0;
	total = 0;
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	worker = core == BB_REWIND_INLINE ? NULL : threadCreate(worker_main, NULL, 16 * 1024, prio + 1, core, false);
	if (!worker && core != BB_REWIND_INLINE) {
		free_all();
		log_printf("rewind: no spare core\n");
		return false;
	}
	active = true;
	frame_ctr = 0;
	log_printf("rewind: on, state %u KB, history %u KB\n", (unsigned)(size / 1024), (unsigned)(rcap / 1024));
	return true;
}
#endif

void bb_rewind_stop(void)
{
	if (!active)
		return;
	// let a capture being compressed finish: the worker uses the buffers
#ifdef BB_RETRO_SPEED
	if (worker)
#endif
	{
		quit = true;
		LightEvent_Signal(&job);
#if defined(__3DS__) || defined(BB_REWIND_CLOSE_TEST)
		bb_platform_join_save(worker);
#else
		threadJoin(worker, U64_MAX);
#endif
		threadFree(worker);
	}
	free_all();
	log_printf("rewind: off\n");
	active = false;
}

bool bb_rewind_active(void) { return active; }

/* An older game is about to run over the current save: the save goes to the writer, and the next write that changes the
 * card's file pins it in Backups first (battery_pin.c). Weak: a build or host test without that file pins nothing. */
__attribute__((weak)) bool bb_save_rewinding(void);
/* The step's apply as an input of its own (BB_MENU_CODE: a gap), so that bb_rewind_step has room for the gate below
 * within its slot. */
static BB_MENU_CODE __attribute__((noinline)) void rewind_apply(u32 *state, const u32 *d, size_t bytes)
{
	apply(state, d, bytes);
}
size_t bb_rewind_bytes(void) { return active ? total : 0; }

void bb_rewind_capture(void)
{
#ifdef BB_RETRO_SPEED
	int interval = worker ? BB_REWIND_INTERVAL : BB_REWIND_OLD_INTERVAL;
#else
	int interval = BB_REWIND_INTERVAL;
#endif
	if (!active || ++frame_ctr < interval || __atomic_load_n(&busy, __ATOMIC_ACQUIRE))
		return;
	if (failed_steps) {
		log_printf("rewind: not enough memory, history dropped (%u)\n", failed_steps);
		failed_steps = 0;
	}
	frame_ctr = 0;
	if (!have_cur) {
		have_cur = ops->save(cur, words * 4);
		return;
	}
	if (ops->save(next, words * 4)) {
#ifdef BB_RETRO_SPEED
		if (!worker) {
			record_step();
			return;
		}
#endif
		__atomic_store_n(&busy, true, __ATOMIC_RELEASE);
		LightEvent_Signal(&job);
	}
}

int bb_rewind_step(bb_state_result *result)
{
	if (result)
		*result = BB_STATE_OK;
	if (!active || !have_cur)
		return 0;
	while (__atomic_load_n(&busy, __ATOMIC_ACQUIRE))
		svcSleepThread(1000000LL);
	if (!count)
		return 0;
	if (bb_save_rewinding && !bb_save_rewinding())   // the save the game just made did not reach the card: no older game over it
		return BB_REWIND_REFUSED;
	int last = (first + count - 1) % MAX_STEPS;
	rewind_apply(cur, steps[last], step_bytes[last]);
#ifdef BB_RETRO_SPEED
	if (!block_mode)
#endif
	free(steps[last]);
	total -= step_bytes[last];
	count--;
	frame_ctr = 0;
	bb_state_result r = ops->load(cur, words * 4);
	if (r == BB_STATE_OK)
		return 1;
	if (result)
		*result = r;
	log_printf("rewind: a step could not be loaded (%d), history dropped\n", (int)r);
	while (count)
		drop_oldest();
	have_cur = false;
	return -1;
}

void bb_rewind_reset(void)
{
	if (!active)
		return;
	while (__atomic_load_n(&busy, __ATOMIC_ACQUIRE))
		svcSleepThread(1000000LL);
	while (count)
		drop_oldest();
	have_cur = false;
}
