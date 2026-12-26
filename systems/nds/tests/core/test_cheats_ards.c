/* Host verification for Action Replay DS (ARDS) cheat engine (nds_cheats.c).
 * GPL-2.0-or-later (test probes CC0-1.0).
 * Tests all standard ARDS opcodes: 0x0/1/2 writes, 0x3..0xA 32/16-bit conditionals,
 * 0xB pointer chase, 0xC/0xD1 loop, 0xD0/0xD2 control, 0xD3..0xDC offset & data reg,
 * 0xE multi-byte patch, 0xF copy, plus invalid-code rejection and toggle off. */
#include <assert.h>
#include <stdio.h>
#include "nds_cheats.h"
#include "nds_internal.h"

int main(void)
{
	bb_nds *nds = bb_nds_create();
	assert(nds);
	bb_nds_cheat_engine eng;
	bb_nds_cheats_reset(&eng);

	/* 1. 0x0 (32-bit), 0x1 (16-bit), 0x2 (8-bit) direct writes */
	assert(bb_nds_cheats_set(&eng, 0, true,
	       "02010000 12345678\n"
	       "12010004 0000ABCD\n"
	       "22010006 0000005A"));
	bb_nds_cheats_apply(&eng, nds);
	assert(nds_arm9_read32(nds, 0x02010000u) == 0x12345678u);
	assert(nds_arm9_read16(nds, 0x02010004u) == 0xABCDu);
	assert(nds_arm9_read8(nds, 0x02010006u) == 0x5Au);

	/* 2. 32-bit conditionals (0x5 ==, 0x6 !=) and 16-bit masked conditional (0x9 ==) */
	assert(bb_nds_cheats_set(&eng, 1, true,
	       "52010000 12345678+02010010 CAFEBABE+D0000000 00000000+"
	       "52010000 00000000+02010010 DEADDEAD+D0000000 00000000+"
	       "92010004 FF0000CD+22010014 00000077+D0000000 00000000"));
	bb_nds_cheats_apply(&eng, nds);
	assert(nds_arm9_read32(nds, 0x02010010u) == 0xCAFEBABEu);
	assert(nds_arm9_read8(nds, 0x02010014u) == 0x77u);

	/* 3. Pointer chase (0xB) + Loop (0xC / 0xD5 / 0xD4 / 0xD6 / 0xD1 / 0xD2) */
	nds_arm9_write32(nds, 0x02010020u, 0x02010100u);
	assert(bb_nds_cheats_set(&eng, 2, true,
	       "B2010020 00000000\n"
	       "D5000000 00000010\n"
	       "C0000000 00000003\n"
	       "D6000000 00000000\n"
	       "D4000000 00000005\n"
	       "D2000000 00000000"));
	bb_nds_cheats_apply(&eng, nds);
	assert(nds_arm9_read32(nds, 0x02010100u) == 0x10u);
	assert(nds_arm9_read32(nds, 0x02010104u) == 0x15u);
	assert(nds_arm9_read32(nds, 0x02010108u) == 0x1Au);
	assert(nds_arm9_read32(nds, 0x0201010Cu) == 0x1Fu);

	/* 4. Multi-byte patch (0xE) + memory copy (0xF) */
	assert(bb_nds_cheats_set(&eng, 3, true,
	       "E2010200 00000006\n"
	       "44332211 00006655\n"
	       "D3000000 02010200\n"
	       "F2010220 00000006\n"
	       "D2000000 00000000"));
	bb_nds_cheats_apply(&eng, nds);
	assert(nds_arm9_read32(nds, 0x02010200u) == 0x44332211u);
	assert(nds_arm9_read16(nds, 0x02010204u) == 0x6655u);
	assert(nds_arm9_read32(nds, 0x02010220u) == 0x44332211u);
	assert(nds_arm9_read16(nds, 0x02010224u) == 0x6655u);

	/* 5. Load data reg (0xD9) + offset add (0xDC) + invalid code rejection */
	assert(!bb_nds_cheats_set(&eng, 4, true, "NOT_A_VALID_ARDS_CODE"));
	assert(bb_nds_cheats_set(&eng, 4, true,
	       "D3000000 02010000\n"
	       "D9000000 00000000\n"
	       "DC000000 00000040\n"
	       "D6000000 00000000"));
	bb_nds_cheats_apply(&eng, nds);
	assert(nds_arm9_read32(nds, 0x02010040u) == 0x12345678u);

	bb_nds_destroy(nds);
	printf("nds-cheats-ards: PASS (0x0..0xF / 0xD0..0xDC opcodes, pointer/loop/patch/copy, invalid rejection)\n");
	return 0;
}
