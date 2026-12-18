/* Original cartridge that samples STAT just before and after the mode 3 edge. */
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

static void make_rom(uint8_t *rom, bool cgb)
{
	const uint8_t entry[] = {0x00, 0xc3, 0x50, 0x01};
	const uint8_t setup[] = {
		0xf3, 0x31, 0xff, 0xdf,        // DI; LD SP, $DFFF.
		0x21, 0x40, 0xc0,              // Store the observed modes at $C040.
		0x3e, 2, 0xe0, 0xff,           // Enable STAT in IE.
	};
	const uint8_t wait_for_oam_irq[] = {
		0xf3, 0xaf, 0xe0, 0x41,                  // Mask STAT sources with IME off.
		0xf0, 0x44, 0xfe, 24, 0x20, 0xfa,        // Wait for LY = 24.
		0xf0, 0x41, 0xe6, 3, 0xfe, 3, 0x20, 0xf8, // Wait for the pixel transfer.
		0x3e, 0x20, 0xe0, 0x41, 0xaf, 0xe0, 0x0f, // Enable OAM STAT and clear IF.
		0xfb, 0x76,                              // EI; HALT, woken by line 25.
	};
	const uint8_t sample[] = {0xf0, 0x41, 0xe6, 3, 0x22}; // Keep the sampled mode.
	const uint8_t end[] = {0x36, 0x7e, 0x18, 0xfe};       // Mark completion.
	rom[0x48] = 0xd9;                                      // RETI.
	memcpy(rom + 0x100, entry, sizeof(entry));
	memcpy(rom + 0x134, "STAT EDGE", 9);
	rom[0x143] = cgb ? 0xc0 : 0;
	for (unsigned i = 0x134; i < 0x14d; ++i)
		rom[0x14d] -= rom[i] + 1;
	memcpy(rom + 0x150, setup, sizeof(setup));
	unsigned pos = 0x150 + sizeof(setup);
	for (unsigned delay = 8; delay <= 9; ++delay) {
		memcpy(rom + pos, wait_for_oam_irq, sizeof(wait_for_oam_irq));
		pos += sizeof(wait_for_oam_irq);
		memset(rom + pos, 0x00, delay); // Delay by eight or nine NOPs after RETI.
		pos += delay;
		memcpy(rom + pos, sample, sizeof(sample));
		pos += sizeof(sample);
	}
	memcpy(rom + pos, end, sizeof(end));
}

static void check_model(bool cgb)
{
	uint8_t rom[0x8000] = {0};
	make_rom(rom, cgb);
	struct retro_game_info cart = {.path = cgb ? "stat.gbc" : "stat.gb",
	                               .data = rom, .size = sizeof(rom)};
	assert(retro_load_game(&cart));
	for (unsigned frame = 0; frame < 6; ++frame)
		retro_run();

	const uint8_t *wram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
	assert(wram && retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) >= 0x43);
	printf("%s STAT eight and nine NOPs after OAM IRQ return: %u %u\n",
	       cgb ? "CGB" : "DMG", wram[0x40], wram[0x41]);
	fflush(stdout);
	assert(wram[0x40] == 2 && wram[0x41] == 3 && wram[0x42] == 0x7e);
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
