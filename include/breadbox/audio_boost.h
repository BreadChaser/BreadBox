// Audio amplifier / volume boost helper (platform/3ds/audio_boost.c)
#pragma once

enum {
	AUDIO_BOOST_OFF = 0,
	AUDIO_BOOST_3DB = 1,
	AUDIO_BOOST_6DB = 2,
	AUDIO_BOOST_9DB = 3,
	AUDIO_BOOST_12DB = 4,
	AUDIO_BOOST_COUNT = 5
};

int audio_boost_clamp(int level);
const char *audio_boost_label(int level);
float audio_boost_gain_f32(int level);

#ifdef __3DS__
// Apply channel 0 gain in NDSP (leaves UI SFX / library music untouched).
void audio_boost_apply_ndsp(int level);
// Read config_audio_boost() and apply it to NDSP channel 0.
void audio_boost_sync(void);
#else
// Host builds have no NDSP: both are no-ops.
static inline void audio_boost_apply_ndsp(int level) { (void)level; }
static inline void audio_boost_sync(void) {}
#endif
