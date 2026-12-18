/* Two-cuts-by-two-owners sweep:
 *   T1 (colliding display title/tag NES): cut A at i -> cut B at j -> restart A-then-B & B-then-A.
 *   T2 (NES shared 32-bit key): cut A at i -> cut B at j -> restart both orders.
 *   T3 (GBA rev A -> rev B): cut Rev A at i -> swap ROM to Rev B -> cut Rev B at j -> restart both orders. */
#define _GNU_SOURCE
#include "two_cut_sweep.h"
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

#define TC_SEED    0xB845DB01ULL
#define TC_NES_SYS "Nintendo Entertainment System"
#define TC_GBA_SYS "Game Boy Advance"
#define T3_ROM     "roms/TwoAdv.gba"

typedef struct { bb_content_id cart, leg; bb_nes_owner own; const char *title; } tc_nes;

typedef struct {
	const char *id;
	const char *summary;
	unsigned ngames;
	bool (*setup)(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh);
	bool (*run_a)(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh);
	bool (*prep_b)(const sweep_game_desc games[SWEEP_MAX_GAMES]);
	bool (*run_b)(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh);
	bool (*restart)(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
		int order, restart_outcome *out);
} tc_scenario;

static double mono_sec(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static uint64_t xorshift64(uint64_t *s)
{
	uint64_t x = *s;
	x ^= x >> 12;
	x ^= x << 25;
	x ^= x >> 27;
	*s = x;
	return x * 2685821657736338717ULL;
}

static void init_tc_nes(tc_nes *c, unsigned char seed, uint32_t crc, const char *ck, const char *lk, const char *t)
{
	memset(c, 0, sizeof *c);
	c->cart.crc = crc;
	snprintf(c->cart.key, sizeof c->cart.key, "%s", ck);
	c->leg.crc = crc ^ 0x4040404u;
	snprintf(c->leg.key, sizeof c->leg.key, "%s", lk);
	memcpy(c->own.magic, BB_NES_OWNER_MAGIC, sizeof c->own.magic);
	for (unsigned i = 0; i < sizeof c->own.digest; i++)
		c->own.digest[i] = (unsigned char)(seed * 19u + i * 11u + 5u);
	c->own.crc = (uint32_t)crc32(0, c->own.digest, sizeof c->own.digest);
	c->title = t;
}

static void init_tc_nes_desc(sweep_game_desc *gd, const tc_nes *c, char tag, bool expect_bat)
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

static int tc_nes_route_cb(char folder[512], void *ctx)
{
	const tc_nes *c = ctx;
	return bb_nes_progress_route(folder, &c->cart, &c->leg, NULL, c->title, &c->own, true);
}

static int tc_nes_earlier_cb(void *ctx)
{
	const tc_nes *c = ctx;
	return bb_nes_earlier_saves(&c->cart, &c->leg, &c->own, c->title);
}

/* ---- T1: Colliding display title & tag NES (two independent loose saves) ---- */
static bool t1_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	if (!tree_mkdir_p(BBP_OLD_SAVES("nes")) || !tree_mkdir_p(BBP_OLD_STATES("nes"))) return false;
	tc_nes ca, cb;
	init_tc_nes(&ca, 11, 0x11110001u, "TWIN-0001", "NES-11110001", "Twin Star");
	init_tc_nes(&cb, 22, 0x22220002u, "TWIN-0002", "NES-22220002", "Twin Star");
	init_tc_nes_desc(&games[0], &ca, 'A', true);
	init_tc_nes_desc(&games[1], &cb, 'B', true);
	if (!sweep_write_payload(games[0].loose_rel, 'A', 0, true)) return false;
	if (!sweep_write_payload(games[1].loose_rel, 'B', 0, true)) return false;
	sh->a_versions = (uint8_t)(1u << 0);
	sh->b_versions = (uint8_t)(1u << 0);
	return true;
}

static bool t1_run_a(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	(void)games; (void)sh;
	tc_nes ca;
	init_tc_nes(&ca, 11, 0x11110001u, "TWIN-0001", "NES-11110001", "Twin Star");
	char f[512] = {0};
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	bool ok = bb_nes_progress_route(f, &ca.cart, &ca.leg, NULL, ca.title, &ca.own, true) == BBP_ROUTE_NEW;
	bbp_session_end();
	return ok;
}

static bool t1_run_b(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	(void)games; (void)sh;
	tc_nes cb;
	init_tc_nes(&cb, 22, 0x22220002u, "TWIN-0002", "NES-22220002", "Twin Star");
	char f[512] = {0};
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	bool ok = bb_nes_progress_route(f, &cb.cart, &cb.leg, NULL, cb.title, &cb.own, true) == BBP_ROUTE_NEW;
	bbp_session_end();
	return ok;
}

static bool t1_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)cut;
	memset(out, 0, sizeof *out);
	out->ngames = 2;
	tc_nes c[2];
	init_tc_nes(&c[0], 11, 0x11110001u, "TWIN-0001", "NES-11110001", "Twin Star");
	init_tc_nes(&c[1], 22, 0x22220002u, "TWIN-0002", "NES-22220002", "Twin Star");
	unsigned seq[2] = {order ? 1u : 0u, order ? 0u : 1u};
	for (int s = 0; s < 2; s++) {
		unsigned idx = seq[s];
		sweep_route_ops ops = {
			.route = tc_nes_route_cb, .earlier_saves = tc_nes_earlier_cb,
			.system_id = "nes", .key = c[idx].cart.key,
			.expected_game_tag = games[idx].tag, .expect_battery = true, .ctx = &c[idx]
		};
		sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[idx]);
	}
	return true;
}

/* ---- T2: NES shared 32-bit key ---- */
static bool t2_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	if (!tree_mkdir_p(BBP_OLD_SAVES("nes")) || !tree_mkdir_p(BBP_OLD_STATES("nes"))) return false;
	tc_nes ca, cb;
	init_tc_nes(&ca, 31, 0xDEADBEEFu, "NES-CART-DEADBEEF", "NES-55550001", "Twin Cart");
	init_tc_nes(&cb, 32, 0xDEADBEEFu, "NES-CART-DEADBEEF", "NES-66660002", "Twin Cart");
	init_tc_nes_desc(&games[0], &ca, 'A', true);
	init_tc_nes_desc(&games[1], &cb, 'B', false);
	games[0].loose_shared = true;
	games[1].loose_shared = true;
	if (!sweep_write_payload(games[0].loose_rel, 'A', 0, true)) return false;
	sh->a_versions = (uint8_t)(1u << 0);
	return true;
}

static bool t2_run_a(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	(void)games; (void)sh;
	tc_nes ca;
	init_tc_nes(&ca, 31, 0xDEADBEEFu, "NES-CART-DEADBEEF", "NES-55550001", "Twin Cart");
	char f[512] = {0};
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	bool ok = bb_nes_progress_route(f, &ca.cart, &ca.leg, NULL, ca.title, &ca.own, true) == BBP_ROUTE_NEW;
	bbp_session_end();
	return ok;
}

static bool t2_run_b(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	(void)games; (void)sh;
	tc_nes cb;
	init_tc_nes(&cb, 32, 0xDEADBEEFu, "NES-CART-DEADBEEF", "NES-66660002", "Twin Cart");
	char f[512] = {0};
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	bool ok = bb_nes_progress_route(f, &cb.cart, &cb.leg, NULL, cb.title, &cb.own, true) == BBP_ROUTE_NEW;
	bbp_session_end();
	return ok;
}

static int read_nes_owner_tag(const sweep_game_desc games[SWEEP_MAX_GAMES], const char *cart_key)
{
	char p[512];
	snprintf(p, sizeof p, "%s/%s.owner", BBP_OLD_SAVES("nes"), cart_key);
	unsigned char *buf = NULL;
	size_t len = 0;
	if (!tree_read_file(p, &buf, &len)) return -1;
	int who = -1;
	for (int i = 0; i < 2; i++)
		if (len == games[i].owner_rec_len && memcmp(buf, games[i].owner_rec, len) == 0) { who = i; break; }
	free(buf);
	return who;
}

static bool t2_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)cut;
	memset(out, 0, sizeof *out);
	out->ngames = 2;
	tc_nes c[2];
	init_tc_nes(&c[0], 31, 0xDEADBEEFu, "NES-CART-DEADBEEF", "NES-55550001", "Twin Cart");
	init_tc_nes(&c[1], 32, 0xDEADBEEFu, "NES-CART-DEADBEEF", "NES-66660002", "Twin Cart");

	char a_live[512] = {0}, b_live[512] = {0};
	bool a_has_live = sweep_find_live_folder(".", TC_NES_SYS, &games[0], a_live);
	bool b_has_live = sweep_find_live_folder(".", TC_NES_SYS, &games[1], b_live);
	bool a_has_tx = sweep_owner_has_committed_tx(".", TC_NES_SYS, &games[0]);
	bool b_has_tx = sweep_owner_has_committed_tx(".", TC_NES_SYS, &games[1]);
	int own_who = read_nes_owner_tag(games, c[0].cart.key);

	/* Determine who legitimately owns the shared loose battery v0 before restart:
	 * - If .owner == A or A committed/installed -> A owns v0 (B starts fresh empty).
	 * - Else if .owner == B or B committed/installed (A was cut before claiming) -> B owns v0 (A starts fresh).
	 * - Else unclaimed -> whichever restarts first owns v0, the other starts fresh.
	 *   (Note: if A had NOT claimed .owner before B started an uncommitted -build on the unclaimed loose file,
	 *   B's own parked -build in Set aside may contain a copy of that unclaimed file; B's live folder is still
	 *   strictly checked empty by expect_fresh_empty!) */
	bool b_owns = false;
	if (own_who == 0 || a_has_live || a_has_tx) b_owns = false;
	else if (own_who == 1 || b_has_live || b_has_tx) b_owns = true;
	else b_owns = (order == 1);

	if (b_owns) {
		out->skip_i1_for_game[0] = true;
		out->skip_i2_unclaimed_shared = true;
		out->games[1].allow_unclaimed_payload = true;
		out->games[0].expect_fresh_empty = true;
	} else {
		out->games[1].expect_fresh_empty = true;
		if (own_who != 0 && !a_has_live && !a_has_tx) out->skip_i2_unclaimed_shared = true;
	}

	unsigned seq[2] = {order ? 1u : 0u, order ? 0u : 1u};
	for (int s = 0; s < 2; s++) {
		unsigned idx = seq[s];
		bool expect_bat = (idx == 0 && !b_owns) || (idx == 1 && b_owns);
		sweep_route_ops ops = {
			.route = tc_nes_route_cb, .earlier_saves = tc_nes_earlier_cb,
			.system_id = "nes", .key = c[idx].cart.key,
			.expected_game_tag = games[idx].tag, .expect_battery = expect_bat,
			.allow_unclaimed_payload = out->games[idx].allow_unclaimed_payload,
			.ctx = &c[idx]
		};
		sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[idx]);
		/* Ensure the legitimate owner NEVER receives a false "taken" notice! */
		if (expect_bat && out->games[idx].notice_counts[BBM_NOTICE_OLD_SAVE_TAKEN] > 0) {
			out->games[idx].extra_fail = true;
			snprintf(out->games[idx].extra_detail, sizeof out->games[idx].extra_detail,
				"owner %c received false BBM_NOTICE_OLD_SAVE_TAKEN while owning shared battery",
				games[idx].tag);
		}
	}
	return true;
}

/* ---- T3: GBA rev A -> rev B two-cut at same ROM path ---- */
typedef struct { const char *rom_path; char key[GBA_ID_LEN]; } tc_gba;

static int tc_gba_route_cb(char folder[512], void *ctx)
{
	tc_gba *c = ctx;
	folder[0] = 0;
	gba_saveid_route_scope(folder, 512);
	bool ok = gba_saveid_open(c->rom_path, c->key);
	gba_saveid_close();
	gba_saveid_route_scope(NULL, 0);
	if (!ok) return BBP_ROUTE_BLOCKED;
	return folder[0] ? BBP_ROUTE_NEW : BBP_ROUTE_LEGACY;
}

static int tc_gba_earlier_cb(void *ctx)
{
	const tc_gba *c = ctx;
	return gba_saveid_earlier_saves(c->rom_path);
}

static bool t3_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	if (!tree_mkdir_p("roms") || !tree_mkdir_p(BBP_OLD_SAVES("gba")) ||
	    !tree_mkdir_p(BBP_OLD_STATES("gba")) || !tree_mkdir_p(BBP_CONFIG_DIR))
		return false;
	gba_cart_id ca, cb;
	if (!sweep_write_gba_rom(T3_ROM, "TWGA", 0x22) || !gba_cart_identify(T3_ROM, &cb)) return false;
	if (!sweep_write_gba_rom(T3_ROM, "TWGA", 0x11) || !gba_cart_identify(T3_ROM, &ca)) return false;
	gba_cart_id *cs[2] = {&ca, &cb};
	for (unsigned i = 0; i < 2; i++) {
		char key[GBA_ID_LEN], hex[65];
		gba_saveid_key(cs[i], key);
		bbp_owner_hex(cs[i]->digest, hex);
		memset(&games[i], 0, sizeof games[i]);
		games[i].tag = i == 0 ? 'A' : 'B';
		snprintf(games[i].name, sizeof games[i].name, "TwoAdv (%c)", games[i].tag);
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
	sh->a_versions = (uint8_t)(1u << 0);
	return true;
}

static bool t3_run_a(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	(void)games; (void)sh;
	tc_gba c = {.rom_path = T3_ROM};
	char f[512] = {0};
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	bool ok = tc_gba_route_cb(f, &c) == BBP_ROUTE_NEW;
	bbp_session_end();
	return ok;
}

static bool t3_prep_b(const sweep_game_desc games[SWEEP_MAX_GAMES])
{
	(void)games;
	return sweep_write_gba_rom(T3_ROM, "TWGA", 0x22);
}

static bool t3_run_b(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	(void)games; (void)sh;
	tc_gba c = {.rom_path = T3_ROM};
	char f[512] = {0};
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	bool ok = tc_gba_route_cb(f, &c) == BBP_ROUTE_NEW;
	bbp_session_end();
	return ok;
}

static bool t3_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)games; (void)cut;
	memset(out, 0, sizeof *out);
	out->ngames = 2;
	out->allow_rev_adoption = true;
	bool run_b = (order == 0);
	if (!sweep_write_gba_rom(T3_ROM, "TWGA", run_b ? 0x22 : 0x11)) return false;
	unsigned act = run_b ? 1u : 0u, inact = run_b ? 0u : 1u;
	out->games[inact].route_rc = BBP_ROUTE_BLOCKED;
	out->games[inact].expect_this_game_blocked = true;
	out->games[inact].end_state = END_NONE;

	/* For Rev B: if B already has a clean folder (published when Rev A had not yet written .rom-owner),
	 * or if Rev A has not yet written .rom-owner, B has no battery to adopt (Rev A keeps its own!). */
	char dummy_path[512], b_live[512] = {0};
	gba_cart_id prev_cart;
	bool b_has_live = sweep_find_live_folder(".", TC_GBA_SYS, &games[1], b_live);
	bool b_has_tx = sweep_owner_has_committed_tx(".", TC_GBA_SYS, &games[1]);
	bool had_a_rec = (gba_saveid_path_owner(T3_ROM, dummy_path, &prev_cart) == 1 && dummy_path[0] &&
	                  memcmp(prev_cart.digest, games[0].owner_rec, 32) == 0);
	bool expect_bat = !run_b || (had_a_rec && !b_has_live && !b_has_tx);
	if (run_b && !expect_bat) out->skip_i1_for_game[1] = true;

	tc_gba ctx = {.rom_path = T3_ROM};
	gba_cart_id id;
	if (!gba_cart_identify(T3_ROM, &id)) return false;
	gba_saveid_key(&id, ctx.key);
	sweep_route_ops ops = {
		.route = tc_gba_route_cb, .earlier_saves = tc_gba_earlier_cb,
		.system_id = GBA_SYSTEM_ID, .key = ctx.key,
		.expected_game_tag = 'A', .expect_battery = expect_bat, .ctx = &ctx
	};
	sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[act]);
	if (run_b && !expect_bat && out->games[1].route_rc == BBP_ROUTE_NEW && !out->games[1].has_battery)
		out->games[1].expect_fresh_empty = true;
	return true;
}

static const tc_scenario g_tc_scenarios[] = {
	{"T1", "Two-cut S1 colliding display title/tag NES", 2, t1_setup, t1_run_a, NULL, t1_run_b, t1_restart},
	{"T2", "Two-cut S2 NES shared 32-bit key (reaches NEW-REPRO-1a)", 2, t2_setup, t2_run_a, NULL, t2_run_b, t2_restart},
	{"T3", "Two-cut S3 GBA rev A -> rev B at same ROM path", 2, t3_setup, t3_run_a, t3_prep_b, t3_run_b, t3_restart},
};

static bool tc_match_filter(const char *filter, const char *id)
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

static void add_unique_j(unsigned long *arr, unsigned *n, unsigned cap, unsigned long val, unsigned long max_j)
{
	if (val == 0 || val > max_j || *n >= cap) return;
	for (unsigned k = 0; k < *n; k++) if (arr[k] == val) return;
	arr[(*n)++] = val;
}

/* Extract B's commit boundaries from B's logged mutating calls:
 * before claim (.owner), before C (-build -> -next), after C, after R1 (/Whole/), after R2 (-next -> live). */
static unsigned collect_b_cuts(const fs_call_meta *log, unsigned nlog, bool full, uint64_t *rng,
	unsigned long out[16], unsigned *nbnd_out, unsigned *nrnd_out)
{
	unsigned n = 0;
	for (unsigned k = 0; k < nlog; k++) {
		unsigned long ord = log[k].ord;
		if (log[k].is_claim && (!strcmp(log[k].op, "open") || !strcmp(log[k].op, "fopen")))
			add_unique_j(out, &n, 16, ord, nlog);       /* before claim write */
		if (log[k].is_commit_c) {
			add_unique_j(out, &n, 16, ord, nlog);       /* before C */
			add_unique_j(out, &n, 16, ord + 1, nlog);   /* after C */
		}
		if (log[k].is_r1) add_unique_j(out, &n, 16, ord + 1, nlog);   /* after R1 */
		if (log[k].is_r2) add_unique_j(out, &n, 16, ord + 1, nlog);   /* after R2 */
	}
	if (n == 0 && nlog > 0) add_unique_j(out, &n, 16, nlog, nlog);
	unsigned nbnd = n;
	unsigned want_rnd = full ? 2u : 1u;
	unsigned added_rnd = 0;
	for (unsigned tries = 0; tries < 8 && added_rnd < want_rnd && nlog > 0; tries++) {
		unsigned long r = 1ul + (unsigned long)(xorshift64(rng) % nlog);
		unsigned prev = n;
		add_unique_j(out, &n, 16, r, nlog);
		if (n > prev) added_rnd++;
	}
	*nbnd_out += nbnd;
	*nrnd_out += added_rnd;
	return n;
}

static bool pick_a_i(const extra_sweep_opts *opts, const fs_call_meta *log, unsigned idx, unsigned nlog)
{
	if (opts->full) return true;
	if (log[idx].is_claim || log[idx].is_commit_c || log[idx].is_r1 || log[idx].is_r2) return true;
	if (idx > 0 && (log[idx - 1].is_claim || log[idx - 1].is_commit_c)) return true;
	return (idx % 10u == 0u) || (idx + 1u == nlog);
}

static bool run_cut_fn(const char *dir, uint64_t epoch, bool (*fn)(const sweep_game_desc *, fs_cut_shared *),
	const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh, unsigned long cut_at,
	fs_call_meta *log, unsigned *log_len)
{
	pid_t pid = fork();
	if (pid < 0) return false;
	if (pid == 0) {
		if (chdir(dir) != 0) _exit(91);
		sweep_set_id_epoch(epoch);
		sweep_install_hooks();
		if (log) fs_cut_set_log(log, FS_LOG_MAX, log_len);
		fs_cut_arm(sh, cut_at);
		bool ok = fn(games, sh);
		fs_cut_disarm();
		_exit(ok ? 0 : 92);
	}
	int st = 0;
	if (waitpid(pid, &st, 0) != pid || !WIFEXITED(st)) return false;
	if (cut_at == 0) return WEXITSTATUS(st) == 0;
	return WEXITSTATUS(st) == FS_CUT_EXIT;
}

bool run_twocut_sweep(const extra_sweep_opts *opts, const char *work_root, extra_sweep_totals *totals)
{
	fs_cut_shared *sh = mmap(NULL, sizeof *sh, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	restart_outcome *ro = mmap(NULL, sizeof *ro, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	sweep_game_desc *sg = mmap(NULL, sizeof(sweep_game_desc) * SWEEP_MAX_GAMES, PROT_READ | PROT_WRITE,
		MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	fs_call_meta *log_a = mmap(NULL, sizeof(fs_call_meta) * FS_LOG_MAX, PROT_READ | PROT_WRITE,
		MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	fs_call_meta *log_b = mmap(NULL, sizeof(fs_call_meta) * FS_LOG_MAX, PROT_READ | PROT_WRITE,
		MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	unsigned *len_a = mmap(NULL, sizeof *len_a, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	unsigned *len_b = mmap(NULL, sizeof *len_b, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	if (sh == MAP_FAILED || ro == MAP_FAILED || sg == MAP_FAILED ||
	    log_a == MAP_FAILED || log_b == MAP_FAILED || len_a == MAP_FAILED || len_b == MAP_FAILED)
		return false;

	bool all_ok = true;
	uint64_t rng = TC_SEED;
	unsigned nsc = (unsigned)(sizeof g_tc_scenarios / sizeof g_tc_scenarios[0]);

	for (unsigned s = 0; s < nsc; s++) {
		const tc_scenario *sc = &g_tc_scenarios[s];
		if (!tc_match_filter(opts->scenario_filter, sc->id)) continue;
		totals->scenarios++;

		char base_dir[1024], ca_dir[1024], cb_dir[1024], run_dir[1024];
		snprintf(base_dir, sizeof base_dir, "%s/%s-base", work_root, sc->id);
		snprintf(ca_dir, sizeof ca_dir, "%s/%s-cutA", work_root, sc->id);
		snprintf(cb_dir, sizeof cb_dir, "%s/%s-cutB", work_root, sc->id);
		snprintf(run_dir, sizeof run_dir, "%s/%s-run", work_root, sc->id);
		(void)tree_rm_under(work_root, base_dir);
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
			fprintf(stderr, "ERROR: twocut setup failed for %s\n", sc->id);
			all_ok = false; break;
		}
		sweep_game_desc games[SWEEP_MAX_GAMES];
		memcpy(games, sg, sizeof games);
		fs_cut_shared init_sh = *sh;

		/* Count A's mutating ops. */
		if (!tree_rm_under(work_root, ca_dir) || !tree_copy(base_dir, ca_dir)) { all_ok = false; break; }
		*len_a = 0;
		*sh = init_sh;
		if (!run_cut_fn(ca_dir, 0x2000000000000000ull, sc->run_a, games, sh, 0, log_a, len_a)) {
			fprintf(stderr, "ERROR: twocut A count failed for %s\n", sc->id);
			all_ok = false; break;
		}
		(void)tree_rm_under(work_root, ca_dir);

		unsigned na = *len_a;
		unsigned long lo = opts->cut_from > 0 ? opts->cut_from : 1;
		unsigned long hi = (opts->cut_to > 0 && opts->cut_to < na) ? opts->cut_to : na;
		unsigned long sc_cases = 0, sc_viols = 0;
		unsigned nbnd = 0, nrnd = 0;
		double t0 = mono_sec();

		for (unsigned ia = 0; ia < na; ia++) {
			unsigned long i = log_a[ia].ord;
			if (i < lo || i > hi) continue;
			if (!pick_a_i(opts, log_a, ia, na)) continue;

			if (!tree_rm_under(work_root, ca_dir) || !tree_copy(base_dir, ca_dir)) { all_ok = false; break; }
			*sh = init_sh;
			if (!run_cut_fn(ca_dir, 0x2000000000000000ull, sc->run_a, games, sh, i, NULL, NULL)) {
				(void)tree_rm_under(work_root, ca_dir); continue;
			}
			char call_a[160];
			snprintf(call_a, sizeof call_a, "%.159s", sh->call_desc);
			if (sc->prep_b) {
				pid_t pp = fork();
				if (pp == 0) { if (chdir(ca_dir) != 0) _exit(1); _exit(sc->prep_b(games) ? 0 : 2); }
				int pst = 0;
				(void)waitpid(pp, &pst, 0);
			}

			/* Count B's ops on cut-i card to locate B's exact commit boundaries. */
			if (!tree_rm_under(work_root, cb_dir) || !tree_copy(ca_dir, cb_dir)) { all_ok = false; break; }
			*len_b = 0;
			*sh = init_sh;
			(void)run_cut_fn(cb_dir, 0x3000000000000000ull, sc->run_b, games, sh, 0, log_b, len_b);
			(void)tree_rm_under(work_root, cb_dir);

			unsigned long js[16];
			unsigned nj = collect_b_cuts(log_b, *len_b, opts->full, &rng, js, &nbnd, &nrnd);

			for (unsigned jb = 0; jb < nj; jb++) {
				unsigned long j = js[jb];
				if (!tree_rm_under(work_root, cb_dir) || !tree_copy(ca_dir, cb_dir)) { all_ok = false; break; }
				*sh = init_sh;
				if (!run_cut_fn(cb_dir, 0x3000000000000000ull, sc->run_b, games, sh, j, NULL, NULL)) {
					(void)tree_rm_under(work_root, cb_dir); continue;
				}
				char call_b[160];
				snprintf(call_b, sizeof call_b, "%.159s", sh->call_desc);

				for (int ord = 0; ord < 2; ord++) {
					sc_cases++;
					if (!tree_rm_under(work_root, run_dir) || !tree_copy(cb_dir, run_dir)) { all_ok = false; break; }
					memset(ro, 0, sizeof *ro);
					pid_t rpid = fork();
					if (rpid == 0) {
						if (chdir(run_dir) != 0) _exit(93);
						sweep_set_id_epoch(0x5000000000000000ull);
						sweep_install_hooks();
						_exit(sc->restart(games, sh, ord, ro) ? 0 : 94);
					}
					int rst = 0;
					bool rok = (waitpid(rpid, &rst, 0) == rpid && WIFEXITED(rst) && WEXITSTATUS(rst) == 0);
					tree_snap snap_after = {0};
					if (rok && tree_snap_take(run_dir, &snap_after)) {
						invariant_verdict v = check_invariants(run_dir, games, sc->ngames, sh, ro, &snap_after, NULL, NULL);
						tree_snap_free(&snap_after);
						if (!v.ok) {
							sc_viols++;
							fprintf(stderr, "FAIL twocut=%s i=%lu j=%lu order=%s callA=%s callB=%s\n  invariant=%s: %s\n",
								sc->id, i, j, ord ? "B-then-A" : "A-then-B", call_a, call_b, v.which, v.detail);
							if (!opts->keep_going) { all_ok = false; (void)tree_rm_under(work_root, run_dir); goto sc_end; }
						}
					} else {
						sc_viols++;
						fprintf(stderr, "FAIL twocut=%s i=%lu j=%lu order=%s: restart crashed\n",
							sc->id, i, j, ord ? "B-then-A" : "A-then-B");
						if (!opts->keep_going) { all_ok = false; (void)tree_rm_under(work_root, run_dir); goto sc_end; }
					}
					(void)tree_rm_under(work_root, run_dir);
				}
				(void)tree_rm_under(work_root, cb_dir);
			}
			(void)tree_rm_under(work_root, ca_dir);
		}
sc_end:
		(void)tree_rm_under(work_root, ca_dir);
		(void)tree_rm_under(work_root, cb_dir);
		(void)tree_rm_under(work_root, run_dir);
		(void)tree_rm_under(work_root, base_dir);
		totals->cases += sc_cases;
		totals->violations += sc_viols;
		printf("route-sweep %s: a_ops=%u range=%lu..%lu mode=%s boundaries=%u random=%u seed=0x%llx cases=%lu violations=%lu time=%.2fs\n",
			sc->id, na, lo, hi, opts->full ? "2CUT-FULL" : "2CUT-QUICK", nbnd, nrnd,
			(unsigned long long)TC_SEED, sc_cases, sc_viols, mono_sec() - t0);
		fflush(stdout);
		if (sc_viols > 0 && !opts->keep_going) { all_ok = false; break; }
	}

	munmap(sh, sizeof *sh); munmap(ro, sizeof *ro); munmap(sg, sizeof(sweep_game_desc) * SWEEP_MAX_GAMES);
	munmap(log_a, sizeof(fs_call_meta) * FS_LOG_MAX); munmap(log_b, sizeof(fs_call_meta) * FS_LOG_MAX);
	munmap(len_a, sizeof *len_a); munmap(len_b, sizeof *len_b);
	return all_ok && totals->violations == 0;
}
