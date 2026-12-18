/* Prints channel 3's raw output deltas for fixed scripts. run.sh builds this twice, with the ultrasonic
 * shortcut and with BB_GB_WAVE_EXACT, and ultrasonic.py compares the two. */
#include <cstdio>
#include <vector>
#include "sound/channel3.h"

enum { STEP = 64 * 37 };  // uneven update spans, as the sound unit makes them

static void play(const char *name, unsigned nr3, unsigned nr4, bool cgb)
{
	gambatte::Channel3 wave;
	wave.init(cgb);
	wave.setSo(1);
	static const unsigned char pattern[16] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef,
	                                          0xff, 0xff, 0xfe, 0xed, 0xff, 0xfc, 0xff, 0xfb};  // lopsided: a nonzero average
	for (unsigned i = 0; i < 16; ++i)
		wave.waveRamWrite(i, pattern[i]);
	wave.setNr0(0x80);
	wave.setNr1((nr4 & 0x40) ? 0xf0 : 0x00);  // length 16: stops after 1/16 s, mid-run
	wave.setNr2(0x20);
	wave.setNr3(nr3);
	wave.setNr4(nr4);  // trigger, length counter on when bit 6 is set
	std::vector<gambatte::uint_least32_t> out(64 * 4096 + STEP);
	unsigned long at = 0;
	for (unsigned part = 0; at + STEP <= 64 * 4096; ++part) {
		if (part == 20)
			wave.setNr2(0x40);  // half volume
		if (part == 40)
			wave.setNr2(0x60);  // quarter volume
		if (part == 60)
			wave.setNr2(0x20);
		wave.update(&out[at], 1, STEP);
		at += STEP;
	}
	std::printf("%s", name);
	for (unsigned long i = 0; i < at; ++i)
		std::printf(" %u", static_cast<unsigned>(out[i]));
	std::printf("\n");
}

int main()
{
	play("dmg-period1", 0xff, 0x87, false);
	play("cgb-period1", 0xff, 0x87, true);
	play("cgb-period2", 0xfe, 0x87, true);
	play("cgb-period1-length", 0xff, 0xc7, true);  // length expiry stops the channel mid-run
	play("cgb-period3", 0xfd, 0x87, true);          // audible range: must stay byte-identical
	play("cgb-period600", 0xa8, 0x85, true);
	return 0;
}
