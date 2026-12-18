/* Rewind and fast forward of the NES through the shared player's own pieces: the libretro host
 * (retro_host.c), the rewind history (retro_rewind.c on one block, retro_rewind_host.c), and the key rules
 * (retro_speed.c), driven in the order the runner (retro_ctr.c, speed_pre / step / speed_post) drives them.
 *
 *   speed CORE.so ROM.nes
 *
 * 1. A straight run records, for every emulated frame, its picture, its sound and the whole saved state.
 * 2. Rewind: play 600 frames, hold the rewind keys until the game is 300 frames back, let go and play on.
 *    Every frame, picture and sound sample from the restored point on must equal the straight run's frame
 *    with the same number, and every state restored must be one the straight run passed through.
 * 3. Fast forward: toggle it with the key pair; the frames it runs (three extra per shown frame) are the
 *    straight run's frames in order, picture, sound and state, and none is lost or repeated.
 * GPL-2.0-or-later. */
#define BB_RETRO_SPEED 1
#include <assert.h>
#include <dlfcn.h>
#include <inttypes.h>
#include <math.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <3ds.h>
#include "app_log.h"
#include "retro_host.h"
#include "retro_rewind.h"
#include "threads_shim.h"
#include "retro_speed.h"
#include "retro_rewind_host.h"
#include "../../systems/nes/nes_state_region.h"

void log_printf(const char *fmt, ...) { (void)fmt; }
#include "../../systems/common/retro_rewind.c"
#include "../../systems/common/retro_rewind_host.c"
#include "../../systems/common/retro_speed.c"
control_speed control_mapped_speed;

static bb_retro_core core;
static const bb_system_t test_system = {.abi = BB_SYSTEM_ABI, .id = "nes"};
static uint64_t now;
static unsigned video_frames;
static uint8_t last_frame[256 * 240 * 4];
static size_t last_bytes;
static uint64_t ticks(void) { return now; }
bool bb_exec_held(void) { return true; }
const bb_system_t *bb_session_system(void) { return &test_system; }

static bool video(const void *data, unsigned w, unsigned h, size_t pitch, enum retro_pixel_format format)
{
	size_t bpp = format == RETRO_PIXEL_FORMAT_XRGB8888 ? 4 : 2;
	if (!data || !w || !h || w > 256 || h > 240)
		return false;
	for (unsigned y = 0; y < h; y++)
		memcpy(last_frame + y * w * bpp, (const uint8_t *)data + y * pitch, w * bpp);
	last_bytes = (size_t)w * h * bpp;
	video_frames++;
	return true;
}
static uint64_t fnv(const void *data, size_t n, uint64_t h)
{
	const uint8_t *p = data;
	for (size_t i = 0; i < n; i++)
		h = (h ^ p[i]) * UINT64_C(1099511628211);
	return h;
}

#define TOTAL 1500
static uint64_t straight_picture[TOTAL], straight_state[TOTAL];
static uint32_t straight_audio[TOTAL];

enum { FF_KEYS = 0x3000, RW_KEYS = 0xC000, GAME_KEYS = 0xFFF };
static uint32_t game_keys(unsigned frame) { return (uint32_t)(((uint64_t)frame * 2654435761u) >> 12) & GAME_KEYS; }

static int failures;
#define CHECK(c) do { if (!(c)) { failures++; fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static bb_retro_desc desc;
static bb_retro_services services;
static bb_retro_host host;
static struct retro_game_info game;
static uint8_t *state_scratch;

static void open_game(void)
{
	memset(&host, 0, sizeof host);
	video_frames = 0;
	now = 0;
	if (!bb_retro_open(&host, &desc, &services, &game)) {
		fprintf(stderr, "open failed\n");
		exit(2);
	}
	host.audit_audio = true;
}

/* The state after the frame that just ran */
static uint64_t state_hash(void)
{
	size_t n = core.serialize_size();
	if (!core.serialize(state_scratch, n)) {
		failures++;
		fprintf(stderr, "serialize failed\n");
		return 0;
	}
	/* A step back keeps the cartridge battery as it is now (the player's progress is never rewound), so the
	 * SRAM block is left out of the comparison. Blocks: "NESS" + size, then tag, little-endian size, data. */
	uint64_t h = UINT64_C(14695981039346656037);
	size_t at = 8;
	while (at + 8 <= n) {
		uint32_t len;
		memcpy(&len, state_scratch + at + 4, 4);
		if (!memcmp(state_scratch + at, "gend", 4) || at + 8 + len > n)
			break;
		if (memcmp(state_scratch + at, "SRAM", 4))
			h = fnv(state_scratch + at, 8 + (size_t)len, h);
		at += 8 + (size_t)len;
	}
	return h;
}

/* One emulated frame with the picture, sound and state recorded for it */
static void step_frame(unsigned frame, uint32_t keys, uint64_t *picture, uint32_t *audio, uint64_t *state, bool extra)
{
	unsigned before = video_frames;
	host.audio_hash = 2166136261u;
	if (extra)
		bb_retro_run_frame(&host, keys, true);   /* fast forward's frames: no picture is shown */
	else {
		CHECK(bb_retro_step(&host, keys));
		now += 16667;
	}
	(void)frame;
	*audio = host.audio_hash;
	*picture = extra && video_frames == before ? 0 : fnv(last_frame, last_bytes, UINT64_C(14695981039346656037));
	*state = state_hash();
}

/* The player: one shown frame, as retro_ctr.c's loop does it. `emulated` is the number of the last frame run. */
static unsigned emulated;
static unsigned rewound_frames, ff_frames;
static unsigned compared, mismatched_pictures, mismatched_audio, unknown_states;
static unsigned first_bad_frame = ~0u;
static bool compare_audio = true;

static unsigned find_state(uint64_t hash, unsigned from, unsigned to)
{
	for (unsigned i = from; i < to; i++)
		if (straight_state[i] == hash)
			return i;
	return ~0u;
}

static void compare(unsigned frame, uint64_t picture, uint32_t audio, uint64_t state, bool has_picture)
{
	compared++;
	unsigned i = frame - 1;   /* entry i is the state after the (i + 1)th frame */
	if ((has_picture && picture != straight_picture[i]) || state != straight_state[i]) {
		mismatched_pictures++;
		if (first_bad_frame == ~0u)
			first_bad_frame = frame;
	}
	if (compare_audio && audio != straight_audio[i])
		mismatched_audio++;
}

static void shown_frame(uint32_t extra_keys)
{
	uint32_t held = bb_speed_input(game_keys(emulated + 1) | extra_keys, FF_KEYS, RW_KEYS);
	bool rewinding = bb_speed_rewinding();
	if (rewinding) {
		bool restart;
		int r = bb_speed_rewind_frame(&restart);
		CHECK(r != BB_SPEED_REWIND_FAILED);
		if (r == BB_SPEED_REWIND_STEPPED) {
			uint64_t hash = state_hash();
			unsigned at = find_state(hash, 0, TOTAL);
			if (at == ~0u) {
				unknown_states++;
				return;
			}
			emulated = at + 1;
		}
		rewound_frames++;
	}
	if (bb_speed_ff()) {
		for (unsigned extra = BB_SPEED_FF_EXTRA; extra; extra--) {
			uint64_t picture, state;
			uint32_t audio;
			held = game_keys(emulated + 1);
			step_frame(emulated + 1, held, &picture, &audio, &state, true);
			emulated++;
			compare(emulated, picture, audio, state, false);
			bb_speed_capture();
			ff_frames++;
		}
	}
	uint64_t picture, state;
	uint32_t audio;
	held = game_keys(emulated + 1);
	step_frame(emulated + 1, held, &picture, &audio, &state, false);
	emulated++;
	if (rewinding) {
		/* the frame run while stepping back comes from a restored state: it is the straight run's next frame */
		compare(emulated, picture, audio, state, true);
	} else {
		compare(emulated, picture, audio, state, true);
		bb_speed_capture();
	}
}

const char *bb_retro_state_refusal(const bb_retro_host *h,const void *data,size_t size,const char **brief)
{
	(void)brief;
	return bb_nes_postcard_timing_conflict(h->av.timing.fps < 55,data,size) ? "region mismatch" : NULL;
}

static void refuse_opposite_region(const char *path)
{
	size_t size = core.serialize_size(), round = (size + 3) & ~(size_t)3;
	uint8_t *state = calloc(1,round);
	FILE *file = fopen(path,"rb");
	assert(file && state && fread(state,1,size,file) == size && fgetc(file) == EOF);
	fclose(file);
	uint64_t before = state_hash();
	CHECK(rh_load(state,round) == BB_STATE_OTHER);
	CHECK(!host.invalid && state_hash() == before);
	free(state);
}

#define BIND(field) do { *(void **)(&core.field) = dlsym(lib, "retro_" #field); \
	if (!core.field) { fprintf(stderr, "missing retro_%s\n", #field); return 2; } } while (0)

int main(int argc, char **argv)
{
	if (argc != 3) {
		fprintf(stderr, "usage: speed CORE.so ROM.nes\n");
		return 2;
	}
	void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
	if (!lib) {
		fprintf(stderr, "dlopen: %s\n", dlerror());
		return 2;
	}
	BIND(set_environment); BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
	BIND(set_input_poll); BIND(set_input_state); BIND(init); BIND(deinit); BIND(run); BIND(reset);
	BIND(unload_game); BIND(load_game); BIND(get_system_info); BIND(get_system_av_info);
	BIND(get_memory_data); BIND(get_memory_size); BIND(serialize_size); BIND(serialize); BIND(unserialize);
	FILE *f = fopen(argv[2], "rb");
	if (!f) { perror(argv[2]); return 2; }
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	void *rom = malloc((size_t)size);
	if (!rom || fread(rom, 1, (size_t)size, f) != (size_t)size) return 2;
	fclose(f);
	desc = (bb_retro_desc){.system = &test_system, .core = &core, .system_dir = ".", .save_dir = ".",
		.max_width = 256, .max_height = 240, .common_settings = true};
	services = (bb_retro_services){.ticks = ticks, .ticks_per_second = 1000000, .video = video};
	game = (struct retro_game_info){.path = argv[2], .data = rom, .size = (size_t)size};

	/* 1. The straight run */
	open_game();
	state_scratch = malloc(core.serialize_size() + 16);
	for (unsigned i = 0; i < TOTAL; i++) {
		uint64_t picture, state;
		uint32_t audio;
		step_frame(i, game_keys(i + 1), &picture, &audio, &state, false);
		straight_picture[i] = picture;
		straight_audio[i] = audio;
		straight_state[i] = state;
	}
	bb_retro_close(&host);
	/* frame numbers: straight_*[i] is the state after the (i+1)th frame, whose keys are game_keys(i + 1);
	 * `emulated` counts completed frames, so frame k (1-based) is entry k - 1 */
	for (unsigned i = 0; i + 1 < TOTAL; i++)
		CHECK(straight_state[i] != straight_state[i + 1]);

	/* 2. Rewind */
	open_game();
	int open = bb_retro_rewind_open(&host, 2u << 20, BB_REWIND_INLINE);
	CHECK(open == BB_RETRO_REWIND_ON);
	bb_speed_begin(0, false);
	emulated = 0;
	for (unsigned i = 0; i < 600; i++)
		shown_frame(0);
	CHECK(emulated == 600);
	const char *opposite = getenv("NES_OPPOSITE_STATE");
	if (opposite)
		refuse_opposite_region(opposite);
	unsigned before_rewind = emulated;
	for (unsigned i = 0; i < 400 && emulated + 300 > before_rewind; i++)
		shown_frame(RW_KEYS);   /* keys held: the pair itself never reaches the game */
	CHECK(unknown_states == 0);
	CHECK(emulated + 250 < before_rewind);   /* it really went back */
	unsigned rewound_to = emulated;
	for (unsigned i = 0; i < 300; i++)
		shown_frame(0);
	CHECK(emulated > rewound_to + 250);
	printf("rewind: %u..%u back to %u and on, %u shown frames of stepping back, %u frames compared, %u picture/state differences, %u sound differences, first at %u\n",
	       0u, before_rewind, rewound_to, rewound_frames, compared, mismatched_pictures, mismatched_audio,
	       first_bad_frame == ~0u ? 0 : first_bad_frame);
	CHECK(mismatched_pictures == 0);
	CHECK(mismatched_audio == 0);
	bb_retro_rewind_close();
	bb_retro_close(&host);

	/* 3. Fast forward */
	compared = mismatched_pictures = mismatched_audio = 0;
	first_bad_frame = ~0u;
	open_game();
	open = bb_retro_rewind_open(&host, 2u << 20, BB_REWIND_INLINE);
	CHECK(open == BB_RETRO_REWIND_ON);
	bb_speed_begin(0, false);
	emulated = 0;
	for (unsigned i = 0; i < 100; i++)
		shown_frame(0);
	shown_frame(FF_KEYS);        /* the pair toggles fast forward on */
	for (unsigned i = 0; i < 150; i++)
		shown_frame(0);
	CHECK(bb_speed_ff());
	shown_frame(FF_KEYS);        /* ... and off again */
	CHECK(!bb_speed_ff());
	for (unsigned i = 0; i < 100; i++)
		shown_frame(0);
	CHECK(ff_frames >= 3 * 150);
	printf("fast forward: %u extra frames, %u emulated, %u frames compared, %u picture/state differences, %u sound differences, first at %u\n",
	       ff_frames, emulated, compared, mismatched_pictures, mismatched_audio, first_bad_frame == ~0u ? 0 : first_bad_frame);
	CHECK(emulated > 100 + 4 * 150);
	CHECK(mismatched_pictures == 0);
	CHECK(mismatched_audio == 0);
	bb_retro_rewind_close();
	bb_retro_close(&host);
	free(rom);
	free(state_scratch);
	dlclose(lib);
	if (failures)
		return 1;
	printf("NES rewind and fast forward through the shared player: PASS\n");
	return 0;
}
