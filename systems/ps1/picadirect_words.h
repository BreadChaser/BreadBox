#ifndef BREADBOX_PICADIRECT_WORDS_H
#define BREADBOX_PICADIRECT_WORDS_H

#include <3ds/gpu/gpu.h>

// The direct draw supplies short blocks wholly inside the 10-bit register
// space. Emit the same explicit full-mask write for every register.
// Only the destination and source ranges belong to this operation.
static __attribute__((noinline, target("arm"))) u32 *put_words(
	u32 *p, u32 reg, const u32 *v, unsigned n)
{
	register u32 *dst asm("r0") = p;
	register u32 first asm("r1") = reg;
	register const u32 *src asm("r2") = v;
	register unsigned count asm("r3") = n;

	__asm__(
		"orr r4, r1, #0xf0000\n"
		"subs ip, r3, #1\n"
		"ble 2f\n"
		"1:\n"
		"ldr r1, [r2], #4\n"
		"ldr r3, [r2], #4\n"
		"add lr, r4, #1\n"
		"stmia r0!, {r1, r4}\n"
		"stmia r0!, {r3, lr}\n"
		"add r4, r4, #2\n"
		"subs ip, ip, #2\n"
		"bgt 1b\n"
		"2:\n"
		"ldreq r1, [r2]\n"
		"stmeqia r0!, {r1, r4}\n"
		: "+r"(dst), "+r"(first), "+r"(src), "+r"(count), "=m"(*(u32 (*)[2 * (n ? n : 1)])p)
		: "m"(*(const u32 (*)[n ? n : 1])v)
		: "r4", "ip", "lr", "cc");
	return dst;
}

#endif
