#define BB_RETRO_SPEED 1   // the one-block form (Game Boy builds) is compiled in; GBA uses the malloc form below it
// The shared rewind engine (systems/common/retro_rewind.c, used by GBA) with
// its real worker thread on a host pthread: the PS1 rewind worker checks,
// run through the system-supplied state calls and a byte budget. Every step
// back must land exactly on an earlier captured state, never on a mix of two
// histories; a too-small budget keeps only the newest steps.
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <3ds.h>
#include <math.h>
#include <stddef.h>
#include <time.h>
#include <sys/types.h>
#include "app_log.h"
#include "retro_rewind.h"
#include "threads_shim.h"
#define WORDS 64
static u32 game[WORDS];            // the "emulated game": its whole state
static int fail_deltas;            // next N delta allocations fail
static bool counting;              // after rewind_start: allocations are deltas
static int counted_mallocs;        // allocations made by the engine while counting
static size_t state_size(void) { return sizeof(game); }
static bool state_save(void *p, size_t n) { assert(n >= sizeof(game)); memcpy(p, game, sizeof(game)); return true; }
static int fail_loads;             // next N loads fail (half-restored)
static bb_state_result state_load(const void *p, size_t n)
{
	assert(n >= sizeof(game));
	if (fail_loads > 0) {
		fail_loads--;
		game[0] ^= 0xdead;   // the game was partly overwritten
		return BB_STATE_PARTLY;
	}
	memcpy(game, p, sizeof(game));
	return BB_STATE_OK;
}
static const bb_rewind_ops test_ops = { .size = state_size, .save = state_save, .load = state_load };
static size_t budget = 1u << 30;
void log_printf(const char *fmt, ...) { (void)fmt; }

static void *test_malloc(size_t n)
{
	if (counting)
		counted_mallocs++;
	if (counting && fail_deltas > 0) {
		fail_deltas--;
		return NULL;
	}
	return malloc(n);
}
#define malloc test_malloc
#define BB_REWIND_CLOSE_TEST 1
#include "../../systems/common/retro_rewind.c"
static unsigned watched_joins;
void bb_platform_join_save(void *thread)
{
	assert(thread == worker && active && cur && next);
	watched_joins++;
	threadJoin(thread, U64_MAX);
}
#undef malloc

static int failures;
#define CHECK(c) do { if (!(c)) { failures++; fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static void set_game(u32 v)
{
	for (int i = 0; i < WORDS; i++)
		game[i] = i % 3 ? v * 2654435761u + i : v;   // some words same, some different
}

// states whose neighbours differ in a varying number of words: deltas of every size
static void set_state(u32 v)
{
	u32 changed = (v * 2654435761u) % (WORDS + 1);
	for (int i = 0; i < WORDS; i++)
		game[i] = (u32)i * 40503u + ((u32)i < changed ? v * 2246822519u + (u32)i : 0);
}
static bool is_state_n(u32 v)
{
	u32 want[WORDS];
	memcpy(want, game, sizeof(want));
	set_state(v);
	bool same = !memcmp(want, game, sizeof(want));
	memcpy(game, want, sizeof(want));
	return same;
}

// a state that differs from its neighbours in one word: the smallest deltas
static void set_small(u32 k)
{
	set_game(0);
	game[0] = k;
}
static bool is_small(u32 k)
{
	u32 want[WORDS];
	memcpy(want, game, sizeof(want));
	set_small(k);
	bool same = !memcmp(want, game, sizeof(want));
	memcpy(game, want, sizeof(want));
	return same;
}

// one capture: INTERVAL frames, then wait for the worker to finish
static void capture(void)
{
	for (int f = 0; f < BB_REWIND_INTERVAL; f++)
		bb_rewind_capture();
	while (__atomic_load_n(&busy, __ATOMIC_ACQUIRE))
		usleep(100);
}

static bool is_state(u32 v)
{
	u32 want[WORDS];
	memcpy(want, game, sizeof(want));
	set_game(v);
	bool same = !memcmp(want, game, sizeof(want));
	memcpy(game, want, sizeof(want));
	return same;
}

static void start(void)
{
	counting = false;
	CHECK(bb_rewind_start(&test_ops, budget, 2));
	counting = true;
}

static unsigned pinned_sessions;
static bool pin_refuses;
bool bb_save_rewinding(void) { pinned_sessions++; return !pin_refuses; }   /* battery_pin.c's hook, counted */

int main(void)
{
	// Every step back that loads an older game says so first (battery_pin.c arms once per save write, not per step)
	start();
	CHECK(bb_rewind_step(NULL) == 0 && pinned_sessions == 0);   /* nothing to go back to: no older game runs */
	set_game(0); capture(); set_game(1); capture(); set_game(2); capture(); set_game(3); capture();
	CHECK(pinned_sessions == 0);   /* playing on and capturing says nothing */
	CHECK(bb_rewind_step(NULL) == 1 && pinned_sessions == 1);
	CHECK(bb_rewind_step(NULL) == 1 && bb_rewind_step(NULL) == 1 && pinned_sessions == 3);
	CHECK(bb_rewind_step(NULL) == 0 && pinned_sessions == 3);   /* the end of the history: nothing loads */
	set_game(10); capture(); set_game(11); capture(); set_game(12); capture();   // play went on: a new history
	pin_refuses = true;   // the save did not reach the card: the step does not happen, the history stays
	set_game(99);
	CHECK(bb_rewind_step(NULL) == BB_REWIND_REFUSED && is_state(99) && pinned_sessions == 4);
	CHECK(bb_rewind_step(NULL) == BB_REWIND_REFUSED && is_state(99) && pinned_sessions == 5);   // and it asks again
	pin_refuses = false;
	CHECK(bb_rewind_step(NULL) == 1 && !is_state(99) && pinned_sessions == 6);
	bb_rewind_stop();
	watched_joins = 0;
	// Allocation failure: 0 -> 1, the 1 -> 2 delta can't be allocated, then 3
	start();
	set_game(0); capture();               // base 0
	set_game(1); capture();               // step 0 -> 1
	fail_deltas = 1;
	set_game(2); capture();               // 1 -> 2 lost: history must restart at 2
	set_game(3); capture();               // step 2 -> 3
	CHECK(bb_rewind_step(NULL) && is_state(2));  // the fix: 2, not 3 ^ (0 ^ 1)
	CHECK(!bb_rewind_step(NULL) && is_state(2)); // nothing older is valid any more
	bb_rewind_stop();
	CHECK(watched_joins == 1 && !bb_rewind_active());

	// Random histories with random failures, against a model of what is valid
	srand(1234);
	for (int round = 0; round < 200; round++) {
		start();
		u32 model[MAX_STEPS + 1];
		int n = 0;   // model[0..n-1]: states a step back may reach, newest last
		u32 v = round * 1000;
		set_game(v); capture();
		model[n++] = v;
		int steps = 1 + rand() % 40;
		for (int s = 0; s < steps; s++) {
			if (rand() % 6 == 0) {   // step back
				bool ok = bb_rewind_step(NULL);
				CHECK(ok == (n > 1));
				if (n > 1) {
					n--;
					CHECK(is_state(model[n - 1]));
					v = model[n - 1];
				}
				continue;
			}
			if (rand() % 5 == 0)
				fail_deltas = 1;
			bool fails = fail_deltas > 0;
			set_game(++v); capture();
			if (fails)
				n = 0;   // history starts over at the new capture
			model[n++] = v;
		}
		while (n > 1) {   // walk all the way back
			CHECK(bb_rewind_step(NULL));
			n--;
			CHECK(is_state(model[n - 1]));
		}
		CHECK(!bb_rewind_step(NULL));
		fail_deltas = 0;
		if (round % 3 == 0)
			bb_rewind_reset();   // a loaded state: the history no longer leads here
		if (round % 3 == 0)
			CHECK(!bb_rewind_step(NULL));
		set_game(++v); capture();   // stop while the worker may be busy
		bb_rewind_stop();
	}
	// A full ring: the oldest steps go, the rest still lead back exactly
	start();
	set_game(0); capture();
	for (u32 k = 1; k <= MAX_STEPS + 100; k++) {
		set_game(k); capture();
	}
	int back = 0;
	while (bb_rewind_step(NULL)) {
		back++;
		CHECK(is_state(MAX_STEPS + 100 - back));
	}
	CHECK(back == MAX_STEPS);
	bb_rewind_stop();
	// A step that can't be loaded is reported (-1), the history
	// is dropped (nothing older leads anywhere valid), and the caller is told
	// the game was left half-restored
	start();
	set_game(0); capture();
	set_game(1); capture();
	set_game(2); capture();
	fail_loads = 1;
	bb_state_result r;
	CHECK(bb_rewind_step(&r) == -1 && r == BB_STATE_PARTLY);
	CHECK(bb_rewind_step(NULL) == 0);
	set_game(7); capture();
	set_game(8); capture();
	CHECK(bb_rewind_step(NULL) == 1 && is_state(7));   // a new history from the next capture
	bb_rewind_stop();
	// A small byte budget: the oldest steps go first, the newest still lead back
	budget = 4 * (WORDS * 4 + 16);
	start();
	set_game(0); capture();
	for (u32 k = 1; k <= 40; k++) {
		set_game(k); capture();
		CHECK(bb_rewind_bytes() <= budget);
	}
	back = 0;
	while (bb_rewind_step(NULL) == 1) {
		back++;
		CHECK(is_state(40 - back));
	}
	CHECK(back >= 3 && back < 40);
	bb_rewind_stop();
	CHECK(!bb_rewind_active() && !bb_rewind_bytes());

	// ---- One-block form (Game Boy): the same history in one block, nothing allocated while playing ----
	{
		static char block[64 * 1024];
		size_t need = bb_rewind_block_need(sizeof(game));
		CHECK(need >= sizeof(game) * 2 + 3);
		// refusal: a block too small for two states, the scratch and the minimum ring starts nothing
		CHECK(!bb_rewind_start_block(&test_ops, block, need + BB_REWIND_BLOCK_RING - 1, 2) && !bb_rewind_active());
		CHECK(!bb_rewind_start_block(&test_ops, NULL, sizeof(block), 2) && !bb_rewind_active());
		CHECK(!bb_rewind_start_block(&test_ops, block, 0, 2) && !bb_rewind_active());
		CHECK(bb_rewind_start_block(&test_ops, block + 1, need + BB_REWIND_BLOCK_RING, 2) && bb_rewind_active());   // any alignment
		bb_rewind_stop();
		CHECK(!bb_rewind_active() && !bb_rewind_bytes());

		// fill, wrap and walk back to empty; deltas of every size; every step lands exactly on an earlier capture
		for (int variant = 0; variant < 2; variant++) {
			counted_mallocs = 0;
			counting = true;
			CHECK(bb_rewind_start_block(&test_ops, block, variant ? need + BB_REWIND_BLOCK_RING : sizeof(block), 2));
			u32 model[4000];
			int n = 0, lo = 0;
			u32 v = 1;
			set_state(v); capture(); model[n++] = v;
			srand(99 + variant);
			for (int op = 0; op < 3000; op++) {
				if (rand() % 7 == 0 && n > 1) {   // step back
					int r = bb_rewind_step(NULL);
					if (r == 1) {
						n--;
						CHECK(n - 1 >= lo && is_state_n(model[n - 1]));
					} else {
						CHECK(r == 0);
						lo = n - 1;   // nothing older is reachable any more
					}
					continue;
				}
				set_state(++v); capture(); model[n++] = v;
				// the ring never leaves the block, the steps never overlap, the bytes held fit
				CHECK(bb_rewind_bytes() <= rcap);
				for (int a = 0; a < count; a++) {
					int ia = (first + a) % MAX_STEPS;
					CHECK((char *)steps[ia] >= rbase && (char *)steps[ia] + step_bytes[ia] <= rbase + rcap);
					for (int b = a + 1; b < count; b++) {
						int ib = (first + b) % MAX_STEPS;
						CHECK((char *)steps[ia] + step_bytes[ia] <= (char *)steps[ib] || (char *)steps[ib] + step_bytes[ib] <= (char *)steps[ia]);
					}
				}
			}
			int back = 0;
			while (bb_rewind_step(NULL) == 1) {
				n--;
				back++;
				CHECK(n - 1 >= lo && is_state_n(model[n - 1]));
			}
			CHECK(back > 0 && !bb_rewind_step(NULL));
			CHECK(counted_mallocs == 0);   // nothing was allocated by the engine, on either thread, after the start
			bb_rewind_stop();
			counting = false;
		}
		// a big ring keeps the whole history; a reset empties it; a failed load drops it
		CHECK(bb_rewind_start_block(&test_ops, block, sizeof(block), 2));
		set_state(1); capture();
		for (u32 k = 2; k <= 60; k++) { set_state(k); capture(); }
		int back = 0;
		while (bb_rewind_step(NULL) == 1) {
			back++;
			CHECK(is_state_n(60 - back));
		}
		CHECK(back == 59);   // all the way to the first capture, none lost
		set_state(70); capture(); set_state(71); capture();
		bb_rewind_reset();
		CHECK(bb_rewind_step(NULL) == 0);
		set_state(80); capture(); set_state(81); capture(); set_state(82); capture();
		fail_loads = 1;
		bb_state_result r;
		CHECK(bb_rewind_step(&r) == -1 && r == BB_STATE_PARTLY && bb_rewind_step(NULL) == 0);
		bb_rewind_stop();
		// the step count caps the history even when the ring has room: of 1125 small steps, the newest 1024 stay
		CHECK(bb_rewind_start_block(&test_ops, block, sizeof(block), 2));
		for (u32 k = 0; k <= MAX_STEPS + 100; k++) {
			set_small(k);
			capture();
		}
		back = 0;
		while (bb_rewind_step(NULL) == 1) {
			back++;
			CHECK(is_small(MAX_STEPS + 100 - back));
		}
		CHECK(back == MAX_STEPS);
		bb_rewind_stop();
		// stop and start again over the same block (a new game)
		CHECK(bb_rewind_start_block(&test_ops, block, sizeof(block), 2));
		set_state(5); capture(); set_state(6); capture();
		CHECK(bb_rewind_step(NULL) == 1 && is_state_n(5));
		bb_rewind_stop();
	}
	if (failures) {
		fprintf(stderr, "FAIL: %d rewind worker checks\n", failures);
		return 1;
	}
	puts("PASS: shared rewind engine (real thread, encode/apply) never restores a state outside its history, incl. failed delta allocations, reset and stop");
	return 0;
}
