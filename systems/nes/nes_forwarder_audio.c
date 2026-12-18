#include <3ds.h>
#include <stdlib.h>

#include "app_paths.h"
#include "bb_forwarder_media.h"
#include "cold_code.h"
#include "gb_mem.h"
#include "nes_blob.h"
#include "nes_cart.h"
#include "nes_header.h"
#include "retro_turbo.h"

BB_MENU_OBJECT_TEXT_CONST;

extern const bb_system_t bb_system_nes;
extern const bb_retro_core bb_retro_nes;

bool bb_forwarder_turbo_nes(const char *path, const bb_fw_turbo_sink *sink)
{
	if (!path || !sink)
		return false;
	bb_content_id id = {0}, legacy = {0};
	bb_entry entry = {0};
	void *rom = NULL;
	size_t rom_size = 0;
	if (!bb_nes_cart_read(path, &id, &legacy, &entry, &rom, &rom_size, NULL, NULL) || !rom)
		return false;
	bb_nes_header hdr;
	if (!bb_nes_header_read(rom, rom_size, rom_size, &hdr)) {
		free(rom);
		return false;
	}
	char err[64];
	if (!bb_nes_blob_load(err, sizeof(err))) {
		free(rom);
		return false;
	}
	size_t bytes = 640u * 1024u + hdr.prg_bytes + 3u * hdr.chr_bytes;
	bool linear = true;
	void *arena = linearAlloc(bytes);
	if (!arena) {
		linear = false;
		arena = malloc(bytes);
	}
	if (!arena) {
		bb_nes_blob_unload();
		free(rom);
		return false;
	}

	const bb_retro_desc desc = {
		.system = &bb_system_nes,
		.core = &bb_retro_nes,
		.system_dir = BBP_BIOS_DIR,
		.max_width = 256,
		.max_height = 240,
		.keys = { [RETRO_DEVICE_ID_JOYPAD_START] = KEY_START },
	};
	bb_gb_mem_open(arena, bytes);
	struct retro_game_info game = { .path = path, .data = rom, .size = rom_size };
	bool ok = bb_retro_turbo_audio(&desc, &game, sink);

	bb_gb_mem_stats st;
	bb_gb_mem_close(&st);
	if (linear) linearFree(arena);
	else free(arena);
	bb_nes_blob_unload();
	free(rom);
	return ok;
}
