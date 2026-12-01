/* Original guest probe for the Color APU's two digital output registers. */
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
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

#define write_io(reg, value) 0x3e, (value), 0xe0, (reg)
#define sample_io(reg) 0xf0, (reg), 0x22

static void make_rom(uint8_t *rom, bool cgb)
{
	const uint8_t entry[] = {0x00, 0xc3, 0x50, 0x01};
	const uint8_t code[] = {
		0xf3, 0x21, 0x00, 0xc1, // DI; results at $C100.
		write_io(0x26, 0), sample_io(0x76), sample_io(0x77),
		write_io(0x26, 0x80), write_io(0x25, 0), // Power on, disconnect all stereo routes.
		write_io(0x11, 0x80), write_io(0x12, 0x50), write_io(0x13, 0xe9), write_io(0x14, 0x87),
		write_io(0x16, 0x80), write_io(0x17, 0x90), write_io(0x18, 0xe3), write_io(0x19, 0x87),
		// Set all 32 wave samples to $A, so phase cannot mask the output level.
		0x0e, 0x30, 0x3e, 0xaa, // LD C, $30; LD A, $AA.
		0xe2, 0x0c, 0xcb, 0x71, 0x28, 0xfa, // Write through $FF00+C until C reaches $40.
		write_io(0x1a, 0x80), write_io(0x1c, 0x20), write_io(0x1d, 0), write_io(0x1e, 0x80),
		write_io(0x21, 0xc0), write_io(0x22, 0), write_io(0x23, 0x80),
		0x01, 0x00, 0x00, 0x16, 0xff, // Accumulate output bits in B and C over 255 samples.
		0xf0, 0x76, 0xb0, 0x47, 0xf0, 0x77, 0xb1, 0x4f, 0x15, 0x20, 0xf5,
		0x78, 0x22, 0x79, 0x22, // Save B and C.
		write_io(0x1c, 0x40), write_io(0x77, 0xff), // Halve wave volume, then try a PCM write.
		0xf0, 0x77, 0xe6, 0x0f, 0x22,
		0x36, 0x7e, 0x18, 0xfe, // Completion marker.
	};
	memcpy(rom + 0x100, entry, sizeof(entry));
	memcpy(rom + 0x134, "PCM PROBE", 9);
	rom[0x143] = cgb ? 0xc0 : 0;
	for (unsigned i = 0x134; i < 0x14d; ++i)
		rom[0x14d] -= rom[i] + 1;
	memcpy(rom + 0x150, code, sizeof(code));
}

static void check_model(bool cgb)
{
	uint8_t rom[0x8000] = {0};
	make_rom(rom, cgb);
	struct retro_game_info cart = {.path = cgb ? "pcm.gbc" : "pcm.gb", .data = rom, .size = sizeof(rom)};
	assert(retro_load_game(&cart));
	for (unsigned frame = 0; frame < 3; ++frame)
		retro_run();

	const uint8_t *wram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
	assert(wram && retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) >= 0x106);
	const uint8_t dmg[] = {0xff, 0xff, 0xff, 0xff, 0x0f, 0x7e};
	const uint8_t color[] = {0, 0, 0x95, 0xca, 5, 0x7e};
	const uint8_t *sample = wram + 0x100;
	printf("%s PCM reads: %02x %02x %02x %02x %02x %02x\n", cgb ? "CGB" : "DMG",
	       sample[0], sample[1], sample[2], sample[3], sample[4], sample[5]);
	fflush(stdout);
	assert(memcmp(sample, cgb ? color : dmg, sizeof(color)) == 0);
	retro_unload_game();
}

static void check_noise_divider(void)
{
	uint8_t rom[0x8000] = {0};
	make_rom(rom, true);
	const uint8_t code[] = {
		0xf3, 0x31, 0xfe, 0xdf, 0x21, 0x00, 0xc2, // DI; SP=$DFFE; results at $C200.
		write_io(0x26, 0), write_io(0x04, 0), write_io(0x26, 0x80),
		write_io(0x25, 0), write_io(0x21, 0x81), write_io(0x22, 0), write_io(0x23, 0x80),
		0x06, 0x07, // Seven falling edges. The envelope still reads 8.
		0xcd, 0xb0, 0x01, 0x05, 0x20, 0xfa,
		0xcd, 0xba, 0x01,
		0xcd, 0xb0, 0x01, // Eighth falling edge. The envelope reads 7.
		0xcd, 0xba, 0x01,
		0x06, 0x08, // Another eight falling edges. The envelope reads 6.
		0xcd, 0xb0, 0x01, 0x05, 0x20, 0xfa,
		0xcd, 0xba, 0x01,
		0x36, 0x7e, 0x18, 0xfe,
	};
	const uint8_t fall[] = {
		0xf0, 0x04, 0xcb, 0x67, 0x28, 0xfa, // Wait for DIV-APU high.
		0xe0, 0x04, 0xc9, // Reset DIV, producing one falling edge.
	};
	const uint8_t sample[] = {
		0xf0, 0x77, 0xe6, 0xf0, 0x28, 0xfa, // Wait for a high noise output.
		0x22, 0xc9,
	};
	memcpy(rom + 0x150, code, sizeof(code));
	memcpy(rom + 0x1b0, fall, sizeof(fall));
	memcpy(rom + 0x1ba, sample, sizeof(sample));
	struct retro_game_info cart = {.path = "noise-divider.gbc", .data = rom, .size = sizeof(rom)};
	assert(retro_load_game(&cart));

	// The first callback is partway into the sixteen-edge sequence.
	retro_run();
	size_t size = retro_serialize_size();
	void *state = malloc(size);
	assert(state && retro_serialize(state, size));
	for (unsigned attempt = 0; attempt < 2; ++attempt) {
		for (unsigned frame = 0; frame < 3; ++frame)
			retro_run();
		const uint8_t *wram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
		const uint8_t expected[] = {0x80, 0x70, 0x60, 0x7e};
		printf("CGB DIV noise levels: %02x %02x %02x %02x\n",
		       wram[0x200], wram[0x201], wram[0x202], wram[0x203]);
		fflush(stdout);
		assert(memcmp(wram + 0x200, expected, sizeof(expected)) == 0);
		if (!attempt)
			assert(retro_unserialize(state, size));
	}
	free(state);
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
	check_noise_divider();
	retro_deinit();
}
