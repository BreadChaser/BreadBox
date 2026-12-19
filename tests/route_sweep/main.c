#define _GNU_SOURCE
#include "invariants.h"
#include "ioerr_sweep.h"
#include "sweep.h"
#include "two_cut_sweep.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

typedef struct {
	bool m2;
	bool keep_going;
	bool verbose;
	bool cuts_only;
	bool ioerr_only;
	bool twocut_only;
	const char *scenario_filter;
	bool slots_check;
	unsigned long cut_from;
	unsigned long cut_to;
} sweep_opts;

typedef struct {
	unsigned long cases;
	unsigned long violations;
	unsigned long exceptions;
	unsigned long end_launched;
	unsigned long end_held_cleared;
	unsigned long end_held_no_copy;
	unsigned long end_refused_foreign;
	unsigned long end_stranded;
	unsigned long back_checked;
	unsigned long picks_tested;
} sweep_stats;

static double mono_sec(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static bool match_scenario(const char *filter, const char *id)
{
	if (!filter || !*filter || strcmp(filter, "all") == 0) return true;
	const char *p = filter;
	while (*p) {
		const char *c = strchr(p, ',');
		size_t n = c ? (size_t)(c - p) : strlen(p);
		if (n == strlen(id) && strncmp(p, id, n) == 0) return true;
		if (!c) break;
		p = c + 1;
	}
	return false;
}

static bool run_child_setup(const sweep_scenario *sc, const char *base_dir,
	sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh)
{
	sweep_game_desc *shared_games = mmap(NULL, sizeof(sweep_game_desc) * SWEEP_MAX_GAMES,
		PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	if (shared_games == MAP_FAILED) { perror("mmap"); return false; }
	memset(shared_games, 0, sizeof(sweep_game_desc) * SWEEP_MAX_GAMES);
	pid_t pid = fork();
	if (pid < 0) { perror("fork"); munmap(shared_games, sizeof(sweep_game_desc) * SWEEP_MAX_GAMES); return false; }
	if (pid == 0) {
		if (chdir(base_dir) != 0) _exit(90);
		sweep_set_id_epoch(0x1000000000000000ull);
		sweep_install_hooks();
		bool ok = sc->setup(shared_games, sh);
		_exit(ok ? 0 : 95);
	}
	int status = 0;
	bool ok = waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
	if (ok) memcpy(games, shared_games, sizeof(sweep_game_desc) * SWEEP_MAX_GAMES);
	munmap(shared_games, sizeof(sweep_game_desc) * SWEEP_MAX_GAMES);
	return ok;
}

static bool run_child_script(const sweep_scenario *sc, const char *card_dir,
	const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh, unsigned long cut_at)
{
	pid_t pid = fork();
	if (pid < 0) { perror("fork"); return false; }
	if (pid == 0) {
		if (chdir(card_dir) != 0) _exit(91);
		sweep_set_id_epoch(0x3000000000000000ull);
		sweep_install_hooks();
		fs_cut_arm(sh, cut_at);
		bool ok = sc->run_script(games, sh);
		fs_cut_disarm();
		_exit(ok ? 0 : 92);
	}
	int status = 0;
	if (waitpid(pid, &status, 0) != pid) return false;
	if (cut_at == 0) return WIFEXITED(status) && WEXITSTATUS(status) == 0;
	return WIFEXITED(status) && WEXITSTATUS(status) == FS_CUT_EXIT;
}

static bool run_child_restart(const sweep_scenario *sc, const char *card_dir,
	const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	int order, restart_outcome *out)
{
	pid_t pid = fork();
	if (pid < 0) { perror("fork"); return false; }
	if (pid == 0) {
		if (chdir(card_dir) != 0) _exit(93);
		sweep_set_id_epoch(0x5000000000000000ull);
		sweep_install_hooks();
		bool ok = sc->restart(games, cut, order, out);
		_exit(ok ? 0 : 94);
	}
	int status = 0;
	if (waitpid(pid, &status, 0) != pid) return false;
	return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static const char *order_label(const sweep_scenario *sc, int order)
{
	if (!sc->has_two_orders) return "solo";
	return order == 0 ? "A-then-B" : "B-then-A";
}

static const char *tear_label(unsigned tear)
{
	switch (tear) {
	case FS_TEAR_ASIS: return "asis";
	case FS_TEAR_ZERO: return "zero";
	case FS_TEAR_SHORT: return "short";
	case FS_TEAR_STALE: return "stale";
	default: return "?";
	}
}

static void tally_end_states(const restart_outcome *out, sweep_stats *s)
{
	for (unsigned i = 0; i < out->ngames; i++) {
		const restart_game_result *r = &out->games[i];
		if (r->back_checked) s->back_checked++;
		s->picks_tested += r->picks_tested;
		switch (r->end_state) {
		case END_LAUNCHED: s->end_launched++; break;
		case END_HELD_CLEARED: s->end_held_cleared++; break;
		case END_HELD_NO_COPY: s->end_held_no_copy++; break;
		case END_REFUSED_FOREIGN: s->end_refused_foreign++; break;
		case END_STRANDED: s->end_stranded++; break;
		default: break;
		}
	}
}

static void add_stats(sweep_stats *dst, const sweep_stats *src)
{
	dst->cases += src->cases;
	dst->violations += src->violations;
	dst->exceptions += src->exceptions;
	dst->end_launched += src->end_launched;
	dst->end_held_cleared += src->end_held_cleared;
	dst->end_held_no_copy += src->end_held_no_copy;
	dst->end_refused_foreign += src->end_refused_foreign;
	dst->end_stranded += src->end_stranded;
	dst->back_checked += src->back_checked;
	dst->picks_tested += src->picks_tested;
}

static bool eval_one_variant(const sweep_scenario *sc, const sweep_opts *opts,
	const char *work_root, const char *cut_dir,
	const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
	unsigned drop_mask, unsigned tear_mode, int order,
	restart_outcome *shared_out, sweep_stats *stats)
{
	char run_dir[1024];
	snprintf(run_dir, sizeof run_dir, "%s/run", work_root);
	if (!tree_rm_under(work_root, run_dir) || !tree_copy(cut_dir, run_dir)) {
		fprintf(stderr, "ERROR: failed to prepare %s\n", run_dir);
		return false;
	}
	if (drop_mask || tear_mode) fs_apply_m2(run_dir, cut, drop_mask, tear_mode);

	tree_snap snap_before = {0}, snap_after = {0};
	tree_snap rel_before = {0}, rel_after = {0};
	if (!tree_snap_take(run_dir, &snap_before)) return false;
	if (cut->keep_active && !sweep_snap_released(run_dir, &rel_before)) {
		tree_snap_free(&snap_before);
		return false;
	}

	memset(shared_out, 0, sizeof *shared_out);
	bool ran = run_child_restart(sc, run_dir, games, cut, order, shared_out);
	stats->cases++;

	bool ok = false;
	if (!ran) {
		stats->violations++;
		fprintf(stderr, "FAIL scenario=%s cut=%lu stage=%s mask=%u tear=%s order=%s call=%s\n"
			"  invariant=CRASH: restart child exited abnormally\n",
			sc->id, cut->cut_ord, cut->stage_name, drop_mask, tear_label(tear_mode),
			order_label(sc, order), cut->call_desc);
	} else {
		tally_end_states(shared_out, stats);
		if (!tree_snap_take(run_dir, &snap_after)) {
			tree_snap_free(&snap_before);
			tree_snap_free(&rel_before);
			return false;
		}
		if (cut->keep_active) (void)sweep_snap_released(run_dir, &rel_after);
		invariant_verdict v = check_invariants(run_dir, games, sc->ngames, cut, shared_out,
			&snap_after, cut->keep_active ? &rel_before : NULL, cut->keep_active ? &rel_after : NULL);
		if (v.recorded_exception) stats->exceptions++;
		if (!v.ok) {
			stats->violations++;
			fprintf(stderr, "FAIL scenario=%s cut=%lu stage=%s mask=%u tear=%s order=%s call=%s\n"
				"  invariant=%s: %s\n"
				"  tree diff (at-cut -> after-restart):\n",
				sc->id, cut->cut_ord, cut->stage_name, drop_mask, tear_label(tear_mode),
				order_label(sc, order), cut->call_desc, v.which, v.detail);
			tree_snap_diff(&snap_before, &snap_after, stderr);
		} else {
			ok = true;
		}
		tree_snap_free(&snap_after);
		tree_snap_free(&rel_after);
	}
	tree_snap_free(&snap_before);
	tree_snap_free(&rel_before);
	(void)tree_rm_under(work_root, run_dir);
	return ok || opts->keep_going;
}

static bool run_scenario(const sweep_scenario *sc, const sweep_opts *opts, const char *work_root,
	fs_cut_shared *sh, restart_outcome *shared_out, sweep_stats *total)
{
	char base_dir[1024], count_dir[1024], cut_dir[1024];
	snprintf(base_dir, sizeof base_dir, "%s/%s-base", work_root, sc->id);
	snprintf(count_dir, sizeof count_dir, "%s/%s-count", work_root, sc->id);
	snprintf(cut_dir, sizeof cut_dir, "%s/%s-cut", work_root, sc->id);
	(void)tree_rm_under(work_root, base_dir);
	(void)tree_rm_under(work_root, count_dir);
	(void)tree_rm_under(work_root, cut_dir);
	if (!tree_mkdir_p(base_dir)) return false;

	sweep_game_desc games[SWEEP_MAX_GAMES];
	memset(games, 0, sizeof games);
	memset(sh, 0, sizeof *sh);

	if (!run_child_setup(sc, base_dir, games, sh)) {
		fprintf(stderr, "ERROR: setup failed for %s\n", sc->id);
		return false;
	}
	fs_cut_shared init_sh = *sh;
	sweep_stats sc_st = {0};

	if (!tree_copy(base_dir, count_dir)) return false;
	*sh = init_sh;
	if (!run_child_script(sc, count_dir, games, sh, 0)) {
		fprintf(stderr, "FAIL scenario=%s cut=0: baseline counting run failed at stage=%s (ops=%lu)\n",
			sc->id, sh->stage_name, sh->total_ops);
		sc_st.violations++;
		add_stats(total, &sc_st);
		(void)tree_rm_under(work_root, count_dir);
		(void)tree_rm_under(work_root, base_dir);
		return opts->keep_going;
	}
	unsigned long K = sh->total_ops;
	sh->cut_ord = 0;
	snprintf(sh->call_desc, sizeof sh->call_desc, "(completed)");
	sh->nwin = 0;
	sh->nopen = 0;
	if (!eval_one_variant(sc, opts, work_root, count_dir, games, sh, 0, FS_TEAR_ASIS, 0, shared_out, &sc_st)) {
		add_stats(total, &sc_st);
		(void)tree_rm_under(work_root, count_dir);
		(void)tree_rm_under(work_root, base_dir);
		return false;
	}
	(void)tree_rm_under(work_root, count_dir);

	unsigned long lo = opts->cut_from > 0 ? opts->cut_from : 1;
	unsigned long hi = (opts->cut_to > 0 && opts->cut_to < K) ? opts->cut_to : K;
	double t0 = mono_sec();

	for (unsigned long k = lo; k <= hi; k++) {
		if (!tree_rm_under(work_root, cut_dir) || !tree_copy(base_dir, cut_dir)) return false;
		*sh = init_sh;
		if (!run_child_script(sc, cut_dir, games, sh, k)) {
			fprintf(stderr, "FAIL scenario=%s cut=%lu of %lu: cut ordinal not reached (got ops=%lu stage=%s)\n",
				sc->id, k, K, sh->total_ops, sh->stage_name);
			sc_st.violations++;
			(void)tree_rm_under(work_root, cut_dir);
			if (!opts->keep_going) { add_stats(total, &sc_st); (void)tree_rm_under(work_root, base_dir); return false; }
			continue;
		}
		unsigned masks = opts->m2 ? (1u << sh->nwin) : 1u;
		unsigned tears = (opts->m2 && sh->nopen > 0) ? FS_TEARS : 1u;
		int orders = sc->has_two_orders ? 2 : 1;
		for (unsigned mask = 0; mask < masks; mask++) {
			for (unsigned tear = 0; tear < tears; tear++) {
				for (int ord = 0; ord < orders; ord++) {
					if (!eval_one_variant(sc, opts, work_root, cut_dir, games, sh, mask, tear, ord,
					    shared_out, &sc_st)) {
						add_stats(total, &sc_st);
						(void)tree_rm_under(work_root, cut_dir);
						(void)tree_rm_under(work_root, base_dir);
						return false;
					}
				}
			}
		}
		(void)tree_rm_under(work_root, cut_dir);
	}

	(void)tree_rm_under(work_root, base_dir);
	add_stats(total, &sc_st);
	printf("route-sweep %s: ops=%lu cuts=%lu..%lu mode=%s cases=%lu violations=%lu "
		"[launched=%lu held_cleared=%lu held_no_copy=%lu refused_foreign=%lu stranded=%lu back=%lu picks=%lu] time=%.2fs\n",
		sc->id, K, lo, hi, opts->m2 ? "M1+M2" : "M1", sc_st.cases, sc_st.violations,
		sc_st.end_launched, sc_st.end_held_cleared, sc_st.end_held_no_copy,
		sc_st.end_refused_foreign, sc_st.end_stranded, sc_st.back_checked, sc_st.picks_tested,
		mono_sec() - t0);
	fflush(stdout);
	return sc_st.violations == 0 || opts->keep_going;
}

static bool parse_args(int argc, char **argv, sweep_opts *opts)
{
	memset(opts, 0, sizeof *opts);
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--quick")) { opts->m2 = false; }
		else if (!strcmp(argv[i], "--full") || !strcmp(argv[i], "--m2")) { opts->m2 = true; }
		else if (!strcmp(argv[i], "--keep-going")) { opts->keep_going = true; }
		else if (!strcmp(argv[i], "--verbose")) { opts->verbose = true; }
		else if (!strcmp(argv[i], "--cuts-only")) { opts->cuts_only = true; }
		else if (!strcmp(argv[i], "--ioerr-only")) { opts->ioerr_only = true; }
		else if (!strcmp(argv[i], "--twocut-only")) { opts->twocut_only = true; }
		else if (!strcmp(argv[i], "--slots-check")) { opts->slots_check = true; }
		else if (!strcmp(argv[i], "--scenario") && i + 1 < argc) { opts->scenario_filter = argv[++i]; }
		else if (!strcmp(argv[i], "--cut-from") && i + 1 < argc) { opts->cut_from = strtoul(argv[++i], NULL, 10); }
		else if (!strcmp(argv[i], "--cut-to") && i + 1 < argc) { opts->cut_to = strtoul(argv[++i], NULL, 10); }
		else {
			fprintf(stderr, "Usage: %s [--quick|--full|--m2] [--scenario S1,S2,S5|all] [--cut-from N] [--cut-to M] [--keep-going]\n", argv[0]);
			return false;
		}
	}
	return true;
}

int main(int argc, char **argv)
{
	sweep_opts opts;
	if (!parse_args(argc, argv, &opts)) return 2;

	const char *tmp = getenv("TMPDIR");
	if (!tmp || !*tmp || strcmp(tmp, "/tmp") == 0) {
		fprintf(stderr, "route-sweep: set TMPDIR on the home disk (never /tmp)\n");
		return 2;
	}
	char work_root[1024];
	if (snprintf(work_root, sizeof work_root, "%s/route-sweep-work-XXXXXX", tmp) >= (int)sizeof work_root ||
	    !mkdtemp(work_root)) {
		perror("mkdtemp");
		return 2;
	}

	if (opts.slots_check) {   /* one card, no cuts: Save Slots checks of the real routes */
		char card[1100];
		snprintf(card, sizeof card, "%s/slots", work_root);
		bool ok = !mkdir(card, 0777) && !chdir(card) && sweep_gba_managed_adoption();
		printf("route-sweep slots: a GBA revision waits for a known Active slot, then copies its battery %s\n", ok ? "PASS" : "FAIL");
		return ok ? 0 : 1;
	}

	fs_cut_shared *sh = mmap(NULL, sizeof *sh, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	restart_outcome *shared_out = mmap(NULL, sizeof *shared_out, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	if (sh == MAP_FAILED || shared_out == MAP_FAILED) {
		perror("mmap");
		return 2;
	}

	unsigned nsc = 0;
	const sweep_scenario *list = sweep_get_scenarios(&nsc);
	sweep_stats stats = {0};
	double t0 = mono_sec();
	bool ok = true;
	unsigned ran = 0;
	/* Exploratory two-cut scenarios (T1-T3) stay outside the default acceptance set (--quick / --full)
	 * and run only when explicitly requested via --twocut-only or --scenario T1/T2/T3. */
	bool explicit_twocut = opts.scenario_filter && strcmp(opts.scenario_filter, "all") != 0 &&
		(strstr(opts.scenario_filter, "T1") || strstr(opts.scenario_filter, "T2") || strstr(opts.scenario_filter, "T3"));
	bool do_cuts = !opts.ioerr_only && !opts.twocut_only;
	bool do_ioerr = !opts.cuts_only && !opts.twocut_only;
	bool do_twocut = opts.twocut_only || (!opts.cuts_only && !opts.ioerr_only && explicit_twocut);

	for (unsigned i = 0; do_cuts && i < nsc; i++) {
		if (!match_scenario(opts.scenario_filter, list[i].id)) continue;
		ran++;
		if (!run_scenario(&list[i], &opts, work_root, sh, shared_out, &stats)) {
			ok = false;
			if (!opts.keep_going) break;
		}
	}

	extra_sweep_opts eopts = {
		.full = opts.m2,
		.keep_going = opts.keep_going,
		.scenario_filter = (opts.scenario_filter && strcmp(opts.scenario_filter, "all") != 0)
			? opts.scenario_filter : NULL,
		.cut_from = opts.cut_from,
		.cut_to = opts.cut_to,
	};
	if (do_ioerr && (ok || opts.keep_going)) {
		extra_sweep_totals it = {0};
		if (!run_ioerr_sweep(&eopts, work_root, &it)) ok = false;
		ran += it.scenarios;
		stats.cases += it.cases;
		stats.violations += it.violations;
	}
	if (do_twocut && (ok || opts.keep_going)) {
		extra_sweep_totals tt = {0};
		if (!run_twocut_sweep(&eopts, work_root, &tt)) ok = false;
		ran += tt.scenarios;
		stats.cases += tt.cases;
		stats.violations += tt.violations;
	}

	(void)rmdir(work_root);
	munmap(sh, sizeof *sh);
	munmap(shared_out, sizeof *shared_out);

	if (ran == 0) {
		fprintf(stderr, "route-sweep: no scenario matched '%s'\n", opts.scenario_filter ? opts.scenario_filter : "");
		return 2;
	}
	printf("route-sweep TOTAL: scenarios=%u cases=%lu violations=%lu exceptions=%lu "
		"[launched=%lu held_cleared=%lu held_no_copy=%lu refused_foreign=%lu stranded=%lu back=%lu picks=%lu] time=%.2fs %s\n",
		ran, stats.cases, stats.violations, stats.exceptions,
		stats.end_launched, stats.end_held_cleared, stats.end_held_no_copy,
		stats.end_refused_foreign, stats.end_stranded, stats.back_checked, stats.picks_tested,
		mono_sec() - t0, (ok && stats.violations == 0) ? "PASS" : "FAIL");
	return (ok && stats.violations == 0) ? 0 : 1;
}
