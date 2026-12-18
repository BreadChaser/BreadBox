/* gteMVMVA_color_nf_arm must leave the GTE registers byte-for-byte as
 * gteMVMVA_generic_nf does, for every colour-matrix MVMVA it is used for, with raw
 * register contents (garbage upper halves included). When a cv=0/1 translation
 * can overflow, the gte_arm.S parts fall back to the C gteMVMVA_generic: that
 * call must see an 8-byte aligned stack (AAPCS). The link wraps it
 * (-Wl,--wrap=gteMVMVA_generic) to count the calls and check the stack.
 * Runs under QEMU (tests/gte_dpcs/run.sh). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "gte.h"
#include "gte_arm.h"

psxRegisters psxRegs;

unsigned fallbacks, misaligned;
__asm__(
	".text\n.arm\n.align 2\n"
	".global __wrap_gteMVMVA_generic\n"
	"__wrap_gteMVMVA_generic:\n"
	"	ldr r2, =fallbacks\n	ldr r3, [r2]\n	add r3, r3, #1\n	str r3, [r2]\n"
	"	tst sp, #7\n"
	"	ldrne r2, =misaligned\n	ldrne r3, [r2]\n	addne r3, r3, #1\n	strne r3, [r2]\n"
	"	b __real_gteMVMVA_generic\n"
	".ltorg\n");

static uint32_t seed = 31337;
static uint32_t random32(void)
{
	seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
	return seed;
}

int main(void)
{
	static const uint32_t edges[] = { 0, 1, 0xffffffff, 0x7fff, 0x8000, 0xffff8000, 0x7fff7fff,
		0x80008000, 0x7fffffff, 0x80000000, 0x00010001, 0xffff0001 };
	unsigned failures = 0, cases = 0;
	psxCP2Regs r, c, a;
	for (int n = 0; n < 400000; n++) {
		for (unsigned i = 0; i < sizeof(r) / 4; i++)
			((uint32_t *)&r)[i] = n < 40000 ? edges[random32() % 12] : random32();
		uint32_t code = 0x4a040012 | (random32() & 0x0009e400);   /* mx=2; sf, v, cv, lm */
		if (((code >> 13) & 3) == 2)
			code ^= 1u << 13;   /* cv=2 stays in C */
		if (n % 8 == 7) {   /* force the overflow fallback: cv=0/1, a translation near +-2^31 */
			code &= ~(1u << 14);
			r.CP2C.r[5 + ((code >> 13) & 1) * 8 + n / 8 % 3] = 0x7f000000 + (random32() & 0x1ffffff);
		}
		c = r; a = r;
		gteMVMVA_generic_nf(&c, code);
		gteMVMVA_color_nf_arm(&a, code);
		cases++;
		if (memcmp(&c, &a, sizeof(c)) && failures++ < 10)
			for (int k = 0; k < 64; k++) {
				uint32_t x = ((uint32_t *)&c)[k], y = ((uint32_t *)&a)[k];
				if (x != y)
					printf("FAIL op %08x: reg %d C %08x fast %08x\n", code, k, x, y);
			}
	}
	printf("%u MVMVA ops, %u failures; %u C fallbacks, %u with a misaligned stack\n",
	       cases, failures, fallbacks, misaligned);
	return failures != 0 || fallbacks < 50000 || misaligned != 0;
}
