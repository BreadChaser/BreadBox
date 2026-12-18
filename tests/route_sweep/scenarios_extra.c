/* S6 (occupied recorded live name re-home) and S7 (game-named save + hand-dropped .sav + manifest check). */
#define _GNU_SOURCE
#include "sweep.h"
#include "bb_gen.h"
#include "bb_move.h"
#include "bb_paths.h"
#include "bb_progress_owner.h"
#include "nes_progress.h"
#include "save_name.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#define EX_SYS_FOLDER "Nintendo Entertainment System"
#define S6A_TITLE     "Rehome Game"
#define S6B_TITLE     "NoBackup Rehome"
#define S7_TITLE      "Wario Land 3"
#define S7_EXTRA_NAME "Dropped In.sav"
#define S7_EXTRA_DATA "HAND_DROPPED_SAVE"

typedef struct {
	bb_content_id cart, leg;
	bb_nes_owner own;
	const char *title;
} ex_nes_ctx;

static void init_ex_nes(ex_nes_ctx *c, unsigned char seed, uint32_t crc, const char *ckey,
	const char *lkey, const char *title)
{
	memset(c, 0, sizeof *c);
	c->cart.crc = crc;
	snprintf(c->cart.key, sizeof c->cart.key, "%s", ckey);
	c->leg.crc = crc ^ 0x2020202u;
	snprintf(c->leg.key, sizeof c->leg.key, "%s", lkey);
	memcpy(c->own.magic, BB_NES_OWNER_MAGIC, sizeof c->own.magic);
	for (unsigned i = 0; i < sizeof c->own.digest; i++)
		c->own.digest[i] = (unsigned char)(seed * 31u + i * 13u + 5u);
	c->own.crc = (uint32_t)crc32(0, c->own.digest, sizeof c->own.digest);
	c->title = title;
}

static void init_ex_desc(sweep_game_desc *gd, const ex_nes_ctx *c, char tag)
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
}

static int ex_nes_route_cb(char folder[512], void *ctx)
{
	const ex_nes_ctx *c = ctx;
	return bb_nes_progress_route(folder, &c->cart, &c->leg, NULL, c->title, &c->own, true);
}

static int ex_nes_earlier_cb(void *ctx)
{
	const ex_nes_ctx *c = ctx;
	return bb_nes_earlier_saves(&c->cart, &c->leg, &c->own, c->title);
}

static void unlink_nes_loose(const char *cart_key)
{
	char p[512];
	snprintf(p, sizeof p, "%s/%s.sav", BBP_OLD_SAVES("nes"), cart_key);
	(void)unlink(p);
	snprintf(p, sizeof p, "%s/%s.owner", BBP_OLD_SAVES("nes"), cart_key);
	(void)unlink(p);
}

/* ============================================================================
 * S6a: Recorded live name occupied by foreign game B, with TWO verified Whole backups
 * ============================================================================ */
static bool s6a_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	if (!tree_mkdir_p(BBP_OLD_SAVES("nes")) || !tree_mkdir_p(BBP_OLD_STATES("nes"))) return false;
	ex_nes_ctx ca, cb;
	init_ex_nes(&ca, 61, 0x60606060u, "NES-CART-60606060", "NES-60600001", S6A_TITLE);
	init_ex_nes(&cb, 62, 0x60606060u, "NES-CART-60606060", "NES-60600002", S6A_TITLE);
	init_ex_desc(&games[0], &ca, 'A');
	init_ex_desc(&games[1], &cb, 'B');

	char fa[512] = {0}, fb[512] = {0};
	sweep_install_hooks();
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (!sweep_write_payload(games[0].loose_rel, 'A', 0, true)) return false;
	if (bb_nes_progress_route(fa, &ca.cart, &ca.leg, NULL, ca.title, &ca.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();

	/* Two Use older swaps -> Whole contains verified v0 and v1 recording live path fa. */
	sweep_set_cards(BBM_CHOICE_USE_OLDER, 0);
	for (uint8_t v = 1; v <= 2; v++) {
		if (!sweep_write_payload(games[0].loose_rel, 'A', v, true)) return false;
		if (bb_nes_progress_route(fa, &ca.cart, &ca.leg, NULL, ca.title, &ca.own, true) != BBP_ROUTE_NEW)
			return false;
		bbp_session_end();
	}
	unlink_nes_loose(ca.cart.key);

	/* Game B publishes fresh fb ("(2) Rehome Game [...]"), plays/saves its own battery v0 there,
	 * then occupies A's exact recorded live name fa. */
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (bb_nes_progress_route(fb, &cb.cart, &cb.leg, NULL, cb.title, &cb.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();
	char bbat[640];
	if (bbt_save_path(bbat, sizeof bbat, fb) <= 0 || !sweep_write_payload(bbat, 'B', 0, false)) return false;

	if (!tree_rm_under("sdmc:", fa) || rename(fb, fa) != 0) return false;

	sh->a_versions = (uint8_t)((1u << 0) | (1u << 1));
	sh->a_newest = 1;
	sh->b_versions = (uint8_t)(1u << 0);
	sh->b_newest = 0;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S6a:init");
	return true;
}

static bool s6a_run_script(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	(void)games;
	ex_nes_ctx ca, cb;
	init_ex_nes(&ca, 61, 0x60606060u, "NES-CART-60606060", "NES-60600001", S6A_TITLE);
	init_ex_nes(&cb, 62, 0x60606060u, "NES-CART-60606060", "NES-60600002", S6A_TITLE);
	char fa_orig[512], fa_new[512] = {0}, fa_again[512] = {0}, fb[512] = {0};
	snprintf(fa_orig, sizeof fa_orig, "%s/%s/%s [%s]", BB_PROGRESS_ROOT, EX_SYS_FOLDER, S6A_TITLE, ca.cart.key);

	sh->stage = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S6a:Op1:A_rehome");
	sweep_reset_card_trace();
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (bb_nes_progress_route(fa_new, &ca.cart, &ca.leg, NULL, ca.title, &ca.own, true) != BBP_ROUTE_NEW)
		return false;
	bbp_session_end();
	if (strcmp(fa_new, fa_orig) == 0 || sweep_pick_reason() != BBM_PICK_HOLD_NAME_USED) return false;

	sh->stage = 2;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S6a:Op2:A_relaunch");
	if (bb_nes_progress_route(fa_again, &ca.cart, &ca.leg, NULL, ca.title, &ca.own, true) != BBP_ROUTE_NEW)
		return false;
	bbp_session_end();
	if (strcmp(fa_again, fa_new) != 0) return false;

	sh->stage = 3;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S6a:Op3:B_launch");
	if (bb_nes_progress_route(fb, &cb.cart, &cb.leg, NULL, cb.title, &cb.own, true) != BBP_ROUTE_NEW)
		return false;
	bbp_session_end();
	return strcmp(fb, fa_orig) == 0;
}

static bool s6a_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)cut;
	memset(out, 0, sizeof *out);
	out->ngames = 2;
	ex_nes_ctx c[2];
	init_ex_nes(&c[0], 61, 0x60606060u, "NES-CART-60606060", "NES-60600001", S6A_TITLE);
	init_ex_nes(&c[1], 62, 0x60606060u, "NES-CART-60606060", "NES-60600002", S6A_TITLE);

	char fa_orig[512], a_live_pre[512] = {0};
	snprintf(fa_orig, sizeof fa_orig, "%s/%s/%s [%s]", BB_PROGRESS_ROOT, EX_SYS_FOLDER, S6A_TITLE, c[0].cart.key);
	bool a_has_live = sweep_find_live_folder(".", EX_SYS_FOLDER, &games[0], a_live_pre);
	bool a_has_tx = sweep_owner_has_committed_tx(".", EX_SYS_FOLDER, &games[0]);
	if (!a_has_live && !a_has_tx) out->games[0].expect_name_used_hold = true;

	unsigned first = order ? 1u : 0u;
	unsigned second = order ? 0u : 1u;
	tree_snap b_pre_live = {0}, b_pre_whole = {0}, a_pre_live = {0}, a_pre_whole = {0};
	sweep_snap_game_dirs(fa_orig, games[1].backup_rel, &b_pre_live, &b_pre_whole);
	if (a_has_live) sweep_snap_game_dirs(a_live_pre, games[0].backup_rel, &a_pre_live, &a_pre_whole);

	for (int step = 0; step < 2; step++) {
		unsigned idx = step == 0 ? first : second;
		unsigned other = 1u - idx;
		tree_snap o_live = {0}, o_whole = {0};
		char o_dir[512] = {0};
		bool snap_other = false;
		if (other == 1) {
			snprintf(o_dir, sizeof o_dir, "%s", fa_orig);
			snap_other = sweep_snap_game_dirs(o_dir, games[1].backup_rel, &o_live, &o_whole);
		} else if (out->games[0].live_folder[0]) {
			snprintf(o_dir, sizeof o_dir, "%s", out->games[0].live_folder);
			snap_other = sweep_snap_game_dirs(o_dir, games[0].backup_rel, &o_live, &o_whole);
		} else if (a_has_live) {
			snprintf(o_dir, sizeof o_dir, "%s", a_live_pre);
			snap_other = sweep_snap_game_dirs(o_dir, games[0].backup_rel, &o_live, &o_whole);
		}

		sweep_route_ops ops = {
			.route = ex_nes_route_cb, .earlier_saves = ex_nes_earlier_cb,
			.system_id = "nes", .key = c[idx].cart.key,
			.expected_game_tag = games[idx].tag, .expect_battery = true, .ctx = &c[idx]
		};
		sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[idx]);

		if (snap_other) {
			tree_snap o_live2 = {0}, o_whole2 = {0};
			sweep_snap_game_dirs(o_dir, games[other].backup_rel, &o_live2, &o_whole2);
			if (!tree_snap_equal(&o_live, &o_live2) || !tree_snap_equal(&o_whole, &o_whole2)) {
				out->games[idx].other_touched_i5 = true;
				snprintf(out->games[idx].i5_detail, sizeof out->games[idx].i5_detail,
					"launching %c mutated %c's settled folder/Whole (%.180s)",
					games[idx].tag, games[other].tag, o_dir);
			}
			tree_snap_free(&o_live2);
			tree_snap_free(&o_whole2);
			tree_snap_free(&o_live);
			tree_snap_free(&o_whole);
		}
	}

	if (out->games[0].route_rc == BBP_ROUTE_NEW && strcmp(out->games[0].live_folder, fa_orig) == 0) {
		out->games[0].extra_fail = true;
		snprintf(out->games[0].extra_detail, sizeof out->games[0].extra_detail,
			"game A re-homed onto occupied name %.200s instead of fresh numbered name", fa_orig);
	}
	if (out->games[1].route_rc == BBP_ROUTE_NEW && strcmp(out->games[1].live_folder, fa_orig) != 0) {
		out->games[1].extra_fail = true;
		snprintf(out->games[1].extra_detail, sizeof out->games[1].extra_detail,
			"game B moved away from %.200s to %.200s", fa_orig, out->games[1].live_folder);
	}
	tree_snap_free(&b_pre_live);
	tree_snap_free(&b_pre_whole);
	tree_snap_free(&a_pre_live);
	tree_snap_free(&a_pre_whole);
	return true;
}

/* ============================================================================
 * S6b: Recorded live name occupied by foreign game B, with NO verified backup -> HOLD
 * ============================================================================ */
static bool read_manifest_tx(const char *gen_path, char tx_out[17])
{
	unsigned char *buf = NULL;
	size_t len = 0;
	if (!tree_read_file(gen_path, &buf, &len)) return false;
	bool found = false;
	const char *p = (const char *)buf, *end = p + len;
	while (p < end) {
		const char *nl = memchr(p, '\n', (size_t)(end - p));
		size_t ll = nl ? (size_t)(nl - p) : (size_t)(end - p);
		if (ll == 18 && p[0] == 'T' && p[1] == ' ') {
			memcpy(tx_out, p + 2, 16);
			tx_out[16] = 0;
			found = true;
			break;
		}
		p = nl ? nl + 1 : end;
	}
	free(buf);
	return found;
}

static bool s6b_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	if (!tree_mkdir_p(BBP_OLD_SAVES("nes")) || !tree_mkdir_p(BBP_OLD_STATES("nes"))) return false;
	ex_nes_ctx ca, cb;
	init_ex_nes(&ca, 63, 0x60606062u, "NES-CART-60606062", "NES-60600003", S6B_TITLE);
	init_ex_nes(&cb, 64, 0x60606062u, "NES-CART-60606062", "NES-60600004", S6B_TITLE);
	init_ex_desc(&games[0], &ca, 'A');
	init_ex_desc(&games[1], &cb, 'B');

	char fa[512] = {0}, fb[512] = {0};
	sweep_install_hooks();
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (!sweep_write_payload(games[0].loose_rel, 'A', 0, true)) return false;
	if (bb_nes_progress_route(fa, &ca.cart, &ca.leg, NULL, ca.title, &ca.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();
	unlink_nes_loose(ca.cart.key);

	/* Turn A's settled first-move folder into a real committed -next (pred=none, live=fa, NO Whole backup). */
	char gen_p[600], uns_p[600], next_dir[640], tx[17] = {0};
	snprintf(gen_p, sizeof gen_p, "%s/.gen", fa);
	snprintf(uns_p, sizeof uns_p, "%s/.gen.unsettled", fa);
	if (!read_manifest_tx(gen_p, tx)) return false;
	snprintf(next_dir, sizeof next_dir, "%s/%s/.gen-%s-%s-next",
		BB_PROGRESS_ROOT, EX_SYS_FOLDER, games[0].owner_hex16, tx);
	if (rename(gen_p, uns_p) != 0 || rename(fa, next_dir) != 0) return false;

	/* Game B publishes fresh fb, saves its own battery v0 there, then occupies A's recorded live name fa. */
	if (bb_nes_progress_route(fb, &cb.cart, &cb.leg, NULL, cb.title, &cb.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();
	char bbat[640];
	if (bbt_save_path(bbat, sizeof bbat, fb) <= 0 || !sweep_write_payload(bbat, 'B', 0, false)) return false;
	if (rename(fb, fa) != 0) return false;

	sh->a_versions = (uint8_t)(1u << 0);
	sh->a_newest = 0;
	sh->b_versions = (uint8_t)(1u << 0);
	sh->b_newest = 0;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S6b:init");
	return true;
}

static bool s6b_run_script(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	(void)games;
	ex_nes_ctx ca, cb;
	init_ex_nes(&ca, 63, 0x60606062u, "NES-CART-60606062", "NES-60600003", S6B_TITLE);
	init_ex_nes(&cb, 64, 0x60606062u, "NES-CART-60606062", "NES-60600004", S6B_TITLE);
	char fa_orig[512], fa[512] = {0}, fb[512] = {0};
	snprintf(fa_orig, sizeof fa_orig, "%s/%s/%s [%s]", BB_PROGRESS_ROOT, EX_SYS_FOLDER, S6B_TITLE, ca.cart.key);

	sh->stage = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S6b:Op1:A_held_no_backup");
	sweep_reset_card_trace();
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (bb_nes_progress_route(fa, &ca.cart, &ca.leg, NULL, ca.title, &ca.own, true) != BBP_ROUTE_BLOCKED)
		return false;
	bbp_session_end();
	bool hold = false;
	int offered = -1;
	if (!sweep_pick_was_called(&hold, &offered) || offered != 0 || sweep_pick_reason() != BBM_PICK_HOLD_NAME_USED)
		return false;

	sh->stage = 2;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S6b:Op2:B_launch");
	if (bb_nes_progress_route(fb, &cb.cart, &cb.leg, NULL, cb.title, &cb.own, true) != BBP_ROUTE_NEW)
		return false;
	bbp_session_end();
	return strcmp(fb, fa_orig) == 0;
}

static bool s6b_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)cut;
	memset(out, 0, sizeof *out);
	out->ngames = 2;
	ex_nes_ctx c[2];
	init_ex_nes(&c[0], 63, 0x60606062u, "NES-CART-60606062", "NES-60600003", S6B_TITLE);
	init_ex_nes(&c[1], 64, 0x60606062u, "NES-CART-60606062", "NES-60600004", S6B_TITLE);

	char fa_orig[512];
	snprintf(fa_orig, sizeof fa_orig, "%s/%s/%s [%s]", BB_PROGRESS_ROOT, EX_SYS_FOLDER, S6B_TITLE, c[0].cart.key);
	out->games[0].expect_this_game_blocked = true;
	out->games[0].expect_name_used_hold = true;

	unsigned first = order ? 1u : 0u;
	unsigned second = order ? 0u : 1u;
	for (int step = 0; step < 2; step++) {
		unsigned idx = step == 0 ? first : second;
		tree_snap b_live = {0}, b_whole = {0};
		if (idx == 0) sweep_snap_game_dirs(fa_orig, games[1].backup_rel, &b_live, &b_whole);
		sweep_route_ops ops = {
			.route = ex_nes_route_cb, .earlier_saves = ex_nes_earlier_cb,
			.system_id = "nes", .key = c[idx].cart.key,
			.expected_game_tag = games[idx].tag, .expect_battery = true, .ctx = &c[idx]
		};
		sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[idx]);
		if (idx == 0) {
			tree_snap b_live2 = {0}, b_whole2 = {0};
			sweep_snap_game_dirs(fa_orig, games[1].backup_rel, &b_live2, &b_whole2);
			if (!tree_snap_equal(&b_live, &b_live2) || !tree_snap_equal(&b_whole, &b_whole2)) {
				out->games[0].other_touched_i5 = true;
				snprintf(out->games[0].i5_detail, sizeof out->games[0].i5_detail,
					"held A (no backup) mutated foreign B folder at %.180s", fa_orig);
			}
			tree_snap_free(&b_live2);
			tree_snap_free(&b_whole2);
			tree_snap_free(&b_live);
			tree_snap_free(&b_whole);
		}
	}
	return true;
}

/* ============================================================================
 * S7: Game-named save + hand-dropped second .sav + manifest-tree consistency
 * ============================================================================ */
static bool check_manifest_matches_tree(const char *folder, const char *want_name, char err[256])
{
	char gen_p[600];
	snprintf(gen_p, sizeof gen_p, "%s/.gen", folder);
	unsigned char *buf = NULL;
	size_t len = 0;
	if (!tree_read_file(gen_p, &buf, &len)) {
		snprintf(err, 256, "settled folder %.180s missing .gen manifest", folder);
		return false;
	}
	bool saw_name = false, ok = true;
	const char *p = (const char *)buf, *end = p + len;
	while (p < end) {
		const char *nl = memchr(p, '\n', (size_t)(end - p));
		size_t ll = nl ? (size_t)(nl - p) : (size_t)(end - p);
		if (ll >= 2 && p[0] == 'N' && p[1] == ' ') {
			saw_name = true;
			if (ll - 2 != strlen(want_name) || memcmp(p + 2, want_name, ll - 2) != 0) {
				snprintf(err, 256, ".gen N name '%.*s' != expected '%s'", (int)(ll - 2), p + 2, want_name);
				ok = false;
				break;
			}
		} else if (ll >= 2 && p[0] == 'F' && p[1] == ' ') {
			/* Format: "F <size> <crc> <fnv> <rel>" */
			const char *q = p + 2;
			int sp = 0;
			while (q < p + ll && sp < 3) { if (*q == ' ') sp++; q++; }
			if (sp == 3 && q < p + ll) {
				char full[768];
				snprintf(full, sizeof full, "%s/%.*s", folder, (int)((p + ll) - q), q);
				struct stat st;
				if (lstat(full, &st) != 0 || !S_ISREG(st.st_mode)) {
					snprintf(err, 256, ".gen names missing file: %.200s", full);
					ok = false;
					break;
				}
			}
		}
		p = nl ? nl + 1 : end;
	}
	free(buf);
	if (ok && !saw_name) {
		snprintf(err, 256, ".gen in %.180s missing N <save_name> record", folder);
		return false;
	}
	char rec_name[BBG_SAVE_NAME] = {0}, sav_p[640] = {0};
	if (ok && (!bbg_folder_save_name(folder, rec_name) || strcmp(rec_name, want_name) != 0)) {
		snprintf(err, 256, "bbg_folder_save_name='%.64s' != '%s'", rec_name, want_name);
		return false;
	}
	if (ok && (bbt_save_path(sav_p, sizeof sav_p, folder) <= 0 || access(sav_p, F_OK) != 0)) {
		snprintf(err, 256, "recorded game-named save missing: %.200s", sav_p);
		return false;
	}
	return ok;
}

static bool s7_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	if (!tree_mkdir_p(BBP_OLD_SAVES("nes")) || !tree_mkdir_p(BBP_OLD_STATES("nes"))) return false;
	ex_nes_ctx ca;
	init_ex_nes(&ca, 71, 0x70707070u, "NES-CART-70707070", "NES-70700001", S7_TITLE);
	init_ex_desc(&games[0], &ca, 'A');
	if (!sweep_write_payload(games[0].loose_rel, 'A', 0, true)) return false;
	sh->a_versions = (uint8_t)(1u << 0);
	sh->a_newest = 0;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S7:init");
	return true;
}

static bool s7_run_script(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	ex_nes_ctx ca;
	init_ex_nes(&ca, 71, 0x70707070u, "NES-CART-70707070", "NES-70700001", S7_TITLE);
	char fa[512] = {0}, extra[640];

	/* Op 1: First publication -> manifest records "Wario Land 3" and installs game-named .sav. */
	sh->stage = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S7:Op1:first_publish");
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (bb_nes_progress_route(fa, &ca.cart, &ca.leg, NULL, ca.title, &ca.own, true) != BBP_ROUTE_NEW)
		return false;
	bbp_session_end();

	/* Drop a second .sav into Slot 1 by hand between Op 1 and Op 2. */
	fs_cut_pause();
	fs_cut_settle();
	snprintf(extra, sizeof extra, "%s/Slot 1/%s", fa, S7_EXTRA_NAME);
	if (!tree_write_file(extra, S7_EXTRA_DATA, strlen(S7_EXTRA_DATA), false)) return false;
	sh->stage = 2;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S7:Op2:relaunch_extra_sav");
	fs_cut_resume();

	/* Op 2: Relaunch with hand-dropped extra .sav -> told once, ignored, untouched. */
	sweep_reset_card_trace();
	if (bb_nes_progress_route(fa, &ca.cart, &ca.leg, NULL, ca.title, &ca.own, true) != BBP_ROUTE_NEW)
		return false;
	bbp_session_end();
	if (bb_nes_progress_route(fa, &ca.cart, &ca.leg, NULL, ca.title, &ca.own, true) != BBP_ROUTE_NEW)
		return false;
	bbp_session_end();
	if (sweep_notice_count(BBM_NOTICE_OTHER_SAVE) != 1u) return false;

	/* Op 3: Edit loose save to v1 + Use older -> swap preserves recorded game save name. */
	fs_cut_pause();
	fs_cut_settle();
	if (!sweep_write_payload(games[0].loose_rel, 'A', 1, true)) return false;
	sh->a_versions = (uint8_t)((1u << 0) | (1u << 1));
	sh->a_newest = 1;
	sh->stage = 3;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S7:Op3:use_older_named");
	fs_cut_resume();

	sweep_set_cards(BBM_CHOICE_USE_OLDER, 0);
	/* Do not abort script if Use older fails (names_match rejects outgoing Whole with extra .sav): let cut=0 and every cut run restart+invariants. */
	(void)bb_nes_progress_route(fa, &ca.cart, &ca.leg, NULL, ca.title, &ca.own, true);
	bbp_session_end();
	return true;
}

static bool s7_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)cut; (void)order;
	memset(out, 0, sizeof *out);
	out->ngames = 1;
	ex_nes_ctx ca;
	init_ex_nes(&ca, 71, 0x70707070u, "NES-CART-70707070", "NES-70700001", S7_TITLE);

	/* At-cut check: if a settled .gen already sits in A's live folder, it must not name any missing file. */
	char live_pre[512] = {0}, gen_pre[600], extra_pre[640];
	bool has_extra_pre = false;
	bool has_tx_pre = sweep_owner_has_committed_tx(".", EX_SYS_FOLDER, &games[0]);
	if (sweep_find_live_folder(".", EX_SYS_FOLDER, &games[0], live_pre)) {
		snprintf(gen_pre, sizeof gen_pre, "%s/.gen", live_pre);
		if (access(gen_pre, F_OK) == 0) {
			if (!check_manifest_matches_tree(live_pre, S7_TITLE, out->games[0].extra_detail))
				out->games[0].extra_fail = true;
		}
		snprintf(extra_pre, sizeof extra_pre, "%s/Slot 1/%s", live_pre, S7_EXTRA_NAME);
		has_extra_pre = (access(extra_pre, F_OK) == 0);
	}
	bool expect_extra_live = (has_extra_pre && !has_tx_pre);
	if (expect_extra_live) out->games[0].expect_other_save_notice = true;

	sweep_route_ops ops = {
		.route = ex_nes_route_cb, .earlier_saves = ex_nes_earlier_cb,
		.system_id = "nes", .key = ca.cart.key,
		.expected_game_tag = 'A', .expect_battery = true, .ctx = &ca
	};
	sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[0]);

	if (!out->games[0].extra_fail && out->games[0].route_rc == BBP_ROUTE_NEW) {
		if (!check_manifest_matches_tree(out->games[0].live_folder, S7_TITLE, out->games[0].extra_detail))
			out->games[0].extra_fail = true;
	}
	if (!out->games[0].extra_fail && expect_extra_live && out->games[0].route_rc == BBP_ROUTE_NEW) {
		char extra_post[640];
		unsigned char *ebuf = NULL;
		size_t elen = 0;
		snprintf(extra_post, sizeof extra_post, "%s/Slot 1/%s", out->games[0].live_folder, S7_EXTRA_NAME);
		if (!tree_read_file(extra_post, &ebuf, &elen) || elen != strlen(S7_EXTRA_DATA) ||
		    memcmp(ebuf, S7_EXTRA_DATA, elen) != 0) {
			out->games[0].extra_fail = true;
			snprintf(out->games[0].extra_detail, sizeof out->games[0].extra_detail,
				"hand-dropped extra .sav was modified or deleted: %.180s", extra_post);
		}
		free(ebuf);
	}
	return true;
}

const sweep_scenario g_scenario_s6a = {
	.id = "S6a",
	.summary = "Occupied recorded live name with 2 Whole backups (re-home to fresh numbered name, foreign untouched)",
	.ngames = 2, .has_two_orders = true,
	.setup = s6a_setup, .run_script = s6a_run_script, .restart = s6a_restart,
};
const sweep_scenario g_scenario_s6b = {
	.id = "S6b",
	.summary = "Occupied recorded live name with no Whole backup (hold with BBM_PICK_HOLD_NAME_USED, foreign untouched)",
	.ngames = 2, .has_two_orders = true,
	.setup = s6b_setup, .run_script = s6b_run_script, .restart = s6b_restart,
};
const sweep_scenario g_scenario_s7 = {
	.id = "S7",
	.summary = "Game-named save: hand-dropped extra .sav ignored & reported once, first-pub manifest matches tree",
	.ngames = 1, .has_two_orders = false,
	.setup = s7_setup, .run_script = s7_run_script, .restart = s7_restart,
};
