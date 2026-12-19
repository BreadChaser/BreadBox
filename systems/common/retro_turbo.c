#include <3ds.h>
#include <string.h>

#include "cold_code.h"
#include "retro_turbo.h"

BB_MENU_OBJECT_TEXT_CONST;

static const bb_fw_turbo_sink *turbo_sink;
static bb_retro_host *turbo_host;

static bool turbo_video(const void *data, unsigned w, unsigned h, size_t pitch, enum retro_pixel_format fmt)
{
	(void)data; (void)w; (void)h; (void)pitch; (void)fmt;
	return false;
}

static void turbo_audio(const int16_t *pcm, size_t frames)
{
	if (turbo_sink && turbo_sink->push && turbo_host && frames) {
		unsigned rate = (unsigned)(turbo_host->av.timing.sample_rate + 0.5);
		if (rate >= 8000u && rate <= 96000u)
			turbo_sink->push(turbo_sink->ctx, pcm, frames, rate);
	}
}

static uint64_t turbo_ticks(void) { return svcGetSystemTick(); }
static void turbo_sleep(uint64_t t) { (void)t; }

bool bb_retro_turbo_audio(const bb_retro_desc *desc, const struct retro_game_info *game,
	const bb_fw_turbo_sink *sink)
{
	if (!desc || !game || !sink || !sink->push)
		return false;

	bb_retro_host host;
	memset(&host, 0, sizeof(host));
	const bb_retro_services services = {
		.ticks = turbo_ticks,
		.ticks_per_second = SYSCLOCK_ARM11,
		.sleep = turbo_sleep,
		.video = turbo_video,
		.audio = turbo_audio,
	};
	turbo_sink = sink;
	turbo_host = &host;
	if (!bb_retro_open(&host, desc, &services, game)) {
		turbo_sink = NULL;
		turbo_host = NULL;
		return false;
	}
	host.skip = true;

	const uint64_t start = svcGetSystemTick();
	const uint64_t limit = (uint64_t)BB_FW_TURBO_WALL_MS * (SYSCLOCK_ARM11 / 1000u);
	unsigned frames = 0;

	while (aptMainLoop() && !aptShouldClose()) {
		if ((frames & 1u) == 0u) {
			if (svcGetSystemTick() - start >= limit)
				break;
			if (sink->canceled && sink->canceled(sink->ctx))
				break;
			if (sink->enough && sink->enough(sink->ctx))
				break;
		}
		// Light Start tap around 3 s of game time to advance past silent splash screens.
		uint32_t held = (frames >= 180u && frames < 188u) ? KEY_START : 0u;
		if (!bb_retro_step(&host, held))
			break;
		++frames;
		if (frames >= 3600u)
			break;
	}

	bb_retro_close(&host);
	turbo_sink = NULL;
	turbo_host = NULL;
	return true;
}
