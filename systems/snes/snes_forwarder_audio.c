#include <3ds.h>

#include "app_paths.h"
#include "bb_forwarder_media.h"
#include "cold_code.h"
#include "retro_turbo.h"
#include "snes_blob.h"

BB_MENU_OBJECT_TEXT_CONST;

extern const bb_system_t bb_system_snes;
extern const bb_retro_core bb_retro_snes;

bool bb_forwarder_turbo_snes(const char *path, const bb_fw_turbo_sink *sink)
{
	if (!path || !sink)
		return false;
	char err[64];
	if (!bb_snes_blob_load(err, sizeof(err)))
		return false;

	static const struct retro_variable options[] = {
		{ "supafaust_renderer", "st" },
		{ "supafaust_thread_affinity_emu", "0x0" },
		{ "supafaust_thread_affinity_ppu", "0x0" },
		{ NULL, NULL },
	};
	const bb_retro_desc desc = {
		.system = &bb_system_snes,
		.core = &bb_retro_snes,
		.system_dir = BBP_BIOS_DIR,
		.variables = options,
		.max_width = 512,
		.max_height = 480,
		.keys = { [RETRO_DEVICE_ID_JOYPAD_START] = KEY_START },
	};
	struct retro_game_info game = { .path = path };
	bool ok = bb_retro_turbo_audio(&desc, &game, sink);
	bb_snes_blob_unload();
	return ok;
}
