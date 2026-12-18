/* I/O error injection sweep: EIO once (transient), EIO persistent, and ENOSPC on writes,
 * followed by a clean restart in both orders with full I1-I5 checks.
 * Scenarios:
 *   E1  (NES first move): checks recovery (EIO after C falls back to writable BBP_ROUTE_LEGACY).
 *   E2  (NES shared-key + pending sibling -build): checks ownership (EIO on -build/game.id -> false "taken").
 *   E3a (GBA rev A -> rev B): checks revision adoption (EIO on .rom-owner -> Rev B launches blank, abandons Rev A).
 *   E3b (GBA 0.9.4 name-keyed save): checks legacy save adoption (EIO on .rom-owner -> skips 0.9.4 save, launches blank).
 *   E4  (NES settled Use older): EIO/ENOSPC across generation swap + clean restart. */
#define _GNU_SOURCE
#include "ioerr_sweep.h"
#include "invariants.h"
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
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

#define IO_NES_SYS "Nintendo Entertainment System"
#define IO_GBA_SYS "Game Boy Advance"
#define E3A_ROM    "roms/IoAdv.gba"
#define E3B_ROM    "roms/LegacyName.gba"

typedef struct {
	int route_rc;
	char folder[512];
	bool has_battery;
	bool has_any_sav;
	sweep_pay_kind bat_kind;
	char bat_game;
	uint8_t bat_ver;
	unsigned notice_taken;
	bool has_committed_tx;
	bool has_live_folder;
} io_fault_out;

typedef struct {
	const char *id;
	const char *summary;
	unsigned ngames;
	bool has_two_orders;
	bool expect_legacy_only; /* E3b: 0.9.4 save must stay LEGACY or BLOCKED, never publish blank NEW */
	bool (*setup)(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh);
	void (*fault_launch)(const sweep_game_desc games[SWEEP_MAX_GAMES], io_fault_out *out);
	bool (*restart)(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
		int order, restart_outcome *out);
} io_scenario;

typedef struct { bb_content_id cart, leg; bb_nes_owner own; const char *title; } io_nes;

static double mono_sec(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static void init_io_nes(io_nes *c, unsigned char seed, uint32_t crc, const char *ck, const char *lk, const char *t)
{
	memset(c, 0, sizeof *c);
	c->cart.crc = crc;
	snprintf(c->cart.key, sizeof c->cart.key, "%s", ck);
	c->leg.crc = crc ^ 0x3030303u;
	snprintf(c->leg.key, sizeof c->leg.key, "%s", lk);
	memcpy(c->own.magic, BB_NES_OWNER_MAGIC, sizeof c->own.magic);
	for (unsigned i = 0; i < sizeof c->own.digest; i++)
		c->own.digest[i] = (unsigned char)(seed * 23u + i * 9u + 7u);
	c->own.crc = (uint32_t)crc32(0, c->own.digest, sizeof c->own.digest);
	c->title = t;
}

static void init_io_nes_desc(sweep_game_desc *gd, const io_nes *c, char tag, bool expect_bat)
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
	gd->expect_battery = expect_bat;
}

static int io_nes_route_cb(char folder[512], void *ctx)
{
	const io_nes *c = ctx;
	return bb_nes_progress_route(folder, &c->cart, &c->leg, NULL, c->title, &c->own, true);
}

static int io_nes_earlier_cb(void *ctx)
{
	const io_nes *c = ctx;
	return bb_nes_earlier_saves(&c->cart, &c->leg, &c->own, c->title);
}

static void fill_fault_out(const char *sys_id, const char *key, const char *sys_folder,
	const sweep_game_desc *g, int rc, const char *folder, io_fault_out *out)
{
	out->route_rc = rc;
	if (folder) snprintf(out->folder, sizeof out->folder, "%s", folder);
	out->notice_taken = sweep_notice_count(BBM_NOTICE_OLD_SAVE_TAKEN);
	if (rc == BBP_ROUTE_NEW && folder && folder[0]) {
		restart_game_result tmp = {0};
		sweep_inspect_battery(folder, sys_id, key, &tmp);
		out->has_battery = tmp.has_battery;
		out->has_any_sav = tmp.has_any_sav;
		out->bat_kind = tmp.bat_kind;
		out->bat_game = tmp.bat_game;
		out->bat_ver = tmp.bat_ver;
	}
	char live[512] = {0};
	out->has_committed_tx = sweep_owner_has_committed_tx(".", sys_folder, g);
	out->has_live_folder = sweep_find_live_folder(".", sys_folder, g, live);
}

/* ---- E1: NES first move (EIO after C -> writable LEGACY) ---- */
static bool e1_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	if (!tree_mkdir_p(BBP_OLD_SAVES("nes")) || !tree_mkdir_p(BBP_OLD_STATES("nes"))) return false;
	io_nes c;
	init_io_nes(&c, 81, 0x81818181u, "NES-CART-81818181", "NES-81810001", "IoFirst");
	init_io_nes_desc(&games[0], &c, 'A', true);
	if (!sweep_write_payload(games[0].loose_rel, 'A', 0, true)) return false;
	sh->a_versions = (uint8_t)(1u << 0);
	sh->a_newest = 0;
	snprintf(sh->stage_name, sizeof sh->stage_name, "E1:first_move");
	return true;
}

static void e1_fault_launch(const sweep_game_desc games[SWEEP_MAX_GAMES], io_fault_out *out)
{
	io_nes c;
	init_io_nes(&c, 81, 0x81818181u, "NES-CART-81818181", "NES-81810001", "IoFirst");
	char f[512] = {0};
	sweep_reset_card_trace();
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	int rc = bb_nes_progress_route(f, &c.cart, &c.leg, NULL, c.title, &c.own, true);
	bbp_session_end();
	fs_cut_disarm();
	fill_fault_out("nes", c.cart.key, IO_NES_SYS, &games[0], rc, f, out);
}

static bool e1_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)games; (void)cut; (void)order;
	memset(out, 0, sizeof *out);
	out->ngames = 1;
	io_nes c;
	init_io_nes(&c, 81, 0x81818181u, "NES-CART-81818181", "NES-81810001", "IoFirst");
	sweep_route_ops ops = {
		.route = io_nes_route_cb, .earlier_saves = io_nes_earlier_cb,
		.system_id = "nes", .key = c.cart.key, .expected_game_tag = 'A', .expect_battery = true, .ctx = &c
	};
	sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[0]);
	return true;
}

/* ---- E2: NES shared-key with sibling -build (EIO on -build/game.id -> false "taken") ---- */
static bool e2_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	if (!tree_mkdir_p(BBP_OLD_SAVES("nes")) || !tree_mkdir_p(BBP_OLD_STATES("nes"))) return false;
	io_nes ca, cb;
	init_io_nes(&ca, 82, 0x82828282u, "NES-CART-82828282", "NES-82820001", "SharedIo");
	init_io_nes(&cb, 83, 0x82828282u, "NES-CART-82828282", "NES-82820002", "SharedIo");
	init_io_nes_desc(&games[0], &ca, 'A', true);
	init_io_nes_desc(&games[1], &cb, 'B', false);
	games[0].loose_shared = true;
	games[1].loose_shared = true;
	if (!sweep_write_payload(games[0].loose_rel, 'A', 0, true)) return false;

	/* Claim loose .owner = A, then cut sibling B right before C -> genuine B -build with valid manifest. */
	char own_p[512];
	snprintf(own_p, sizeof own_p, "%s/%s.owner", BBP_OLD_SAVES("nes"), ca.cart.key);
	if (!tree_write_file(own_p, &ca.own, sizeof ca.own, false)) return false;

	fs_cut_shared *bsh = mmap(NULL, sizeof *bsh, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	fs_call_meta *blog = mmap(NULL, sizeof(fs_call_meta) * FS_LOG_MAX, PROT_READ | PROT_WRITE,
		MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	unsigned *blen = mmap(NULL, sizeof *blen, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	if (bsh == MAP_FAILED || blog == MAP_FAILED || blen == MAP_FAILED) return false;

	char scratch[512];
	snprintf(scratch, sizeof scratch, "e2-bcount");
	if (!tree_copy("sdmc:", scratch)) return false;
	*blen = 0;
	memset(bsh, 0, sizeof *bsh);
	pid_t p1 = fork();
	if (p1 == 0) {
		char cdir[512];
		snprintf(cdir, sizeof cdir, "e2-bcount-root");
		if (!tree_mkdir_p(cdir) || rename(scratch, "e2-bcount-root/sdmc:") != 0 || chdir(cdir) != 0) _exit(1);
		sweep_set_id_epoch(0x2000000000000000ull);
		sweep_install_hooks();
		sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
		fs_cut_set_log(blog, FS_LOG_MAX, blen);
		fs_cut_arm(bsh, 0);
		char fb[512] = {0};
		(void)bb_nes_progress_route(fb, &cb.cart, &cb.leg, NULL, cb.title, &cb.own, true);
		bbp_session_end();
		fs_cut_disarm();
		_exit(0);
	}
	int st1 = 0;
	(void)waitpid(p1, &st1, 0);
	(void)tree_rm_under(".", "e2-bcount-root");
	(void)tree_rm_under(".", scratch);
	unsigned long cut_c = 0;
	for (unsigned i = 0; i < *blen; i++)
		if (blog[i].is_commit_c) { cut_c = blog[i].ord; break; }
	munmap(blog, sizeof(fs_call_meta) * FS_LOG_MAX);
	munmap(blen, sizeof *blen);
	if (!cut_c) { munmap(bsh, sizeof *bsh); return false; }

	memset(bsh, 0, sizeof *bsh);
	pid_t p2 = fork();
	if (p2 == 0) {
		sweep_set_id_epoch(0x2000000000000000ull);
		sweep_install_hooks();
		sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
		fs_cut_arm(bsh, cut_c);
		char fb[512] = {0};
		(void)bb_nes_progress_route(fb, &cb.cart, &cb.leg, NULL, cb.title, &cb.own, true);
		_exit(1);
	}
	int st2 = 0;
	bool ok_b = (waitpid(p2, &st2, 0) == p2 && WIFEXITED(st2) && WEXITSTATUS(st2) == FS_CUT_EXIT);
	munmap(bsh, sizeof *bsh);
	if (!ok_b) return false;

	sh->a_versions = (uint8_t)(1u << 0);
	sh->a_newest = 0;
	snprintf(sh->stage_name, sizeof sh->stage_name, "E2:shared_sibling_build");
	return true;
}

static void e2_fault_launch(const sweep_game_desc games[SWEEP_MAX_GAMES], io_fault_out *out)
{
	io_nes ca;
	init_io_nes(&ca, 82, 0x82828282u, "NES-CART-82828282", "NES-82820001", "SharedIo");
	char f[512] = {0};
	sweep_reset_card_trace();
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	int rc = bb_nes_progress_route(f, &ca.cart, &ca.leg, NULL, ca.title, &ca.own, true);
	bbp_session_end();
	fs_cut_disarm();
	fill_fault_out("nes", ca.cart.key, IO_NES_SYS, &games[0], rc, f, out);
}

static bool e2_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)cut;
	memset(out, 0, sizeof *out);
	out->ngames = 2;
	io_nes c[2];
	init_io_nes(&c[0], 82, 0x82828282u, "NES-CART-82828282", "NES-82820001", "SharedIo");
	init_io_nes(&c[1], 83, 0x82828282u, "NES-CART-82828282", "NES-82820002", "SharedIo");
	out->games[1].expect_fresh_empty = true;
	unsigned seq[2] = {order ? 1u : 0u, order ? 0u : 1u};
	for (int s = 0; s < 2; s++) {
		unsigned idx = seq[s];
		sweep_route_ops ops = {
			.route = io_nes_route_cb, .earlier_saves = io_nes_earlier_cb,
			.system_id = "nes", .key = c[idx].cart.key,
			.expected_game_tag = games[idx].tag, .expect_battery = (idx == 0), .ctx = &c[idx]
		};
		sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[idx]);
	}
	return true;
}

/* ---- E3a / E3b: GBA .rom-owner EIO ---- */
typedef struct { const char *rom_path; char key[GBA_ID_LEN]; } io_gba_ctx;

static int io_gba_route_cb(char folder[512], void *ctx)
{
	io_gba_ctx *c = ctx;
	folder[0] = 0;
	gba_saveid_route_scope(folder, 512);
	bool ok = gba_saveid_open(c->rom_path, c->key);
	gba_saveid_close();
	gba_saveid_route_scope(NULL, 0);
	if (!ok) return BBP_ROUTE_BLOCKED;
	return folder[0] ? BBP_ROUTE_NEW : BBP_ROUTE_LEGACY;
}

static int io_gba_earlier_cb(void *ctx)
{
	const io_gba_ctx *c = ctx;
	return gba_saveid_earlier_saves(c->rom_path);
}

static void init_io_gba_desc(sweep_game_desc *gd, const gba_cart_id *id, char tag, const char *name)
{
	char key[GBA_ID_LEN], hex[65];
	gba_saveid_key(id, key);
	bbp_owner_hex(id->digest, hex);
	memset(gd, 0, sizeof *gd);
	gd->tag = tag;
	snprintf(gd->name, sizeof gd->name, "%s", name);
	memcpy(gd->owner_rec, id->digest, 32);
	uint32_t crc = (uint32_t)crc32(0, id->digest, 32);
	memcpy(gd->owner_rec + 32, &crc, 4);
	gd->owner_rec_len = 36;
	sweep_fill_owner_hex16(gd->owner_rec, 36, gd->owner_hex16);
	snprintf(gd->backup_rel, sizeof gd->backup_rel, "%s/gba-%s-1", BBP_PROGRESS_BACKUPS_DIR, hex);
	bbp_game g = {.system = GBA_SYSTEM_ID, .key = key};
	bbp_path(gd->loose_rel, sizeof gd->loose_rel, BBP_BATTERY, &g, 0, NULL);
	gd->expect_battery = true;
}

static bool e3a_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	if (!tree_mkdir_p("roms") || !tree_mkdir_p(BBP_OLD_SAVES("gba")) ||
	    !tree_mkdir_p(BBP_OLD_STATES("gba")) || !tree_mkdir_p(BBP_CONFIG_DIR))
		return false;
	gba_cart_id ca, cb;
	if (!sweep_write_gba_rom(E3A_ROM, "IOGA", 0x22) || !gba_cart_identify(E3A_ROM, &cb)) return false;
	if (!sweep_write_gba_rom(E3A_ROM, "IOGA", 0x11) || !gba_cart_identify(E3A_ROM, &ca)) return false;
	init_io_gba_desc(&games[0], &ca, 'A', "IoAdv (A)");
	init_io_gba_desc(&games[1], &cb, 'B', "IoAdv (B)");
	if (!sweep_write_payload(games[0].loose_rel, 'A', 0, true)) return false;

	sweep_install_hooks();
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	io_gba_ctx ctx = {.rom_path = E3A_ROM};
	char f[512] = {0};
	if (io_gba_route_cb(f, &ctx) != BBP_ROUTE_NEW) return false;
	bbp_session_end();
	/* Replace ROM at path with Rev B. */
	if (!sweep_write_gba_rom(E3A_ROM, "IOGA", 0x22)) return false;

	sh->a_versions = (uint8_t)(1u << 0);
	sh->a_newest = 0;
	snprintf(sh->stage_name, sizeof sh->stage_name, "E3a:gba_revB_adopt");
	return true;
}

static void e3a_fault_launch(const sweep_game_desc games[SWEEP_MAX_GAMES], io_fault_out *out)
{
	io_gba_ctx ctx = {.rom_path = E3A_ROM};
	char f[512] = {0};
	sweep_reset_card_trace();
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	int rc = io_gba_route_cb(f, &ctx);
	bbp_session_end();
	fs_cut_disarm();
	fill_fault_out(GBA_SYSTEM_ID, ctx.key, IO_GBA_SYS, &games[1], rc, f, out);
}

static bool e3a_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)games; (void)cut;
	memset(out, 0, sizeof *out);
	out->ngames = 2;
	out->allow_rev_adoption = true;
	bool run_b = (order == 0);
	if (!sweep_write_gba_rom(E3A_ROM, "IOGA", run_b ? 0x22 : 0x11)) return false;
	unsigned act = run_b ? 1u : 0u, inact = run_b ? 0u : 1u;
	out->games[inact].route_rc = BBP_ROUTE_BLOCKED;
	out->games[inact].expect_this_game_blocked = true;
	out->games[inact].end_state = END_NONE;
	io_gba_ctx ctx = {.rom_path = E3A_ROM};
	gba_cart_id id;
	if (!gba_cart_identify(E3A_ROM, &id)) return false;
	gba_saveid_key(&id, ctx.key);
	sweep_route_ops ops = {
		.route = io_gba_route_cb, .earlier_saves = io_gba_earlier_cb,
		.system_id = GBA_SYSTEM_ID, .key = ctx.key,
		.expected_game_tag = 'A', .expect_battery = true, .ctx = &ctx
	};
	sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[act]);
	return true;
}

static bool e3b_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	if (!tree_mkdir_p("roms") || !tree_mkdir_p(BBP_OLD_SAVES("gba")) ||
	    !tree_mkdir_p(BBP_OLD_STATES("gba")) || !tree_mkdir_p(BBP_CONFIG_DIR))
		return false;
	gba_cart_id ca;
	if (!sweep_write_gba_rom(E3B_ROM, "LGNM", 0x33) || !gba_cart_identify(E3B_ROM, &ca)) return false;
	init_io_gba_desc(&games[0], &ca, 'A', "LegacyName");
	/* 0.9.4 name-keyed save at saves/gba/LegacyName.sav (NOT identity-keyed!). */
	snprintf(games[0].loose_rel, sizeof games[0].loose_rel, "%s/LegacyName.sav", BBP_OLD_SAVES("gba"));
	games[0].allow_legacy_ok = true;
	if (!sweep_write_payload(games[0].loose_rel, 'A', 0, true)) return false;
	sh->a_versions = (uint8_t)(1u << 0);
	sh->a_newest = 0;
	snprintf(sh->stage_name, sizeof sh->stage_name, "E3b:gba_094_name_save");
	return true;
}

static void e3b_fault_launch(const sweep_game_desc games[SWEEP_MAX_GAMES], io_fault_out *out)
{
	io_gba_ctx ctx = {.rom_path = E3B_ROM};
	char f[512] = {0};
	sweep_reset_card_trace();
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	int rc = io_gba_route_cb(f, &ctx);
	bbp_session_end();
	fs_cut_disarm();
	fill_fault_out(GBA_SYSTEM_ID, ctx.key, IO_GBA_SYS, &games[0], rc, f, out);
}

static bool e3b_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)games; (void)cut; (void)order;
	memset(out, 0, sizeof *out);
	out->ngames = 1;
	io_gba_ctx ctx = {.rom_path = E3B_ROM};
	gba_cart_id id;
	if (!gba_cart_identify(E3B_ROM, &id)) return false;
	gba_saveid_key(&id, ctx.key);
	sweep_route_ops ops = {
		.route = io_gba_route_cb, .earlier_saves = io_gba_earlier_cb,
		.system_id = GBA_SYSTEM_ID, .key = ctx.key,
		.expected_game_tag = 'A', .expect_battery = true, .ctx = &ctx
	};
	sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[0]);
	return true;
}

/* ---- E4: NES settled Use older swap under EIO / ENOSPC ---- */
static bool e4_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	if (!tree_mkdir_p(BBP_OLD_SAVES("nes")) || !tree_mkdir_p(BBP_OLD_STATES("nes"))) return false;
	io_nes c;
	init_io_nes(&c, 84, 0x84848484u, "NES-CART-84848484", "NES-84840001", "IoSwap");
	init_io_nes_desc(&games[0], &c, 'A', true);
	if (!sweep_write_payload(games[0].loose_rel, 'A', 0, true)) return false;
	char f[512] = {0};
	sweep_install_hooks();
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (bb_nes_progress_route(f, &c.cart, &c.leg, NULL, c.title, &c.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();
	if (!sweep_write_payload(games[0].loose_rel, 'A', 1, true)) return false;
	sh->a_versions = (uint8_t)((1u << 0) | (1u << 1));
	sh->a_newest = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "E4:nes_use_older");
	return true;
}

static void e4_fault_launch(const sweep_game_desc games[SWEEP_MAX_GAMES], io_fault_out *out)
{
	io_nes c;
	init_io_nes(&c, 84, 0x84848484u, "NES-CART-84848484", "NES-84840001", "IoSwap");
	char f[512] = {0};
	sweep_reset_card_trace();
	sweep_set_cards(BBM_CHOICE_USE_OLDER, 0);
	int rc = bb_nes_progress_route(f, &c.cart, &c.leg, NULL, c.title, &c.own, true);
	bbp_session_end();
	fs_cut_disarm();
	fill_fault_out("nes", c.cart.key, IO_NES_SYS, &games[0], rc, f, out);
}

static bool e4_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)games; (void)cut; (void)order;
	memset(out, 0, sizeof *out);
	out->ngames = 1;
	io_nes c;
	init_io_nes(&c, 84, 0x84848484u, "NES-CART-84848484", "NES-84840001", "IoSwap");
	sweep_route_ops ops = {
		.route = io_nes_route_cb, .earlier_saves = io_nes_earlier_cb,
		.system_id = "nes", .key = c.cart.key, .expected_game_tag = 'A', .expect_battery = true, .ctx = &c
	};
	sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[0]);
	return true;
}

static const io_scenario g_io_scenarios[] = {
	{"E1",  "NES first move under EIO/ENOSPC (catches post-C LEGACY fallback)", 1, false, false, e1_setup, e1_fault_launch, e1_restart},
	{"E2",  "NES shared-key + own pending -build under EIO/ENOSPC (catches false taken)", 2, true, false, e2_setup, e2_fault_launch, e2_restart},
	{"E3a", "GBA rev A->B adopt under EIO/ENOSPC (catches blank launch on .rom-owner EIO)", 2, true, false, e3a_setup, e3a_fault_launch, e3a_restart},
	{"E3b", "GBA 0.9.4 name-keyed save under EIO/ENOSPC (catches blank launch)", 1, false, true, e3b_setup, e3b_fault_launch, e3b_restart},
	{"E4",  "NES settled Use older under EIO/ENOSPC", 1, false, false, e4_setup, e4_fault_launch, e4_restart},
};

static bool io_match_filter(const char *filter, const char *id)
{
	if (!filter || !*filter) return true;
	size_t n = strlen(id);
	const char *p = filter;
	while (*p) {
		const char *c = strchr(p, ',');
		size_t l = c ? (size_t)(c - p) : strlen(p);
		if (l == n && strncmp(p, id, l) == 0) return true;
		if (!c) break;
		p = c + 1;
	}
	return false;
}

static const char *mode_name(fs_fault_mode m)
{
	switch (m) {
	case FS_FAULT_EIO_ONCE: return "EIO-once";
	case FS_FAULT_EIO_PERSIST: return "EIO-persist";
	case FS_FAULT_ENOSPC: return "ENOSPC";
	default: return "?";
	}
}

static bool snap_saves_trees(const char *root, tree_snap *a, tree_snap *b)
{
	char p1[1024], p2[1024];
	snprintf(p1, sizeof p1, "%s/%s", root, BB_PROGRESS_ROOT);
	snprintf(p2, sizeof p2, "%s/sdmc:/3ds/BreadBox/saves", root);
	memset(a, 0, sizeof *a);
	memset(b, 0, sizeof *b);
	return tree_snap_take(p1, a) && tree_snap_take(p2, b);
}

static bool snap_equal_nofence(const tree_snap *a, const tree_snap *b)
{
	size_t ia = 0, ib = 0;
	for (;;) {
		while (ia < a->count && strstr(a->items[ia].rel, ".bb-fence")) ia++;
		while (ib < b->count && strstr(b->items[ib].rel, ".bb-fence")) ib++;
		if (ia == a->count && ib == b->count) return true;
		if (ia == a->count || ib == b->count) return false;
		const tree_entry *ea = &a->items[ia++], *eb = &b->items[ib++];
		if (ea->is_dir != eb->is_dir || ea->size != eb->size || ea->crc != eb->crc ||
		    strcmp(ea->rel, eb->rel) != 0)
			return false;
	}
}

static bool check_fault_invariants(const io_scenario *sc, fs_fault_mode mode, const fs_cut_shared *sh,
	const io_fault_out *fo, bool trees_changed, char which[16], char detail[384])
{
	if (fo->notice_taken > 0) {
		snprintf(which, 16, "IE4");
		snprintf(detail, 384, "false BBM_NOTICE_OLD_SAVE_TAKEN (%u) on fault %s", fo->notice_taken, sh->io_hit_desc);
		return false;
	}
	if (fo->route_rc == BBP_ROUTE_LEGACY && (fo->has_committed_tx || fo->has_live_folder)) {
		snprintf(which, 16, "IE2");
		snprintf(detail, 384, "fell back to writable LEGACY while tx=%d live=%d on fault %s",
			(int)fo->has_committed_tx, (int)fo->has_live_folder, sh->io_hit_desc);
		return false;
	}
	bool launched_good = sc->expect_legacy_only
		? (fo->route_rc == BBP_ROUTE_LEGACY && !fo->has_committed_tx && !fo->has_live_folder)
		: (fo->route_rc == BBP_ROUTE_NEW && fo->has_battery && fo->bat_kind == PAY_EXACT && fo->bat_game == 'A');
	if (fo->route_rc == BBP_ROUTE_NEW && !launched_good) {
		snprintf(which, 16, "IE1");
		snprintf(detail, 384, "launched NEW with empty/bad battery (has=%d kind=%d owner=%c) into %.140s on %s",
			(int)fo->has_battery, (int)fo->bat_kind, fo->bat_game ? fo->bat_game : '?',
			fo->folder, sh->io_hit_desc);
		return false;
	}
	/* After a read error on an ownership record: nothing may be published, renamed, rewritten, or claimed
	 * AFTER that error occurred (under persistent EIO, or under transient EIO when launch didn't retry cleanly). */
	if (sh->io_hit_owner_rec && (mode == FS_FAULT_EIO_PERSIST || !launched_good) &&
	    sh->io_mutated_after_owner_err) {
		snprintf(which, 16, "IE3");
		snprintf(detail, 384, "mutated card (%.110s) after ownership-record read error (rc=%d diff=%d) on %.110s",
			sh->io_mut_desc, fo->route_rc, (int)trees_changed, sh->io_hit_desc);
		return false;
	}
	return true;
}

static bool eval_io_case(const io_scenario *sc, const extra_sweep_opts *opts, const char *work_root,
	const char *base_dir, const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *init_sh,
	fs_fault_mode mode, unsigned long k, fs_cut_shared *sh, io_fault_out *fo, restart_outcome *ro,
	unsigned long *cases, unsigned long *viols)
{
	char fault_dir[1024], run_dir[1024];
	snprintf(fault_dir, sizeof fault_dir, "%s/io-fault", work_root);
	snprintf(run_dir, sizeof run_dir, "%s/io-run", work_root);
	if (!tree_rm_under(work_root, fault_dir) || !tree_copy(base_dir, fault_dir)) return false;

	tree_snap pre_a, pre_b, post_a, post_b;
	if (!snap_saves_trees(fault_dir, &pre_a, &pre_b)) return false;

	*sh = *init_sh;
	memset(fo, 0, sizeof *fo);
	pid_t pid = fork();
	if (pid < 0) return false;
	if (pid == 0) {
		if (chdir(fault_dir) != 0) _exit(91);
		sweep_set_id_epoch(0x3000000000000000ull);
		sweep_install_hooks();
		fs_ioerr_arm(sh, mode, k);
		sc->fault_launch(games, fo);
		_exit(0);
	}
	int st = 0;
	bool child_ok = (waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
	if (!snap_saves_trees(fault_dir, &post_a, &post_b)) {
		tree_snap_free(&pre_a); tree_snap_free(&pre_b);
		return false;
	}
	bool changed = !snap_equal_nofence(&pre_a, &post_a) || !snap_equal_nofence(&pre_b, &post_b);
	tree_snap_free(&pre_a); tree_snap_free(&pre_b);
	tree_snap_free(&post_a); tree_snap_free(&post_b);

	if (!child_ok) {
		(*cases)++; (*viols)++;
		fprintf(stderr, "FAIL ioerr=%s mode=%s k=%lu: faulted launch crashed\n", sc->id, mode_name(mode), k);
		(void)tree_rm_under(work_root, fault_dir);
		return opts->keep_going;
	}

	char which[16] = {0}, detail[384] = {0};
	bool fault_ok = check_fault_invariants(sc, mode, sh, fo, changed, which, detail);
	if (!fault_ok) {
		(*cases)++; (*viols)++;
		fprintf(stderr, "FAIL ioerr=%s mode=%s k=%lu call=%s\n  invariant=%s: %s\n",
			sc->id, mode_name(mode), k, sh->io_hit_desc, which, detail);
		(void)tree_rm_under(work_root, fault_dir);
		return opts->keep_going;
	}

	int orders = sc->has_two_orders ? 2 : 1;
	for (int ord = 0; ord < orders; ord++) {
		(*cases)++;
		if (!tree_rm_under(work_root, run_dir) || !tree_copy(fault_dir, run_dir)) return false;
		memset(ro, 0, sizeof *ro);
		pid_t rpid = fork();
		if (rpid < 0) return false;
		if (rpid == 0) {
			if (chdir(run_dir) != 0) _exit(93);
			sweep_set_id_epoch(0x5000000000000000ull);
			sweep_install_hooks();
			bool ok = sc->restart(games, sh, ord, ro);
			_exit(ok ? 0 : 94);
		}
		int rst = 0;
		bool rok = (waitpid(rpid, &rst, 0) == rpid && WIFEXITED(rst) && WEXITSTATUS(rst) == 0);
		if (!rok) {
			(*viols)++;
			fprintf(stderr, "FAIL ioerr=%s mode=%s k=%lu order=%d: clean restart crashed\n",
				sc->id, mode_name(mode), k, ord);
			(void)tree_rm_under(work_root, run_dir);
			if (!opts->keep_going) { (void)tree_rm_under(work_root, fault_dir); return false; }
			continue;
		}
		tree_snap snap_after = {0};
		if (!tree_snap_take(run_dir, &snap_after)) return false;
		invariant_verdict v = check_invariants(run_dir, games, sc->ngames, sh, ro, &snap_after, NULL, NULL);
		tree_snap_free(&snap_after);
		(void)tree_rm_under(work_root, run_dir);
		if (!v.ok) {
			(*viols)++;
			fprintf(stderr, "FAIL ioerr=%s mode=%s k=%lu order=%d call=%s\n  invariant=%s: %s\n",
				sc->id, mode_name(mode), k, ord, sh->io_hit_desc, v.which, v.detail);
			if (!opts->keep_going) { (void)tree_rm_under(work_root, fault_dir); return false; }
		}
	}
	(void)tree_rm_under(work_root, fault_dir);
	return true;
}

static bool pick_io_k(const extra_sweep_opts *opts, const fs_call_meta *log, unsigned idx, unsigned nlog)
{
	if (opts->full) return true;
	const fs_call_meta *m = &log[idx];
	if (m->is_commit_c || m->is_r1 || m->is_r2 || m->is_claim) return true;
	if (m->is_owner_rec) {
		/* Always test every fopen_r on .rom-owner, .owner, and pending -build/-next game.id (different call sites). */
		if (strcmp(m->op, "fopen_r") == 0 &&
		    (strstr(m->desc, ".rom-owner") || strstr(m->desc, ".owner") ||
		     strstr(m->desc, "-build/game.id") || strstr(m->desc, "-next/game.id")))
			return true;
		/* Other ownership-record reads: test first occurrence of each distinct (op, path) in --quick. */
		for (unsigned j = 0; j < idx; j++)
			if (strcmp(log[j].desc, m->desc) == 0) return false;
		return true;
	}
	return (idx % 128u == 0u) || (idx + 1u == nlog);
}

bool run_ioerr_sweep(const extra_sweep_opts *opts, const char *work_root, extra_sweep_totals *totals)
{
	fs_cut_shared *sh = mmap(NULL, sizeof *sh, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	io_fault_out *fo = mmap(NULL, sizeof *fo, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	restart_outcome *ro = mmap(NULL, sizeof *ro, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	sweep_game_desc *sg = mmap(NULL, sizeof(sweep_game_desc) * SWEEP_MAX_GAMES, PROT_READ | PROT_WRITE,
		MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	fs_call_meta *log = mmap(NULL, sizeof(fs_call_meta) * FS_LOG_MAX, PROT_READ | PROT_WRITE,
		MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	unsigned *log_len = mmap(NULL, sizeof *log_len, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	if (sh == MAP_FAILED || fo == MAP_FAILED || ro == MAP_FAILED || sg == MAP_FAILED ||
	    log == MAP_FAILED || log_len == MAP_FAILED)
		return false;

	bool all_ok = true;
	unsigned nsc = (unsigned)(sizeof g_io_scenarios / sizeof g_io_scenarios[0]);
	for (unsigned i = 0; i < nsc; i++) {
		const io_scenario *sc = &g_io_scenarios[i];
		if (!io_match_filter(opts->scenario_filter, sc->id)) continue;
		totals->scenarios++;

		char base_dir[1024], count_dir[1024];
		snprintf(base_dir, sizeof base_dir, "%s/%s-base", work_root, sc->id);
		snprintf(count_dir, sizeof count_dir, "%s/%s-count", work_root, sc->id);
		(void)tree_rm_under(work_root, base_dir);
		(void)tree_rm_under(work_root, count_dir);
		if (!tree_mkdir_p(base_dir)) { all_ok = false; break; }

		memset(sg, 0, sizeof(sweep_game_desc) * SWEEP_MAX_GAMES);
		memset(sh, 0, sizeof *sh);
		pid_t spid = fork();
		if (spid == 0) {
			if (chdir(base_dir) != 0) _exit(90);
			sweep_set_id_epoch(0x1000000000000000ull);
			sweep_install_hooks();
			_exit(sc->setup(sg, sh) ? 0 : 95);
		}
		int sst = 0;
		if (waitpid(spid, &sst, 0) != spid || !WIFEXITED(sst) || WEXITSTATUS(sst) != 0) {
			fprintf(stderr, "ERROR: ioerr setup failed for %s\n", sc->id);
			all_ok = false;
			break;
		}
		sweep_game_desc games[SWEEP_MAX_GAMES];
		memcpy(games, sg, sizeof games);
		fs_cut_shared init_sh = *sh;

		/* Counting pass: collect every sdmc: FS call (reads + writes) and metadata. */
		if (!tree_copy(base_dir, count_dir)) { all_ok = false; break; }
		*log_len = 0;
		pid_t cpid = fork();
		if (cpid == 0) {
			if (chdir(count_dir) != 0) _exit(91);
			sweep_set_id_epoch(0x3000000000000000ull);
			sweep_install_hooks();
			fs_cut_set_log(log, FS_LOG_MAX, log_len);
			fs_ioerr_arm(sh, FS_FAULT_IO_COUNT, 0);
			sc->fault_launch(games, fo);
			_exit(0);
		}
		int cst = 0;
		(void)waitpid(cpid, &cst, 0);
		(void)tree_rm_under(work_root, count_dir);

		unsigned nlog = *log_len;
		unsigned long lo = opts->cut_from > 0 ? opts->cut_from : 1;
		unsigned long hi = (opts->cut_to > 0 && opts->cut_to < nlog) ? opts->cut_to : nlog;
		unsigned long sc_cases = 0, sc_viols = 0;
		double t0 = mono_sec();

		for (unsigned idx = 0; idx < nlog; idx++) {
			unsigned long k = log[idx].ord;
			if (k < lo || k > hi) continue;
			if (!pick_io_k(opts, log, idx, nlog)) continue;

			static const fs_fault_mode modes[3] = {FS_FAULT_EIO_ONCE, FS_FAULT_EIO_PERSIST, FS_FAULT_ENOSPC};
			for (unsigned m = 0; m < 3; m++) {
				if (modes[m] == FS_FAULT_ENOSPC && !log[idx].is_write) continue;
				if (!eval_io_case(sc, opts, work_root, base_dir, games, &init_sh, modes[m], k,
				    sh, fo, ro, &sc_cases, &sc_viols)) {
					all_ok = false;
					goto sc_done;
				}
			}
		}
sc_done:
		(void)tree_rm_under(work_root, base_dir);
		totals->cases += sc_cases;
		totals->violations += sc_viols;
		printf("route-sweep %s: io_ops=%u range=%lu..%lu mode=%s cases=%lu violations=%lu time=%.2fs\n",
			sc->id, nlog, lo, hi, opts->full ? "IO-FULL" : "IO-QUICK", sc_cases, sc_viols, mono_sec() - t0);
		fflush(stdout);
		if (sc_viols > 0 && !opts->keep_going) { all_ok = false; break; }
	}

	munmap(sh, sizeof *sh);
	munmap(fo, sizeof *fo);
	munmap(ro, sizeof *ro);
	munmap(sg, sizeof(sweep_game_desc) * SWEEP_MAX_GAMES);
	munmap(log, sizeof(fs_call_meta) * FS_LOG_MAX);
	munmap(log_len, sizeof *log_len);
	return all_ok && totals->violations == 0;
}
