/* A wave trigger preserves the last sample until the first fetch. */
#include <cassert>
#include <cstdio>
#include "sound/channel3.h"

static void check_restart(bool cgb, bool stopped)
{
	gambatte::Channel3 wave;
	wave.init(cgb);
	wave.setSo(1);
	wave.waveRamWrite(0, 0x36);
	wave.setNr0(0x80);
	wave.setNr2(0x20);
	wave.setNr3(0xf0);
	wave.setNr4(0x87);

	gambatte::uint_least32_t deltas[64] = {};
	wave.update(deltas, 1, 19);  // First fetch selects the low nibble (6).
	wave.waveRamWrite(0, 0x3a);  // Both models allow the write at the fetch.
	wave.update(deltas + 19, 1, 1);
	assert(deltas[19] == 12);

	if (stopped) {
		wave.setNr0(0);
		assert(!wave.isActive());
		wave.update(deltas + 20, 1, 1);
		wave.setNr0(0x80);
		wave.update(deltas + 21, 1, 1);
	}

	wave.setNr4(0x87);
	gambatte::uint_least32_t restart[64] = {};
	wave.update(restart, 1, 21);
	assert(restart[0] == (stopped ? 12u : 0u));
	for (unsigned i = 1; i < 19; ++i)
		assert(restart[i] == 0);
	assert(restart[19] == 8);  // The first new fetch changes output from 6 to 10.
}

int main()
{
	check_restart(false, false);
	check_restart(false, true);
	check_restart(true, false);
	check_restart(true, true);
	puts("PASS: DMG and CGB wave triggers preserve active and stopped samples");
}
