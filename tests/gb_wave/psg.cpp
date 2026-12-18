/* Register sequences through the whole sound unit (all four channels, NR50/NR51, the packed stereo sum),
 * printed as per-cycle left and right levels. run.sh builds this with and without the ultrasonic shortcuts
 * and psg.py compares the two. The sequences reproduce review findings on sys/gb-ultrasonic-wave:
 * short blocks after long ones (level clamp), the wave's hold before its first fetch, a carried remainder
 * across a routing change, partial wave blocks, and a power cycle. */
#include <cstdio>
#include <cstring>
#include <vector>
#include "sound.h"

namespace {

struct Run {
	gambatte::PSG psg;
	std::vector<gambatte::uint_least32_t> buf;
	unsigned long cc;  // CPU clock (two per sound cycle at normal speed)

	explicit Run(bool cgb) : buf(1 << 20), cc(0) {
		psg.init(cgb);
		psg.reset(0, false);
		psg.setEnabled(true);
		psg.setBuffer(&buf[0], buf.size());
	}
	void step(unsigned long cycles) { cc += 2 * cycles; psg.generateSamples(cc, false); }
	void write(unsigned reg, unsigned value) {
		psg.generateSamples(cc, false);
		switch (reg) {
		case 0x10: psg.setNr10(value); break; case 0x11: psg.setNr11(value); break;
		case 0x12: psg.setNr12(value); break; case 0x13: psg.setNr13(value); break;
		case 0x14: psg.setNr14(value); break; case 0x16: psg.setNr21(value); break;
		case 0x17: psg.setNr22(value); break; case 0x18: psg.setNr23(value); break;
		case 0x19: psg.setNr24(value); break; case 0x1a: psg.setNr30(value); break;
		case 0x1b: psg.setNr31(value); break; case 0x1c: psg.setNr32(value); break;
		case 0x1d: psg.setNr33(value); break; case 0x1e: psg.setNr34(value); break;
		case 0x20: psg.setNr41(value); break; case 0x21: psg.setNr42(value); break;
		case 0x22: psg.setNr43(value); break; case 0x23: psg.setNr44(value); break;
		case 0x24: psg.setSoVolume(value); break; case 0x25: psg.mapSo(value); break;
		default: psg.waveRamWrite(reg & 0xf, value); break;  // 0x30-0x3f
		}
	}
	void wave(unsigned char const (&ram)[16]) { for (unsigned i = 0; i < 16; ++i) write(0x30 + i, ram[i]); }
	void print(char const *name) {
		std::size_t const n = psg.fillBuffer();
		std::printf("%s", name);
		for (std::size_t i = 0; i < n; ++i) {
			gambatte::uint_least32_t const w = buf[i];
			std::printf(" %d,%d", int(short(w & 0xffff)), int(short(w >> 16)));
		}
		std::printf("\n");
	}
};

unsigned char const high_wave[16] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
                                     0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xef};

}

int main()
{
	{   // Review 1: channel 3 at period 2, a 1-cycle update right after a 64-cycle one.
		Run r(true);
		r.write(0x24, 0x77); r.write(0x25, 0x44); r.wave(high_wave);
		r.write(0x1a, 0x80); r.write(0x1c, 0x20); r.write(0x1d, 0xfe); r.write(0x1e, 0x87);
		for (int i = 0; i < 200; ++i) { r.step(64); r.step(1); r.step(63); }
		r.print("clamp-wave-p2");
	}
	{   // Review 1: noise at period 4 with channels 2 and 3 held high, updates ending at block edge - 1.
		Run r(true);
		unsigned char const full[16] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
		                                0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
		r.write(0x24, 0x77); r.write(0x25, 0xff); r.wave(full);
		r.write(0x17, 0xf0); r.write(0x16, 0xc0); r.write(0x18, 0x00); r.write(0x19, 0x80);
		r.write(0x1a, 0x80); r.write(0x1c, 0x20); r.write(0x1d, 0x00); r.write(0x1e, 0x80);
		r.write(0x21, 0xf0); r.write(0x22, 0x00); r.write(0x23, 0x80);
		for (int i = 0; i < 300; ++i) { r.step(31); r.step(1); r.step(32); }
		r.print("clamp-noise-p4-mixed");
	}
	{   // Review 1: channel 1 at 131 kHz, 75% duty, uneven 257-cycle updates, with channels 2 and 3 high.
		Run r(true);
		unsigned char const full[16] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
		                                0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
		r.write(0x24, 0x77); r.write(0x25, 0xff); r.wave(full);
		r.write(0x17, 0xf0); r.write(0x16, 0xc0); r.write(0x18, 0x00); r.write(0x19, 0x80);
		r.write(0x1a, 0x80); r.write(0x1c, 0x20); r.write(0x1d, 0x00); r.write(0x1e, 0x80);
		r.write(0x11, 0xc0); r.write(0x12, 0xf0); r.write(0x13, 0xff); r.write(0x14, 0x87);
		for (int i = 0; i < 100; ++i) r.step(257);
		r.print("clamp-square-p2-mixed");
	}
	{   // Review 2: trigger at period 2000, then switch to period 1 without trigger: the old countdown holds.
		Run r(true);
		unsigned char ram[16]; std::memset(ram, 0xff, sizeof ram); ram[0] = 0x00;
		r.write(0x24, 0x77); r.write(0x25, 0x44); r.wave(ram);
		r.write(0x1a, 0x80); r.write(0x1c, 0x20); r.write(0x1d, 0x30); r.write(0x1e, 0x80);
		r.step(10);
		r.write(0x1d, 0xff); r.write(0x1e, 0x07);
		for (int i = 0; i < 100; ++i) r.step(37);
		r.write(0x1e, 0x87);  // and a trigger at period 1: the old sample holds for period + 3
		for (int i = 0; i < 100; ++i) r.step(37);
		r.print("hold-wave-switch");
	}
	{   // Review 3: a remainder made on the left must not appear on the right after NR51 changes.
		Run r(true);
		r.write(0x24, 0x77); r.write(0x25, 0x40); r.wave(high_wave);
		r.write(0x1a, 0x80); r.write(0x1c, 0x20); r.write(0x1d, 0xfe); r.write(0x1e, 0x87);
		for (int i = 0; i < 100; ++i) {
			r.write(0x25, i & 1 ? 0x04 : 0x40);
			r.step(64); r.step(1); r.step(63);
		}
		r.print("route-wave-p2");
	}
	{   // Review 4: period 1 wave with a small average, 4-cycle updates.
		Run r(true);
		unsigned char ram[16]; std::memset(ram, 0x00, sizeof ram); ram[0] = 0x70;
		r.write(0x24, 0x77); r.write(0x25, 0x44); r.wave(ram);
		r.write(0x1a, 0x80); r.write(0x1c, 0x20); r.write(0x1d, 0xff); r.write(0x1e, 0x87);
		for (int i = 0; i < 4000; ++i) r.step(4);
		r.print("partial-wave-p1");
	}
	{   // Review 3: a power cycle (reset) in the middle of an ultrasonic square.
		Run r(true);
		r.write(0x24, 0x77); r.write(0x25, 0xff);
		r.write(0x11, 0x40); r.write(0x12, 0xf0); r.write(0x13, 0xff); r.write(0x14, 0x87);
		for (int i = 0; i < 50; ++i) r.step(33);
		r.psg.generateSamples(r.cc, false);
		r.psg.reset(r.cc, false);
		r.write(0x12, 0xa0); r.write(0x13, 0xfe); r.write(0x14, 0x87);
		for (int i = 0; i < 50; ++i) r.step(31);
		r.print("reset-square");
	}
	return 0;
}
