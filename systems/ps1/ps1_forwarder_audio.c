#include <3ds.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "app_paths.h"
#include "bb_forwarder_media.h"
#include "bb_system.h"
#include "cold_code.h"
#include "emu.h"
#include "libretro.h"
#include "memory_cards.h"
#include "platform_video.h"
#include "ps1_bios.h"
#include "ps1_progress_paths.h"
#include "saveid.h"

BB_MENU_OBJECT_TEXT_CONST;

extern void retro_set_environment(retro_environment_t);
extern void retro_set_video_refresh(retro_video_refresh_t);
extern void retro_set_audio_sample(retro_audio_sample_t);
extern void retro_set_audio_sample_batch(retro_audio_sample_batch_t);
extern void retro_set_input_poll(retro_input_poll_t);
extern void retro_set_input_state(retro_input_state_t);
extern void retro_init(void);
extern void retro_deinit(void);
extern bool retro_load_game(const struct retro_game_info *);
extern void retro_unload_game(void);
extern void retro_run(void);
extern void retro_get_system_av_info(struct retro_system_av_info *);

static bool file_exists(const char *path)
{
	struct stat st;
	return path && path[0] && stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size >= 12;
}

bool bb_forwarder_snapshot_ps1(const char *path, const char *key, char *out, size_t cap)
{
	(void)key;
	if (!path || !out || !cap)
		return false;
	const char *base = strrchr(path, '/');
	base = base ? base + 1 : path;
	char name[256];
	snprintf(name, sizeof(name), "%s", base);
	char *dot = strrchr(name, '.');
	if (dot) *dot = '\0';

	// Check Continue thumbnail first (-1 = STATE_AUTO), then numbered postcard slots 0..11.
	char prefix[512];
	snprintf(prefix, sizeof(prefix), "%s/%s", PSX3D_STATE_DIR, name);
	int order[13] = { -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
	for (unsigned i = 0; i < 13u; ++i) {
		char cand[512];
		if (ps1_progress_slot_path(cand, sizeof(cand), prefix, order[i], true) > 0 &&
		    file_exists(cand)) {
			snprintf(out, cap, "%s", cand);
			return true;
		}
	}
	return false;
}

static const bb_fw_turbo_sink *ps1_sink;
static unsigned ps1_rate;
static unsigned ps1_frame;

static bool ps1_env(unsigned cmd, void *data)
{
	switch (cmd) {
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
		*(const char **)data = BBP_BIOS_DIR;
		return true;
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		return false;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		return true;
	case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
		*(unsigned *)data = 2u; // Audio only, skip video output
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

static void ps1_vid(const void *d, unsigned w, unsigned h, size_t p) { (void)d; (void)w; (void)h; (void)p; }
static size_t ps1_aud_batch(const int16_t *pcm, size_t n)
{
	if (ps1_sink && ps1_sink->push && pcm && n)
		ps1_sink->push(ps1_sink->ctx, pcm, n, ps1_rate ? ps1_rate : 44100u);
	return n;
}
static void ps1_aud_sample(int16_t l, int16_t r) { int16_t s[2] = {l, r}; ps1_aud_batch(s, 1); }
static void ps1_in_poll(void) {}
static int16_t ps1_in_state(unsigned port, unsigned dev, unsigned idx, unsigned id)
{
	(void)idx;
	if (port == 0 && dev == RETRO_DEVICE_JOYPAD && id == RETRO_DEVICE_ID_JOYPAD_START)
		return (ps1_frame >= 180u && ps1_frame < 188u) ? 1 : 0;
	return 0;
}

bool bb_forwarder_turbo_ps1(const char *path, const bb_fw_turbo_sink *sink)
{
	if (!path || !sink || !sink->push)
		return false;
	if (!video_game_begin())
		return false;

	ps1_sink = sink;
	ps1_rate = 44100u;
	ps1_frame = 0;

	retro_set_environment(ps1_env);
	retro_set_video_refresh(ps1_vid);
	retro_set_audio_sample(ps1_aud_sample);
	retro_set_audio_sample_batch(ps1_aud_batch);
	retro_set_input_poll(ps1_in_poll);
	retro_set_input_state(ps1_in_state);

	ps1_bios_launch_scope(true);
	retro_init();
	struct retro_game_info info = { .path = path };
	bool loaded = retro_load_game(&info);
	if (loaded) {
		struct retro_system_av_info av;
		retro_get_system_av_info(&av);
		if (av.timing.sample_rate >= 8000.0 && av.timing.sample_rate <= 96000.0)
			ps1_rate = (unsigned)(av.timing.sample_rate + 0.5);

		const uint64_t start = svcGetSystemTick();
		const uint64_t limit = (uint64_t)BB_FW_TURBO_WALL_MS * (SYSCLOCK_ARM11 / 1000u);
		while (aptMainLoop() && !aptShouldClose() && ps1_frame < 1800u) {
			if ((ps1_frame & 1u) == 0u) {
				if (svcGetSystemTick() - start >= limit)
					break;
				if (sink->canceled && sink->canceled(sink->ctx))
					break;
				if (sink->enough && sink->enough(sink->ctx))
					break;
			}
			retro_run();
			++ps1_frame;
		}
		retro_unload_game();
	}
	retro_deinit();
	cards_end();
	ps1_bios_launch_scope(false);
	ps1_sink = NULL;
	emu_init(); // Restore normal PS1 callbacks
	video_game_end();
	return loaded;
}
