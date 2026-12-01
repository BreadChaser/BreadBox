#ifndef BREADBOX_PICADIRECT_UNIFORMS_H
#define BREADBOX_PICADIRECT_UNIFORMS_H

#include <c3d/uniforms.h>
#include <stdint.h>

// Loading shader constants also marks boolean uniforms dirty. Keep the SDK
// fallback for unaligned flag arrays and for any dirty flag in either stage.
static inline bool uniforms_clean(void)
{
	const u32 *flags = (const u32 *)C3D_FVUnifDirty;
	const u32 *integer = (const u32 *)C3D_IVUnifDirty;
	if (((uintptr_t)flags | (uintptr_t)integer) & 3)
		return false;

	_Static_assert(C3D_FVUNIF_COUNT == 96 && C3D_IVUNIF_COUNT == 4,
		"check the shader dirty flag array lengths");
	u32 any = C3D_BoolUnifsDirty[0] | C3D_BoolUnifsDirty[1] | integer[0] | integer[1];
	const u32 *end = flags + 2 * C3D_FVUNIF_COUNT / 4;
	do {
		// Load multiple assigns words in ascending register order.
		register u32 word0 asm("r0"), word1 asm("r4"), word2 asm("r5"), word3 asm("r6");
		register u32 word4 asm("r7"), word5 asm("r8"), word6 asm("ip"), word7 asm("lr");
		__asm__ volatile(
			"ldmia %0!, {%2, %3, %4, %5, %6, %7, %8, %9}\n"
			"orr %2, %2, %3\n"
			"orr %4, %4, %5\n"
			"orr %6, %6, %7\n"
			"orr %8, %8, %9\n"
			"orr %2, %2, %4\n"
			"orr %6, %6, %8\n"
			"orr %2, %2, %6\n"
			"orr %1, %1, %2\n"
			: "+&r"(flags), "+&r"(any), "=&r"(word0), "=&r"(word1), "=&r"(word2),
			  "=&r"(word3), "=&r"(word4), "=&r"(word5), "=&r"(word6), "=&r"(word7)
			:
			: "memory");
	} while (flags != end);
	return !any;
}

#endif
