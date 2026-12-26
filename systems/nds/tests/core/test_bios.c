/* Host tests for NDS HLE BIOS SWIs, BIOS IRQ vector stubs, IntrWait/VBlankIntrWait, and direct boot.
 * GPL-2.0-or-later. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "nds_header.h"
#include "nds_internal.h"

static void call_swi9(bb_nds *nds, unsigned num)
{
	assert(nds_bios_swi9(nds, &nds->arm9, num << 16));
}

static void test_math_copy_crc(bb_nds *nds)
{
	/* SWI 0x09 Div */
	nds->arm9.r[0] = (uint32_t)-123; nds->arm9.r[1] = 10;
	call_swi9(nds, 0x09);
	assert((int32_t)nds->arm9.r[0] == -12 && (int32_t)nds->arm9.r[1] == -3 && nds->arm9.r[3] == 12);

	/* SWI 0x0D Sqrt */
	nds->arm9.r[0] = 65535u;
	call_swi9(nds, 0x0D);
	assert(nds->arm9.r[0] == 255u);

	/* SWI 0x0B CpuSet: 16-bit fill and 32-bit copy */
	nds_arm9_write16(nds, 0x02000000, 0xBEEF);
	nds->arm9.r[0] = 0x02000000; nds->arm9.r[1] = 0x02000100; nds->arm9.r[2] = (1u << 24) | 8u;
	call_swi9(nds, 0x0B);
	for (uint32_t i = 0; i < 8; i++) assert(nds_arm9_read16(nds, 0x02000100 + i * 2) == 0xBEEF);

	/* SWI 0x0C CpuFastSet: rounds count up to multiple of 8 words */
	nds_arm9_write32(nds, 0x02000010, 0x12345678u);
	nds->arm9.r[0] = 0x02000010; nds->arm9.r[1] = 0x02000200; nds->arm9.r[2] = (1u << 24) | 3u;
	call_swi9(nds, 0x0C);
	for (uint32_t i = 0; i < 8; i++) assert(nds_arm9_read32(nds, 0x02000200 + i * 4) == 0x12345678u);

	/* SWI 0x0E GetCRC16: standard check "123456789" -> 0x4B37 */
	const char *s = "123456789";
	for (uint32_t i = 0; i < 9; i++) nds_arm9_write8(nds, 0x02000300 + i, (uint8_t)s[i]);
	nds->arm9.r[0] = 0xFFFF; nds->arm9.r[1] = 0x02000300; nds->arm9.r[2] = 9;
	call_swi9(nds, 0x0E);
	assert(nds->arm9.r[0] == 0x4B37u);
}

static void test_decompression(bb_nds *nds)
{
	/* SWI 0x10 BitUnPack: 1bpp -> 4bpp with offset +2, zero_data_flag=0 */
	nds_arm9_write8(nds, 0x02001000, 0xA5);   /* bits: 1,0,1,0,0,1,0,1 -> nibbles 3,0,3,0,0,3,0,3 */
	nds_arm9_write16(nds, 0x02001010, 1);     /* src len = 1 */
	nds_arm9_write8(nds, 0x02001012, 1);      /* src width = 1 */
	nds_arm9_write8(nds, 0x02001013, 4);      /* dst width = 4 */
	nds_arm9_write32(nds, 0x02001014, 2);     /* offset = 2, zero flag = 0 */
	nds->arm9.r[0] = 0x02001000; nds->arm9.r[1] = 0x02001100; nds->arm9.r[2] = 0x02001010;
	call_swi9(nds, 0x10);
	assert(nds_arm9_read32(nds, 0x02001100) == 0x30300303u);

	/* SWI 0x11 LZ77UnCompWram and SWI 0x12 LZ77UnCompVram (includes disp=1 RLE from odd byte!) */
	/* Uncompressed: "ABBBBB" (6 bytes): literal 'A', literal 'B', back-ref len=4 disp=1 (copies 'B' 4 times) */
	const uint8_t lz[] = { 0x10, 0x06, 0x00, 0x00, 0x20, 'A', 'B', 0x10, 0x00 };
	for (unsigned i = 0; i < sizeof(lz); i++) nds_arm9_write8(nds, 0x02002000 + i, lz[i]);
	nds->arm9.r[0] = 0x02002000; nds->arm9.r[1] = 0x02002100;
	call_swi9(nds, 0x11);
	assert(memcmp(nds->main_ram + 0x2100, "ABBBBB", 6) == 0);

	/* Test LZ77UnCompVram into actual LCDC VRAM (where 8-bit writes are ignored!) */
	nds_arm9_write8(nds, 0x04000240, 0x80);   /* Bank A -> LCDC 0x06800000 */
	nds->arm9.r[0] = 0x02002000; nds->arm9.r[1] = 0x06800000;
	call_swi9(nds, 0x12);
	assert(nds_arm9_read16(nds, 0x06800000) == (uint16_t)('A' | ('B' << 8)));
	assert(nds_arm9_read16(nds, 0x06800002) == (uint16_t)('B' | ('B' << 8)));
	assert(nds_arm9_read16(nds, 0x06800004) == (uint16_t)('B' | ('B' << 8)));

	/* SWI 0x14 RLUnCompWram & 0x15 RLUnCompVram: raw 2 bytes "XY", then run of 5 'Z's */
	const uint8_t rl[] = { 0x30, 0x07, 0x00, 0x00, 0x01, 'X', 'Y', 0x82, 'Z' };
	for (unsigned i = 0; i < sizeof(rl); i++) nds_arm9_write8(nds, 0x02002200 + i, rl[i]);
	nds->arm9.r[0] = 0x02002200; nds->arm9.r[1] = 0x02002300;
	call_swi9(nds, 0x14);
	assert(memcmp(nds->main_ram + 0x2300, "XYZZZZZ", 7) == 0);
	nds->arm9.r[0] = 0x02002200; nds->arm9.r[1] = 0x06800100;
	call_swi9(nds, 0x15);
	assert(nds_arm9_read16(nds, 0x06800100) == (uint16_t)('X' | ('Y' << 8)));
	assert(nds_arm9_read16(nds, 0x06800102) == (uint16_t)('Z' | ('Z' << 8)));
	assert(nds_arm9_read8(nds, 0x06800106) == 'Z');

	/* SWI 0x13 HuffUnComp (8-bit symbols: root has left leaf=0xAA, right leaf=0x55) */
	/* Header: 0x28 (type 2, 8-bit), size=4. Tree size byte=1 -> (1+1)*2=4 bytes: [size=1, root=0xC0, 0xAA, 0x55].
	 * Bits (MSB first): 0,1,0,1 -> 0x50000000 -> output bytes AA, 55, AA, 55 -> word 0x55AA55AA. */
	const uint8_t huff[] = { 0x28, 0x04, 0x00, 0x00, 0x01, 0xC0, 0xAA, 0x55, 0x00, 0x00, 0x00, 0x50 };
	for (unsigned i = 0; i < sizeof(huff); i++) nds_arm9_write8(nds, 0x02002400 + i, huff[i]);
	nds->arm9.r[0] = 0x02002400; nds->arm9.r[1] = 0x02002500;
	call_swi9(nds, 0x13);
	assert(nds_arm9_read32(nds, 0x02002500) == 0x55AA55AAu);

	/* SWI 0x16 Diff8bitUnFilter: diffs [10, 5, 251(-5), 3] -> [10, 15, 10, 13] */
	const uint8_t diff8[] = { 0x81, 0x04, 0x00, 0x00, 10, 5, 251, 3 };
	for (unsigned i = 0; i < sizeof(diff8); i++) nds_arm9_write8(nds, 0x02002600 + i, diff8[i]);
	nds->arm9.r[0] = 0x02002600; nds->arm9.r[1] = 0x02002700;
	call_swi9(nds, 0x16);
	assert(nds_arm9_read8(nds, 0x02002700) == 10 && nds_arm9_read8(nds, 0x02002701) == 15
	    && nds_arm9_read8(nds, 0x02002702) == 10 && nds_arm9_read8(nds, 0x02002703) == 13);
}

static void test_direct_boot_and_vblank_intrwait(bb_nds *nds)
{
	/* Build a tiny valid NDS ROM where ARM9 installs a VBlank IRQ handler, enables VBlank IRQ,
	 * calls SWI 0x05 (VBlankIntrWait) twice, and writes a frame counter to 0x02100000;
	 * ARM7 installs a VBlank IRQ handler and increments 0x02100004 via VBlankIntrWait too! */
	uint8_t rom[0x1000];
	memset(rom, 0, sizeof(rom));
	memcpy(rom, "BIOSTEST", 8);
	memcpy(rom + 0x0C, "BTST", 4);
	nds_wr32(rom + 0x20, 0x200); nds_wr32(rom + 0x24, 0x02000000);
	nds_wr32(rom + 0x28, 0x02000000); nds_wr32(rom + 0x2C, 0x100);
	nds_wr32(rom + 0x30, 0x400); nds_wr32(rom + 0x34, 0x02380000);
	nds_wr32(rom + 0x38, 0x02380000); nds_wr32(rom + 0x3C, 0x100);
	nds_wr32(rom + 0x80, sizeof(rom)); nds_wr32(rom + 0x84, 0x200);
	nds_wr16(rom + 0x15E, bb_nds_crc16(rom, 0x15E));

	/* ARM9 code at 0x02000000 (ROM 0x200):
	 *   00: ldr r0, [pc, #0x40]  ; 0x027C3FFC (DTCM IRQ vector)
	 *   04: ldr r1, [pc, #0x40]  ; 0x02000060 (handler addr)
	 *   08: str r1, [r0]
	 *   0C: mov r0, #0x04000000
	 *   10: mov r1, #8           ; DISPSTAT VBlank IRQ enable
	 *   14: strh r1, [r0, #4]
	 *   18: mov r1, #1           ; IE = VBlank
	 *   1C: str r1, [r0, #0x210]
	 *   20: str r1, [r0, #0x208] ; IME = 1
	 *   24: mov r4, #0
	 *   28: swi 0x050000         ; VBlankIntrWait
	 *   2C: add r4, r4, #1
	 *   30: ldr r5, [pc, #0x18]  ; 0x02100000
	 *   34: str r4, [r5]
	 *   38: b 0x28
	 *   48: .word 0x027C3FFC
	 *   4C: .word 0x02000060
	 *   50: .word 0x02100000
	 * Handler at 0x02000060 (r0 = 0x027C4000 from BIOS stub!):
	 *   60: mov r1, #0x04000000
	 *   64: ldr r2, [r1, #0x214] ; read IF
	 *   68: str r2, [r1, #0x214] ; ack IF
	 *   6C: ldr r3, [r0, #-8]    ; BIOS_INTR_FLAGS at DTCM_top - 8
	 *   70: orr r3, r3, r2
	 *   74: str r3, [r0, #-8]
	 *   78: bx lr
	 */
	const uint32_t a9[] = {
		0xE59F0040u, 0xE59F1040u, 0xE5801000u, 0xE3A00301u,
		0xE3A01008u, 0xE1C010B4u, 0xE3A01001u, 0xE5801210u,
		0xE5801208u, 0xE3A04000u, 0xEF050000u, 0xE2844001u,
		0xE59F5018u, 0xE5854000u, 0xEAFFFFFAu, 0xE1A00000u,
		0xE1A00000u, 0xE1A00000u, 0x03003FFCu, 0x02000060u,
		0x02100000u, 0x00000000u, 0x00000000u, 0x00000000u,
		/* 0x60: IRQ handler */
		0xE3A01301u, 0xE5912214u, 0xE5812214u, 0xE5103008u,
		0xE1833002u, 0xE5003008u, 0xE12FFF1Eu
	};
	for (unsigned i = 0; i < sizeof(a9) / 4; i++) nds_wr32(rom + 0x200 + i * 4, a9[i]);

	/* ARM7 code at 0x02380000 (ROM 0x400): same logic, vector at 0x0380FFFC, output at 0x02100004. */
	const uint32_t a7[] = {
		0xE59F0040u, 0xE59F1040u, 0xE5801000u, 0xE3A00301u,
		0xE3A01008u, 0xE1C010B4u, 0xE3A01001u, 0xE5801210u,
		0xE5801208u, 0xE3A04000u, 0xEF050000u, 0xE2844001u,
		0xE59F5018u, 0xE5854000u, 0xEAFFFFFAu, 0xE1A00000u,
		0xE1A00000u, 0xE1A00000u, 0x0380FFFCu, 0x02380060u,
		0x02100004u, 0x00000000u, 0x00000000u, 0x00000000u,
		/* 0x60: IRQ handler (r0 = 0x04000000 from ARM7 BIOS stub!) */
		0xE5902214u, 0xE5802214u, 0xE5103008u, 0xE1833002u,
		0xE5003008u, 0xE12FFF1Eu
	};
	for (unsigned i = 0; i < sizeof(a7) / 4; i++) nds_wr32(rom + 0x400 + i * 4, a7[i]);

	assert(bb_nds_load_rom(nds, rom, sizeof(rom)));
	/* Check direct boot memory artifacts including 1-based GBATEK touch calibration at 0x027FFC80. */
	assert(memcmp(nds->main_ram + 0x3FFE00, "BIOSTEST", 8) == 0);
	assert(nds_rd16(nds->main_ram + 0x3FFC80) == 5);   /* user settings version */
	assert(nds_rd16(nds->main_ram + 0x3FFCF2) == bb_nds_crc16(nds->main_ram + 0x3FFC80, 0x70));
	{
		const uint8_t *us = nds->main_ram + 0x3FFC80u;
		int ax1 = (int)nds_rd16(us + 0x58u), ay1 = (int)nds_rd16(us + 0x5Au);
		int sx1 = (int)us[0x5Cu], sy1 = (int)us[0x5Du];
		int ax2 = (int)nds_rd16(us + 0x5Eu), ay2 = (int)nds_rd16(us + 0x60u);
		int sx2 = (int)us[0x62u], sy2 = (int)us[0x63u];
		static const int pts[][2] = { {0,0}, {255,0}, {0,191}, {255,191}, {128,96}, {120,80} };
		for (unsigned p = 0; p < sizeof(pts) / sizeof(pts[0]); p++) {
			int gx = ((pts[p][0] << 4) - ax1) * (sx2 - sx1) / (ax2 - ax1) + (sx1 - 1);
			int gy = ((pts[p][1] << 4) - ay1) * (sy2 - sy1) / (ay2 - ay1) + (sy1 - 1);
			assert(gx == pts[p][0] && gy == pts[p][1]);
		}
	}

	/* Run 5 frames: both ARM9 and ARM7 should wake once per VBlank and reach 5! */
	for (int f = 0; f < 5; f++) bb_nds_run_frame(nds);
	assert(bb_nds_read_main_ram32(nds, 0x100000) == 5);
	assert(bb_nds_read_main_ram32(nds, 0x100004) == 5);
}

static void test_arm7_sound_tables(bb_nds *nds)
{
	/* GBATEK ARM7 BIOS SWI 1Ah (GetSineTable), 1Bh (GetPitchTable), 1Ch (GetVolumeTable). */
	nds->arm7.cpsr = BB_MODE_SYS;
	nds->arm7.r[0] = 0u;   nds_bios_swi7(nds, &nds->arm7, 0x1Au << 16); assert(nds->arm7.r[0] == 0x0000u);
	nds->arm7.r[0] = 32u;  nds_bios_swi7(nds, &nds->arm7, 0x1Au << 16); assert(nds->arm7.r[0] == 0x5A82u);
	nds->arm7.r[0] = 63u;  nds_bios_swi7(nds, &nds->arm7, 0x1Au << 16); assert(nds->arm7.r[0] == 0x7FF5u);

	nds->arm7.r[0] = 0u;   nds_bios_swi7(nds, &nds->arm7, 0x1Bu << 16); assert(nds->arm7.r[0] == 0x0000u);
	nds->arm7.r[0] = 384u; nds_bios_swi7(nds, &nds->arm7, 0x1Bu << 16); assert(nds->arm7.r[0] == 0x6A0Au);
	nds->arm7.r[0] = 767u; nds_bios_swi7(nds, &nds->arm7, 0x1Bu << 16); assert(nds->arm7.r[0] == 0xFF8Au);

	nds->arm7.r[0] = 0u;   nds_bios_swi7(nds, &nds->arm7, 0x1Cu << 16); assert(nds->arm7.r[0] == 0u);
	nds->arm7.r[0] = 663u; nds_bios_swi7(nds, &nds->arm7, 0x1Cu << 16); assert(nds->arm7.r[0] == 64u);
	nds->arm7.r[0] = 723u; nds_bios_swi7(nds, &nds->arm7, 0x1Cu << 16); assert(nds->arm7.r[0] == 127u);
}

int main(void)
{
	bb_nds *nds = bb_nds_create();
	assert(nds);
	test_math_copy_crc(nds);
	test_decompression(nds);
	test_direct_boot_and_vblank_intrwait(nds);
	test_arm7_sound_tables(nds);
	bb_nds_destroy(nds);
	puts("nds: HLE BIOS SWIs, IRQ stubs and direct boot tests PASS");
	return 0;
}
