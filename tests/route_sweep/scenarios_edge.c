/* S8 (titles "Battery" and "Super Battery": save + RTC naming via bbp_rtc_path)
 * S9 (quit while deferred save writer is busy -> writer finishes -> Earlier saves from settings). */
#define _GNU_SOURCE
#include "sweep.h"
#include "bb_gen.h"
#include "bb_move.h"
#include "bb_paths.h"
#include "bb_progress_owner.h"
#include "gba_cart.h"
#include "gba_saveid.h"
#include "nes_progress.h"
#include "question_text.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

/* Controllable override for the weak bb_save_background_idle() hook used by bbp_session_end().
 * Defaults to idle (true) so all other scenarios behave normally; S9 toggles it to simulate a live deferred writer. */
static bool g_deferred_writer_busy;
bool bb_save_background_idle(void)
{
	return !g_deferred_writer_busy;
}

/* ============================================================================
 * S8: GBA games titled "Battery" and "Super Battery" with loose save + RTC
 * ============================================================================ */
#define S8_ROM_A "roms/Battery.gba"
#define S8_ROM_B "roms/Super Battery.gba"
#define S8_RTC_A "BBRSWP_RTC_GAME_A_BATTERY_0001"
#define S8_RTC_B "BBRSWP_RTC_GAME_B_SUPERBAT_002"

typedef struct { const char *rom_path; char key[GBA_ID_LEN]; } s8_ctx;

static int s8_launch_cb(char folder[512], void *ctx)
{
	s8_ctx *c = ctx;
	folder[0] = 0;
	gba_saveid_route_scope(folder, 512);
	bool ok = gba_saveid_open(c->rom_path, c->key);
	gba_saveid_close();
	gba_saveid_route_scope(NULL, 0);
	if (!ok) return BBP_ROUTE_BLOCKED;
	return folder[0] ? BBP_ROUTE_NEW : BBP_ROUTE_LEGACY;
}

static int s8_earlier_cb(void *ctx)
{
	const s8_ctx *c = ctx;
	return gba_saveid_earlier_saves(c->rom_path);
}

static bool s8_init_game(sweep_game_desc *gd, const char *rom_path, const char code4[4],
	unsigned char rev, char tag, const char *title, const char *rtc_bytes)
{
	gba_cart_id id;
	if (!sweep_write_gba_rom(rom_path, code4, rev) || !gba_cart_identify(rom_path, &id)) return false;
	char key[GBA_ID_LEN], hex[65], rtc_loose[512];
	gba_saveid_key(&id, key);
	bbp_owner_hex(id.digest, hex);
	memset(gd, 0, sizeof *gd);
	gd->tag = tag;
	snprintf(gd->name, sizeof gd->name, "%s", title);
	memcpy(gd->owner_rec, id.digest, 32);
	uint32_t crc = (uint32_t)crc32(0, id.digest, 32);
	memcpy(gd->owner_rec + 32, &crc, 4);
	gd->owner_rec_len = 36;
	sweep_fill_owner_hex16(gd->owner_rec, 36, gd->owner_hex16);
	snprintf(gd->backup_rel, sizeof gd->backup_rel, "%s/gba-%s-1", BBP_PROGRESS_BACKUPS_DIR, hex);
	bbp_game g = {.system = GBA_SYSTEM_ID, .key = key};
	if (bbp_path(gd->loose_rel, sizeof gd->loose_rel, BBP_BATTERY, &g, 0, NULL) <= 0) return false;
	if (bbp_path(rtc_loose, sizeof rtc_loose, BBP_RTC, &g, 0, NULL) <= 0) return false;
	gd->expect_battery = true;
	if (!sweep_write_payload(gd->loose_rel, tag, 0, true)) return false;
	if (!tree_write_file(rtc_loose, rtc_bytes, strlen(rtc_bytes), true)) return false;
	return true;
}

static bool s8_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	if (!tree_mkdir_p("roms") || !tree_mkdir_p(BBP_OLD_SAVES("gba")) ||
	    !tree_mkdir_p(BBP_OLD_STATES("gba")) || !tree_mkdir_p(BBP_CONFIG_DIR))
		return false;
	if (!s8_init_game(&games[0], S8_ROM_A, "BATA", 0x11, 'A', "Battery", S8_RTC_A)) return false;
	if (!s8_init_game(&games[1], S8_ROM_B, "SBAT", 0x22, 'B', "Super Battery", S8_RTC_B)) return false;
	sh->a_versions = (uint8_t)(1u << 0);
	sh->a_newest = 0;
	sh->b_versions = (uint8_t)(1u << 0);
	sh->b_newest = 0;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S8:init");
	return true;
}

static bool s8_run_script(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	(void)games;
	char folder[512] = {0};
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);

	sh->stage = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S8:Op1:move_Battery");
	s8_ctx ca = {.rom_path = S8_ROM_A};
	if (s8_launch_cb(folder, &ca) != BBP_ROUTE_NEW) return false;
	bbp_session_end();

	sh->stage = 2;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S8:Op2:move_SuperBattery");
	s8_ctx cb = {.rom_path = S8_ROM_B};
	if (s8_launch_cb(folder, &cb) != BBP_ROUTE_NEW) return false;
	bbp_session_end();
	return true;
}

static void s8_verify_rtc(const char *folder, const char *key, const char *rtc_bytes, restart_game_result *res)
{
	if (res->route_rc != BBP_ROUTE_NEW || res->extra_fail) return;
	char fcopy[512], bat[640], rtc_want[640], rtc_runtime[640];
	snprintf(fcopy, sizeof fcopy, "%s", folder);
	bbp_game g = {.system = GBA_SYSTEM_ID, .key = key, .progress_dir = fcopy};
	if (bbp_path(bat, sizeof bat, BBP_BATTERY, &g, 0, NULL) <= 0 ||
	    bbp_path(rtc_want, sizeof rtc_want, BBP_RTC, &g, 0, NULL) <= 0 ||
	    !bbp_rtc_path(rtc_runtime, sizeof rtc_runtime, bat)) {
		res->extra_fail = true;
		snprintf(res->extra_detail, sizeof res->extra_detail, "failed to derive battery/RTC paths for %.180s", fcopy);
		return;
	}
	if (strcmp(rtc_runtime, rtc_want) != 0) {
		res->extra_fail = true;
		snprintf(res->extra_detail, sizeof res->extra_detail,
			"bbp_rtc_path(%.80s)='%.80s' != BBP_RTC '%.80s'",
			strrchr(bat, '/') ? strrchr(bat, '/') + 1 : bat,
			strrchr(rtc_runtime, '/') ? strrchr(rtc_runtime, '/') + 1 : rtc_runtime,
			strrchr(rtc_want, '/') ? strrchr(rtc_want, '/') + 1 : rtc_want);
		return;
	}
	unsigned char *buf = NULL;
	size_t len = 0;
	if (!tree_read_file(rtc_runtime, &buf, &len) || len != strlen(rtc_bytes) || memcmp(buf, rtc_bytes, len) != 0) {
		res->extra_fail = true;
		snprintf(res->extra_detail, sizeof res->extra_detail, "moved RTC missing/corrupt at %.180s", rtc_runtime);
	}
	free(buf);
}

static bool s8_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)cut;
	memset(out, 0, sizeof *out);
	out->ngames = 2;
	static const char *const roms[2] = {S8_ROM_A, S8_ROM_B};
	static const char *const rtcs[2] = {S8_RTC_A, S8_RTC_B};
	unsigned seq[2] = {order ? 1u : 0u, order ? 0u : 1u};
	for (int s = 0; s < 2; s++) {
		unsigned idx = seq[s];
		gba_cart_id id;
		if (!gba_cart_identify(roms[idx], &id)) return false;
		s8_ctx c = {.rom_path = roms[idx]};
		gba_saveid_key(&id, c.key);
		sweep_route_ops ops = {
			.route = s8_launch_cb, .earlier_saves = s8_earlier_cb,
			.system_id = GBA_SYSTEM_ID, .key = c.key,
			.expected_game_tag = games[idx].tag, .expect_battery = true, .ctx = &c
		};
		sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[idx]);
		s8_verify_rtc(out->games[idx].live_folder, c.key, rtcs[idx], &out->games[idx]);
	}
	return true;
}

/* ============================================================================
 * S9: Quit -> deferred save writer finishes -> Earlier saves from settings
 * ============================================================================ */
#define S9_TITLE "Deferred Quit"

typedef struct {
	bb_content_id cart, leg;
	bb_nes_owner own;
} s9_ctx;

static void init_s9(s9_ctx *c)
{
	memset(c, 0, sizeof *c);
	c->cart.crc = 0x90909090u;
	snprintf(c->cart.key, sizeof c->cart.key, "NES-CART-90909090");
	c->leg.crc = 0x90900001u;
	snprintf(c->leg.key, sizeof c->leg.key, "NES-90900001");
	memcpy(c->own.magic, BB_NES_OWNER_MAGIC, sizeof c->own.magic);
	for (unsigned i = 0; i < sizeof c->own.digest; i++)
		c->own.digest[i] = (unsigned char)(91u * 17u + i * 11u + 3u);
	c->own.crc = (uint32_t)crc32(0, c->own.digest, sizeof c->own.digest);
}

static int s9_route_cb(char folder[512], void *ctx)
{
	const s9_ctx *c = ctx;
	return bb_nes_progress_route(folder, &c->cart, &c->leg, NULL, S9_TITLE, &c->own, true);
}

static int s9_earlier_cb(void *ctx)
{
	const s9_ctx *c = ctx;
	return bb_nes_earlier_saves(&c->cart, &c->leg, &c->own, S9_TITLE);
}

static bool s9_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	if (!tree_mkdir_p(BBP_OLD_SAVES("nes")) || !tree_mkdir_p(BBP_OLD_STATES("nes"))) return false;
	s9_ctx c;
	init_s9(&c);
	char hex[65];
	bbp_owner_hex(c.own.digest, hex);
	memset(&games[0], 0, sizeof games[0]);
	games[0].tag = 'A';
	snprintf(games[0].name, sizeof games[0].name, "%s", S9_TITLE);
	memcpy(games[0].owner_rec, &c.own, sizeof c.own);
	games[0].owner_rec_len = sizeof c.own;
	sweep_fill_owner_hex16(&c.own, sizeof c.own, games[0].owner_hex16);
	snprintf(games[0].backup_rel, sizeof games[0].backup_rel, "%s/nes-%s-1", BBP_PROGRESS_BACKUPS_DIR, hex);
	snprintf(games[0].loose_rel, sizeof games[0].loose_rel, "%s/%s.sav", BBP_OLD_SAVES("nes"), c.cart.key);
	games[0].expect_battery = true;

	char folder[512] = {0};
	g_deferred_writer_busy = false;
	sweep_install_hooks();
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (!sweep_write_payload(games[0].loose_rel, 'A', 0, true)) return false;
	if (bb_nes_progress_route(folder, &c.cart, &c.leg, NULL, S9_TITLE, &c.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();

	sweep_set_cards(BBM_CHOICE_USE_OLDER, 0);
	if (!sweep_write_payload(games[0].loose_rel, 'A', 1, true)) return false;
	if (bb_nes_progress_route(folder, &c.cart, &c.leg, NULL, S9_TITLE, &c.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();

	sh->a_versions = (uint8_t)((1u << 0) | (1u << 1));
	sh->a_newest = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S9:init");
	return true;
}

static bool s9_run_script(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	(void)games;
	s9_ctx c;
	init_s9(&c);
	char folder[512] = {0};

	/* Op 1: Launch -> quit while deferred save writer is still running -> writer finishes idle. */
	sh->stage = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S9:Op1:quit_deferred_writer");
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (bb_nes_progress_route(folder, &c.cart, &c.leg, NULL, S9_TITLE, &c.own, true) != BBP_ROUTE_NEW) return false;
	g_deferred_writer_busy = true;
	bbp_session_end();                  /* writer still running at quit time (main.c:410) */
	g_deferred_writer_busy = false;
	bbp_session_saves_done();           /* bb_save end_job notifies owner-state when writes finish */

	/* Op 2: Open Settings -> Earlier saves for the last-played game; lease must not remain leaked! */
	sh->stage = 2;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S9:Op2:earlier_saves_after_quit");
	(void)bb_nes_earlier_saves(&c.cart, &c.leg, &c.own, S9_TITLE);
	bbp_session_end();
	return true;
}

static bool s9_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)games; (void)cut; (void)order;
	memset(out, 0, sizeof *out);
	out->ngames = 1;
	s9_ctx c;
	init_s9(&c);
	char folder[512] = {0};

	/* Exercise the exact lifecycle on restart: launch -> quit while deferred writer busy -> writer finishes
	 * -> Earlier saves from settings MUST succeed (return 1, not BBP_EARLIER_BUSY). */
	g_deferred_writer_busy = false;
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	int rc = bb_nes_progress_route(folder, &c.cart, &c.leg, NULL, S9_TITLE, &c.own, true);
	if (rc == BBP_ROUTE_NEW) {
		g_deferred_writer_busy = true;
		bbp_session_end();
		int er_busy = bb_nes_earlier_saves(&c.cart, &c.leg, &c.own, S9_TITLE);
		g_deferred_writer_busy = false;
		bbp_session_saves_done();
		int er = bb_nes_earlier_saves(&c.cart, &c.leg, &c.own, S9_TITLE);
		if (er_busy != BBP_EARLIER_BUSY || er != 1) {
			out->games[0].extra_fail = true;
			snprintf(out->games[0].extra_detail, sizeof out->games[0].extra_detail,
				"bb_nes_earlier_saves busy=%d (want -3), done=%d (want 1)", er_busy, er);
		}
		bbp_session_end();
	}

	sweep_route_ops ops = {
		.route = s9_route_cb, .earlier_saves = s9_earlier_cb,
		.system_id = "nes", .key = c.cart.key,
		.expected_game_tag = 'A', .expect_battery = true, .ctx = &c
	};
	sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[0]);
	return true;
}

const sweep_scenario g_scenario_s8 = {
	.id = "S8",
	.summary = "Titles 'Battery' and 'Super Battery': game-named save and RTC paths via bbp_rtc_path",
	.ngames = 2, .has_two_orders = true,
	.setup = s8_setup, .run_script = s8_run_script, .restart = s8_restart,
};
const sweep_scenario g_scenario_s9 = {
	.id = "S9",
	.summary = "Quit while deferred save writer busy -> writer finishes -> Earlier saves from settings",
	.ngames = 1, .has_two_orders = false,
	.setup = s9_setup, .run_script = s9_run_script, .restart = s9_restart,
};
