/* Pending interrupt with IME clear repeats the first fetch after HALT. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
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
	return false;
}

static void video(const void *data, unsigned w, unsigned h, size_t pitch)
{ (void)data; (void)w; (void)h; (void)pitch; }

static size_t audio(const int16_t *data, size_t frames) { (void)data; return frames; }
static void poll(void) {}
static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id)
{ (void)port; (void)device; (void)index; (void)id; return 0; }

static void check_model(bool cgb)
{
	uint8_t rom[0x8000] = {0};
	const uint8_t entry[] = {0, 0xc3, 0x50, 0x01};
	const uint8_t code[] = {
		0xf3, 0x3e, 1, 0xea, 0xff, 0xff, 0xe0, 0x0f, // DI, IE = IF = 1.
		0x76, 0x3e, 0x12,  // HALT; its next opcode is also read as LD A's operand.
		0xea, 0x00, 0xc0,  // The literal $12 executes as LD (DE),A.
		0xf0, 0x0f, 0xe6, 1, 0xea, 0x01, 0xc0, // Pending IF is retained.
		0x18, 0xfe,
	};
	memcpy(rom + 0x100, entry, sizeof(entry));
	memcpy(rom + 0x134, "HALT TEST", 9);
	rom[0x143] = cgb ? 0xc0 : 0;
	for (unsigned i = 0x134; i < 0x14d; ++i)
		rom[0x14d] -= rom[i] + 1;
	memcpy(rom + 0x150, code, sizeof(code));

	struct retro_game_info cart = {.path = cgb ? "halt.gbc" : "halt.gb",
	                               .data = rom, .size = sizeof(rom)};
	assert(retro_load_game(&cart));
	retro_run();
	const uint8_t *wram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
	assert(wram && retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) >= 2);
	printf("%s HALT duplicate fetch and pending flag: %02x %02x\n",
	       cgb ? "CGB" : "DMG", wram[0], wram[1]);
	assert(wram[0] == 0x3e && wram[1] == 1);
	retro_unload_game();
}

int main(void)
{
	retro_set_environment(environment);
	retro_set_video_refresh(video);
	retro_set_audio_sample_batch(audio);
	retro_set_input_poll(poll);
	retro_set_input_state(input);
	retro_init();
	check_model(false);
	check_model(true);
	retro_deinit();
}
