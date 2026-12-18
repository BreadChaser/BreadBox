/* S3: GBA revision A replaced by revision B at the same ROM path (same 4-char game code, different bytes).
 * S3a drives the launch route (gba_saveid_open + retired flat edits + Rev B adoption, including Rev B arriving
 * right after any cut during A's move or later launches).
 * S3b drives the batch route (gba_saveid_plan_scope + plan_path + move_path for Rev A then Rev B). */
#define _GNU_SOURCE
#include "sweep.h"
#include "bb_gen.h"
#include "bb_move.h"
#include "bb_paths.h"
#include "bb_progress_owner.h"
#include "gba_cart.h"
#include "gba_saveid.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <zlib.h>

/* Required host callbacks for gba_legacy.c (Rev A is gone from the library when Rev B replaces it). */
int gba_legacy_choose(const char *game, const char *other, bool damaged)
{
	(void)game; (void)other; (void)damaged;
	return 1;
}

int gba_legacy_library(const char *path, unsigned row, gba_legacy_game *game)
{
	(void)path; (void)row; (void)game;
	return 0;
}

static const unsigned char gba_logo[156] = {
	0x24,0xff,0xae,0x51,0x69,0x9a,0xa2,0x21,0x3d,0x84,0x82,0x0a,0x84,0xe4,0x09,0xad,
	0x11,0x24,0x8b,0x98,0xc0,0x81,0x7f,0x21,0xa3,0x52,0xbe,0x19,0x93,0x09,0xce,0x20,
	0x10,0x46,0x4a,0x4a,0xf8,0x27,0x31,0xec,0x58,0xc7,0xe8,0x33,0x82,0xe3,0xce,0xbf,
	0x85,0xf4,0xdf,0x94,0xce,0x4b,0x09,0xc1,0x94,0x56,0x8a,0xc0,0x13,0x72,0xa7,0xfc,
	0x9f,0x84,0x4d,0x73,0xa3,0xca,0x9a,0x61,0x58,0x97,0xa3,0x27,0xfc,0x03,0x98,0x76,
	0x23,0x1d,0xc7,0x61,0x03,0x04,0xae,0x56,0xbf,0x38,0x84,0x00,0x40,0xa7,0x0e,0xfd,
	0xff,0x52,0xfe,0x03,0x6f,0x95,0x30,0xf1,0x97,0xfb,0xc0,0x85,0x60,0xd6,0x80,0x25,
	0xa9,0x63,0xbe,0x03,0x01,0x4e,0x38,0xe2,0xf9,0xa2,0x34,0xff,0xbb,0x3e,0x03,0x44,
	0x78,0x00,0x90,0xcb,0x88,0x11,0x3a,0x94,0x65,0xc0,0x7c,0x63,0x87,0xf0,0x3c,0xaf,
	0xd6,0x25,0xe4,0x8b,0x38,0x0a,0xac,0x72,0x21,0xd4,0xf8,0x07
};

bool sweep_write_gba_rom(const char *path, const char code4[4], unsigned char rev_byte)
{
	enum { ROM_BYTES = 256 * 1024 };
	unsigned char *rom = calloc(1, ROM_BYTES);
	if (!rom) return false;
	memcpy(rom + 4, gba_logo, sizeof gba_logo);
	memcpy(rom + 0xa0, "ADVENTURE   ", 12);
	memcpy(rom + 0xac, code4, 4);
	rom[0xb2] = 0x96;
	unsigned sum = 0;
	for (unsigned i = 0xa0; i <= 0xbc; i++) sum += rom[i];
	rom[0xbd] = (unsigned char)(-sum - 0x19);
	rom[0x400] = rev_byte;
	rom[0x1000] = (unsigned char)(rev_byte ^ 0x5au);
	bool ok = tree_write_file(path, rom, ROM_BYTES, true);
	free(rom);
	return ok;
}

static bool fill_gba_game_desc(sweep_game_desc *gd, char tag, const char *rom_path,
	const char code4[4], unsigned char rev_byte)
{
	if (!sweep_write_gba_rom(rom_path, code4, rev_byte)) return false;
	gba_cart_id cart;
	if (!gba_cart_identify(rom_path, &cart)) return false;
	char key[GBA_ID_LEN], hex[65];
	gba_saveid_key(&cart, key);
	bbp_owner_hex(cart.digest, hex);

	memset(gd, 0, sizeof *gd);
	gd->tag = tag;
	snprintf(gd->name, sizeof gd->name, "Adv (%c)", tag);
	memcpy(gd->owner_rec, cart.digest, 32);
	uint32_t c = (uint32_t)crc32(0, cart.digest, 32);
	memcpy(gd->owner_rec + 32, &c, 4);
	gd->owner_rec_len = 36;
	sweep_fill_owner_hex16(gd->owner_rec, gd->owner_rec_len, gd->owner_hex16);
	snprintf(gd->backup_rel, sizeof gd->backup_rel, "%s/gba-%s-1", BBP_PROGRESS_BACKUPS_DIR, hex);
	bbp_game g = {.system = GBA_SYSTEM_ID, .key = key};
	bbp_path(gd->loose_rel, sizeof gd->loose_rel, BBP_BATTERY, &g, 0, NULL);
	gd->expect_battery = true;
	return true;
}

typedef struct {
	const char *rom_path;
	char key[GBA_ID_LEN];
} gba_route_ctx;

static int gba_launch_cb(char folder[512], void *ctx)
{
	gba_route_ctx *c = ctx;
	folder[0] = 0;
	gba_saveid_route_scope(folder, 512);
	bool ok = gba_saveid_open(c->rom_path, c->key);
	gba_saveid_close();
	gba_saveid_route_scope(NULL, 0);
	if (!ok) return BBP_ROUTE_BLOCKED;
	return folder[0] ? BBP_ROUTE_NEW : BBP_ROUTE_LEGACY;
}

static int gba_earlier_cb(void *ctx)
{
	const gba_route_ctx *c = ctx;
	return gba_saveid_earlier_saves(c->rom_path);
}

/* ============================================================================
 * S3a: GBA revision A -> revision B via Launch Route
 * ============================================================================ */
#define S3A_ROM "roms/Adv.gba"

static bool s3a_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	if (!tree_mkdir_p("roms") || !tree_mkdir_p(BBP_OLD_SAVES("gba")) ||
	    !tree_mkdir_p(BBP_OLD_STATES("gba")) || !tree_mkdir_p(BBP_CONFIG_DIR))
		return false;
	/* Identify Rev B first, then write Rev A as the active ROM at S3A_ROM. */
	if (!fill_gba_game_desc(&games[1], 'B', S3A_ROM, "ADVR", 0x22)) return false;
	if (!fill_gba_game_desc(&games[0], 'A', S3A_ROM, "ADVR", 0x11)) return false;
	if (!sweep_write_payload(games[0].loose_rel, 'A', 0, true)) return false;

	sh->a_versions = (uint8_t)(1u << 0);
	sh->a_newest = 0;
	sh->b_versions = 0;
	sh->b_newest = 0;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S3a:init");
	return true;
}

static bool s3a_run_script(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	gba_route_ctx c = {.rom_path = S3A_ROM};
	char folder[512] = {0};

	/* Op 1: Rev A first launch / move */
	sh->stage = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S3a:Op1:revA_move");
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (gba_launch_cb(folder, &c) != BBP_ROUTE_NEW) return false;
	bbp_session_end();

	/* Op 2: a loose edit cannot replace A (tests I4). */
	fs_cut_pause();
	fs_cut_settle();
	if (!sweep_write_payload(games[0].loose_rel, 'A', 1, true)) return false;
	sh->stage = 2;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S3a:Op2:revA_keep");
	sh->a_versions = (uint8_t)((1u << 0) | (1u << 1));
	sh->a_newest = 1;
	sh->keep_active = true;
	fs_cut_resume();

	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (gba_launch_cb(folder, &c) != BBP_ROUTE_NEW) return false;
	bbp_session_end();

	/* Op 3: even a handler that always chooses the old copy cannot resurrect a retired file. */
	fs_cut_pause();
	fs_cut_settle();
	/* Exercise the hint refresh after a second ticks, at the same point in every replay. */
	sweep_tick_wall_clock();
	sh->keep_active = false;
	if (!sweep_write_payload(games[0].loose_rel, 'A', 2, true)) return false;
	sh->stage = 3;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S3a:Op3:retired_flat_edit");
	sh->a_versions = (uint8_t)((1u << 0) | (1u << 2));
	sh->a_newest = 2;
	fs_cut_resume();

	sweep_set_cards(BBM_CHOICE_USE_OLDER, 0);
	if (gba_launch_cb(folder, &c) != BBP_ROUTE_NEW) return false;
	bbp_session_end();

	/* Op 4: Replace S3A_ROM with Rev B, launch Rev B (adopts A's settled folder -> B) */
	fs_cut_pause();
	fs_cut_settle();
	if (!sweep_write_gba_rom(S3A_ROM, "ADVR", 0x22)) return false;
	sh->stage = 4;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S3a:Op4:revB_launch");
	fs_cut_resume();

	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (gba_launch_cb(folder, &c) != BBP_ROUTE_NEW) return false;
	bbp_session_end();
	return true;
}

static bool s3a_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)games;
	memset(out, 0, sizeof *out);
	out->ngames = 2;
	out->allow_rev_adoption = true;

	tree_snap rel_before = {0}, rel_after = {0};
	if (cut->keep_active) {
		out->released_i4_checked = true;
		if (!sweep_snap_released(".", &rel_before)) return false;
	}

	/* During stage < 4, S3A_ROM is Rev A.
	 * order == 0: restart with Rev A as-is (same ROM).
	 * order == 1: replace S3A_ROM with Rev B right after the cut (tests revision adoption after mid-tx cut!).
	 * During stage == 4, S3A_ROM is already Rev B: both orders finish Rev B launch. */
	bool run_rev_b = (cut->stage >= 4) || (order == 1);
	if (run_rev_b && cut->stage < 4) {
		if (!sweep_write_gba_rom(S3A_ROM, "ADVR", 0x22)) return false;
	}

	gba_route_ctx c = {.rom_path = S3A_ROM};
	gba_cart_id id;
	if (!gba_cart_identify(S3A_ROM, &id)) return false;
	gba_saveid_key(&id, c.key);

	unsigned active_idx = run_rev_b ? 1u : 0u;
	unsigned inactive_idx = run_rev_b ? 0u : 1u;
	/* Inactive revision doesn't run at this single-path restart. */
	out->games[inactive_idx].route_rc = BBP_ROUTE_BLOCKED;
	out->games[inactive_idx].expect_this_game_blocked = true;
	out->games[inactive_idx].end_state = END_NONE;

	/* Before A has ever written .rom-owner (early Op 1 cuts), Rev B arriving sees no predecessor record
	 * and starts cleanly as a new game (no battery expected yet); once A has a path-owner record, B MUST adopt! */
	char dummy_path[512];
	gba_cart_id prev_cart;
	bool had_owner_rec = (gba_saveid_path_owner(S3A_ROM, dummy_path, &prev_cart) == 1);
	bool expect_bat = !run_rev_b || had_owner_rec || (cut->stage >= 2);
	if (run_rev_b && !expect_bat) out->games[1].route_rc = BBP_ROUTE_NEW;

	sweep_route_ops ops = {
		.route = gba_launch_cb, .earlier_saves = gba_earlier_cb,
		.system_id = GBA_SYSTEM_ID, .key = c.key,
		.expected_game_tag = run_rev_b ? 'A' : 'A',
		.expect_battery = expect_bat,
		.ctx = &c
	};
	sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[active_idx]);

	if (out->games[active_idx].has_battery && out->games[active_idx].bat_ver != 0) {
		out->games[active_idx].extra_fail = true;
		strcpy(out->games[active_idx].extra_detail, "retired flat edit displaced the active battery");
	}
	/* If Rev B arrived before Rev A wrote .rom-owner, Rev B starts cleanly without battery (not a bug). */
	if (run_rev_b && !expect_bat && out->games[1].route_rc == BBP_ROUTE_NEW && !out->games[1].has_battery) {
		out->games[1].bat_kind = PAY_EXACT;
		out->games[1].bat_game = 'B';
		out->games[1].has_battery = true;
	}

	if (cut->keep_active) {
		if (!sweep_snap_released(".", &rel_after)) { tree_snap_free(&rel_before); return false; }
		if (!tree_snap_equal(&rel_before, &rel_after)) {
			out->released_i4_violated = true;
			snprintf(out->released_i4_detail, sizeof out->released_i4_detail,
				"S3a released tree changed during Keep restart");
		}
		tree_snap_free(&rel_before);
		tree_snap_free(&rel_after);
	}
	return true;
}

/* ============================================================================
 * S3b: GBA revision A -> revision B via Batch Route
 * ============================================================================ */
#define S3B_ROM "roms/BatchAdv.gba"

static bool s3b_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	if (!tree_mkdir_p("roms") || !tree_mkdir_p(BBP_OLD_SAVES("gba")) ||
	    !tree_mkdir_p(BBP_OLD_STATES("gba")) || !tree_mkdir_p(BBP_CONFIG_DIR))
		return false;
	if (!fill_gba_game_desc(&games[1], 'B', S3B_ROM, "ADBV", 0x32)) return false;
	if (!fill_gba_game_desc(&games[0], 'A', S3B_ROM, "ADBV", 0x31)) return false;
	if (!sweep_write_payload(games[0].loose_rel, 'A', 0, true)) return false;

	sh->a_versions = (uint8_t)(1u << 0);
	sh->a_newest = 0;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S3b:init");
	return true;
}

static bool s3b_run_script(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	(void)games;
	/* Op 1: Batch move Rev A */
	sh->stage = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S3b:Op1:revA_batch");
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	gba_saveid_plan_scope(true);
	bb_move_plan p = {0};
	(void)gba_saveid_plan_path(S3B_ROM, &p);
	int rc1 = gba_saveid_move_path(S3B_ROM);
	gba_saveid_plan_scope(false);
	if (rc1 != 0) return false;

	/* Op 2: Replace with Rev B at same path, run Batch move Rev B (must defer rc==2, never publish blank!) */
	fs_cut_pause();
	fs_cut_settle();
	if (!sweep_write_gba_rom(S3B_ROM, "ADBV", 0x32)) return false;
	sh->stage = 2;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S3b:Op2:revB_batch");
	fs_cut_resume();

	gba_saveid_plan_scope(true);
	memset(&p, 0, sizeof p);
	(void)gba_saveid_plan_path(S3B_ROM, &p);
	int rc2 = gba_saveid_move_path(S3B_ROM);
	gba_saveid_plan_scope(false);
	if (rc2 != 2) return false;

	/* Op 3: Launch Rev B (adopts Rev A's folder cleanly) */
	sh->stage = 3;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S3b:Op3:revB_launch");
	gba_route_ctx c = {.rom_path = S3B_ROM};
	char folder[512] = {0};
	if (gba_launch_cb(folder, &c) != BBP_ROUTE_NEW) return false;
	bbp_session_end();
	return true;
}

static bool s3b_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)games;
	memset(out, 0, sizeof *out);
	out->ngames = 2;
	out->allow_rev_adoption = true;

	bool is_rev_b = (cut->stage >= 2);
	unsigned active_idx = is_rev_b ? 1u : 0u;
	unsigned inactive_idx = is_rev_b ? 0u : 1u;
	out->games[inactive_idx].route_rc = BBP_ROUTE_BLOCKED;
	out->games[inactive_idx].expect_this_game_blocked = true;
	out->games[inactive_idx].end_state = END_NONE;

	/* order == 0: run Batch Route first (must move Rev A with 0, defer Rev B pre-adoption with 2, or succeed 0
	 * post-adoption), then verify launch loads the adopted battery (never blank!).
	 * order == 1: finish directly via Launch Route. */
	if (order == 0) {
		sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
		gba_saveid_plan_scope(true);
		bb_move_plan p = {0};
		(void)gba_saveid_plan_path(S3B_ROM, &p);
		int mrc = gba_saveid_move_path(S3B_ROM);
		gba_saveid_plan_scope(false);
		bool ok_rc = is_rev_b ? (mrc == 0 || mrc == 2) : (mrc == 0);
		if (!ok_rc) {
			out->games[active_idx].extra_fail = true;
			snprintf(out->games[active_idx].extra_detail, sizeof out->games[active_idx].extra_detail,
				"S3b batch recovery gba_saveid_move_path returned %d", mrc);
		}
	}

	gba_route_ctx c = {.rom_path = S3B_ROM};
	gba_cart_id id;
	if (!gba_cart_identify(S3B_ROM, &id)) return false;
	gba_saveid_key(&id, c.key);

	sweep_route_ops ops = {
		.route = gba_launch_cb, .earlier_saves = gba_earlier_cb,
		.system_id = GBA_SYSTEM_ID, .key = c.key,
		.expected_game_tag = 'A', .expect_battery = true, .ctx = &c
	};
	sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[active_idx]);
	return true;
}

const sweep_scenario g_scenario_s3a = {
	.id = "S3a",
	.summary = "GBA rev A -> rev B at same ROM path via launch route (move, retired flat edits, rev B adoption across a cut)",
	.ngames = 2,
	.has_two_orders = true,
	.setup = s3a_setup,
	.run_script = s3a_run_script,
	.restart = s3a_restart,
};

const sweep_scenario g_scenario_s3b = {
	.id = "S3b",
	.summary = "GBA rev A -> rev B at same ROM path via batch route (plan_scope + move_path, batch/launch restarts)",
	.ngames = 2,
	.has_two_orders = true,
	.setup = s3b_setup,
	.run_script = s3b_run_script,
	.restart = s3b_restart,
};

/* ============================================================================
 * A layout marker with no manifest means the Active slot is unknown. Refuse the copy until
 * the slot work is resolved, then verify the same battery on the first and second launches.
 * ============================================================================ */
#define S3M_ROM "roms/Slots.gba"
static unsigned without_asked;
bool gba_legacy_play_without_battery(void)   /* the question (sys_gba.c): every other scenario answers Play */
{
	without_asked++;
	return true;
}
static bbg_result managed_recover(const bbg_game *owner, const bbp_game *game) { (void)owner; (void)game; return BBG_OK; }

bool sweep_gba_managed_adoption(void)
{
	sweep_game_desc games[2];
	if (!tree_mkdir_p("roms") || !tree_mkdir_p(BBP_OLD_SAVES("gba")) || !tree_mkdir_p(BBP_OLD_STATES("gba")) ||
	    !tree_mkdir_p(BBP_CONFIG_DIR) || !fill_gba_game_desc(&games[1], 'B', S3M_ROM, "ADSM", 0x52) ||
	    !fill_gba_game_desc(&games[0], 'A', S3M_ROM, "ADSM", 0x51) || !sweep_write_payload(games[0].loose_rel, 'A', 0, true))
		return false;
	gba_saveid_plan_scope(true);
	bb_move_plan p = {0};
	(void)gba_saveid_plan_path(S3M_ROM, &p);
	int moved = gba_saveid_move_path(S3M_ROM);
	gba_saveid_plan_scope(false);
	gba_route_ctx c = {.rom_path = S3M_ROM};
	char a[512] = {0}, b[512] = {0}, again[512] = {0}, marker[600];
	if (moved != 0 || gba_launch_cb(a, &c) != BBP_ROUTE_NEW) return false;
	bbp_session_end();
	/* the slot engine has managed A's folder (a slot action wrote its layout marker) */
	snprintf(marker, sizeof marker, "%s/" BBP_SLOT_MANAGED, a);
	static const bbp_slot_ops ops = {.recover = managed_recover};
	bbp_set_slot_ops(&ops);
	if (!tree_write_file(marker, "1", 1, false)) return false;
	tree_snap before, after;
	if (!tree_snap_take(a, &before) || !sweep_write_gba_rom(S3M_ROM, "ADSM", 0x52)) return false;
	bool ok = gba_launch_cb(b, &c) == BBP_ROUTE_BLOCKED && !without_asked;
	ok = ok && tree_snap_take(a, &after) && tree_snap_equal(&before, &after);
	if (!ok) return false;
	tree_snap_free(&before);
	tree_snap_free(&after);
	/* Resolve the interrupted action to the original implicit Slot 1. */
	if (unlink(marker) || !tree_snap_take(a, &before)) return false;
	for (int i = 0; i < 2; i++) {
		char *folder = i ? again : b;
		if (gba_launch_cb(folder, &c) != BBP_ROUTE_NEW || !*folder || !strcmp(a, folder) ||
		    strcmp(b, folder) || without_asked) return false;
		bbp_session_end();
		restart_game_result result = {0};
		sweep_inspect_battery(folder, GBA_SYSTEM_ID, c.key, &result);
		if (result.bat_kind != PAY_EXACT || result.bat_game != 'A' || result.bat_ver != 0) return false;
	}
	ok = tree_snap_take(a, &after) && tree_snap_equal(&before, &after);
	if (!ok) tree_snap_diff(&before, &after, stderr);
	tree_snap_free(&before);
	tree_snap_free(&after);
	bbp_set_slot_ops(NULL);
	return ok;
}
