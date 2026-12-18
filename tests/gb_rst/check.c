/* Original cartridge that times the two RST stack writes at DMA completion. */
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

int main(void)
{
	static uint8_t rom[0x8000];
	const uint8_t entry[] = {0x00, 0xc3, 0x50, 0x01};
	const uint8_t vector[] = {0xc3, 0x8b, 0xff}; // Jump past RST.
	const uint8_t setup[] = {
		0xf3, 0xaf, 0xe0, 0x40,  // DI, disable the LCD.
		0x3e, 0xa5, 0xea, 0x00, 0xc0, 0xea, 0x01, 0xc0,
		0x31, 0x02, 0xfe,        // SP = $FE02, with both writes in OAM.
		0x21, 0x80, 0xff,        // Copy the DMA routine to HRAM.
	};
	const uint8_t timer[] = {
		0x3e, 0xc0, 0xe0, 0x46, // DMA from WRAM, with $A5 in both result slots.
		0x06, 39, 0x05, 0x20, 0xfd, 0x00, 0xff, // Delay, NOP, then RST $38.
		0xfa, 0x00, 0xfe, 0xea, 0x00, 0xc1,     // Read low result to WRAM.
		0xfa, 0x01, 0xfe, 0xea, 0x01, 0xc1,     // Read high result to WRAM.
		0x18, 0xfe,
	};
	memcpy(rom + 0x38, vector, sizeof(vector));
	memcpy(rom + 0x100, entry, sizeof(entry));
	memcpy(rom + 0x134, "RST TEST", 8);
	for (unsigned i = 0x134; i < 0x14d; ++i)
		rom[0x14d] -= rom[i] + 1;
	memcpy(rom + 0x150, setup, sizeof(setup));
	unsigned pos = 0x150 + sizeof(setup);
	for (unsigned i = 0; i < sizeof(timer); ++i) {
		rom[pos++] = 0x36; // LD (HL),d8; INC HL.
		rom[pos++] = timer[i];
		rom[pos++] = 0x23;
	}
	rom[pos++] = 0xc3;
	rom[pos++] = 0x80;
	rom[pos] = 0xff; // JP $FF80.

	retro_set_environment(environment);
	retro_set_video_refresh(video);
	retro_set_audio_sample_batch(audio);
	retro_set_input_poll(poll);
	retro_set_input_state(input);
	retro_init();
	struct retro_game_info cart = {.path = "rst.gb", .data = rom, .size = sizeof(rom)};
	assert(retro_load_game(&cart));
	for (unsigned i = 0; i < 4; ++i)
		retro_run();

	const uint8_t *wram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
	assert(wram && retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) >= 0x102);
	printf("OAM stack bytes: %02x %02x\n", wram[0x100], wram[0x101]);
	assert(wram[0x100] == 0x8b && wram[0x101] == 0xa5);
	retro_unload_game();
	retro_deinit();
}
