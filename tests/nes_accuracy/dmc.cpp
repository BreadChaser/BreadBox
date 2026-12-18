/* Verify the running PAL DMC's DMA intervals in CPU cycles. GPL-2.0-or-later. */
#include <cstdio>
#include "Nes_Apu.h"

static int sample(void *, nes_addr_t)
{
	return 0x55;
}

int main()
{
	const int expected[] = {398, 354, 316, 298, 276, 236, 210, 198,
	                        176, 148, 132, 118, 98, 78, 66, 50};
	for (unsigned rate = 0; rate < sizeof(expected) / sizeof(expected[0]); rate++) {
		Nes_Apu apu;
		apu.reset(true);
		apu.dmc_reader(sample);
		apu.write_register(0, 0x4010, rate);
		apu.write_register(0, 0x4013, 1);
		apu.write_register(0, 0x4015, 0x10);
		nes_time_t first = apu.next_dmc_read_time();
		if (first == Nes_Apu::no_irq)
			return 1;
		apu.run_until(first + 1);
		nes_time_t interval = apu.next_dmc_read_time() - first;
		if (interval != 8 * expected[rate]) {
			std::fprintf(stderr, "PAL DMC rate %u: DMA interval %ld, expected %d cycles\n",
			             rate, interval, 8 * expected[rate]);
			return 1;
		}
	}
	std::puts("PAL DMC DMA intervals match all 16 hardware periods");
}
