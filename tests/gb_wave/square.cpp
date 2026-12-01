/* Prints square channel 1 and 2 raw output deltas for fixed settings. run.sh builds this twice, with the
 * ultrasonic average and with BB_GB_SQUARE_EXACT, and ultrasonic.py compares the two. */
#include <cstdio>
#include <vector>
#include "sound/channel1.h"
#include "sound/channel2.h"

enum { STEP = 64 * 37 };

template<class Channel>
static void play(const char *name, unsigned nr1, unsigned nr3, unsigned nr4)
{
	Channel square;
	square.reset();
	square.setSo(1);
	square.setNr1(nr1);   // duty in bits 6-7
	square.setNr2(0xf0);  // volume 15, no envelope
	square.setNr3(nr3);
	square.setNr4(nr4);   // trigger
	std::vector<gambatte::uint_least32_t> out(64 * 4096 + STEP);
	unsigned long at = 0;
	for (unsigned part = 0; at + STEP <= 64 * 4096; ++part) {
		if (part == 30)
			square.setNr1((nr1 + 0x40) & 0xc0);  // next duty, mid-run
		square.update(&out[at], 1, STEP);
		at += STEP;
	}
	std::printf("%s", name);
	for (unsigned long i = 0; i < at; ++i)
		std::printf(" %u", static_cast<unsigned>(out[i]));
	std::printf("\n");
}

int main()
{
	play<gambatte::Channel2>("square2-period2-duty12", 0x00, 0xff, 0x87);
	play<gambatte::Channel2>("square2-period8-duty75", 0xc0, 0xfc, 0x87);
	play<gambatte::Channel1>("square1-period2-duty50", 0x80, 0xff, 0x87);
	play<gambatte::Channel2>("square2-period16", 0x80, 0xf8, 0x87);   // audible: must stay byte-identical
	play<gambatte::Channel1>("square1-period600", 0x40, 0xa8, 0x85);
	return 0;
}
