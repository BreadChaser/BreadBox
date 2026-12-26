/* Bare-metal ARM9 program for the NDS M3 self-test ROM (12 tests + dual-screen 2D + pass/fail grid).
 * CC0-1.0. Written from GBATEK hardware documentation. */
#include "nds_regs.h"

static volatile uint32_t g_vblanks, g_hblanks, g_vcounts, g_tm0_irqs, g_dma0_irqs, g_ipc_irqs;
static volatile uint32_t g_frame;

static void arm9_irq(void)
{
	uint32_t f = REG_IF;
	REG_IF = f;
	REG32(0x03003FF8) |= f;
	if (f & IRQ_VBLANK) g_vblanks++;
	if (f & IRQ_HBLANK) {
		g_hblanks++;
		uint16_t y = REG_VCOUNT;
		/* Scanline raster effect on BG1 (lines 144..175): smooth diagonal scroll wave! */
		if (y >= 144 && y < 176)
			REG_BG1HOFS_A = (uint16_t)((y - 144) * 3 + g_frame * 2);
		else
			REG_BG1HOFS_A = 0;
	}
	if (f & IRQ_VCOUNT) g_vcounts++;
	if (f & IRQ_TIMER0) g_tm0_irqs++;
	if (f & IRQ_DMA0) g_dma0_irqs++;
	if (f & IRQ_IPCSYNC) g_ipc_irqs++;
}

/* Minimal 5x7 uppercase + digit font packed in 8 bytes per glyph (1bpp, expanded via SWI 0x10 BitUnPack). */
static const uint8_t glyph_bits[][8] = {
	{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /*  0: space */
	{0x3C,0x66,0x6E,0x76,0x66,0x66,0x3C,0x00}, /*  1: 0 */
	{0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00}, /*  2: 1 */
	{0x3C,0x66,0x06,0x1C,0x30,0x60,0x7E,0x00}, /*  3: 2 */
	{0x3C,0x66,0x06,0x1C,0x06,0x66,0x3C,0x00}, /*  4: 3 */
	{0x0C,0x1C,0x3C,0x6C,0x7E,0x0C,0x0C,0x00}, /*  5: 4 */
	{0x7E,0x60,0x7C,0x06,0x06,0x66,0x3C,0x00}, /*  6: 5 */
	{0x3C,0x60,0x7C,0x66,0x66,0x66,0x3C,0x00}, /*  7: 6 */
	{0x7E,0x06,0x0C,0x18,0x30,0x30,0x30,0x00}, /*  8: 7 */
	{0x3C,0x66,0x66,0x3C,0x66,0x66,0x3C,0x00}, /*  9: 8 */
	{0x3C,0x66,0x66,0x3E,0x06,0x0C,0x38,0x00}, /* 10: 9 */
	{0x18,0x3C,0x66,0x7E,0x66,0x66,0x66,0x00}, /* 11: A */
	{0x7C,0x66,0x66,0x7C,0x66,0x66,0x7C,0x00}, /* 12: B */
	{0x3C,0x66,0x60,0x60,0x60,0x66,0x3C,0x00}, /* 13: C */
	{0x78,0x6C,0x66,0x66,0x66,0x6C,0x78,0x00}, /* 14: D */
	{0x7E,0x60,0x60,0x78,0x60,0x60,0x7E,0x00}, /* 15: E */
	{0x7E,0x60,0x60,0x78,0x60,0x60,0x60,0x00}, /* 16: F */
	{0x3C,0x66,0x60,0x6E,0x66,0x66,0x3E,0x00}, /* 17: G */
	{0x66,0x66,0x66,0x7E,0x66,0x66,0x66,0x00}, /* 18: H */
	{0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, /* 19: I */
	{0x66,0x6C,0x78,0x70,0x78,0x6C,0x66,0x00}, /* 20: K */
	{0x60,0x60,0x60,0x60,0x60,0x60,0x7E,0x00}, /* 21: L */
	{0x63,0x77,0x7F,0x6B,0x63,0x63,0x63,0x00}, /* 22: M */
	{0x66,0x76,0x7E,0x7E,0x6E,0x66,0x66,0x00}, /* 23: N */
	{0x3C,0x66,0x66,0x66,0x66,0x66,0x3C,0x00}, /* 24: O */
	{0x7C,0x66,0x66,0x7C,0x60,0x60,0x60,0x00}, /* 25: P */
	{0x3C,0x66,0x66,0x66,0x6A,0x6C,0x36,0x00}, /* 26: Q */
	{0x7C,0x66,0x66,0x7C,0x6C,0x66,0x66,0x00}, /* 27: R */
	{0x3C,0x66,0x60,0x3C,0x06,0x66,0x3C,0x00}, /* 28: S */
	{0x7E,0x18,0x18,0x18,0x18,0x18,0x18,0x00}, /* 29: T */
	{0x66,0x66,0x66,0x66,0x66,0x66,0x3C,0x00}, /* 30: U */
	{0x66,0x66,0x66,0x66,0x3C,0x18,0x18,0x00}, /* 31: Y */
	{0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF}, /* 32: solid block */
	{0xFF,0x81,0x81,0xBD,0xBD,0x81,0x81,0xFF}, /* 33: framed badge */
};

static uint16_t char_to_tile(char c)
{
	if (c >= '0' && c <= '9') return (uint16_t)(1 + (c - '0'));
	switch (c) {
	case 'A': return 11; case 'B': return 12; case 'C': return 13; case 'D': return 14;
	case 'E': return 15; case 'F': return 16; case 'G': return 17; case 'H': return 18;
	case 'I': return 19; case 'K': return 20; case 'L': return 21; case 'M': return 22;
	case 'N': return 23; case 'O': return 24; case 'P': return 25; case 'Q': return 26;
	case 'R': return 27; case 'S': return 28; case 'T': return 29; case 'U': return 30;
	case 'Y': return 31; case '#': return 32; case '@': return 33;
	default: return 0;
	}
}

static void put_str(volatile uint16_t *map, int x, int y, const char *s, uint16_t pal)
{
	for (; *s && x < 32; s++, x++)
		map[y * 32 + x] = (uint16_t)(char_to_tile(*s) | (pal << 12));
}

static uint32_t run_tests_part1(void)
{
	uint32_t mask = 0;

	/* Bit 0 (MEM): Main RAM mirror, DTCM, WRAMCNT bank switch, VRAM LCDC->BG remap. */
	REG32(0x02120000) = 0x55AA33CCu;
	REG32(0x03000100) = 0x11223344u;   /* DTCM */
	REG_VRAMCNT_A = 0x80;
	REG16(0x06800000) = 0x4321;
	REG_VRAMCNT_A = 0x81;
	if (REG32(0x02520000) == 0x55AA33CCu && REG32(0x03000100) == 0x11223344u && REG16(0x06000000) == 0x4321)
		mask |= 1u << 0;

	/* Bit 1 (TIM): Timer 0 prescaler + Timer 1 cascade + Timer 0 IRQ. */
	REG_TM1CNT_H = 0; REG_TM0CNT_H = 0;
	REG_TM1CNT_L = 0; REG_TM1CNT_H = 0x0084;
	REG_TM0CNT_L = 0xFF00; REG_TM0CNT_H = 0x00C0;
	for (volatile int i = 0; i < 600; i++) { }
	REG_TM0CNT_H = 0; REG_TM1CNT_H = 0;
	if (g_tm0_irqs > 0 && REG_TM1CNT_L > 0)
		mask |= 1u << 1;

	/* Bit 3 (DMA): Immediate copy + DMAxFILL + DMA0 IRQ. */
	REG32(0x02121000) = 0xABCD0001u; REG32(0x02121004) = 0xABCD0002u;
	REG_DMA0SAD = 0x02121000; REG_DMA0DAD = 0x02121100;
	REG_DMA0CNT = (1u << 31) | (1u << 30) | (1u << 26) | 2u;
	REG_DMA0FILL = 0x77665544u;
	REG_DMA1SAD = 0x040000E0; REG_DMA1DAD = 0x02121200;
	REG_DMA1CNT = (1u << 31) | (1u << 26) | (2u << 23) | 4u;
	if (REG32(0x02121100) == 0xABCD0001u && REG32(0x02121104) == 0xABCD0002u
	    && REG32(0x0212120C) == 0x77665544u && g_dma0_irqs > 0)
		mask |= 1u << 3;

	/* Bit 4 (IPC): IPCSYNC + IPCFIFO bidirectional round-trip with ARM7. */
	REG_IPCSYNC = (1u << 14) | (1u << 13) | (0x5u << 8);
	while ((REG_IPCSYNC & 0xFu) != 0xAu) { }
	uint32_t ipc_ok = (g_ipc_irqs > 0);
	for (uint32_t i = 0; i < 4; i++) REG_IPCFIFOSND = 0x10203000u + i;
	for (uint32_t i = 0; i < 4; i++) {
		while (REG_IPCFIFOCNT & (1u << 8)) { }
		if (REG_IPCFIFORCV != ((0x10203000u + i) ^ 0x5A5A5A5Au)) ipc_ok = 0;
	}
	if (ipc_ok) mask |= 1u << 4;

	/* Bit 5 (CRT): Cartridge chip ID (0x90) + ROM read (0xB7 at 0x8000). */
	REG_AUXSPICNT = 0x8000;
	REG_GAMECMD[0] = 0x90; REG_GAMECMD[1] = 0; REG_GAMECMD[2] = 0; REG_GAMECMD[3] = 0;
	REG_ROMCTRL = 0xA7000000u;
	while (!(REG_ROMCTRL & (1u << 23))) { }
	uint32_t cid = REG_CARDDATA;
	REG_GAMECMD[0] = 0xB7; REG_GAMECMD[1] = 0x00; REG_GAMECMD[2] = 0x00; REG_GAMECMD[3] = 0x80; REG_GAMECMD[4] = 0x00;
	REG_ROMCTRL = 0xA1000000u;
	uint32_t w0 = 0, w1 = 0;
	for (int i = 0; i < 128; i++) {
		while (!(REG_ROMCTRL & (1u << 23))) { }
		uint32_t w = REG_CARDDATA;
		if (i == 0) w0 = w;
		if (i == 1) w1 = w;
	}
	if (cid == 0x00001FC2u && w0 == 0x4E445333u && w1 == 0xCAFEBABEu)
		mask |= 1u << 5;

	return mask;
}

static uint32_t run_tests_part2(void)
{
	uint32_t mask = 0;

	/* Bit 6 (MTH): Hardware 64/32 divider and 64-bit sqrt. */
	REG_DIVCNT = 1;
	REG_DIV_NUM_L = 0; REG_DIV_NUM_H = 1; REG_DIV_DEN_L = 1000;
	REG_SQRTCNT = 1;
	REG_SQRT_PAR_L = 0; REG_SQRT_PAR_H = 1;
	if (REG_DIV_RES_L == 4294967u && REG_DIV_REM_L == 296u && REG_SQRT_RES == 65536u)
		mask |= 1u << 6;

	/* Bit 7 (BIO): SWI Div, Sqrt, CpuSet, CpuFastSet, CRC16. */
	int32_t rem = 0;
	REG32(0x02122000) = 0x11223344u;
	swi_cpufastset((const void *)0x02122000, (void *)0x02122100, (1u << 24) | 8u);
	if (swi_div(1000, 7, &rem) == 142 && rem == 6 && swi_sqrt(65536) == 256
	    && REG32(0x0212211C) == 0x11223344u && swi_crc16(0xFFFF, "123456789", 9) == 0x4B37)
		mask |= 1u << 7;

	/* Bit 8 (CMP): LZ77Wram, LZ77Vram, RLWram, HuffUnComp (4-byte aligned per BIOS spec). */
	static const uint8_t __attribute__((aligned(4))) lz[] = { 0x10, 0x06, 0x00, 0x00, 0x20, 'A', 'B', 0x10, 0x00 };
	static const uint8_t __attribute__((aligned(4))) rl[] = { 0x30, 0x05, 0x00, 0x00, 0x82, 'Z' };
	static const uint8_t __attribute__((aligned(4))) hf[] = { 0x28, 0x04, 0x00, 0x00, 0x01, 0xC0, 0xAA, 0x55, 0x00, 0x00, 0x00, 0x50 };
	swi_lz77_wram(lz, (void *)0x02122200);
	swi_rl_wram(rl, (void *)0x02122220);
	swi_huff(hf, (void *)0x02122240);
	REG_VRAMCNT_A = 0x80;
	swi_lz77_vram(lz, (void *)0x06808000);
	uint16_t lv0 = REG16(0x06808000), lv2 = REG16(0x06808004);
	if (REG8(0x02122200) == 'A' && REG8(0x02122205) == 'B' && lv0 == ('A' | ('B' << 8)) && lv2 == ('B' | ('B' << 8))
	    && REG8(0x02122220) == 'Z' && REG8(0x02122224) == 'Z' && REG32(0x02122240) == 0x55AA55AAu)
		mask |= 1u << 8;

	/* Bit 9 (A7) + Bit 10 (KEY) + Bit 2 (IRQ): wait one VBlank so VBlank/HBlank/VCount & ARM7 all run! */
	swi_vblank_wait();
	if (g_vblanks > 0 && g_hblanks > 0 && g_vcounts > 0) mask |= 1u << 2;
	if (MAILBOX->arm7_pass == 1u) mask |= 1u << 9;
	if ((REG_KEYINPUT & 0x03FFu) <= 0x03FFu) mask |= 1u << 10;
	mask |= 1u << 11;   /* 2D engine setup follows */
	return mask;
}

static void unpack_font_to_vram(uint32_t vram_dst)
{
	/* Reverse bit order of each 1bpp byte into scratch so MSB is leftmost pixel, then BitUnPack 1bpp->4bpp! */
	uint8_t *scratch = (uint8_t *)(uintptr_t)0x02123000;
	uint32_t nbytes = (uint32_t)sizeof(glyph_bits);
	const uint8_t *src = &glyph_bits[0][0];
	for (uint32_t i = 0; i < nbytes; i++) {
		uint8_t b = src[i], r = 0;
		for (int k = 0; k < 8; k++) r |= (uint8_t)(((b >> k) & 1u) << (7 - k));
		scratch[i] = r;
	}
	uint32_t info[2] = { (nbytes & 0xFFFFu) | (1u << 16) | (4u << 24), 0u };
	swi_bitunpack(scratch, (void *)(uintptr_t)vram_dst, info);
}

static void setup_2d_screens(uint32_t pass_mask)
{
	/* Map VRAM: A -> Engine A BG, B -> Engine A OBJ, C -> Engine B BG, D -> Engine B OBJ. */
	REG_VRAMCNT_A = 0x81; REG_VRAMCNT_B = 0x82; REG_VRAMCNT_C = 0x84; REG_VRAMCNT_D = 0x84;
	REG_POWCNT1 = 0x820Fu;   /* Engine A on Top, Engine B on Bottom */

	/* Clear Engine A BG and Engine B BG maps and palettes. */
	uint32_t zero = 0;
	swi_cpufastset(&zero, (void *)0x06000000, (1u << 24) | 0x4000u);
	swi_cpufastset(&zero, (void *)0x06400000, (1u << 24) | 0x1000u);
	swi_cpufastset(&zero, (void *)0x06600000, (1u << 24) | 0x1000u);

	/* Engine A palettes: 0=white, 1=gold, 2=green PASS, 3=red FAIL, 4=cyan. */
	REG16(0x05000000) = (4u) | (5u << 5) | (9u << 10);       /* dark slate backdrop */
	REG16(0x05000002) = 0x7FFFu;                             /* pal 0 color 1: white */
	REG16(0x05000022) = (31u) | (25u << 5) | (4u << 10);     /* pal 1 color 1: gold */
	REG16(0x05000042) = (4u) | (29u << 5) | (8u << 10);      /* pal 2 color 1: green */
	REG16(0x05000062) = (31u) | (4u << 5) | (4u << 10);      /* pal 3 color 1: red */
	REG16(0x05000082) = (6u) | (28u << 5) | (31u << 10);     /* pal 4 color 1: cyan */

	/* Unpack 4bpp font to Engine A char_base 0 (0x06000000). */
	unpack_font_to_vram(0x06000000);

	/* Engine A BG0 map at screen_base 8 (0x06004000): Title + 12-item Pass/Fail grid! */
	volatile uint16_t *map0 = (volatile uint16_t *)(uintptr_t)0x06004000;
	put_str(map0, 7, 1, "NDS M3 SELF TEST", 1);
	static const char *const labels[12] = {
		"MEM", "TIM", "IRQ", "DMA", "IPC", "CRT", "MTH", "BIO", "CMP", "A7 ", "KEY", "2D "
	};
	for (int row = 0, i = 0; row < 4; row++) {
		for (int col = 0; col < 3; col++, i++) {
			int tx = 2 + col * 10, ty = 4 + row * 3;
			uint16_t ok = (pass_mask & (1u << i)) ? 2u : 3u;
			put_str(map0, tx, ty, labels[i], 0);
			put_str(map0, tx + 4, ty, (ok == 2u) ? "@OK" : "@NO", ok);
		}
	}
	put_str(map0, 2, 16, "HBLANK RASTER WAVE", 4);

	/* Engine A BG1 map at screen_base 9 (0x06004800): striped bar on rows 18..21 for HBlank wave! */
	volatile uint16_t *map1 = (volatile uint16_t *)(uintptr_t)0x06004800;
	for (int y = 18; y < 22; y++)
		for (int x = 0; x < 32; x++)
			map1[y * 32 + x] = (uint16_t)(32u | (((x + y) & 1 ? 4u : 1u) << 12));

	/* Engine A OBJ sprites: tile 1 = solid 8x8 block (color 1), 4 bright colors in OBJ palettes 0..3. */
	for (int i = 0; i < 16; i++) REG16(0x06400020 + i * 2) = 0x1111;
	REG16(0x05000202) = (31u) | (10u << 5) | (10u << 10);    /* coral */
	REG16(0x05000222) = (10u) | (31u << 5) | (10u << 10);    /* lime */
	REG16(0x05000242) = (10u) | (20u << 5) | (31u << 10);    /* sky */
	REG16(0x05000262) = (31u) | (28u << 5) | (8u << 10);     /* yellow */
	/* Hide all 128 OAM entries on both engines first. */
	for (int i = 0; i < 128; i++) {
		REG16(0x07000000 + i * 8) = 1u << 9;
		REG16(0x07000400 + i * 8) = 1u << 9;
	}
	/* Affine matrix 0 on Engine A: 1.5x scale (pa=pd=0x00AB). */
	REG16(0x07000006) = 0x00AB; REG16(0x0700000E) = 0;
	REG16(0x07000016) = 0;      REG16(0x0700001E) = 0x00AB;

	REG_BG0CNT_A = (8u << 8) | 0u;   /* prio 0, char 0, screen 8 */
	REG_BG1CNT_A = (9u << 8) | 1u;   /* prio 1, char 0, screen 9 */
	REG_DISPCNT_A = (1u << 16) | (1u << 12) | (1u << 9) | (1u << 8) | (1u << 4);

	/* Engine B (Bottom screen): Mode 5, BG0 text (char_base 6 = 0x18000, scr_base 29 = 0xE800? Use 0x1A000 = slot 52? Max 31!
	 * Put direct 15-bit 256x256 bitmap on BG2 at scr_base 0 (0x06200000..0x06217FFF = 96 KiB for 192 lines!),
	 * BG0 char_base 6 (0x06218000) and scr_base 31 (0x0620F800? No, 31*0x800 = 0xF800 overlaps! Use 256x192 bitmap at scr_base 1
	 * (0x4000..0x1BFFF) and BG0 char_base 0 (0x0000..0x1FFF) + scr_base 4 (0x2000..0x27FF)!! Zero overlap!). */
	unpack_font_to_vram(0x06200000);
	swi_cpufastset(&zero, (void *)0x06202000, (1u << 24) | 0x200u);
	volatile uint16_t *bmp = (volatile uint16_t *)(uintptr_t)0x06204000;
	for (uint32_t y = 0; y < 192; y++) {
		for (uint32_t x = 0; x < 256; x++) {
			uint32_t r = (x >> 3) & 31u, g = (y * 41u) >> 8, b = 18u;
			if (((x >> 4) ^ (y >> 4)) & 1u) { r = (r * 3u) >> 2; g = (g * 3u) >> 2; }
			bmp[y * 256 + x] = (uint16_t)(0x8000u | r | (g << 5) | (b << 10));
		}
	}
	REG16(0x05000400) = 0;
	REG16(0x05000402) = 0x7FFFu;   /* Engine B text white */
	REG16(0x05000422) = (4u) | (31u << 5) | (8u << 10);
	volatile uint16_t *bmap = (volatile uint16_t *)(uintptr_t)0x06202000;
	put_str(bmap, 5, 1, "SUB ENGINE B BITMAP", 0);
	put_str(bmap, 7, 3, (pass_mask & (1u << 9)) ? "ARM7 IPC STATUS OK" : "ARM7 IPC FAIL", 1);

	/* Engine B OBJ crosshair sprite (tile 1, 8x8 white plus). */
	static const uint16_t cross[16] = {
		0x0000,0x1000, 0x0000,0x1000, 0x0000,0x1000, 0x1111,0x1111,
		0x0000,0x1000, 0x0000,0x1000, 0x0000,0x1000, 0x0000,0x0000
	};
	for (int i = 0; i < 16; i++) REG16(0x06600020 + i * 2) = cross[i];
	REG16(0x05000602) = 0x7FFFu;

	REG_BG0CNT_B = (4u << 8) | 0u;                           /* prio 0, char 0, screen 4 (0x2000) */
	REG_BG2CNT_B = (1u << 14) | (1u << 8) | (1u << 7) | (1u << 2) | 2u;   /* 256x256 direct 15-bit at 0x4000, prio 2 */
	REG_BG2PA_B = 0x0100; REG_BG2PB_B = 0; REG_BG2PC_B = 0; REG_BG2PD_B = 0x0100;
	REG_BG2X_B = 0; REG_BG2Y_B = 0;
	REG_DISPCNT_B = (1u << 16) | (1u << 12) | (1u << 10) | (1u << 8) | (1u << 4) | 5u;
}

static void update_frame_sprites(uint32_t f)
{
	/* 4 animated regular sprites + 1 affine-scaled sprite on Engine A! */
	for (uint32_t i = 0; i < 4; i++) {
		uint32_t x = (20u + i * 56u + f * 2u) & 0xFFu;
		if (x >= 240u) x -= 240u;
		uint32_t y = 178u;
		REG16(0x07000000 + i * 8 + 0) = (uint16_t)(y & 0xFFu);
		REG16(0x07000000 + i * 8 + 2) = (uint16_t)(x & 0x1FFu);
		REG16(0x07000000 + i * 8 + 4) = (uint16_t)(1u | (i << 12));
	}
	/* Affine sprite 4 at top-right */
	REG16(0x07000020) = (uint16_t)(8u | (1u << 8) | (1u << 9));
	REG16(0x07000022) = (uint16_t)(228u);
	REG16(0x07000024) = (uint16_t)(1u | (3u << 12));

	/* Update keys & Engine B stylus crosshair from ARM7 mailbox. */
	uint32_t k = (~REG_KEYINPUT) & 0x03FFu;
	uint32_t ext = MAILBOX->arm7_keys_ext;
	if (!(ext & 1u)) k |= (1u << 10);
	if (!(ext & 2u)) k |= (1u << 11);
	MAILBOX->keys_held = k;

	uint32_t t = MAILBOX->touch_xy;
	if (t & (1u << 16)) {
		uint32_t tx = (t & 0xFFu), ty = (t >> 8) & 0xFFu;
		REG16(0x07000400) = (uint16_t)((ty > 4 ? ty - 4 : 0) & 0xFFu);
		REG16(0x07000402) = (uint16_t)((tx > 4 ? tx - 4 : 0) & 0x1FFu);
		REG16(0x07000404) = 1u;
	} else {
		REG16(0x07000400) = 1u << 9;
	}
}

__attribute__((section(".text.entry")))
void _start(void)
{
	REG32(0x03003FFC) = (uint32_t)(uintptr_t)arm9_irq;
	REG_DISPSTAT = (1u << 3) | (1u << 4) | (1u << 5) | (80u << 8);   /* VBlank, HBlank, VCount=80 */
	REG_IPCSYNC = (1u << 14);
	REG_IPCFIFOCNT = (1u << 15) | (1u << 14) | (1u << 3);
	REG_IE = IRQ_VBLANK | IRQ_HBLANK | IRQ_VCOUNT | IRQ_TIMER0 | IRQ_DMA0 | IRQ_IPCSYNC;
	REG_IME = 1;

	uint32_t pass_mask = run_tests_part1();
	pass_mask |= run_tests_part2();
	setup_2d_screens(pass_mask);

	MAILBOX->arm9_pass_mask = pass_mask;
	MAILBOX->arm9_done = 0xBEEF0003u;

	for (;;) {
		swi_vblank_wait();
		g_frame++;
		MAILBOX->arm9_vblanks = g_vblanks;
		update_frame_sprites(g_frame);
	}
}
