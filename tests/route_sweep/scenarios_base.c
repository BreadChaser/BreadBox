#define _GNU_SOURCE
#include "sweep.h"
#include "../common/fat_card.h"
#include "bb_gen.h"
#include "bb_move.h"
#include "bb_paths.h"
#include "bb_progress_owner.h"
#include "nes_progress.h"
#include <dirent.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

void log_printf(const char *format, ...) { (void)format; }

static uint64_t g_id_epoch = 0x3000000000000000ull;
static long long g_now_epoch = 1764800000ll;
static uint64_t g_id_counter;
static long long g_now_counter;
static time_t g_wall_time = 1764800000;

/* Route code also reads time() directly, including when dating GBA cartridge hints.
 * Give each replay the counting run's clock, with ticks only where the scenario asks. */
time_t __wrap_time(time_t *out)
{
	if (out) *out = g_wall_time;
	return g_wall_time;
}

void sweep_tick_wall_clock(void)
{
	g_wall_time++;
}

static uint64_t det_next_id(void)
{
	return g_id_epoch + __atomic_add_fetch(&g_id_counter, 1, __ATOMIC_SEQ_CST);
}

static long long det_now(void)
{
	return g_now_epoch + (long long)__atomic_add_fetch(&g_now_counter, 1, __ATOMIC_SEQ_CST);
}

void sweep_set_id_epoch(uint64_t base)
{
	g_id_epoch = base;
	g_now_epoch = 1764800000ll + (long long)((base >> 56) * 1000ll);
}

void sweep_install_hooks(void)
{
	g_wall_time = (time_t)g_now_epoch;
	__atomic_store_n(&g_id_counter, 0, __ATOMIC_SEQ_CST);
	__atomic_store_n(&g_now_counter, 0, __ATOMIC_SEQ_CST);
	bbg_set_hooks(det_next_id, det_now);
}

static bbm_legacy_choice g_card_answer = BBM_CHOICE_KEEP_CURRENT;
static int g_pick_index = 0;
static bool g_pick_called;
static bool g_pick_hold;
static int g_pick_reason;
static int g_pick_offered;
static unsigned g_notice_counts[4];

static bbm_legacy_choice card_ask(const bbm_legacy_choice_info *info, void *ctx)
{
	(void)info; (void)ctx;
	return g_card_answer;
}

static int card_pick(const bbm_whole_backup *list, int n, bbm_pick_reason why, void *ctx)
{
	(void)list; (void)ctx;
	g_pick_called = true;
	g_pick_hold = (why != BBM_PICK_OPTIONS);
	g_pick_reason = (int)why;
	g_pick_offered = n;
	if (g_pick_index < 0 || g_pick_index >= n) return -1;
	return g_pick_index;
}

static void card_notice(bbm_notice what, void *ctx)
{
	(void)ctx;
	if ((unsigned)what < 4u) g_notice_counts[(unsigned)what]++;
}

void sweep_set_cards(int ask_answer, int pick_index)
{
	static const bbm_cards cards = {
		.ask = card_ask,
		.notice = card_notice,
		.pick_whole = card_pick,
	};
	g_card_answer = (bbm_legacy_choice)ask_answer;
	g_pick_index = pick_index;
	bbm_set_cards(&cards);
}

void sweep_reset_card_trace(void)
{
	g_pick_called = false;
	g_pick_hold = false;
	g_pick_reason = 0;
	g_pick_offered = 0;
	memset(g_notice_counts, 0, sizeof g_notice_counts);
}

bool sweep_pick_was_called(bool *hold_out, int *offered_out)
{
	if (hold_out) *hold_out = g_pick_hold;
	if (offered_out) *offered_out = g_pick_offered;
	return g_pick_called;
}

int sweep_pick_reason(void) { return g_pick_reason; }

unsigned sweep_notice_count(int what)
{
	return (unsigned)what < 4u ? g_notice_counts[(unsigned)what] : 0u;
}

static void capture_card_trace(restart_game_result *res)
{
	memcpy(res->notice_counts, g_notice_counts, sizeof res->notice_counts);
	res->pick_reason = g_pick_reason;
}

static bool verify_alt_pick_in_copy(const sweep_route_ops *ops, int ask_answer, int idx, bool via_earlier)
{
	const char *tmp = getenv("TMPDIR");
	if (!tmp || !*tmp) return false;
	char copy_dir[1024];
	if (snprintf(copy_dir, sizeof copy_dir, "%s/altpick-XXXXXX", tmp) >= (int)sizeof copy_dir ||
	    !mkdtemp(copy_dir))
		return false;
	if (!tree_copy(".", copy_dir)) { (void)tree_rm_under(tmp, copy_dir); return false; }

	pid_t pid = fork();
	if (pid < 0) { (void)tree_rm_under(tmp, copy_dir); return false; }
	if (pid == 0) {
		if (chdir(copy_dir) != 0) _exit(1);
		sweep_set_id_epoch(0x7000000000000000ull + ((uint64_t)(idx + 1) << 32));
		sweep_install_hooks();
		sweep_set_cards(ask_answer, idx);
		char f1[512] = {0}, f2[512] = {0};
		bool ok = true;
		if (via_earlier) ok = (ops->earlier_saves && ops->earlier_saves(ops->ctx) == 1);
		int r1 = ok ? ops->route(f1, ops->ctx) : BBP_ROUTE_BLOCKED;
		bbp_session_end();
		int r2 = (r1 == BBP_ROUTE_NEW) ? ops->route(f2, ops->ctx) : BBP_ROUTE_BLOCKED;
		bbp_session_end();
		restart_game_result chk;
		memset(&chk, 0, sizeof chk);
		if (r1 == BBP_ROUTE_NEW && r2 == BBP_ROUTE_NEW && strcmp(f1, f2) == 0) {
			sweep_inspect_battery(f1, ops->system_id, ops->key, &chk);
			bool bat_ok = !ops->expect_battery ||
				(chk.has_battery && chk.bat_kind == PAY_EXACT &&
				 (chk.bat_game == ops->expected_game_tag ||
				  (ops->allow_unclaimed_payload && chk.bat_game == 'A' && chk.bat_ver == 0)));
			_exit(bat_ok ? 0 : 2);
		}
		_exit(3);
	}
	int st = 0;
	bool ok = (waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
	(void)tree_rm_under(tmp, copy_dir);
	return ok;
}

static void finish_routed_new(const sweep_route_ops *ops, int ask_answer, restart_game_result *res)
{
	sweep_set_cards(ask_answer, 0);
	int r2 = ops->route(res->relaunch_folder, ops->ctx);
	bbp_session_end();
	res->relaunch_ok = (r2 == BBP_ROUTE_NEW && strcmp(res->live_folder, res->relaunch_folder) == 0);
	sweep_inspect_battery(res->live_folder, ops->system_id, ops->key, res);
}

void sweep_launch_and_verify(const sweep_route_ops *ops, int ask_answer, restart_game_result *res)
{
	sweep_reset_card_trace();
	sweep_set_cards(ask_answer, -1); /* Probe with Back (-1) first so any hold exercises Back. */
	res->route_rc = ops->route(res->live_folder, ops->ctx);
	bbp_session_end();

	bool was_hold = false;
	int offered = 0;
	if (sweep_pick_was_called(&was_hold, &offered)) {
		res->back_checked = true;
		res->used_earlier_saves = true;
		res->picks_offered = offered > 0 ? (unsigned)offered : 0;
		capture_card_trace(res);
		if (res->route_rc != BBP_ROUTE_BLOCKED) {
			res->extra_fail = true;
			snprintf(res->extra_detail, sizeof res->extra_detail,
				"hold Back returned route_rc=%d instead of BLOCKED", res->route_rc);
			res->end_state = END_STRANDED;
			return;
		}
		if (offered <= 0) {
			res->end_state = END_HELD_NO_COPY;
			return;
		}
		bool all_ok = true;
		unsigned tested = 0;
		for (int i = 1; i < offered; i++) {
			if (verify_alt_pick_in_copy(ops, ask_answer, i, false)) tested++;
			else all_ok = false;
		}
		sweep_set_cards(ask_answer, 0);
		res->route_rc = ops->route(res->live_folder, ops->ctx);
		bbp_session_end();
		if (res->route_rc == BBP_ROUTE_NEW) {
			finish_routed_new(ops, ask_answer, res);
			if (res->relaunch_ok) tested++;
			else all_ok = false;
		} else {
			all_ok = false;
		}
		capture_card_trace(res);
		res->picks_tested = tested;
		res->earlier_saves_ok = all_ok && (tested == (unsigned)offered);
		res->end_state = res->earlier_saves_ok ? END_HELD_CLEARED : END_STRANDED;
		return;
	}

	if (res->route_rc == BBP_ROUTE_NEW) {
		finish_routed_new(ops, ask_answer, res);
		capture_card_trace(res);
		res->end_state = res->relaunch_ok ? END_LAUNCHED : END_STRANDED;
		return;
	}

	if (res->route_rc == BBP_ROUTE_BLOCKED && ops->earlier_saves && !res->expect_this_game_blocked) {
		sweep_reset_card_trace();
		sweep_set_cards(ask_answer, -1);
		int er = ops->earlier_saves(ops->ctx);
		if (sweep_pick_was_called(&was_hold, &offered)) {
			res->back_checked = true;
			res->used_earlier_saves = true;
			res->picks_offered = offered > 0 ? (unsigned)offered : 0;
			if (er != 0 || offered <= 0) {
				res->end_state = offered <= 0 ? END_HELD_NO_COPY : END_STRANDED;
				return;
			}
			bool all_ok = true;
			unsigned tested = 0;
			for (int i = 1; i < offered; i++) {
				if (verify_alt_pick_in_copy(ops, ask_answer, i, true)) tested++;
				else all_ok = false;
			}
			sweep_set_cards(ask_answer, 0);
			bool restored = (ops->earlier_saves(ops->ctx) == 1);
			if (restored) {
				res->route_rc = ops->route(res->live_folder, ops->ctx);
				bbp_session_end();
				if (res->route_rc == BBP_ROUTE_NEW) {
					finish_routed_new(ops, ask_answer, res);
					if (res->relaunch_ok) tested++;
					else all_ok = false;
				} else {
					all_ok = false;
				}
			} else {
				all_ok = false;
			}
			res->picks_tested = tested;
			res->earlier_saves_ok = all_ok && (tested == (unsigned)offered);
			res->end_state = res->earlier_saves_ok ? END_HELD_CLEARED : END_STRANDED;
			return;
		}
	}

	res->end_state = res->expect_this_game_blocked ? END_REFUSED_FOREIGN : END_STRANDED;
}

bool sweep_snap_released(const char *card_root, tree_snap *out)
{
	static const char *const subs[] = {"saves", "states", "config", "games", "cheats"};
	char lower[1024], upper[1024];
	snprintf(lower, sizeof lower, "%s/" BBP_ROOT "/saves", card_root);
	snprintf(upper, sizeof upper, "%s/" BBP_ROOT "/Saves", card_root);
	const bool shared = test_one_folder(lower, upper);   /* FAT: the released saves also hold the new layout */
	memset(out, 0, sizeof *out);
	for (unsigned i = 0; i < sizeof subs / sizeof subs[0]; i++) {
		char dir[1024];
		snprintf(dir, sizeof dir, "%s/" BBP_ROOT "/%s", card_root, subs[i]);
		tree_snap part;
		if (!tree_snap_take(dir, &part)) {
			tree_snap_free(out);
			return false;
		}
		for (unsigned j = 0; j < part.count; j++) {
			tree_entry e = part.items[j];
			if (shared && i == 0 && test_new_layout_entry(e.rel)) continue;
			char prefixed[SWEEP_SNAP_PATH];
			snprintf(prefixed, sizeof prefixed, "%s/%.480s", subs[i], e.rel);
			memcpy(e.rel, prefixed, sizeof e.rel);
			if (out->count == out->cap) {
				unsigned next = out->cap ? out->cap * 2 : 32;
				tree_entry *p = realloc(out->items, (size_t)next * sizeof *p);
				if (!p) { tree_snap_free(&part); tree_snap_free(out); return false; }
				out->items = p;
				out->cap = next;
			}
			out->items[out->count++] = e;
		}
		tree_snap_free(&part);
	}
	return true;
}

bool sweep_find_live_folder(const char *card_root, const char *system_folder,
	const sweep_game_desc *g, char out[512])
{
	out[0] = 0;
	char sys_dir[1024];
	snprintf(sys_dir, sizeof sys_dir, "%s/" BB_PROGRESS_ROOT "/%s", card_root, system_folder);
	DIR *d = opendir(sys_dir);
	if (!d) return false;
	bool found = false;
	for (struct dirent *e; (e = readdir(d));) {
		if (e->d_name[0] == '.') continue;
		char rec_path[1536];
		snprintf(rec_path, sizeof rec_path, "%s/%s/" BBG_OWNER_RECORD, sys_dir, e->d_name);
		unsigned char *buf = NULL;
		size_t len = 0;
		if (tree_read_file(rec_path, &buf, &len)) {
			bool match = (len == g->owner_rec_len && memcmp(buf, g->owner_rec, len) == 0);
			free(buf);
			if (match) {
				snprintf(out, 512, "%s/%s/%s", BB_PROGRESS_ROOT, system_folder, e->d_name);
				found = true;
				break;
			}
		}
	}
	closedir(d);
	return found;
}

bool sweep_owner_has_committed_tx(const char *card_root, const char *system_folder,
	const sweep_game_desc *g)
{
	char sys_dir[1024], prefix[40];
	snprintf(sys_dir, sizeof sys_dir, "%s/" BB_PROGRESS_ROOT "/%s", card_root, system_folder);
	snprintf(prefix, sizeof prefix, ".gen-%s-", g->owner_hex16);
	size_t pl = strlen(prefix);
	DIR *d = opendir(sys_dir);
	if (!d) return false;
	bool found = false;
	for (struct dirent *e; (e = readdir(d));) {
		size_t nl = strlen(e->d_name);
		if (strncmp(e->d_name, prefix, pl) == 0 && nl > 5 && strcmp(e->d_name + nl - 5, "-next") == 0) {
			found = true;
			break;
		}
	}
	closedir(d);
	return found;
}

static bool sweep_battery_path(const char *folder, const char *system_id, const char *key,
	char *out, size_t cap)
{
	bbp_game g = {.system = system_id, .key = key, .progress_dir = folder};
	int n = bbp_path(out, cap, BBP_BATTERY, &g, 0, NULL);
	return n > 0 && (size_t)n < cap;
}

bool sweep_slot_has_any_sav(const char *folder)
{
	if (!folder || !folder[0]) return false;
	char slot[600];
	snprintf(slot, sizeof slot, "%s/Slot 1", folder);
	DIR *d = opendir(slot);
	if (!d) return false;
	bool found = false;
	for (struct dirent *e; !found && (e = readdir(d));) {
		size_t n = strlen(e->d_name);
		if (n > 4 && strcasecmp(e->d_name + n - 4, ".sav") == 0) found = true;
	}
	closedir(d);
	return found;
}

void sweep_inspect_battery(const char *folder, const char *system_id, const char *key,
	restart_game_result *res)
{
	char bat[640];
	unsigned char *buf = NULL;
	size_t len = 0;
	res->has_battery = false;
	res->has_any_sav = sweep_slot_has_any_sav(folder);
	res->bat_kind = PAY_NONE;
	res->bat_game = 0;
	res->bat_ver = 0;
	if (!sweep_battery_path(folder, system_id, key, bat, sizeof bat)) return;
	if (!tree_read_file(bat, &buf, &len)) return;
	res->has_battery = true;
	res->bat_kind = sweep_payload_check(buf, len, &res->bat_game, &res->bat_ver);
	free(buf);
}

bool sweep_snap_game_dirs(const char *live_folder, const char *backup_rel,
	tree_snap *live_out, tree_snap *whole_out)
{
	memset(live_out, 0, sizeof *live_out);
	memset(whole_out, 0, sizeof *whole_out);
	if (live_folder && live_folder[0] && !tree_snap_take(live_folder, live_out)) return false;
	if (backup_rel && backup_rel[0]) {
		char wdir[512];
		snprintf(wdir, sizeof wdir, "%s/Whole", backup_rel);
		if (!tree_snap_take(wdir, whole_out)) { tree_snap_free(live_out); return false; }
	}
	return true;
}

bool sweep_write_payload(const char *path, char tag, uint8_t ver, bool bump_mtime)
{
	unsigned char buf[SWEEP_PAY_BYTES];
	sweep_payload_fill(buf, sizeof buf, tag, ver);
	return tree_write_file(path, buf, sizeof buf, bump_mtime);
}

void sweep_fill_owner_hex16(const void *rec, size_t len, char out[17])
{
	uint32_t c = (uint32_t)crc32(0, rec, (uInt)len);
	uint64_t h = 14695981039346656037ull;
	const unsigned char *p = rec;
	for (size_t i = 0; i < len; i++) h = (h ^ p[i]) * 1099511628211ull;
	char tag[64];
	snprintf(tag, sizeof tag, "game-%08x-%016llx", (unsigned)c, (unsigned long long)h);
	uint64_t oh = 14695981039346656037ull;
	for (const unsigned char *q = (const unsigned char *)tag; *q; q++) oh = (oh ^ *q) * 1099511628211ull;
	snprintf(out, 17, "%016llx", (unsigned long long)oh);
}

/* ============================================================================
 * S5: One healthy game alone (NES production route baseline)
 * ============================================================================ */
typedef struct {
	bb_content_id cart, leg;
	bb_nes_owner own;
	const char *title;
} s5_ctx;

static void s5_init_ctx(s5_ctx *c)
{
	memset(c, 0, sizeof *c);
	c->cart.crc = 0x11111111u;
	snprintf(c->cart.key, sizeof c->cart.key, "NES-CART-11111111");
	c->leg.crc = 0x11110001u;
	snprintf(c->leg.key, sizeof c->leg.key, "NES-11110001");
	memcpy(c->own.magic, BB_NES_OWNER_MAGIC, sizeof c->own.magic);
	for (unsigned i = 0; i < sizeof c->own.digest; i++)
		c->own.digest[i] = (unsigned char)(11u * 31u + i * 3u + 7u);
	c->own.crc = (uint32_t)crc32(0, c->own.digest, sizeof c->own.digest);
	c->title = "Solo Quest";
}

static int s5_route_cb(char folder[512], void *ctx)
{
	const s5_ctx *c = ctx;
	return bb_nes_progress_route(folder, &c->cart, &c->leg, NULL, c->title, &c->own, true);
}

static int s5_earlier_cb(void *ctx)
{
	const s5_ctx *c = ctx;
	return bb_nes_earlier_saves(&c->cart, &c->leg, &c->own, c->title);
}

static bool s5_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	s5_ctx c;
	s5_init_ctx(&c);
	char hex[65];
	bbp_owner_hex(c.own.digest, hex);

	memset(&games[0], 0, sizeof games[0]);
	games[0].tag = 'A';
	snprintf(games[0].name, sizeof games[0].name, "%s", c.title);
	memcpy(games[0].owner_rec, &c.own, sizeof c.own);
	games[0].owner_rec_len = sizeof c.own;
	sweep_fill_owner_hex16(&c.own, sizeof c.own, games[0].owner_hex16);
	snprintf(games[0].backup_rel, sizeof games[0].backup_rel, "%s/nes-%s-1", BBP_PROGRESS_BACKUPS_DIR, hex);
	snprintf(games[0].loose_rel, sizeof games[0].loose_rel, "%s/%s.sav", BBP_OLD_SAVES("nes"), c.cart.key);
	games[0].expect_battery = true;

	if (!tree_mkdir_p(BBP_OLD_SAVES("nes")) || !tree_mkdir_p(BBP_OLD_STATES("nes"))) return false;
	if (!sweep_write_payload(games[0].loose_rel, 'A', 0, true)) return false;

	sh->a_versions = (uint8_t)(1u << 0);
	sh->a_newest = 0;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S5:init");
	return true;
}

static bool s5_run_script(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	s5_ctx c;
	s5_init_ctx(&c);
	char folder[512] = {0};

	sh->stage = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S5:Op1:first_move");
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (bb_nes_progress_route(folder, &c.cart, &c.leg, NULL, c.title, &c.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();

	fs_cut_pause();
	fs_cut_settle();
	if (!sweep_write_payload(games[0].loose_rel, 'A', 1, true)) return false;
	sh->stage = 2;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S5:Op2:keep");
	sh->a_versions = (uint8_t)((1u << 0) | (1u << 1));
	sh->a_newest = 1;
	sh->keep_active = true;
	fs_cut_resume();

	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (bb_nes_progress_route(folder, &c.cart, &c.leg, NULL, c.title, &c.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();

	fs_cut_pause();
	fs_cut_settle();
	sh->keep_active = false;
	if (!sweep_write_payload(games[0].loose_rel, 'A', 2, true)) return false;
	sh->stage = 3;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S5:Op3:use_older");
	sh->a_versions = (uint8_t)((1u << 0) | (1u << 2));
	sh->a_newest = 2;
	fs_cut_resume();

	sweep_set_cards(BBM_CHOICE_USE_OLDER, 0);
	if (bb_nes_progress_route(folder, &c.cart, &c.leg, NULL, c.title, &c.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();

	sh->stage = 4;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S5:Op4:earlier_saves");
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (bb_nes_earlier_saves(&c.cart, &c.leg, &c.own, c.title) != 1) return false;

	sh->stage = 5;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S5:Op5:batch");
	bbm_batch_cache_begin();
	bb_move_plan plan = {0};
	(void)bb_nes_plan_route(&c.cart, &c.leg, NULL, &c.own, &plan);
	if (bb_nes_progress_route_as(folder, &c.cart, &c.leg, NULL, c.title, &c.own, true, true) != BBP_ROUTE_NEW) {
		bbm_batch_cache_end();
		return false;
	}
	bbm_batch_cache_end();

	sh->stage = 6;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S5:Op6:relaunch");
	if (bb_nes_progress_route(folder, &c.cart, &c.leg, NULL, c.title, &c.own, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();
	return true;
}

static bool s5_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	(void)games; (void)order;
	memset(out, 0, sizeof *out);
	out->ngames = 1;

	s5_ctx c;
	s5_init_ctx(&c);
	tree_snap rel_before = {0}, rel_after = {0};
	if (cut->keep_active) {
		out->released_i4_checked = true;
		if (!sweep_snap_released(".", &rel_before)) return false;
	}

	sweep_route_ops ops = {
		.route = s5_route_cb, .earlier_saves = s5_earlier_cb,
		.system_id = "nes", .key = c.cart.key,
		.expected_game_tag = 'A', .expect_battery = true, .ctx = &c
	};
	sweep_launch_and_verify(&ops, BBM_CHOICE_KEEP_CURRENT, &out->games[0]);

	if (cut->keep_active) {
		if (!sweep_snap_released(".", &rel_after)) { tree_snap_free(&rel_before); return false; }
		if (!tree_snap_equal(&rel_before, &rel_after)) {
			out->released_i4_violated = true;
			snprintf(out->released_i4_detail, sizeof out->released_i4_detail,
				"S5 released tree changed during Keep restart");
		}
		tree_snap_free(&rel_before);
		tree_snap_free(&rel_after);
	}
	return true;
}

/* ============================================================================
 * S1: Two games with the same display title and colliding folder name
 * ============================================================================ */
typedef struct {
	unsigned char rec[36];
	char owner_hex[65];
	bbp_game old;
	bbp_cartridge_owner check;
	bbm_game move;
	bbp_folder_owner spec;
} twin_ctx;

static bbp_legacy_result twin_check_legacy(void *ctx)
{
	const twin_ctx *t = ctx;
	return bbp_legacy_progress(&t->old, 1);
}

static void build_twin(twin_ctx *t, unsigned char seed, const char *loose_key, bool batch)
{
	memset(t, 0, sizeof *t);
	for (unsigned i = 0; i < 32; i++) t->rec[i] = (unsigned char)(seed * 41u + i * 7u + 3u);
	uint32_t c = (uint32_t)crc32(0, t->rec, 32);
	memcpy(t->rec + 32, &c, 4);
	bbp_owner_hex(t->rec, t->owner_hex);
	t->old = (bbp_game){.system = "gba", .key = loose_key};
	t->check = (bbp_cartridge_owner){.record = t->rec, .marker_bytes = 0};
	t->move = (bbm_game){.old = &t->old, .dest_history_key = t->owner_hex, .settings_in_config = true};
	t->spec = (bbp_folder_owner){
		.system_folder = "Game Boy Advance", .title = "Twin Star", .tag = "TWIN-0001",
		.owner_record = t->rec, .owner_bytes = sizeof t->rec,
		.verify = bbp_verify_cartridge_owner, .context = &t->check,
		.move = &t->move, .batch = batch,
	};
}

static int twin_route_cb(char folder[512], void *ctx)
{
	twin_ctx *t = ctx;
	return bbp_route_game_folder(folder, 512, &t->spec, twin_check_legacy, t, true);
}

static int twin_earlier_cb(void *ctx)
{
	twin_ctx *t = ctx;
	return bbp_earlier_saves(&t->spec);
}

static bool s1_setup(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	static const char *const keys[2] = {"gba-twin-a", "gba-twin-b"};
	static const unsigned char seeds[2] = {21, 22};
	static const char tags[2] = {'A', 'B'};

	if (!tree_mkdir_p(BBP_OLD_SAVES("gba")) || !tree_mkdir_p(BBP_OLD_STATES("gba"))) return false;
	for (unsigned i = 0; i < 2; i++) {
		twin_ctx t;
		build_twin(&t, seeds[i], keys[i], false);
		memset(&games[i], 0, sizeof games[i]);
		games[i].tag = tags[i];
		snprintf(games[i].name, sizeof games[i].name, "Twin Star (%c)", tags[i]);
		memcpy(games[i].owner_rec, t.rec, sizeof t.rec);
		games[i].owner_rec_len = sizeof t.rec;
		sweep_fill_owner_hex16(t.rec, sizeof t.rec, games[i].owner_hex16);
		snprintf(games[i].backup_rel, sizeof games[i].backup_rel, "%s/gba-%s-1",
			BBP_PROGRESS_BACKUPS_DIR, t.owner_hex);
		snprintf(games[i].loose_rel, sizeof games[i].loose_rel, "%s/%s.sav", BBP_OLD_SAVES("gba"), keys[i]);
		games[i].expect_battery = true;
		if (!sweep_write_payload(games[i].loose_rel, tags[i], 0, true)) return false;
	}
	sh->a_versions = (uint8_t)(1u << 0);
	sh->a_newest = 0;
	sh->b_versions = (uint8_t)(1u << 0);
	sh->b_newest = 0;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S1:init");
	return true;
}

static bool s1_run_script(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	twin_ctx ta, tb;
	build_twin(&ta, 21, "gba-twin-a", false);
	build_twin(&tb, 22, "gba-twin-b", false);
	char fa[512] = {0}, fb[512] = {0};

	sh->stage = 1;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S1:Op1:A_first_move");
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (bbp_route_game_folder(fa, sizeof fa, &ta.spec, twin_check_legacy, &ta, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();

	fs_cut_pause();
	fs_cut_settle();
	if (!sweep_write_payload(games[0].loose_rel, 'A', 1, true)) return false;
	sh->stage = 2;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S1:Op2:A_keep");
	sh->a_versions = (uint8_t)((1u << 0) | (1u << 1));
	sh->a_newest = 1;
	sh->keep_active = true;
	fs_cut_resume();

	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (bbp_route_game_folder(fa, sizeof fa, &ta.spec, twin_check_legacy, &ta, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();

	fs_cut_pause();
	fs_cut_settle();
	sh->keep_active = false;
	if (!sweep_write_payload(games[0].loose_rel, 'A', 2, true)) return false;
	sh->stage = 3;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S1:Op3:A_use_older");
	sh->a_versions = (uint8_t)((1u << 0) | (1u << 2));
	sh->a_newest = 2;
	fs_cut_resume();

	sweep_set_cards(BBM_CHOICE_USE_OLDER, 0);
	if (bbp_route_game_folder(fa, sizeof fa, &ta.spec, twin_check_legacy, &ta, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();

	sh->stage = 4;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S1:Op4:A_earlier_saves");
	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (bbp_earlier_saves(&ta.spec) != 1) return false;

	sh->stage = 5;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S1:Op5:B_first_move");
	if (bbp_route_game_folder(fb, sizeof fb, &tb.spec, twin_check_legacy, &tb, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();
	sh->b_settled = true;

	fs_cut_pause();
	fs_cut_settle();
	if (!sweep_write_payload(games[1].loose_rel, 'B', 1, true)) return false;
	sh->stage = 6;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S1:Op6:B_keep");
	sh->b_versions = (uint8_t)((1u << 0) | (1u << 1));
	sh->b_newest = 1;
	sh->keep_active = true;
	fs_cut_resume();

	sweep_set_cards(BBM_CHOICE_KEEP_CURRENT, 0);
	if (bbp_route_game_folder(fb, sizeof fb, &tb.spec, twin_check_legacy, &tb, true) != BBP_ROUTE_NEW) return false;
	bbp_session_end();

	fs_cut_pause();
	sh->keep_active = false;
	sh->stage = 7;
	snprintf(sh->stage_name, sizeof sh->stage_name, "S1:Op7:batch");
	fs_cut_resume();

	twin_ctx ta_b, tb_b;
	build_twin(&ta_b, 21, "gba-twin-a", true);
	build_twin(&tb_b, 22, "gba-twin-b", true);
	bbm_batch_cache_begin();
	bb_move_plan pa = {0}, pb = {0};
	(void)bbm_plan_route(&ta_b.spec, twin_check_legacy, &ta_b, &pa);
	(void)bbm_plan_route(&tb_b.spec, twin_check_legacy, &tb_b, &pb);
	if (bbp_route_game_folder(fa, sizeof fa, &ta_b.spec, twin_check_legacy, &ta_b, true) != BBP_ROUTE_NEW) {
		bbm_batch_cache_end(); return false;
	}
	if (bbp_route_game_folder(fb, sizeof fb, &tb_b.spec, twin_check_legacy, &tb_b, true) != BBP_ROUTE_NEW) {
		bbm_batch_cache_end(); return false;
	}
	bbm_batch_cache_end();
	return true;
}

static bool s1_restart(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	memset(out, 0, sizeof *out);
	out->ngames = 2;

	twin_ctx t[2];
	build_twin(&t[0], 21, "gba-twin-a", false);
	build_twin(&t[1], 22, "gba-twin-b", false);

	tree_snap rel_before = {0}, rel_after = {0};
	if (cut->keep_active) {
		out->released_i4_checked = true;
		if (!sweep_snap_released(".", &rel_before)) return false;
	}

	unsigned first = order ? 1u : 0u;
	unsigned second = order ? 0u : 1u;

	char second_live_pre[512] = {0};
	bool had_second_live = sweep_find_live_folder(".", "Game Boy Advance", &games[second], second_live_pre);
	tree_snap s_live_pre = {0}, s_whole_pre = {0};
	if (had_second_live)
		sweep_snap_game_dirs(second_live_pre, games[second].backup_rel, &s_live_pre, &s_whole_pre);

	sweep_route_ops ops_first = {
		.route = twin_route_cb, .earlier_saves = twin_earlier_cb,
		.system_id = t[first].old.system, .key = t[first].old.key,
		.expected_game_tag = games[first].tag, .expect_battery = true, .ctx = &t[first]
	};
	sweep_launch_and_verify(&ops_first, BBM_CHOICE_KEEP_CURRENT, &out->games[first]);

	if (had_second_live) {
		tree_snap s_live_post = {0}, s_whole_post = {0};
		sweep_snap_game_dirs(second_live_pre, games[second].backup_rel, &s_live_post, &s_whole_post);
		if (!tree_snap_equal(&s_live_pre, &s_live_post) || !tree_snap_equal(&s_whole_pre, &s_whole_post)) {
			out->games[first].other_touched_i5 = true;
			snprintf(out->games[first].i5_detail, sizeof out->games[first].i5_detail,
				"launching %c mutated %c's settled live/Whole (%.180s)",
				games[first].tag, games[second].tag, second_live_pre);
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
		.route = twin_route_cb, .earlier_saves = twin_earlier_cb,
		.system_id = t[second].old.system, .key = t[second].old.key,
		.expected_game_tag = games[second].tag, .expect_battery = true, .ctx = &t[second]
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

	if (out->games[0].route_rc == BBP_ROUTE_NEW && out->games[1].route_rc == BBP_ROUTE_NEW &&
	    strcmp(out->games[0].live_folder, out->games[1].live_folder) == 0) {
		char dup[512];
		snprintf(dup, sizeof dup, "%s", out->games[0].live_folder);
		out->games[0].extra_fail = true;
		snprintf(out->games[0].extra_detail, sizeof out->games[0].extra_detail,
			"A and B routed to the same live folder: %.180s", dup);
	}

	if (cut->keep_active) {
		if (!sweep_snap_released(".", &rel_after)) { tree_snap_free(&rel_before); return false; }
		if (!tree_snap_equal(&rel_before, &rel_after)) {
			out->released_i4_violated = true;
			snprintf(out->released_i4_detail, sizeof out->released_i4_detail,
				"S1 released tree changed during Keep restart");
		}
		tree_snap_free(&rel_before);
		tree_snap_free(&rel_after);
	}
	return true;
}

const sweep_scenario g_scenario_s5 = {
	.id = "S5",
	.summary = "Healthy single game baseline (NES route: move, Keep, Use older, Earlier saves, batch, relaunch)",
	.ngames = 1,
	.has_two_orders = false,
	.setup = s5_setup,
	.run_script = s5_run_script,
	.restart = s5_restart,
};

const sweep_scenario g_scenario_s1 = {
	.id = "S1",
	.summary = "Two games with identical display title/tag (move, Keep, Use older, Earlier saves, B launch, batch)",
	.ngames = 2,
	.has_two_orders = true,
	.setup = s1_setup,
	.run_script = s1_run_script,
	.restart = s1_restart,
};

const sweep_scenario *sweep_get_scenarios(unsigned *count_out)
{
	static sweep_scenario list[17];
	list[0] = g_scenario_s5;
	list[1] = g_scenario_s1;
	list[2] = g_scenario_s2;
	list[3] = g_scenario_s3a;
	list[4] = g_scenario_s3b;
	list[5] = g_scenario_s4a;
	list[6] = g_scenario_s4b;
	list[7] = g_scenario_s4c_bak;
	list[8] = g_scenario_s4c_tmp;
	list[9] = g_scenario_s4d;
	list[10] = g_scenario_s4e;
	list[11] = g_scenario_s4f;
	list[12] = g_scenario_s6a;
	list[13] = g_scenario_s6b;
	list[14] = g_scenario_s7;
	list[15] = g_scenario_s8;
	list[16] = g_scenario_s9;
	*count_out = 17;
	return list;
}
