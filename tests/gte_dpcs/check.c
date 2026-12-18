/* The ARMv6 DPCS part (gte_dpcs_arm.S) must leave every GTE register
 * exactly as the C gteDPCS_part_shift does: MAC1-3, FLAG and nothing else.
 * Runs under QEMU (tests/gte_dpcs/run.sh). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "gte.h"

void gteDPCS_part_shift_arm(void *cp2_regs);

psxRegisters psxRegs;

static uint32_t seed = 12345;
static uint32_t random32(void)
{
	seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
	return seed;
}

static unsigned failures;

static void check(const psxCP2Regs *start, const char *what)
{
	psxCP2Regs c, a;
	memcpy(&c, start, sizeof(c));
	memcpy(&a, start, sizeof(a));
	gteDPCS_part_shift(&c);
	gteDPCS_part_shift_arm(&a);
	if (memcmp(&c, &a, sizeof(c)) && failures++ < 10) {
		for (int r = 0; r < 64; r++) {
			uint32_t x = ((const uint32_t *)&c)[r], y = ((const uint32_t *)&a)[r];
			if (x != y)
				printf("FAIL %s: reg %d C %08x ARM %08x (RGB %08x IR0 %08x FC %08x %08x %08x)\n",
				       what, r, x, y, start->CP2D.r[6], start->CP2D.r[8],
				       start->CP2C.r[21], start->CP2C.r[22], start->CP2C.r[23]);
		}
	}
}

int main(void)
{
	static const int32_t fc[] = {
		0, 1, -1, 0x7fff, 0x8000, -0x8000, -0x8001, 0xff0, 0x1000, 0x7ff0,
		0x7fffffff, 0x7ffffff0, (int32_t)0x80000000, (int32_t)0x80000010,
		(int32_t)0x8000000f, 0x12345678, (int32_t)0xfedcba98,
	};
	static const int16_t ir0[] = { 0, 1, -1, 0x1000, 0x7fff, -0x8000, 0x0fff, -0x1000 };
	static const uint8_t color[] = { 0, 1, 0x7f, 0x80, 0xfe, 0xff };
	psxCP2Regs r;
	unsigned cases = 0;

	for (unsigned i = 0; i < sizeof(r) / 4; i++)
		((uint32_t *)&r)[i] = random32();
	/* every edge value in every channel */
	for (unsigned f = 0; f < sizeof(fc) / sizeof(*fc); f++)
		for (unsigned k = 0; k < sizeof(ir0) / sizeof(*ir0); k++)
			for (unsigned c = 0; c < sizeof(color) / sizeof(*color); c++)
				for (int ch = 0; ch < 3; ch++) {
					r.CP2C.r[21 + ch] = fc[f];
					r.CP2C.r[21 + (ch + 1) % 3] = fc[(f + 3) % (sizeof(fc) / sizeof(*fc))];
					r.CP2C.r[21 + (ch + 2) % 3] = fc[(f + 7) % (sizeof(fc) / sizeof(*fc))];
					r.CP2D.r[8] = (uint32_t)random32() << 16 | (uint16_t)ir0[k];
					r.CP2D.r[6] = random32() & ~(0xffu << (ch * 8)) | (uint32_t)color[c] << (ch * 8);
					check(&r, "edge");
					cases++;
				}
	/* random registers, then far colours near the clamp and overflow edges */
	for (int n = 0; n < 300000; n++) {
		for (unsigned i = 0; i < sizeof(r) / 4; i++)
			((uint32_t *)&r)[i] = random32();
		if (n & 1)
			for (int ch = 0; ch < 3; ch++) {
				uint32_t edge = (n >> 1) % 4;
				int32_t base = edge == 0 ? 0x7fff : edge == 1 ? -0x8000 :
					edge == 2 ? INT32_MAX : INT32_MIN;
				r.CP2C.r[21 + ch] = base + (int32_t)(random32() % 8192) - 4096;
			}
		check(&r, "random");
		cases++;
	}
	printf("%u cases, %u failures\n", cases, failures);
	return failures != 0;
}
