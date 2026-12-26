/* A flat memory bus for the interpreter tests: a few RAM regions, everything else reads zero and ignores writes.
 * GPL-2.0-or-later. */
#ifndef BB_NDS_TESTBUS_H
#define BB_NDS_TESTBUS_H
#include <stdlib.h>
#include <string.h>
#include "arm_cpu.h"

typedef struct { uint32_t base, size, mirror; uint8_t *data; } tb_region;   /* mirror: address mask inside the region, 0 = none */
typedef struct {
	tb_region reg[8];
	int n;
	unsigned reads, writes;
} test_bus;

static inline void tb_add(test_bus *b, uint32_t base, uint32_t size)
{
	b->reg[b->n++] = (tb_region){base, size, 0, calloc(1, size)};
}
static inline void tb_free(test_bus *b)
{
	for (int i = 0; i < b->n; i++) free(b->reg[i].data);
	b->n = 0;
}
static inline uint8_t *tb_ptr(test_bus *b, uint32_t a)
{
	for (int i = 0; i < b->n; i++) {
		uint32_t off = a - b->reg[i].base;
		if (a >= b->reg[i].base && off < b->reg[i].size) return b->reg[i].data + off;
	}
	return NULL;
}
static inline uint32_t tb_get(test_bus *b, uint32_t a, int bytes)
{
	uint8_t *p = tb_ptr(b, a);
	uint32_t v = 0;
	if (!p) return 0;
	for (int i = bytes - 1; i >= 0; i--) v = (v << 8) | p[i];
	return v;
}
static inline void tb_put(test_bus *b, uint32_t a, int bytes, uint32_t v)
{
	uint8_t *p = tb_ptr(b, a);
	if (!p) return;
	for (int i = 0; i < bytes; i++, v >>= 8) p[i] = (uint8_t)v;
}
static uint32_t tb_fetch32(void *x, uint32_t a) { return tb_get(x, a, 4); }
static uint16_t tb_fetch16(void *x, uint32_t a) { return (uint16_t)tb_get(x, a, 2); }
static uint32_t tb_read32(void *x, uint32_t a) { ((test_bus *)x)->reads++; return tb_get(x, a, 4); }
static uint16_t tb_read16(void *x, uint32_t a) { ((test_bus *)x)->reads++; return (uint16_t)tb_get(x, a, 2); }
static uint8_t tb_read8(void *x, uint32_t a) { ((test_bus *)x)->reads++; return (uint8_t)tb_get(x, a, 1); }
static void tb_write32(void *x, uint32_t a, uint32_t v) { ((test_bus *)x)->writes++; tb_put(x, a, 4, v); }
static void tb_write16(void *x, uint32_t a, uint16_t v) { ((test_bus *)x)->writes++; tb_put(x, a, 2, v); }
static void tb_write8(void *x, uint32_t a, uint8_t v) { ((test_bus *)x)->writes++; tb_put(x, a, 1, v); }
static inline bb_arm_bus tb_bus(test_bus *b)
{
	return (bb_arm_bus){.ctx = b, .fetch32 = tb_fetch32, .fetch16 = tb_fetch16, .read32 = tb_read32, .read16 = tb_read16,
	                    .read8 = tb_read8, .write32 = tb_write32, .write16 = tb_write16, .write8 = tb_write8};
}
#endif
