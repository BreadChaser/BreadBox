/* Every flagless ARMv6 GTE routine the recompiler calls must give the guest
 * the same registers as the C GTE (gte.c). FLAG is dead when the recompiler
 * picks a flagless routine, so it is not compared. GTE data registers are
 * compared as MFC2 reads them (the C code stores 16-bit results into the low
 * halfword only; the ARM routines store whole words).
 * Runs under QEMU (tests/gte_flagless/run.sh). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "gte.h"
#include "gte_arm.h"
#include "gte_divider.h"
#include "new_dynarec/linkage_offsets.h"

/* The ARM projections find the divide table through the recompiler's state
 * block, right after the GTE registers (LO_cop2_to_gte_divider_tab_ptr). */
static union { psxCP2Regs r; uint8_t bytes[4096]; } frame;
static psxCP2Regs *in_frame(const psxCP2Regs *start)
{
	frame.r = *start;
	*(const void **)(frame.bytes + LO_cop2_to_gte_divider_tab_ptr) = gte_divider_tab;
	return &frame.r;
}

psxRegisters psxRegs;

static uint32_t seed = 4242;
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
	r->CP2C.r[31] = 0;
}

static void compare(const char *what, uint32_t op, psxCP2Regs *c, psxCP2Regs *a)
{
	guest_view(c);
	guest_view(a);
	cases++;
	if (!memcmp(c, a, sizeof(*c)) || failures++ >= 12)
		return;
	for (int k = 0; k < 64; k++) {
		uint32_t x = ((uint32_t *)c)[k], y = ((uint32_t *)a)[k];
		if (x != y)
			printf("FAIL %s op %08x: reg %d C %08x ARM %08x\n", what, op, k, x, y);
	}
}

static void fill(psxCP2Regs *r, int n)
{
	for (unsigned i = 0; i < sizeof(*r) / 4; i++)
		((uint32_t *)r)[i] = random32();
	if (n & 1) {   /* small vectors and translations: the projections' fast paths */
		for (int k = 0; k < 6; k++)
			r->CP2D.r[k] = (random32() & 0x0fff0fff) ^ (n & 2 ? 0xf000f000 : 0);
		for (int k = 5; k < 8; k++)
			r->CP2C.r[k] = (int32_t)(random32() >> 12) - 0x40000;
		r->CP2C.r[26] = random32() & 0xffff;   /* H */
	}
	/* registers as a game can set them: through CTC2 and MTC2 */
	for (int k = 0; k < 32; k++) {
		if (k != 31)
			CTC2(r, r->CP2C.r[k], k);
		if (k != 15 && k != 28 && k != 30)
			MTC2(r, r->CP2D.r[k], k);
	}
}

/* The C handler the recompiler would otherwise use for this op (flag table). */
static void c_handler(psxCP2Regs *r, uint32_t op)
{
	gteGetHandler(op)(r, op);
}

static void mac_to_ir(psxCP2Regs *start, int lm)
{
	static const int32_t edges[] = { 0, 1, -1, 0x7fff, 0x8000, -0x8000, -0x8001, 0xffff, 0x10000,
		0x7fffffff, (int32_t)0x80000000, 0x12345, -0x12345 };
	psxCP2Regs c, a;
	memcpy(&a, start, sizeof(a));
	for (int k = 0; k < 3; k++)
		a.CP2D.r[25 + k] = (random32() & 1) ? edges[random32() % 13] : (int32_t)random32() >> (random32() % 24);
	memcpy(&c, &a, sizeof(c));
	/* gte.c's limB for the IR registers, as every C handler applies it */
	for (int k = 0; k < 3; k++) {
		int32_t v = (int32_t)c.CP2D.r[25 + k], lo = lm ? 0 : -0x8000;
		c.CP2D.p[9 + k].sw.l = v > 0x7fff ? 0x7fff : v < lo ? lo : v;
	}
	psxCP2Regs *f = in_frame(&a);
	(lm ? gteMACtoIR_lm1_nf_arm : gteMACtoIR_lm0_nf_arm)(f);
	a = *f;
	compare(lm ? "MACtoIR lm=1" : "MACtoIR lm=0", 0, &c, &a);
}

int main(void)
{
	psxCP2Regs r, c, a;
	for (int n = 0; n < 60000; n++) {
		fill(&r, n);
		mac_to_ir(&r, 0);
		mac_to_ir(&r, 1);

		uint32_t rtps = 0x00180001;   /* RTPS sf=1 lm=0 */
		memcpy(&c, &r, sizeof(c)); memcpy(&a, &r, sizeof(a));
		c_handler(&c, rtps); { psxCP2Regs *f = in_frame(&a); gteRTPS_sf1lm0_nf_arm(f, rtps); a = *f; }
		compare("RTPS", rtps, &c, &a);

		uint32_t rtpt = 0x00280030;
		memcpy(&c, &r, sizeof(c)); memcpy(&a, &r, sizeof(a));
		c_handler(&c, rtpt); { psxCP2Regs *f = in_frame(&a); gteRTPT_sf1lm0_nf_arm(f, rtpt); a = *f; }
		compare("RTPT", rtpt, &c, &a);

		uint32_t nclip = 0x00140006;
		memcpy(&c, &r, sizeof(c)); memcpy(&a, &r, sizeof(a));
		c_handler(&c, nclip); { psxCP2Regs *f = in_frame(&a); gteNCLIP_nf_armv6(f, nclip); a = *f; }
		compare("NCLIP", nclip, &c, &a);
	}
	/* every MAC value around both clamp edges, in all three channels */
	for (int32_t v = -0x30000; v <= 0x30000; v++)
		for (int lm = 0; lm < 2; lm++) {
			psxCP2Regs a2;
			memset(&a2, 0, sizeof(a2));
			a2.CP2D.r[25] = v; a2.CP2D.r[26] = v ^ 0x8000; a2.CP2D.r[27] = -v;
			psxCP2Regs *f = in_frame(&a2);
			(lm ? gteMACtoIR_lm1_nf_arm : gteMACtoIR_lm0_nf_arm)(f);
			for (int k = 0; k < 3; k++) {
				int32_t m = (int32_t)f->CP2D.r[25 + k], lo = lm ? 0 : -0x8000;
				int32_t want = m > 0x7fff ? 0x7fff : m < lo ? lo : m;
				cases++;
				if ((int32_t)f->CP2D.r[9 + k] != want && failures++ < 12)
					printf("FAIL MACtoIR lm=%d MAC %08x IR %08x want %08x\n", lm, m, f->CP2D.r[9 + k], want);
			}
		}
	printf("%u cases, %u failures\n", cases, failures);
	return failures != 0;
}
