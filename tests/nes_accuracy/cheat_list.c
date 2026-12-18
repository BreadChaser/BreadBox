#include "bb_paths.h"
/* The player's cheat list for the NES through the app's own list code (app/ui/bb_cheats.c): codes the player adds
 * are kept in a .cht file, switched on and off through the core's cheat calls, and still on after the file is
 * opened again. Effects are read from the running cartridge (raw RAM and Game Genie ROM patches).
 *
 *   cheat_list CORE.so CHEAT_PROBE.nes   (made with make-rom.py cheat-probe; work in the current folder)
 * GPL-2.0-or-later. */
#include <assert.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <zlib.h>
#include "app_policy.h"
#include "bb_cheatdb.h"
#include "bb_cheats.h"
#include "nes_cheat_code.h"
#include "retro_host.h"

static bb_retro_core core;
static const bb_system_t test_system = {.abi = BB_SYSTEM_ABI, .id = "nes"};
static uint64_t now;
static uint64_t ticks(void) { return now; }
bool bb_exec_held(void) { return true; }
const bb_system_t *bb_session_system(void) { return &test_system; }
static bool video(const void *d, unsigned w, unsigned h, size_t p, enum retro_pixel_format f)
{ (void)d; (void)w; (void)h; (void)p; (void)f; return true; }

#define BIND(field) do { *(void **)(&core.field) = dlsym(lib, "retro_" #field); assert(core.field); } while (0)

static bb_retro_host host;
static void frames(unsigned n)
{
	for (unsigned i = 0; i < n; i++) {
		assert(bb_retro_step(&host, 0));
		now += 16667;
	}
}

/* the cartridge copies RAM $10 to SRAM[1] and ROM byte $8100 to SRAM[2] every frame */
static unsigned char sram(unsigned i)
{
	unsigned char *p = core.get_memory_data(RETRO_MEMORY_SAVE_RAM);
	assert(p);
	return p[i];
}

static bool valid(const char *code) { return bb_nes_cheat_parse(code, NULL) != 0; }

static void attachment_key(const void *rom, size_t size, uint32_t crc, const char *db_path, uint8_t key[16])
{
	bb_nes_header header;
	assert(bb_nes_header_read(rom, size, size, &header));
	bb_nes_cheat_key(key, crc, &header);

	bb_cheatdb db;
	assert(bb_cheatdb_open(&db, db_path));
	uint32_t row;
	assert(bb_cheatdb_find_checked(&db, key, &row) == -1);
	assert(bb_cheatdb_find_extended(&db, key, &row) == 1);

	/* All of these headers can surround the same PRG+CHR bytes. */
	const bb_nes_header alternatives[] = {
		{.mapper = 2, .prg_bytes = header.prg_bytes, .chr_bytes = header.chr_bytes},
		{.mapper = 1, .submapper = 1, .prg_bytes = header.prg_bytes, .chr_bytes = header.chr_bytes},
		{.mapper = 1, .prg_bytes = 16384, .chr_bytes = size - 16 - 16384},
		{.mapper = 1, .prg_bytes = header.prg_bytes, .chr_bytes = header.chr_bytes, .trainer_bytes = 512}
	};
	for (unsigned i = 0; i < sizeof(alternatives) / sizeof(alternatives[0]); ++i) {
		uint8_t changed[16];
		bb_nes_cheat_key(changed, crc, &alternatives[i]);
		assert(bb_cheatdb_find_extended(&db, changed, &row) == 0);
	}
	bb_cheatdb_close(&db);
}

static void manual_cheat_rejected(void)
{
	const char *path = APP_SD_ROOT "/cheats/nes/manual.cht";
	static const char original[] = "cheats = 1\r\n# Keep this comment\r\ncheat0_desc = \"Malformed code\"\r\n"
	                               "cheat0_code = \"0010:31+4000:42\"\r\ncheat0_enable = true\r\n";
	FILE *file = fopen(path, "wb");
	assert(file);
	assert(fwrite(original, 1, sizeof(original) - 1, file) == sizeof(original) - 1);
	assert(!fclose(file));
	bb_cheats cheats = {0};
	bb_cheats_open_checked(&cheats, "nes", "manual", core.cheat_reset, core.cheat_set, valid);
	assert(bb_cheats_count(&cheats) == 1 && !bb_cheats_enabled(&cheats, 0));
	assert(!bb_cheats_toggle(&cheats, 0));
	assert(!bb_cheats_enabled(&cheats, 0));
	frames(4);
	assert(sram(1) != 0x31);
	bb_cheats_close(&cheats);
	char retained[sizeof(original)];
	file = fopen(path, "rb");
	assert(file && fread(retained, 1, sizeof(retained), file) == sizeof(original) - 1);
	assert(feof(file) && !ferror(file) && !memcmp(original, retained, sizeof(original) - 1));
	assert(!fclose(file));
}

static void cheat_bounds(void)
{
	unsigned char *ram = core.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
	assert(ram && core.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == 2048);
	ram[0x7ff] = 0;
	core.cheat_set(19, true, "1FFF:AA");
	frames(1);
	assert(ram[0x7ff] == 0xAA);
	core.cheat_set(19, true, "2000:AA");
	core.cheat_set(20, true, "1FFF:BB");
	ram[0x7ff] = 0;
	frames(1);
	assert(ram[0x7ff] == 0);

	char parts[65 * 8];
	for (unsigned i = 0; i < 65; ++i)
		memcpy(parts + i * 8, "0040:AB+", 8);
	parts[64 * 8 - 1] = 0;
	core.cheat_set(0, true, parts);
	frames(1);
	assert(ram[0x40] == 0xAB);
	parts[64 * 8 - 1] = '+';
	parts[65 * 8 - 1] = 0;
	core.cheat_set(0, true, parts);
	ram[0x40] = 0;
	frames(1);
	assert(ram[0x40] == 0);

	char length[1025];
	memset(length, ' ', sizeof(length));
	memcpy(length, "0040:CD", 7);
	length[1023] = 0;
	core.cheat_set(0, true, length);
	frames(1);
	assert(ram[0x40] == 0xCD);
	length[1023] = ' ';
	length[1024] = 0;
	core.cheat_set(0, true, length);
	ram[0x40] = 0;
	frames(1);
	assert(ram[0x40] == 0);
	core.cheat_reset();
}

static void cheat_list_bounds(void)
{
	bb_cheats cheats = {0};
	bb_cheats_open_with(&cheats, "nes", "bounds", core.cheat_reset, core.cheat_set,
	                    NULL, NULL, BB_NES_CHEAT_SLOTS, valid);
	for (unsigned i = 0; i <= 20; ++i) {
		char name[24], code[8];
		snprintf(name, sizeof(name), "Cheat %u", i);
		snprintf(code, sizeof(code), "%04X:5A", 0x40 + i);
		assert(bb_cheats_add(&cheats, name, code));
	}
	bb_cheats_enter(&cheats);
	assert(bb_cheats_count(&cheats) == 21);
	for (unsigned i = 0; i < 20; ++i)
		assert(bb_cheats_toggle(&cheats, i));
	assert(!bb_cheats_toggle(&cheats, 20) && !bb_cheats_enabled(&cheats, 20));
	unsigned char *ram = core.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
	ram[0x40 + 20] = 0;
	frames(1);
	for (unsigned i = 0; i < 20; ++i)
		assert(ram[0x40 + i] == 0x5A);
	assert(ram[0x40 + 20] == 0);
	bb_cheats_close(&cheats);
}

static void state_cross_toggle(void)
{
	size_t size = core.serialize_size();
	void *off = malloc(size), *on = malloc(size);
	unsigned char *ram = core.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
	assert(size && off && on && ram);
	ram[0x10] = 0x31;
	frames(3);
	assert(sram(1) == 0x31 && sram(2) == 0x11 && core.serialize(off, size));
	core.cheat_set(0, true, "0010:7F+SZAAAP");
	frames(3);
	assert(sram(1) == 0x7F && sram(2) == 0xA5 && core.serialize(on, size));

	core.cheat_reset();
	assert(core.unserialize(on, size) && ram[0x10] == 0x7F);
	ram[0x10] = 0x56;                       /* the restored byte is no longer frozen */
	frames(3);
	assert(sram(1) == 0x56 && sram(2) == 0x11);
	core.cheat_set(0, true, "0010:7F+SZAAAP");
	assert(core.unserialize(off, size) && ram[0x10] == 0x31);
	frames(3);
	assert(sram(1) == 0x7F && sram(2) == 0xA5);
	core.cheat_reset();
	free(on);
	free(off);
}

int main(int argc, char **argv)
{
	assert(argc == 3);
	void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
	assert(lib);
	BIND(set_environment); BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
	BIND(set_input_poll); BIND(set_input_state); BIND(init); BIND(deinit); BIND(run); BIND(reset);
	BIND(unload_game); BIND(load_game); BIND(get_system_info); BIND(get_system_av_info);
	BIND(get_memory_data); BIND(get_memory_size); BIND(serialize_size); BIND(serialize); BIND(unserialize);
	*(void **)(&core.cheat_reset) = dlsym(lib, "retro_cheat_reset");
	*(void **)(&core.cheat_set) = dlsym(lib, "retro_cheat_set");
	assert(core.cheat_reset && core.cheat_set);
	FILE *f = fopen(argv[2], "rb");
	assert(f && !fseek(f, 0, SEEK_END));
	long size = ftell(f);
	assert(size > 16 && !fseek(f, 0, SEEK_SET));
	void *rom = malloc((size_t)size);
	assert(rom && fread(rom, 1, (size_t)size, f) == (size_t)size);
	fclose(f);
	bb_retro_desc desc = {.system = &test_system, .core = &core, .system_dir = ".", .save_dir = ".",
	                      .max_width = 256, .max_height = 240, .common_settings = true};
	bb_retro_services services = {.ticks = ticks, .ticks_per_second = 1000000, .video = video};
	struct retro_game_info game = {.path = argv[2], .data = rom, .size = (size_t)size};
	assert(bb_retro_open(&host, &desc, &services, &game));

	assert(mkdir("sdmc:", 0777) == 0);
	assert(mkdir("sdmc:/3ds", 0777) == 0);
	assert(mkdir("sdmc:/3ds/BreadBox", 0777) == 0);
	bb_cheats cheats = {0};
	uint32_t crc = crc32(0, (const uint8_t *)rom + 16, (uInt)size - 16);
	uint8_t db_key[16];
	const char *db_path = "romfs:/cheats/nes.bbc";
	attachment_key(rom, (size_t)size, crc, db_path, db_key);
	bb_cheats_open_attached(&cheats, BBP_GAME("nes", "probe"), core.cheat_reset, core.cheat_set,
	                        db_path, db_key, BB_NES_CHEAT_SLOTS, valid);
	assert(!bb_cheats_add(&cheats, "Invalid part", "0010:7F+4000:42"));
	assert(!bb_cheats_add(&cheats, "Battery", "6003:42"));
	assert(bb_cheats_add(&cheats, "Lives", "0010:7f"));
	bb_cheats_enter(&cheats);
	assert(bb_cheats_count(&cheats) == 3 && !strcmp(bb_cheats_label(&cheats, 1), "Patch"));
	assert(!strcmp(bb_cheats_note(&cheats, 1), "Game Genie"));
	assert(!strcmp(bb_cheats_label(&cheats, 2), "Extra") && !strcmp(bb_cheats_note(&cheats, 2), "Cheat"));
	frames(4);
	assert(sram(1) == 0xFF || sram(1) == 0x00);   /* nothing is on yet */
	assert(sram(2) == 0x11);
	unsigned char saved = sram(4);
	core.cheat_set(9, true, "0010:31+6003:42");
	frames(4);
	assert(sram(1) != 0x31 && sram(4) == saved);
	assert(bb_cheats_toggle(&cheats, 0) && bb_cheats_toggle(&cheats, 1));
	frames(4);
	assert(sram(1) == 0x7F && sram(2) == 0xA5 && sram(4) == saved);
	size_t state_size = core.serialize_size();
	void *state = malloc(state_size);
	assert(state && state_size && core.serialize(state, state_size));
	frames(8);
	assert(core.unserialize(state, state_size));
	free(state);
	frames(4);
	assert(sram(1) == 0x7F && sram(2) == 0xA5 && sram(4) == saved);
	bb_cheats_leave(&cheats);                       /* closing the menu keeps the active codes */
	frames(2);
	assert(sram(1) == 0x7F && sram(2) == 0xA5);

	bb_cheats_close(&cheats);                       /* a new session: the file brings them back */
	frames(2);
	assert(sram(2) == 0x11);
	bb_cheats_open_attached(&cheats, BBP_GAME("nes", "probe"), core.cheat_reset, core.cheat_set,
	                        db_path, db_key, BB_NES_CHEAT_SLOTS, valid);
	bb_cheats_enter(&cheats);
	assert(bb_cheats_count(&cheats) == 3 && bb_cheats_enabled(&cheats, 0) && bb_cheats_enabled(&cheats, 1));
	frames(4);
	assert(sram(1) == 0x7F && sram(2) == 0xA5 && sram(4) == saved);
	assert(bb_cheats_toggle(&cheats, 1));            /* switching one off leaves the other on */
	frames(4);
	assert(sram(1) == 0x7F && sram(2) == 0x11);
	assert(bb_cheats_toggle(&cheats, 0));
	frames(4);
	assert(sram(2) == 0x11);   /* a frozen RAM value stays where the game left it */
	assert(bb_cheats_toggle(&cheats, 0) && bb_cheats_toggle(&cheats, 1));
	bb_cheats_close(&cheats);

	/* A header correction skips the old catalogue, including its saved switch.
	 * The manual code uses the same file and remains on. */
	db_key[14] ^= 1;
	bb_cheats_open_attached(&cheats, BBP_GAME("nes", "probe"), core.cheat_reset, core.cheat_set,
	                        db_path, db_key, BB_NES_CHEAT_SLOTS, valid);
	bb_cheats_enter(&cheats);
	assert(bb_cheats_count(&cheats) == 2 && !strcmp(bb_cheats_label(&cheats, 0), "Lives"));
	assert(bb_cheats_enabled(&cheats, 0) && !bb_cheats_enabled(&cheats, 1));
	assert(!bb_cheats_toggle(&cheats, 1));
	frames(3);
	assert(sram(1) == 0x7F && sram(2) == 0x11);
	bb_cheats_close(&cheats);
	db_key[14] ^= 1;
	bb_cheats_open_attached(&cheats, BBP_GAME("nes", "probe"), core.cheat_reset, core.cheat_set,
	                        db_path, db_key, BB_NES_CHEAT_SLOTS, valid);
	frames(3);
	assert(sram(1) == 0x7F && sram(2) == 0xA5);
	bb_cheats_close(&cheats);
	manual_cheat_rejected();
	cheat_bounds();
	cheat_list_bounds();
	state_cross_toggle();
	bb_retro_close(&host);
	free(rom);
	dlclose(lib);
	printf("NES cheat list through the app's list code: PASS\n");
	return 0;
}
