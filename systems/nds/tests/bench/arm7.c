/* Bare-metal ARM7 CPU-heavy benchmark ROM for NDS M5 (audio-mix style ARM+Thumb loops, WRAM copy, IRQ load).
 * CC0-1.0. Written from GBATEK hardware documentation. */
#include "../rom/nds_regs.h"

typedef struct {
	volatile uint32_t magic;
	volatile uint32_t arm9_iters;
	volatile uint32_t arm9_irqs;
	volatile uint32_t arm9_hash;
	volatile uint32_t arm7_iters;
	volatile uint32_t arm7_irqs;
	volatile uint32_t arm7_hash;
	volatile uint32_t arm9_vblanks;
} bench_mailbox;

#define BMAIL ((bench_mailbox *)(uintptr_t)0x02200000)

static volatile uint32_t g_irqs, g_vblanks, g_tm0_irqs;

static void arm7_irq(void)
{
	uint32_t f = REG_IF;
	REG_IF = f;
	REG32(0x0380FFF8) |= f;
	g_irqs++;
	if (f & IRQ_VBLANK) g_vblanks++;
	if (f & IRQ_TIMER0) g_tm0_irqs++;
}

/* Thumb hot kernel: software mixer-like signed halfword accumulate & clamp in ARM7 WRAM. */
__attribute__((target("thumb"), noinline))
static uint32_t thumb_mix_kernel(uint32_t seed)
{
	int16_t *in_buf  = (int16_t *)(uintptr_t)0x03802000;
	int16_t *out_buf = (int16_t *)(uintptr_t)0x03802400;
	uint32_t x = seed ^ 0x517CC1B7u;
	for (uint32_t i = 0; i < 96; i++) {
		x = x * 1103515245u + 12345u;
		in_buf[i] = (int16_t)(x >> 16);
	}
	uint32_t acc = 0;
	for (uint32_t i = 0; i < 96; i++) {
		int32_t s = ((int32_t)in_buf[i] * 213) >> 8;
		if (s > 32767) s = 32767;
		if (s < -32768) s = -32768;
		out_buf[i] = (int16_t)s;
		acc ^= (uint32_t)(uint16_t)s + (i << 4);
	}
	return acc ^ x;
}

/* ARM hot kernel: WRAM & Main RAM word copy + hash. */
__attribute__((target("arm"), noinline))
static uint32_t arm_wram_copy_kernel(uint32_t seed)
{
	uint32_t *wsrc = (uint32_t *)(uintptr_t)0x03803000;
	uint32_t *wdst = (uint32_t *)(uintptr_t)0x03803400;
	volatile uint32_t *mram = (volatile uint32_t *)(uintptr_t)0x02140000;
	uint32_t h = seed;
	for (uint32_t i = 0; i < 64; i++) {
		h = (h << 7) ^ (h >> 5) ^ (i * 0x9E37u);
		wsrc[i] = h;
	}
	for (uint32_t i = 0; i < 64; i++) {
		uint32_t v = wsrc[i];
		wdst[i] = v + 0x10203040u;
		mram[i] = v ^ 0x55AA55AAu;
		h += (v >> 3) ^ mram[i];
	}
	return h;
}

__attribute__((section(".text.entry"), target("arm")))
void _start(void)
{
	REG32(0x0380FFFC) = (uint32_t)(uintptr_t)arm7_irq;
	REG_DISPSTAT = (1u << 3);             /* VBlank IRQ */
	/* Timer 0 IRQ every 2048 master cycles (~273 IRQs/frame!) */
	REG_TM0CNT_H = 0;
	REG_TM0CNT_L = (uint16_t)(65536u - 2048u);
	REG_TM0CNT_H = 0x00C0;                /* enable + IRQ + /1 */
	REG_IE = IRQ_VBLANK | IRQ_TIMER0;
	REG_IME = 1;

	uint32_t hash = 0x13579BDFu;
	uint32_t iters = 0;
	/* Never halt: run 100% CPU-busy ARM7 workload continuously! */
	for (;;) {
		hash ^= thumb_mix_kernel(hash + iters);
		hash ^= arm_wram_copy_kernel(hash);
		iters++;
		BMAIL->arm7_iters = iters;
		BMAIL->arm7_irqs = g_irqs;
		BMAIL->arm7_hash = hash;
	}
}
