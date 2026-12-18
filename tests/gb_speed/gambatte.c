/* Game Boy rewind on the real Gambatte core, the real libretro host and the real history engine (host build, one
 * cartridge per process: tests/gb_speed/run.sh runs the DMG and the clock cartridge).
 *  - the history's memory: exactly one allocation, made at start, none while playing; refusal paths leave nothing held
 *  - a step back lands exactly on an earlier capture: the game replays the same pictures and sound from there
 *  - the cartridge battery and the clock go on (they are not rolled back); skipped frames (fast forward) change nothing */
#define BB_RETRO_SPEED 1
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"
#include "retro_host.h"
#include "gb_cart.h"
#include "core/libgambatte/include/bb_gb_stereo.h"
#include "retro_rewind.h"
#include "threads_shim.h"
#include "retro_rewind_host.h"

void log_printf(const char *fmt, ...) { (void)fmt; }

/* ---- the engine and its host glue, with every allocation counted ---- */
static int mallocs;
static bool fail_malloc;
static void *test_malloc(size_t n)
{
	mallocs++;
	if (fail_malloc) {
		fail_malloc = false;
		return NULL;
	}
	return malloc(n);
}
#define malloc test_malloc
#include "../../systems/common/retro_rewind.c"
#include "../../systems/common/retro_rewind_host.c"
#undef malloc

/* ---- the core ---- */
static const bb_retro_core gambatte = {
	.cheat_reset = retro_cheat_reset, .cheat_set = retro_cheat_set,
	.set_environment = retro_set_environment, .set_video_refresh = retro_set_video_refresh,
	.set_audio_sample = retro_set_audio_sample, .set_audio_sample_batch = retro_set_audio_sample_batch,
	.set_input_poll = retro_set_input_poll, .set_input_state = retro_set_input_state,
	.init = retro_init, .deinit = retro_deinit, .run = retro_run, .reset = retro_reset, .unload_game = retro_unload_game,
	.load_game = retro_load_game, .get_system_info = retro_get_system_info, .get_system_av_info = retro_get_system_av_info,
	.get_memory_data = retro_get_memory_data, .get_memory_size = retro_get_memory_size,
	.serialize_size = retro_serialize_size, .serialize = retro_serialize, .unserialize = retro_unserialize
};
/* The adapter's own pieces (gb_retro.c) belong to the session arena (gb_mem.c), which this plain host build has not: the
 * core options and the 24-byte clock calls are restated here. The history and the step are what is under test. */
#define RTC_BYTES 24
static const struct retro_variable options[] = {{"gambatte_gb_bootloader", "disabled"}, {NULL, NULL}};
static size_t rtc_size(void) { return gambatte.get_memory_size(RETRO_MEMORY_RTC) == RTC_BYTES ? RTC_BYTES : 0; }
static bool rtc_get(void *out, size_t n)
{
	const void *rtc = gambatte.get_memory_data(RETRO_MEMORY_RTC);
	if (!rtc || n != RTC_BYTES || !rtc_size())
		return false;
	memcpy(out, rtc, n);
	return true;
}
static bool rtc_set(const void *in, size_t n)
{
	void *rtc = gambatte.get_memory_data(RETRO_MEMORY_RTC);
	const unsigned char *b = in;
	if (!rtc || n != RTC_BYTES || !rtc_size() || b[22] || b[23] || b[21] > 1)
		return false;
	memcpy(rtc, in, n);
	return true;
}
static bb_retro_host gh;
static bb_gb_stereo_row stereo_row;
static uint16_t stereo_left[BB_GB_STEREO_WIDTH * BB_GB_STEREO_HEIGHT], stereo_right[BB_GB_STEREO_WIDTH * BB_GB_STEREO_HEIGHT];
static unsigned stereo_pairs;

static bool stereo_environment(unsigned cmd, void *data)
{
	if (cmd == BB_GB_STEREO_REQUEST && !gh.skip) {
		*(bb_gb_stereo_request *)data = (bb_gb_stereo_request){
			.row = &stereo_row, .left = stereo_left, .right = stereo_right, .strength = 256
		};
		return true;
	}
	if (cmd == BB_GB_STEREO_COMPLETE) {
		assert(!gh.skip);
		++stereo_pairs;
		return true;
	}
	return false;
}
static const bb_retro_ext extension = {
	.environment = stereo_environment, .rtc_size = rtc_size, .rtc_get = rtc_get, .rtc_set = rtc_set
};
static uint32_t video_hash, audio_hash;
static uint64_t fake_ticks;
static uint64_t ticks(void) { return fake_ticks += 1000; }
static void sleep_ticks(uint64_t n) { (void)n; }
static bool video(const void *data, unsigned w, unsigned h, size_t pitch, enum retro_pixel_format f)
{
	(void)f;
	for (unsigned y = 0; y < h; y++)
		for (const unsigned char *p = (const unsigned char *)data + y * pitch, *e = p + w * 2; p < e; p++)
			video_hash = (video_hash ^ *p) * 16777619u;
	return true;
}
static void audio(const int16_t *p, size_t n)
{
	for (size_t i = 0; i < n * 2; i++)
		audio_hash = (audio_hash ^ (uint16_t)p[i]) * 16777619u;
}
static void log_line(const char *s) { (void)s; }

static int failures;
#define CHECK(c) do { if (!(c)) { failures++; fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* A scripted player: the same buttons at the same frame, always. */
static uint32_t held_at(unsigned f)
{
	uint32_t held = 0;
	if (f % 41 < 3) held |= 1u << RETRO_DEVICE_ID_JOYPAD_START;
	if (f % 29 < 5) held |= 1u << RETRO_DEVICE_ID_JOYPAD_A;
	if (f % 53 < 20) held |= 1u << (RETRO_DEVICE_ID_JOYPAD_UP + (f / 53) % 4);
	return held;
}
static void frame(unsigned f, bool skip) { bb_retro_run_frame(&gh, held_at(f), skip); }

static void *snapshot(size_t *n)
{
	*n = gambatte.serialize_size();
	void *p = malloc(*n);
	assert(p && gambatte.serialize(p, *n));
	return p;
}

/* Model a core that writes to live progress before realizing a rewind state is damaged. */
static bool lose_battery;
static unsigned resets;

static bool partial_load(const void *buf, size_t n)
{
	assert(gambatte.unserialize(buf, n));
	return false;
}

static void partial_reset(void)
{
	++resets;
	gambatte.reset();
	size_t size = gambatte.get_memory_size(RETRO_MEMORY_SAVE_RAM);
	memset(gambatte.get_memory_data(RETRO_MEMORY_SAVE_RAM), 0x11, size);
	if (rtc_size())
		memset(gambatte.get_memory_data(RETRO_MEMORY_RTC), 0, RTC_BYTES);
}

static void *possibly_missing_ram(unsigned id)
{
	if (id == RETRO_MEMORY_SAVE_RAM && lose_battery && resets == 2)
		return NULL;
	return gambatte.get_memory_data(id);
}

static void check_partial_rewind(bb_retro_desc *desc)
{
	bb_retro_core fault = gambatte;
	fault.unserialize = partial_load;
	fault.reset = partial_reset;
	fault.get_memory_data = possibly_missing_ram;
	desc->core = &fault;

	size_t size, ram_bytes;
	void *old = snapshot(&size), *ram;
	assert(bb_retro_battery(&gh, &ram, &ram_bytes) && ram_bytes > 100);
	memset(ram, 0x77, ram_bytes);
	uint8_t clock[RTC_BYTES], actual[RTC_BYTES];
	bool clocked = rtc_size() != 0;
	if (clocked)
		assert(rtc_get(clock, sizeof(clock)));
	CHECK(bb_retro_rewind_open(&gh, BB_GB_OLD_REWIND_BYTES, BB_REWIND_INLINE) == BB_RETRO_REWIND_ON);
	CHECK(rh_load(old, size - 1) == BB_STATE_DAMAGED && !gh.invalid && !resets);
	CHECK(rh_load(old, size) == BB_STATE_PARTLY && !gh.invalid && resets == 1);
	CHECK(bb_retro_battery(&gh, &ram, &ram_bytes));
	for (size_t i = 0; i < ram_bytes; ++i)
		CHECK(((uint8_t *)ram)[i] == 0x77);
	CHECK(!clocked || (rtc_get(actual, sizeof(actual)) && !memcmp(clock, actual, sizeof(clock))));
	CHECK(bb_retro_step(&gh, 0) && bb_retro_state_save(&gh, old, size, NULL));

	lose_battery = true;
	CHECK(rh_load(old, size) == BB_STATE_PARTLY && gh.invalid && resets == 2);
	CHECK(!bb_retro_step(&gh, 0) && !bb_retro_state_save(&gh, old, size, NULL));
	desc->core = &gambatte;
	bb_retro_rewind_close();
	free(old);
}

int main(int argc, char **argv)
{
	assert(argc == 2);
	FILE *f = fopen(argv[1], "rb");
	assert(f);
	fseek(f, 0, SEEK_END);
	long len = ftell(f);
	fseek(f, 0, SEEK_SET);
	unsigned char *rom = malloc((size_t)len);
	assert(rom && fread(rom, 1, (size_t)len, f) == (size_t)len);
	fclose(f);

	bb_retro_desc desc = {.system = NULL, .max_width = 160, .max_height = 144};
	desc.core = &gambatte;
	desc.ext = &extension;
	desc.variables = options;
	desc.fps_num = 4194304;
	desc.fps_den = 70224;
	for (unsigned i = 0; i < 16; i++)
		desc.keys[i] = 1u << i;
	bb_retro_services services = {ticks, 1000000000ULL, sleep_ticks, video, audio, log_line};
	struct retro_game_info game = {.path = argv[1], .data = rom, .size = (size_t)len};
	assert(bb_retro_open(&gh, &desc, &services, &game));
	size_t state_bytes = gambatte.serialize_size();
	void *ram = NULL;
	size_t ram_bytes = 0;
	assert(bb_retro_battery(&gh, &ram, &ram_bytes));
	size_t clock_bytes = bb_retro_rtc_size(&gh);
	printf("state %zu bytes, battery %zu bytes, clock %zu bytes, working copies %zu bytes\n",
	       state_bytes, ram_bytes, clock_bytes, bb_rewind_block_need(state_bytes));

	/* ---- the budget: 2 MiB holds the largest cartridge's copies with room for history ---- */
	assert(BB_GB_REWIND_BYTES >= 128 * 1024 + bb_rewind_block_need(190000) + 1024 * 1024);

	/* ---- refusals: nothing started, nothing held, the game plays on ---- */
	mallocs = 0;
	size_t need = ram_bytes + bb_rewind_block_need(state_bytes) + BB_REWIND_BLOCK_RING;
	CHECK(bb_retro_rewind_open(&gh, 0, 2) == BB_RETRO_REWIND_OFF && !mallocs && !bb_rewind_active());
	CHECK(bb_retro_rewind_open(&gh, need - 1, 2) == BB_RETRO_REWIND_MEMORY && !mallocs && !bb_rewind_active());
	fail_malloc = true;
	CHECK(bb_retro_rewind_open(&gh, BB_GB_REWIND_BYTES, 2) == BB_RETRO_REWIND_MEMORY && mallocs == 1 && !bb_rewind_active() && !rh_block);
	fail_malloc = false;
	for (unsigned i = 0; i < 20; i++)
		frame(i, false);
	bb_retro_rewind_close();   /* closing what was never opened is harmless */

	/* ---- the one allocation ---- */
	mallocs = 0;
	CHECK(bb_retro_rewind_open(&gh, BB_GB_REWIND_BYTES, 2) == BB_RETRO_REWIND_ON && bb_rewind_active());
	CHECK(mallocs == 1);   /* the block, once, here */

	/* ---- play 900 frames with a capture after every frame as the runner does; keep what each capture held and what
	 *      each frame showed and said ---- */
	enum { FRAMES = 900, MAXCAP = FRAMES / BB_REWIND_INTERVAL + 1 };
	static uint32_t vframe[FRAMES + 400], aframe[FRAMES + 400];
	static void *captured[MAXCAP];
	static size_t captured_bytes[MAXCAP];
	static unsigned captured_frame[MAXCAP];
	int captures = 0;
	const unsigned first_frame = 20;   /* frames already run above */
	for (unsigned fr = first_frame; fr < FRAMES + first_frame; fr++) {
		video_hash = audio_hash = 2166136261u;
		frame(fr, false);
		vframe[fr] = video_hash;
		aframe[fr] = audio_hash;
		unsigned counted = (unsigned)frame_ctr;
		bb_rewind_capture();
		while (__atomic_load_n(&busy, __ATOMIC_ACQUIRE))
			usleep(50);
		/* the engine captured when its own frame counter ticked over to the interval: take the core's bytes at that frame */
		if (counted + 1 >= BB_REWIND_INTERVAL) {
			assert(captures < MAXCAP);
			captured[captures] = snapshot(&captured_bytes[captures]);
			captured_frame[captures] = fr;
			captures++;
		}
	}
	CHECK(mallocs == 1);   /* nothing allocated on either thread while playing */
	CHECK(captures >= 80 && bb_rewind_bytes() > 0);
	printf("captures %d, history %zu bytes of %zu in the ring\n", captures, bb_rewind_bytes(), rcap);

	/* ---- the battery and the clock go on: what happened after a capture survives a step back ---- */
	void *ram_now = NULL;
	size_t ram_now_bytes = 0;
	CHECK(bb_retro_battery(&gh, &ram_now, &ram_now_bytes));
	unsigned char *keep = malloc(ram_now_bytes);
	((unsigned char *)ram_now)[100] = 0xab;   /* a save the game made after the captures */
	memcpy(keep, ram_now, ram_now_bytes);
	unsigned char clock_before[32] = {0}, clock_after[32] = {0};
	if (clock_bytes) {
		CHECK(bb_retro_rtc_get(&gh, clock_before, clock_bytes));
		clock_before[0] ^= 0x55;   /* the clock moved on since the capture */
		CHECK(bb_retro_rtc_set(&gh, clock_before, clock_bytes));
		CHECK(bb_retro_rtc_get(&gh, clock_before, clock_bytes));
	}
	/* ---- 25 steps back land exactly on that capture: the game from there is the game the first time ---- */
	bb_state_result r = BB_STATE_OK;
	int target = captures - 1;   /* the engine holds the newest capture as its current state */
	for (int k = 0; k < 25; k++) {
		CHECK(bb_rewind_step(&r) == 1 && r == BB_STATE_OK);
		target--;
	}
	{
		void *now_ram = NULL;
		size_t now_bytes = 0;
		CHECK(bb_retro_battery(&gh, &now_ram, &now_bytes) && now_bytes == ram_now_bytes && !memcmp(now_ram, keep, now_bytes));
		CHECK(((unsigned char *)now_ram)[100] == 0xab);   /* the battery is not rolled back */
		if (clock_bytes)
			CHECK(bb_retro_rtc_get(&gh, clock_after, clock_bytes) && !memcmp(clock_before, clock_after, clock_bytes));   /* nor the clock */
	}
	size_t after_n;
	void *after = snapshot(&after_n);   /* the game as the step left it */
	{
		unsigned start = captured_frame[target] + 1;
		unsigned same = 0, same_video = 0, same_audio = 0, first_bad = 999;
		unsigned pairs_before = stereo_pairs;
		for (unsigned i = 0; i < 150; i++) {
			video_hash = audio_hash = 2166136261u;
			frame(start + i, false);
			same += video_hash == vframe[start + i] && audio_hash == aframe[start + i];
			same_video += video_hash == vframe[start + i];
			same_audio += audio_hash == aframe[start + i];
			if (video_hash != vframe[start + i] && first_bad == 999)
				first_bad = i;
		}
		printf("replay: %u of 150 frames identical (pictures %u, sound %u, first differing picture %u)\n", same, same_video, same_audio, first_bad);
		CHECK(stereo_pairs > pairs_before);
		CHECK(same_video == 150);   /* the same pictures as the first time through (the sound's resampling restarts on any state load) */
	}
	/* the step's state is the capture's: loading the capture's own bytes leaves the same machine as the step did (the core
	 * settles a few inactive fields on any load, as the GB lane's tests note, so both sides are compared after a load) */
	{
		CHECK(after_n == captured_bytes[target]);
		CHECK(gambatte.unserialize(captured[target], after_n));
		void *sram = NULL;
		size_t sram_bytes = 0;
		CHECK(bb_retro_battery(&gh, &sram, &sram_bytes) && sram_bytes == ram_now_bytes);
		memcpy(sram, keep, sram_bytes);   /* the battery and the clock as the step kept them: the only parts not the capture's */
		if (clock_bytes)
			CHECK(bb_retro_rtc_set(&gh, clock_before, clock_bytes));
		size_t n;
		void *b = snapshot(&n);
		CHECK(n == after_n && !memcmp(b, after, n));
		free(b);
	}
	free(after);

	/* ---- fast forward: skipped frames (no picture) change nothing in the game ---- */
	{
		size_t n;
		void *s0 = snapshot(&n);
		CHECK(gambatte.unserialize(s0, n));
		audio_hash = 2166136261u;
		unsigned pairs_before = stereo_pairs;
		for (unsigned i = 0; i < 400; i++)
			frame(2000 + i, false);
		unsigned pairs_normal = stereo_pairs - pairs_before;
		void *e_normal = snapshot(&n);
		uint32_t a_normal = audio_hash;
		CHECK(gambatte.unserialize(s0, n));
		audio_hash = 2166136261u;
		pairs_before = stereo_pairs;
		for (unsigned i = 0; i < 400; i++)
			frame(2000 + i, i % 4 != 3);   /* three of every four frames skipped, as fast forward runs them */
		void *e_skip = snapshot(&n);
		CHECK(stereo_pairs > pairs_before && stereo_pairs - pairs_before <= 100 && pairs_normal > 100);
		CHECK(a_normal == audio_hash);
		CHECK(!memcmp(e_normal, e_skip, n));
		free(s0); free(e_normal); free(e_skip);
	}

	/* ---- stop gives the block back; open again over the same game ---- */
	bb_retro_rewind_close();
	CHECK(!bb_rewind_active() && !rh_block);
	/* Old uses a smaller ring and takes a snapshot every 30 frames without a worker. */
	CHECK(BB_GB_OLD_REWIND_BYTES >= 128 * 1024 + bb_rewind_block_need(190000) + BB_REWIND_BLOCK_RING);
	mallocs = 0;
	CHECK(bb_retro_rewind_open(&gh, BB_GB_OLD_REWIND_BYTES, BB_REWIND_INLINE) == BB_RETRO_REWIND_ON);
	CHECK(!worker);
	for (int i = 0; i < BB_REWIND_OLD_INTERVAL * 3; ++i) {
		frame(4000 + i, false);
		bb_rewind_capture();
		CHECK(count == (i + 1) / BB_REWIND_OLD_INTERVAL - (i + 1 >= BB_REWIND_OLD_INTERVAL));
	}
	CHECK(mallocs == 1);
	bb_state_result result = BB_STATE_DAMAGED;
	CHECK(bb_rewind_step(&result) == 1 && result == BB_STATE_OK);
	CHECK(bb_rewind_step(&result) == 1 && result == BB_STATE_OK);
	CHECK(bb_rewind_step(&result) == 0);
	bb_retro_rewind_close();
	CHECK(!bb_rewind_active() && !rh_block);

	check_partial_rewind(&desc);
	for (int i = 0; i < captures; i++)
		free(captured[i]);
	free(keep);
	bb_retro_close(&gh);
	free(rom);
	if (failures) {
		fprintf(stderr, "FAIL: %d Game Boy rewind checks\n", failures);
		return 1;
	}
	puts("PASS: Game Boy rewind and fast forward with stereo capture: one allocation, exact steps, battery and clock kept, skipped frames change nothing");
	return 0;
}
