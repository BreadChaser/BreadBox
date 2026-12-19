#define _GNU_SOURCE
#include "invariants.h"
#include "bb_gen.h"
#include "bb_move.h"
#include "bb_progress_owner.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
	char dir[SWEEP_SNAP_PATH];
	char tag; /* 'A', 'B', or '?' */
} owned_dir_entry;

static char match_owner_file(const char *card_root, const char *rel,
	const sweep_game_desc games[SWEEP_MAX_GAMES], unsigned ngames)
{
	char full[1024];
	if (snprintf(full, sizeof full, "%s/%s", card_root, rel) >= (int)sizeof full) return '?';
	unsigned char *buf = NULL;
	size_t len = 0;
	if (!tree_read_file(full, &buf, &len)) return '?';
	char tag = '?';
	for (unsigned i = 0; i < ngames; i++) {
		if (games[i].owner_rec_len && len == games[i].owner_rec_len &&
		    memcmp(buf, games[i].owner_rec, len) == 0) {
			tag = games[i].tag;
			break;
		}
	}
	free(buf);
	return tag;
}

static bool path_under(const char *path, const char *dir)
{
	size_t dl = strlen(dir);
	return dl > 0 && strncmp(path, dir, dl) == 0 && (path[dl] == '/' || path[dl] == 0);
}

static bool path_is_inside_set_aside_of(const char *path, const sweep_game_desc *g)
{
	char prefix[320];
	if (!g->backup_rel[0]) return false;
	snprintf(prefix, sizeof prefix, "%s/Set aside", g->backup_rel);
	return path_under(path, prefix);
}

static char dir_owner_from_list(const char *path, const owned_dir_entry *dirs, unsigned ndirs)
{
	char best = 0;
	size_t best_len = 0;
	for (unsigned i = 0; i < ndirs; i++) {
		size_t dl = strlen(dirs[i].dir);
		if (dl > best_len && path_under(path, dirs[i].dir)) {
			best_len = dl;
			best = dirs[i].tag;
		}
	}
	return best;
}

static char path_attributed_owner(const char *rel, const owned_dir_entry *dirs, unsigned ndirs,
	const sweep_game_desc games[SWEEP_MAX_GAMES], unsigned ngames)
{
	char by_id = dir_owner_from_list(rel, dirs, ndirs);
	if (by_id && by_id != '?') return by_id;
	for (unsigned i = 0; i < ngames; i++) {
		if (games[i].backup_rel[0] && path_under(rel, games[i].backup_rel))
			return games[i].tag;
		if (games[i].owner_hex16[0]) {
			char needle[40];
			snprintf(needle, sizeof needle, "/.gen-%s-", games[i].owner_hex16);
			if (strstr(rel, needle)) {
				bool unique = true;
				for (unsigned j = 0; j < ngames; j++)
					if (j != i && strcmp(games[j].owner_hex16, games[i].owner_hex16) == 0) unique = false;
				if (unique) return games[i].tag;
			}
		}
	}
	return 0;
}

static bool fail_v(invariant_verdict *v, const char *which, const char *msg)
{
	v->ok = false;
	snprintf(v->which, sizeof v->which, "%s", which);
	snprintf(v->detail, sizeof v->detail, "%s", msg);
	return false;
}

static bool check_i2_attribution(const char *card_root, const sweep_game_desc games[SWEEP_MAX_GAMES],
	unsigned ngames, const restart_outcome *out, const tree_snap *snap,
	owned_dir_entry *dirs, unsigned *ndirs_out, invariant_verdict *v)
{
	unsigned nd = 0;
	const char *rec_suf = "/" BBG_OWNER_RECORD;
	size_t rsl = strlen(rec_suf);
	for (unsigned i = 0; i < snap->count; i++) {
		const tree_entry *e = &snap->items[i];
		if (e->is_dir) continue;
		size_t pl = strlen(e->rel);
		if (pl > rsl && strcmp(e->rel + pl - rsl, rec_suf) == 0 && nd < 256) {
			snprintf(dirs[nd].dir, sizeof dirs[nd].dir, "%.*s", (int)(pl - rsl), e->rel);
			dirs[nd].tag = match_owner_file(card_root, e->rel, games, ngames);
			nd++;
		}
	}
	*ndirs_out = nd;

	/* Check that no owner record of Y lives inside X's backup tree. */
	for (unsigned i = 0; i < nd; i++) {
		if (dirs[i].tag == '?') continue;
		for (unsigned g = 0; g < ngames; g++) {
			if (games[g].tag == dirs[i].tag) continue;
			if (games[g].backup_rel[0] && path_under(dirs[i].dir, games[g].backup_rel)) {
				char msg[512];
				snprintf(msg, sizeof msg, "game %c folder/owner record sits inside game %c backups: %.360s",
					dirs[i].tag, games[g].tag, dirs[i].dir);
				return fail_v(v, "I2", msg);
			}
		}
	}

	/* Check that no payload file of Y lives inside any directory attributed to X. */
	for (unsigned i = 0; i < snap->count; i++) {
		const tree_entry *e = &snap->items[i];
		if (e->is_dir || e->pay_kind == PAY_NONE) continue;
		char attr = path_attributed_owner(e->rel, dirs, nd, games, ngames);
		if (attr && attr != e->pay_game) {
			if (out->skip_i2_unclaimed_shared && e->pay_game == 'A' && e->pay_ver == 0) continue;
			if (out->allow_rev_adoption && attr == 'B' && e->pay_game == 'A') continue;
			char msg[512];
			snprintf(msg, sizeof msg, "dir attributed to %c contains %c payload (v%u): %.360s",
				attr, e->pay_game, e->pay_ver, e->rel);
			return fail_v(v, "I2", msg);
		}
	}
	return true;
}

static bool version_exists_for(const sweep_game_desc *g, uint8_t ver,
	const restart_outcome *out, const owned_dir_entry *dirs, unsigned ndirs,
	const sweep_game_desc games[SWEEP_MAX_GAMES], unsigned ngames,
	const tree_snap *snap)
{
	for (unsigned i = 0; i < snap->count; i++) {
		const tree_entry *e = &snap->items[i];
		if (e->is_dir || e->pay_kind != PAY_EXACT) continue;
		if (e->pay_game != g->tag || e->pay_ver != ver) continue;
		char attr = path_attributed_owner(e->rel, dirs, ndirs, games, ngames);
		if (attr == g->tag) return true;
		if (out->allow_rev_adoption && g->tag == 'A' && attr == 'B') return true;
		if (!attr && g->loose_rel[0] && strcmp(e->rel, g->loose_rel) == 0) return true;
	}
	return false;
}

static bool check_i1_survival(const sweep_game_desc games[SWEEP_MAX_GAMES], unsigned ngames,
	const fs_cut_shared *cut, const restart_outcome *out, const owned_dir_entry *dirs, unsigned ndirs,
	const tree_snap *snap, invariant_verdict *v)
{
	for (unsigned i = 0; i < ngames; i++) {
		if (out->skip_i1_for_game[i]) continue;
		uint8_t mask = (i == 0) ? cut->a_versions : cut->b_versions;
		uint8_t newest = (i == 0) ? cut->a_newest : cut->b_newest;
		if (!mask) continue;
		if (!version_exists_for(&games[i], newest, out, dirs, ndirs, games, ngames, snap)) {
			char msg[512];
			snprintf(msg, sizeof msg, "game %c newest version v%u missing from all attributed locations",
				games[i].tag, newest);
			return fail_v(v, "I1", msg);
		}
		for (uint8_t ver = 0; ver < 8; ver++) {
			if (!(mask & (1u << ver))) continue;
			if (!version_exists_for(&games[i], ver, out, dirs, ndirs, games, ngames, snap)) {
				char msg[512];
				snprintf(msg, sizeof msg, "game %c expected version v%u lost from all attributed locations",
					games[i].tag, ver);
				return fail_v(v, "I1", msg);
			}
		}
	}
	return true;
}

static bool check_i3_launch(const sweep_game_desc games[SWEEP_MAX_GAMES], unsigned ngames,
	const restart_outcome *out, invariant_verdict *v)
{
	for (unsigned i = 0; i < ngames; i++) {
		const sweep_game_desc *g = &games[i];
		const restart_game_result *r = &out->games[i];
		if (r->extra_fail)
			return fail_v(v, "EXTRA", r->extra_detail[0] ? r->extra_detail : "scenario extra check failed");
		if (r->other_touched_i5)
			return fail_v(v, "I5", r->i5_detail[0] ? r->i5_detail : "other game directory mutated");
		if (r->keep_i4_violated)
			return fail_v(v, "I4", r->i4_detail[0] ? r->i4_detail : "released layout changed after Keep");
		if (r->expect_name_used_hold && r->pick_reason != BBM_PICK_HOLD_NAME_USED) {
			char msg[256];
			snprintf(msg, sizeof msg, "game %c hold expected BBM_PICK_HOLD_NAME_USED but got %d",
				g->tag, r->pick_reason);
			return fail_v(v, "I3", msg);
		}
		if (r->expect_this_game_blocked) {
			if (r->route_rc == BBP_ROUTE_BLOCKED) continue;
			char msg[512];
			snprintf(msg, sizeof msg, "game %c should be refused (foreign claim) but routed rc=%d (%.200s)",
				g->tag, r->route_rc, r->live_folder);
			return fail_v(v, "I2", msg);
		}

		if (r->route_rc == BBP_ROUTE_BLOCKED) {
			if (r->end_state == END_HELD_CLEARED && r->earlier_saves_ok && r->relaunch_ok) {
				/* Hold cleared by pick + relaunch verified. */
			} else if (g->allow_no_backup_exception && r->no_backup_loss_exc) {
				v->recorded_exception = true;
				continue;
			} else {
				char msg[512];
				snprintf(msg, sizeof msg,
					"game %c stranded: launch=BLOCKED, used_earlier=%d earlier_ok=%d offered=%u tested=%u relaunch_ok=%d",
					g->tag, (int)r->used_earlier_saves, (int)r->earlier_saves_ok,
					r->picks_offered, r->picks_tested, (int)r->relaunch_ok);
				return fail_v(v, "I3", msg);
			}
		} else if (r->route_rc == BBP_ROUTE_LEGACY && !g->allow_legacy_ok) {
			char msg[512];
			snprintf(msg, sizeof msg, "game %c fell back to LEGACY unexpectedly", g->tag);
			return fail_v(v, "I3", msg);
		} else if (r->route_rc == BBP_ROUTE_NEW && !r->relaunch_ok) {
			char msg[512];
			snprintf(msg, sizeof msg, "game %c routed NEW (%.260s) but relaunch failed", g->tag, r->live_folder);
			return fail_v(v, "I3", msg);
		}

		if (r->used_earlier_saves && !r->earlier_saves_ok) {
			char msg[512];
			snprintf(msg, sizeof msg, "game %c hold-restore pick/Back failed (offered=%u tested=%u)",
				g->tag, r->picks_offered, r->picks_tested);
			return fail_v(v, "I3", msg);
		}

		if (r->route_rc == BBP_ROUTE_NEW && r->expect_fresh_empty) {
			if (r->has_battery || r->has_any_sav) {
				char msg[512];
				snprintf(msg, sizeof msg,
					"game %c should start fresh (empty battery) in %.220s but found sav (has_bat=%d any_sav=%d owner=%c)",
					g->tag, r->live_folder, (int)r->has_battery, (int)r->has_any_sav,
					r->bat_game ? r->bat_game : '?');
				return fail_v(v, "I2", msg);
			}
			if (r->expect_old_save_taken_notice && r->notice_counts[BBM_NOTICE_OLD_SAVE_TAKEN] != 1u) {
				char msg[256];
				snprintf(msg, sizeof msg,
					"game %c fresh start expected BBM_NOTICE_OLD_SAVE_TAKEN once, got %u",
					g->tag, r->notice_counts[BBM_NOTICE_OLD_SAVE_TAKEN]);
				return fail_v(v, "I3", msg);
			}
		} else if (r->route_rc == BBP_ROUTE_NEW && g->expect_battery) {
			bool owner_ok = r->bat_game == g->tag ||
				(r->allow_unclaimed_payload && r->bat_game == 'A' && r->bat_ver == 0) ||
				(out->allow_rev_adoption && g->tag == 'B' && r->bat_game == 'A');
			if (!r->has_battery || r->bat_kind != PAY_EXACT || !owner_ok) {
				char msg[512];
				snprintf(msg, sizeof msg,
					"game %c launched with bad battery in %.220s (present=%d kind=%d owner=%c)",
					g->tag, r->live_folder, (int)r->has_battery, (int)r->bat_kind,
					r->bat_game ? r->bat_game : '?');
				return fail_v(v, "I3", msg);
			}
		}
		if (r->route_rc == BBP_ROUTE_NEW && r->expect_other_save_notice &&
		    r->notice_counts[BBM_NOTICE_OTHER_SAVE] != 1u) {
			char msg[256];
			snprintf(msg, sizeof msg,
				"game %c expected BBM_NOTICE_OTHER_SAVE once, got %u",
				g->tag, r->notice_counts[BBM_NOTICE_OTHER_SAVE]);
			return fail_v(v, "I3", msg);
		}
	}
	return true;
}

static bool check_i5_no_cross_park(const sweep_game_desc games[SWEEP_MAX_GAMES], unsigned ngames,
	const restart_outcome *out, const owned_dir_entry *dirs, unsigned ndirs, invariant_verdict *v)
{
	for (unsigned i = 0; i < ngames; i++) {
		if (out->games[i].other_touched_i5)
			return fail_v(v, "I5", out->games[i].i5_detail[0] ? out->games[i].i5_detail : "other game directory mutated");
	}
	for (unsigned i = 0; i < ndirs; i++) {
		if (dirs[i].tag == '?') continue;
		for (unsigned g = 0; g < ngames; g++) {
			if (games[g].tag == dirs[i].tag) continue;
			if (path_is_inside_set_aside_of(dirs[i].dir, &games[g])) {
				char msg[512];
				snprintf(msg, sizeof msg, "game %c folder parked into game %c Set aside: %.360s",
					dirs[i].tag, games[g].tag, dirs[i].dir);
				return fail_v(v, "I5", msg);
			}
		}
	}
	return true;
}

invariant_verdict check_invariants(const char *card_root,
	const sweep_game_desc games[SWEEP_MAX_GAMES], unsigned ngames,
	const fs_cut_shared *cut, const restart_outcome *out,
	const tree_snap *snap_after,
	const tree_snap *snap_released_before, const tree_snap *snap_released_after)
{
	invariant_verdict v;
	memset(&v, 0, sizeof v);
	v.ok = true;

	owned_dir_entry dirs[256];
	unsigned ndirs = 0;
	if (!check_i2_attribution(card_root, games, ngames, out, snap_after, dirs, &ndirs, &v)) return v;
	if (!check_i5_no_cross_park(games, ngames, out, dirs, ndirs, &v)) return v;
	if (!check_i1_survival(games, ngames, cut, out, dirs, ndirs, snap_after, &v)) return v;
	if (!check_i3_launch(games, ngames, out, &v)) return v;

	if (out->released_i4_checked && out->released_i4_violated) {
		fail_v(&v, "I4", out->released_i4_detail[0] ? out->released_i4_detail : "released layout changed after Keep");
		return v;
	}
	if (cut && cut->keep_active && snap_released_before && snap_released_after &&
	    !tree_snap_equal(snap_released_before, snap_released_after)) {
		fail_v(&v, "I4", "released-layout tree differed after Keep");
		return v;
	}
	return v;
}
