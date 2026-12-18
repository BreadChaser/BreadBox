#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"
#include "gambatte_cheat_code.h"
#include "bb_cheats.h"
#include <sys/stat.h>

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

static void run(void)
{
	for (unsigned i = 0; i < 4; i++)
		retro_run();
}

static void check_cheats(void)
{
	assert(mkdir("sdmc:", 0777) == 0);
	assert(mkdir("sdmc:/3ds", 0777) == 0);
	assert(mkdir("sdmc:/3ds/BreadBox", 0777) == 0);
	bb_cheats cheats = {0};
	bb_cheats_open_checked(&cheats, "gb", "probe", retro_cheat_reset, retro_cheat_set,
	                       gambatte_cheat_code_valid);
	/* Set ROM[$4000]=$a7 and freeze WRAM[$c123]=$7b. */
	const char *invalid[] = {"ZZZ-ZZZ", "A70-00B-3", "A70-007", "A70 00B",
	                         "017B23CG", "907B23C1", "017B23C1+", "017B23C1+A70-00B",
	                         "30C-C53", "009-1E1-3B7"};   /* the packer leaves these out: Gambatte masks the address, mGBA ignores them */
	for (unsigned i = 0; i < sizeof(invalid) / sizeof(*invalid); ++i)
		assert(!bb_cheats_add(&cheats, "Malformed", invalid[i]));
	assert(bb_cheats_add(&cheats, "ROM probe", "A70-00B-302"));
	assert(bb_cheats_add(&cheats, "RAM probe", "017B23C1"));
	uint8_t *wram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
	assert(wram && retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) >= 0x124);
	run();
	assert(wram[0] == 0x36 && wram[1] == 0x47 && wram[0x123] == 0);
	assert(bb_cheats_toggle(&cheats, 0) && bb_cheats_toggle(&cheats, 1));
	run();
	assert(wram[0] == 0xa7 && wram[1] == 0x47 && wram[0x123] == 0x7b);
	bb_cheats_close(&cheats);
	wram[0x123] = 0;
	run();
	assert(wram[0] == 0x36 && wram[1] == 0x47 && wram[0x123] == 0);
	bb_cheats_open_checked(&cheats, "gb", "probe", retro_cheat_reset, retro_cheat_set,
	                       gambatte_cheat_code_valid);
	assert(bb_cheats_count(&cheats) == 2 && bb_cheats_enabled(&cheats, 0) && bb_cheats_enabled(&cheats, 1));
	run();
	assert(wram[0] == 0xa7 && wram[1] == 0x47 && wram[0x123] == 0x7b);
	assert(bb_cheats_toggle(&cheats, 0));
	run();
	assert(wram[0] == 0x36 && wram[1] == 0x47 && wram[0x123] == 0x7b);
	assert(bb_cheats_toggle(&cheats, 1));
	wram[0x123] = 0;
	run();
	assert(wram[0x123] == 0);
	bb_cheats_close(&cheats);
	retro_cheat_set(0, true, "A70-007");
	run();
	assert(wram[0] == 0x36 && wram[1] == 0x47);
	retro_cheat_set(0, true, "A70-00B");
	run();
	assert(wram[0] == 0xa7 && wram[1] == 0xa7);
	retro_cheat_reset();
	FILE *invalid_file = fopen("sdmc:/3ds/BreadBox/cheats/gb/probe.cht", "a");
	assert(invalid_file);
	assert(fputs("cheat2_desc = \"Old typo\"\ncheat2_code = \"A70-007\"\ncheat2_enable = true\n",
	             invalid_file) >= 0);
	assert(fclose(invalid_file) == 0);
	bb_cheats_open_checked(&cheats, "gb", "probe", retro_cheat_reset, retro_cheat_set,
	                       gambatte_cheat_code_valid);
	assert(bb_cheats_count(&cheats) == 3 && !bb_cheats_enabled(&cheats, 2));
	assert(!bb_cheats_toggle(&cheats, 2));
	bb_cheats_close(&cheats);
	puts("PASS: Game Genie and GameShark coexist, persist and toggle through the shared list");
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
	if (strstr(argv[1], "cheats.gb")) {
		check_cheats();
	} else {
		run();
		const uint8_t expected[] = {0x7e, 0xfe, 0x7c, 0x7e, 0xff, 0xff,
		                            0xff, 0x3e, 0xff, 0xc3, 1, 0xff, 0x79, 0xde, 0xcf, 0xd0, 0x1f, 0xf8, 0x59, 0xa6, 4, 0x84, 0x84, 0x49, 0,
		                            2, 0xff, 0x65, 0x66, 0x67, 0x68, 0, 0, 0x7e};
		const uint8_t *wram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
		assert(wram && retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) >= sizeof(expected));
		for (unsigned i = 0; i < sizeof(expected); ++i) {
			if (wram[i] != expected[i])
				fprintf(stderr, "CGB check %u: expected %02x, got %02x\n", i, expected[i], wram[i]);
			assert(wram[i] == expected[i]);
		}
		puts("PASS: CGB speed switch, disconnected serial and infrared, DMA and banked VRAM, palette SRAM");
	}
	retro_unload_game();
	retro_deinit();
	free(rom);
}
