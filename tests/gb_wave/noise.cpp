/* Prints channel 4's raw output deltas for fixed noise settings. run.sh builds this twice, with the
 * block-averaged fast noise and with BB_GB_NOISE_EXACT, and ultrasonic.py compares the two. */
#include <cstdio>
#include <vector>
#include "sound/channel4.h"

enum { STEP = 64 * 37 };

static void play(const char *name, unsigned nr3)
{
	gambatte::Channel4 noise;
	noise.init(true);
	noise.reset();  // power-on state, as the sound unit does
	noise.setSo(1);
	noise.setNr2(0xf0);  // volume 15, no envelope
	noise.setNr3(nr3);
	noise.setNr4(0x80);  // trigger
	std::vector<gambatte::uint_least32_t> out(64 * 4096 + STEP);
	unsigned long at = 0;
	while (at + STEP <= 64 * 4096) {
		noise.update(&out[at], 1, STEP);
		at += STEP;
	}
	std::printf("%s", name);
	for (unsigned long i = 0; i < at; ++i)
		std::printf(" %u", static_cast<unsigned>(out[i]));
	std::printf("\n");
}

int main()
{
	play("noise-period4", 0x00);
	play("noise-period8", 0x01);
	play("noise-period8-short", 0x09);  // 7-bit generator
	play("noise-period16", 0x02);       // audible clock: must stay byte-identical
	return 0;
}
