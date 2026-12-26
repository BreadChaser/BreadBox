/* Host verification for M7 groundwork: versioned checksummed save states, keep_battery
 * protection, SPI cartridge backup, cheat RAM write, and BreadBox XOR-RLE rewind delta cost.
 * GPL-2.0-or-later (test probes CC0-1.0). */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nds_internal.h"

/* Exact BreadBox retro_rewind.c XOR run-length delta encoder & applier */
static size_t rewind_xor_encode(const uint32_t *a, const uint32_t *b, size_t words, uint32_t *out)
{
	size_t i = 0, o = 0;
	while (i < words) {
		uint32_t z = 0, l = 0;
		while (i + z < words && a[i + z] == b[i + z]) z++;
		size_t s = i + z;
		while (s + l < words && a[s + l] != b[s + l]) l++;
		out[o++] = z;
		out[o++] = l;
		for (uint32_t k = 0; k < l; k++) out[o++] = a[s + k] ^ b[s + k];
		i = s + l;
	}
	return o * 4u;
}

static void rewind_xor_apply(uint32_t *state, const uint32_t *d, size_t bytes)
{
	size_t n = bytes / 4u, o = 0, i = 0;
	while (o < n) {
		uint32_t z = d[o++], l = d[o++];
		i += z;
		for (uint32_t k = 0; k < l; k++) state[i++] ^= d[o++];
	}
}

static void test_spi_backup_and_cheats(void)
{
	bb_nds *nds = bb_nds_create();
	assert(nds);
	void *bptr = NULL; size_t bsz = 0;
	assert(bb_nds_battery_data(nds, &bptr, &bsz) && bptr && bsz == NDS_BACKUP_DEFAULT_SIZE);
	assert(bb_nds_battery_generation(nds) == 0u);

	/* JEDEC RDID via AUXSPICNT (bit15 enable, bit13 serial SPI mode, bit6 hold CS) */
	nds_arm9_write16(nds, 0x040001A0u, 0xA040u);
	nds_arm9_write8(nds, 0x040001A2u, 0x9Fu);
	nds_arm9_write8(nds, 0x040001A2u, 0x00u); assert(nds_arm9_read8(nds, 0x040001A2u) == 0x20u);
	nds_arm9_write8(nds, 0x040001A2u, 0x00u); assert(nds_arm9_read8(nds, 0x040001A2u) == 0x40u);
	nds_arm9_write16(nds, 0x040001A0u, 0xA000u);
	nds_arm9_write8(nds, 0x040001A2u, 0x00u); assert(nds_arm9_read8(nds, 0x040001A2u) == 0x12u);

	/* WREN (0x06), then Page Write (0x0A) 4 bytes at 0x001234 */
	nds_arm9_write16(nds, 0x040001A0u, 0xA000u);
	nds_arm9_write8(nds, 0x040001A2u, 0x06u);
	nds_arm9_write16(nds, 0x040001A0u, 0xA040u);
	nds_arm9_write8(nds, 0x040001A2u, 0x0Au);
	nds_arm9_write8(nds, 0x040001A2u, 0x00u);
	nds_arm9_write8(nds, 0x040001A2u, 0x12u);
	nds_arm9_write8(nds, 0x040001A2u, 0x34u);
	nds_arm9_write8(nds, 0x040001A2u, 0xDEu);
	nds_arm9_write8(nds, 0x040001A2u, 0xADu);
	nds_arm9_write8(nds, 0x040001A2u, 0xBEu);
	nds_arm9_write16(nds, 0x040001A0u, 0xA000u);
	nds_arm9_write8(nds, 0x040001A2u, 0xEFu);
	assert(bb_nds_battery_generation(nds) == 4u);

	/* Read back via SPI READ (0x03) */
	nds_arm9_write16(nds, 0x040001A0u, 0xA040u);
	nds_arm9_write8(nds, 0x040001A2u, 0x03u);
	nds_arm9_write8(nds, 0x040001A2u, 0x00u);
	nds_arm9_write8(nds, 0x040001A2u, 0x12u);
	nds_arm9_write8(nds, 0x040001A2u, 0x34u);
	nds_arm9_write8(nds, 0x040001A2u, 0x00u); assert(nds_arm9_read8(nds, 0x040001A2u) == 0xDEu);
	nds_arm9_write8(nds, 0x040001A2u, 0x00u); assert(nds_arm9_read8(nds, 0x040001A2u) == 0xADu);
	nds_arm9_write8(nds, 0x040001A2u, 0x00u); assert(nds_arm9_read8(nds, 0x040001A2u) == 0xBEu);
	nds_arm9_write16(nds, 0x040001A0u, 0xA000u);
	nds_arm9_write8(nds, 0x040001A2u, 0x00u); assert(nds_arm9_read8(nds, 0x040001A2u) == 0xEFu);

	/* Cheat RAM write hook */
	bb_nds_cheat_write(nds, 0x02050000u, 0xCAFEBABEu, 4u);
	assert(bb_nds_read_main_ram32(nds, 0x050000u) == 0xCAFEBABEu);
	bb_nds_destroy(nds);
}

static void test_state_roundtrip_and_rewind(const char *rom_path)
{
	FILE *f = fopen(rom_path, "rb");
	assert(f);
	fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
	uint8_t *rom = malloc((size_t)sz);
	assert(rom && fread(rom, 1, (size_t)sz, f) == (size_t)sz);
	fclose(f);

	bb_nds *nds = bb_nds_create();
	assert(nds && bb_nds_load_rom(nds, rom, (uint32_t)sz));
	assert(bb_nds_backup_set_type(nds, BB_NDS_BACKUP_FLASH_256K));

	size_t st_sz = bb_nds_state_size(nds);
	size_t words = (st_sz + 3u) / 4u;
	uint8_t *s0 = calloc(words, 4u);
	uint8_t *s1 = calloc(words, 4u);
	uint32_t *delta = malloc(words * 6u + 64u);
	assert(s0 && s1 && delta);

	/* Run 6 frames, save state s0 */
	for (unsigned i = 0; i < 6u; i++) bb_nds_run_frame(nds);
	size_t len0 = 0;
	assert(bb_nds_state_save(nds, s0, words * 4u, &len0) && len0 == st_sz);

	/* Mutate battery after s0 to test keep_battery=true protection! */
	void *bptr = NULL; size_t bsz = 0;
	assert(bb_nds_battery_data(nds, &bptr, &bsz));
	((uint8_t *)bptr)[0x100] = 0x5Au;

	/* Run 10 more frames (one BB_REWIND_INTERVAL), save s1 and capture ground-truth digest + FBs */
	for (unsigned i = 0; i < 10u; i++) bb_nds_run_frame(nds);
	size_t len1 = 0;
	assert(bb_nds_state_save(nds, s1, words * 4u, &len1) && len1 == st_sz);
	bb_nds_digest d_ref;
	bb_nds_digest_state(nds, &d_ref);
	uint16_t top_ref[BB_NDS_SCREEN_W * BB_NDS_SCREEN_H];
	uint16_t bot_ref[BB_NDS_SCREEN_W * BB_NDS_SCREEN_H];
	memcpy(top_ref, bb_nds_top_fb(nds), sizeof(top_ref));
	memcpy(bot_ref, bb_nds_bottom_fb(nds), sizeof(bot_ref));

	/* Corrupted checksum & wrong magic must fail cleanly WITHOUT altering live state! */
	s0[sizeof(uint32_t) * 4u] ^= 0xFFu;
	assert(bb_nds_state_load(nds, s0, st_sz, true) == 1); /* BB_STATE_DAMAGED */
	s0[sizeof(uint32_t) * 4u] ^= 0xFFu;
	s0[0] ^= 1u;
	assert(bb_nds_state_load(nds, s0, st_sz, true) == 3); /* BB_STATE_OTHER */
	s0[0] ^= 1u;
	assert(bb_nds_state_load(nds, s0, 16u, true) == 1);   /* truncated */
	bb_nds_digest d_after_bad;
	bb_nds_digest_state(nds, &d_after_bad);
	assert(memcmp(&d_ref, &d_after_bad, sizeof(d_ref)) == 0);

	/* Measure BreadBox XOR-RLE rewind delta from s0 -> s1, rewind s1 back to s0, and reload! */
	size_t delta_bytes = rewind_xor_encode((const uint32_t *)s0, (const uint32_t *)s1, words, delta);
	rewind_xor_apply((uint32_t *)s1, delta, delta_bytes);
	assert(memcmp(s0, s1, st_sz) == 0);

	/* Load rewound s0 with keep_battery=true: battery byte 0x5A MUST survive! */
	assert(bb_nds_state_load(nds, s1, st_sz, true) == 0);
	assert(((uint8_t *)bptr)[0x100] == 0x5Au);

	/* Re-run 10 frames from restored s0 -> MUST match ground-truth digest & both FBs bit-for-bit! */
	for (unsigned i = 0; i < 10u; i++) bb_nds_run_frame(nds);
	bb_nds_digest d_replay;
	bb_nds_digest_state(nds, &d_replay);
	assert(memcmp(&d_ref, &d_replay, sizeof(d_ref)) == 0);
	assert(memcmp(top_ref, bb_nds_top_fb(nds), sizeof(top_ref)) == 0);
	assert(memcmp(bot_ref, bb_nds_bottom_fb(nds), sizeof(bot_ref)) == 0);

	printf("nds-state-rewind: M7 PASS (state=%zu KiB, 10f XOR delta=%zu B [%.1fx], roundtrip bit-exact, keep_battery=PASS, corrupt=PASS)\n",
	       st_sz / 1024u, delta_bytes, (double)st_sz / (double)(delta_bytes ? delta_bytes : 1u));

	free(delta); free(s1); free(s0);
	bb_nds_destroy(nds);
	free(rom);
}

int main(int argc, char **argv)
{
	assert(argc >= 2);
	test_spi_backup_and_cheats();
	test_state_roundtrip_and_rewind(argv[1]);
	return 0;
}
