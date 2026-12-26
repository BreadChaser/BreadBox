#ifndef PICA_PACKET_BOUNDS_H
#define PICA_PACKET_BOUNDS_H
#include <stdint.h>

/* Align bit 10 with each halfword's sign bit. Compare before adding
 * the common drawing offset so neither coordinate can wrap. */
static inline uint32_t packet_xy(uint32_t xy)
{
	return (xy & 0x07ff07ffu) << 5;
}

#define PACKET_EXTREMA(op, lo, hi, x) do { \
	uint32_t tmp; \
	__asm__(op " %2, %3, %0\n\t" \
		"sel %0, %0, %3\n\t" \
		op " %2, %3, %1\n\t" \
		"sel %1, %3, %1" \
		: "+&r"(lo), "+&r"(hi), "=&r"(tmp) : "r"(x) : "cc"); \
} while (0)

typedef struct { uint32_t lo, hi, uvlo, uvhi; } packet_box;

static inline packet_box packet_bounds(const uint32_t *p, int n, int stride, int textured)
{
	uint32_t lo = packet_xy(*p), hi = lo;
	uint32_t a = textured ? p[1] : 0, b = a;
	while (--n) {
		p += stride;
		uint32_t xy = packet_xy(*p);
#ifdef __arm__
		PACKET_EXTREMA("ssub16", lo, hi, xy);
		if (textured)
			PACKET_EXTREMA("usub8", a, b, p[1]);
#else
		for (int i = 0; i < 32; i += 16) {
			uint32_t m = 65535u << i;
			if ((int16_t)(xy >> i) < (int16_t)(lo >> i)) lo = (lo & ~m) | (xy & m);
			if ((int16_t)(xy >> i) > (int16_t)(hi >> i)) hi = (hi & ~m) | (xy & m);
		}
		if (textured) for (int i = 0; i < 16; i += 8) {
			uint32_t m = 255u << i;
			if ((p[1] & m) < (a & m)) a = (a & ~m) | (p[1] & m);
			if ((p[1] & m) > (b & m)) b = (b & ~m) | (p[1] & m);
		}
#endif
	}
	return (packet_box){ lo, hi, a, b };
}
#undef PACKET_EXTREMA
#endif
