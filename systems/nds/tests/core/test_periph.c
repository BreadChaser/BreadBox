/* Host tests for NDS interrupts, timers, DMA, IPC, hardware math, input/SPI, and scheduler. GPL-2.0-or-later. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "nds_internal.h"

static void test_interrupts(bb_nds *nds)
{
	bb_nds_reset(nds);
	nds_arm9_write32(nds, 0x04000210, NDS_IRQ_TIMER0);   /* IE */
	nds_arm9_write32(nds, 0x04000208, 0);                /* IME = 0 */
	nds->arm9.halted = true;
	nds_irq_raise(nds, 0, NDS_IRQ_TIMER0);
	/* Even with IME=0, (IE & IF) != 0 wakes a halted CPU without asserting irq_line. */
	assert(!nds->arm9.halted && !nds->arm9.irq_line);
	nds_arm9_write32(nds, 0x04000208, 1);                /* IME = 1 */
	assert(nds->arm9.irq_line);
	nds_arm9_write32(nds, 0x04000214, NDS_IRQ_TIMER0);   /* write-1-to-clear IF */
	assert(!nds->arm9.irq_line && nds_arm9_read32(nds, 0x04000214) == 0);
}

static void test_timers(bb_nds *nds)
{
	bb_nds_reset(nds);
	/* Timer 0: reload 0xFFF0 (16 ticks to overflow), prescaler /64, IRQ on. Timer 1: cascade from 0. */
	nds_arm9_write16(nds, 0x04000100, 0xFFF0);
	nds_arm9_write16(nds, 0x04000102, 0x00C1);   /* enable + IRQ + /64 */
	nds_arm9_write16(nds, 0x04000104, 0x0000);
	nds_arm9_write16(nds, 0x04000106, 0x0084);   /* enable + cascade */

	nds_timers_step(nds, 64 * 15);
	assert(nds_arm9_read16(nds, 0x04000100) == 0xFFFF);
	assert(nds_arm9_read16(nds, 0x04000104) == 0);
	assert((nds_arm9_read32(nds, 0x04000214) & NDS_IRQ_TIMER0) == 0);

	nds_timers_step(nds, 64);   /* 16th tick -> overflow, reload 0xFFF0, cascade timer 1 */
	assert(nds_arm9_read16(nds, 0x04000100) == 0xFFF0);
	assert(nds_arm9_read16(nds, 0x04000104) == 1);
	assert((nds_arm9_read32(nds, 0x04000214) & NDS_IRQ_TIMER0) != 0);

	/* Multi-overflow in one step: 16 * 5 = 80 ticks -> 5 more cascades. */
	nds_timers_step(nds, 64 * 80);
	assert(nds_arm9_read16(nds, 0x04000104) == 6);
}

static void test_dma(bb_nds *nds)
{
	bb_nds_reset(nds);
	for (uint32_t i = 0; i < 16; i++)
		nds_arm9_write32(nds, 0x02000000 + i * 4, 0x1000 + i);
	/* Immediate 32-bit copy of 16 words + IRQ. */
	nds_arm9_write32(nds, 0x040000B0, 0x02000000);
	nds_arm9_write32(nds, 0x040000B4, 0x02001000);
	nds_arm9_write32(nds, 0x040000B8, (1u << 31) | (1u << 30) | (1u << 26) | 16u);
	for (uint32_t i = 0; i < 16; i++)
		assert(nds_arm9_read32(nds, 0x02001000 + i * 4) == 0x1000 + i);
	assert(nds_arm9_read32(nds, 0x04000214) & NDS_IRQ_DMA0);

	/* DMAxFILL (fixed source = 0x040000E4, dest inc, 32-bit). */
	nds_arm9_write32(nds, 0x040000E4, 0xAABBCCDDu);
	nds_arm9_write32(nds, 0x040000BC, 0x040000E4);
	nds_arm9_write32(nds, 0x040000C0, 0x02002000);
	nds_arm9_write32(nds, 0x040000C4, (1u << 31) | (1u << 26) | (2u << 23) | 8u);
	for (uint32_t i = 0; i < 8; i++)
		assert(nds_arm9_read32(nds, 0x02002000 + i * 4) == 0xAABBCCDDu);

	/* HBlank repeating 16-bit DMA with dest inc+reload. */
	nds_arm9_write16(nds, 0x02003000, 0x1111);
	nds_arm9_write16(nds, 0x02003002, 0x2222);
	nds_arm9_write32(nds, 0x040000C8, 0x02003000);
	nds_arm9_write32(nds, 0x040000CC, 0x02003100);
	nds_arm9_write32(nds, 0x040000D0, (1u << 31) | (2u << 27) | (1u << 25) | (3u << 21) | 1u);
	nds_dma_trigger(nds, 0, NDS_DMA_TRIG_HBLANK);
	assert(nds_arm9_read16(nds, 0x02003100) == 0x1111);
	nds_dma_trigger(nds, 0, NDS_DMA_TRIG_HBLANK);
	assert(nds_arm9_read16(nds, 0x02003100) == 0x2222);

	/* Cartridge repeat DMA (NitroSDK CARD_ReadRomAsync pattern: 0xAF000001 = 1 word per DRQ, 512B block). */
	static uint8_t rom[0x4000];
	memset(rom, 0, sizeof(rom));
	for (uint32_t off = 0x1000u; off < 0x1200u; off += 4u)
		nds_wr32(rom + off, 0x5A000000u | off);
	nds->rom_ptr = rom;
	nds->rom_size = sizeof(rom);
	nds->rom_loaded = true;
	nds_arm9_write16(nds, 0x04000204, 0); /* ARM9 owns cart slot */
	nds_arm9_write32(nds, 0x04000214, NDS_IRQ_CARD_DATA);
	nds_arm9_write16(nds, 0x040001A0, 0xC000u); /* slot enable + transfer-complete IRQ */
	nds_arm9_write32(nds, 0x040000BC, 0x04100010u); /* DMA1 SAD = CARDDATA */
	nds_arm9_write32(nds, 0x040000C0, 0x02004000u); /* DMA1 DAD */
	nds_arm9_write32(nds, 0x040000C4, 0xAF000001u); /* EN | CART(5) | 32b | REPEAT | SRC_FIX | len=1 */
	nds_arm9_write8(nds, 0x040001A8, 0xB7u);
	nds_arm9_write8(nds, 0x040001A9, 0x00u);
	nds_arm9_write8(nds, 0x040001AA, 0x00u);
	nds_arm9_write8(nds, 0x040001AB, 0x10u);
	nds_arm9_write8(nds, 0x040001AC, 0x00u);
	nds_arm9_write32(nds, 0x040001A4, 0xA1000000u); /* 512-byte block read */
	for (uint32_t i = 0; i < 128u; i++)
		assert(nds_arm9_read32(nds, 0x02004000u + i * 4u) == (0x5A000000u | (0x1000u + i * 4u)));
	assert((nds_arm9_read32(nds, 0x040001A4) & ((1u << 31) | (1u << 23))) == 0u);
	assert(nds_arm9_read32(nds, 0x04000214) & NDS_IRQ_CARD_DATA);
	nds_arm9_write32(nds, 0x040000C4, 0u);
	nds->rom_loaded = false;
	nds->rom_ptr = NULL;
	nds->rom_size = 0;
}

static void test_ipc(bb_nds *nds)
{
	bb_nds_reset(nds);
	/* IPCSYNC bidirectional data + IRQ 16. */
	nds_arm7_write16(nds, 0x04000180, (1u << 14) | (0xAu << 8));
	nds_arm9_write16(nds, 0x04000180, (1u << 13) | (0x5u << 8));
	assert((nds_arm7_read16(nds, 0x04000180) & 0xFu) == 0x5u);
	assert((nds_arm9_read16(nds, 0x04000180) & 0xFu) == 0xAu);
	assert(nds_arm7_read32(nds, 0x04000214) & NDS_IRQ_IPCSYNC);

	/* IPCFIFO: enable on both, send-empty IRQ on ARM9, recv-not-empty IRQ on ARM7. */
	nds_arm9_write16(nds, 0x04000184, (1u << 15) | (1u << 3) | (1u << 2));
	nds_arm7_write16(nds, 0x04000184, (1u << 15) | (1u << 10));
	assert(nds_arm9_read32(nds, 0x04000214) & NDS_IRQ_IPC_EMPTY);
	nds_arm9_write32(nds, 0x04000214, NDS_IRQ_IPC_EMPTY);

	for (uint32_t i = 0; i < 16; i++)
		nds_arm9_write32(nds, 0x04000188, 0xC0DE0000u | i);
	assert(nds_arm7_read32(nds, 0x04000214) & NDS_IRQ_IPC_RECV);
	assert(nds_arm9_read16(nds, 0x04000184) & (1u << 1));   /* send full */
	assert(nds_arm7_read16(nds, 0x04000184) & (1u << 9));   /* recv full */

	/* 17th push triggers error flag bit 14. */
	nds_arm9_write32(nds, 0x04000188, 0xBAD);
	assert(nds_arm9_read16(nds, 0x04000184) & (1u << 14));
	nds_arm9_write16(nds, 0x04000184, (1u << 15) | (1u << 14) | (1u << 2));
	assert((nds_arm9_read16(nds, 0x04000184) & (1u << 14)) == 0);

	for (uint32_t i = 0; i < 16; i++)
		assert(nds_arm7_read32(nds, 0x04100000) == (0xC0DE0000u | i));
	assert(nds_arm9_read32(nds, 0x04000214) & NDS_IRQ_IPC_EMPTY);
	/* Pop from empty sets ARM7 error bit 14 and returns last_read. */
	assert(nds_arm7_read32(nds, 0x04100000) == 0xC0DE000Fu);
	assert(nds_arm7_read16(nds, 0x04000184) & (1u << 14));
}

static void test_math_input_spi_sched(bb_nds *nds)
{
	bb_nds_reset(nds);
	/* Hardware divider: 32/32, 64/32, div-by-zero. */
	nds_arm9_write16(nds, 0x04000280, 0);
	nds_arm9_write32(nds, 0x04000290, (uint32_t)-100);
	nds_arm9_write32(nds, 0x04000298, 7);
	assert((int32_t)nds_arm9_read32(nds, 0x040002A0) == -14);
	assert((int32_t)nds_arm9_read32(nds, 0x040002A8) == -2);

	nds_arm9_write16(nds, 0x04000280, 1);   /* 64 / 32 */
	nds_arm9_write32(nds, 0x04000290, 0x00000000u);
	nds_arm9_write32(nds, 0x04000294, 0x00000010u);   /* 0x10_00000000 = 68719476736 */
	nds_arm9_write32(nds, 0x04000298, 1000);
	assert(nds_arm9_read32(nds, 0x040002A0) == 68719476u);
	assert(nds_arm9_read32(nds, 0x040002A8) == 736u);

	nds_arm9_write32(nds, 0x04000298, 0);
	assert(nds_arm9_read16(nds, 0x04000280) & (1u << 14));

	/* Hardware sqrt: 32-bit and 64-bit. */
	nds_arm9_write16(nds, 0x040002B0, 0);
	nds_arm9_write32(nds, 0x040002B8, 123456789u);
	assert(nds_arm9_read32(nds, 0x040002B4) == 11111u);
	nds_arm9_write16(nds, 0x040002B0, 1);
	nds_arm9_write32(nds, 0x040002B8, 0);
	nds_arm9_write32(nds, 0x040002BC, 1);   /* 2^32 -> sqrt = 65536 */
	assert(nds_arm9_read32(nds, 0x040002B4) == 65536u);

	/* Input, keypad IRQ, and TSC2046 SPI touchscreen read. */
	nds_arm9_write16(nds, 0x04000132, (1u << 14) | BB_NDS_BTN_A);
	bb_nds_set_input(nds, BB_NDS_BTN_A | BB_NDS_BTN_X, true, 120, 80);
	assert((nds_arm9_read16(nds, 0x04000130) & BB_NDS_BTN_A) == 0);
	assert((nds_arm7_read16(nds, 0x04000136) & (1u << 0)) == 0);   /* X pressed */
	assert((nds_arm7_read16(nds, 0x04000136) & (1u << 6)) == 0);   /* pen down */
	assert(nds_arm9_read32(nds, 0x04000214) & NDS_IRQ_KEYPAD);

	/* Read X, Y, Z1, Z2 via TSC2046 SPI (12-bit & 8-bit modes, touching vs released). */
	nds_arm7_write16(nds, 0x040001C0, (1u << 15) | (1u << 11) | (2u << 8));
	nds_arm7_write8(nds, 0x040001C2, 0xD0);
	nds_arm7_write8(nds, 0x040001C2, 0x00);
	uint8_t hi = nds_arm7_read8(nds, 0x040001C2);
	nds_arm7_write8(nds, 0x040001C2, 0x00);
	uint8_t lo = nds_arm7_read8(nds, 0x040001C2);
	uint16_t adc_x = (uint16_t)(((hi & 0x7Fu) << 5) | (lo >> 3));
	assert(adc_x == (120u << 4));
	/* Z1 (chan 3 = 0xB0) and Z2 (chan 4 = 0xC0) pressure channels: Z1 > 0 and Z2 > Z1 while touching. */
	nds_arm7_write8(nds, 0x040001C2, 0xB0);
	nds_arm7_write8(nds, 0x040001C2, 0x00); hi = nds_arm7_read8(nds, 0x040001C2);
	nds_arm7_write8(nds, 0x040001C2, 0xC0); lo = nds_arm7_read8(nds, 0x040001C2);
	uint16_t z1 = (uint16_t)(((hi & 0x7Fu) << 5) | (lo >> 3));
	nds_arm7_write8(nds, 0x040001C2, 0x00); hi = nds_arm7_read8(nds, 0x040001C2);
	nds_arm7_write8(nds, 0x040001C2, 0x00); lo = nds_arm7_read8(nds, 0x040001C2);
	uint16_t z2 = (uint16_t)(((hi & 0x7Fu) << 5) | (lo >> 3));
	assert(z1 == 0x0400u && z2 == 0x0B00u);
	/* Released pen: EXTKEYIN bit 6 = 1, X=0, Y=0xFFF, Z1=0, Z2=0xFFF. */
	bb_nds_set_input(nds, 0, false, 0, 0);
	assert((nds_arm7_read16(nds, 0x04000136) & (1u << 6)) != 0);
	nds_arm7_write8(nds, 0x040001C2, 0x90);
	nds_arm7_write8(nds, 0x040001C2, 0x00); hi = nds_arm7_read8(nds, 0x040001C2);
	nds_arm7_write8(nds, 0x040001C2, 0xB0); lo = nds_arm7_read8(nds, 0x040001C2);
	assert((uint16_t)(((hi & 0x7Fu) << 5) | (lo >> 3)) == 0x0FFFu);
	nds_arm7_write8(nds, 0x040001C2, 0x00); hi = nds_arm7_read8(nds, 0x040001C2);
	nds_arm7_write8(nds, 0x040001C2, 0x00); lo = nds_arm7_read8(nds, 0x040001C2);
	assert((uint16_t)(((hi & 0x7Fu) << 5) | (lo >> 3)) == 0x0000u);
	/* 1-based GBATEK touch calibration in both firmware slots AND direct-boot user settings:
	 * scr = (adc - adc1) * (scr2 - scr1) / (adc2 - adc1) + (scr1 - 1) must recover exact 0-based
	 * pixels at all four corners, centre, and interior test points. */
	static const unsigned pts[][2] = {
		{0u, 0u}, {255u, 0u}, {0u, 191u}, {255u, 191u}, {128u, 96u}, {120u, 80u},
	};
	for (unsigned slot = 0; slot < 2u; slot++) {
		const uint8_t *us = nds->spi.fw_user + 0x400u + slot * 0x100u;
		int ax1 = (int)nds_rd16(us + 0x58u), ay1 = (int)nds_rd16(us + 0x5Au);
		int sx1 = (int)us[0x5Cu], sy1 = (int)us[0x5Du];
		int ax2 = (int)nds_rd16(us + 0x5Eu), ay2 = (int)nds_rd16(us + 0x60u);
		int sx2 = (int)us[0x62u], sy2 = (int)us[0x63u];
		assert(ax1 == 0x0200 && ax2 == 0x0E00 && sx1 == 33 && sx2 == 225);
		assert(ay1 == 0x0200 && ay2 == 0x0A00 && sy1 == 33 && sy2 == 161);
		for (unsigned p = 0; p < sizeof(pts) / sizeof(pts[0]); p++) {
			bb_nds_set_input(nds, 0, true, pts[p][0], pts[p][1]);
			nds_arm7_write8(nds, 0x040001C2, 0xD0);
			nds_arm7_write8(nds, 0x040001C2, 0x00); hi = nds_arm7_read8(nds, 0x040001C2);
			nds_arm7_write8(nds, 0x040001C2, 0x90); lo = nds_arm7_read8(nds, 0x040001C2);
			int rx = (int)(((hi & 0x7Fu) << 5) | (lo >> 3));
			nds_arm7_write8(nds, 0x040001C2, 0x00); hi = nds_arm7_read8(nds, 0x040001C2);
			nds_arm7_write8(nds, 0x040001C2, 0x00); lo = nds_arm7_read8(nds, 0x040001C2);
			int ry = (int)(((hi & 0x7Fu) << 5) | (lo >> 3));
			int gx = (rx - ax1) * (sx2 - sx1) / (ax2 - ax1) + (sx1 - 1);
			int gy = (ry - ay1) * (sy2 - sy1) / (ay2 - ay1) + (sy1 - 1);
			assert(gx == (int)pts[p][0] && gy == (int)pts[p][1]);
		}
	}
	bb_nds_set_input(nds, 0, false, 0, 0);

	/* Scheduler: 1 frame = 263 * 2130 master cycles, VBlank/LYC IRQs fire, 2:1 CPU ratio. */
	nds->arm9.halted = false;
	nds->arm7.halted = false;
	nds_arm9_write32(nds, 0x02000000, 0xEAFFFFFEu);   /* b . */
	nds_arm7_write32(nds, 0x02380000, 0xEAFFFFFEu);   /* b . */
	bb_arm_set_pc(&nds->arm9, 0x02000000);
	bb_arm_set_pc(&nds->arm7, 0x02380000);
	nds_arm9_write16(nds, 0x04000004, (1u << 3) | (1u << 5) | (100u << 8));
	nds_arm9_write32(nds, 0x04000214, 0xFFFFFFFFu);
	uint64_t c9_0 = nds->arm9.cycles, c7_0 = nds->arm7.cycles;
	bb_nds_run_frame(nds);
	assert(nds->master_cycles == NDS_SCANLINES_TOTAL * NDS_CYCLES_SCANLINE);
	assert(nds_arm9_read32(nds, 0x04000214) & NDS_IRQ_VBLANK);
	assert(nds_arm9_read32(nds, 0x04000214) & NDS_IRQ_VCOUNT);
	uint64_t d9 = nds->arm9.cycles - c9_0, d7 = nds->arm7.cycles - c7_0;
	assert(d9 >= d7 * 18 / 10 && d9 <= d7 * 22 / 10);   /* ~2:1 clock ratio */
}

static void test_keypad_and_backup_protocol(void)
{
	/* Keypad bits (GBATEK KEYINPUT + ARM7 EXTKEYIN): verify B/A/RIGHT/Y/X active-low mapping. */
	bb_nds *nds = bb_nds_create();
	assert(nds);
	bb_nds_set_input(nds, BB_NDS_BTN_RIGHT | BB_NDS_BTN_B | BB_NDS_BTN_Y, false, 0, 0);
	assert((nds_arm9_read16(nds, 0x04000130) & 0x03FFu) == (0x03FFu & ~(BB_NDS_BTN_RIGHT | BB_NDS_BTN_B)));
	assert((nds_arm7_read16(nds, 0x04000136) & 0x0043u) == 0x0041u); /* Y=0, X=1, pen_up=1 */
	bb_nds_set_input(nds, BB_NDS_BTN_A | BB_NDS_BTN_X, true, 128, 96);
	assert((nds_arm9_read16(nds, 0x04000130) & 0x03FFu) == (0x03FFu & ~BB_NDS_BTN_A));
	assert((nds_arm7_read16(nds, 0x04000136) & 0x0043u) == 0x0002u); /* X=0, Y=1, pen_down=0 */
	bb_nds_destroy(nds);

	/* 2-byte EEPROM 32B-page burst stays 8K; >32B burst promotes 8K->64K (Chrono Trigger / FF3 / PoR). */
	nds = bb_nds_create();
	assert(nds);
	for (unsigned k = 0; k < 4u; k++) (void)nds_backup_spi_transfer(nds, k == 0 ? 0x03u : 0x00u, k < 3u);
	assert(bb_nds_backup_get_type(nds) == BB_NDS_BACKUP_EEPROM_8K);
	(void)nds_backup_spi_transfer(nds, 0x06u, false);
	(void)nds_backup_spi_transfer(nds, 0x02u, true);
	(void)nds_backup_spi_transfer(nds, 0x00u, true);
	(void)nds_backup_spi_transfer(nds, 0x00u, true);
	for (unsigned i = 0; i < 40u; i++)
		(void)nds_backup_spi_transfer(nds, (uint8_t)(0xA0u + i), i + 1u < 40u);
	assert(bb_nds_backup_get_type(nds) == BB_NDS_BACKUP_EEPROM_64K);
	for (unsigned i = 0; i < 40u; i++) assert(nds->backup.data[i] == (uint8_t)(0xA0u + i));
	bb_nds_destroy(nds);

	/* 2-byte continuous >128B write promotes 8K->32K FRAM (linear, no 128B wrap). */
	nds = bb_nds_create();
	assert(nds);
	for (unsigned k = 0; k < 4u; k++) (void)nds_backup_spi_transfer(nds, k == 0 ? 0x03u : 0x00u, k < 3u);
	(void)nds_backup_spi_transfer(nds, 0x06u, false);
	(void)nds_backup_spi_transfer(nds, 0x02u, true);
	(void)nds_backup_spi_transfer(nds, 0x00u, true);
	(void)nds_backup_spi_transfer(nds, 0x00u, true);
	for (unsigned i = 0; i < 140u; i++)
		(void)nds_backup_spi_transfer(nds, (uint8_t)(i ^ 0x5Au), i + 1u < 140u);
	assert(nds->backup.fram_linear && nds->backup.size >= 32768u);
	for (unsigned i = 0; i < 140u; i++) assert(nds->backup.data[i] == (uint8_t)(i ^ 0x5Au));
	bb_nds_destroy(nds);

	/* Flash 0x0A len=12 (1+3+8, Picross/Metroid/MvDK2) confirms Flash (NOT 1B EEPROM) and grows 256K->512K->1M. */
	nds = bb_nds_create();
	assert(nds);
	(void)nds_backup_spi_transfer(nds, 0x06u, false);
	(void)nds_backup_spi_transfer(nds, 0x0Au, true);
	(void)nds_backup_spi_transfer(nds, 0x08u, true);
	(void)nds_backup_spi_transfer(nds, 0x10u, true);
	(void)nds_backup_spi_transfer(nds, 0x00u, true);
	for (unsigned i = 0; i < 8u; i++)
		(void)nds_backup_spi_transfer(nds, (uint8_t)(0x10u + i), i + 1u < 8u);
	assert(bb_nds_backup_get_type(nds) == BB_NDS_BACKUP_FLASH_1M);
	assert(nds->backup.data[0x81000u] == 0x10u && nds->backup.data[0x81007u] == 0x17u);
	bb_nds_destroy(nds);
}

int main(void)
{
	bb_nds *nds = bb_nds_create();
	assert(nds);
	test_interrupts(nds);
	test_timers(nds);
	test_dma(nds);
	test_ipc(nds);
	test_math_input_spi_sched(nds);
	bb_nds_destroy(nds);
	test_keypad_and_backup_protocol();
	puts("nds: interrupts, timers, DMA, IPC, math, input/SPI and scheduler tests PASS");
	return 0;
}
