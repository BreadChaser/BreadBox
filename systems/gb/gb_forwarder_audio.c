#include <3ds.h>
#include <stdlib.h>
#include <sys/stat.h>

#include "app_paths.h"
#include "bb_forwarder_media.h"
#include "cold_code.h"
#include "gb_blob.h"
#include "gb_cart.h"
#include "gb_mem.h"
#include "gb_paths.h"
#include "gb_retro.h"
#include "retro_turbo.h"

BB_MENU_OBJECT_TEXT_CONST;

extern const bb_system_t bb_system_gb;
extern const bb_retro_core bb_retro_gb;

bool bb_forwarder_turbo_gb(const char *path, const bb_fw_turbo_sink *sink)
{
	if (!path || !sink)
		return false;
	struct stat fst;
	if (stat(path, &fst) != 0 || fst.st_size <= 0 || fst.st_size > 16 * 1024 * 1024)
		return false;
	size_t arena_bytes = 0;
	if (!bb_gb_arena_bytes(path, &arena_bytes) || !arena_bytes)
		return false;
	char err[64];
	if (!bb_gb_blob_load(err, sizeof(err)))
		return false;
	bool linear = true;
	void *arena = linearAlloc(arena_bytes);
	if (!arena) {
		linear = false;
		arena = malloc(arena_bytes);
	}
	if (!arena) {
		bb_gb_blob_unload();
		return false;
	}

	bb_retro_desc desc = {
		.system = &bb_system_gb,
		.max_width = 160,
		.max_height = 144,
		.keys = { [RETRO_DEVICE_ID_JOYPAD_START] = KEY_START },
	};
	bb_gb_retro_config(&desc, &bb_retro_gb);
	desc.system_dir = BBP_GB_SYSTEM_DIR;
	bb_gb_retro_session(NULL);
	bb_gb_mem_open(arena, arena_bytes);

	struct retro_game_info game = { .path = path, .size = (size_t)fst.st_size };
	if (desc.ext && desc.ext->stream_size && bb_gb_zip_path(path)) game.size = desc.ext->stream_size(path);
	bool ok = bb_retro_turbo_audio(&desc, &game, sink);

	bb_gb_mem_stats st;
	bb_gb_mem_close(&st);
	if (linear) linearFree(arena);
	else free(arena);
	bb_gb_blob_unload();
	return ok;
}
