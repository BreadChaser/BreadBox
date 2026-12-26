/* How the app divides the memory the system granted into its heap, its linear heap and the
 * reserve for the PlayStation core's fixed mappings. Pure arithmetic (host tested): the 3DS
 * start-up code (platform/3ds/bb_memory_mode.c) reads the process's commit limit and calls it.
 * GPL-2.0-or-later. */
#ifndef BB_HEAP_SPLIT_H
#define BB_HEAP_SPLIT_H
#include <stdint.h>

#define BB_SPLIT_MIB (1024u * 1024u)
/* The application region an Old 3DS gets in its normal mode (APPMEMTYPE 0). */
#define BB_SPLIT_STANDARD_LIMIT (64u * BB_SPLIT_MIB)
/* Reserve for guest RAM 0x210000 + scratch 0x10000 + BIOS 0x80000 + LUTs 0x800000 (10.625 MiB) mapped outside the heaps.
 * An 8 MiB reserve made the LUT mapping fall back to calloc, taking 8 MiB from the save-state heap. */
#define BB_SPLIT_RESERVE (12u * BB_SPLIT_MIB)
/* Linear heap: floor (GPU atlas/staging/UI take ~13.5 MiB before the core starts, ~3 MiB core VRAM/vout, ~1.4 MiB
 * thumbnails), the standard Old 3DS cap, and the 32 MiB ceiling shared by Old 3DS extended modes and New 3DS. */
#define BB_SPLIT_LINEAR_MIN (19u * BB_SPLIT_MIB)
#define BB_SPLIT_LINEAR_MAX (24u * BB_SPLIT_MIB)
#define BB_SPLIT_LINEAR_MAX_EXTENDED (32u * BB_SPLIT_MIB)
#define BB_SPLIT_HEAP_MIN (8u * BB_SPLIT_MIB)
#define BB_SPLIT_HEAP_MAX (64u * BB_SPLIT_MIB)

typedef struct { uint32_t heap, linear; } bb_heap_split_t;

/* Any grant above this is a New 3DS layout (124 MiB or 178 MiB): it uses the 32 MiB linear ceiling while keeping the
 * 12 MiB reserve intact. The Old 3DS modes give 64, 72, 80 or 96 MiB. A New 3DS asked for an Old-sized grant (the
 * Old-mode test package) counts as Old. */
#define BB_SPLIT_OLD_LAYOUT_MAX (100u * BB_SPLIT_MIB)

/* The memory beyond the normal 64 MiB that an Old-sized layout was granted (an extended memory mode): 0 in the normal
 * Old mode, in any mode that gives less, and on a New 3DS. commit_limit: the process's commit limit (its application region). */
static inline uint32_t bb_split_surplus(uint32_t commit_limit)
{
	return commit_limit > BB_SPLIT_STANDARD_LIMIT && commit_limit <= BB_SPLIT_OLD_LAYOUT_MAX ? commit_limit - BB_SPLIT_STANDARD_LIMIT : 0;
}

/* remaining: commit limit minus what is already committed (code, data, stacks), page aligned.
 * Old 3DS standard keeps the original 24 MiB linear cap (giving 19 MiB on 64 MiB). New 3DS raises the linear cap to
 * 32 MiB (leaving ~60-62 MiB C heap and the full 12 MiB reserve intact). In an Old 3DS extended mode the memory beyond
 * the normal 64 MiB is shared out on top of the standard split: two thirds to the linear heap (images, covers, boxes,
 * the page turn and the Room live there; the PlayStation 4 MiB block too), the rest to the heap, the linear heap capped
 * at 32 MiB (citro3d flushes the whole linear heap in menu frames, so it is not grown without limit). If the two pools
 * and the reserve cannot all fit, fall back to the standard split. */
static inline bb_heap_split_t bb_heap_split(uint32_t remaining, uint32_t commit_limit)
{
	uint32_t surplus = bb_split_surplus(commit_limit);
	if (remaining < BB_SPLIT_LINEAR_MIN + BB_SPLIT_HEAP_MIN + BB_SPLIT_RESERVE)
		surplus = 0;
	uint32_t base = remaining - surplus;
	uint32_t linear_max = commit_limit > BB_SPLIT_OLD_LAYOUT_MAX ? BB_SPLIT_LINEAR_MAX_EXTENDED : BB_SPLIT_LINEAR_MAX;
	uint32_t linear = base / 3;
	if (linear > linear_max) linear = linear_max;
	if (linear < BB_SPLIT_LINEAR_MIN) linear = BB_SPLIT_LINEAR_MIN;
	if (linear > remaining) linear = remaining;
	uint32_t need = linear + BB_SPLIT_HEAP_MIN + BB_SPLIT_RESERVE;
	uint32_t heap = base > need ? base - linear - BB_SPLIT_RESERVE : BB_SPLIT_HEAP_MIN;
	if (surplus) {
		/* Charge both pool floors and the reserve before sharing the extra memory. */
		if (base < need) surplus = remaining - need;
		uint32_t more = (surplus / 3 * 2) & ~0xFFFu;
		if (linear + more > BB_SPLIT_LINEAR_MAX_EXTENDED)
			more = BB_SPLIT_LINEAR_MAX_EXTENDED > linear ? BB_SPLIT_LINEAR_MAX_EXTENDED - linear : 0;
		linear += more;
		heap += surplus - more;
	}
	if (heap > BB_SPLIT_HEAP_MAX) heap = BB_SPLIT_HEAP_MAX;
	if (heap + linear > remaining)
		heap = remaining - linear;   /* tiny console: give up the reserve */
	bb_heap_split_t r = { heap & ~0xFFFu, linear & ~0xFFFu };
	return r;
}
#endif
