/* Bare-metal ARM9 CPU-heavy benchmark ROM for NDS M5 (ARM + Thumb loops, memcpy, IRQ load).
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

static volatile uint32_t g_irqs, g_vblanks, g_hblanks, g_tm0_irqs;

static void arm9_irq(void)
{
	uint32_t f = REG_IF;
	REG_IF = f;
	REG32(0x03003FF8) |= f;
	g_irqs++;
	if (f & IRQ_VBLANK) {
		g_vblanks++;
		BMAIL->arm9_vblanks = g_vblanks;
	}
	if (f & IRQ_HBLANK) g_hblanks++;
	if (f & IRQ_TIMER0) g_tm0_irqs++;
}

/* Thumb hot kernel: tight ALU, shift, multiply and branch mix. */
__attribute__((target("thumb"), noinline))
static uint32_t thumb_alu_kernel(uint32_t seed, uint32_t count)
{
	uint32_t a = seed ^ 0x9E3779B9u;
	uint32_t b = seed + 0x7F4A7C15u;
	uint32_t c = 0x12345678u;
	for (uint32_t i = 0; i < count; i++) {
		a = (a << 5) ^ (a >> 3) ^ b;
		b += (a * 33u) + i;
		c ^= (b >> 7) + (a & 0xFFu);
		if (c & 1u) a += c;
		else b ^= c;
	}
	return a ^ b ^ c;
}

/* ARM hot kernel: 32-bit/64-bit multiplies, shifts, Main RAM & DTCM copies. */
__attribute__((target("arm"), noinline))
static uint32_t arm_mem_and_alu_kernel(uint32_t seed)
{
	volatile uint32_t *ram_src = (volatile uint32_t *)(uintptr_t)0x02100000;
	volatile uint32_t *ram_dst = (volatile uint32_t *)(uintptr_t)0x02104000;
	uint32_t *dtcm_buf = (uint32_t *)(uintptr_t)0x03000800;

	/* Fill 256 words in DTCM (stack/scratch memory path) */
	uint32_t h = seed;
	for (uint32_t i = 0; i < 128; i++) {
		h = h * 1664525u + 1013904223u;
		dtcm_buf[i] = h;
	}
	/* Copy 128 words DTCM -> Main RAM, then Main RAM -> Main RAM */
	for (uint32_t i = 0; i < 128; i++)
		ram_src[i] = dtcm_buf[i];
	uint32_t sum = 0;
	for (uint32_t i = 0; i < 128; i++) {
		uint32_t v = ram_src[i];
		ram_dst[i] = v ^ 0xA5A55A5Au;
		sum += (v >> 4) ^ (v << 3);
	}
	/* Byte & halfword sweep in Main RAM */
	volatile uint16_t *h16 = (volatile uint16_t *)(uintptr_t)0x02104000;
	volatile uint8_t  *b8  = (volatile uint8_t  *)(uintptr_t)0x02100000;
	for (uint32_t i = 0; i < 128; i++)
		sum = (sum + h16[i] + b8[i]) * 17u;
	return sum ^ h;
}

static void init_display(void)
{
	/* Simple colored backdrop on both screens so video-on smoke shows a clean frame. */
	REG_VRAMCNT_A = 0x81;
	REG_POWCNT1 = 0x820Fu;
	REG16(0x05000000) = (4u) | (16u << 5) | (24u << 10);
	REG16(0x05000400) = (6u) | (10u << 5) | (18u << 10);
	REG_DISPCNT_A = (1u << 16);
	REG_DISPCNT_B = (1u << 16);
}

__attribute__((section(".text.entry"), target("arm")))
void _start(void)
{
	REG32(0x03003FFC) = (uint32_t)(uintptr_t)arm9_irq;
	REG_DISPSTAT = (1u << 3) | (1u << 4); /* VBlank + HBlank IRQs (264 IRQs/frame!) */
	/* Timer 0 IRQ every 2048 master cycles (~273 IRQs/frame!) */
	REG_TM0CNT_H = 0;
	REG_TM0CNT_L = (uint16_t)(65536u - 2048u);
	REG_TM0CNT_H = 0x00C0;                /* enable + IRQ + /1 */
	REG_IE = IRQ_VBLANK | IRQ_HBLANK | IRQ_TIMER0;
	REG_IME = 1;

	init_display();
	BMAIL->magic = 0xB35C0005u;

	uint32_t hash = 0xCAFEBABEu;
	uint32_t iters = 0;
	/* Never halt: run 100% CPU-busy ARM + Thumb + memcpy + IRQ workload continuously! */
	for (;;) {
		hash ^= thumb_alu_kernel(hash + iters, 160u);
		hash ^= arm_mem_and_alu_kernel(hash);
		iters++;
		BMAIL->arm9_iters = iters;
		BMAIL->arm9_irqs = g_irqs;
		BMAIL->arm9_hash = hash;
	}
}
