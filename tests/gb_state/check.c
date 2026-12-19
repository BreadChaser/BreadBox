/* A Game Boy save state continues exactly as the run it was saved from: rewind, postcards and Continue all
 * restore states. The cartridge runs 9,600 frames with a changing joypad, saving at frames 600, 1800 and 3600;
 * each state is then loaded into a freshly loaded game, and the next 6,000 frames must give the same pictures,
 * the same sound samples and the same work RAM as the uninterrupted run, frame by frame.
 * check ROM. GPL-2.0-or-later. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "libretro.h"
#include "../../systems/gb/core/libgambatte/include/bb_gb_state_format.h"

enum { SAVES = 3, RUN = 6000, LAST = 3600 + RUN };
static const unsigned save_at[SAVES] = {600, 1800, 3600};
static uint32_t picture, sound;
static unsigned long samples;
static unsigned frame;   /* the frame being run, 1-based */
static bool drew_picture;

time_t __wrap_time(time_t *out) { if (out) *out = 1700000000; return 1700000000; }   /* the clock: fixed */
static uint32_t fnv(uint32_t h, const void *p, size_t n)
{
	const unsigned char *b = p;
	while (n--) h = (h ^ *b++) * 16777619u;
	return h;
}
static bool environment(unsigned c, void *d)
{
	if (c == RETRO_ENVIRONMENT_GET_CAN_DUPE) { *(bool *)d = true; return true; }
	if (c == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT) return true;
	return false;
}
static void video(const void *data, unsigned w, unsigned h, size_t pitch)
{
	if (!data) return;   /* a repeated frame: the picture stays */
	drew_picture = true;
	picture = 2166136261u;
	for (unsigned y = 0; y < h; y++) picture = fnv(picture, (const char *)data + y * pitch, w * 2);
}
static size_t audio(const int16_t *d, size_t f) { sound = fnv(sound, d, f * 4); samples += f; return f; }
static void poll(void) {}
static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id)
{
	if (port || index || device != RETRO_DEVICE_JOYPAD || id > RETRO_DEVICE_ID_JOYPAD_R) return 0;
	unsigned held = (frame * 2654435761u >> 7) % 37 < 9 ? (frame / 7) * 2246822519u >> 20 : 0;   /* bursts */
	return held >> (id % 16) & 1;
}

typedef struct { uint32_t picture, sound, ram, battery; unsigned long samples; bool drew_picture; } trace;

static trace step(void)
{
	sound = 2166136261u; samples = 0; drew_picture = false;
	retro_run();
	size_t n = retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM);
	const void *ram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
	assert(n && ram);
	size_t battery_size = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
	const void *battery = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
	assert(!battery_size || battery);
	return (trace){picture, sound, fnv(2166136261u, ram, n),
	               fnv(2166136261u, battery, battery_size), samples, drew_picture};
}

static void *rom;
static size_t rom_size;
static const char *rom_path;
static void load(void)
{
	struct retro_game_info game = {.path = rom_path, .data = rom, .size = rom_size};
	assert(retro_load_game(&game));
}

static void rejects_bad_tail(void *state, size_t size)
{
	unsigned char *tail = (unsigned char *)state + size - BB_GB_STATE_TAIL_BYTES;
	tail[0] ^= 1;
	assert(!retro_unserialize(state, size) && !retro_unserialize(state, size - 1));
	tail[0] ^= 1;

	/* Each phase is valid on its own. A saved stereo pair must agree. */
	unsigned char *difference = tail + BB_GB_STATE_TAIL_HEADER_BYTES + BB_GB_STATE_BLIP_BYTES;
	uint32_t phase;
	memcpy(&phase, difference, sizeof(phase));
	uint32_t adjacent = phase ? phase + 1 : UINT32_MAX;
	memcpy(difference, &adjacent, sizeof(adjacent));
	assert(!retro_unserialize(state, size));
	memcpy(difference, &phase, sizeof(phase));

	/* Restore the original counters after checking a nonsensical pacing delay. */
	unsigned char *samples = tail + 4 * sizeof(uint32_t);
	uint64_t original;
	memcpy(&original, samples, sizeof(original));
	uint64_t far_ahead = UINT64_MAX;
	memcpy(samples, &far_ahead, sizeof(far_ahead));
	assert(!retro_unserialize(state, size));
	memcpy(samples, &original, sizeof(original));
}

/* check ROM            : one process, the game unloaded and loaded again for each state
 * check ROM save PREFIX: plays straight, writes the states and the trace of every frame to PREFIX.*
 * check ROM load PREFIX: a fresh process: loads the game and one state at a time, continues, compares with the trace */
int main(int argc, char **argv)
{
	assert(argc == 2 || argc == 4);
	const char *mode = argc == 4 ? argv[2] : "", *prefix = argc == 4 ? argv[3] : "";
	bool fresh = !strcmp(mode, "load");
	char name[4096];
	rom_path = argv[1];
	FILE *f = fopen(rom_path, "rb"); assert(f);
	fseek(f, 0, SEEK_END); rom_size = (size_t)ftell(f); rewind(f);
	rom = malloc(rom_size); assert(rom && fread(rom, 1, rom_size, f) == rom_size); fclose(f);
	retro_set_environment(environment); retro_set_video_refresh(video); retro_set_audio_sample_batch(audio);
	retro_set_input_poll(poll); retro_set_input_state(input); retro_init();
	trace *full = calloc(LAST + 1, sizeof(*full));
	void *state[SAVES];
	size_t size = fresh ? 0 : (load(), retro_serialize_size());
	unsigned dupes = 0;
	if (fresh) {   /* the straight run's trace and states came from another process */
		snprintf(name, sizeof name, "%s.trace", prefix);
		FILE *t = fopen(name, "rb");
		assert(t && fread(&size, sizeof size, 1, t) == 1 && fread(full, sizeof(*full), LAST + 1, t) == LAST + 1);
		fclose(t);
		for (int s = 0; s < SAVES; s++) {
			snprintf(name, sizeof name, "%s.state%d", prefix, s);
			t = fopen(name, "rb");
			state[s] = malloc(size);
			assert(t && state[s] && fread(state[s], 1, size, t) == size);
			fclose(t);
		}
	} else {
		for (frame = 1; frame <= LAST; frame++) {
			full[frame] = step();
			dupes += !full[frame].drew_picture;
			for (int s = 0; s < SAVES; s++)
				if (frame == save_at[s]) { state[s] = malloc(size); assert(state[s] && retro_serialize(state[s], size)); }
		}
		retro_unload_game();
	}
	if (!strcmp(mode, "save")) {
		snprintf(name, sizeof name, "%s.trace", prefix);
		FILE *t = fopen(name, "wb");
		assert(t && fwrite(&size, sizeof size, 1, t) == 1 && fwrite(full, sizeof(*full), LAST + 1, t) == LAST + 1);
		fclose(t);
		for (int s = 0; s < SAVES; s++) {
			snprintf(name, sizeof name, "%s.state%d", prefix, s);
			t = fopen(name, "wb");
			assert(t && fwrite(state[s], 1, size, t) == size);
			fclose(t);
		}
		return 0;
	}
	for (int s = 0; s < SAVES; s++) {
		load();
		assert(retro_unserialize(state[s], size));
		picture = full[save_at[s]].picture;   /* the frontend already has the saved picture */
		rejects_bad_tail(state[s], size);
		for (frame = save_at[s] + 1; frame <= save_at[s] + RUN; frame++) {
			trace t = step();
			const trace *want = &full[frame];
			if (t.picture != want->picture || t.sound != want->sound || t.ram != want->ram ||
			    t.battery != want->battery || t.samples != want->samples ||
			    t.drew_picture != want->drew_picture) {
				printf("FAIL %s: state of frame %u, frame %u differs:%s%s%s%s%s%s\n", rom_path, save_at[s], frame,
				       t.picture != want->picture ? " picture" : "", t.sound != want->sound ? " sound" : "",
				       t.ram != want->ram ? " work RAM" : "", t.battery != want->battery ? " battery RAM" : "",
			       t.samples != want->samples ? " sample count" : "",
				       t.drew_picture != want->drew_picture ? " repeated frame" : "");
				return 1;
			}
		}
		retro_unload_game();
		free(state[s]);
	}
	retro_deinit();
	printf("%s: states of frames 600/1800/3600 continue 6,000 frames identical%s (pictures, sound, work RAM; %u still frames)\n",
	       rom_path, fresh ? " in a fresh process" : "", dupes);
	free(full); free(rom);
	return 0;
}
