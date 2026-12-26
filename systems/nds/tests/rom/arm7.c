/* Bare-metal ARM7 program for the NDS M3 self-test ROM. CC0-1.0. */
#include "nds_regs.h"

static volatile uint32_t g_vblanks;
static volatile uint32_t g_tm0_irqs;
static volatile uint32_t g_ipc_sync_irqs;

static void arm7_irq(void)
{
	uint32_t f = REG_IF;
	REG_IF = f;
	REG32(0x0380FFF8) |= f;
	if (f & IRQ_VBLANK) g_vblanks++;
	if (f & IRQ_TIMER0) g_tm0_irqs++;
	if (f & IRQ_IPCSYNC) g_ipc_sync_irqs++;
}

static uint16_t tsc_read_chan(uint8_t cmd)
{
	REG_SPICNT = (1u << 15) | (1u << 11) | (2u << 8);   /* enable, hold CS, TSC2046 */
	REG_SPIDATA = cmd;
	REG_SPIDATA = 0;
	uint8_t hi = REG_SPIDATA;
	REG_SPICNT = (1u << 15) | (2u << 8);                /* release CS after last byte */
	REG_SPIDATA = 0;
	uint8_t lo = REG_SPIDATA;
	return (uint16_t)(((hi & 0x7Fu) << 5) | (lo >> 3));
}

static uint32_t run_arm7_tests(void)
{
	uint32_t ok = 0;
	/* Bit 0: ARM7 WRAM read/write */
	REG32(0x03801000) = 0x13572468u;
	if (REG32(0x03801000) == 0x13572468u) ok |= 1u << 0;

	/* Bit 1: Timer 0 + Timer 1 cascade + Timer 0 IRQ */
	REG_TM1CNT_H = 0; REG_TM0CNT_H = 0;
	REG_TM1CNT_L = 0;
	REG_TM1CNT_H = 0x0084;        /* enable + cascade */
	REG_TM0CNT_L = 0xFF00;        /* 256 ticks at /1 */
	REG_TM0CNT_H = 0x00C0;        /* enable + IRQ + /1 */
	for (volatile int i = 0; i < 600; i++) { }
	REG_TM0CNT_H = 0; REG_TM1CNT_H = 0;
	if (g_tm0_irqs > 0 && REG_TM1CNT_L > 0) ok |= 1u << 1;

	/* Bit 2: ARM7 DMA immediate copy */
	REG32(0x03801100) = 0xCAFE1234u;
	REG32(0x03801104) = 0xBEEF5678u;
	REG_DMA0SAD = 0x03801100;
	REG_DMA0DAD = 0x03801120;
	REG_DMA0CNT = (1u << 31) | (1u << 26) | 2u;
	if (REG32(0x03801120) == 0xCAFE1234u && REG32(0x03801124) == 0xBEEF5678u) ok |= 1u << 2;

	/* Bit 3: ARM7 HLE BIOS SWIs: Div, Sqrt, CpuSet, CRC16 */
	int32_t rem = 0;
	REG32(0x03801140) = 0xA5A55A5Au;
	swi_cpuset((const void *)0x03801140, (void *)0x03801160, (1u << 26) | (1u << 24) | 4u);
	if (swi_div(-99, 8, &rem) == -12 && rem == -3 && swi_sqrt(10000) == 100
	    && REG32(0x03801160) == 0xA5A55A5Au && REG32(0x0380116C) == 0xA5A55A5Au
	    && swi_crc16(0xFFFF, "123456789", 9) == 0x4B37)
		ok |= 1u << 3;

	return ok;
}

__attribute__((section(".text.entry")))
void _start(void)
{
	REG32(0x0380FFFC) = (uint32_t)(uintptr_t)arm7_irq;
	REG_DISPSTAT = (1u << 3);   /* VBlank IRQ enable */
	REG_IPCSYNC = (1u << 14);   /* allow IPCSYNC IRQ from ARM9 */
	REG_IPCFIFOCNT = (1u << 15) | (1u << 14) | (1u << 3);
	REG_IE = IRQ_VBLANK | IRQ_TIMER0 | IRQ_IPCSYNC;
	REG_IME = 1;

	uint32_t a7_ok = run_arm7_tests();

	/* Handshake with ARM9: wait for IPCSYNC == 0x5, reply 0xA + IRQ. */
	while ((REG_IPCSYNC & 0xFu) != 0x5u) { }
	REG_IPCSYNC = (1u << 14) | (1u << 13) | (0xAu << 8);

	/* Echo 4 IPCFIFO words back to ARM9 XORed with 0x5A5A5A5A. */
	for (int i = 0; i < 4; i++) {
		while (REG_IPCFIFOCNT & (1u << 8)) { }   /* wait recv not empty */
		uint32_t w = REG_IPCFIFORCV;
		REG_IPCFIFOSND = w ^ 0x5A5A5A5Au;
	}

	if (g_ipc_sync_irqs > 0) a7_ok |= 1u << 4;
	MAILBOX->arm7_pass = (a7_ok == 0x1Fu) ? 1u : (0xE000u | a7_ok);

	for (;;) {
		swi_vblank_wait();
		MAILBOX->arm7_vblanks = g_vblanks;
		uint16_t ext = REG_EXTKEYIN;
		uint16_t tx = tsc_read_chan(0xD0) >> 4;
		uint16_t ty = tsc_read_chan(0x90) >> 4;
		uint32_t down = (ext & (1u << 6)) ? 0u : 1u;
		MAILBOX->arm7_keys_ext = ext;
		MAILBOX->touch_xy = (down << 16) | ((ty & 0xFFu) << 8) | (tx & 0xFFu);
	}
}
