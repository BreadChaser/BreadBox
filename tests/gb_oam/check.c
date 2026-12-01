/* Exercise the model-specific upper OAM DMA source pages. */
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
static void poll(void) {}
static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id)
{ (void)port; (void)device; (void)index; (void)id; return 0; }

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

int main(int argc, char **argv)
{
	assert(argc == 2);
	size_t size;
	void *rom = read_file(argv[1], &size);
	retro_set_environment(environment);
	retro_set_video_refresh(video);
	retro_set_audio_sample_batch(audio);
	retro_set_input_poll(poll);
	retro_set_input_state(input);
	retro_init();
	struct retro_game_info game = {.path = argv[1], .data = rom, .size = size};
	assert(retro_load_game(&game));
	for (unsigned i = 0; i < 4; i++)
		retro_run();
	const uint8_t dmg[] = {0x29, 0x29, 0xa5, 0xc3, 0x7e};
	const uint8_t cgb[] = {0x29, 0xff, 0xff, 0xff, 0x7e};
	const uint8_t *expected = strstr(argv[1], ".gbc") ? cgb : dmg;
	const uint8_t *wram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
	assert(wram && retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) >= 16 + sizeof(dmg));
	for (unsigned i = 0; i < sizeof(dmg); i++) {
		if (wram[16 + i] != expected[i]) {
			fprintf(stderr, "%s: result %u expected %02x, got %02x\n",
			        argv[1], i, expected[i], wram[16 + i]);
			return 1;
		}
	}
	printf("PASS %s: OAM DMA uses the model-specific source window\n", argv[1]);
	retro_unload_game();
	retro_deinit();
	free(rom);
}
