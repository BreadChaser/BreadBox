/* gteDPCT_sf1lm0_nf_arm and gteAVSZ4_nf_arm (gte_colour_arm.S) must leave the
 * GTE registers byte-for-byte as the C flagless versions (reached through
 * gte_colour_c_nf in gte_nf.o), and the registers each op defines as an
 * independent reference written from the GTE definition (44-bit MAC, no FLAG).
 * Random raw register contents, then structured sweeps over the saturation and
 * wrap edges of IR0, the far colours, every colour byte, SZ and ZSF4.
 * Runs under QEMU (tests/gte_dpcs/run.sh). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "gte.h"
#include "gte_arm.h"

psxRegisters psxRegs;
extern void *const gte_colour_c_nf[];
typedef void op(psxCP2Regs *, u32);

#define DPCT 0x4a08002a   /* sf=1 lm=0 */
#define AVSZ4 0x4b68002e

static uint32_t seed = 4242;
static uint32_t rnd(void)
{
	seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
	return seed;
}

static int64_t sext44(int64_t v) { return (int64_t)((uint64_t)v << 20) >> 20; }
static int32_t clamp(int64_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : (int32_t)v; }

static void ref_dpct(uint32_t *d, uint32_t *c)
{
	int32_t ir0 = (int16_t)d[8], mac[3] = { 0, 0, 0 };
	for (int i = 0; i < 3; i++) {
		uint32_t rgb = d[20 + i], out = d[6] & 0xff000000u;
		for (int k = 0; k < 3; k++) {
			int64_t in = (int64_t)((rgb >> 8 * k) & 255) << 16;
			int32_t ir = clamp((int32_t)(sext44(((int64_t)(int32_t)c[21 + k] << 12) - in) >> 12), -32768, 32767);
			mac[k] = (int32_t)(sext44((int64_t)ir0 * ir + in) >> 12);
			out |= (uint32_t)clamp(mac[k] >> 4, 0, 255) << 8 * k;
		}
		d[20 + i] = out;
	}
	for (int k = 0; k < 3; k++) {
		d[25 + k] = mac[k];
		d[9 + k] = (d[9 + k] & 0xffff0000u) | (uint16_t)clamp(mac[k], -32768, 32767);
	}
	c[31] = 0;
}

static void ref_avsz4(uint32_t *d, uint32_t *c)
{
	int64_t sum = (int64_t)(d[16] & 0xffff) + (d[17] & 0xffff) + (d[18] & 0xffff) + (d[19] & 0xffff);
	int64_t mac = (int64_t)(int16_t)c[30] * sum;
	d[24] = (uint32_t)mac;
	d[7] = (d[7] & 0xffff0000u) | (uint16_t)clamp((int32_t)(mac >> 12), 0, 0xffff);
	c[31] = 0;
}

/* registers the reference defines: DPCT RGB0-2, MAC1-3, IR1-3 low halves; AVSZ4 OTZ low half, MAC0; FLAG */
static int defined(int avsz, int k, uint32_t *mask)
{
	*mask = 0xffffffffu;
	if (k == 63) return 1;
	if (avsz) { if (k == 7) *mask = 0xffff; return k == 7 || k == 24; }
	if (k >= 9 && k <= 11) *mask = 0xffff;
	return (k >= 9 && k <= 11) || (k >= 20 && k <= 22) || (k >= 25 && k <= 27);
}

static unsigned long cases, failures;

static void check(int avsz, const psxCP2Regs *r, uint32_t code)
{
	const char *name = avsz ? "AVSZ4" : "DPCT sf=1 lm=0";
	psxCP2Regs c = *r, a = *r, f = *r;
	((op *)gte_colour_c_nf[avsz])(&c, code);
	(avsz ? gteAVSZ4_nf_arm : gteDPCT_sf1lm0_nf_arm)(&a, code);
	(avsz ? ref_avsz4 : ref_dpct)(f.CP2D.r, f.CP2C.r);
	cases++;
	for (int k = 0; k < 64; k++) {
		uint32_t x = ((uint32_t *)&a)[k], y = ((uint32_t *)&c)[k], z = ((uint32_t *)&f)[k], mask;
		int bad_c = x != y, bad_ref = defined(avsz, k, &mask) && ((x ^ z) & mask);
		if ((bad_c || bad_ref) && failures++ < 12)
			printf("FAIL %s: reg %d ARM %08x C %08x reference %08x\n", name, k, x, y, z);
	}
}

static void randomise(psxCP2Regs *r)
{
	for (unsigned i = 0; i < sizeof(*r) / 4; i++)
		((uint32_t *)r)[i] = rnd();
}

int main(void)
{
	static const uint32_t edges[] = { 0, 1, 0xffffffff, 0x7fff, 0x8000, 0xffff8000, 0x7fff7fff, 0x80008000,
		0x7fffffff, 0x80000000, 0x00ff00ff, 0xffffff00, 0x1000, 0xffff, 0x10000 };
	static const int32_t far[] = { 0, 1, -1, 4095, 4096, -4096, 4080, -4080, 0x7fff, -0x8000, 0x8000, 0xffff,
		0x10000, 0x1fffff, -0x200000, 0x7ffff000, (int32_t)0x80000fff, 0x7fffffff, (int32_t)0x80000000 };
	static const int32_t ir0s[] = { 0, 1, -1, 0x1000, -0x1000, 0x7fff, -0x8000, 0x0fff, 0x2000 };
	static const uint8_t bytes[] = { 0, 1, 15, 16, 127, 128, 254, 255 };
	static const uint32_t szs[] = { 0, 1, 0x7fff, 0x8000, 0xffff, 0x1234 };
	static const int32_t zsfs[] = { 0, 1, -1, 0x1000, 0x7fff, -0x8000, 0x555, 0x0aab, -0x1000 };
	psxCP2Regs r;
	/* raw random and edge words in every register */
	for (int avsz = 0; avsz < 2; avsz++)
		for (int n = 0; n < 400000; n++) {
			for (unsigned i = 0; i < sizeof(r) / 4; i++)
				((uint32_t *)&r)[i] = n % 3 == 0 ? edges[rnd() % 15] : rnd();
			if (n % 5 == 1)   /* far colours near the clamp and wrap edges */
				for (int k = 0; k < 3; k++)
					r.CP2C.r[21 + k] = (n & 2 ? 0x7fff : 0x80000000u) + (rnd() % 8192) - 4096;
			check(avsz, &r, avsz ? AVSZ4 : DPCT);
		}
	/* DPCT: IR0 x far colour per channel x colour bytes, garbage in IR upper halves and the code byte */
	for (unsigned a = 0; a < sizeof(ir0s) / 4; a++)
		for (unsigned f1 = 0; f1 < sizeof(far) / 4; f1++)
			for (unsigned f2 = 0; f2 < sizeof(far) / 4; f2 += 3)
				for (unsigned f3 = 0; f3 < sizeof(far) / 4; f3 += 5)
					for (int rep = 0; rep < 12; rep++) {
						randomise(&r);
						r.CP2D.r[8] = (rnd() & 0xffff0000u) | (uint16_t)ir0s[a];
						r.CP2C.r[21] = far[f1]; r.CP2C.r[22] = far[f2]; r.CP2C.r[23] = far[f3];
						for (int i = 0; i < 3; i++)
							r.CP2D.r[20 + i] = (rnd() & 0xff000000u) | bytes[rnd() % 8] |
							                   bytes[rnd() % 8] << 8 | bytes[rnd() % 8] << 16;
						check(0, &r, DPCT);
					}
	/* DPCT: IR0 across its range x every colour byte x every far-colour edge */
	for (int ir0 = -32768; ir0 <= 32767; ir0 += 257)
		for (uint32_t b = 0; b < 256; b++)
			for (unsigned f = 0; f < sizeof(far) / 4; f++) {
				randomise(&r);
				r.CP2D.r[8] = (uint16_t)ir0;
				r.CP2C.r[21] = r.CP2C.r[22] = r.CP2C.r[23] = far[f];
				for (int i = 0; i < 3; i++)
					r.CP2D.r[20 + i] = (rnd() & 0xff000000u) | b * 0x010101u;
				check(0, &r, DPCT);
			}
	/* DPCT: the other opcode bits (mx, v, cv, unused) do not matter */
	for (int n = 0; n < 20000; n++) {
		randomise(&r);
		check(0, &r, DPCT | (rnd() & 0x017ff000) | (rnd() & 0x3c0));
	}
	/* AVSZ4: every SZ0-3 combination of the edges (with and without upper-half garbage) x ZSF4 edges */
	for (unsigned i = 0; i < 6 * 6 * 6 * 6; i++)
		for (unsigned z = 0; z < sizeof(zsfs) / 4; z++)
			for (int rep = 0; rep < 4; rep++) {
				randomise(&r);
				for (int k = 0; k < 4; k++) {
					unsigned e = i;
					for (int s = 0; s < k; s++) e /= 6;
					r.CP2D.r[16 + k] = (rep & 1 ? rnd() & 0xffff0000u : 0) | szs[e % 6];
				}
				r.CP2C.r[30] = (rnd() & 0xffff0000u) | (uint16_t)zsfs[z];
				check(1, &r, AVSZ4 | (rnd() & 0x00180400));
			}
	printf("%lu DPCT/AVSZ4 ops against C and the reference, %lu failures\n", cases, failures);
	return failures != 0;
}
