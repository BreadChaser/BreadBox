/* S4: Damaged records and real Game Boy adapter scenarios:
 *  S4a: Torn game.id in a -next dir + intact settled live folder + TWO verified Whole backups
 *       (tests Back + BOTH offered earlier copies; checks that hold-restore preserves the live folder).
 *  S4b: Corrupt live moved.id + verified Whole backup -> Earlier saves restore -> relaunch
 *       (checks that restore_from does not carry a corrupt moved.id).
 *  S4c: GBA path-owner record present ONLY as .bak or ONLY as .tmp, with Rev B replacing Rev A (batch + launch)
 *       (checks that the batch cache finds Rev A's progress via the alternate records).
 *  S4d: Foreign -build with colliding 64-bit g->owner alongside settled A
 *       (checks that step_settle leaves B's -build out of A's Set aside).
 *  S4e: Receipt pre-image .o- alone (no primary, no stage) + verified Whole backup -> Earlier saves restore.
 *  S4f: Real Game Boy adapter (systems/gb/sys_gb.c) batch move while another game holds active session lease
 *       (catches GB move_path omitting batch=true, dropping active lease and leaking GB lease). */
#define _GNU_SOURCE
#include "sweep.h"
#include "gb_bridge.h"
#include "bb_gen.h"
#include "bb_move.h"
#include "bb_paths.h"
#include "bb_progress_owner.h"
#include "gba_cart.h"
#include "gba_saveid.h"
#include "nes_progress.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

#define NES_SYS_FOLDER "Nintendo Entertainment System"

typedef struct {
	bb_content_id cart, leg;
	bb_nes_owner own;
	const char *title;
} s4_nes_ctx;

static void init_s4_nes(s4_nes_ctx *c, unsigned char seed, uint32_t crc, const char *ckey,
	const char *lkey, const char *title)
{
	memset(c, 0, sizeof *c);
	c->cart.crc = crc;
	snprintf(c->cart.key, sizeof c->cart.key, "%s", ckey);
	c->leg.crc = crc ^ 0x1010101u;
	snprintf(c->leg.key, sizeof c->leg.key, "%s", lkey);
	memcpy(c->own.magic, BB_NES_OWNER_MAGIC, sizeof c->own.magic);
	for (unsigned i = 0; i < sizeof c->own.digest; i++)
		c->own.digest[i] = (unsigned char)(seed * 29u + i * 7u + 11u);
	c->own.crc = (uint32_t)crc32(0, c->own.digest, sizeof c->own.digest);
	c->title = title;
}

static int s4_nes_route_cb(char folder[512], void *ctx)
{
	const s4_nes_ctx *c = ctx;
	return bb_nes_progress_route(folder, &c->cart, &c->leg, NULL, c->title, &c->own, true);
}

static int s4_nes_earlier_cb(void *ctx)
{
	const s4_nes_ctx *c = ctx;
	return bb_nes_earlier_saves(&c->cart, &c->leg, &c->own, c->title);
}

static bool init_nes_desc(sweep_game_desc *gd, const s4_nes_ctx *c, char tag)
{
	char hex[65];
	bbp_owner_hex(c->own.digest, hex);
	memset(gd, 0, sizeof *gd);
	gd->tag = tag;
	snprintf(gd->name, sizeof gd->name, "%s", c->title);
	memcpy(gd->owner_rec, &c->own, sizeof c->own);
	gd->owner_rec_len = sizeof c->own;
	sweep_fill_owner_hex16(&c->own, sizeof c->own, gd->owner_hex16);
	snprintf(gd->backup_rel, sizeof gd->backup_rel, "%s/nes-%s-1", BBP_PROGRESS_BACKUPS_DIR, hex);
	snprintf(gd->loose_rel, sizeof gd->loose_rel, "%s/%s.sav", BBP_OLD_SAVES("nes"), c->cart.key);
	gd->expect_battery = true;
	return true;
}

/* Helper: move v0, Use older v1 (Whole has v0), optionally Use older v2 (Whole has v0 and v1). */
static bool seed_nes_with_wholes(const s4_nes_ctx *c, const sweep_game_desc *gd, bool two_wholes, char folder_out[512])
{
	if (!tree_mkdir_p(BBP_OLD_SAVES("nes")) || !tree_mkdir_p(BBP_OLD_STATES("nes"))) return false;
	sweep_install_hooks();
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (!sweep_write_payload(gd->loose_rel, gd->tag, 0, true)) return false;
	if (bb_nes_progress_route(folder_out, &c->cart, &c->leg, NULL, c->title, &c->own, true) != BBP_ROUTE_NEW)
		return false;
	bbp_session_end();

	sweep_set_cards(BBM_CHOICE_USE_OLDER, 0);
	if (!sweep_write_payload(gd->loose_rel, gd->tag, 1, true)) return false;
	if (bb_nes_progress_route(folder_out, &c->cart, &c->leg, NULL, c->title, &c->own, true) != BBP_ROUTE_NEW)
		return false;
	bbp_session_end();

	if (two_wholes) {
		if (!sweep_write_payload(gd->loose_rel, gd->tag, 2, true)) return false;
		if (bb_nes_progress_route(folder_out, &c->cart, &c->leg, NULL, c->title, &c->own, true) != BBP_ROUTE_NEW)
			return false;
		bbp_session_end();
	}
	return true;
}

/* ============================================================================
 * S4a: Torn game.id in -next dir + intact live + TWO verified Whole backups
 * ============================================================================ */
static bool s4a_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	s4_nes_ctx c;
	init_s4_nes(&c, 41, 0x41414141u, "NES-CART-41414141", "NES-41410001", "Torn Next");
	init_nes_desc(&games[0], &c, 'A');
	char folder[512] = {0};
	if (!seed_nes_with_wholes(&c, &games[0], true, folder)) return false;

	/* Plant a broken -next for A whose game.id is torn (3 bytes "STR") and manifest is broken. */
	char bad_next[640], bad_gid[700], bad_man[700];
	snprintf(bad_next, sizeof bad_next, "%s/%s/.gen-%s-9999999999990001-next",
		BB_PROGRESS_ROOT, NES_SYS_FOLDER, games[0].owner_hex16);
	snprintf(bad_gid, sizeof bad_gid, "%s/" BBG_OWNER_RECORD, bad_next);
	snprintf(bad_man, sizeof bad_man, "%s/.gen.unsettled", bad_next);
	if (!tree_write_file(bad_gid, "STR", 3, false)) return false;
	if (!tree_write_file(bad_man, "BAD\n", 4, false)) return false;

	sh->a_versions = (uint8_t)((1u << 0) | (1u << 1) | (1u << 2));
	sh->a_newest = 2;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S4a:init");
	return true;
}

static bool s4a_run_script(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	(void)games;
	s4_nes_ctx c;
	init_s4_nes(&c, 41, 0x41414141u, "NES-CART-41414141", "NES-41410001", "Torn Next");
	char folder[512] = {0};

	sh->stage = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S4a:Op1:hold_restore");
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (bb_nes_progress_route(folder, &c.cart, &c.leg, NULL, c.title, &c.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();

	sh->stage = 2;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S4a:Op2:relaunch");
	if (bb_nes_progress_route(folder, &c.cart, &c.leg, NULL, c.title, &c.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();
	return true;
}

static bool s4a_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)games; (void)cut; (void)order;
	memset(out, 0, sizeof *out);
	out->ngames = 1;
	s4_nes_ctx c;
	init_s4_nes(&c, 41, 0x41414141u, "NES-CART-41414141", "NES-41410001", "Torn Next");
	sweep_route_ops ops = {
		.route = s4_nes_route_cb, .earlier_saves = s4_nes_earlier_cb,
		.system_id = "nes", .key = c.cart.key,
		.expected_game_tag = 'A', .expect_battery = true, .ctx = &c
	};
	sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[0]);
	return true;
}

/* ============================================================================
 * S4b: Corrupt moved.id in settled live folder + verified Whole backup
 * ============================================================================ */
static bool s4b_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	s4_nes_ctx c;
	init_s4_nes(&c, 42, 0x42424242u, "NES-CART-42424242", "NES-42420001", "Bad Receipt");
	init_nes_desc(&games[0], &c, 'A');
	char folder[512] = {0};
	if (!seed_nes_with_wholes(&c, &games[0], false, folder)) return false;

	char rec[640];
	snprintf(rec, sizeof rec, "%s/" BBM_RECEIPT, folder);
	if (!tree_write_file(rec, "CORRUPT_RECEIPT_BYTES", 21, true)) return false;

	sh->a_versions = (uint8_t)((1u << 0) | (1u << 1));
	sh->a_newest = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S4b:init");
	return true;
}

static bool s4b_run_script(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	(void)games;
	s4_nes_ctx c;
	init_s4_nes(&c, 42, 0x42424242u, "NES-CART-42424242", "NES-42420001", "Bad Receipt");
	char folder[512] = {0};

	sh->stage = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S4b:Op1:earlier_saves");
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	/* Even if earlier_saves succeeds, the follow-up launch tests whether corrupt moved.id still blocks! */
	if (bb_nes_earlier_saves(&c.cart, &c.leg, &c.own, c.title) != 1) return false;

	sh->stage = 2;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S4b:Op2:relaunch");
	/* Do not abort the script if relaunch blocks: let cut=0 and every cut run restart+invariants. */
	(void)bb_nes_progress_route(folder, &c.cart, &c.leg, NULL, c.title, &c.own, true);
	bbp_session_end();
	return true;
}

static bool s4b_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)games; (void)cut; (void)order;
	memset(out, 0, sizeof *out);
	out->ngames = 1;
	s4_nes_ctx c;
	init_s4_nes(&c, 42, 0x42424242u, "NES-CART-42424242", "NES-42420001", "Bad Receipt");
	sweep_route_ops ops = {
		.route = s4_nes_route_cb, .earlier_saves = s4_nes_earlier_cb,
		.system_id = "nes", .key = c.cart.key,
		.expected_game_tag = 'A', .expect_battery = true, .ctx = &c
	};
	sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[0]);
	return true;
}

/* ============================================================================
 * S4c: GBA path-owner record present ONLY as .bak or ONLY as .tmp (batch + launch)
 * ============================================================================ */
#define S4C_ROM "roms/DmgAdv.gba"

typedef struct { const char *rom_path; char key[GBA_ID_LEN]; } s4c_ctx;

static int s4c_launch_cb(char folder[512], void *ctx)
{
	s4c_ctx *c = ctx;
	folder[0] = 0;
	gba_saveid_route_scope(folder, 512);
	bool ok = gba_saveid_open(c->rom_path, c->key);
	gba_saveid_close();
	gba_saveid_route_scope(NULL, 0);
	if (!ok) return BBP_ROUTE_BLOCKED;
	return folder[0] ? BBP_ROUTE_NEW : BBP_ROUTE_LEGACY;
}

static int s4c_earlier_cb(void *ctx)
{
	const s4c_ctx *c = ctx;
	return gba_saveid_earlier_saves(c->rom_path);
}

static bool s4c_setup_kind(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh, const char *suffix)
{
	if (!tree_mkdir_p("roms") || !tree_mkdir_p(BBP_OLD_SAVES("gba")) ||
	    !tree_mkdir_p(BBP_OLD_STATES("gba")) || !tree_mkdir_p(BBP_CONFIG_DIR))
		return false;

	/* Identify Rev B first, then Rev A. */
	gba_cart_id ca, cb;
	if (!sweep_write_gba_rom(S4C_ROM, "DMGA", 0x44) || !gba_cart_identify(S4C_ROM, &cb)) return false;
	if (!sweep_write_gba_rom(S4C_ROM, "DMGA", 0x43) || !gba_cart_identify(S4C_ROM, &ca)) return false;

	gba_cart_id *cs[2] = {&ca, &cb};
	static const char tags[2] = {'A', 'B'};
	for (unsigned i = 0; i < 2; i++) {
		char key[GBA_ID_LEN], hex[65];
		gba_saveid_key(cs[i], key);
		bbp_owner_hex(cs[i]->digest, hex);
		memset(&games[i], 0, sizeof games[i]);
		games[i].tag = tags[i];
		snprintf(games[i].name, sizeof games[i].name, "DmgAdv (%c)", tags[i]);
		memcpy(games[i].owner_rec, cs[i]->digest, 32);
		uint32_t crc = (uint32_t)crc32(0, cs[i]->digest, 32);
		memcpy(games[i].owner_rec + 32, &crc, 4);
		games[i].owner_rec_len = 36;
		sweep_fill_owner_hex16(games[i].owner_rec, 36, games[i].owner_hex16);
		snprintf(games[i].backup_rel, sizeof games[i].backup_rel, "%s/gba-%s-1", BBP_PROGRESS_BACKUPS_DIR, hex);
		bbp_game g = {.system = GBA_SYSTEM_ID, .key = key};
		bbp_path(games[i].loose_rel, sizeof games[i].loose_rel, BBP_BATTERY, &g, 0, NULL);
		games[i].expect_battery = true;
	}
	if (!sweep_write_payload(games[0].loose_rel, 'A', 0, true)) return false;

	/* Move Rev A cleanly (writes primary .rom-owner), then rename primary -> primary.<suffix> (.bak or .tmp)
	 * and replace S4C_ROM with Rev B. */
	sweep_install_hooks();
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (gba_saveid_move_path(S4C_ROM) != 0) return false;
	char rec[512], moved_rec[560];
	if (!gba_rom_owner_new_path(S4C_ROM, rec)) return false;
	snprintf(moved_rec, sizeof moved_rec, "%s%s", rec, suffix);
	if (rename(rec, moved_rec) != 0) return false;
	if (!sweep_write_gba_rom(S4C_ROM, "DMGA", 0x44)) return false;

	sh->a_versions = (uint8_t)(1u << 0);
	sh->a_newest = 0;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S4c(%s):init", suffix);
	return true;
}

static bool s4c_bak_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	return s4c_setup_kind(games, sh, ".bak");
}

static bool s4c_tmp_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	return s4c_setup_kind(games, sh, ".tmp");
}

static bool s4c_run_script(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	(void)games;
	/* Op 1: Batch route on Rev B with .rom-owner present only as .bak / .tmp.
	 * Correct behavior: defers (rc==2), NEVER publishes a blank folder for Rev B! */
	sh->stage = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S4c:Op1:batch_revB");
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	gba_saveid_plan_scope(true);
	bb_move_plan p = {0};
	(void)gba_saveid_plan_path(S4C_ROM, &p);
	(void)gba_saveid_move_path(S4C_ROM);
	gba_saveid_plan_scope(false);

	/* Op 2: Launch Rev B -> must adopt Rev A's battery bytes (NOT launch blank!). */
	sh->stage = 2;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S4c:Op2:launch_revB");
	s4c_ctx c = {.rom_path = S4C_ROM};
	char folder[512] = {0};
	if (s4c_launch_cb(folder, &c) != BBP_ROUTE_NEW) return false;
	bbp_session_end();
	return true;
}

static bool s4c_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)games; (void)cut;
	memset(out, 0, sizeof *out);
	out->ngames = 2;
	out->allow_rev_adoption = true;
	out->games[0].route_rc = BBP_ROUTE_BLOCKED;
	out->games[0].expect_this_game_blocked = true;
	out->games[0].end_state = END_NONE;

	/* order 0: run batch first then launch; order 1: launch directly. */
	if (order == 0) {
		sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
		gba_saveid_plan_scope(true);
		bb_move_plan p = {0};
		(void)gba_saveid_plan_path(S4C_ROM, &p);
		(void)gba_saveid_move_path(S4C_ROM);
		gba_saveid_plan_scope(false);
	}
	s4c_ctx c = {.rom_path = S4C_ROM};
	gba_cart_id id;
	if (!gba_cart_identify(S4C_ROM, &id)) return false;
	gba_saveid_key(&id, c.key);
	sweep_route_ops ops = {
		.route = s4c_launch_cb, .earlier_saves = s4c_earlier_cb,
		.system_id = GBA_SYSTEM_ID, .key = c.key,
		.expected_game_tag = 'A', .expect_battery = true, .ctx = &c
	};
	sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[1]);
	return true;
}

/* ============================================================================
 * S4d: Foreign -build with colliding 64-bit g->owner (Rule 2 / L1)
 * ============================================================================ */
static bool s4d_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	s4_nes_ctx ca, cb;
	init_s4_nes(&ca, 44, 0x44444444u, "NES-CART-44444444", "NES-44440001", "Owner A");
	init_s4_nes(&cb, 45, 0x45454545u, "NES-CART-45454545", "NES-45450002", "Owner B");
	init_nes_desc(&games[0], &ca, 'A');
	init_nes_desc(&games[1], &cb, 'B');

	if (!tree_mkdir_p(BBP_OLD_SAVES("nes")) || !tree_mkdir_p(BBP_OLD_STATES("nes"))) return false;
	sweep_install_hooks();
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (!sweep_write_payload(games[0].loose_rel, 'A', 0, true)) return false;
	char fa[512] = {0};
	if (bb_nes_progress_route(fa, &ca.cart, &ca.leg, NULL, ca.title, &ca.own, true) != BBP_ROUTE_NEW)
		return false;
	bbp_session_end();

	/* Plant a foreign -build directory under A's 16-hex owner prefix holding B's game.id and B's payload! */
	char foreign_build[640], fgid[700], fbat[700];
	snprintf(foreign_build, sizeof foreign_build, "%s/%s/.gen-%s-8888888888880001-build",
		BB_PROGRESS_ROOT, NES_SYS_FOLDER, games[0].owner_hex16);
	snprintf(fgid, sizeof fgid, "%s/" BBG_OWNER_RECORD, foreign_build);
	if (!tree_write_file(fgid, games[1].owner_rec, games[1].owner_rec_len, false)) return false;
	bbp_game gb = {.system = "nes", .key = cb.cart.key, .progress_dir = foreign_build, .save_name = "Owner B"};
	if (bbp_path(fbat, sizeof fbat, BBP_BATTERY, &gb, 0, NULL) <= 0) return false;
	if (!sweep_write_payload(fbat, 'B', 0, false)) return false;

	sh->a_versions = (uint8_t)(1u << 0);
	sh->a_newest = 0;
	sh->b_versions = (uint8_t)(1u << 0);
	sh->b_newest = 0;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S4d:init");
	return true;
}

static bool s4d_run_script(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	(void)games;
	s4_nes_ctx ca;
	init_s4_nes(&ca, 44, 0x44444444u, "NES-CART-44444444", "NES-44440001", "Owner A");
	char fa[512] = {0};
	sh->stage = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S4d:Op1:A_launch_foreign_build");
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	/* Return true regardless of whether the foreign folder was refused or parked so the invariants run. */
	(void)bb_nes_progress_route(fa, &ca.cart, &ca.leg, NULL, ca.title, &ca.own, true);
	bbp_session_end();
	return true;
}

static bool s4d_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)cut; (void)order;
	memset(out, 0, sizeof *out);
	out->ngames = 2;
	/* Game B has only the planted foreign -build dir; we check it was NOT parked into A's Set aside (I2/I5). */
	out->games[1].route_rc = BBP_ROUTE_BLOCKED;
	out->games[1].expect_this_game_blocked = true;
	out->games[1].end_state = END_NONE;

	char foreign_build[640];
	snprintf(foreign_build, sizeof foreign_build, "%s/%s/.gen-%s-8888888888880001-build",
		BB_PROGRESS_ROOT, NES_SYS_FOLDER, games[0].owner_hex16);
	tree_snap fb_before = {0}, fb_after = {0};
	(void)tree_snap_take(foreign_build, &fb_before);

	s4_nes_ctx ca;
	init_s4_nes(&ca, 44, 0x44444444u, "NES-CART-44444444", "NES-44440001", "Owner A");
	/* Foreign -build at colliding 64-bit prefix is ignored by own_only: A plays, foreign -build untouched (I5). */
	sweep_route_ops ops = {
		.route = s4_nes_route_cb, .earlier_saves = s4_nes_earlier_cb,
		.system_id = "nes", .key = ca.cart.key,
		.expected_game_tag = 'A', .expect_battery = true, .ctx = &ca
	};
	sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[0]);

	(void)tree_snap_take(foreign_build, &fb_after);
	if (fb_before.count > 0 && !tree_snap_equal(&fb_before, &fb_after)) {
		out->games[0].other_touched_i5 = true;
		snprintf(out->games[0].i5_detail, sizeof out->games[0].i5_detail,
			"A touched/parked B's foreign -build directory");
	}
	tree_snap_free(&fb_before);
	tree_snap_free(&fb_after);
	return true;
}

/* ============================================================================
 * S4e: Receipt pre-image .o- alone (no primary, no stage) + verified Whole
 * ============================================================================ */
static bool s4e_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	s4_nes_ctx c;
	init_s4_nes(&c, 46, 0x46464646u, "NES-CART-46464646", "NES-46460001", "Preimage Hold");
	init_nes_desc(&games[0], &c, 'A');
	char folder[512] = {0};
	if (!seed_nes_with_wholes(&c, &games[0], false, folder)) return false;

	char rec[640], pre[700];
	snprintf(rec, sizeof rec, "%s/" BBM_RECEIPT, folder);
	snprintf(pre, sizeof pre, "%s/" BBM_RECEIPT ".o-3000000000000099-12345678-123456789abcdef0", folder);
	if (rename(rec, pre) != 0) return false;

	sh->a_versions = (uint8_t)((1u << 0) | (1u << 1));
	sh->a_newest = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S4e:init");
	return true;
}

static bool s4e_run_script(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	(void)games;
	s4_nes_ctx c;
	init_s4_nes(&c, 46, 0x46464646u, "NES-CART-46464646", "NES-46460001", "Preimage Hold");
	char folder[512] = {0};

	sh->stage = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S4e:Op1:hold_restore");
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (bb_nes_progress_route(folder, &c.cart, &c.leg, NULL, c.title, &c.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();
	return true;
}

static bool s4e_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)games; (void)cut; (void)order;
	memset(out, 0, sizeof *out);
	out->ngames = 1;
	s4_nes_ctx c;
	init_s4_nes(&c, 46, 0x46464646u, "NES-CART-46464646", "NES-46460001", "Preimage Hold");
	sweep_route_ops ops = {
		.route = s4_nes_route_cb, .earlier_saves = s4_nes_earlier_cb,
		.system_id = "nes", .key = c.cart.key,
		.expected_game_tag = 'A', .expect_battery = true, .ctx = &c
	};
	sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[0]);
	return true;
}

/* ============================================================================
 * S4f: Real Game Boy adapter (systems/gb/sys_gb.c) batch move + session lease
 * ============================================================================ */
#define S4F_GB_ROM "roms/GbQuest.gb"

static bool s4f_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	if (!tree_mkdir_p("roms") || !tree_mkdir_p(BBP_OLD_SAVES("gb")) ||
	    !tree_mkdir_p(BBP_OLD_STATES("gb")) || !tree_mkdir_p(BBP_OLD_SAVES("nes")) ||
	    !tree_mkdir_p(BBP_OLD_STATES("nes")))
		return false;

	/* Game A: settled NES session-lease holder. */
	s4_nes_ctx ca;
	init_s4_nes(&ca, 47, 0x47474747u, "NES-CART-47474747", "NES-47470001", "Lease Holder");
	init_nes_desc(&games[0], &ca, 'A');
	if (!sweep_write_payload(games[0].loose_rel, 'A', 0, true)) return false;
	sweep_install_hooks();
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	char fa[512] = {0};
	if (bb_nes_progress_route(fa, &ca.cart, &ca.leg, NULL, ca.title, &ca.own, true) != BBP_ROUTE_NEW)
		return false;
	bbp_session_end();

	/* Game B: real Game Boy cartridge + loose GB battery. */
	char full_key[32], sampled_key[32];
	memset(&games[1], 0, sizeof games[1]);
	games[1].tag = 'B';
	snprintf(games[1].name, sizeof games[1].name, "GbQuest");
	if (!gb_bridge_make_rom(S4F_GB_ROM, "GBQUEST", 0x55, full_key, sampled_key,
	    games[1].owner_rec, &games[1].owner_rec_len, games[1].owner_hex16))
		return false;
	snprintf(games[1].backup_rel, sizeof games[1].backup_rel, "%s/gb-%s-1",
		BBP_PROGRESS_BACKUPS_DIR, full_key);
	snprintf(games[1].loose_rel, sizeof games[1].loose_rel, "%s/%s.sav", BBP_OLD_SAVES("gb"), full_key);
	games[1].expect_battery = true;
	if (!sweep_write_payload(games[1].loose_rel, 'B', 0, true)) return false;

	sh->a_versions = (uint8_t)(1u << 0);
	sh->a_newest = 0;
	sh->b_versions = (uint8_t)(1u << 0);
	sh->b_newest = 0;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S4f:init");
	return true;
}

static bool s4f_run_script(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	/* Op 1: Real GB adapter batch move via bb_system_gb.shell->plan_scope/plan_path/move_path */
	sh->stage = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S4f:Op1:gb_batch_move");
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	gb_bridge_plan_scope(true);
	bb_move_plan p = {0};
	(void)gb_bridge_plan_path(S4F_GB_ROM, &p);
	int rc = gb_bridge_move_path(S4F_GB_ROM);
	gb_bridge_plan_scope(false);
	bbp_session_end();
	if (rc != 0) return false;

	/* Op 2: Loose GB edit v1 + Keep (tests I4 on GB route). Setup's batch never asks: it holds the game (3) and the
	 * player's own launch asks; the card answers Keep. */
	fs_cut_pause();
	fs_cut_settle();
	if (!sweep_write_payload(games[1].loose_rel, 'B', 1, true)) return false;
	sh->stage = 2;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S4f:Op2:gb_keep");
	sh->b_versions = (uint8_t)((1u << 0) | (1u << 1));
	sh->b_newest = 1;
	sh->keep_active = true;
	fs_cut_resume();

	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	rc = gb_bridge_move_path(S4F_GB_ROM);
	bbp_session_end();
	if (rc != 3) return false;
	rc = gb_bridge_launch_route(S4F_GB_ROM);
	bbp_session_end();
	return rc == 0;
}

static bool s4f_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)order;
	memset(out, 0, sizeof *out);
	out->ngames = 2;

	tree_snap rel_before = {0}, rel_after = {0};
	if (cut->keep_active) {
		out->released_i4_checked = true;
		if (!sweep_snap_released(".", &rel_before)) return false;
	}

	/* Launch Game A and KEEP A's active session lease held across GB's batch move_path! */
	s4_nes_ctx ca;
	init_s4_nes(&ca, 47, 0x47474747u, "NES-CART-47474747", "NES-47470001", "Lease Holder");
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	out->games[0].route_rc = bb_nes_progress_route(out->games[0].live_folder,
		&ca.cart, &ca.leg, NULL, ca.title, &ca.own, true);
	if (out->games[0].route_rc == BBP_ROUTE_NEW) {
		out->games[0].relaunch_ok = true;
		out->games[0].end_state = END_LAUNCHED;
		sweep_inspect_battery(out->games[0].live_folder, "nes", ca.cart.key, &out->games[0]);
	}

	/* Run real GB batch move while A's session lease is active. */
	gb_bridge_plan_scope(true);
	bb_move_plan p = {0};
	(void)gb_bridge_plan_path(S4F_GB_ROM, &p);
	int mrc = gb_bridge_move_path(S4F_GB_ROM);
	gb_bridge_plan_scope(false);

	/* Check lease isolation: A's lease must still be held, and GB must NOT have left its lease held! */
	uint32_t a_try = bbg_lease_take(games[0].owner_hex16);
	if (a_try != 0) {
		bbg_lease_drop(games[0].owner_hex16, a_try);
		out->games[1].extra_fail = true;
		snprintf(out->games[1].extra_detail, sizeof out->games[1].extra_detail,
			"GB move_path dropped active session lease of game A (batch=false bug)");
	}
	uint32_t gb_try = bbg_lease_take(games[1].owner_hex16);
	if (gb_try == 0) {
		out->games[1].extra_fail = true;
		snprintf(out->games[1].extra_detail, sizeof out->games[1].extra_detail,
			"GB move_path leaked its own lease after batch exit (batch=false bug)");
	} else {
		bbg_lease_drop(games[1].owner_hex16, gb_try);
	}
	bbp_session_end();
	/* A batch that met the 0.9.5 edit held the game without asking; the player's launch asks (Keep). */
	if (mrc == 3 && cut->keep_active) {
		mrc = gb_bridge_launch_route(S4F_GB_ROM);
		bbp_session_end();
	}

	/* Verify GB folder & settings route + battery bytes. */
	if (mrc == 0 && sweep_find_live_folder(".", "Game Boy", &games[1], out->games[1].live_folder)) {
		out->games[1].route_rc = BBP_ROUTE_NEW;
		out->games[1].relaunch_ok = gb_bridge_settings_route(S4F_GB_ROM);
		out->games[1].end_state = out->games[1].relaunch_ok ? END_LAUNCHED : END_STRANDED;
		char gb_key[64] = {0};
		const char *sl = strrchr(games[1].loose_rel, '/');
		if (sl) {
			const char *dot = strrchr(sl + 1, '.');
			snprintf(gb_key, sizeof gb_key, "%.*s", dot ? (int)(dot - (sl + 1)) : (int)strlen(sl + 1), sl + 1);
		}
		sweep_inspect_battery(out->games[1].live_folder, "gb", gb_key, &out->games[1]);
	} else {
		out->games[1].route_rc = BBP_ROUTE_BLOCKED;
		out->games[1].end_state = END_STRANDED;
	}

	if (cut->keep_active) {
		if (!sweep_snap_released(".", &rel_after)) { tree_snap_free(&rel_before); return false; }
		if (!tree_snap_equal(&rel_before, &rel_after)) {
			out->released_i4_violated = true;
			snprintf(out->released_i4_detail, sizeof out->released_i4_detail,
				"S4f GB released tree changed during Keep restart");
		}
		tree_snap_free(&rel_before);
		tree_snap_free(&rel_after);
	}
	return true;
}

const sweep_scenario g_scenario_s4a = {
	.id = "S4a",
	.summary = "Damaged torn game.id in -next + intact live + 2 Whole backups (Back + both picks + relaunch)",
	.ngames = 1, .has_two_orders = false,
	.setup = s4a_setup, .run_script = s4a_run_script, .restart = s4a_restart,
};
const sweep_scenario g_scenario_s4b = {
	.id = "S4b",
	.summary = "Damaged corrupt live moved.id + verified Whole backup -> Earlier saves -> relaunch",
	.ngames = 1, .has_two_orders = false,
	.setup = s4b_setup, .run_script = s4b_run_script, .restart = s4b_restart,
};
const sweep_scenario g_scenario_s4c_bak = {
	.id = "S4c-bak",
	.summary = "GBA .rom-owner present only as .bak, rev B replacing rev A (batch + launch)",
	.ngames = 2, .has_two_orders = true,
	.setup = s4c_bak_setup, .run_script = s4c_run_script, .restart = s4c_restart,
};
const sweep_scenario g_scenario_s4c_tmp = {
	.id = "S4c-tmp",
	.summary = "GBA .rom-owner present only as .tmp, rev B replacing rev A (batch + launch)",
	.ngames = 2, .has_two_orders = true,
	.setup = s4c_tmp_setup, .run_script = s4c_run_script, .restart = s4c_restart,
};
const sweep_scenario g_scenario_s4d = {
	.id = "S4d",
	.summary = "Foreign -build colliding on 64-bit g->owner alongside settled A (Rule 2 / L1)",
	.ngames = 2, .has_two_orders = false,
	.setup = s4d_setup, .run_script = s4d_run_script, .restart = s4d_restart,
};
const sweep_scenario g_scenario_s4e = {
	.id = "S4e",
	.summary = "Receipt pre-image .o- alone (no primary/stage) + verified Whole -> Earlier saves",
	.ngames = 1, .has_two_orders = false,
	.setup = s4e_setup, .run_script = s4e_run_script, .restart = s4e_restart,
};
const sweep_scenario g_scenario_s4f = {
	.id = "S4f",
	.summary = "Real Game Boy adapter (sys_gb.c) batch move + Keep + active session lease isolation",
	.ngames = 2, .has_two_orders = false,
	.setup = s4f_setup, .run_script = s4f_run_script, .restart = s4f_restart,
};
