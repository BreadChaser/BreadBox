/* A synthetic Game Boy Advance cartridge for the save-state exactness test (GPL-2.0-or-later, written for this test).
 * It plays no game: it keeps every piece of machine state that a postcard has to carry running and feeding on
 * itself, so a state that restores any of them wrongly changes work RAM, a picture or a sound within a few frames.
 *   - four timers (a free-running one, a prescaled one with an interrupt, a cascade pair that drives the sound)
 *   - all four tone/wave/noise channels, retriggered from a generator, and direct sound A fed by a repeating DMA
 *   - a horizontal-blank DMA that rewrites a scroll register every line, an affine background, sprites, blending
 *   - the battery: SRAM (default) or EEPROM (-DEEPROM, signature far into the file so the core only guesses it)
 *     is read into work RAM every frame and written every few frames, like a game keeping its save.
 *   - Halt between interrupts, keypad reads folded into the generator, a work loop of changing length.
 * Build: arm-linux-gnueabihf-gcc -marm -mcpu=arm7tdmi -O2 -ffreestanding -nostdlib -T link.ld cart.c */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
#define IO8(a) (*(volatile u8 *)(a))
#define IO16(a) (*(volatile u16 *)(a))
#define IO32(a) (*(volatile u32 *)(a))

struct game {
	u32 frame, rng, mix, vbl, t1, t2, sum, copy, seen;
	u16 hofs[160];
	u32 trail[64];
};
#define G ((volatile struct game *)0x02000000)
#define SRAM ((volatile u8 *)0x0E000000)

#ifndef EEPROM
__attribute__((used)) const char backup_signature[] = "SRAM_V113";
#endif
/* a sound table in the cartridge: direct sound A reads it through a repeating DMA, and past its end the rest of the file */
__attribute__((used)) const u32 wave_table[64] = {
	0x01020304, 0x1c2d3e4f, 0x7f6e5d4c, 0x81909fae, 0x33445566, 0xe0d0c0b0, 0x10203040, 0x70605040,
	0x0a141e28, 0x32465a6e, 0xf1e1d1c1, 0x9a8a7a6a, 0x05152535, 0x45556575, 0xdeadbeef, 0x13579bdf,
};

__asm__(".section .header,\"ax\"\n.arm\n.global _start\n_start:\n b entry\n.space 0xb2 - 4\n.byte 0x96\n.space 0xc0 - 0xb3\n"
        "entry:\n ldr sp, =0x03007F00\n bl main\n1: b 1b\n.ltorg\n.text\n");

static void __attribute__((used)) irq_handler(void)
{
	u16 f = IO16(0x04000202);
	if (f & 0x10) { G->t1++; G->mix ^= (u32)IO16(0x0400010C) * 31u; }      /* cascade timer */
	if (f & 0x20) { G->t2++; G->mix = G->mix * 5u + IO16(0x0400010C); }    /* prescaled timer */
	if (f & 1) G->vbl++;
	IO16(0x04000202) = f;
	IO16(0x03007FF8) |= f;
}

#ifdef EEPROM
static void eeprom_request(u32 write, u32 address, u32 hi, u32 lo)
{
	volatile u16 *b = (volatile u16 *)0x03006000;
	u32 n = 0, i;
	b[n++] = 1;
	b[n++] = write ? 0 : 1;
	for (i = 0; i < 6; i++) b[n++] = (address >> (5 - i)) & 1;
	if (write) {
		for (i = 0; i < 32; i++) b[n++] = (hi >> (31 - i)) & 1;
		for (i = 0; i < 32; i++) b[n++] = (lo >> (31 - i)) & 1;
	}
	b[n++] = 0;
	IO32(0x040000D4) = 0x03006000; IO32(0x040000D8) = 0x0D000000; IO32(0x040000DC) = n | (0x8000u << 16);
}
static u32 eeprom_read(u32 address)
{
	volatile u16 *b = (volatile u16 *)0x03006400;
	u32 i, v = 0;
	eeprom_request(0, address, 0, 0);
	IO32(0x040000D4) = 0x0D000000; IO32(0x040000D8) = 0x03006400; IO32(0x040000DC) = 68 | (0x8000u << 16);
	for (i = 4; i < 36; i++) v = (v << 1) | (b[i] & 1);
	return v;
}
#endif

static void sound_tick(u32 s)
{
	u32 f = G->frame;
	if (!(f % 3)) {
		IO16(0x04000060) = (s & 0x7f) | 0x08;                        /* sweep */
		IO16(0x04000062) = (u16)(0xA000 | ((s >> 8) & 0x07ff) | 0x0700);   /* duty, envelope */
		IO16(0x04000064) = (u16)(0x8000 | 0x4000 * (s & 1) | (0x300 + ((s >> 4) & 0x4ff)));
	}
	if (!(f % 5)) {
		IO16(0x04000068) = (u16)(0x8000 | ((s >> 9) & 0x0fff) | 0x6000);
		IO16(0x0400006C) = (u16)(0x8000 | (0x400 + ((s >> 3) & 0x3ff)));
	}
	if (!(f % 7)) {                                                       /* wave channel: swap banks, rewrite a bank */
		IO16(0x04000070) = 0x80 | 0x40 * ((f >> 3) & 1);
		IO16(0x04000072) = (u16)(0x2000 | ((s >> 6) & 0xff));
		IO16(0x04000074) = (u16)(0x8000 | (0x200 + ((s >> 2) & 0x3ff)));
		IO32(0x04000090) = s; IO32(0x04000094) = s * 3u; IO32(0x04000098) = s ^ 0x55aa55aa; IO32(0x0400009C) = s >> 3;
	}
	if (!(f % 4)) {
		IO16(0x04000078) = (u16)(0xF100 | ((s >> 10) & 0x3f));
		IO16(0x0400007C) = (u16)(0x8000 | ((s >> 5) & 0x7f) | (0x4000 * ((s >> 20) & 1)));
	}
}

static void video_tick(u32 s)
{
	u32 i, f = G->frame;
	IO16(0x04000010) = s & 0xff; IO16(0x04000012) = (s >> 8) & 0xff;
	IO16(0x04000020) = 0x100 + ((s >> 3) & 0x3f); IO16(0x04000022) = (s >> 9) & 0x7f;     /* affine background */
	IO16(0x04000024) = (s >> 11) & 0x3f; IO16(0x04000026) = 0x100 + ((s >> 5) & 0x3f);
	IO32(0x04000028) = (s & 0xffff) << 4; IO32(0x0400002C) = (s >> 16) << 4;
	IO16(0x04000050) = 0x3F41; IO16(0x04000052) = 0x0808 + ((s >> 13) & 0x0707);          /* blend */
	IO16(0x0400004C) = (s >> 7) & 0xff;                                                  /* mosaic */
	for (i = 0; i < 160; i++) G->hofs[i] = (u16)((s >> (i & 7)) + i * ((f >> 4) & 3));
	IO16(0x05000002 + 2 * (f & 0x3f)) = (u16)(s >> 3);                                    /* palette */
	for (i = 0; i < 8; i++) {                                                            /* sprites */
		IO16(0x07000000 + i * 8) = (s >> i) & 0xff;
		IO16(0x07000002 + i * 8) = (s >> (i + 3)) & 0x1ff;
		IO16(0x07000004 + i * 8) = (u16)((i & 3) << 2);
	}
	IO16(0x06000000 + (((s >> 5) & 0x3ff) << 1)) ^= (u16)s;                              /* a bit of video memory */
	IO16(0x06010000 + (((s >> 9) & 0x3ff) << 1)) = (u16)(s >> 2);
}

static void frame_update(void)
{
	u32 k = ~IO16(0x04000130) & 0x3ff, s, i, n;
	G->frame++;
	s = G->rng * 1664525u + 1013904223u;
	s ^= k * 0x9E3779B1u ^ G->mix ^ IO16(0x0400010C);
	G->rng = s;
	G->trail[G->frame & 63] = s;
#ifdef EEPROM
	/* The backup type of this cartridge is only guessed by the core (its signature lies past the first megabyte);
	 * the EEPROM lines are driven now and then, and the SRAM space is probed in between: a restored game that forgot
	 * it had used the EEPROM would take the probe for proof that the cartridge has SRAM. */
	if (!(G->frame & 63)) G->sum += eeprom_read((s >> 3) & 0x3f);
	if ((G->frame & 63) == 32) eeprom_request(1, 0, s | 0x01010101u, s * 7u);
	if ((G->frame & 63) == 50) G->sum += IO8(0x0E000000) + 1;
#else
	G->sum += SRAM[4 + ((s >> 3) & 0x7f)];
	if (!(G->frame & 7)) SRAM[4 + ((s >> 11) & 0x7f)] = (u8)(s >> 5);
	if (!(G->frame & 15)) {                                                               /* a counter the game keeps in work RAM and in the save */
		G->copy++;
		SRAM[0x90] = (u8)G->copy; SRAM[0x91] = (u8)(G->copy >> 8);
	}
#endif
	sound_tick(s);
	video_tick(s);
	n = (s >> 20) & 0x3ff;
	for (i = 0; i < n; i++) G->sum += i ^ s;                                              /* work of changing length */
}

int main(void)
{
	u32 i;
	IO16(0x04000208) = 0;
#ifndef EEPROM
	if (SRAM[0] != 'Z' || SRAM[1] != 'T' || SRAM[2] != 'S' || SRAM[3] != 'T') {           /* a blank save: format it */
		for (i = 0; i < 0x100; i++) SRAM[i] = (u8)(i * 7);
		SRAM[0] = 'Z'; SRAM[1] = 'T'; SRAM[2] = 'S'; SRAM[3] = 'T';
	}
	G->copy = SRAM[0x90] | (SRAM[0x91] << 8);
#endif
	G->rng = 1;
	for (i = 0; i < 0x40; i++) IO16(0x05000000 + 2 * i) = (u16)(i * 0x0421 + 0x1111);
	for (i = 0; i < 0x2000; i++) IO32(0x06000000 + 4 * i) = i * 0x01010101u;               /* tiles */
	for (i = 0; i < 0x200; i++) IO16(0x0600F800 + 2 * i) = (u16)(i & 0x3ff);               /* background 0 map */
	for (i = 0; i < 0x100; i++) IO8(0x0600E000 + i) = (u8)(i & 0x1f);                      /* affine map */
	IO16(0x04000008) = 0x1F00 | 0x0004;                                                    /* BG0: map block 31 */
	IO16(0x0400000C) = 0x1C80 | 0x0001;                                                    /* BG2 affine */
	IO16(0x04000000) = 0x0001 | 0x0100 | 0x0400 | 0x1000 | 0x0040;                        /* mode 1, BG0 BG2 OBJ */
	IO16(0x04000084) = 0x80;                                                               /* sound on */
	IO16(0x04000080) = 0x77FF;
	IO16(0x04000082) = 0x0B0F;                                                             /* direct sound A to both, timer 0 */
	IO32(0x040000BC) = (u32)wave_table; IO32(0x040000C0) = 0x040000A0; IO32(0x040000C4) = (0xB640u << 16) | 4;
	IO32(0x040000C8) = (u32)&G->hofs[0]; IO32(0x040000CC) = 0x04000014; IO32(0x040000D0) = 1 | (0xA240u << 16);
	IO16(0x04000100) = 0xFE00; IO16(0x04000102) = 0x0080;                                  /* timer 0: 32768 Hz */
	IO16(0x04000104) = 0x10000 - 300; IO16(0x04000106) = 0x00C4;                           /* timer 1: every 300 overflows, interrupt */
	IO16(0x04000108) = 0x10000 - 3000; IO16(0x0400010A) = 0x00C1;                          /* timer 2: /64, interrupt */
	IO16(0x0400010C) = 0; IO16(0x0400010E) = 0x0080;                                       /* timer 3: free running */
	IO32(0x03007FFC) = (u32)irq_handler;
	IO16(0x04000004) = 0x0008;
	IO16(0x04000200) = 0x0001 | 0x0010 | 0x0020;
	IO16(0x04000208) = 1;
	for (;;) {
		IO8(0x04000301) = 0;                                                                /* Halt until an interrupt */
		if (G->vbl != G->seen) { G->seen = G->vbl; frame_update(); }
	}
}
