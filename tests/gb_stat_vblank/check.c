/* Original cartridges that observe STAT and VBlank IRQ flags at LY 144. */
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
	const uint8_t entry[] = {0x00, 0xc3, 0x50, 0x01};
	const uint8_t setup[] = {
		0xf3, 0x3e, 30, 0xe0, 0x45, // DI; LYC = 30, away from the probe.
		0x3e, 0x91, 0xe0, 0x40,     // Enable LCD.
		0x21, 0x00, 0xc0,           // Record two IF values in WRAM.
	};
	const uint8_t wait_visible[] = {
		0xf0, 0x44, 0xfe, 143, 0x20, 0xfa, // Wait for LY = 143.
		0xf0, 0x41, 0xe6, 3, 0xfe, 3, 0x20, 0xf8, // Wait for mode 3.
	};
	const uint8_t sample_vblank[] = {
		0xe0, 0x41, 0xaf, 0xe0, 0x0f, // Set selected STAT source and clear IF.
		0xf0, 0x44, 0xfe, 145, 0x20, 0xfa, // Wait until after entering VBlank.
		0xf0, 0x0f, 0xe6, 3, 0x22,  // Save the two interrupt flags.
	};
	memcpy(rom + 0x100, entry, sizeof(entry));
	memcpy(rom + 0x134, "STAT TEST", 9);
	rom[0x143] = cgb ? 0xc0 : 0;
	for (unsigned i = 0x134; i < 0x14d; ++i)
		rom[0x14d] -= rom[i] + 1;
	memcpy(rom + 0x150, setup, sizeof(setup));
	unsigned pos = 0x150 + sizeof(setup);
	const uint8_t stat_sources[] = {0x20, 0x10};
	for (unsigned i = 0; i < sizeof(stat_sources); ++i) {
		memcpy(rom + pos, wait_visible, sizeof(wait_visible));
		pos += sizeof(wait_visible);
		rom[pos++] = 0x3e; // LD A, STAT source.
		rom[pos++] = stat_sources[i];
		memcpy(rom + pos, sample_vblank, sizeof(sample_vblank));
		pos += sizeof(sample_vblank);
	}
	rom[pos++] = 0x36; // LD (HL), completion marker.
	rom[pos++] = 0x7e;
	rom[pos++] = 0x18;
	rom[pos] = 0xfe;

	struct retro_game_info cart = {.path = cgb ? "stat.gbc" : "stat.gb",
	                               .data = rom, .size = sizeof(rom)};
	assert(retro_load_game(&cart));
	for (unsigned i = 0; i < 6; ++i)
		retro_run();

	const uint8_t *wram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
	assert(wram && retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) >= 3);
	printf("%s VBlank IF for OAM-STAT and VBlank-STAT cases: %02x %02x\n",
	       cgb ? "CGB" : "DMG", wram[0], wram[1]);
	assert(wram[0] == (cgb ? 1 : 3) && wram[1] == 3 && wram[2] == 0x7e);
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
