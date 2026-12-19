#include <3ds.h>
#include <string.h>

#include "app_paths.h"
#include "bb_forwarder_media.h"
#include "bb_system.h"
#include "cold_code.h"
#include "gba_cart.h"
#include "libretro.h"

BB_MENU_OBJECT_TEXT_CONST;

extern void gpsp_retro_set_environment(retro_environment_t);
extern void gpsp_retro_set_video_refresh(retro_video_refresh_t);
extern void gpsp_retro_set_audio_sample(retro_audio_sample_t);
extern void gpsp_retro_set_audio_sample_batch(retro_audio_sample_batch_t);
extern void gpsp_retro_set_input_poll(retro_input_poll_t);
extern void gpsp_retro_set_input_state(retro_input_state_t);
extern void gpsp_retro_init(void);
extern void gpsp_retro_deinit(void);
extern bool gpsp_retro_load_game(const struct retro_game_info *);
extern void gpsp_retro_unload_game(void);
extern void gpsp_retro_run(void);
extern void gpsp_retro_get_system_av_info(struct retro_system_av_info *);
extern void gpsp_gba_rom_budget(unsigned);

static const bb_fw_turbo_sink *gba_sink;
static unsigned gba_rate;
static unsigned gba_frame;

static bool gba_env(unsigned cmd, void *data)
{
	switch (cmd) {
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
		*(const char **)data = BBP_BIOS_DIR;
		return true;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		return true;
	case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
		*(unsigned *)data = 2u; // Audio only, skip video
		return true;
	case RETRO_ENVIRONMENT_GET_CAN_DUPE:
		*(bool *)data = true;
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable *v = data;
		v->value = NULL;
		return false;
	}
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
		*(bool *)data = false;
		return true;
	default:
		return false;
	}
}

static void gba_vid(const void *d, unsigned w, unsigned h, size_t p) { (void)d; (void)w; (void)h; (void)p; }
static size_t gba_aud_batch(const int16_t *pcm, size_t n)
{
	if (gba_sink && gba_sink->push && pcm && n)
		gba_sink->push(gba_sink->ctx, pcm, n, gba_rate ? gba_rate : 32768u);
	return n;
}
static void gba_aud_sample(int16_t l, int16_t r) { int16_t s[2] = {l, r}; gba_aud_batch(s, 1); }
static void gba_in_poll(void) {}
static int16_t gba_in_state(unsigned port, unsigned dev, unsigned idx, unsigned id)
{
	(void)idx;
	if (port == 0 && dev == RETRO_DEVICE_JOYPAD && id == RETRO_DEVICE_ID_JOYPAD_START)
		return (gba_frame >= 180u && gba_frame < 188u) ? 1 : 0;
	return 0;
}

bool bb_forwarder_turbo_gba(const char *path, const bb_fw_turbo_sink *sink)
{
	if (!path || !sink || !sink->push)
		return false;

	const char *rom_path = NULL;
	if (gba_cart_prepare_progress(path, &rom_path, NULL) != GBA_CART_OK || !rom_path)
		return false;

	unsigned avail = bb_heap_available();
	const unsigned reserve = 3u * 1024u * 1024u;
	unsigned cache = avail > reserve ? (avail - reserve) / (1024u * 1024u) : 0u;
	if (cache < 4u)
		return false;
	gpsp_gba_rom_budget(cache);

	gba_sink = sink;
	gba_rate = 32768u;
	gba_frame = 0;

	gpsp_retro_set_environment(gba_env);
	gpsp_retro_set_video_refresh(gba_vid);
	gpsp_retro_set_audio_sample(gba_aud_sample);
	gpsp_retro_set_audio_sample_batch(gba_aud_batch);
	gpsp_retro_set_input_poll(gba_in_poll);
	gpsp_retro_set_input_state(gba_in_state);

	gpsp_retro_init();
	struct retro_game_info info = { .path = rom_path };
	bool loaded = gpsp_retro_load_game(&info);
	if (loaded) {
		struct retro_system_av_info av;
		gpsp_retro_get_system_av_info(&av);
		if (av.timing.sample_rate >= 8000.0 && av.timing.sample_rate <= 96000.0)
			gba_rate = (unsigned)(av.timing.sample_rate + 0.5);

		const uint64_t start = svcGetSystemTick();
		const uint64_t limit = (uint64_t)BB_FW_TURBO_WALL_MS * (SYSCLOCK_ARM11 / 1000u);
		while (aptMainLoop() && !aptShouldClose() && gba_frame < 2400u) {
			if ((gba_frame & 1u) == 0u) {
				if (svcGetSystemTick() - start >= limit)
					break;
				if (sink->canceled && sink->canceled(sink->ctx))
					break;
				if (sink->enough && sink->enough(sink->ctx))
					break;
			}
			gpsp_retro_run();
			++gba_frame;
		}
		gpsp_retro_unload_game();
	}
	gpsp_retro_deinit();
	gba_sink = NULL;
	return loaded;
}
