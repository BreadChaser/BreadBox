// Rewind history with the real worker thread: rewind.c's own worker_main,
// encode and apply run on a host pthread. Delta allocations fail on demand.
// Every step back must land exactly on an earlier captured state, never on a
// mix of two histories (0 -> 1, failed 1 -> 2, then 3).
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <math.h>
#include <stddef.h>
#include <time.h>
#include <sys/types.h>
#include "libretro.h"
#include "app_log.h"
#include "rewind.h"
#include "presets.h"
#include "app_main.h"
#include "bb_platform.h"
#include "statefile.h"
typedef int s32;
typedef struct { pthread_mutex_t m; pthread_cond_t c; bool set; } LightEvent;
typedef pthread_t *Thread;
#define RESET_ONESHOT 0
#define CUR_THREAD_HANDLE 0
bool g_new3ds = true;
game_preset_options_t game_capabilities(void) { return (game_preset_options_t){ .rewind = true }; }

#define WORDS 64
static u32 game[WORDS];            // the "emulated game": its whole state
static int fail_deltas;            // next N delta allocations fail
static bool counting;              // after rewind_start: allocations are deltas
size_t retro_serialize_size(void) { return sizeof(game); }
bool retro_serialize(void *p, size_t n) { assert(n >= sizeof(game)); memcpy(p, game, sizeof(game)); return true; }
state_result_t state_last_result;
static uint64_t test_tick, load_ticks;
static int fail_loads;             // next N loads fail (half-restored)
bool retro_unserialize(const void *p, size_t n)
{
	assert(n >= sizeof(game));
	test_tick += load_ticks;
	assert(!((uintptr_t)p & 3));
	if (fail_loads > 0) {
		fail_loads--;
		game[0] ^= 0xdead;   // the game was partly overwritten
		state_last_result = STATE_PARTLY;
		return false;
	}
	memcpy(game, p, sizeof(game));
	state_last_result = STATE_OK;
	return true;
}
void log_printf(const char *fmt, ...) { (void)fmt; }

static void LightEvent_Init(LightEvent *e, int mode)
{
	(void)mode;
	pthread_mutex_init(&e->m, NULL);
	pthread_cond_init(&e->c, NULL);
	e->set = false;
}
static void LightEvent_Signal(LightEvent *e)
{
	pthread_mutex_lock(&e->m);
	e->set = true;
	pthread_cond_signal(&e->c);
	pthread_mutex_unlock(&e->m);
}
static void LightEvent_WaitTimeout(LightEvent *e, long long ns)
{
	struct timespec t;
	clock_gettime(CLOCK_REALTIME, &t);
	t.tv_nsec += ns % 1000000000LL;
	t.tv_sec += ns / 1000000000LL + t.tv_nsec / 1000000000LL;
	t.tv_nsec %= 1000000000LL;
	pthread_mutex_lock(&e->m);
	while (!e->set && pthread_cond_timedwait(&e->c, &e->m, &t) == 0)
		;
	e->set = false;   // one-shot
	pthread_mutex_unlock(&e->m);
}
static void svcGetThreadPriority(s32 *p, int handle) { (void)handle; *p = 0x30; }
static void svcSleepThread(long long ns) { usleep(ns / 1000); }
struct start { void (*fn)(void *); void *arg; };
static void *trampoline(void *p)
{
	struct start s = *(struct start *)p;
	free(p);
	s.fn(s.arg);
	return NULL;
}
static Thread threadCreate(void (*fn)(void *), void *arg, size_t stack, int prio, int cpu, bool detached)
{
	(void)stack; (void)prio; (void)cpu; (void)detached;
	Thread t = malloc(sizeof(*t));
	struct start *s = malloc(sizeof(*s));
	*s = (struct start){ fn, arg };
	if (pthread_create(t, NULL, trampoline, s)) { free(t); free(s); return NULL; }
	return t;
}
void bb_platform_join_save(void *thread) { assert(!pthread_join(*(Thread)thread, NULL)); }
static void threadFree(Thread t) { free(t); }
static void *test_malloc(size_t n)
{
	if (counting && fail_deltas > 0) {
		fail_deltas--;
		return NULL;
	}
	return malloc(n);
}
#define malloc test_malloc
void cheats_game_reset(void){}
#include "rewind_vram.h"
static rewind_vram stage;
static bool pending_next, block_submit;
static video_gpu_copy_status complete_on_submit;

static void publish(video_gpu_copy_status status)
{
	__atomic_store_n(&stage.status, status, __ATOMIC_RELEASE);
}

rewind_vram *rewind_vram_alloc(void) { publish(VIDEO_COPY_IDLE); return &stage; }
void rewind_vram_free(rewind_vram *c) { assert(c == &stage); }
bool rewind_vram_pending(const rewind_vram *c)
{
	return c && __atomic_load_n(&c->status, __ATOMIC_ACQUIRE) == VIDEO_COPY_PENDING;
}
bool rewind_vram_submit(rewind_vram *c)
{
	if (!rewind_vram_pending(c))
		return true;
	if (block_submit)
		return false;
	publish(complete_on_submit);
	return true;
}
void rewind_vram_begin(rewind_vram *c)
{
	assert(c == &stage);
	publish(pending_next ? VIDEO_COPY_PENDING : VIDEO_COPY_IDLE);
	pending_next = false;
}
void rewind_vram_end(void) {}
bool rewind_vram_finish(const rewind_vram *c, void *state)
{
	(void)state;
	video_gpu_copy_status status = __atomic_load_n(&c->status, __ATOMIC_ACQUIRE);
	return status == VIDEO_COPY_IDLE || status == VIDEO_COPY_READY;
}
#define SYSCLOCK_ARM11 268111856ULL
static uint64_t svcGetSystemTick(void) { return test_tick; }
static double test_fps = 59.94;
void retro_get_system_av_info(struct retro_system_av_info *av) { av->timing.fps = test_fps; }
void pica_thread_sync(void) {}
#include "../../systems/ps1/rewind.c"
psx3d_skip_state psx3d_skip;
#undef malloc

static int failures;
#define CHECK(c) do { if (!(c)) { failures++; fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static void set_game(u32 v)
{
	for (int i = 0; i < WORDS; i++)
		game[i] = i % 3 ? v * 2654435761u + i : v;   // some words same, some different
}

static void run_capture_frames(void)
{
	for (int f = 0; f < interval; f++)
		rewind_capture();
}

static void wait_capture(void)
{
	while (__atomic_load_n(&busy, __ATOMIC_ACQUIRE))
		usleep(100);
}

static void capture(void)
{
	run_capture_frames();
	wait_capture();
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
	CHECK(rewind_start());
	counting = true;
}

static void test_gpu_history(void)
{
	start();
	set_game(10);
	pending_next = true;
	run_capture_frames();
	CHECK(__atomic_load_n(&busy, __ATOMIC_ACQUIRE) && rewind_vram_pending(vram));
	publish(VIDEO_COPY_CANCELLED);
	wait_capture();
	CHECK(!have_cur);

	set_game(11); capture();
	set_game(12); capture();
	set_game(13);
	pending_next = true;
	run_capture_frames();
	for (int f = 0; f < interval; ++f)
		rewind_capture();
	CHECK(__atomic_load_n(&busy, __ATOMIC_ACQUIRE) && rewind_vram_pending(vram));
	publish(VIDEO_COPY_CANCELLED);
	wait_capture();
	set_game(14);
	pending_next = true;
	run_capture_frames();
	complete_on_submit = VIDEO_COPY_READY;
	CHECK(rewind_step_direct() == 1 && is_state(12));
	CHECK(rewind_step_direct() == 1 && is_state(11));
	CHECK(!rewind_step_direct());

	set_game(15); capture();
	set_game(16);
	pending_next = block_submit = true;
	run_capture_frames();
	CHECK(!rewind_step_direct() && is_state(16));
	rewind_reset();
	CHECK(rewind_active() && !have_cur && !count && rewind_vram_pending(vram));
	set_game(17);
	run_capture_frames();
	CHECK(!__atomic_load_n(&busy, __ATOMIC_ACQUIRE));
	publish(VIDEO_COPY_READY);
	block_submit = false;
	// The capture was already due. Do not run through the next deadline.
	rewind_capture();
	wait_capture();
	set_game(18); capture();
	CHECK(rewind_step_direct() == 1 && is_state(17));
	CHECK(!rewind_step_direct());
	rewind_stop();
}

static void test_repeat(unsigned fps)
{
	test_fps = fps;
	start();
	for (unsigned i = 0; i <= 32; i++) {
		set_game(i);
		capture();
	}
	uint64_t start_tick = 0;
	for (unsigned frame = 0; frame < 4 * fps; frame += 3) {
		test_tick = start_tick + frame * SYSCLOCK_ARM11 / fps;
		CHECK(rewind_step() == 1);
		if (!frame) CHECK(is_state(31));   // tap
		if (frame < fps) CHECK(count >= 29);
		if (frame >= fps && frame < fps + 3) CHECK(count == 28);
		if (frame >= 2 * fps && frame < 2 * fps + 3) CHECK(count == 25);
	}
	CHECK(count == 12 && is_state(12));   // eight slow, twelve fast
	test_tick += SYSCLOCK_ARM11 / 5;
	CHECK(rewind_step() == 1 && is_state(11));
	test_tick += SYSCLOCK_ARM11 / 7;
	CHECK(rewind_step() == 1 && is_state(11));
	rewind_capture();   // even a short release starts a new press
	load_ticks = SYSCLOCK_ARM11 / 5;
	CHECK(rewind_step() == 1 && is_state(10));
	load_ticks = 0;
	test_tick += SYSCLOCK_ARM11 / 20;
	CHECK(rewind_step() == 1 && is_state(10));
	for (int i = 0; i < 3; i++) CHECK(rewind_step_direct() == 1);
	CHECK(is_state(7));
	while (rewind_step_direct() > 0) {}
	test_tick += SYSCLOCK_ARM11;
	CHECK(rewind_step() == 0);
	for (int i = 0; i < 20; i++) {
		test_tick += SYSCLOCK_ARM11 / 20;
		CHECK(rewind_step() == 1 && is_state(0));
	}
	set_game(1); capture();
	fail_loads = 1;
	CHECK(rewind_step() == -1 && state_last_result == STATE_PARTLY);
	rewind_stop();
}

int main(void)
{
	test_repeat(50);
	test_repeat(60);
	test_gpu_history();
	// The final byte lives in the extra word after the capture prefix.
	start();
	set_game(42); capture();
	unsigned char *bytes = (unsigned char *)game;
	bytes[sizeof(game) - 1] ^= 1;
	capture();
	bytes[0] ^= 1;
	capture();
	CHECK(rewind_step_direct() == 1);
	bytes[sizeof(game) - 1] ^= 1;
	CHECK(is_state(42));
	CHECK(rewind_step_direct() == 1 && is_state(42));
	rewind_stop();
	// Allocation failure: 0 -> 1, the 1 -> 2 delta can't be allocated, then 3
	start();
	set_game(0); capture();               // base 0
	set_game(1); capture();               // step 0 -> 1
	fail_deltas = 1;
	set_game(2); capture();               // 1 -> 2 lost: history must restart at 2
	set_game(3); capture();               // step 2 -> 3
	CHECK(rewind_step_direct() && is_state(2));  // the fix: 2, not 3 ^ (0 ^ 1)
	CHECK(!rewind_step_direct() && is_state(2)); // nothing older is valid any more
	rewind_stop();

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
				bool ok = rewind_step_direct();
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
			CHECK(rewind_step_direct());
			n--;
			CHECK(is_state(model[n - 1]));
		}
		CHECK(!rewind_step_direct());
		fail_deltas = 0;
		if (round % 3 == 0)
			rewind_reset();   // a loaded state: the history no longer leads here
		if (round % 3 == 0)
			CHECK(!rewind_step_direct());
		set_game(++v); capture();   // stop while the worker may be busy
		rewind_stop();
	}
	// A full ring: the oldest steps go, the rest still lead back exactly
	start();
	set_game(0); capture();
	for (u32 k = 1; k <= MAX_STEPS + 100; k++) {
		set_game(k); capture();
	}
	int back = 0;
	while (rewind_step_direct()) {
		back++;
		CHECK(is_state(MAX_STEPS + 100 - back));
	}
	CHECK(back == MAX_STEPS);
	rewind_stop();
	// A step that can't be loaded is reported (-1), the history
	// is dropped (nothing older leads anywhere valid), and the caller is told
	// the game was left half-restored
	start();
	set_game(0); capture();
	set_game(1); capture();
	set_game(2); capture();
	fail_loads = 1;
	CHECK(rewind_step_direct() == -1 && state_last_result == STATE_PARTLY);
	CHECK(rewind_step_direct() == 0);
	set_game(7); capture();
	set_game(8); capture();
	CHECK(rewind_step_direct() == 1 && is_state(7));   // a new history from the next capture
	rewind_stop();
	if (failures) {
		fprintf(stderr, "FAIL: %d rewind worker checks\n", failures);
		return 1;
	}
	puts("PASS: rewind worker (real thread, encode/apply) never restores a state outside its history, incl. failed delta allocations, reset and stop");
	return 0;
}
