#pragma once

#include "bb_forwarder_media.h"
#include "retro_host.h"

// Silent, video-off headless turbo-boot audio capture for any bb_retro_core system.
// Runs at most BB_FW_TURBO_WALL_MS wall time and cancels immediately on sink->canceled().
bool bb_retro_turbo_audio(const bb_retro_desc *desc, const struct retro_game_info *game,
	const bb_fw_turbo_sink *sink);
