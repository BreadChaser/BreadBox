/* Run a public Mooneye mapper test ROM on the vendored Gambatte core. GPL-2.0-or-later. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"

static bool passed;

static bool environment(unsigned command, void *data)
{
	switch (command) {
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		return *(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
	case RETRO_ENVIRONMENT_GET_CAN_DUPE:
		*(bool *)data = true;
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable *var = data;
		if (!strcmp(var->key, "gambatte_gb_bootloader") || !strcmp(var->key, "gambatte_gb_colorization")) {
			var->value = "disabled";
			return true;
		}
		return false;
	}
	default:
		return false;
	}
}

static void video(const void *pixels, unsigned width, unsigned height, size_t pitch)
{
	if (!pixels || width != 160 || height != 144)
		return;
	uint32_t hash = 2166136261u;
	for (unsigned y = 0; y < height; ++y) {
		const uint16_t *row = (const uint16_t *)((const unsigned char *)pixels + y * pitch);
		for (unsigned x = 0; x < width; ++x)
			hash = (hash ^ ((row[x] & 0xF800) < 0x8000)) * 16777619u;
	}
	/* The foreground mask of Mooneye's “Test OK” screen at native resolution. */
	passed |= hash == UINT32_C(0x9443a228);
}

static size_t audio(const int16_t *pcm, size_t frames) { (void)pcm; return frames; }
static void poll(void) {}
static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id)
{
	(void)port; (void)device; (void)index; (void)id;
	return 0;
}

int main(int argc, char **argv)
{
	if (argc != 2)
		return 2;
	FILE *file = fopen(argv[1], "rb");
	if (!file)
		return 2;
	if (fseek(file, 0, SEEK_END))
		return 2;
	long size = ftell(file);
	if (size <= 0 || fseek(file, 0, SEEK_SET))
		return 2;
	void *rom = malloc((size_t)size);
	if (!rom || fread(rom, 1, (size_t)size, file) != (size_t)size)
		return 2;
	fclose(file);

	retro_set_environment(environment);
	retro_set_video_refresh(video);
	retro_set_audio_sample_batch(audio);
	retro_set_input_poll(poll);
	retro_set_input_state(input);
	retro_init();
	struct retro_game_info game = {.path = argv[1], .data = rom, .size = size};
	bool loaded = retro_load_game(&game);
	if (loaded) {
		for (int frame = 0; frame < 720 && !passed; ++frame)
			retro_run();
		retro_unload_game();
	}
	retro_deinit();
	free(rom);
	printf("%s %s\n", passed ? "PASS" : loaded ? "FAIL" : "LOAD FAIL", argv[1]);
	return passed ? 0 : 1;
}
