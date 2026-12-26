/* Compare averaged noise with per-step output, and stagger the long generator against
 * the scalar averaging loop to check every phase at the block boundaries. */
#include <cstdio>
#include <vector>
#include "sound/channel4.h"

enum { STEP = 64 * 37 };

static void play(const char *name, unsigned nr3, unsigned delay = 0)
{
	gambatte::Channel4 noise;
	noise.init(true);
	noise.reset();  // power-on state, as the sound unit does
	noise.setSo(1);
	noise.setNr2(0xf0);  // volume 15, no envelope
	noise.setNr3(nr3);
	std::vector<gambatte::uint_least32_t> out(64 * 4096 + STEP);
	// Stagger the first edge relative to the 32-cycle averaging boundaries.
	if (delay)
		noise.update(out.data(), 1, delay);
	noise.setNr4(0x80);
	unsigned long at = delay;
	while (at + STEP <= 64 * 4096) {
		noise.update(&out[at], 1, STEP);
		at += STEP;
	}
	std::printf("%s", name);
	for (unsigned long i = 0; i < at; ++i)
		std::printf(" %u", static_cast<unsigned>(out[i]));
	std::printf("\n");
}

int main(int argc, char **)
{
	if (argc > 1) {
		for (unsigned delay = 0; delay < 8; ++delay) {
			play("long4", 0x00, delay);
			play("long8", 0x01, delay);
			play("long8-shift", 0x10, delay);
		}
		return 0;
	}
	play("noise-period4", 0x00);
	play("noise-period8", 0x01);
	play("noise-period8-short", 0x09);  // 7-bit generator
	play("noise-period16", 0x02);       // audible clock: must stay byte-identical
	return 0;
}
