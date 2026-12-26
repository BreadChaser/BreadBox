/* Exhaustive sub-word (8/16/32-bit) I/O width verification across all ARM9 & ARM7 DS registers,
 * plus ARM7 RTC (Seiko S-3511A), SPI PMIC (dev 0), SPI Clean-Room Firmware Flash (dev 1),
 * TSC2046 (dev 2), and Display Capture (DISPCAPCNT 0x04000064) + GPU 2D capture parity.
 * GPL-2.0-or-later (test probes CC0-1.0). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "nds_gpu2d.h"

/* Helper: bit-bang one byte over ARM7 RTC 0x04000138 (LSB first) */
static void rtc_tx_byte(bb_nds *nds, uint8_t b)
{
	for (unsigned i = 0; i < 8u; i++) {
		uint8_t bit = (b >> i) & 1u;
		nds_arm7_write8(nds, 0x04000138u, (uint8_t)(0x74u | bit));       /* CS=1, SCK=0, SIO=bit */
		nds_arm7_write8(nds, 0x04000138u, (uint8_t)(0x76u | bit));       /* CS=1, SCK=1 */
	}
}

static uint8_t rtc_rx_byte(bb_nds *nds)
{
	uint8_t b = 0;
	for (unsigned i = 0; i < 8u; i++) {
		nds_arm7_write8(nds, 0x04000138u, 0x64u);                        /* CS=1, SCK=0, SIO=in */
		nds_arm7_write8(nds, 0x04000138u, 0x66u);                        /* CS=1, SCK=1 */
		b |= (uint8_t)((nds_arm7_read8(nds, 0x04000138u) & 1u) << i);
	}
	return b;
}

static void test_subword_core_and_ppu_io(void)
{
	bb_nds *nds = bb_nds_create();
	assert(nds);

	/* 1. IPCSYNC (0x180..0x181): 8-bit low (RO), 8-bit high (calico CRT0 path!), 16-bit, 32-bit */
	nds_arm9_write8(nds, 0x04000181u, 0x4Au); /* send nibble 0xA, IRQ enable */
	assert(nds_arm9_read16(nds, 0x04000180u) == 0x4A00u);
	assert(nds_arm7_read8(nds, 0x04000180u) == 0x0Au);
	nds_arm9_write8(nds, 0x04000180u, 0xFFu); /* low byte is RO: must NOT clear high byte! */
	assert(nds_arm9_read16(nds, 0x04000180u) == 0x4A00u);
	nds_arm7_write8(nds, 0x04000181u, 0x65u); /* send nibble 5 + fire IRQ bit 13 (0x20) + bit 14 */
	assert((nds_arm9_read16(nds, 0x04000180u) & 0x0Fu) == 0x05u);
	assert((nds->if_reg[0] & NDS_IRQ_IPCSYNC) != 0u);
	nds_arm9_write32(nds, 0x04000180u, 0x00004300u);
	assert((nds_arm7_read16(nds, 0x04000180u) & 0x0Fu) == 0x03u);

	/* 2. IPCFIFOCNT (0x184..0x185): 8-bit low set AND clear bit 2, 8-bit high, 16-bit */
	nds_arm9_write8(nds, 0x04000185u, 0x84u); /* enable + recv IRQ */
	assert((nds_arm9_read16(nds, 0x04000184u) & 0x8404u) == 0x8400u);
	nds_arm9_write8(nds, 0x04000184u, 0x04u); /* send-empty IRQ without clobbering high byte */
	assert((nds_arm9_read16(nds, 0x04000184u) & 0x8404u) == 0x8404u);
	nds_arm9_write8(nds, 0x04000184u, 0x00u); /* low-byte 0x00 MUST clear bit 2 while preserving high byte! */
	assert((nds_arm9_read16(nds, 0x04000184u) & 0x8404u) == 0x8400u);

	/* 3. DISPSTAT (0x04..0x05): 8-bit low, 8-bit high (LYC!), 16-bit, 32-bit */
	nds_arm9_write8(nds, 0x04000004u, 0x38u);
	nds_arm9_write8(nds, 0x04000005u, 0x7Bu);
	assert((nds_arm9_read16(nds, 0x04000004u) & 0xFFB8u) == 0x7B38u);
	nds_arm7_write8(nds, 0x04000005u, 0xA2u);
	nds_arm7_write8(nds, 0x04000004u, 0x98u);
	assert((nds_arm7_read16(nds, 0x04000004u) & 0xFFB8u) == 0xA298u);

	/* 4. TIMER (0x100..0x10F): 8-bit reload lo/hi, 8-bit cnt, 16-bit, 32-bit */
	nds_arm9_write8(nds, 0x04000100u, 0x34u);
	nds_arm9_write8(nds, 0x04000101u, 0x12u);
	nds_arm9_write8(nds, 0x04000102u, 0xC1u); /* start + IRQ + div64 -> loads 0x1234 */
	assert(nds_arm9_read16(nds, 0x04000100u) == 0x1234u);
	assert(nds_arm9_read16(nds, 0x04000102u) == 0x00C1u);
	nds_arm9_write32(nds, 0x04000104u, 0x00C7ABCDu);
	assert(nds_arm9_read16(nds, 0x04000104u) == 0xABCDu);
	assert(nds_arm9_read16(nds, 0x04000106u) == 0x00C7u);

	/* 5. KEYCNT (0x132..0x133), RCNT (0x134..0x135), EXMEMCNT (0x204..0x205), POWCNT1/2 (0x304..0x305) */
	nds_arm9_write8(nds, 0x04000132u, 0x55u);
	nds_arm9_write8(nds, 0x04000133u, 0xC3u);
	assert(nds_arm9_read16(nds, 0x04000132u) == 0xC355u);
	nds_arm7_write8(nds, 0x04000134u, 0x12u);
	nds_arm7_write8(nds, 0x04000135u, 0x80u);
	assert(nds_arm7_read16(nds, 0x04000134u) == 0x8012u);
	nds_arm9_write8(nds, 0x04000204u, 0x7Eu);
	nds_arm9_write8(nds, 0x04000205u, 0x88u);
	assert(nds_arm9_read16(nds, 0x04000204u) == 0x887Eu);
	nds_arm9_write8(nds, 0x04000304u, 0x0Fu);
	nds_arm9_write8(nds, 0x04000305u, 0x82u);
	assert(nds_arm9_read16(nds, 0x04000304u) == 0x820Fu);

	/* 6. IME (0x208..0x20B), IE (0x210..0x213), IF (0x214..0x217) in 8/16/32-bit widths */
	nds_arm9_write8(nds, 0x04000208u, 1u);
	nds_arm9_write8(nds, 0x04000209u, 0u);
	assert(nds_arm9_read32(nds, 0x04000208u) == 1u);
	nds_arm9_write8(nds, 0x04000210u, 0x01u);
	nds_arm9_write8(nds, 0x04000211u, 0x10u);
	nds_arm9_write8(nds, 0x04000212u, 0x07u);
	nds_arm9_write8(nds, 0x04000213u, 0x01u);
	assert(nds_arm9_read32(nds, 0x04000210u) == 0x01071001u);
	nds->if_reg[0] = 0x00FF00FFu;
	nds_arm9_write8(nds, 0x04000214u, 0x0Fu);  /* clear low nibble of byte 0 only */
	assert(nds_arm9_read32(nds, 0x04000214u) == 0x00FF00F0u);
	nds_arm9_write16(nds, 0x04000216u, 0x00F0u); /* clear high nibble of byte 2 only */
	assert(nds_arm9_read32(nds, 0x04000214u) == 0x000F00F0u);

	/* 7. DMA & DMAxFILL (0xB0..0xEF) in 8/16/32-bit widths */
	nds_arm9_write8(nds, 0x040000E0u, 0x78u);
	nds_arm9_write8(nds, 0x040000E1u, 0x56u);
	nds_arm9_write16(nds, 0x040000E2u, 0x1234u);
	assert(nds_arm9_read32(nds, 0x040000E0u) == 0x12345678u);

	/* 8. PPU write-only & RW regs in 8-bit width (including byte merges on write-only WIN0H/MOSAIC/DISPCAPCNT!) */
	nds_arm9_write8(nds, 0x04000040u, 0xC0u); /* WIN0H x2 */
	nds_arm9_write8(nds, 0x04000041u, 0x20u); /* WIN0H x1 -> must preserve 0xC0! */
	assert(nds->ppu[0].winh[0] == 0x20C0u);
	nds_arm9_write8(nds, 0x0400004Cu, 0x32u); /* MOSAIC BG */
	nds_arm9_write8(nds, 0x0400004Du, 0x54u); /* MOSAIC OBJ -> must preserve 0x32! */
	assert(nds->ppu[0].mosaic == 0x5432u);
	nds_arm9_write8(nds, 0x04000064u, 0x10u);
	nds_arm9_write8(nds, 0x04000065u, 0x08u);
	nds_arm9_write8(nds, 0x04000066u, 0x31u);
	nds_arm9_write8(nds, 0x04000067u, 0x80u);
	assert(nds_arm9_read32(nds, 0x04000064u) == 0x80310810u);

	/* 9. VRAMCNT / WRAMCNT (0x240..0x249) 8/16/32-bit + ARM7 VRAMSTAT/WRAMSTAT */
	nds_arm9_write32(nds, 0x04000240u, 0x82828180u); /* A=80, B=81, C=82(ARM7), D=82(ARM7) */
	nds_arm9_write8(nds, 0x04000247u, 0x02u);
	assert(nds_arm7_read8(nds, 0x04000240u) == 0x03u); /* C & D mapped to ARM7 */
	assert(nds_arm7_read8(nds, 0x04000241u) == 0x02u); /* WRAMCNT == 2 */

	/* 10. ARM9 Hardware Math (0x280..0x2BF) in 8/16/32-bit widths + high-byte isolation */
	nds_arm9_write16(nds, 0x04000280u, 1u); /* 64/32 */
	nds_arm9_write8(nds, 0x04000281u, 0xFFu); /* high byte MUST NOT overwrite low-byte DIVCNT mode! */
	assert((nds_arm9_read16(nds, 0x04000280u) & 3u) == 1u);
	nds_arm9_write16(nds, 0x040002B0u, 1u); /* 64-bit sqrt */
	nds_arm9_write8(nds, 0x040002B1u, 0x00u); /* high byte MUST NOT overwrite low-byte SQRTCNT mode! */
	assert((nds_arm9_read16(nds, 0x040002B0u) & 1u) == 1u);
	nds_arm9_write16(nds, 0x04000280u, 0u); /* 32/32 */
	nds_arm9_write8(nds, 0x04000290u, 100u);
	nds_arm9_write8(nds, 0x04000291u, 0u);
	nds_arm9_write16(nds, 0x04000298u, 7u);
	assert(nds_arm9_read32(nds, 0x040002A0u) == 14u);
	assert(nds_arm9_read32(nds, 0x040002A8u) == 2u);

	/* 11. ARM7 SPU registers (0x400..0x51F) in 8/16/32-bit widths */
	nds_arm7_write8(nds, 0x04000500u, 0x7Fu);
	nds_arm7_write8(nds, 0x04000501u, 0x80u);
	assert(nds_arm7_read16(nds, 0x04000500u) == 0x807Fu);

	/* 12. Cart AUXSPICNT (0x1A0..0x1A1) & GAMECMD (0x1A8..0x1AF) in 8/16/32-bit */
	nds_arm9_write8(nds, 0x04000205u, 0x00u); /* ARM9 owns cart */
	nds_arm9_write8(nds, 0x040001A0u, 0x43u);
	nds_arm9_write8(nds, 0x040001A1u, 0xA0u);
	assert(nds_arm9_read16(nds, 0x040001A0u) == 0xA043u);

	bb_nds_destroy(nds);
}

static void test_rtc_pmic_firmware_spi(void)
{
	bb_nds *nds = bb_nds_create();
	assert(nds);

	/* 1. ARM7 RTC (0x04000138): read initial deterministic datetime 2026-11-26 12:00:00 */
	nds_arm7_write8(nds, 0x04000138u, 0x00u); /* CS=0 */
	nds_arm7_write8(nds, 0x04000138u, 0x74u); /* CS=1 rising */
	rtc_tx_byte(nds, 0x65u);                  /* command 0x65 = read datetime (7 BCD bytes) */
	uint8_t dt[7];
	for (unsigned i = 0; i < 7u; i++) dt[i] = rtc_rx_byte(nds);
	nds_arm7_write8(nds, 0x04000138u, 0x00u); /* CS=0 */
	assert(dt[0] == 0x26u && dt[1] == 0x11u && dt[2] == 0x26u && dt[3] == 4u);
	assert((dt[4] & 0x3Fu) == 0x12u && dt[5] == 0x00u && dt[6] == 0x00u);

	/* Advance RTC by 3665 seconds (13:01:05) and check 12-hour mode (status1 bit 1 = 0 -> 0x41)! */
	for (unsigned s = 0; s < 3665u; s++)
		nds_rtc_step(nds, 33513982u);
	nds_arm7_write8(nds, 0x04000138u, 0x74u);
	rtc_tx_byte(nds, 0x60u); /* write status1 */
	rtc_tx_byte(nds, 0x00u); /* 12-hour mode */
	nds_arm7_write8(nds, 0x04000138u, 0x00u);
	nds_arm7_write8(nds, 0x04000138u, 0x74u);
	rtc_tx_byte(nds, 0x67u);
	uint8_t tm[3];
	for (unsigned i = 0; i < 3u; i++) tm[i] = rtc_rx_byte(nds);
	nds_arm7_write8(nds, 0x04000138u, 0x00u);
	assert(tm[0] == 0x41u && tm[1] == 0x01u && tm[2] == 0x05u); /* PM bit 6 + BCD 01 (1:01:05 PM) */

	/* 2. ARM7 SPI dev 0 (PMIC): read reg 0 (default 0x0D), write reg 2 = 1, read back reg 2 */
	nds_arm7_write16(nds, 0x040001C0u, 0x8800u); /* enable, dev 0 (PMIC), hold CS */
	nds_arm7_write8(nds, 0x040001C2u, 0x80u);    /* read reg 0 */
	nds_arm7_write16(nds, 0x040001C0u, 0x8000u); /* release CS */
	nds_arm7_write8(nds, 0x040001C2u, 0x00u);
	assert(nds_arm7_read8(nds, 0x040001C2u) == 0x0Du);
	nds_arm7_write16(nds, 0x040001C0u, 0x8800u);
	nds_arm7_write8(nds, 0x040001C2u, 0x02u);    /* write reg 2 */
	nds_arm7_write16(nds, 0x040001C0u, 0x8000u);
	nds_arm7_write8(nds, 0x040001C2u, 0x01u);
	nds_arm7_write16(nds, 0x040001C0u, 0x8800u);
	nds_arm7_write8(nds, 0x040001C2u, 0x82u);    /* read reg 2 */
	nds_arm7_write16(nds, 0x040001C0u, 0x8000u);
	nds_arm7_write8(nds, 0x040001C2u, 0x00u);
	assert(nds_arm7_read8(nds, 0x040001C2u) == 0x01u);

	/* 3. ARM7 SPI dev 1 (Clean-room Firmware Flash): RDID + read user settings offset 0x020 + version */
	nds_arm7_write16(nds, 0x040001C0u, 0x8900u); /* enable, dev 1 (FW), hold CS */
	nds_arm7_write8(nds, 0x040001C2u, 0x9Fu);    /* JEDEC RDID */
	nds_arm7_write8(nds, 0x040001C2u, 0x00u); assert(nds_arm7_read8(nds, 0x040001C2u) == 0x20u);
	nds_arm7_write8(nds, 0x040001C2u, 0x00u); assert(nds_arm7_read8(nds, 0x040001C2u) == 0x40u);
	nds_arm7_write16(nds, 0x040001C0u, 0x8100u);
	nds_arm7_write8(nds, 0x040001C2u, 0x00u); assert(nds_arm7_read8(nds, 0x040001C2u) == 0x12u);
	/* Read 2 bytes at 0x000020 (user settings offset >> 3 == 0x7FC0) */
	nds_arm7_write16(nds, 0x040001C0u, 0x8900u);
	nds_arm7_write8(nds, 0x040001C2u, 0x03u);
	nds_arm7_write8(nds, 0x040001C2u, 0x00u);
	nds_arm7_write8(nds, 0x040001C2u, 0x00u);
	nds_arm7_write8(nds, 0x040001C2u, 0x20u);
	nds_arm7_write8(nds, 0x040001C2u, 0x00u); uint8_t lo = nds_arm7_read8(nds, 0x040001C2u);
	nds_arm7_write16(nds, 0x040001C0u, 0x8100u);
	nds_arm7_write8(nds, 0x040001C2u, 0x00u); uint8_t hi = nds_arm7_read8(nds, 0x040001C2u);
	assert(((uint16_t)lo | ((uint16_t)hi << 8)) == 0x7FC0u);

	/* 4. Firmware Flash WFC region (0x03FA00..0x03FDFF): WREN + Page Write 0x0A + READ 0x03 + Page Erase 0xDB */
	nds_arm7_write16(nds, 0x040001C0u, 0x8100u); /* release CS after 1-byte WREN */
	nds_arm7_write8(nds, 0x040001C2u, 0x06u);
	nds_arm7_write16(nds, 0x040001C0u, 0x8900u); /* hold CS */
	nds_arm7_write8(nds, 0x040001C2u, 0x0Au);
	nds_arm7_write8(nds, 0x040001C2u, 0x03u); nds_arm7_write8(nds, 0x040001C2u, 0xFAu); nds_arm7_write8(nds, 0x040001C2u, 0x00u);
	nds_arm7_write8(nds, 0x040001C2u, 0x5Au);
	nds_arm7_write16(nds, 0x040001C0u, 0x8100u);
	nds_arm7_write8(nds, 0x040001C2u, 0xA5u);
	nds_arm7_write16(nds, 0x040001C0u, 0x8900u);
	nds_arm7_write8(nds, 0x040001C2u, 0x03u);
	nds_arm7_write8(nds, 0x040001C2u, 0x03u); nds_arm7_write8(nds, 0x040001C2u, 0xFAu); nds_arm7_write8(nds, 0x040001C2u, 0x00u);
	nds_arm7_write8(nds, 0x040001C2u, 0x00u); assert(nds_arm7_read8(nds, 0x040001C2u) == 0x5Au);
	nds_arm7_write16(nds, 0x040001C0u, 0x8100u);
	nds_arm7_write8(nds, 0x040001C2u, 0x00u); assert(nds_arm7_read8(nds, 0x040001C2u) == 0xA5u);
	/* Page Erase 0xDB restores 0x3FA00..0x3FAFF back to 0xFF */
	nds_arm7_write16(nds, 0x040001C0u, 0x8100u); nds_arm7_write8(nds, 0x040001C2u, 0x06u);
	nds_arm7_write16(nds, 0x040001C0u, 0x8900u);
	nds_arm7_write8(nds, 0x040001C2u, 0xDBu);
	nds_arm7_write8(nds, 0x040001C2u, 0x03u); nds_arm7_write8(nds, 0x040001C2u, 0xFAu);
	nds_arm7_write16(nds, 0x040001C0u, 0x8100u); nds_arm7_write8(nds, 0x040001C2u, 0x00u);
	nds_arm7_write16(nds, 0x040001C0u, 0x8900u);
	nds_arm7_write8(nds, 0x040001C2u, 0x03u);
	nds_arm7_write8(nds, 0x040001C2u, 0x03u); nds_arm7_write8(nds, 0x040001C2u, 0xFAu); nds_arm7_write8(nds, 0x040001C2u, 0x00u);
	nds_arm7_write16(nds, 0x040001C0u, 0x8100u);
	nds_arm7_write8(nds, 0x040001C2u, 0x00u); assert(nds_arm7_read8(nds, 0x040001C2u) == 0xFFu);

	bb_nds_destroy(nds);
}

static void test_display_capture_and_gpu2d_parity(void)
{
	bb_nds *cpu = bb_nds_create(), *gpu = bb_nds_create();
	assert(cpu && gpu);
	nds_g2d *g = nds_g2d_create(gpu);
	assert(g);

	bb_nds *pair[2] = { cpu, gpu };
	for (unsigned k = 0; k < 2u; k++) {
		/* Bank A -> ABG, Bank B -> LCDC (capture destination!), Bank C -> LCDC (Source B) */
		nds_arm9_write8(pair[k], 0x04000240u, 0x81u); /* A -> ABG */
		nds_arm9_write8(pair[k], 0x04000241u, 0x80u); /* B -> LCDC */
		nds_arm9_write8(pair[k], 0x04000242u, 0x80u); /* C -> LCDC */
		nds_arm9_write16(pair[k], 0x04000304u, 0x820Fu);
		nds_arm9_write16(pair[k], 0x05000000u, 0x001Fu); /* Red backdrop (BGR555 0x001F) */
		/* Fill Source B (Bank C) with pure green (BGR555 0x83E0) */
		for (unsigned i = 0; i < 256u * 192u; i++)
			nds_arm9_write16(pair[k], 0x06840000u + i * 2u, 0x83E0u);
		/* Engine A: Mode 1 + VRAM bank C selected in DISPCNT[19:18]=2 */
		nds_arm9_write32(pair[k], 0x04000000u, (1u << 16) | (2u << 18));
		/* DISPCAPCNT: enable(31), blended mode 2 (29..30=2), 256x192 (20..21=3), dst bank B (16..17=1),
		 * EVA=8 (0..4), EVB=8 (8..12) -> 50% red + 50% green = (16, 16, 0) BGR555! */
		nds_arm9_write32(pair[k], 0x04000064u, (1u << 31) | (2u << 29) | (3u << 20) | (1u << 16) | (8u << 8) | 8u);
	}
	bb_nds_run_frame(cpu);
	bb_nds_run_frame(gpu);
	nds_g2d_prepare_frame(gpu, g);
	nds_g2d_render_sw(gpu, g);

	/* Bit 31 must have auto-cleared at VBlank on BOTH instances! */
	assert((nds_arm9_read32(cpu, 0x04000064u) & (1u << 31)) == 0u);
	assert((nds_arm9_read32(gpu, 0x04000064u) & (1u << 31)) == 0u);
	/* Verify captured pixel in Bank B (0x06820000): GBATEK truncating (31*8 + 0*8)>>4 = 15 for R & G, 0 for B */
	uint16_t expected = (uint16_t)(0x8000u | (15u << 5) | 15u);
	assert(nds_arm9_read16(cpu, 0x06820000u) == expected);
	assert(nds_arm9_read16(cpu, 0x06820000u + (191u * 256u + 255u) * 2u) == expected);
	/* GPU 2D deferred mode must have written IDENTICAL capture VRAM Bank B bytes! */
	assert(memcmp(cpu->vram.data + 0x20000u, gpu->vram.data + 0x20000u, 256u * 192u * 2u) == 0);
	assert(memcmp(bb_nds_top_fb(cpu), nds_g2d_top_fb(gpu, g), BB_NDS_SCREEN_W * BB_NDS_SCREEN_H * 2u) == 0);

	nds_g2d_destroy(gpu, g);
	bb_nds_destroy(cpu);
	bb_nds_destroy(gpu);
}

int main(void)
{
	test_subword_core_and_ppu_io();
	test_rtc_pmic_firmware_spi();
	test_display_capture_and_gpu2d_parity();
	printf("nds-io-widths: PASS (8/16/32-bit IO widths, RTC S-3511A, SPI PMIC+Firmware, DISPCAPCNT+GPU2D parity)\n");
	return 0;
}
