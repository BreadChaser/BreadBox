/* Run the original banking probes and restore a pre-fix postcard payload. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"

static bool environment(unsigned command, void *data)
{
	if (command == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT)
		return *(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
	if (command == RETRO_ENVIRONMENT_GET_CAN_DUPE) {
		*(bool *)data = true;
		return true;
	}
	if (command == RETRO_ENVIRONMENT_GET_VARIABLE) {
		struct retro_variable *var = data;
		if (!strcmp(var->key, "gambatte_gb_bootloader")) {
			var->value = "disabled";
			return true;
		}
	}
	return false;
}

static void video(const void *data, unsigned w, unsigned h, size_t pitch)
{ (void)data; (void)w; (void)h; (void)pitch; }

static size_t audio(const int16_t *data, size_t frames) { (void)data; return frames; }
static bool press_a;
static void poll(void) {}
static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id)
{
	return !port && device == RETRO_DEVICE_JOYPAD && !index &&
	       id == RETRO_DEVICE_ID_JOYPAD_A && press_a;
}

static void *read_file(const char *path, size_t *size)
{
	FILE *file = fopen(path, "rb");
	assert(file && fseek(file, 0, SEEK_END) == 0);
	long end = ftell(file);
	assert(end > 0 && fseek(file, 0, SEEK_SET) == 0);
	*size = (size_t)end;
	void *data = malloc(*size);
	assert(data && fread(data, 1, *size, file) == *size);
	assert(fclose(file) == 0);
	return data;
}

static void run(void)
{
	for (unsigned i = 0; i < 4; i++)
		retro_run();
}

static void check(const char *phase, const uint8_t *expected)
{
	const uint8_t *wram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
	assert(wram && retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) >= 6);
	printf("%s: %02x %02x %02x %02x %02x %02x\n",
	       phase, wram[0], wram[1], wram[2], wram[3], wram[4], wram[5]);
	assert(wram[5] == 0x7e);
	if (expected)
		assert(memcmp(wram, expected, 5) == 0);
}

int main(int argc, char **argv)
{
	assert(argc == 3 || argc == 4);
	const char *names[] = {"mbc1", "mbc1m", "mbc2", "plain", "battery", "nt_new", "nt_new_small", "bbd"};
	const uint8_t current[][5] = {
		{33, 32, 35, 0x5a, 0xff}, {16, 16, 16, 0xff, 0xff},
		{2, 0, 1, 0xfb, 0xfb}, {0x35, 0, 1, 0xbc, 0xab}, {0x35, 0, 1, 0xbc, 0xab},
		{18, 29, 112, 0x5a, 0xbc},
		{0, 1, 0, 0xff, 0xff},
		{0x20, 0x21, 0x26, 0xff, 0xff},
	};
	const uint8_t migrated[][5] = {
		{33, 0, 3, 0x5a, 0xff}, {48, 0, 48, 0xff, 0xff},
		{1, 0, 0, 0xfc, 0xfc}, {0xff, 0, 1, 0xbc, 0xab}, {0xff, 0, 1, 0xbc, 0xab},
	};
	unsigned index = 0;
	while (index < sizeof(names) / sizeof(*names) && strcmp(argv[1], names[index]))
		index++;
	assert(index < sizeof(names) / sizeof(*names));

	size_t size;
	void *rom = read_file(argv[2], &size);
	retro_set_environment(environment);
	retro_set_video_refresh(video);
	retro_set_audio_sample_batch(audio);
	retro_set_input_poll(poll);
	retro_set_input_state(input);
	retro_init();
	struct retro_game_info game = {.path = argv[2], .data = rom, .size = size};
	assert(retro_load_game(&game));
	run();
	size_t state_size = retro_serialize_size();
	void *state = malloc(state_size);
	assert(state && retro_serialize(state, state_size));
#ifdef CAPTURE_LEGACY_STATE
	(void)current; (void)migrated;
	check("pre-fix capture", NULL);
	FILE *out = fopen(argv[3], "wb");
	assert(out && fwrite(state, 1, state_size, out) == state_size && fclose(out) == 0);
#else
	check("hardware banking", current[index]);
	retro_reset();
	assert(retro_unserialize(state, state_size));
	run();
	check("current postcard", current[index]);
	if (argc == 3) {
		if (!strcmp(argv[1], "nt_new")) {
			press_a = true;
			run();
			press_a = false;
			check("split mode high-bank write after postcard", current[index]);
			const uint8_t *wram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
			assert(wram[6] == 1);
		}
		goto cleanup;
	}
	size_t old_size;
	void *old = read_file(argv[3], &old_size);
	assert(retro_unserialize(old, old_size));
	run();
	check("pre-fix postcard", migrated[index]);
	assert(retro_serialize(state, state_size) && retro_unserialize(state, state_size));
	run();
	check("resaved pre-fix postcard", migrated[index]);
	if (index < 2) {
		const uint8_t after_write[][5] = {
			{33, 32, 36, 0x5a, 0xff},
			{48, 16, 16, 0xff, 0xff},
		};
		uint8_t *wram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
		assert(wram && retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) > 6);
		wram[6] = 0;  // The old ROM did not initialize this test flag.
		press_a = true;
		run();
		press_a = false;
		run();
		check("first banking write after migration", after_write[index]);
		assert(retro_serialize(state, state_size) && retro_unserialize(state, state_size));
		run();
		check("post-write postcard", after_write[index]);
	}
	free(old);
cleanup:
#endif
	free(state);
	retro_unload_game();
	retro_deinit();
	free(rom);
}
