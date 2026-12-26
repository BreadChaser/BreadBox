/* Runs a public ARM7TDMI conformance ROM (jsmolka/gba-tests, MIT) on the ARMv4T interpreter, treating the ROM as a black
 * box: GBA-style memory map, no devices except a counting VCOUNT. GPL-2.0-or-later.
 *   gba_rom ROM [result-register]   exit 0 when the register holds 0 at the final idle loop (arm.gba: r12, thumb.gba: r7)
 * Not part of the host suite (it needs the ROM from a scratch directory); see systems/nds/tests/cpu/README. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "arm_cpu.h"

static uint8_t bios[0x4000], ewram[0x40000], iwram[0x8000], io[0x400], pal[0x400], vram[0x18000], oam[0x400];
static uint8_t *rom;
static size_t rom_size;
static unsigned vcount_reads;

static uint8_t *ptr(uint32_t a)
{
	switch (a >> 24) {
	case 0: return a < 0x4000 ? bios + a : NULL;
	case 2: return ewram + (a & 0x3FFFF);
	case 3: return iwram + (a & 0x7FFF);
	case 4: return (a & 0xFFFFFF) < 0x400 ? io + (a & 0x3FF) : NULL;
	case 5: return pal + (a & 0x3FF);
	case 6: { uint32_t o = a & 0x1FFFF; return vram + (o >= 0x18000 ? o - 0x8000 : o); }
	case 7: return oam + (a & 0x3FF);
	case 8: case 9: case 10: case 11: case 12: case 13: { size_t o = a & 0x1FFFFFF; return o < rom_size ? rom + o : NULL; }
	default: return NULL;
	}
}
static uint32_t get(uint32_t a, int n)
{
	if ((a >> 24) == 4 && (a & 0xFFFFFF) >= 6 && (a & 0xFFFFFF) < 8) {   /* VCOUNT: it counts every time it is read */
		vcount_reads++;
		return (vcount_reads / 8) % 228;
	}
	if ((a >> 24) == 4 && (a & 0xFFFFFF) >= 4 && (a & 0xFFFFFF) < 6) {   /* DISPSTAT: VBlank, advancing with every read */
		vcount_reads++;
		return ((vcount_reads / 8) % 228) >= 160 ? 1 : 0;
	}
	uint8_t *p = ptr(a);
	uint32_t v = 0;
	if (!p) return 0;
	for (int i = n - 1; i >= 0; i--) v = (v << 8) | p[i];
	return v;
}
static void put(uint32_t a, int n, uint32_t v)
{
	if ((a >> 24) == 8 || (a >> 24) == 0) return;
	uint8_t *p = ptr(a);
	if (!p) return;
	for (int i = 0; i < n; i++, v >>= 8) p[i] = (uint8_t)v;
}
static uint32_t f32(void *x, uint32_t a) { (void)x; return get(a, 4); }
static uint16_t f16(void *x, uint32_t a) { (void)x; return (uint16_t)get(a, 2); }
static uint8_t r8(void *x, uint32_t a) { (void)x; return (uint8_t)get(a, 1); }
static void w32(void *x, uint32_t a, uint32_t v) { (void)x; put(a, 4, v); }
static void w16(void *x, uint32_t a, uint16_t v) { (void)x; put(a, 2, v); }
static void w8(void *x, uint32_t a, uint8_t v) { (void)x; put(a, 1, v); }

int main(int argc, char **argv)
{
	if (argc < 2) return 2;
	unsigned result_reg = argc > 2 ? (unsigned)atoi(argv[2]) : 12;
	FILE *f = fopen(argv[1], "rb");
	if (!f) { perror(argv[1]); return 2; }
	fseek(f, 0, SEEK_END);
	rom_size = (size_t)ftell(f);
	fseek(f, 0, SEEK_SET);
	rom = malloc(rom_size);
	if (!rom || fread(rom, 1, rom_size, f) != rom_size) return 2;
	fclose(f);
	bb_arm_bus bus = {.fetch32 = f32, .fetch16 = f16, .read32 = f32, .read16 = f16, .read8 = r8, .write32 = w32, .write16 = w16, .write8 = w8};
	bb_arm cpu;
	bb_arm_init(&cpu, BB_ARM_V4T, &bus);
	bb_arm_set_cpsr(&cpu, BB_MODE_SYS);
	cpu.r[13] = 0x03007F00;
	cpu.r[15] = 0x08000000;
	uint32_t last = 0, ring[32];
	unsigned same = 0;
	for (uint64_t i = 0; i < 400000000ull; i++) {
		uint32_t pc = cpu.r[15];
		ring[i & 31] = pc;
		if (!ptr(pc) || pc < 0x20) {   /* ran off the map or into a vector (the ROMs use no BIOS): show the last instructions */
			printf("%s: pc %08x outside memory after %llu instructions (r12 = %u, r7 = %u); last addresses:", argv[1], pc, (unsigned long long)i, cpu.r[12], cpu.r[7]);
			for (unsigned k = 0; k < 32; k++) printf(" %08x", ring[(i + 1 + k) & 31]);
			printf("\n");
			return 1;
		}
		bb_arm_step(&cpu);
		if (pc == last) { if (++same > 200000) break; } else { same = 0; last = pc; }
	}
	if (same <= 200000) { printf("%s: did not settle (pc %08x)\n", argv[1], cpu.r[15]); return 1; }
	printf("%s: idle at %08x after %llu instructions, r%u = %u\n", argv[1], last, (unsigned long long)cpu.instructions, result_reg, cpu.r[result_reg]);
	return cpu.r[result_reg] == 0 ? 0 : 1;
}
