/* Host tests for NDS memory map, CP15/TCM, VRAM banks, and Slot-1 cartridge interface. GPL-2.0-or-later. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nds_header.h"
#include "nds_internal.h"

static void make_test_rom(uint8_t *rom, uint32_t size)
{
	memset(rom, 0, size);
	memcpy(rom, "MEMTEST", 7);
	memcpy(rom + 0x0C, "MTST", 4);
	rom[0x14] = 0;   /* 128 KiB */
	nds_wr32(rom + 0x20, 0x200); nds_wr32(rom + 0x24, 0x02000000);
	nds_wr32(rom + 0x28, 0x02000000); nds_wr32(rom + 0x2C, 0x100);
	nds_wr32(rom + 0x30, 0x400); nds_wr32(rom + 0x34, 0x02380000);
	nds_wr32(rom + 0x38, 0x02380000); nds_wr32(rom + 0x3C, 0x100);
	nds_wr32(rom + 0x80, size); nds_wr32(rom + 0x84, 0x200);
	nds_wr16(rom + 0x15E, bb_nds_crc16(rom, 0x15E));
	for (uint32_t off = 0x1000; off < size; off += 4)
		nds_wr32(rom + off, 0xA5000000u | off);
}

static void test_ram_and_swram(bb_nds *nds)
{
	/* Main RAM 4 MiB mirrored across 0x02000000..0x02FFFFFF on both CPUs. */
	nds_arm9_write32(nds, 0x02001234, 0xDEADBEEFu);
	assert(nds_arm7_read32(nds, 0x02401234) == 0xDEADBEEFu);
	assert(nds_arm9_read32(nds, 0x02C01234) == 0xDEADBEEFu);

	/* Shared WRAM modes (WRAMCNT 0..3). */
	nds_arm9_write8(nds, 0x04000247, 0);   /* both 32K to ARM9; ARM7 mirrors ARM7 WRAM */
	nds_arm9_write32(nds, 0x03000000, 0x11112222u);
	nds_arm9_write32(nds, 0x03004000, 0x33334444u);
	nds_arm7_write32(nds, 0x03800000, 0x77778888u);
	assert(nds_arm7_read32(nds, 0x03000000) == 0x77778888u);
	assert(nds_arm7_read8(nds, 0x04000241) == 0);

	nds_arm9_write8(nds, 0x04000247, 1);   /* bank 1 to ARM9, bank 0 to ARM7 */
	assert(nds_arm9_read32(nds, 0x03000000) == 0x33334444u);
	assert(nds_arm7_read32(nds, 0x03000000) == 0x11112222u);

	nds_arm9_write8(nds, 0x04000247, 2);   /* bank 0 to ARM9, bank 1 to ARM7 */
	assert(nds_arm9_read32(nds, 0x03000000) == 0x11112222u);
	assert(nds_arm7_read32(nds, 0x03000000) == 0x33334444u);

	nds_arm9_write8(nds, 0x04000247, 3);   /* none to ARM9, both 32K to ARM7 */
	assert(nds_arm9_read32(nds, 0x03000000) == 0);
	assert(nds_arm7_read32(nds, 0x03000000) == 0x11112222u);
	assert(nds_arm7_read32(nds, 0x03004000) == 0x33334444u);
	assert(nds_arm7_read32(nds, 0x03800000) == 0x77778888u);
}

static void test_cp15_and_tcm(bb_nds *nds)
{
	uint32_t v = 0;
	assert(nds_cp15_read(nds, 15, 0, 0, 0, 0, &v) && v == 0x41059461u);
	assert(nds_cp15_read(nds, 15, 0, 0, 0, 2, &v) && v == 0x00140180u);

	/* Relocate DTCM to 0x0B000000 (16 KiB = size code 5 << 1 = 0x0A) and enable ITCM + DTCM. */
	assert(nds_cp15_write(nds, 15, 0, 9, 1, 0, 0x0B00000Au));
	assert(nds_cp15_write(nds, 15, 0, 9, 1, 1, 0x00000020u));   /* 32 MiB ITCM window */
	assert(nds_cp15_write(nds, 15, 0, 1, 0, 0, 0x0005707Du));
	assert(nds->arm9.vector_base == 0xFFFF0000u);

	/* DTCM is accessible for data, mirrored inside 16 KiB, and never shadowed on instruction fetch. */
	nds_arm9_write32(nds, 0x0B000010, 0xCAFEBABEu);
	assert(nds_arm9_read32(nds, 0x0B000010) == 0xCAFEBABEu);
	assert(nds->arm9.bus.fetch32(nds, 0x0B000010) == 0);

	/* ITCM is mirrored across its virtual window and supports both fetch and data. */
	nds_arm9_write32(nds, 0x00000020, 0xE1A00000u);
	assert(nds_arm9_read32(nds, 0x00008020) == 0xE1A00000u);
	assert(nds->arm9.bus.fetch32(nds, 0x00000020) == 0xE1A00000u);

	/* DTCM load mode: writes go to DTCM, reads fall through to underlying Main RAM. */
	nds_arm9_write32(nds, 0x027C0040, 0x12345678u);   /* currently Main RAM */
	assert(nds_cp15_write(nds, 15, 0, 9, 1, 0, 0x027C000Au));
	assert(nds_cp15_write(nds, 15, 0, 1, 0, 0, 0x0007707Du));   /* bit 17 = DTCM load mode */
	nds_arm9_write32(nds, 0x027C0040, 0x99887766u);            /* writes DTCM */
	assert(nds_arm9_read32(nds, 0x027C0040) == 0x12345678u);   /* reads Main RAM */
	assert(nds_cp15_write(nds, 15, 0, 1, 0, 0, 0x0005707Du));   /* normal DTCM mode */
	assert(nds_arm9_read32(nds, 0x027C0040) == 0x99887766u);   /* reads DTCM */
}

static void test_vram_palette_oam_gba(bb_nds *nds)
{
	/* Map Bank A to LCDC, write 16-bit and verify 8-bit write is ignored on ARM9. */
	nds_arm9_write8(nds, 0x04000240, 0x80);
	nds_arm9_write16(nds, 0x06800000, 0x1234);
	nds_arm9_write8(nds, 0x06800000, 0xFF);   /* ignored on ARM9 */
	assert(nds_arm9_read16(nds, 0x06800000) == 0x1234);

	/* Remap Bank A to Main Engine A BG (MST=1, OFS=0) -> data persists at 0x06000000. */
	nds_arm9_write8(nds, 0x04000240, 0x81);
	assert(nds_arm9_read16(nds, 0x06000000) == 0x1234);

	/* Overlapping banks A and B both mapped to ABG offset 0: reads OR, writes broadcast. */
	nds_arm9_write8(nds, 0x04000241, 0x80);
	nds_arm9_write16(nds, 0x06820000, 0x00F0);
	nds_arm9_write8(nds, 0x04000241, 0x81);
	assert(nds_arm9_read16(nds, 0x06000000) == (0x1234u | 0x00F0u));

	/* Bank C mapped to ARM7 VRAM (MST=2, OFS=0): ARM7 8-bit writes DO work. */
	nds_arm9_write8(nds, 0x04000242, 0x82);
	assert((nds_arm7_read8(nds, 0x04000240) & 1u) == 1u);
	nds_arm7_write8(nds, 0x06000005, 0xAB);
	assert(nds_arm7_read8(nds, 0x06000005) == 0xAB);

	/* Bank H to Sub BG ExtPal (MST=2), write via LCDC first. */
	nds_arm9_write8(nds, 0x04000248, 0x80);
	nds_arm9_write16(nds, 0x06898004, 0x7C1F);
	nds_arm9_write8(nds, 0x04000248, 0x82);
	assert(nds_vram_extpal_bg(&nds->vram, 1, 0, 2) == 0x7C1F);

	/* Palette and OAM: 16-bit works, 8-bit ignored. */
	nds_arm9_write16(nds, 0x05000002, 0x03E0);
	nds_arm9_write8(nds, 0x05000002, 0x00);
	assert(nds_arm9_read16(nds, 0x05000002) == 0x03E0);
	nds_arm9_write16(nds, 0x07000000, 0x4567);
	nds_arm9_write8(nds, 0x07000000, 0x00);
	assert(nds_arm9_read16(nds, 0x07000000) == 0x4567);

	/* GBA slot open bus. */
	assert(nds_arm9_read32(nds, 0x08000000) == 0xFFFFFFFFu);
	assert(nds_arm7_read16(nds, 0x0A000000) == 0xFFFFu);
}

static void test_cartridge(bb_nds *nds)
{
	uint8_t rom[0x2000];
	make_test_rom(rom, sizeof(rom));
	assert(bb_nds_load_rom(nds, rom, sizeof(rom)));

	/* ARM9 owns cart by default (EXMEMCNT bit 11 == 0). Enable AUXSPICNT + IRQ 19. */
	nds_arm9_write16(nds, 0x040001A0, 0xC000);
	/* Command 0x90: get chip ID (4 bytes = size code 7 -> bits 24..26 = 7). */
	nds_arm9_write32(nds, 0x040001A8, 0x00000090u);
	nds_arm9_write32(nds, 0x040001AC, 0);
	nds_arm9_write32(nds, 0x040001A4, 0xA7000000u);
	assert(nds_arm9_read32(nds, 0x040001A4) & (1u << 23));
	assert(nds_arm9_read32(nds, 0x04100010) == 0x00001FC2u);
	assert((nds_arm9_read32(nds, 0x040001A4) & (1u << 31)) == 0);
	assert(nds_arm9_read32(nds, 0x04000214) & NDS_IRQ_CARD_DATA);
	nds_arm9_write32(nds, 0x04000214, NDS_IRQ_CARD_DATA);

	/* Command 0xB7: read 512 bytes (size code 1) from ROM offset 0x00001000. */
	nds_arm9_write32(nds, 0x040001A8, 0x001000B7u);   /* cmd[0]=0xB7, addr=0x00001000 big-endian -> 00,00,10,00 */
	nds_arm9_write8(nds, 0x040001A8, 0xB7);
	nds_arm9_write8(nds, 0x040001A9, 0x00);
	nds_arm9_write8(nds, 0x040001AA, 0x00);
	nds_arm9_write8(nds, 0x040001AB, 0x10);
	nds_arm9_write8(nds, 0x040001AC, 0x00);
	nds_arm9_write32(nds, 0x040001A4, 0xA1000000u);
	for (uint32_t i = 0; i < 128; i++) {
		assert(nds_arm9_read32(nds, 0x040001A4) & (1u << 23));
		uint32_t w = nds_arm9_read32(nds, 0x04100010);
		assert(w == (0xA5000000u | (0x1000u + i * 4u)));
	}
	assert((nds_arm9_read32(nds, 0x040001A4) & (1u << 31)) == 0);
	assert(nds_arm9_read32(nds, 0x04000214) & NDS_IRQ_CARD_DATA);

	/* Switch ownership to ARM7 (EXMEMCNT bit 11 = 1): ARM9 reads 0, ARM7 reads chip ID. */
	nds_arm9_write16(nds, 0x04000204, 1u << 11);
	nds_arm7_write16(nds, 0x040001A0, 0x8000);
	nds_arm7_write32(nds, 0x040001A8, 0x000000B8u);
	nds_arm7_write32(nds, 0x040001A4, 0xA7000000u);
	assert(nds_arm9_read32(nds, 0x04100010) == 0);
	assert(nds_arm7_read32(nds, 0x04100010) == 0x00001FC2u);
}

int main(void)
{
	bb_nds *nds = bb_nds_create();
	assert(nds);
	test_ram_and_swram(nds);
	test_cp15_and_tcm(nds);
	test_vram_palette_oam_gba(nds);
	test_cartridge(nds);
	bb_nds_destroy(nds);
	puts("nds: memory map, CP15/TCM, VRAM and cartridge tests PASS");
	return 0;
}
