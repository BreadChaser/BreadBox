/* A whole flagless DPCS (sf=1) as the recompiler emits it: the ARMv6 part,
 * MACtoIR when the guest reads IR, then MACtoRGB, against the C GTE's
 * flagless handler, compared as the guest reads the registers (MFC2).
 * Includes the reviewer's case (lm=1, IR0=0x2000, RFC=0x7fff, R=0: IR1 must
 * be 0x7fff, not the 0xfffe the ARMv6 lm=1 clamp used to keep).
 * Runs under QEMU (tests/gte_dpcs/run.sh). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "gte.h"
#include "gte_arm.h"

psxRegisters psxRegs;

static uint32_t seed = 991;
static uint32_t random32(void)
{
	seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
	return seed;
}

static unsigned failures, cases;

static void guest_view(psxCP2Regs *r)
{
	for (int k = 0; k < 32; k++)
		MFC2(r, k);
	r->CP2C.r[31] = 0;   /* FLAG is dead when the recompiler drops it */
}

static void check(const psxCP2Regs *start, int lm, const char *what)
{
	uint32_t op = 0x4a080010 | (lm ? 0x400 : 0);
	psxCP2Regs c = *start, a = *start;
	gteGetHandler_nf(op)(&c, op);
	gteDPCS_part_shift_arm(&a);
	(lm ? gteMACtoIR_lm1_nf_arm : gteMACtoIR_lm0_nf_arm)(&a);
	gteMACtoRGB_nf(&a);
	guest_view(&c);
	guest_view(&a);
	cases++;
	if (memcmp(&c, &a, sizeof(c)) && failures++ < 10)
		for (int k = 0; k < 64; k++) {
			uint32_t x = ((uint32_t *)&c)[k], y = ((uint32_t *)&a)[k];
			if (x != y)
				printf("FAIL %s lm=%d: reg %d C %08x ARM %08x\n", what, lm, k, x, y);
		}
}

int main(void)
{
	psxCP2Regs r;
	memset(&r, 0, sizeof(r));
	r.CP2D.r[8] = 0x2000;      /* IR0 */
	r.CP2C.r[21] = 0x7fff;     /* RFC, R = 0 */
	check(&r, 1, "reviewer case");
	check(&r, 0, "reviewer case");
	for (int n = 0; n < 200000; n++) {
		for (unsigned i = 0; i < sizeof(r) / 4; i++)
			((uint32_t *)&r)[i] = random32();
		for (int k = 0; k < 32; k++) {   /* as a game can set them */
			if (k != 31)
				CTC2(&r, r.CP2C.r[k], k);
			if (k != 15 && k != 28 && k != 30)
				MTC2(&r, r.CP2D.r[k], k);
		}
		if (n & 1)
			for (int ch = 0; ch < 3; ch++)
				r.CP2C.r[21 + ch] = (int32_t)(random32() & 0xffff) - (n & 2 ? 0 : 0x8000);
		check(&r, n & 4 ? 1 : 0, "random");
	}
	printf("%u DPCS sequences, %u failures\n", cases, failures);
	return failures != 0;
}
