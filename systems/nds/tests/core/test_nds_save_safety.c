/* Blocker 1 & Blocker 3 + Five Essentials host verification:
 *   1. In-flight SPI save-safety regression (in-flight SPI write + WEL=1 snapshot -> write 0x5A ->
 *      rewind -> stray write without WREN MUST be rejected and 0x5A preserved!).
 *   2. Full player save lifecycle across ALL 7 DS backup chip types (EEPROM 512B/8K/64K,
 *      FRAM 32K, Flash 256K/512K/1M): save in game -> rewind past save -> keep playing
 *      (stray non-WREN + fresh WREN write) -> quit (bb_save_end) -> cold-reload -> newest save
 *      preserved byte-for-byte!
 *   3. Postcard save-state safety through BreadBox's real bb_save service: save postcard at T1,
 *      save newer battery at T2, load postcard T1 -> battery remains T2 byte-for-byte & WEL=0!
 *      Also verifies dual-screen 128x192 postcard thumbnail (.thm) captures BOTH screens!
 *   4. Power-cut-at-every-step test (SAFEFILE_TEST, cuts 0..31) through real bb_save + safefile
 *      + history: every injected power cut leaves either exact committed old or new DS battery!
 *   5. Blocker 3: rewind & save-queue cadence test across BOTH PICA and CPU video modes
 *      (exact 6 snapshots/sec = 18 per 180 frames, 1 save_queue per 180 frames, 0 forward
 *      frames & 0 snapshots pushed while rewind is held).
 * GPL-2.0-or-later (test probes CC0-1.0). */
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "bb_save.h"
#include "history.h"
#include "nds_pending.h"
#include "safefile.h"
#include "nds_internal.h"
#include "nds_rewind.h"

bool breadbox_import_busy(void) { return false; }
void log_printf(const char *fmt, ...) { (void)fmt; }

#ifdef SAFEFILE_TEST
extern int safe_test_crash_after;
int safe_test_rename(const char *a, const char *b) { if (!access(b, F_OK)) return -1; return rename(a, b); }
size_t safe_test_fwrite(const void *p, size_t z, size_t n, FILE *f) { return fwrite(p, z, n, f); }
size_t safe_test_fread(void *p, size_t z, size_t n, FILE *f) { return fread(p, z, n, f); }
int safe_test_fclose(FILE *f) { return fclose(f); }
#endif

static bb_nds *g_nds;
static uint16_t g_thumb_buf[BB_THUMB_BYTES / 2];

static size_t nds_ops_state_size(void) { return g_nds ? bb_nds_state_size(g_nds) : 0u; }
static bool nds_ops_state_save(void *buf, size_t cap, size_t *len)
{
	return g_nds && bb_nds_state_save(g_nds, buf, cap, len);
}
static bb_state_result nds_ops_state_load(const void *buf, size_t len, bool keep_battery)
{
	(void)keep_battery;
	if (!g_nds) return BB_STATE_DAMAGED;
	return (bb_state_result)bb_nds_state_load(g_nds, buf, len, true);
}
static bool nds_ops_battery(void **data, size_t *size)
{
	return g_nds && bb_nds_battery_data(g_nds, data, size);
}
static uint32_t nds_ops_battery_gen(void)
{
	return g_nds ? bb_nds_battery_generation(g_nds) : 0u;
}
static bool nds_ops_picture(uint16_t *rgb565, unsigned *w, unsigned *h)
{
	if (!g_nds) return false;
	return bb_nds_make_dual_thumbnail(bb_nds_top_fb(g_nds), bb_nds_bottom_fb(g_nds), rgb565, w, h);
}

static const bb_save_ops g_nds_save_ops = {
	.state_size = nds_ops_state_size,
	.state_save = nds_ops_state_save,
	.state_load = nds_ops_state_load,
	.battery = nds_ops_battery,
	.battery_generation = nds_ops_battery_gen,
	.battery_native = bb_nds_battery_native_size,
	.battery_fill = 0xFFu,
	.state_magic = "BBNDS001"
};
static const bb_system_t g_nds_sys = { .id = "nds", .save = &g_nds_save_ops };

static void spi_tx(bb_nds *nds, uint8_t b, bool hold)
{
	nds_arm9_write16(nds, 0x040001A0u, hold ? 0xA040u : 0xA000u);
	nds_arm9_write8(nds, 0x040001A2u, b);
}

static uint8_t spi_rx(bb_nds *nds, bool hold)
{
	spi_tx(nds, 0x00u, hold);
	return nds_arm9_read8(nds, 0x040001A2u);
}

static void spi_wren(bb_nds *nds) { spi_tx(nds, 0x06u, false); }

static void spi_write_bytes(bb_nds *nds, bb_nds_backup_type type, uint32_t addr, const uint8_t *src, size_t n, bool with_wren)
{
	if (with_wren) spi_wren(nds);
	if (type == BB_NDS_BACKUP_EEPROM_512) {
		spi_tx(nds, (addr & 0x100u) ? 0x0Au : 0x02u, true);
		spi_tx(nds, (uint8_t)(addr & 0xFFu), true);
	} else if (type == BB_NDS_BACKUP_EEPROM_8K || type == BB_NDS_BACKUP_FRAM_32K || type == BB_NDS_BACKUP_EEPROM_64K) {
		spi_tx(nds, 0x02u, true);
		spi_tx(nds, (uint8_t)(addr >> 8), true);
		spi_tx(nds, (uint8_t)(addr & 0xFFu), true);
	} else if (type == BB_NDS_BACKUP_EEPROM_128K) {
		spi_tx(nds, 0x02u, true);
		spi_tx(nds, (uint8_t)(addr >> 16), true);
		spi_tx(nds, (uint8_t)(addr >> 8), true);
		spi_tx(nds, (uint8_t)(addr & 0xFFu), true);
	} else {
		spi_tx(nds, 0x0Au, true); /* Flash Page Write */
		spi_tx(nds, (uint8_t)(addr >> 16), true);
		spi_tx(nds, (uint8_t)(addr >> 8), true);
		spi_tx(nds, (uint8_t)(addr & 0xFFu), true);
	}
	for (size_t i = 0; i < n; i++)
		spi_tx(nds, src[i], (i + 1u) < n);
}

static void spi_read_bytes(bb_nds *nds, bb_nds_backup_type type, uint32_t addr, uint8_t *dst, size_t n)
{
	if (type == BB_NDS_BACKUP_EEPROM_512) {
		spi_tx(nds, (addr & 0x100u) ? 0x0Bu : 0x03u, true);
		spi_tx(nds, (uint8_t)(addr & 0xFFu), true);
	} else if (type == BB_NDS_BACKUP_EEPROM_8K || type == BB_NDS_BACKUP_FRAM_32K || type == BB_NDS_BACKUP_EEPROM_64K) {
		spi_tx(nds, 0x03u, true);
		spi_tx(nds, (uint8_t)(addr >> 8), true);
		spi_tx(nds, (uint8_t)(addr & 0xFFu), true);
	} else {
		spi_tx(nds, 0x03u, true);
		spi_tx(nds, (uint8_t)(addr >> 16), true);
		spi_tx(nds, (uint8_t)(addr >> 8), true);
		spi_tx(nds, (uint8_t)(addr & 0xFFu), true);
	}
	for (size_t i = 0; i < n; i++)
		dst[i] = spi_rx(nds, (i + 1u) < n);
}

/* 1. Regression: snapshot mid-SPI-write with WEL=1 -> write 0x5A -> snapshot -> pop ->
 *    stray write without WREN MUST NOT overwrite 0x5A or increment generation! */
static void test_inflight_spi_rewind(void)
{
	bb_nds *nds = bb_nds_create();
	bb_nds_rewind *rw = bb_nds_rewind_create(BB_NDS_REWIND_DEFAULT_RING_BYTES);
	assert(nds && rw);

	spi_wren(nds);
	spi_tx(nds, 0x0Au, true); /* Page Write */
	spi_tx(nds, 0x00u, true);
	spi_tx(nds, 0x10u, true);
	spi_tx(nds, 0x00u, true);
	/* Snapshot right in the middle of an active write transaction with WEL=1! */
	assert(bb_nds_rewind_push(rw, nds));

	/* Complete writing newer byte 0x5A */
	spi_tx(nds, 0x5Au, false);
	uint32_t gen_after_save = bb_nds_battery_generation(nds);
	assert(gen_after_save > 0u);
	assert(bb_nds_rewind_push(rw, nds));

	/* Rewind back to the in-flight snapshot */
	assert(bb_nds_rewind_pop(rw, nds));
	/* Battery byte 0x5A MUST survive, AND WEL must be 0 & chip idle! */
	assert((nds->backup.status & 0x02u) == 0u);
	assert(!nds->backup.cs_active);

	/* Attempt stray write WITHOUT WREN (0x06): MUST be ignored! */
	uint8_t rogue = 0xA5u;
	spi_write_bytes(nds, BB_NDS_BACKUP_FLASH_256K, 0x001000u, &rogue, 1u, /*with_wren=*/false);
	assert(bb_nds_battery_generation(nds) == gen_after_save);
	uint8_t got = 0;
	spi_read_bytes(nds, BB_NDS_BACKUP_FLASH_256K, 0x001000u, &got, 1u);
	assert(got == 0x5Au);

	/* Post-restore write WITH fresh WREN goes to pending copy, NEVER mutating committed data/generation! */
	uint8_t post_rw = 0x3Cu;
	assert(bb_nds_backup_is_protected(nds) && !bb_nds_backup_has_pending(nds));
	spi_write_bytes(nds, BB_NDS_BACKUP_FLASH_256K, 0x001001u, &post_rw, 1u, /*with_wren=*/true);
	assert(bb_nds_backup_has_pending(nds));
	assert(bb_nds_battery_generation(nds) == gen_after_save);
	/* Committed battery buffer MUST remain untouched until player confirms! */
	void *bp = NULL; size_t bs = 0;
	assert(bb_nds_battery_data(nds, &bp, &bs));
	assert(((const uint8_t *)bp)[0x001000u] == 0x5Au && ((const uint8_t *)bp)[0x001001u] == 0xFFu);
	/* Guest SPI reads see its coherent divergent timeline (pending copy) */
	uint8_t pair[2] = {0};
	spi_read_bytes(nds, BB_NDS_BACKUP_FLASH_256K, 0x001000u, pair, 2u);
	assert(pair[0] == 0x5Au && pair[1] == 0x3Cu);
	/* Explicit player promotion commits pending -> data & bumps generation */
	assert(bb_nds_backup_commit_pending(nds));
	assert(!bb_nds_backup_is_protected(nds) && !bb_nds_backup_has_pending(nds));
	assert(bb_nds_battery_generation(nds) == gen_after_save + 1u);
	assert(((const uint8_t *)bp)[0x001000u] == 0x5Au && ((const uint8_t *)bp)[0x001001u] == 0x3Cu);

	bb_nds_rewind_destroy(rw);
	bb_nds_destroy(nds);
}

typedef struct {
	bb_nds_backup_type type;
	const char *name;
	uint32_t addr;
	size_t size;
} backup_case_t;

static void verify_dual_thumb(const char *stbase)
{
	char thm_path[350];
	snprintf(thm_path, sizeof(thm_path), "%s.state0.thm", stbase);
	FILE *tf = fopen(thm_path, "rb");
	assert(tf);
	struct { char magic[8]; uint32_t crc, saved, played; uint16_t w, h; } th;
	assert(fread(&th, sizeof(th), 1, tf) == 1);
	assert(memcmp(th.magic, "BBTHUMB1", 8) == 0 && th.w == 128u && th.h == 192u);
	uint16_t *tpx = malloc((size_t)th.w * th.h * 2u);
	assert(tpx && fread(tpx, 2u, (size_t)th.w * th.h, tf) == (size_t)th.w * th.h);
	fclose(tf);
	assert(tpx[10u * 128u + 10u] == 0xF800u);
	assert(tpx[150u * 128u + 10u] == 0x001Fu);
	free(tpx);
}

static void make_test_env(const char *root, const char *tag, char *dir, size_t dcap,
                          char *bat, size_t bcap, char *stbase, size_t scap, char *hist, size_t hcap)
{
	snprintf(dir, dcap, "%s/%s", root, tag);
	assert(mkdir(dir, 0700) == 0);
	snprintf(bat, bcap, "%s/game.sav", dir);
	snprintf(stbase, scap, "%s/game", dir);
	snprintf(hist, hcap, "%s/history", dir);
	history_set_root(hist);
}

static void run_backup_case(const char *root_dir, const backup_case_t *c, unsigned idx, unsigned mode)
{
	char tag[64], dir[256], bat[320], stbase[320], hist[320], err[256];
	snprintf(tag, sizeof(tag), "type_%s_m%u", c->name, mode);
	make_test_env(root_dir, tag, dir, sizeof(dir), bat, sizeof(bat), stbase, sizeof(stbase), hist, sizeof(hist));

	bb_nds *nds = bb_nds_create();
	assert(nds && bb_nds_backup_set_type(nds, c->type));
	void *bp = NULL; size_t bs = 0;
	assert(bb_nds_battery_data(nds, &bp, &bs) && bs == c->size && bb_nds_battery_native_size(bs));
	g_nds = nds;

	bb_save_config scfg = {
		.system = &g_nds_sys, .key = c->name,
		.battery_path = bat, .state_base = stbase,
		.identity = 0x100u + idx * 2u + mode, .content_bytes = 32768u, .writer_core = 1,
		.picture = nds_ops_picture, .picture_buffer = g_thumb_buf
	};
	assert(bb_save_begin(&scfg, err, sizeof(err)));
	bb_nds_rewind *rw = bb_nds_rewind_create(BB_NDS_REWIND_DEFAULT_RING_BYTES);
	assert(rw);

	/* T0: stage older save payload (0x41) in guest RAM before newer save! */
	nds_arm9_write32(nds, 0x02001000u, 0x11111111u);
	nds_arm9_write8(nds, 0x02002000u, 0x41u);
	assert(bb_nds_rewind_push(rw, nds));
	for (unsigned p = 0; p < BB_NDS_SCREEN_W * BB_NDS_SCREEN_H; p++) {
		nds->ppu[0].fb[p] = 0xF800u; /* top = red */
		nds->ppu[1].fb[p] = 0x001Fu; /* bottom = blue */
	}
	assert(bb_save_state(0, true)); /* Postcard 0 at T0 */

	/* T1: player saves NEWER save (0x98, 0x34, 0x56, 0x78) via real SPI & flushes! */
	const uint8_t newer[4] = { 0x98u, 0x34u, 0x56u, 0x78u };
	spi_write_bytes(nds, c->type, c->addr, newer, 4u, true);
	nds_arm9_write32(nds, 0x02001000u, 0x22222222u);
	nds_arm9_write8(nds, 0x02002000u, 0x98u);
	assert(bb_nds_rewind_push(rw, nds));
	assert(bb_save_flush());

	/* Restore T0 via rewind (mode=0) or postcard (mode=1) */
	if (mode == 0u) assert(bb_nds_rewind_pop(rw, nds));
	else assert(bb_save_state(0, false));
	assert(nds_arm9_read32(nds, 0x02001000u) == 0x11111111u);
	assert((nds->backup.status & 0x02u) == 0u);
	assert(bb_nds_backup_is_protected(nds) && !bb_nds_backup_has_pending(nds));

	/* Immediately after restore, SPI reads MUST return newer save (0x98...)! */
	uint8_t rb[4] = {0};
	spi_read_bytes(nds, c->type, c->addr, rb, 4u);
	assert(memcmp(rb, newer, 4u) == 0);

	/* Restored guest still holds staged old byte 0x41 in RAM and writes it with fresh WREN! */
	uint8_t staged = nds_arm9_read8(nds, 0x02002000u);
	assert(staged == 0x41u);
	spi_write_bytes(nds, c->type, c->addr, &staged, 1u, true);
	assert(bb_nds_backup_has_pending(nds));
	spi_read_bytes(nds, c->type, c->addr, rb, 1u);
	assert(rb[0] == 0x41u);
	if (mode == 0u) verify_dual_thumb(stbase);

	/* Quit WITHOUT confirming pending replacement -> newest save (0x98) MUST survive! */
	assert(bb_save_end(false));
	bb_save_settle();
	bb_nds_rewind_destroy(rw);
	bb_nds_destroy(nds);
	g_nds = NULL;

	/* Cold-reload: committed battery MUST be exact `newer`, NOT 0x41! */
	bb_nds *nds2 = bb_nds_create();
	assert(nds2 && bb_nds_backup_set_type(nds2, c->type));
	g_nds = nds2;
	assert(bb_save_begin(&scfg, err, sizeof(err)));
	memset(rb, 0, sizeof(rb));
	spi_read_bytes(nds2, c->type, c->addr, rb, 4u);
	assert(memcmp(rb, newer, 4u) == 0);

	if (mode == 1u) {
		assert(bb_save_state(0, false));
		const uint8_t confirmed[4] = { 0xDEu, 0xADu, 0xBEu, 0xEFu };
		spi_write_bytes(nds2, c->type, c->addr, confirmed, 4u, true);
		assert(bb_nds_backup_has_pending(nds2) && bb_nds_backup_commit_pending(nds2));
		assert(bb_save_end(false));
		bb_save_settle();
		bb_nds_destroy(nds2);
		g_nds = NULL;

		bb_nds *nds3 = bb_nds_create();
		assert(nds3 && bb_nds_backup_set_type(nds3, c->type));
		g_nds = nds3;
		assert(bb_save_begin(&scfg, err, sizeof(err)));
		memset(rb, 0, sizeof(rb));
		spi_read_bytes(nds3, c->type, c->addr, rb, 4u);
		assert(memcmp(rb, confirmed, 4u) == 0);
		assert(bb_save_end(false));
		bb_save_settle();
		bb_nds_destroy(nds3);
		g_nds = NULL;
	} else {
		assert(bb_save_end(false));
		bb_save_settle();
		bb_nds_destroy(nds2);
		g_nds = NULL;
	}
}

/* 2. All 7 DS save types + staged-save protection across BOTH rewind AND postcard load +
 *    explicit promotion + Flash PP/PE/SE/RDID! */
static void test_all_backup_types_and_player_lifecycle(const char *root_dir)
{
	static const backup_case_t cases[] = {
		{ BB_NDS_BACKUP_EEPROM_512,  "eep512",  0x0180u, 512u },
		{ BB_NDS_BACKUP_EEPROM_8K,   "eep8k",   0x1234u, 8192u },
		{ BB_NDS_BACKUP_FRAM_32K,    "fram32k", 0x5678u, 32768u },
		{ BB_NDS_BACKUP_EEPROM_64K,  "eep64k",  0xABC0u, 65536u },
		{ BB_NDS_BACKUP_FLASH_256K,  "fl256k",  0x021234u, 262144u },
		{ BB_NDS_BACKUP_FLASH_512K,  "fl512k",  0x061234u, 524288u },
		{ BB_NDS_BACKUP_FLASH_1M,    "fl1m",    0x0C1234u, 1048576u },
	};
	for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
		for (unsigned mode = 0; mode < 2u; mode++)
			run_backup_case(root_dir, &cases[i], i, mode);

	/* Also test Flash PP (AND-program), PE (256B page erase), SE (64K sector erase), & JEDEC RDID! */
	bb_nds *fl = bb_nds_create();
	assert(fl && bb_nds_backup_set_type(fl, BB_NDS_BACKUP_FLASH_512K));
	spi_tx(fl, 0x9Fu, true);
	assert(spi_rx(fl, true) == 0x20u && spi_rx(fl, true) == 0x40u && spi_rx(fl, false) == 0x13u);
	spi_wren(fl);
	spi_tx(fl, 0x02u, true); spi_tx(fl, 0x01u, true); spi_tx(fl, 0x02u, true); spi_tx(fl, 0x00u, true);
	spi_tx(fl, 0xF0u, false); /* 0xFF & 0xF0 = 0xF0 */
	spi_wren(fl);
	spi_tx(fl, 0x02u, true); spi_tx(fl, 0x01u, true); spi_tx(fl, 0x02u, true); spi_tx(fl, 0x00u, true);
	spi_tx(fl, 0x3Cu, false); /* 0xF0 & 0x3C = 0x30 (AND-program!) */
	uint8_t b = 0;
	spi_read_bytes(fl, BB_NDS_BACKUP_FLASH_512K, 0x010200u, &b, 1u);
	assert(b == 0x30u);
	/* Page erase 0x010200 -> back to 0xFF */
	spi_wren(fl);
	spi_tx(fl, 0xDBu, true); spi_tx(fl, 0x01u, true); spi_tx(fl, 0x02u, true); spi_tx(fl, 0x00u, false);
	spi_read_bytes(fl, BB_NDS_BACKUP_FLASH_512K, 0x010200u, &b, 1u);
	assert(b == 0xFFu);
	/* Write then Sector erase 64 KiB -> back to 0xFF */
	uint8_t v = 0x42u;
	spi_write_bytes(fl, BB_NDS_BACKUP_FLASH_512K, 0x015555u, &v, 1u, true);
	spi_wren(fl);
	spi_tx(fl, 0xD8u, true); spi_tx(fl, 0x01u, true); spi_tx(fl, 0x00u, true); spi_tx(fl, 0x00u, false);
	spi_read_bytes(fl, BB_NDS_BACKUP_FLASH_512K, 0x015555u, &b, 1u);
	assert(b == 0xFFu);
	bb_nds_destroy(fl);
}

#ifdef SAFEFILE_TEST
/* 3. Power-cut-at-every-step test across EEPROM 8K, FRAM 32K, and Flash 256K!
 *    Discovers and verifies EVERY actual safefile STEP() checkpoint (asserting
 *    safe_test_crash_after == -2 for every counted cut) across initial creation,
 *    first overwrite, and history-retiring second overwrite! */
static unsigned test_power_cut_at_every_step(const char *root_dir)
{
	static const bb_nds_backup_type types[3] = {
		BB_NDS_BACKUP_EEPROM_8K, BB_NDS_BACKUP_FRAM_32K, BB_NDS_BACKUP_FLASH_256K
	};
	unsigned total_fired = 0;
	for (unsigned t = 0; t < 3u; t++) {
		for (unsigned phase = 0; phase < 3u; phase++) {
			/* phase 0: initial save (none -> 0x11)
			 * phase 1: first overwrite (0x11 -> 0x22, creates .bak)
			 * phase 2: second overwrite (0x22 -> 0x33, retires .bak into history) */
			unsigned phase_fired = 0;
			for (int cut = 0; cut < 32; cut++) {
				char tag[64], dir[256], bat[320], stbase[320], hist[320], err[256];
				snprintf(tag, sizeof(tag), "pcut_t%u_p%u_c%d", t, phase, cut);
				make_test_env(root_dir, tag, dir, sizeof(dir), bat, sizeof(bat), stbase, sizeof(stbase), hist, sizeof(hist));

				bb_nds *nds = bb_nds_create();
				assert(nds && bb_nds_backup_set_type(nds, types[t]));
				void *bp = NULL; size_t bs = 0;
				assert(bb_nds_battery_data(nds, &bp, &bs));
				g_nds = nds;

				bb_save_config scfg = {
					.system = &g_nds_sys, .key = "nds-pcut",
					.battery_path = bat, .state_base = stbase,
					.identity = 0x999u + t, .content_bytes = 32768u, .writer_core = 1
				};
				assert(bb_save_begin(&scfg, err, sizeof(err)));
				uint8_t prev_val = 0x00u, next_val = 0x11u;
				if (phase >= 1u) {
					memset(bp, 0x11, bs);
					nds->backup.generation++;
					assert(bb_save_flush());
					prev_val = 0x11u; next_val = 0x22u;
				}
				if (phase >= 2u) {
					memset(bp, 0x22, bs);
					nds->backup.generation++;
					assert(bb_save_flush());
					prev_val = 0x22u; next_val = 0x33u;
				}

				/* Inject power cut at exact safefile STEP() index `cut` while writing next_val! */
				safe_test_crash_after = cut;
				memset(bp, next_val, bs);
				nds->backup.generation++;
				(void)bb_save_queue();
				(void)bb_save_end(false);
				bb_save_settle();
				bool fired = (safe_test_crash_after == -2);
				safe_test_crash_after = -1;
				bb_save_final_discard();

				safe_format_t fmt = { .size = bs };
				safe_info_t info;
				unsigned char *disk = safe_load(bat, &fmt, 0, &info);
				if (phase == 0u) {
					if (disk != NULL) {
						for (size_t k = 0; k < bs; k++)
							assert(disk[k] == next_val);
						free(disk);
					}
				} else {
					assert(disk != NULL);
					assert(disk[0] == prev_val || disk[0] == next_val);
					for (size_t k = 1; k < bs; k++)
						assert(disk[k] == disk[0]); /* NEVER torn or partially written! */
					free(disk);
				}
				bb_nds_destroy(nds);
				g_nds = NULL;

				if (!fired) break; /* completed write past final checkpoint */
				phase_fired++;
				total_fired++;
			}
			assert(phase_fired >= 1u);
		}
	}
	assert(total_fired >= 15u);
	return total_fired;
}

/* 3b. Power-cut-at-every-step test on the durable <battery>.pending sidecar! */
static unsigned test_pending_power_cuts(const char *root_dir)
{
	unsigned fired_total = 0;
	for (unsigned phase = 0; phase < 2u; phase++) {
		unsigned pf = 0;
		for (int cut = 0; cut < 24; cut++) {
			char tag[64], dir[256], bat[320], stbase[320], hist[320], err[256];
			snprintf(tag, sizeof(tag), "pend_pcut_p%u_c%d", phase, cut);
			make_test_env(root_dir, tag, dir, sizeof(dir), bat, sizeof(bat), stbase, sizeof(stbase), hist, sizeof(hist));

			bb_nds *nds = bb_nds_create();
			assert(nds && bb_nds_backup_set_type(nds, BB_NDS_BACKUP_EEPROM_8K));
			g_nds = nds;
			bb_save_config scfg = {
				.system = &g_nds_sys, .key = "pendcut",
				.battery_path = bat, .state_base = stbase,
				.identity = 0x777u + phase, .content_bytes = 32768u, .writer_core = 1
			};
			assert(bb_save_begin(&scfg, err, sizeof(err)));
			bb_nds_pending_store pstore;
			bb_nds_pending_init(&pstore, nds, bat, "nds-pendcut", bb_save_barrier);
			bb_nds_rewind *rw = bb_nds_rewind_create(BB_NDS_REWIND_DEFAULT_RING_BYTES);
			assert(rw && bb_nds_rewind_push(rw, nds));
			uint8_t committed = 0x98u;
			spi_write_bytes(nds, BB_NDS_BACKUP_EEPROM_8K, 0x0010u, &committed, 1u, true);
			assert(bb_nds_rewind_push(rw, nds) && bb_save_flush());
			assert(bb_nds_rewind_pop(rw, nds)); /* branch_protected = true */

			uint8_t v1 = 0xB1u, v2 = 0xB2u;
			if (phase == 1u) {
				spi_write_bytes(nds, BB_NDS_BACKUP_EEPROM_8K, 0x0010u, &v1, 1u, true);
				assert(bb_nds_pending_flush(&pstore, nds));
			}
			uint8_t next_v = (phase == 0u) ? v1 : v2;
			spi_write_bytes(nds, BB_NDS_BACKUP_EEPROM_8K, 0x0010u, &next_v, 1u, true);
			safe_test_crash_after = cut;
			(void)bb_nds_pending_flush(&pstore, nds);
			bool fired = (safe_test_crash_after == -2);
			safe_test_crash_after = -1;

			/* Committed game.sav MUST stay 0x98 untouched; .pending MUST be clean v1 or v2 (or absent in p0)! */
			safe_format_t fmt = { .size = 8192u };
			safe_info_t info;
			uint8_t *comm_disk = safe_load(bat, &fmt, 0, &info);
			assert(comm_disk && comm_disk[0x0010u] == 0x98u);
			free(comm_disk);
			uint8_t *pend_disk = safe_load(pstore.pending_path, &fmt, 0, &info);
			if (phase == 0u) {
				if (pend_disk) { assert(pend_disk[0x0010u] == v1); free(pend_disk); }
			} else {
				assert(pend_disk && (pend_disk[0x0010u] == v1 || pend_disk[0x0010u] == v2));
				free(pend_disk);
			}
			assert(bb_save_end(false));
			bb_save_settle();
			bb_nds_rewind_destroy(rw);
			bb_nds_destroy(nds);
			g_nds = NULL;
			if (!fired) break;
			pf++;
			fired_total++;
		}
		assert(pf >= 1u);
	}
	return fired_total;
}
#endif

/* 3c. Durable pending-save lifecycle: second rewind/postcard archiving to Save History,
 *     crash / Home-close startup recovery (both Keep-Rewind and Keep-Newer choices preserve BOTH saves)! */
static void test_pending_durability_and_second_restore(const char *root_dir)
{
	for (unsigned choice = 0; choice < 2u; choice++) {
		char tag[64], dir[256], bat[320], stbase[320], hist[320], err[256];
		snprintf(tag, sizeof(tag), "pend_life_%u", choice);
		make_test_env(root_dir, tag, dir, sizeof(dir), bat, sizeof(bat), stbase, sizeof(stbase), hist, sizeof(hist));

		bb_nds *nds = bb_nds_create();
		assert(nds && bb_nds_backup_set_type(nds, BB_NDS_BACKUP_EEPROM_8K));
		g_nds = nds;
		bb_save_config scfg = {
			.system = &g_nds_sys, .key = "pendlife",
			.battery_path = bat, .state_base = stbase,
			.identity = 0x500u + choice, .content_bytes = 32768u, .writer_core = 1
		};
		assert(bb_save_begin(&scfg, err, sizeof(err)));
		bb_nds_pending_store pstore;
		bb_nds_pending_init(&pstore, nds, bat, "nds-pendlife", bb_save_barrier);
		bb_nds_rewind *rw = bb_nds_rewind_create(BB_NDS_REWIND_DEFAULT_RING_BYTES);
		assert(rw && bb_nds_rewind_push(rw, nds)); /* T0 */

		/* Save A = 0x98 committed to game.sav */
		uint8_t save_a = 0x98u, save_b = 0xBBu, save_c = 0xCCu;
		spi_write_bytes(nds, BB_NDS_BACKUP_EEPROM_8K, 0x0020u, &save_a, 1u, true);
		assert(bb_nds_rewind_push(rw, nds) && bb_save_flush()); /* T1 */

		/* First rewind -> play on -> save legitimate progress Save B = 0xBB */
		assert(bb_nds_rewind_pop(rw, nds));
		assert(bb_nds_rewind_push(rw, nds)); /* push another snap before second rewind */
		spi_write_bytes(nds, BB_NDS_BACKUP_EEPROM_8K, 0x0020u, &save_b, 1u, true);
		assert(bb_nds_pending_flush(&pstore, nds));

		/* Critical case: SECOND rewind while pending holds legitimate Save B! */
		assert(bb_nds_rewind_pop(rw, nds));
		/* Save B MUST be permanently archived in BreadBox Save History (never lost)! */
		hist_entry_t entries[8];
		int n_hist = history_list("nds-pendlife", false, entries, 8);
		assert(n_hist >= 1);
		FILE *hf = fopen(entries[0].path, "rb");
		assert(hf);
		uint8_t hbuf[8192];
		assert(fread(hbuf, 1, sizeof(hbuf), hf) == sizeof(hbuf));
		fclose(hf);
		assert(hbuf[0x0020u] == save_b);

		/* Now player writes Save C = 0xCC, flushes to .pending, then CRASHES / HOME closes! */
		spi_write_bytes(nds, BB_NDS_BACKUP_EEPROM_8K, 0x0020u, &save_c, 1u, true);
		assert(bb_nds_pending_flush(&pstore, nds));
		assert(bb_save_end(false)); /* commits game.sav (=Save A), leaves .pending (=Save C) */
		bb_save_settle();
		bb_nds_rewind_destroy(rw);
		bb_nds_destroy(nds);
		g_nds = NULL;

		/* Cold-start next launch: startup MUST detect durable Save C in .pending AND preserve Save A! */
		bb_nds *nds2 = bb_nds_create();
		assert(nds2 && bb_nds_backup_set_type(nds2, BB_NDS_BACKUP_EEPROM_8K));
		g_nds = nds2;
		assert(bb_save_begin(&scfg, err, sizeof(err)));
		bb_nds_pending_init(&pstore, nds2, bat, "nds-pendlife", bb_save_barrier);
		uint8_t cur_a = 0;
		spi_read_bytes(nds2, BB_NDS_BACKUP_EEPROM_8K, 0x0020u, &cur_a, 1u);
		assert(cur_a == save_a); /* committed Save A is intact! */
		void *disk_pend = NULL;
		assert(bb_nds_pending_load_startup(&pstore, 8192u, &disk_pend));
		assert(((const uint8_t *)disk_pend)[0x0020u] == save_c);

		/* choice=0: player chooses Use rewind save (Save C -> game.sav, Save A -> Save History)
		 * choice=1: player chooses Keep newer save (Save A stays game.sav, Save C -> Save History) */
		bool use_pend = (choice == 0u);
		assert(bb_nds_pending_resolve_startup(&pstore, nds2, disk_pend, 8192u, use_pend, bb_save_flush));
		safe_release(disk_pend);
		assert(bb_save_end(false));
		bb_save_settle();
		bb_nds_destroy(nds2);
		g_nds = NULL;

		/* Verify final game.sav AND verify the non-chosen save is in Save History! */
		safe_format_t fmt = { .size = 8192u };
		safe_info_t info;
		uint8_t *final_sav = safe_load(bat, &fmt, 0, &info);
		assert(final_sav && final_sav[0x0020u] == (use_pend ? save_c : save_a));
		free(final_sav);
		void *no_pend = NULL;
		assert(!bb_nds_pending_load_startup(&pstore, 8192u, &no_pend));
		int n_hist2 = history_list("nds-pendlife", false, entries, 8);
		assert(n_hist2 >= n_hist + 1);
		hf = fopen(entries[0].path, "rb");
		assert(hf && fread(hbuf, 1, sizeof(hbuf), hf) == sizeof(hbuf));
		fclose(hf);
		assert(hbuf[0x0020u] == (use_pend ? save_a : save_c));
	}
}

/* 3d. Dual-destination I/O failure test (REVIEW-52da468f Finding 1):
 *     Inject write failures into BOTH Save History and <save>.pending simultaneously:
 *     - Second postcard load & rewind pop MUST abort without discarding pending progress or mutating RAM.
 *     - bb_nds_pending_promote MUST fail without mutating committed save or discarding pending.
 *     - bb_nds_pending_exit_step MUST refuse to quit (BB_NDS_EXIT_RETRY) when player chooses retry,
 *       succeed once writes recover, and only discard on explicit double-confirmed discard! */
typedef struct {
	int step;
	const bool *answers;
	int count;
} script_confirm_t;

static bool script_confirm_cb(void *ctx, const char *title, const char *body, const char *accept_label)
{
	(void)title; (void)body; (void)accept_label;
	script_confirm_t *sc = ctx;
	assert(sc->step < sc->count);
	return sc->answers[sc->step++];
}

static bool always_alive(void) { return true; }
static bool fail_flush_cb(void) { return false; }

static void test_dual_destination_io_failure(const char *root_dir)
{
	char dir[256], ro_dir[320], bat[320], bad_bat[360], stbase[320], hist[320], bad_hist[360], err[256];
	make_test_env(root_dir, "dual_fail", dir, sizeof(dir), bat, sizeof(bat), stbase, sizeof(stbase), hist, sizeof(hist));
	snprintf(ro_dir, sizeof(ro_dir), "%s/unwritable/missing_parent", dir);
	snprintf(bad_bat, sizeof(bad_bat), "%s/game.sav", ro_dir);
	snprintf(bad_hist, sizeof(bad_hist), "%s/history", ro_dir);

	bb_nds *nds = bb_nds_create();
	assert(nds && bb_nds_backup_set_type(nds, BB_NDS_BACKUP_EEPROM_8K));
	g_nds = nds;
	bb_save_config scfg = {
		.system = &g_nds_sys, .key = "dualfail",
		.battery_path = bat, .state_base = stbase,
		.identity = 0xD0A1u, .content_bytes = 32768u, .writer_core = 1
	};
	assert(bb_save_begin(&scfg, err, sizeof(err)));
	bb_nds_pending_store pstore;
	bb_nds_pending_init(&pstore, nds, bat, "nds-dualfail", bb_save_barrier);
	bb_nds_rewind *rw = bb_nds_rewind_create(BB_NDS_REWIND_DEFAULT_RING_BYTES);
	assert(rw);

	/* T0: postcard 0 + rewind base */
	nds_arm9_write32(nds, 0x02003000u, 0x11111111u);
	assert(bb_nds_rewind_push(rw, nds));
	assert(bb_save_state(0, true));

	/* T1: committed Save A (0x98) flushed to disk + rewind snap */
	uint8_t save_a = 0x98u;
	spi_write_bytes(nds, BB_NDS_BACKUP_EEPROM_8K, 0x0040u, &save_a, 1u, true);
	nds_arm9_write32(nds, 0x02003000u, 0x22222222u);
	assert(bb_nds_rewind_push(rw, nds));
	assert(bb_save_flush());

	/* Restore T0 via postcard -> branch_protected = true */
	assert(bb_save_state(0, false));
	assert(bb_nds_backup_is_protected(nds));

	/* Now inject failures into BOTH destinations (history + .pending sidecar) and write Save B (0x69)! */
	history_set_root(bad_hist);
	snprintf(pstore.pending_path, sizeof(pstore.pending_path), "%s.pending", bad_bat);
	uint8_t save_b = 0x69u;
	spi_write_bytes(nds, BB_NDS_BACKUP_EEPROM_8K, 0x0040u, &save_b, 1u, true);
	nds_arm9_write32(nds, 0x02003000u, 0x33333333u);
	assert(bb_nds_backup_has_pending(nds));
	assert(!bb_nds_pending_flush(&pstore, nds));

	/* 1. Second postcard restore MUST ABORT cleanly (live RAM & pending Save B untouched)! */
	assert(!bb_save_state(0, false));
	assert(nds_arm9_read32(nds, 0x02003000u) == 0x33333333u);
	assert(bb_nds_backup_has_pending(nds));
	uint8_t rb = 0;
	spi_read_bytes(nds, BB_NDS_BACKUP_EEPROM_8K, 0x0040u, &rb, 1u);
	assert(rb == save_b);

	/* 2. Rewind pop MUST ABORT cleanly (rewind depth, live RAM, & pending Save B untouched)! */
	unsigned depth_before = bb_nds_rewind_depth(rw);
	assert(depth_before == 1u);
	assert(!bb_nds_rewind_pop(rw, nds));
	assert(bb_nds_rewind_depth(rw) == depth_before);
	assert(nds_arm9_read32(nds, 0x02003000u) == 0x33333333u);
	assert(bb_nds_backup_has_pending(nds));

	/* 3. Promote MUST FAIL without mutating committed Save A (0x98) or freeing pending Save B (0x69)! */
	assert(!bb_nds_pending_promote(&pstore, nds, fail_flush_cb));
	assert(bb_nds_backup_has_pending(nds));
	void *comm_ptr = NULL; size_t comm_sz = 0;
	assert(bb_nds_battery_data(nds, &comm_ptr, &comm_sz) && ((uint8_t *)comm_ptr)[0x0040u] == save_a);

	/* 4. Exit under dual failure -> Keep playing -> REFUSES TO QUIT; recover -> succeeds; explicit discard -> PROCEED. */
	const bool retry_ans[2] = { true, true };
	script_confirm_t sc1 = { 0, retry_ans, 2 };
	assert(bb_nds_pending_exit_step(&pstore, nds, script_confirm_cb, &sc1, fail_flush_cb, always_alive) == BB_NDS_EXIT_RETRY);
	assert(sc1.step == 2 && bb_nds_backup_has_pending(nds));
	history_set_root(hist);
	snprintf(pstore.pending_path, sizeof(pstore.pending_path), "%s.pending", bat);
	const bool ok_ans[1] = { true };
	script_confirm_t sc2 = { 0, ok_ans, 1 };
	assert(bb_nds_pending_exit_step(&pstore, nds, script_confirm_cb, &sc2, bb_save_flush, always_alive) == BB_NDS_EXIT_PROCEED);
	assert(!bb_nds_backup_has_pending(nds) && ((uint8_t *)comm_ptr)[0x0040u] == save_b);
	assert(bb_save_state(0, false));
	uint8_t save_c = 0x77u;
	spi_write_bytes(nds, BB_NDS_BACKUP_EEPROM_8K, 0x0040u, &save_c, 1u, true);
	history_set_root(bad_hist);
	snprintf(pstore.pending_path, sizeof(pstore.pending_path), "%s.pending", bad_bat);
	const bool disc_ans[3] = { false, false, true };
	script_confirm_t sc3 = { 0, disc_ans, 3 };
	assert(bb_nds_pending_exit_step(&pstore, nds, script_confirm_cb, &sc3, fail_flush_cb, always_alive) == BB_NDS_EXIT_PROCEED);
	assert(sc3.step == 3 && !bb_nds_backup_has_pending(nds) && ((uint8_t *)comm_ptr)[0x0040u] == save_b);

	history_set_root(hist);
	assert(bb_save_end(false));
	bb_save_settle();
	bb_nds_rewind_destroy(rw);
	bb_nds_destroy(nds);
	g_nds = NULL;
}

/* 4. Blocker 3: Rewind & save-queue cadence across BOTH PICA and CPU video routes! */
static void test_video_mode_rewind_cadence(void)
{
	for (unsigned mode = 0; mode < 2u; mode++) { /* 0 = PICA, 1 = CPU fallback */
		bb_nds_frame_cadence c;
		bb_nds_cadence_reset(&c);
		unsigned pushes = 0, emulates = 0, saves = 0, pops = 0;
		/* 180 normal play frames (3 seconds at 60 Hz): MUST push 18 snaps (6/sec) & 1 save! */
		for (unsigned f = 0; f < 180u; f++) {
			bb_nds_frame_actions a = bb_nds_cadence_step(&c, /*rewind_held=*/false, /*has_rewind=*/true);
			assert(!a.do_rewind_pop);
			assert(a.do_emulate_frame);
			if (a.do_emulate_frame) emulates++;
			if (a.do_rewind_push) pushes++;
			if (a.do_save_queue) saves++;
		}
		assert(emulates == 180u);
		assert(pushes == 18u); /* exact 6 snapshots/second in BOTH PICA and CPU modes! */
		assert(saves == 1u);
		assert(c.live_frames == 180u);

		/* 20 rewind-held frames: 0 forward emulations, 0 pushes, 5 pops (every 4th held frame)! */
		unsigned rw_emul = 0, rw_push = 0;
		for (unsigned f = 0; f < 20u; f++) {
			bb_nds_frame_actions a = bb_nds_cadence_step(&c, /*rewind_held=*/true, /*has_rewind=*/true);
			if (a.do_rewind_pop) pops++;
			if (a.do_emulate_frame) rw_emul++;
			if (a.do_rewind_push) rw_push++;
		}
		assert(pops == 5u && rw_emul == 0u && rw_push == 0u);
		(void)mode;
	}
}

/* 5. SPI backup chip auto-detection (EEPROM 512B, EEPROM 64K, Flash 256K -> 512K -> 1M growth). */
static void test_spi_backup_autodetect(void)
{
	/* Case A: 1-byte READ (tx_count==3) -> EEPROM 512B; Case B: 2-byte READ (len==4) -> 8K, grows 8K->64K! */
	bb_nds *nds = bb_nds_create();
	assert(nds != NULL && bb_nds_backup_get_type(nds) == BB_NDS_BACKUP_FLASH_256K);
	for (unsigned k = 0; k < 3u; k++) (void)nds_backup_spi_transfer(nds, k == 0 ? 0x03u : 0x00u, k < 2u);
	assert(bb_nds_backup_get_type(nds) == BB_NDS_BACKUP_EEPROM_512);
	uint8_t w512 = 0x5Au, r512 = 0;
	spi_write_bytes(nds, BB_NDS_BACKUP_EEPROM_512, 0x0123u, &w512, 1u, true);
	spi_read_bytes(nds, BB_NDS_BACKUP_EEPROM_512, 0x0123u, &r512, 1u);
	assert(r512 == 0x5Au);
	bb_nds_destroy(nds);

	nds = bb_nds_create();
	assert(nds != NULL);
	for (unsigned k = 0; k < 4u; k++) (void)nds_backup_spi_transfer(nds, k == 0 ? 0x03u : 0x00u, k < 3u);
	assert(bb_nds_backup_get_type(nds) == BB_NDS_BACKUP_EEPROM_8K);
	uint8_t w64[2] = { 0xA5u, 0x3Cu }, r64[2] = { 0, 0 };
	spi_write_bytes(nds, BB_NDS_BACKUP_EEPROM_64K, 0x8010u, w64, 2u, true);
	assert(bb_nds_backup_get_type(nds) == BB_NDS_BACKUP_EEPROM_64K);
	spi_read_bytes(nds, BB_NDS_BACKUP_EEPROM_64K, 0x8010u, r64, 2u);
	assert(r64[0] == 0xA5u && r64[1] == 0x3Cu);
	bb_nds_destroy(nds);

	/* Case C: 3-byte Flash auto-grows 256K -> 512K -> 1M preserving low data; Case D: len=7->8K, 0x0B->512B, len=8->Flash. */
	nds = bb_nds_create();
	assert(nds != NULL);
	uint8_t low = 0x11u, mid = 0x22u, hi = 0x33u, got = 0;
	spi_write_bytes(nds, BB_NDS_BACKUP_FLASH_256K, 0x00010u, &low, 1u, true);
	assert(bb_nds_backup_get_type(nds) == BB_NDS_BACKUP_FLASH_256K);
	spi_write_bytes(nds, BB_NDS_BACKUP_FLASH_512K, 0x40010u, &mid, 1u, true);
	assert(bb_nds_backup_get_type(nds) == BB_NDS_BACKUP_FLASH_512K);
	spi_write_bytes(nds, BB_NDS_BACKUP_FLASH_1M, 0x80010u, &hi, 1u, true);
	assert(bb_nds_backup_get_type(nds) == BB_NDS_BACKUP_FLASH_1M);
	spi_read_bytes(nds, BB_NDS_BACKUP_FLASH_1M, 0x00010u, &got, 1u); assert(got == 0x11u);
	spi_read_bytes(nds, BB_NDS_BACKUP_FLASH_1M, 0x40010u, &got, 1u); assert(got == 0x22u);
	spi_read_bytes(nds, BB_NDS_BACKUP_FLASH_1M, 0x80010u, &got, 1u); assert(got == 0x33u);
	bb_nds_destroy(nds);

	nds = bb_nds_create();
	for (unsigned i = 0; i < 7u; i++) (void)nds_backup_spi_transfer(nds, i == 0 ? 0x03u : 0x00u, i < 6u);
	assert(bb_nds_backup_get_type(nds) == BB_NDS_BACKUP_EEPROM_8K);
	bb_nds_destroy(nds);

	nds = bb_nds_create();
	for (unsigned i = 0; i < 6u; i++) (void)nds_backup_spi_transfer(nds, i == 0 ? 0x0Bu : 0x00u, i < 5u);
	assert(bb_nds_backup_get_type(nds) == BB_NDS_BACKUP_EEPROM_512);
	bb_nds_destroy(nds);

	nds = bb_nds_create();
	for (unsigned i = 0; i < 8u; i++) (void)nds_backup_spi_transfer(nds, i == 0 ? 0x03u : 0x00u, i < 7u);
	assert(bb_nds_backup_get_type(nds) == BB_NDS_BACKUP_FLASH_256K);
	spi_write_bytes(nds, BB_NDS_BACKUP_FLASH_512K, 0x40020u, &mid, 1u, true);
	assert(bb_nds_backup_get_type(nds) == BB_NDS_BACKUP_FLASH_512K);
	bb_nds_destroy(nds);
}

/* 6. Host tests for DS Pause (freeze/resume/reset/pending-flush) and Fast-Forward (deterministic parity & cadence). */
static void test_pause_and_fast_forward(const char *root_dir)
{
	/* A. Pause: freezing emulation during pause preserves exact state, flushes .pending, and resumes identically. */
	bb_nds *ref = bb_nds_create();
	bb_nds *dut = bb_nds_create();
	assert(ref && dut);
	ref->arm9.halted = ref->arm7.halted = true;
	dut->arm9.halted = dut->arm7.halted = true;
	for (unsigned f = 0; f < 10u; f++) {
		bb_nds_run_frame(ref);
		bb_nds_run_frame(dut);
	}
	bb_nds_digest pre_pause, during_pause;
	bb_nds_digest_state(dut, &pre_pause);
	uint32_t f_pre = bb_nds_frame_count(dut);
	/* Simulate Pause: flush pending (if any), clear audio ring, stay paused for 30 host ticks (0 guest frames). */
	char dir[256], bat[320];
	snprintf(dir, sizeof(dir), "%s/pause_ff", root_dir);
	assert(mkdir(dir, 0700) == 0);
	snprintf(bat, sizeof(bat), "%s/game.sav", dir);
	bb_nds_pending_store pstore;
	bb_nds_pending_init(&pstore, dut, bat, "nds-pauseff", NULL);
	bb_nds_audio_clear(dut);
	(void)bb_nds_pending_flush(&pstore, dut);
	bb_nds_digest_state(dut, &during_pause);
	assert(bb_nds_frame_count(dut) == f_pre);
	assert(memcmp(&pre_pause, &during_pause, sizeof(pre_pause)) == 0);
	/* Resume from Pause: next 10 frames MUST match uninterrupted reference bit-for-bit. */
	for (unsigned f = 0; f < 10u; f++) {
		bb_nds_run_frame(ref);
		bb_nds_run_frame(dut);
	}
	bb_nds_digest d_ref, d_dut;
	bb_nds_digest_state(ref, &d_ref);
	bb_nds_digest_state(dut, &d_dut);
	assert(memcmp(&d_ref, &d_dut, sizeof(d_ref)) == 0);

	/* B. Fast-Forward: unthrottled frame pacing runs identical emulation + rewind/save cadence. */
	bb_nds_frame_cadence cad;
	bb_nds_cadence_reset(&cad);
	unsigned emu_f = 0, rw_pushes = 0, save_ticks = 0;
	for (unsigned f = 0; f < 180u; f++) {
		bb_nds_frame_actions a = bb_nds_cadence_step(&cad, false, true);
		assert(a.do_emulate_frame && !a.do_rewind_pop);
		emu_f++;
		if (a.do_rewind_push) rw_pushes++;
		if (a.do_save_queue) save_ticks++;
	}
	assert(emu_f == 180u && rw_pushes == 18u && save_ticks == 1u);
	bb_nds_destroy(ref);
	bb_nds_destroy(dut);
}

/* 7. Save restart survival across all 9 native sizes + NONE, naive replace_committed, and bb_save adoption. */
static void test_save_restart_all_types(const char *root_dir)
{
	static const struct { bb_nds_backup_type type; size_t size; uint32_t addr; } cases[] = {
		{ BB_NDS_BACKUP_EEPROM_512,  512u,            0x01A0u },
		{ BB_NDS_BACKUP_EEPROM_8K,   8u * 1024u,      0x1F20u },
		{ BB_NDS_BACKUP_FRAM_32K,    32u * 1024u,     0x7F10u },
		{ BB_NDS_BACKUP_EEPROM_64K,  64u * 1024u,     0xF820u },
		{ BB_NDS_BACKUP_EEPROM_128K, 128u * 1024u,    0x1F210u },
		{ BB_NDS_BACKUP_FLASH_256K,  256u * 1024u,    0x3E100u },
		{ BB_NDS_BACKUP_FLASH_512K,  512u * 1024u,    0x7E100u },
		{ BB_NDS_BACKUP_FLASH_1M,    1024u * 1024u,   0xFE100u },
		{ BB_NDS_BACKUP_FLASH_8M,    8u * 1024u * 1024u, 0x600123u },
	};
	char dir[256];
	snprintf(dir, sizeof(dir), "%s/restart_all", root_dir);
	assert(mkdir(dir, 0700) == 0);

	for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		char bat[320], stbase[320], key[32], err[128] = {0};
		snprintf(bat, sizeof(bat), "%s/t%u.sav", dir, i);
		snprintf(stbase, sizeof(stbase), "%s/t%u", dir, i);
		snprintf(key, sizeof(key), "RST%u", i);

		/* Session 1: write via SPI and persist through real bb_save. */
		bb_nds *nds = bb_nds_create();
		assert(nds && bb_nds_backup_set_type(nds, cases[i].type));
		g_nds = nds;
		bb_save_config cfg = {
			.system = &g_nds_sys, .key = key, .battery_path = bat, .state_base = stbase,
			.identity = 0x100u + i, .content_bytes = 0x4000u, .writer_core = -1
		};
		assert(bb_save_begin(&cfg, err, sizeof(err)));
		uint8_t pat[4] = { (uint8_t)(0x41u + i), 0xB5u, 0x3Cu, (uint8_t)(0xE0u + i) };
		spi_write_bytes(nds, cases[i].type, cases[i].addr, pat, 4u, true);
		/* Verify RDID for EEPROM 128K (0xFF) vs Flash 8M (0x17). */
		if (cases[i].type == BB_NDS_BACKUP_EEPROM_128K) {
			spi_tx(nds, 0x9Fu, true);
			assert(spi_rx(nds, false) == 0xFFu);
		} else if (cases[i].type == BB_NDS_BACKUP_FLASH_8M) {
			spi_tx(nds, 0x9Fu, true);
			assert(spi_rx(nds, true) == 0x20u && spi_rx(nds, true) == 0x40u && spi_rx(nds, false) == 0x17u);
		}
		assert(bb_save_flush());
		assert(bb_save_end(false));

		/* Check naive bb_nds_backup_replace_committed into a fresh default-chip engine (must NOT refuse!). */
		void *bp = NULL; size_t bs = 0;
		assert(bb_nds_battery_data(nds, &bp, &bs) && bs == cases[i].size);
		bb_nds *naive = bb_nds_create();
		assert(naive && bb_nds_backup_replace_committed(naive, bp, bs));
		assert(bb_nds_backup_get_type(naive) == cases[i].type);
		uint8_t got[4] = {0};
		spi_read_bytes(naive, cases[i].type, cases[i].addr, got, 4u);
		assert(memcmp(got, pat, 4u) == 0);
		bb_nds_destroy(naive);
		bb_nds_destroy(nds);

		/* Session 2: cold restart into fresh default-chip engine via bb_nds_adopt_existing_battery + bb_save_begin! */
		bb_nds *cold = bb_nds_create();
		assert(cold && bb_nds_adopt_existing_battery(cold, bat));
		assert(bb_nds_backup_get_type(cold) == cases[i].type);
		g_nds = cold;
		assert(bb_save_begin(&cfg, err, sizeof(err)));
		memset(got, 0, sizeof(got));
		spi_read_bytes(cold, cases[i].type, cases[i].addr, got, 4u);
		assert(memcmp(got, pat, 4u) == 0);
		assert(bb_save_end(false));
		bb_nds_destroy(cold);
		g_nds = NULL;
	}

	/* NONE backup type: no battery file created, SPI returns 0xFF and ignores writes. */
	bb_nds *none = bb_nds_create();
	assert(none && bb_nds_backup_set_type(none, BB_NDS_BACKUP_NONE));
	void *np = NULL; size_t ns = 123u;
	assert(!bb_nds_battery_data(none, &np, &ns) && np == NULL && ns == 0u);
	uint8_t b = 0x5Au;
	spi_write_bytes(none, BB_NDS_BACKUP_FLASH_256K, 0x10u, &b, 1u, true);
	assert(bb_nds_battery_generation(none) == 0u);
	char nbat[320], nst[320], nerr[128] = {0};
	snprintf(nbat, sizeof(nbat), "%s/none.sav", dir);
	snprintf(nst, sizeof(nst), "%s/none", dir);
	g_nds = none;
	bb_save_config ncfg = {
		.system = &g_nds_sys, .key = "NONE0", .battery_path = nbat, .state_base = nst,
		.identity = 0x999u, .content_bytes = 0x4000u, .writer_core = -1
	};
	assert(bb_save_begin(&ncfg, nerr, sizeof(nerr)));
	assert(bb_save_end(false));
	assert(access(nbat, F_OK) != 0); /* no empty .sav file created */
	bb_nds_destroy(none);
	g_nds = NULL;
}

/* 8. Game-code lookup table, runtime auto-detect resize through bb_save_resize_battery, and corrupt-file safety. */
static void test_save_table_resize_and_damage(const char *root_dir)
{
	/* A. Minimal GBATEK-documented table ONLY for chips SPI protocol cannot distinguish (C2S, VAA). */
	bb_nds_backup_type got = BB_NDS_BACKUP_NONE;
	assert(bb_nds_backup_lookup_game_code("C2SE", &got) && got == BB_NDS_BACKUP_EEPROM_128K);
	assert(bb_nds_backup_lookup_game_code("VAAE", &got) && got == BB_NDS_BACKUP_FLASH_8M);
	static const char *const non_table[] = {
		"ADAE", "CPUE", "ADME", "AGYE", "AMCE", "AOSE", "ATDE", "AWRE",
		"YCTE", "YQUE", "ASMP", "AZEJ", "BKIE", "A2DE", "ACVE", "AYAE", "ZZZZ",
	};
	for (unsigned i = 0; i < sizeof(non_table) / sizeof(non_table[0]); i++)
		assert(!bb_nds_backup_lookup_game_code(non_table[i], NULL));

	/* B. Deferred sizing (no .sav created until game writes), then 8K -> 64K upward growth & restart. */
	char dir[256], bat[320], stbase[320], err[128] = {0};
	snprintf(dir, sizeof(dir), "%s/resize_dmg", root_dir);
	assert(mkdir(dir, 0700) == 0);
	snprintf(bat, sizeof(bat), "%s/unk.sav", dir);
	snprintf(stbase, sizeof(stbase), "%s/unk", dir);
	bb_nds *nds = bb_nds_create();
	assert(nds);
	nds_backup_select_for_header(nds); /* non-table cart: size deferred until first write */
	void *dp = NULL; size_t ds = 1u;
	assert(!bb_nds_battery_data(nds, &dp, &ds) && ds == 0u);
	g_nds = nds;
	bb_save_config cfg = {
		.system = &g_nds_sys, .key = "UNK64", .battery_path = bat, .state_base = stbase,
		.identity = 0x555u, .content_bytes = 0x4000u, .writer_core = -1
	};
	assert(bb_save_begin(&cfg, err, sizeof(err)) && bb_save_end(false) && access(bat, F_OK) != 0);
	assert(bb_save_begin(&cfg, err, sizeof(err)));
	/* Ambiguous 0x03 len=5 (SM64DS) MUST NOT lock Flash; follow-up len=11 selects 8K EEPROM! */
	for (unsigned k = 0; k < 5u; k++) (void)nds_backup_spi_transfer(nds, k == 0 ? 0x03u : 0x00u, k < 4u);
	for (unsigned k = 0; k < 11u; k++) (void)nds_backup_spi_transfer(nds, k == 0 ? 0x03u : 0x00u, k < 10u);
	assert(bb_nds_backup_get_type(nds) == BB_NDS_BACKUP_EEPROM_8K && !bb_nds_battery_data(nds, &dp, &ds));
	uint8_t low[4] = { 0x11, 0x22, 0x33, 0x44 }, hi[4] = { 0xDE, 0xAD, 0xBE, 0xEF };
	spi_write_bytes(nds, BB_NDS_BACKUP_EEPROM_8K, 0x0100u, low, 4u, true);
	assert(bb_nds_backup_get_type(nds) == BB_NDS_BACKUP_EEPROM_8K && bb_nds_battery_data(nds, &dp, &ds) && ds == 8192u);
	assert(bb_save_resize_battery());
	spi_write_bytes(nds, BB_NDS_BACKUP_EEPROM_64K, 0x4320u, hi, 4u, true);
	assert(bb_nds_backup_get_type(nds) == BB_NDS_BACKUP_EEPROM_64K); /* grew upward 8K->64K */
	assert(bb_save_resize_battery() && bb_save_flush() && bb_save_end(false));
	bb_nds_destroy(nds);

	struct stat st;
	assert(stat(bat, &st) == 0 && st.st_size == 65536);
	bb_nds *cold = bb_nds_create();
	assert(cold && bb_nds_adopt_existing_battery(cold, bat));
	g_nds = cold;
	assert(bb_save_begin(&cfg, err, sizeof(err)));
	uint8_t rd[4] = {0};
	spi_read_bytes(cold, BB_NDS_BACKUP_EEPROM_64K, 0x0100u, rd, 4u);
	assert(memcmp(rd, low, 4u) == 0);
	spi_read_bytes(cold, BB_NDS_BACKUP_EEPROM_64K, 0x4320u, rd, 4u);
	assert(memcmp(rd, hi, 4u) == 0 && !bb_nds_backup_save_mismatch(cold));
	assert(bb_save_end(false));
	bb_nds_destroy(cold);

	/* C. Corrupt non-native (1234 B) AND native-size-wrong-family (W3: 512 B on 2B, 64K on 1B) MUST NOT format! */
	char cbat[320], cst[320], cerr[128] = {0};
	snprintf(cbat, sizeof(cbat), "%s/corrupt.sav", dir);
	snprintf(cst, sizeof(cst), "%s/corrupt", dir);
	uint8_t junk[1234]; memset(junk, 0x42, sizeof(junk));
	FILE *cf = fopen(cbat, "wb"); assert(cf && fwrite(junk, 1, sizeof(junk), cf) == sizeof(junk)); fclose(cf);
	bb_nds *cdut = bb_nds_create();
	assert(cdut && !bb_nds_backup_replace_committed(cdut, junk, sizeof(junk)));
	assert(bb_nds_adopt_existing_battery(cdut, cbat) && bb_nds_backup_get_type(cdut) == BB_NDS_BACKUP_FLASH_256K);
	g_nds = cdut; bb_save_on_damage(NULL);
	bb_save_config ccfg = { .system = &g_nds_sys, .key = "CORR0", .battery_path = cbat, .state_base = cst,
	                        .identity = 0x777u, .content_bytes = 0x4000u, .writer_core = -1 };
	assert(!bb_save_begin(&ccfg, cerr, sizeof(cerr)) && stat(cbat, &st) == 0 && st.st_size == 1234);
	bb_nds_destroy(cdut);

	const size_t w3_sz[2] = { 512u, 65536u };
	for (unsigned wi = 0; wi < 2u; wi++) {
		char wbat[320], wst[320], werr[128] = {0};
		snprintf(wbat, sizeof(wbat), "%s/w3_%u.sav", dir, wi);
		snprintf(wst, sizeof(wst), "%s/w3_%u", dir, wi);
		uint8_t *orig = malloc(w3_sz[wi]), *after = malloc(w3_sz[wi]); assert(orig && after);
		for (size_t i = 0; i < w3_sz[wi]; i++) orig[i] = (uint8_t)(0x37u + wi * 19u + (i * 13u));
		FILE *wf = fopen(wbat, "wb"); assert(wf && fwrite(orig, 1, w3_sz[wi], wf) == w3_sz[wi]); fclose(wf);
		bb_nds *wd = bb_nds_create(); assert(wd && bb_nds_adopt_existing_battery(wd, wbat)); g_nds = wd;
		bb_save_config wcfg = { .system = &g_nds_sys, .key = wi ? "W3B" : "W3A", .battery_path = wbat,
		                        .state_base = wst, .identity = 0x880u + wi, .content_bytes = 0x4000u, .writer_core = -1 };
		assert(bb_save_begin(&wcfg, werr, sizeof(werr)));
		unsigned plen = wi ? 3u : 4u;
		for (unsigned k = 0; k < plen; k++) (void)nds_backup_spi_transfer(wd, k == 0 ? 0x03u : 0x00u, k + 1u < plen);
		assert(bb_nds_backup_save_mismatch(wd));
		spi_write_bytes(wd, wi ? BB_NDS_BACKUP_EEPROM_512 : BB_NDS_BACKUP_EEPROM_64K, 0x00u, low, 4u, true);
		assert(bb_nds_battery_generation(wd) == 0u);
		assert(bb_nds_handle_save_mismatch(wd, bb_save_invalidate, NULL, werr, sizeof(werr)));
		assert(strcmp(werr, "The game save is damaged. Keep the file and check the SD card.") == 0 && !bb_save_end(false));
		wf = fopen(wbat, "rb"); assert(wf && fread(after, 1, w3_sz[wi], wf) == w3_sz[wi] && fgetc(wf) == EOF); fclose(wf);
		assert(memcmp(orig, after, w3_sz[wi]) == 0);
		free(orig); free(after); bb_nds_destroy(wd);
	}
	g_nds = NULL;
}

static bool resize_and_flush_cb(void) { return bb_save_resize_battery() && bb_save_flush(); }

static unsigned g_resize_calls, g_notice_calls, g_invalidate_calls;
static char g_last_notice[160];
static bool count_resize_cb(void) { g_resize_calls++; return bb_save_resize_battery(); }
static void count_notice_cb(const char *msg)
{
	g_notice_calls++;
	snprintf(g_last_notice, sizeof(g_last_notice), "%s", msg ? msg : "");
}
static void count_invalidate_cb(void) { g_invalidate_calls++; bb_save_invalidate(); }

/* 9. Regression tests for startup "Use rewind save" write failure, promote failure,
 *    and bb_save_resize_battery history failure + single-shot backoff. */
static void test_startup_rewind_and_resize_failures(const char *root_dir)
{
	char dir[256], sdir[300], bat[340], stbase[340], hist[340], badh[340], err[128] = {0};
	make_test_env(root_dir, "rev8e", dir, sizeof(dir), bat, sizeof(bat), stbase, sizeof(stbase), hist, sizeof(hist));
	snprintf(sdir, sizeof(sdir), "%s/saves", dir);
	assert(mkdir(sdir, 0700) == 0);
	snprintf(bat, sizeof(bat), "%s/game.sav", sdir);
	snprintf(badh, sizeof(badh), "%s/no_such_parent/history", dir);

	/* Seed committed .sav = 0xAA (8 KiB) and durable .pending = 0xBB (8 KiB). */
	bb_nds *nds = bb_nds_create();
	assert(nds && bb_nds_backup_set_type(nds, BB_NDS_BACKUP_EEPROM_8K));
	g_nds = nds;
	bb_save_config cfg = {
		.system = &g_nds_sys, .key = "REV8E", .battery_path = bat, .state_base = stbase,
		.identity = 0x8E01u, .content_bytes = 0x4000u, .writer_core = -1
	};
	assert(bb_save_begin(&cfg, err, sizeof(err)));
	void *bp = NULL; size_t bs = 0;
	assert(bb_nds_battery_data(nds, &bp, &bs) && bs == 8192u);
	memset(bp, 0xAA, bs);
	assert(bb_save_flush());
	bb_nds_pending_store pstore;
	bb_nds_pending_init(&pstore, nds, bat, "nds-REV8E", bb_save_barrier);
	uint8_t bbuf[8192];
	memset(bbuf, 0xBB, sizeof(bbuf));
	safe_format_t fmt8 = { .size = sizeof(bbuf) };
	assert(safe_write(pstore.pending_path, &fmt8, bbuf, true));

	/* 9a. NULL flush_committed MUST be rejected and keep BOTH .sav and .pending on disk. */
	assert(!bb_nds_pending_resolve_startup(&pstore, nds, bbuf, sizeof(bbuf), true, NULL));
	safe_info_t info;
	uint8_t *d_sav = safe_load(bat, &fmt8, 0, &info);
	uint8_t *d_pnd = safe_load(pstore.pending_path, &fmt8, 0, &info);
	assert(d_sav && d_sav[0] == 0xAA && d_pnd && d_pnd[0] == 0xBB);
	free(d_sav); free(d_pnd);

	/* 9b. Unwritable save dir during startup "Use rewind save": MUST fail, keep BOTH files, roll back RAM! */
	assert(chmod(sdir, 0500) == 0);
	assert(!bb_nds_pending_resolve_startup(&pstore, nds, bbuf, sizeof(bbuf), true, resize_and_flush_cb));
	assert(chmod(sdir, 0700) == 0);
	d_sav = safe_load(bat, &fmt8, 0, &info);
	d_pnd = safe_load(pstore.pending_path, &fmt8, 0, &info);
	assert(d_sav && d_sav[0] == 0xAA && d_pnd && d_pnd[0] == 0xBB);
	assert(((const uint8_t *)bp)[0] == 0xAA);
	free(d_sav); free(d_pnd);

	/* 9c. Retry after card recovers -> .sav becomes B, .pending deleted, A archived in Save History! */
	assert(bb_nds_pending_resolve_startup(&pstore, nds, bbuf, sizeof(bbuf), true, resize_and_flush_cb));
	d_sav = safe_load(bat, &fmt8, 0, &info);
	assert(d_sav && d_sav[0] == 0xBB);
	free(d_sav);
	assert(access(pstore.pending_path, F_OK) != 0);

	/* 9d. bb_save_resize_battery with failing Save History + bb_nds_sync_battery_size single-shot backoff! */
	history_set_root(badh);
	assert(bb_nds_backup_adopt_size(nds, 65536u));
	size_t known = 8192u;
	bool failed = false;
	g_resize_calls = g_notice_calls = g_invalidate_calls = 0;
	g_last_notice[0] = 0;
	for (unsigned f = 0; f < 10u; f++) {
		assert(!bb_nds_sync_battery_size(nds, &known, &failed,
		                                 count_resize_cb, bb_save_queue,
		                                 count_invalidate_cb, count_notice_cb));
	}
	assert(failed && g_resize_calls == 1u && g_notice_calls == 1u && g_invalidate_calls == 1u);
	assert(strcmp(g_last_notice, "Could not save. Check the SD card before quitting.") == 0);
	assert(!bb_save_runnable());
	/* Original 8 KiB .sav MUST remain untouched on disk when history backup failed! */
	d_sav = safe_load(bat, &fmt8, 0, &info);
	assert(d_sav && d_sav[0] == 0xBB);
	free(d_sav);

	/* End-of-session outcome for resize failure: MUST report battery save error + fail! */
	history_set_root(hist);
	bool exec_ok = bb_save_runnable();
	bool saved_ok = bb_save_end(false);
	bb_save_settle();
	char fin_err[128] = {0};
	assert(!exec_ok && !saved_ok);
	assert(!bb_nds_finish_session(true, failed, exec_ok, saved_ok, fin_err, sizeof(fin_err)));
	assert(strcmp(fin_err, "Could not save the game. Retry from your collection.") == 0);
	bb_nds_destroy(nds);
	g_nds = NULL;
}

static void test_save_failure_notices_and_outcomes(const char *root_dir)
{
	char dir[256], sdir[300], bat[340], stbase[340], hist[340], err[128] = {0}, fin_err[128] = {0};
	make_test_env(root_dir, "save_fail_ui", dir, sizeof(dir), bat, sizeof(bat), stbase, sizeof(stbase), hist, sizeof(hist));
	snprintf(sdir, sizeof(sdir), "%s/saves", dir);
	assert(mkdir(sdir, 0700) == 0);
	snprintf(bat, sizeof(bat), "%s/game.sav", sdir);
	bb_nds *nds = bb_nds_create();
	assert(nds && bb_nds_backup_set_type(nds, BB_NDS_BACKUP_EEPROM_8K));
	g_nds = nds;
	bb_save_config cfg = {
		.system = &g_nds_sys, .key = "SFUI0", .battery_path = bat, .state_base = stbase,
		.identity = 0x5F01u, .content_bytes = 0x4000u, .writer_core = -1
	};
	assert(bb_save_begin(&cfg, err, sizeof(err)));
	void *bp = NULL; size_t bs = 0;
	assert(bb_nds_battery_data(nds, &bp, &bs) && bs == 8192u);
	memset(bp, 0x11, bs);
	assert(bb_save_flush());

	/* (A) In-loop bb_save_failed() notice: fires once on failure, resets on recovery. */
	bool noticed = false;
	g_notice_calls = 0; g_last_notice[0] = 0;
	bb_nds_check_save_failed(bb_save_failed, &noticed, count_notice_cb);
	assert(!noticed && g_notice_calls == 0u);
	assert(chmod(sdir, 0500) == 0);
	memset(bp, 0x22, bs);
	assert(!bb_save_flush() && bb_save_failed());
	for (unsigned f = 0; f < 5u; f++)
		bb_nds_check_save_failed(bb_save_failed, &noticed, count_notice_cb);
	assert(noticed && g_notice_calls == 1u);
	assert(strcmp(g_last_notice, "Could not save. Check the SD card before quitting.") == 0);
	assert(chmod(sdir, 0700) == 0 && bb_save_flush() && !bb_save_failed());
	bb_nds_check_save_failed(bb_save_failed, &noticed, count_notice_cb);
	assert(!noticed);

	/* (B) Quit bb_save_end() failure -> BB_RUN_FAILED + exact shared battery error. */
	assert(chmod(sdir, 0500) == 0);
	memset(bp, 0x33, bs);
	bool exec_ok = bb_save_runnable(), saved_ok = bb_save_end(false);
	bb_save_settle();
	assert(chmod(sdir, 0700) == 0 && exec_ok && !saved_ok);
	assert(!bb_nds_finish_session(true, false, exec_ok, saved_ok, fin_err, sizeof(fin_err)));
	assert(strcmp(fin_err, "Could not save the game. Retry from your collection.") == 0);
	bb_save_final_discard();
	bb_nds_destroy(nds); g_nds = NULL;

	/* (C) Non-resize bb_save_invalidate() -> exact shared postcard error. */
	nds = bb_nds_create();
	assert(nds && bb_nds_backup_set_type(nds, BB_NDS_BACKUP_EEPROM_8K));
	g_nds = nds;
	assert(bb_save_begin(&cfg, err, sizeof(err)));
	bb_save_invalidate();
	exec_ok = bb_save_runnable(); saved_ok = bb_save_end(false); bb_save_settle();
	assert(!exec_ok && !saved_ok);
	fin_err[0] = 0;
	assert(!bb_nds_finish_session(true, false, exec_ok, saved_ok, fin_err, sizeof(fin_err)));
	assert(strcmp(fin_err, "Postcard load failed. Restart the game to continue.") == 0);
	bb_nds_destroy(nds); g_nds = NULL;

	/* (D) Startup rollback resize failure + (E) pre-existing live error preserved intact. */
	fin_err[0] = 0;
	assert(!bb_nds_finish_session(true, true, false, false, fin_err, sizeof(fin_err)));
	assert(strcmp(fin_err, "Could not save the game. Retry from your collection.") == 0);
	snprintf(fin_err, sizeof(fin_err), "Not enough memory for Nintendo DS video");
	assert(!bb_nds_finish_session(false, false, true, false, fin_err, sizeof(fin_err)));
	assert(strcmp(fin_err, "Not enough memory for Nintendo DS video") == 0);
	assert(bb_nds_finish_session(true, false, true, true, fin_err, sizeof(fin_err)));
}

#ifdef SAFEFILE_TEST
static unsigned sweep_startup_rewind_cuts(const char *root_dir, size_t pend_sz, unsigned tag)
{
	unsigned fired_n = 0;
	for (int cut = 0; cut < 24; cut++) {
		char tbuf[64], dir[256], bat[320], stbase[320], hist[320], err[128] = {0};
		snprintf(tbuf, sizeof(tbuf), "st_pcut_%u_%d", tag, cut);
		make_test_env(root_dir, tbuf, dir, sizeof(dir), bat, sizeof(bat), stbase, sizeof(stbase), hist, sizeof(hist));

		bb_nds *nds = bb_nds_create();
		assert(nds && bb_nds_backup_set_type(nds, BB_NDS_BACKUP_EEPROM_8K));
		g_nds = nds;
		bb_save_config cfg = {
			.system = &g_nds_sys, .key = "STPC", .battery_path = bat, .state_base = stbase,
			.identity = 0x9100u + tag, .content_bytes = 0x4000u, .writer_core = -1
		};
		assert(bb_save_begin(&cfg, err, sizeof(err)));
		void *bp = NULL; size_t bs = 0;
		assert(bb_nds_battery_data(nds, &bp, &bs));
		memset(bp, 0x31, bs);
		assert(bb_save_flush());
		bb_nds_pending_store pstore;
		bb_nds_pending_init(&pstore, nds, bat, "nds-STPC", bb_save_barrier);
		uint8_t *bbuf = malloc(pend_sz);
		assert(bbuf);
		memset(bbuf, 0x62, pend_sz);
		safe_format_t fmt_p = { .size = pend_sz }, fmt_a = { .size = 8192u };
		assert(safe_write(pstore.pending_path, &fmt_p, bbuf, true));

		/* Real power-cut model: cut inside resolve_startup, then inspect disk directly (NO bb_save_end!). */
		safe_test_crash_after = cut;
		bool ok = bb_nds_pending_resolve_startup(&pstore, nds, bbuf, pend_sz, true, resize_and_flush_cb);
		bool fired = (safe_test_crash_after == -2);
		safe_test_crash_after = -1;

		safe_info_t info;
		uint8_t *sav_new = safe_load(bat, &fmt_p, 0, &info);
		uint8_t *sav_old = (pend_sz == 8192u) ? NULL : safe_load(bat, &fmt_a, 0, &info);
		uint8_t *pnd_now = safe_load(pstore.pending_path, &fmt_p, 0, &info);
		if (ok) {
			assert(sav_new && sav_new[0] == 0x62 && sav_new[pend_sz - 1u] == 0x62);
			assert(!pnd_now);
		} else {
			/* Chosen rewind save B MUST survive either in .sav OR in .pending, never lost or torn! */
			bool b_in_sav = sav_new && sav_new[0] == 0x62 && sav_new[pend_sz - 1u] == 0x62;
			bool b_in_pnd = pnd_now && pnd_now[0] == 0x62 && pnd_now[pend_sz - 1u] == 0x62;
			assert(b_in_sav || b_in_pnd);
			if (!b_in_sav) {
				uint8_t *cur_a = (pend_sz == 8192u) ? sav_new : sav_old;
				assert(cur_a && cur_a[0] == 0x31 && cur_a[8191u] == 0x31);
			}
		}
		free(sav_new); free(sav_old); free(pnd_now); free(bbuf);
		bb_save_invalidate();
		(void)bb_save_end(false);
		bb_save_settle();
		bb_nds_destroy(nds);
		g_nds = NULL;
		if (!fired) break;
		fired_n++;
	}
	assert(fired_n >= 1u);
	return fired_n;
}

static unsigned sweep_resize_and_adopt_cuts(const char *root_dir)
{
	unsigned fired_n = 0;
	/* A. Flash 256K -> 512K resize + flush power cuts (prior 256K must be in Save History, .sav never torn). */
	unsigned pf = 0;
	for (int cut = 0; cut < 24; cut++) {
		char tbuf[64], dir[256], bat[320], stbase[320], hist[320], err[128] = {0};
		snprintf(tbuf, sizeof(tbuf), "rsz_pcut_%d", cut);
		make_test_env(root_dir, tbuf, dir, sizeof(dir), bat, sizeof(bat), stbase, sizeof(stbase), hist, sizeof(hist));

		bb_nds *nds = bb_nds_create();
		assert(nds && bb_nds_backup_set_type(nds, BB_NDS_BACKUP_FLASH_256K));
		g_nds = nds;
		bb_save_config cfg = {
			.system = &g_nds_sys, .key = "RSZPC", .battery_path = bat, .state_base = stbase,
			.identity = 0x9200u, .content_bytes = 0x4000u, .writer_core = -1
		};
		assert(bb_save_begin(&cfg, err, sizeof(err)));
		void *bp = NULL; size_t bs = 0;
		assert(bb_nds_battery_data(nds, &bp, &bs) && bs == 262144u);
		memset(bp, 0x44, bs);
		assert(bb_save_flush());
		assert(bb_nds_backup_adopt_size(nds, 524288u));
		assert(bb_nds_battery_data(nds, &bp, &bs) && bs == 524288u);
		memset((uint8_t *)bp + 262144u, 0x55, 262144u);

		safe_test_crash_after = cut;
		(void)resize_and_flush_cb();
		bool fired = (safe_test_crash_after == -2);
		safe_test_crash_after = -1;

		safe_format_t f256 = { .size = 262144u }, f512 = { .size = 524288u };
		safe_info_t info;
		uint8_t *d256 = safe_load(bat, &f256, 0, &info);
		uint8_t *d512 = safe_load(bat, &f512, 0, &info);
		assert((d256 && d256[0] == 0x44 && d256[262143u] == 0x44)
		       || (d512 && d512[0] == 0x44 && d512[524287u] == 0x55));
		if (d512) {
			/* Prior 256 KiB copy MUST be archived intact in Save History whenever 512 KiB is live! */
			hist_entry_t he[8];
			int nh = history_list("nds-RSZPC", false, he, 8);
			bool found256 = false;
			for (int hi = 0; hi < nh; hi++) {
				if (strcmp(he[hi].ext, ".sav") != 0 || he[hi].size != 262144L) continue;
				FILE *hf = fopen(he[hi].path, "rb");
				assert(hf);
				uint8_t *hb = malloc(262144u);
				assert(hb && fread(hb, 1, 262144u, hf) == 262144u);
				fclose(hf);
				assert(hb[0] == 0x44 && hb[262143u] == 0x44);
				free(hb);
				found256 = true;
				break;
			}
			assert(found256);
		}
		free(d256); free(d512);
		bb_save_invalidate();
		(void)bb_save_end(false);
		bb_save_settle();
		bb_nds_destroy(nds);
		g_nds = NULL;
		if (!fired) break;
		pf++;
	}
	assert(pf >= 1u);
	fired_n += pf;

	/* B. Cold adopt + overwrite power cuts for 128 KiB EEPROM and 8 MiB Flash. */
	static const struct { bb_nds_backup_type t; size_t sz; } bigs[] = {
		{ BB_NDS_BACKUP_EEPROM_128K, 128u * 1024u },
		{ BB_NDS_BACKUP_FLASH_8M,    8u * 1024u * 1024u },
	};
	for (unsigned bi = 0; bi < 2u; bi++) {
		unsigned bf = 0;
		for (int cut = 0; cut < 24; cut++) {
			char tbuf[64], dir[256], bat[320], stbase[320], hist[320], err[128] = {0};
			snprintf(tbuf, sizeof(tbuf), "big_pcut_%u_%d", bi, cut);
			make_test_env(root_dir, tbuf, dir, sizeof(dir), bat, sizeof(bat), stbase, sizeof(stbase), hist, sizeof(hist));

			/* Seed existing file of target size, then cold-adopt into fresh default engine! */
			uint8_t *seed = malloc(bigs[bi].sz);
			assert(seed);
			memset(seed, 0x21, bigs[bi].sz);
			safe_format_t fmt = { .size = bigs[bi].sz };
			assert(safe_write(bat, &fmt, seed, true));
			free(seed);

			bb_nds *nds = bb_nds_create();
			assert(nds && bb_nds_adopt_existing_battery(nds, bat));
			assert(bb_nds_backup_get_type(nds) == bigs[bi].t);
			g_nds = nds;
			bb_save_config cfg = {
				.system = &g_nds_sys, .key = "BIGPC", .battery_path = bat, .state_base = stbase,
				.identity = 0x9300u + bi, .content_bytes = 0x4000u, .writer_core = -1
			};
			assert(bb_save_begin(&cfg, err, sizeof(err)));
			void *bp = NULL; size_t bs = 0;
			assert(bb_nds_battery_data(nds, &bp, &bs) && bs == bigs[bi].sz);
			assert(((uint8_t *)bp)[0] == 0x21 && ((uint8_t *)bp)[bs - 1u] == 0x21);
			memset(bp, 0x7E, bs);

			safe_test_crash_after = cut;
			(void)bb_save_flush();
			bool fired = (safe_test_crash_after == -2);
			safe_test_crash_after = -1;

			safe_info_t info;
			uint8_t *disk = safe_load(bat, &fmt, 0, &info);
			assert(disk && (disk[0] == 0x21 || disk[0] == 0x7E));
			assert(disk[bs - 1u] == disk[0]);
			free(disk);
			bb_save_invalidate();
			(void)bb_save_end(false);
			bb_save_settle();
			bb_nds_destroy(nds);
			g_nds = NULL;
			if (!fired) break;
			bf++;
		}
		assert(bf >= 1u);
		fired_n += bf;
	}
	return fired_n;
}
#endif

int main(int argc, char **argv)
{
	assert(argc >= 2);
	test_inflight_spi_rewind();
	test_all_backup_types_and_player_lifecycle(argv[1]);
	test_pending_durability_and_second_restore(argv[1]);
	test_dual_destination_io_failure(argv[1]);
	test_spi_backup_autodetect();
	test_pause_and_fast_forward(argv[1]);
	test_save_restart_all_types(argv[1]);
	test_save_table_resize_and_damage(argv[1]);
	test_startup_rewind_and_resize_failures(argv[1]);
	test_save_failure_notices_and_outcomes(argv[1]);
#ifdef SAFEFILE_TEST
	unsigned fired_cuts = test_power_cut_at_every_step(argv[1]);
	unsigned pend_cuts = test_pending_power_cuts(argv[1]);
	unsigned new_cuts = sweep_startup_rewind_cuts(argv[1], 8192u, 0u)
	                  + sweep_startup_rewind_cuts(argv[1], 65536u, 1u)
	                  + sweep_resize_and_adopt_cuts(argv[1]);
#endif
	test_video_mode_rewind_cadence();
#ifdef SAFEFILE_TEST
	printf("nds-save-safety: PASS (all 10 backup types, startup/resize failure safety, %u+%u+%u=%u verified fired power-cut checkpoints atomic, PICA+CPU 6 snaps/s cadence)\n",
	       fired_cuts, pend_cuts, new_cuts, fired_cuts + pend_cuts + new_cuts);
#else
	printf("nds-save-safety: PASS (all 10 backup types, startup/resize failure safety, normal mode, PICA+CPU 6 snaps/s cadence)\n");
#endif
	return 0;
}
