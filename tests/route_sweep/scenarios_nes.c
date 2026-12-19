/* S2: Two NES games with the same 32-bit cartridge key and display title sharing ONE loose released battery.
 * Exercises:
 *  - Op 1: A first move + loose .owner claim (cut after C + B-then-A catches cross-owner loose theft);
 *  - Op 2: B launch while A owns shared key (B must be refused cleanly);
 *  - Op 3: A loose edit v1 + Use older (creates Whole backup of v0, installs v1);
 *  - Op 4: Released battery + .owner cleared, A answers Keep on empty inventory (I4: no .owner written);
 *  - Op 5: A Earlier saves restore (R1 vacant window while B can publish a clean folder on B-then-A). */
#define _GNU_SOURCE
#include "sweep.h"
#include "bb_gen.h"
#include "bb_move.h"
#include "bb_paths.h"
#include "bb_progress_owner.h"
#include "nes_progress.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

#define S2_SYS_FOLDER "Nintendo Entertainment System"
#define S2_CART_KEY "NES-CART-DEADBEEF"
#define S2_TITLE "Twin Cart"

typedef struct {
	bb_content_id cart, leg;
	bb_nes_owner own;
} s2_game;

static void build_s2_game(s2_game *g, unsigned char seed, uint32_t leg_crc, const char *leg_key)
{
	memset(g, 0, sizeof *g);
	g->cart.crc = 0xDEADBEEFu;
	snprintf(g->cart.key, sizeof g->cart.key, "%s", S2_CART_KEY);
	g->leg.crc = leg_crc;
	snprintf(g->leg.key, sizeof g->leg.key, "%s", leg_key);
	memcpy(g->own.magic, BB_NES_OWNER_MAGIC, sizeof g->own.magic);
	for (unsigned i = 0; i < sizeof g->own.digest; i++)
		g->own.digest[i] = (unsigned char)(seed * 37u + i * 5u + 13u);
	g->own.crc = (uint32_t)crc32(0, g->own.digest, sizeof g->own.digest);
}

static int s2_route_cb(char folder[512], void *ctx)
{
	const s2_game *g = ctx;
	return bb_nes_progress_route(folder, &g->cart, &g->leg, NULL, S2_TITLE, &g->own, true);
}

static int s2_earlier_cb(void *ctx)
{
	const s2_game *g = ctx;
	return bb_nes_earlier_saves(&g->cart, &g->leg, &g->own, S2_TITLE);
}

static bool s2_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	s2_game ga, gb;
	build_s2_game(&ga, 31, 0x55550001u, "NES-55550001");
	build_s2_game(&gb, 32, 0x66660002u, "NES-66660002");
	s2_game *gs[2] = {&ga, &gb};
	static const char tags[2] = {'A', 'B'};

	if (!tree_mkdir_p(BBP_OLD_SAVES("nes")) || !tree_mkdir_p(BBP_OLD_STATES("nes"))) return false;
	for (unsigned i = 0; i < 2; i++) {
		char hex[65];
		bbp_owner_hex(gs[i]->own.digest, hex);
		memset(&games[i], 0, sizeof games[i]);
		games[i].tag = tags[i];
		snprintf(games[i].name, sizeof games[i].name, "%s (%c)", S2_TITLE, tags[i]);
		memcpy(games[i].owner_rec, &gs[i]->own, sizeof gs[i]->own);
		games[i].owner_rec_len = sizeof gs[i]->own;
		sweep_fill_owner_hex16(&gs[i]->own, sizeof gs[i]->own, games[i].owner_hex16);
		snprintf(games[i].backup_rel, sizeof games[i].backup_rel, "%s/nes-%s-1",
			BBP_PROGRESS_BACKUPS_DIR, hex);
		snprintf(games[i].loose_rel, sizeof games[i].loose_rel, "%s/%s.sav",
			BBP_OLD_SAVES("nes"), S2_CART_KEY);
		games[i].loose_shared = true;
		games[i].expect_battery = (i == 0); /* B has no independent battery; clean folder has none */
	}

	if (!sweep_write_payload(games[0].loose_rel, 'A', 0, true)) return false;
	sh->a_versions = (uint8_t)(1u << 0);
	sh->a_newest = 0;
	sh->b_versions = 0;
	sh->b_newest = 0;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S2:init");
	return true;
}

static bool s2_run_script(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	s2_game ga, gb;
	build_s2_game(&ga, 31, 0x55550001u, "NES-55550001");
	build_s2_game(&gb, 32, 0x66660002u, "NES-66660002");
	char fa[512] = {0}, fb[512] = {0};

	/* Op 1: A first launch/move (moves shared loose battery, writes .owner) */
	sh->stage = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S2:Op1:A_first_move");
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (bb_nes_progress_route(fa, &ga.cart, &ga.leg, NULL, S2_TITLE, &ga.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();

	/* Op 2: B launches while A owns shared loose key -> starts fresh (empty battery, told once) */
	sh->stage = 2;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S2:Op2:B_fresh_start");
	sweep_reset_card_trace();
	if (bb_nes_progress_route(fb, &gb.cart, &gb.leg, NULL, S2_TITLE, &gb.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();
	if (sweep_notice_count(BBM_NOTICE_OLD_SAVE_TAKEN) != 1u || sweep_slot_has_any_sav(fb)) return false;

	/* Op 3: A loose edit v1 + Use older (creates Whole backup of v0, installs v1) */
	fs_cut_pause();
	fs_cut_settle();
	if (!sweep_write_payload(games[0].loose_rel, 'A', 1, true)) return false;
	sh->stage = 3;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S2:Op3:A_use_older");
	sh->a_versions = (uint8_t)((1u << 0) | (1u << 1));
	sh->a_newest = 1;
	fs_cut_resume();

	sweep_set_cards(BBM_CHOICE_USE_OLDER, 0);
	if (bb_nes_progress_route(fa, &ga.cart, &ga.leg, NULL, S2_TITLE, &ga.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();

	/* Op 4: Clear released loose battery and .owner, then A answers Keep (I4: no .owner written) */
	fs_cut_pause();
	fs_cut_settle();
	char own_path[512];
	snprintf(own_path, sizeof own_path, "%s/%s.owner", BBP_OLD_SAVES("nes"), S2_CART_KEY);
	(void)unlink(games[0].loose_rel);
	(void)unlink(own_path);
	sh->stage = 4;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S2:Op4:A_keep_empty");
	sh->keep_active = true;
	fs_cut_resume();

	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (bb_nes_progress_route(fa, &ga.cart, &ga.leg, NULL, S2_TITLE, &ga.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();

	/* Op 5: A Earlier saves restore (R1 vacant window; B can now publish clean folder on B-then-A!) */
	fs_cut_pause();
	sh->keep_active = false;
	sh->stage = 5;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S2:Op5:A_earlier_saves");
	fs_cut_resume();

	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (bb_nes_earlier_saves(&ga.cart, &ga.leg, &ga.own, S2_TITLE) != 1) return false;

	/* Op 6: B publishes clean folder (released loose file is gone) */
	sh->stage = 6;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S2:Op6:B_clean_launch");
	if (bb_nes_progress_route(fb, &gb.cart, &gb.leg, NULL, S2_TITLE, &gb.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();
	return true;
}

static bool s2_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	memset(out, 0, sizeof *out);
	out->ngames = 2;

	s2_game g[2];
	build_s2_game(&g[0], 31, 0x55550001u, "NES-55550001");
	build_s2_game(&g[1], 32, 0x66660002u, "NES-66660002");

	/* Determine on-disk ownership state BEFORE restart runs. */
	char a_live_pre[512] = {0}, b_live_pre[512] = {0};
	bool a_has_live = sweep_find_live_folder(".", S2_SYS_FOLDER, &games[0], a_live_pre);
	bool b_has_live = sweep_find_live_folder(".", S2_SYS_FOLDER, &games[1], b_live_pre);
	bool a_has_tx = sweep_owner_has_committed_tx(".", S2_SYS_FOLDER, &games[0]);
	bool b_has_tx = sweep_owner_has_committed_tx(".", S2_SYS_FOLDER, &games[1]);
	char own_path[512];
	snprintf(own_path, sizeof own_path, "%s/%s.owner", BBP_OLD_SAVES("nes"), S2_CART_KEY);
	bool has_loose_sav = (access(games[0].loose_rel, F_OK) == 0);
	bool has_owner_file = (access(own_path, F_OK) == 0);
	bool a_committed = a_has_live || a_has_tx || has_owner_file;

	/* Pre-C on B-then-A: shared loose battery is genuinely unclaimed, so B may legitimately claim it first
	 * and A then starts fresh (empty battery, told once). Once A has committed (-next, live, or .owner),
	 * A owns the shared battery and B starts fresh (empty battery, told once on its first fresh publish). */
	bool unclaimed_b_first = (!a_committed && has_loose_sav && order == 1);
	if (unclaimed_b_first) {
		out->skip_i1_for_game[0] = true;
		out->skip_i2_unclaimed_shared = true;
		out->games[1].allow_unclaimed_payload = true;
		out->games[0].expect_fresh_empty = true;
		out->games[0].expect_old_save_taken_notice = (!a_has_live && !a_has_tx);
	} else {
		out->games[1].expect_fresh_empty = true;
		out->games[1].expect_old_save_taken_notice = (has_loose_sav && !b_has_live && !b_has_tx);
	}

	tree_snap rel_before = {0}, rel_after = {0};
	if (cut->keep_active) {
		out->released_i4_checked = true;
		if (!sweep_snap_released(".", &rel_before)) return false;
	}

	unsigned first = order ? 1u : 0u;
	unsigned second = order ? 0u : 1u;

	const char *sec_live_pre = (second == 0) ? a_live_pre : b_live_pre;
	bool had_sec_live = (second == 0) ? a_has_live : b_has_live;
	tree_snap s_live_pre = {0}, s_whole_pre = {0};
	if (had_sec_live)
		sweep_snap_game_dirs(sec_live_pre, games[second].backup_rel, &s_live_pre, &s_whole_pre);

	sweep_route_ops ops_first = {
		.route = s2_route_cb, .earlier_saves = s2_earlier_cb,
		.system_id = "nes", .key = g[first].cart.key,
		.expected_game_tag = games[first].tag,
		.expect_battery = (first == 0) || unclaimed_b_first,
		.allow_unclaimed_payload = out->games[first].allow_unclaimed_payload,
		.ctx = &g[first]
	};
	sweep_launch_and_verify(&ops_first, BBM_CHOICE_KEEP_CURRENT, &out->games[first]);

	if (had_sec_live) {
		tree_snap s_live_post = {0}, s_whole_post = {0};
		sweep_snap_game_dirs(sec_live_pre, games[second].backup_rel, &s_live_post, &s_whole_post);
		if (!tree_snap_equal(&s_live_pre, &s_live_post) || !tree_snap_equal(&s_whole_pre, &s_whole_post)) {
			out->games[first].other_touched_i5 = true;
			snprintf(out->games[first].i5_detail, sizeof out->games[first].i5_detail,
				"launching %c mutated %c's settled live/Whole (%.180s)",
				games[first].tag, games[second].tag, sec_live_pre);
		}
		tree_snap_free(&s_live_post);
		tree_snap_free(&s_whole_post);
		tree_snap_free(&s_live_pre);
		tree_snap_free(&s_whole_pre);
	}

	tree_snap f_live_pre = {0}, f_whole_pre = {0};
	char first_live_copy[512] = {0};
	bool had_first_live = (out->games[first].route_rc == BBP_ROUTE_NEW && out->games[first].live_folder[0]);
	if (had_first_live) {
		snprintf(first_live_copy, sizeof first_live_copy, "%s", out->games[first].live_folder);
		sweep_snap_game_dirs(first_live_copy, games[first].backup_rel, &f_live_pre, &f_whole_pre);
	}

	sweep_route_ops ops_second = {
		.route = s2_route_cb, .earlier_saves = s2_earlier_cb,
		.system_id = "nes", .key = g[second].cart.key,
		.expected_game_tag = games[second].tag,
		.expect_battery = (second == 0 && !unclaimed_b_first),
		.allow_unclaimed_payload = out->games[second].allow_unclaimed_payload,
		.ctx = &g[second]
	};
	sweep_launch_and_verify(&ops_second, BBM_CHOICE_KEEP_CURRENT, &out->games[second]);

	if (had_first_live) {
		tree_snap f_live_post = {0}, f_whole_post = {0};
		sweep_snap_game_dirs(first_live_copy, games[first].backup_rel, &f_live_post, &f_whole_post);
		if (!tree_snap_equal(&f_live_pre, &f_live_post) || !tree_snap_equal(&f_whole_pre, &f_whole_post)) {
			out->games[second].other_touched_i5 = true;
			snprintf(out->games[second].i5_detail, sizeof out->games[second].i5_detail,
				"launching %c mutated %c's settled live/Whole (%.180s)",
				games[second].tag, games[first].tag, first_live_copy);
		}
		tree_snap_free(&f_live_post);
		tree_snap_free(&f_whole_post);
		tree_snap_free(&f_live_pre);
		tree_snap_free(&f_whole_pre);
	}

	if (cut->keep_active) {
		if (!sweep_snap_released(".", &rel_after)) { tree_snap_free(&rel_before); return false; }
		if (!tree_snap_equal(&rel_before, &rel_after)) {
			out->released_i4_violated = true;
			snprintf(out->released_i4_detail, sizeof out->released_i4_detail,
				"S2 released tree changed during Keep restart");
		}
		tree_snap_free(&rel_before);
		tree_snap_free(&rel_after);
	}
	return true;
}

const sweep_scenario g_scenario_s2 = {
	.id = "S2",
	.summary = "Two NES games sharing one 32-bit key + loose battery (move, B refused, Use older, Keep empty, Earlier saves)",
	.ngames = 2,
	.has_two_orders = true,
	.setup = s2_setup,
	.run_script = s2_run_script,
	.restart = s2_restart,
};
