/* The CPU registers the core hands over at 0x100 (no boot ROM, as BreadBox runs it), against Pan Docs "Power Up
 * Sequence" (the same values Mooneye acceptance/boot_regs-dmgABC and boot_regs-cgb check). GPL-2.0-or-later.
 * boot CART MODEL: MODEL dmg (F B0), dmg0sum (header checksum 00: F 80), cgb, or reset (dmg values again after a reset
 * of the mbc1 cartridge, which switched its bank-0 window away). Cartridges: boot_rom.py. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"

static bool environment(unsigned command, void *data)
{
	switch (command) {
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		return *(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
	case RETRO_ENVIRONMENT_GET_CAN_DUPE:
		*(bool *)data = true;
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {   /* BreadBox's settings: no boot ROM, the model from the cartridge */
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
static void video(const void *p, unsigned w, unsigned h, size_t pitch) { (void)p; (void)w; (void)h; (void)pitch; }
static size_t audio(const int16_t *pcm, size_t frames) { (void)pcm; return frames; }
static void poll(void) {}
static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id) { (void)port; (void)device; (void)index; (void)id; return 0; }

int main(int argc, char **argv)
{
	assert(argc == 3);
	FILE *f = fopen(argv[1], "rb");
	assert(f);
	static unsigned char rom[0x100000];
	const size_t size = fread(rom, 1, sizeof(rom), f);
	assert(size >= 0x8000 && !fclose(f));
	/*                                  A     B     C     D     E     H     L     F     SP lo SP hi */
	static const uint8_t dmg[10]     = {0x01, 0x00, 0x13, 0x00, 0xD8, 0x01, 0x4D, 0xB0, 0xFE, 0xFF};
	static const uint8_t dmg0sum[10] = {0x01, 0x00, 0x13, 0x00, 0xD8, 0x01, 0x4D, 0x80, 0xFE, 0xFF};
	static const uint8_t cgb[10]     = {0x11, 0x00, 0x00, 0xFF, 0x56, 0x00, 0x0D, 0x80, 0xFE, 0xFF};
	const uint8_t *want = !strcmp(argv[2], "cgb") ? cgb : !strcmp(argv[2], "dmg0sum") ? dmg0sum : dmg;
	retro_set_environment(environment);
	retro_set_video_refresh(video);
	retro_set_audio_sample_batch(audio);
	retro_set_input_poll(poll);
	retro_set_input_state(input);
	retro_init();
	struct retro_game_info game = {.path = argv[1], .data = rom, .size = size};
	assert(retro_load_game(&game));
	for (int i = 0; i < 3; ++i)
		retro_run();
	if (!strcmp(argv[2], "reset")) {   /* the program switched bank 0 away; the registers are recorded again after this */
		retro_reset();
		for (int i = 0; i < 3; ++i)
			retro_run();
	}
	const uint8_t *wram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
	assert(wram && retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) >= 10);
	static const char *const names[10] = {"A", "B", "C", "D", "E", "H", "L", "F", "SP low", "SP high"};
	int bad = 0;
	for (int i = 0; i < 10; ++i)
		if (wram[i] != want[i]) {
			fprintf(stderr, "%s: %s at 0x100 is %02X, Pan Docs %02X\n", argv[2], names[i], wram[i], want[i]);
			bad = 1;
		}
	retro_unload_game();
	retro_deinit();
	if (bad)
		return 1;
	printf("PASS: %s registers at 0x100 as Pan Docs (Power Up Sequence)\n", argv[2]);
	return 0;
}
