#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "audio_boost.h"

static void test_levels_and_labels(void)
{
	assert(audio_boost_clamp(-5) == AUDIO_BOOST_OFF);
	assert(audio_boost_clamp(0) == AUDIO_BOOST_OFF);
	assert(audio_boost_clamp(1) == AUDIO_BOOST_3DB);
	assert(audio_boost_clamp(2) == AUDIO_BOOST_6DB);
	assert(audio_boost_clamp(3) == AUDIO_BOOST_9DB);
	assert(audio_boost_clamp(4) == AUDIO_BOOST_12DB);
	assert(audio_boost_clamp(5) == AUDIO_BOOST_OFF);
	assert(audio_boost_clamp(99) == AUDIO_BOOST_OFF);

	assert(!strcmp(audio_boost_label(0), "Off"));
	assert(!strcmp(audio_boost_label(1), "+3 dB"));
	assert(!strcmp(audio_boost_label(2), "+6 dB"));
	assert(!strcmp(audio_boost_label(3), "+9 dB"));
	assert(!strcmp(audio_boost_label(4), "+12 dB"));
	assert(!strcmp(audio_boost_label(-1), "Off"));
	assert(!strcmp(audio_boost_label(9), "Off"));
}

static void test_gains(void)
{
	assert(fabsf(audio_boost_gain_f32(0) - 1.0f) < 0.001f);
	assert(fabsf(audio_boost_gain_f32(1) - 1.4125375f) < 0.001f);
	assert(fabsf(audio_boost_gain_f32(2) - 1.9952623f) < 0.001f);
	assert(fabsf(audio_boost_gain_f32(3) - 2.8183829f) < 0.001f);
	assert(fabsf(audio_boost_gain_f32(4) - 3.9810717f) < 0.001f);
	assert(fabsf(audio_boost_gain_f32(42) - 1.0f) < 0.001f);
	audio_boost_apply_ndsp(AUDIO_BOOST_6DB);
}

int main(void)
{
	test_levels_and_labels();
	test_gains();
	printf("audio_boost: PASS\n");
	return 0;
}
