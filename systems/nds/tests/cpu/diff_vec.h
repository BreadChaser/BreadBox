/* Shared by the differential test: the vector format, the memory layout and the generator of the data area.
 * qemu-arm (ARM926 model) is the black-box oracle for single instructions; this header is built both for ARM Linux
 * (diff_runner.c) and for the host (diff_check.c). GPL-2.0-or-later. */
#ifndef BB_NDS_DIFF_VEC_H
#define BB_NDS_DIFF_VEC_H
#include <stdint.h>

#define DV_CODE 0x10000000u       /* the tested instruction is at the start of this page */
#define DV_STUB (DV_CODE + 0x100) /* where the runner's capture stub lives */
#define DV_DATA 0x20000000u
#define DV_DATA_SIZE 0x1000u
#define DV_FLAG_MASK 0xF8000000u  /* N Z C V Q */

typedef struct {
	uint32_t mode;     /* 0 ARM, 1 Thumb */
	uint32_t insn;     /* the instruction (16 bits for Thumb) */
	uint32_t flags;    /* initial N Z C V Q, bits 31..27 */
	uint32_t seed;     /* seeds the data area */
	uint32_t r[15];    /* r0..r14 */
	uint32_t pad;
} dv_test;

typedef struct {
	uint32_t r[15];
	uint32_t cpsr;     /* only DV_FLAG_MASK is compared */
	uint32_t data_hash;
	uint32_t pad;
} dv_result;

static inline uint32_t dv_next(uint32_t *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return *s; }
static inline void dv_fill_data(uint8_t *p, uint32_t seed)
{
	uint32_t s = seed ? seed : 1;
	for (unsigned i = 0; i < DV_DATA_SIZE; i += 4) {
		uint32_t v = dv_next(&s);
		p[i] = (uint8_t)v; p[i + 1] = (uint8_t)(v >> 8); p[i + 2] = (uint8_t)(v >> 16); p[i + 3] = (uint8_t)(v >> 24);
	}
}
static inline uint32_t dv_hash(const uint8_t *p, unsigned n)
{
	uint32_t h = 2166136261u;
	for (unsigned i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
	return h;
}
/* The words at the start of the code page; the rest of the page is zero. The instruction is followed by an undefined
 * instruction: the runner takes the SIGILL there and reads the registers from the signal context. */
static inline void dv_layout(uint32_t w[4], const dv_test *t)
{
	if (t->mode == 0) {
		w[0] = t->insn;
		w[1] = 0xE7F000F0;   /* udf */
		w[2] = 0;
		w[3] = 0;
	} else {
		w[0] = (t->insn & 0xFFFF) | (0xDE00u << 16);   /* the instruction, then udf */
		w[1] = 0;
		w[2] = 0;
		w[3] = 0;
	}
}
#endif
