// Audio amplifier (Issue #21): boost volume above 100% for quiet games
// across all systems without modifying any pinned function in audio.c, emu.c,
// or gba.c.
//
// libctru's ndspChnSetMix copies raw 32-bit IEEE 754 floats straight into
// channel state and ndspiUpdateChn copies them straight to DSP shared memory
// with no clamping. Channel 0 is dedicated to game audio in audio.c; UI SFX
// and library music live on other channels.
#include "audio_boost.h"

#ifdef __3DS__
#include <3ds.h>
#include "app_config.h"
#endif

static const char *const boost_labels[AUDIO_BOOST_COUNT] = {
	"Off", "+3 dB", "+6 dB", "+9 dB", "+12 dB"
};

// 10^(dB / 20): 0 dB = 1.0, +3 dB = 1.4125, +6 dB = 1.9953, +9 dB = 2.8184, +12 dB = 3.9811
static const float boost_gains_f32[AUDIO_BOOST_COUNT] = {
	1.0f, 1.4125375f, 1.9952623f, 2.8183829f, 3.9810717f
};

int audio_boost_clamp(int level)
{
	if (level < 0 || level >= AUDIO_BOOST_COUNT)
		return AUDIO_BOOST_OFF;
	return level;
}

const char *audio_boost_label(int level)
{
	return boost_labels[audio_boost_clamp(level)];
}

float audio_boost_gain_f32(int level)
{
	return boost_gains_f32[audio_boost_clamp(level)];
}

#ifdef __3DS__
void audio_boost_apply_ndsp(int level)
{
	float g = audio_boost_gain_f32(level);
	float mix[12] = { g, g };
	ndspChnSetMix(0, mix);
}

void audio_boost_sync(void)
{
	audio_boost_apply_ndsp(config_audio_boost());
}
#endif
