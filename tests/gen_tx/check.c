/* Generation transactions on the fake card (fakefs.c, fault model M1 + M2): every scenario is cut before every call
 * it makes, each cut lands with either or both of the last two directory operations lost and an open file torn every
 * way, then the app restarts (recovery, the question, the answer) and is cut again inside that run. After each case:
 * recover twice, both generations' bytes present in a restorable place, the live folder exactly one generation, the
 * question asked again exactly when the answer had not committed. */
#include "bb_gen.h"
#include "bb_gen_internal.h"
#include "bb_owner_readers.h"
#include "fakefs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>

#define OWNER "0123456789abcdef"
#define S_DIR "sd/Saves/GBA"
#define G_DIR S_DIR "/Game [ab12]"
#define BACKUP "sd/Saves/Backups/gba-" OWNER
#define ASIDE BACKUP "/Replaced"
enum { LOOSE = 4 };
static const char *const loose_path[LOOSE] = {"sd/old/saves/Game.sav", "sd/old/states/Game.state1",
	"sd/old/states/Game.state1.thm", "sd/old/states/Game.state2"};
#define SAVE_NAME "Game"            /* the recorded save name: the in-game save is "Slot 1/Game.sav" */
static const char *const loose_rel[LOOSE] = {"Slot 1/" SAVE_NAME ".sav", "Slot 1/Postcard 1.state", "Slot 1/Postcard 1.thm",
	"Slot 1/Postcard 2.state"};

static const char *const shape[] = {"Slot 1", NULL};
static bbg_game game = {.owner = OWNER, .system_dir = S_DIR, .game_dir = G_DIR, .backup_dir = BACKUP, .dirs = shape,
	.save_name = SAVE_NAME};
static const char *scenario;
static unsigned long cur_k, cur_k2;
static unsigned cur_mask, cur_tear;

/* memmem without _GNU_SOURCE (the container's glibc does not declare it here) */
static bool has_bytes(const void *hay, size_t n, const void *needle, size_t k)
{
	for (size_t i = 0; k <= n && i <= n - k; i++) if (!memcmp((const char *)hay + i, needle, k)) return true;
	return false;
}
static void dump(void);
#define FAIL(...) do { dump(); fprintf(stderr, "FAIL %s k=%lu mask=%u tear=%u k2=%lu: ", scenario, cur_k, cur_mask, cur_tear, cur_k2); \
	fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); exit(1); } while (0)

static void dump_each(const char *path, bool dir, const unsigned char *data, size_t len, void *context)
{
	(void)data; (void)context;
	fprintf(stderr, "  %s%s %zu\n", path, dir ? "/" : "", len);
}
static void dump(void) { if (getenv("GEN_TX_DUMP")) fk_walk(dump_each, NULL); }

/* ---- ids, contents --------------------------------------------------------------------------------------------- */
static uint64_t id_counter;
static uint64_t next_id(void) { return 0x1000000000000000ull + ++id_counter; }
static long long fixed_now(void) { return 1764800000; }

static void fill(unsigned char *b, size_t n, unsigned seed)
{
	uint32_t x = seed * 2654435761u + 1;
	for (size_t i = 0; i < n; i++) { x = x * 1103515245u + 12345u; b[i] = (unsigned char)(x >> 16); }
}

static void put_pattern(const char *path, size_t n, unsigned seed)
{
	unsigned char *b = malloc(n + 1);
	fill(b, n, seed);
	fk_put(path, b, n);
	free(b);
}

typedef struct { uint64_t fnv; uint32_t crc; size_t len; } digest;
static digest dig(const unsigned char *d, size_t n)
{
	digest r = {.len = n};
	bbg_hash_mem(d, n, &r.crc, &r.fnv);
	return r;
}

/* ---- the card as it is now (not counted) ---------------------------------------------------------------------- */
typedef struct { digest d[2048]; unsigned n; const char *prefix[6]; } content_set;
static void collect_content(const char *path, bool dir, const unsigned char *data, size_t len, void *context)
{
	content_set *c = context;
	if (dir || c->n == 2048) return;
	for (unsigned i = 0; i < 6 && c->prefix[i]; i++)
		if (!strncmp(path, c->prefix[i], strlen(c->prefix[i]))) { c->d[c->n++] = dig(data, len); return; }
}

static bool has_content(const content_set *c, digest want)
{
	for (unsigned i = 0; i < c->n; i++)
		if (c->d[i].len == want.len && c->d[i].crc == want.crc && c->d[i].fnv == want.fnv) return true;
	return false;
}

/* A generation's signature: its payload members (names and bytes), control files left out. */
typedef struct { const char *root; size_t rl; uint64_t h; unsigned n; } sig_walk;
static void sig_each(const char *path, bool dir, const unsigned char *data, size_t len, void *context)
{
	sig_walk *s = context;
	if (dir || strncmp(path, s->root, s->rl) || path[s->rl] != '/') return;
	const char *rel = path + s->rl + 1;
	if (bbg_is_control(rel)) return;
	digest d = dig(data, len);
	uint32_t c; uint64_t f;
	bbg_hash_mem(rel, strlen(rel), &c, &f);
	s->h += (f ^ d.fnv ^ ((uint64_t)d.crc << 32) ^ d.len) * 0x9e3779b97f4a7c15ull;
	s->n++;
}

static uint64_t gen_sig(const char *root, unsigned *members)
{
	sig_walk s = {root, strlen(root), 0x51, 0};
	fk_walk(sig_each, &s);
	if (members) *members = s.n;
	return s.h;
}

static uint64_t loose_sig(void)
{
	uint64_t h = 0x51;
	for (unsigned i = 0; i < LOOSE; i++) {
		const unsigned char *d; size_t n;
		if (!fk_get(loose_path[i], &d, &n)) continue;
		digest x = dig(d, n);
		uint32_t c; uint64_t f;
		bbg_hash_mem(loose_rel[i], strlen(loose_rel[i]), &c, &f);
		h += (f ^ x.fnv ^ ((uint64_t)x.crc << 32) ^ x.len) * 0x9e3779b97f4a7c15ull;
	}
	return h;
}

typedef struct { uint64_t h; } state_walk;
static void state_each(const char *path, bool dir, const unsigned char *data, size_t len, void *context)
{
	state_walk *s = context;
	if (strstr(path, ".bb-fence")) return;
	uint32_t c; uint64_t f;
	bbg_hash_mem(path, strlen(path), &c, &f);
	s->h = (s->h ^ f ^ dir) * 1099511628211ull;
	if (!dir) { digest d = dig(data, len); s->h = (s->h ^ d.fnv ^ d.len) * 1099511628211ull; }
}

static uint64_t state_sig(void)
{
	state_walk s = {14695981039346656037ull};
	fk_walk(state_each, &s);
	return s.h;
}

typedef struct { bool next, build; unsigned nexts; } tx_left;
static void tx_each(const char *path, bool dir, const unsigned char *data, size_t len, void *context)
{
	(void)data; (void)len;
	tx_left *t = context;
	if (!dir || strncmp(path, S_DIR "/.gen-", strlen(S_DIR "/.gen-"))) return;
	if (strstr(path, "-next") && !strchr(path + strlen(S_DIR) + 1, '/')) { t->next = true; t->nexts++; }
	if (strstr(path, "-build") && !strchr(path + strlen(S_DIR) + 1, '/')) t->build = true;
}

/* ---- the production-like caller: route, recover, compare, ask, answer ------------------------------------------ */
enum { ANSWER_OLDER, ANSWER_KEEP, ANSWER_NONE };
typedef struct { bbg_item it[LOOSE]; unsigned n; char snap[1024]; size_t snap_len; } loose_src;

/* The complete loose inventory, absences included, as the card shows it now (read through bbfs: counted). */
static bbfs_rc loose_inventory(loose_src *l)
{
	memset(l, 0, sizeof *l);
	int w = snprintf(l->snap, sizeof l->snap, "SNAP\n");
	for (unsigned i = 0; i < LOOSE; i++) {
		uint64_t s; uint32_t c; uint64_t f;
		bbfs_rc rc = bbg_hash(loose_path[i], &s, &c, &f);
		if (rc == BBFS_ABSENT) { w += snprintf(l->snap + w, sizeof l->snap - (size_t)w, "%u absent\n", i); continue; }
		if (rc != BBFS_OK) return rc;
		w += snprintf(l->snap + w, sizeof l->snap - (size_t)w, "%u %llu %08x %016llx\n", i, (unsigned long long)s,
			(unsigned)c, (unsigned long long)f);
		bbg_item *it = &l->it[l->n++];
		it->src = loose_path[i];
		snprintf(it->rel, sizeof it->rel, "%s", loose_rel[i]);
		it->has_expect = true;
		it->size = s; it->crc = c; it->fnv = f;
	}
	l->snap_len = (size_t)w;
	return BBFS_OK;
}

static bool loose_item(unsigned index, bbg_item *out, void *context)
{
	const loose_src *l = context;
	if (index >= l->n) return false;
	*out = l->it[index];
	return true;
}

static void (*edit_during_copy)(void);
static bool loose_same(void *context)
{
	const loose_src *l = context;
	if (edit_during_copy) { edit_during_copy(); edit_during_copy = NULL; }
	loose_src now;
	return loose_inventory(&now) == BBFS_OK && now.snap_len == l->snap_len && !memcmp(now.snap, l->snap, now.snap_len);
}

typedef struct { bbg_result r; int asked; } launch_out;
static launch_out launch(int answer)
{
	launch_out o = {BBG_FAILED, 0};
	if (!bbg_boot("sd/Saves")) { o.r = BBG_UNKNOWN; return o; }
	if (!(game.lease = bbg_lease_take(OWNER))) { o.r = BBG_BUSY; return o; }
	loose_src l;
	bool is_dir = false;
	bbfs_rc found = bbfs_stat(G_DIR, &is_dir, NULL);
	if (found == BBFS_ABSENT) {                                  /* the route has no folder: finish a committed move */
		bbg_game probe = game;
		char where[BBG_PATH];
		probe.game_dir[0] = 0;
		o.r = bbg_recover_find(&probe, where);
		if (o.r == BBG_OK && strcmp(where, G_DIR)) FAIL("a first move installed to %s", where);
		if (o.r != BBG_OK && o.r != BBG_ABSENT) goto out;
	} else if (found != BBFS_OK) { o.r = BBG_UNKNOWN; goto out; }
	o.r = bbg_recover(&game);
	if (o.r == BBG_ABSENT) {                                     /* the first move: no question */
		if (loose_inventory(&l) != BBFS_OK) { o.r = BBG_UNKNOWN; goto out; }
		bbg_source src = {.kind = BBG_KIND_MOVE, .count = l.n, .item = loose_item, .still_same = loose_same, .context = &l, .receipt = l.snap, .receipt_len = l.snap_len};
		o.r = bbg_swap(&game, &src);
		goto out;
	}
	if (o.r != BBG_OK) goto out;
	bbg_dir gh;
	(void)bbg_open_dir(&game, G_DIR, &gh);
	o.r = bbg_recover_file(&gh, BBG_RECEIPT, ASIDE);
	if (o.r != BBG_OK) goto out;
	char *receipt = NULL;
	size_t rlen = 0;
	if (bbg_dir_slurp(&gh, BBG_RECEIPT, 4096, &receipt, &rlen) != BBFS_OK || loose_inventory(&l) != BBFS_OK) {
		free(receipt);
		o.r = BBG_UNKNOWN;
		goto out;
	}
	bool same = rlen == l.snap_len && !memcmp(receipt, l.snap, rlen);
	free(receipt);
	if (same) goto out;
	o.asked = 1;                                                 /* the question card */
	if (answer == ANSWER_OLDER) {
		bbg_source src = {.kind = BBG_KIND_OLDER, .count = l.n, .item = loose_item, .still_same = loose_same, .context = &l, .receipt = l.snap, .receipt_len = l.snap_len};
		o.r = bbg_swap(&game, &src);
	} else if (answer == ANSWER_KEEP) {
		o.r = bbg_replace_file(&gh, BBG_RECEIPT, l.snap, l.snap_len, ASIDE);
	}
out:
	bbg_lease_drop(OWNER, game.lease);
	return o;
}

/* ---- scenarios ------------------------------------------------------------------------------------------------ */
typedef struct scn scn;
struct scn {
	const char *name;
	void (*setup)(void);
	launch_out (*action)(void);
	int answer;                 /* what a restart answers when asked */
	bool never_asks;
	int expect;                 /* final generation rule */
};
enum { EXPECT_LOOSE, EXPECT_INITIAL, EXPECT_EITHER_WHOLE, EXPECT_HOLD_OR_WHOLE, EXPECT_FIRST };

static uint64_t sig_initial, sig_whole, sig_loose;
static bool g_at_start;
static unsigned nexts_at_start;
static char receipt_initial[1024];
static size_t receipt_initial_len;
static digest required[64];
static unsigned nrequired;

static void require_each(const char *path, bool dir, const unsigned char *data, size_t len, void *context)
{
	const char *r = context;
	size_t rl = strlen(r);
	if (dir || strncmp(path, r, rl) || path[rl] != '/' || bbg_is_control(path + rl + 1)) return;
	if (nrequired < 64) required[nrequired++] = dig(data, len);
}

static void require_tree(const char *root)
{
	fk_walk(require_each, (void *)root);
}

static void require_loose(void)
{
	for (unsigned i = 0; i < LOOSE; i++) {
		const unsigned char *d; size_t n;
		if (fk_get(loose_path[i], &d, &n) && nrequired < 64) required[nrequired++] = dig(d, n);
	}
}

static void card_start(void)
{
	cur_k = cur_k2 = 0;
	fk_reset();
	bbg_test_reboot();
	id_counter = 0;
	edit_during_copy = NULL;
	fk_mkdir_p(S_DIR);
	put_pattern(loose_path[0], 8192, 1);
	put_pattern(loose_path[1], 20000, 2);
	put_pattern(loose_path[2], 3000, 3);
	fk_settle();
}

static void card_start_empty(void)
{
	card_start();
	for (unsigned i = 0; i < LOOSE; i++) fk_remove(loose_path[i]);
	fk_settle();
}

/* G made by a real first move, then played; the old location changed since (a 0.9.5 session). */
static void setup_changed(void)
{
	card_start();
	launch_out o = launch(ANSWER_NONE);
	if (o.r != BBG_OK) FAIL("setup first move: %d", o.r);
	put_pattern(G_DIR "/Slot 1/" SAVE_NAME ".sav", 8192, 11);     /* play */
	put_pattern(G_DIR "/Cheats.cht", 700, 12);
	put_pattern(loose_path[0], 8192, 21);                         /* the 0.9.5 session */
	fk_remove(loose_path[2]);
	put_pattern(loose_path[3], 20000, 23);
	fk_settle();
}

static void setup_empty(void)
{
	setup_changed();
	for (unsigned i = 0; i < LOOSE; i++) fk_remove(loose_path[i]);
	fk_settle();
}

static void setup_restore(void)
{
	setup_changed();
	bbg_test_reboot();
	launch_out o = launch(ANSWER_OLDER);
	if (o.r != BBG_OK || !o.asked) FAIL("setup use-older: %d", o.r);
	fk_settle();
}

static void setup_hold(void)
{
	setup_restore();
	fk_put(G_DIR "/.bb-tx/manifest", "old journal", 11);         /* a development-branch journal: H6 */
	fk_settle();
}

static void setup_hold_no_live(void)
{
	setup_restore();
	/* the old location back as the whole backup's receipt recorded it, so the restored copy is not asked about */
	put_pattern(loose_path[0], 8192, 1);
	put_pattern(loose_path[2], 3000, 3);
	fk_remove(loose_path[3]);
	fk_remove_tree(G_DIR);                                        /* the live folder gone (outside the model) */
	fk_put(S_DIR "/.gen-" OWNER "-10000000000000ff-next/.gen.unsettled", "broken", 6);   /* and a broken transaction */
	fk_settle();
}

static launch_out act_launch_older(void) { return launch(ANSWER_OLDER); }
static launch_out act_launch_keep(void) { return launch(ANSWER_KEEP); }
static launch_out act_launch_none(void) { return launch(ANSWER_NONE); }

static launch_out act_restore(void)
{
	launch_out o = {BBG_FAILED, 0};
	if (!bbg_boot("sd/Saves") || !(game.lease = bbg_lease_take(OWNER))) return o;
	bbg_whole w[4];
	int n = bbg_whole_list(&game, w, 4);
	o.r = n == 1 ? bbg_restore(&game, w[0].dir) : BBG_FAILED;
	bbg_lease_drop(OWNER, game.lease);
	return o;
}

static launch_out act_hold_restore(void)
{
	launch_out o = {BBG_FAILED, 0};
	if (!bbg_boot("sd/Saves") || !(game.lease = bbg_lease_take(OWNER))) return o;
	o.r = bbg_recover(&game);
	if (o.r == BBG_HOLD) {
		bbg_whole w[4];
		int n = bbg_whole_list(&game, w, 4);
		o.r = n == 1 ? bbg_hold_restore(&game, w[0].dir) : BBG_FAILED;
	}
	bbg_lease_drop(OWNER, game.lease);
	return o;
}

/* A hold with no live folder and a broken transaction: the way out must still know where the game lives (its
 * newest whole backup says), not trust the broken tree. */
static launch_out act_hold_discover(void)
{
	launch_out o = {BBG_FAILED, 0};
	if (!bbg_boot("sd/Saves") || !(game.lease = bbg_lease_take(OWNER))) return o;
	bbg_game probe = game;
	char where[BBG_PATH];
	probe.game_dir[0] = 0;
	o.r = bbg_recover_find(&probe, where);
	if (o.r == BBG_HOLD) {
		if (strcmp(where, G_DIR)) FAIL("HoldDiscoversLiveName: a hold without its folder did not find its live name");
		bbg_whole w[4];
		int n = bbg_whole_list(&game, w, 4);
		o.r = n == 1 ? bbg_hold_restore(&game, w[0].dir) : BBG_FAILED;
	}
	bbg_lease_drop(OWNER, game.lease);
	return o;
}

static const scn scenarios[] = {
	{"FirstMove", card_start, act_launch_none, ANSWER_NONE, true, EXPECT_FIRST},
	{"UseOlder", setup_changed, act_launch_older, ANSWER_OLDER, false, EXPECT_LOOSE},
	{"KeepCurrent", setup_changed, act_launch_keep, ANSWER_KEEP, false, EXPECT_INITIAL},
	{"UseOlder_EmptyOldSide", setup_empty, act_launch_older, ANSWER_OLDER, false, EXPECT_LOOSE},
	{"RestoreWhole", setup_restore, act_restore, ANSWER_NONE, true, EXPECT_EITHER_WHOLE},
	{"HoldRestore", setup_hold, act_hold_restore, ANSWER_NONE, true, EXPECT_HOLD_OR_WHOLE},
	{"HoldDiscoversLiveName", setup_hold_no_live, act_hold_discover, ANSWER_NONE, true, EXPECT_HOLD_OR_WHOLE},
	{"FirstEmpty", card_start_empty, act_launch_none, ANSWER_NONE, true, EXPECT_FIRST},
};

static void whole_each(const char *path, bool dir, const unsigned char *data, size_t len, void *context)
{
	(void)data; (void)len;
	const char *w = BACKUP "/Whole/";
	if (dir && !strncmp(path, w, strlen(w)) && !strchr(path + strlen(w), '/') && path[strlen(w)] != '.')
		snprintf(context, FK_PATH, "%s", path);
}

static void pre_image_each(const char *path, bool dir, const unsigned char *data, size_t len, void *context)
{
	(void)dir; (void)data; (void)len;
	if (strstr(path, G_DIR "/" BBG_RECEIPT ".o-")) *(bool *)context = true;
}

/* What the setup left: the generations whose bytes must never be lost, and their signatures. */
static void record_start(const scn *s)
{
	nrequired = 0;
	require_tree(G_DIR);
	require_tree(BACKUP "/Whole");
	require_loose();
	sig_initial = gen_sig(G_DIR, NULL);
	g_at_start = fk_exists(G_DIR);
	tx_left t0 = {false, false, 0};
	fk_walk(tx_each, &t0);
	nexts_at_start = t0.nexts;
	sig_loose = loose_sig();
	sig_whole = 0;
	if (s->expect == EXPECT_EITHER_WHOLE || s->expect == EXPECT_HOLD_OR_WHOLE) {
		/* the only whole backup holds the played generation */
		char found[FK_PATH] = "";
		fk_walk(whole_each, found);
		if (!found[0]) FAIL("no whole backup after setup");
		sig_whole = gen_sig(found, NULL);
	}
	const unsigned char *d; size_t n;
	receipt_initial_len = 0;
	if (fk_get(G_DIR "/" BBG_RECEIPT, &d, &n) && n < sizeof receipt_initial) {
		memcpy(receipt_initial, d, n);
		receipt_initial_len = n;
	}
}

/* Not committed: the live folder is the starting generation with its starting receipt and nothing in flight. */
static bool committed_now(void)
{
	tx_left t = {false, false, 0};
	fk_walk(tx_each, &t);
	if (!g_at_start) return fk_exists(G_DIR) || t.nexts > nexts_at_start;   /* a broken next at the start is not a commit */
	if (t.next || !fk_exists(G_DIR)) return true;
	if (gen_sig(G_DIR, NULL) != sig_initial) return true;
	const unsigned char *d; size_t n;
	bool has = fk_get(G_DIR "/" BBG_RECEIPT, &d, &n);
	if (has != (receipt_initial_len > 0) || (has && (n != receipt_initial_len || memcmp(d, receipt_initial, n)))) return true;
	bool hit = false;
	fk_walk(pre_image_each, &hit);
	return hit;
}

static void check_bytes(const char *when)
{
	content_set *c = calloc(1, sizeof *c);
	c->prefix[0] = G_DIR "/";
	c->prefix[1] = BACKUP "/Whole/";
	c->prefix[2] = BACKUP "/Set aside/";
	c->prefix[3] = "sd/old/";
	fk_walk(collect_content, c);
	for (unsigned i = 0; i < nrequired; i++)
		if (!has_content(c, required[i])) FAIL("%s: a generation byte set is gone (required %u)", when, i);
	free(c);
}

/* The settled end state of a case, then one more launch: no question, nothing changes. */
static void check_final(const scn *s, launch_out o, bool was_committed)
{
	tx_left t = {false, false, 0};
	fk_walk(tx_each, &t);
	bool hold_expected = s->expect == EXPECT_HOLD_OR_WHOLE && !was_committed;
	if (hold_expected) {
		if (o.r != BBG_HOLD) FAIL("uncommitted hold-restore: hold expected, got %d", o.r);
		if (gen_sig(G_DIR, NULL) != sig_initial) FAIL("a held folder changed");
	} else {
		if (o.r != BBG_OK) FAIL("final launch result %d", o.r);
		if (t.next || t.build) FAIL("transaction directories left behind");
		if (!fk_exists(G_DIR "/" BBG_GEN) || fk_exists(G_DIR "/" BBG_GEN_UNSETTLED)) FAIL("live folder not settled");
		if (!fk_exists(G_DIR "/Slot 1")) FAIL("GenerationShape: the live folder has no Slot 1 (the next launch cannot find it)");
		uint64_t g = gen_sig(G_DIR, NULL);
		switch (s->expect) {
		case EXPECT_LOOSE: case EXPECT_FIRST:
			if (g != sig_loose) FAIL("live folder is not the older generation"); break;
		case EXPECT_INITIAL:
			if (g != sig_initial) FAIL("live folder is not the kept generation"); break;
		case EXPECT_EITHER_WHOLE: case EXPECT_HOLD_OR_WHOLE:
			if (g != (was_committed ? sig_whole : sig_initial)) FAIL("live folder is not one whole generation"); break;
		}
	}
	if (loose_sig() != sig_loose) FAIL("the old location was changed");
	/* RecordedSaveName: the live generation records the name it was first published with, and holds that file */
	if (fk_exists(G_DIR "/" BBG_GEN)) {
		const unsigned char *d;
		size_t n;
		if (!fk_get(G_DIR "/" BBG_GEN, &d, &n) || !has_bytes(d, n, "\nN " SAVE_NAME "\n", sizeof SAVE_NAME + 3))
			FAIL("RecordedSaveName: the live generation's manifest does not record the save name");
		bool from_loose = !hold_expected && (s->expect == EXPECT_LOOSE || s->expect == EXPECT_FIRST);
		bool battery = from_loose ? fk_exists(loose_path[0]) : true;          /* an empty old side has none */
		if (fk_exists(G_DIR "/Slot 1/" SAVE_NAME ".sav") != battery)
			FAIL("RecordedSaveName: the recorded save is %s the tree", battery ? "not in" : "unexpectedly in");
	}
	check_bytes("final");
	uint64_t before = state_sig();
	bbg_test_reboot();
	launch_out again = launch(s->answer);
	if (again.asked) FAIL("asked again after a settled answer");
	if (again.r != o.r) FAIL("second launch result %d vs %d", again.r, o.r);
	if (state_sig() != before) FAIL("a second recovery changed the card");
}

/* ---- the sweep engine ------------------------------------------------------------------------------------------ */
static jmp_buf jb;
typedef struct { unsigned long cases, nested, ordinals, nested_ordinals; } tally;

/* Run the scenario's action, cut before call k (0: no cut). True when the cut happened. */
static bool run_action(const scn *s, unsigned long k)
{
	s->setup();
	record_start(s);
	bbg_test_reboot();
	fk_arm(k, &jb);
	if (setjmp(jb)) return true;
	launch_out o = s->action();
	(void)o;
	fk_disarm();
	return false;
}

/* Restart after a crash; optionally cut that run before call k2. True when the k2 cut happened. */
static bool run_restart(const scn *s, unsigned long k2, launch_out *o, bool *committed)
{
	*committed = committed_now();
	bbg_test_reboot();
	fk_arm(k2, &jb);
	if (setjmp(jb)) return true;
	*o = launch(s->answer);
	fk_disarm();
	return false;
}

static uint64_t seen[1 << 16];
static unsigned nseen;
static bool first_time(uint64_t h)
{
	for (unsigned i = 0; i < nseen; i++) if (seen[i] == h) return false;
	if (nseen < sizeof seen / sizeof *seen) seen[nseen++] = h;
	return true;
}

static void after_restart(const scn *s, launch_out o, bool committed)
{
	if (s->never_asks && o.asked) FAIL("a question that this scenario never asks");
	if (!s->never_asks && o.asked != !committed) FAIL("asked=%d but committed=%d", o.asked, committed);
	check_final(s, o, committed || (s->expect == EXPECT_HOLD_OR_WHOLE && gen_sig(G_DIR, NULL) == sig_whole));
}

/* Recreate the image of (k, mask, tear): deterministic. */
static void image(const scn *s, unsigned long k, unsigned mask, int tear)
{
	if (!run_action(s, k)) FAIL("ordinal not reached");
	fk_crash(mask, tear);
}

static void sweep(const scn *s, tally *t, bool nested)
{
	scenario = s->name;
	cur_k = cur_k2 = 0;
	run_action(s, 0);
	unsigned long K = fk_calls();
	t->ordinals += K;
	for (unsigned long k = 1; k <= K; k++) {
		cur_k = k;
		if (!run_action(s, k)) FAIL("ordinal %lu of %lu not reached", k, K);
		unsigned masks = 1u << fk_window(), tears = fk_open_writers() ? FK_TEARS : 1;
		for (unsigned mask = 0; mask < masks; mask++)
			for (unsigned tear = 0; tear < tears; tear++) {
				cur_mask = mask; cur_tear = tear; cur_k2 = 0;
				image(s, k, mask, (int)tear);
				check_bytes("after the cut");
				launch_out o;
				bool committed;
				run_restart(s, 0, &o, &committed);
				after_restart(s, o, committed);
				t->cases++;
				if (!nested) continue;
				image(s, k, mask, (int)tear);
				if (!first_time(state_sig() ^ fk_window_sig() * 31 ^ (uint64_t)fk_open_writers() << 56)) continue;
				run_restart(s, 0, &o, &committed);
				unsigned long K2 = fk_calls();
				t->nested_ordinals += K2;
				for (unsigned long k2 = 1; k2 <= K2; k2++) {
					cur_k2 = k2;
					image(s, k, mask, (int)tear);
					bool c1;
					if (!run_restart(s, k2, &o, &c1)) FAIL("recovery ordinal %lu of %lu not reached", k2, K2);
					unsigned m2 = 1u << fk_window(), t2 = fk_open_writers() ? 2 : 1;
					for (unsigned mm = 0; mm < m2; mm++)
						for (unsigned tt = 0; tt < t2; tt++) {
							if (mm || tt) {
								image(s, k, mask, (int)tear);
								run_restart(s, k2, &o, &c1);
							}
							fk_crash(mm, tt ? FK_TEAR_ZERO : FK_TEAR_ASIS);
							check_bytes("after a cut inside recovery");
							run_restart(s, 0, &o, &committed);
							after_restart(s, o, committed);
							t->nested++;
						}
				}
			}
	}
}

/* ---- named checks ----------------------------------------------------------------------------------------------- */
static unsigned long commit_ordinal(const scn *s)
{
	run_action(s, 0);
	unsigned long K = fk_calls();
	for (unsigned long k = 1; k <= K; k++) {
		const fk_call *c = fk_trace(k);
		if (c && c->kind == FK_RENAME && strstr(c->b, "-next")) return k;
	}
	FAIL("no commit rename in the trace");
}

static void settle_once(void)
{
	scenario = "SettleOnce";
	card_start();
	fk_arm(0, NULL);
	if (launch(ANSWER_NONE).r != BBG_OK) FAIL("first move");
	bool settled = false;
	unsigned reopened = 0;
	unsigned long after = 0;
	for (unsigned long k = 1; k <= fk_calls(); k++) {
		const fk_call *c = fk_trace(k);
		if (!c) FAIL("trace overflow");
		if (c->kind == FK_RENAME && !strcmp(c->b, G_DIR "/" BBG_GEN)) settled = true;
		if (settled && !after && c->kind == FK_STAT && !strcmp(c->a, G_DIR "/" BBG_GEN)) after = k;
		if (settled && c->kind == FK_OPEN && !strcmp(c->a, G_DIR "/" BBG_GEN)) reopened++;
	}
	printf("SettleOnce: %lu calls, %u manifest reopens after settle\n", fk_calls(), reopened);
	if (!settled || reopened) FAIL("expected one settle without reopening the manifest");

	if (!after) FAIL("settled name never checked");
	card_start();
	fk_arm(0, NULL);
	fk_fail(after, BBFS_ERR);
	launch_out o = launch(ANSWER_NONE);
	fk_fail(0, BBFS_OK);
	if (o.r != BBG_UNKNOWN) FAIL("I/O error after settle returned %d", o.r);
	fk_settle();
	bbg_test_reboot();
	if (launch(ANSWER_NONE).r != BBG_OK || gen_sig(G_DIR, NULL) != loose_sig()) FAIL("restart after I/O error");

	/* Restart with a valid unsettled tree but a caller requiring an additional directory.
	 * The manifest alone cannot establish the shape this caller needs. */
	if (bbfs_rename(G_DIR "/" BBG_GEN, G_DIR "/" BBG_GEN_UNSETTLED) != BBFS_OK) FAIL("stage unsettled");
	fk_settle();
	bbg_test_reboot();
	static const char *const extra[] = {"Slot 1", "Slot 2", NULL};
	game.dirs = extra;
	if (launch(ANSWER_NONE).r != BBG_HOLD) FAIL("missing required directory accepted");
	game.dirs = shape;
	if (launch(ANSWER_NONE).r != BBG_OK) FAIL("original shape unavailable");
}

static void answered_definition(void)
{
	const scn *s = &scenarios[1];
	scenario = "Answered_CutBeforeCommit_AsksAgain";
	unsigned long kc = commit_ordinal(s);
	cur_k = kc;
	image(s, kc, 0, FK_TEAR_ASIS);
	uint64_t g_before = gen_sig(G_DIR, NULL);
	if (g_before != sig_initial || loose_sig() != sig_loose) FAIL("generations changed before the commit");
	launch_out o; bool committed;
	run_restart(s, 0, &o, &committed);
	if (committed || o.asked != 1) FAIL("not asked again after a cut before the commit");
	after_restart(s, o, committed);
	scenario = "Answered_CutAfterCommit_FinishesForward";
	cur_k = kc + 1;
	image(s, kc + 1, 0, FK_TEAR_ASIS);
	run_restart(s, 0, &o, &committed);
	if (!committed || o.asked) FAIL("asked again after the commit");
	after_restart(s, o, committed);
	printf("Answered: cut before the commit asks again (both generations byte-identical); after it finishes forward\n");
}

static void eio_sweep(const scn *s)
{
	scenario = s->name;
	run_action(s, 0);
	unsigned long K = fk_calls();
	for (unsigned long k = 1; k <= K; k++) {
		cur_k = k;
		s->setup();
		record_start(s);
		bbg_test_reboot();
		fk_arm(0, NULL);
		fk_fail(k, BBFS_ERR);
		s->action();
		fk_fail(0, BBFS_OK);
		check_bytes("after an I/O error");
		launch_out o; bool committed;
		run_restart(s, 0, &o, &committed);
		after_restart(s, o, committed);
	}
	printf("%s: an I/O error at each of %lu calls leaves both generations and finishes on the next launch\n", s->name, K);
}

static void edit_loose(void) { put_pattern(loose_path[1], 20000, 99); }
static void edit_during_question(void)
{
	scenario = "EditDuringQuestion";
	setup_changed();
	record_start(&scenarios[1]);
	bbg_test_reboot();
	edit_during_copy = edit_loose;
	launch_out o = launch(ANSWER_OLDER);
	if (o.r != BBG_CHANGED || !o.asked) FAIL("an edit during the copy must abandon the answer (%d)", o.r);
	if (gen_sig(G_DIR, NULL) != sig_initial) FAIL("the live folder changed");
	bbg_test_reboot();
	o = launch(ANSWER_OLDER);
	if (!o.asked || o.r != BBG_OK) FAIL("the edited old side must be asked again");
	if (gen_sig(G_DIR, NULL) != loose_sig()) FAIL("the newest old side was not installed");
	printf("EditDuringQuestion: abandoned, nothing changed, asked again, newest old side installed\n");
}

static void card_full(void)
{
	scenario = "CardFull";
	setup_changed();
	record_start(&scenarios[1]);
	uint64_t before = state_sig();
	for (int i = 0; i < 3; i++) {
		fk_free = 1000;
		bbg_test_reboot();
		launch_out o = launch(ANSWER_OLDER);
		if (o.r != BBG_NO_SPACE || !o.asked) FAIL("card full: asked and refused expected (%d)", o.r);
		if (state_sig() != before) FAIL("card full changed the card");
	}
	fk_free = UINT64_MAX / 2;
	bbg_test_reboot();
	launch_out o = launch(ANSWER_OLDER);
	if (!o.asked || o.r != BBG_OK || gen_sig(G_DIR, NULL) != sig_loose) FAIL("after space is freed the answer installs");
	printf("CardFull: asked and refused 3 launches in a row with the card unchanged, installed once there is room\n");
}

static void *fence_in_thread(void *ok)
{
	*(bool *)ok = bbg_fence();
	return NULL;
}

static void lease_and_fence(void)
{
	scenario = "LeaseAndFence";
	card_start();
	bbg_test_reboot();
	uint32_t t = 0;
	if (!bbg_boot("sd/Saves") || !(t = bbg_lease_take(OWNER)) || bbg_lease_take(OWNER)) FAIL("one owner per game");
	bbg_game other = game;
	other.lease = t + 1;                                          /* someone else's token: refused */
	if (bbg_recover(&other) != BBG_BUSY) FAIL("LeaseToken: a call with another caller's reservation was accepted");
	bbg_lease_drop(OWNER, t + 1);
	if (!bbg_lease_valid(OWNER, t)) FAIL("LeaseToken: a wrong token dropped the owner's reservation");
	bbg_lease_drop(OWNER, t);
	fk_remove("sd/Saves/.bb-fence/a0");
	fk_remove("sd/Saves/.bb-fence/a1");
	fk_put("sd/Saves/.bb-fence/b0", "", 0);
	fk_put("sd/Saves/.bb-fence/b1", "", 0);
	if (!bbg_fence() || !bbg_fence()) FAIL("token repair");
	bool a0 = fk_exists("sd/Saves/.bb-fence/a0"), a1 = fk_exists("sd/Saves/.bb-fence/a1");
	bool b0 = fk_exists("sd/Saves/.bb-fence/b0"), b1 = fk_exists("sd/Saves/.bb-fence/b1");
	if (a0 == a1 || b0 == b1) FAIL("a token has both or neither name");
	/* FenceBoundedWait: a fence stuck in a stalled SD call makes another caller give up, not wait forever. */
	bool first = false;
	pthread_t th;
	fk_stall_ms = 7000;
	pthread_create(&th, NULL, fence_in_thread, &first);
	struct timespec nap = {0, 200000000L}, t0, t1;
	nanosleep(&nap, NULL);
	clock_gettime(CLOCK_MONOTONIC, &t0);
	bool second = bbg_fence();
	clock_gettime(CLOCK_MONOTONIC, &t1);
	pthread_join(th, NULL);
	long ms = (long)(t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
	if (second || !first || ms > 6000) FAIL("FenceBoundedWait: second fence %d after %ld ms (first %d)", second, ms, first);
	printf("LeaseAndFence: one owner per game; another caller's token refused; fence tokens repaired; a stalled fence "
		"refuses others after %ld ms\n", ms);
}

/* ---- single-file replacement ------------------------------------------------------------------------------------- */
#define FDIR "sd/Saves/Drawings"
static const bbg_game fgame = {.owner = OWNER};      /* a family folder: no owner record */
#define FASIDE "sd/Saves/Backups/drawings/Replaced"
static unsigned char file_new[3000], file_old[2500], file_bak[2600];
static int file_mode;   /* 0 first publication, 1 replace, 2 repair with a corrupt primary, 3 repair with none */
static digest file_must[4];
static unsigned nfile_must;

static void file_setup(void)
{
	fk_reset();
	bbg_test_reboot();
	id_counter = 0;
	fill(file_new, sizeof file_new, 41);
	fill(file_old, sizeof file_old, 42);
	fill(file_bak, sizeof file_bak, 43);
	fk_mkdir_p(FDIR);
	fk_mkdir_p("sd/Saves/Backups/drawings");
	nfile_must = 0;
	if (file_mode == 1) { fk_put(FDIR "/page.dat", file_old, sizeof file_old); file_must[nfile_must++] = dig(file_old, sizeof file_old); }
	if (file_mode == 2) { fk_put(FDIR "/page.dat", "torn", 4); file_must[nfile_must++] = dig((const unsigned char *)"torn", 4); }
	if (file_mode >= 2) { fk_put(FDIR "/page.dat.bak", file_bak, sizeof file_bak); file_must[nfile_must++] = dig(file_bak, sizeof file_bak); }
	fk_settle();
}

static void file_action(void)
{
	if (!bbg_boot("sd/Saves")) return;
	const unsigned char *data = file_mode >= 2 ? file_bak : file_new;
	size_t len = file_mode >= 2 ? sizeof file_bak : sizeof file_new;
	bbg_dir fd;
	(void)bbg_open_dir(&fgame, FDIR, &fd);
	bbg_replace_file(&fd, "page.dat", data, len, FASIDE);
}

static void file_left_each(const char *path, bool dir, const unsigned char *data, size_t len, void *context)
{
	(void)dir; (void)data; (void)len;
	if (strstr(path, FDIR "/page.dat.n-") || strstr(path, FDIR "/page.dat.o-")) *(bool *)context = true;
}

static void file_check(bool after_cut_only)
{
	content_set *c = calloc(1, sizeof *c);
	c->prefix[0] = FDIR "/";
	c->prefix[1] = FASIDE "/";
	fk_walk(collect_content, c);
	for (unsigned i = 0; i < nfile_must; i++)
		if (!has_content(c, file_must[i])) FAIL("a replaced file's bytes are gone");
	free(c);
	if (file_mode >= 2) {
		const unsigned char *d; size_t n;
		if (!fk_get(FDIR "/page.dat.bak", &d, &n) || n != sizeof file_bak || memcmp(d, file_bak, n))
			FAIL("the pinned fallback was touched");
	}
	if (after_cut_only) return;
	const unsigned char *d; size_t n;
	bool has = fk_get(FDIR "/page.dat", &d, &n);
	const unsigned char *want = file_mode >= 2 ? file_bak : file_new;
	size_t wl = file_mode >= 2 ? sizeof file_bak : sizeof file_new;
	bool is_new = has && n == wl && !memcmp(d, want, n);
	bool is_old = file_mode == 1 && has && n == sizeof file_old && !memcmp(d, file_old, n);
	bool is_bad = file_mode == 2 && has && n == 4 && !memcmp(d, "torn", 4);
	bool none = !has && (file_mode == 0 || file_mode == 3);
	if (!is_new && !is_old && !is_bad && !none) FAIL("the file is neither the old nor the new bytes");
	bool left = false;
	fk_walk(file_left_each, &left);
	if (left) FAIL("a stage or pre-image left beside the file");
}

/* Set up and cut before call k (0: run whole). True when the cut happened. */
static bool file_cut(unsigned long k)
{
	file_setup();
	fk_arm(k, &jb);
	if (setjmp(jb)) return true;
	file_action();
	fk_disarm();
	return false;
}

static void file_sweeps(void)
{
	static const char *const names[] = {"File_FirstPublication", "File_Replace", "File_RepairCorruptPrimary",
		"File_RepairAbsentPrimary"};
	for (file_mode = 0; file_mode < 4; file_mode++) {
		scenario = names[file_mode];
		file_cut(0);
		unsigned long K = fk_calls(), cases = 0;
		for (unsigned long k = 1; k <= K; k++) {
			cur_k = k;
			if (!file_cut(k)) FAIL("ordinal not reached");
			unsigned masks = 1u << fk_window(), tears = fk_open_writers() ? FK_TEARS : 1;
			for (unsigned mask = 0; mask < masks; mask++)
				for (unsigned tear = 0; tear < tears; tear++) {
					cur_mask = mask; cur_tear = tear;
					if (!file_cut(k)) FAIL("ordinal not reached");
					fk_crash(mask, (int)tear);
					file_check(true);
					bbg_test_reboot();
					if (!bbg_boot("sd/Saves")) FAIL("boot");
					bbg_dir fd;
					(void)bbg_open_dir(&fgame, FDIR, &fd);
					bbg_result r = bbg_recover_file(&fd, "page.dat", FASIDE);
					if (r != BBG_OK && r != BBG_ABSENT) FAIL("file recovery %d", r);
					file_check(false);
					if (bbg_recover_file(&fd, "page.dat", FASIDE) != r) FAIL("second file recovery differs");
					cases++;
				}
		}
		printf("%s: %lu ordinals reached, %lu cut cases recovered\n", names[file_mode], K, cases);
	}
}

/* NameFixedAtFirstPublication: the save name is recorded at the first move; a later title (the ROM renamed) does not
 * rename it: Use older and Earlier saves carry the recorded one into every generation and into the whole backup. */
static bool records_name(const char *manifest, const char *name)
{
	const unsigned char *d;
	size_t n;
	char line[BBG_SAVE_NAME + 4];
	snprintf(line, sizeof line, "\nN %s\n", name);
	return fk_get(manifest, &d, &n) && has_bytes(d, n, line, strlen(line));
}
static bool whole_records(const char *name)
{
	bbg_whole w[4];
	int n = bbg_whole_list(&game, w, 4);
	char m[BBG_PATH];
	for (int i = 0; i < n; i++)
		if (!bbg_path(m, w[i].dir, BBG_GEN) || !records_name(m, name)) return false;
	return n > 0;
}
static void name_fixed(void)
{
	scenario = "NameFixedAtFirstPublication";
	card_start();
	if (launch(ANSWER_NONE).r != BBG_OK) FAIL("first move");
	if (!records_name(G_DIR "/" BBG_GEN, SAVE_NAME)) FAIL("the first move did not record the name");
	snprintf(game.save_name, sizeof game.save_name, "Renamed");
	put_pattern(loose_path[0], 8192, 31);
	fk_settle();
	launch_out o = launch(ANSWER_OLDER);
	if (o.r != BBG_OK || !o.asked) FAIL("Use older: %d", o.r);
	if (!records_name(G_DIR "/" BBG_GEN, SAVE_NAME) || records_name(G_DIR "/" BBG_GEN, "Renamed"))
		FAIL("Use older did not carry the recorded name");
	if (!whole_records(SAVE_NAME)) FAIL("the whole backup does not keep the recorded name");
	if (!bbg_boot("sd/Saves") || !(game.lease = bbg_lease_take(OWNER))) FAIL("lease");
	bbg_whole w[4];
	int n = bbg_whole_list(&game, w, 4);
	bbg_result r = n > 0 ? bbg_restore(&game, w[0].dir) : BBG_FAILED;
	char got[BBG_SAVE_NAME];
	bbg_result rn = bbg_save_name(&game, got);
	bbg_lease_drop(OWNER, game.lease);
	if (r != BBG_OK || rn != BBG_OK || strcmp(got, SAVE_NAME)) FAIL("Earlier saves: %d, name %d '%s'", r, rn, got);
	snprintf(game.save_name, sizeof game.save_name, SAVE_NAME);
	printf("NameFixedAtFirstPublication: the recorded save name survives Use older, the whole backup and Earlier saves\n");
}

/* LockedInstallsAndParks: every rename that installs the live folder name or moves the live folder away
 * (an install, a hold restore's park, the outgoing generation) runs under the names lock, after its checks. */
static unsigned long locked_renames;
static void lock_check(int kind, const char *a, const char *b)
{
	if (kind != FK_RENAME || (strcmp(a, G_DIR) && strcmp(b, G_DIR))) return;
	if (!bbg_names_held()) FAIL("LockedInstallsAndParks: %s -> %s ran without the names lock", a, b);
	locked_renames++;
}

/* NamedSaveMissing (tree check): a whole backup whose manifest names its save while the tree lacks it is not whole:
 * putting it back is refused and the live folder is untouched. */
static void named_save_missing(void)
{
	scenario = "NamedSaveMissing";
	card_start();
	if (launch(ANSWER_NONE).r != BBG_OK) FAIL("first move");
	put_pattern(loose_path[0], 8192, 51);
	fk_settle();
	if (launch(ANSWER_OLDER).r != BBG_OK) FAIL("Use older");
	if (!bbg_boot("sd/Saves") || !(game.lease = bbg_lease_take(OWNER))) FAIL("lease");
	bbg_whole w[4];
	int n = bbg_whole_list(&game, w, 4);
	char gone[BBG_PATH + 32];
	if (n < 1 || snprintf(gone, sizeof gone, "%s/Slot 1/" SAVE_NAME ".sav", w[0].dir) >= (int)sizeof gone || !fk_exists(gone))
		FAIL("no whole backup with the named save");
	fk_remove(gone);
	fk_settle();
	uint64_t live = gen_sig(G_DIR, NULL);
	bbg_result r = bbg_restore(&game, w[0].dir);
	bbg_lease_drop(OWNER, game.lease);
	if (r == BBG_OK || gen_sig(G_DIR, NULL) != live) FAIL("a backup missing its named save was put back (%d)", r);
	printf("NamedSaveMissing: a backup whose manifest names a save the tree lacks is refused\n");
}

/* UnnamedGenerationRefused: a game's generation whose manifest records no save name (folders of the
 * test builds before names were recorded) is not a whole generation: putting such a backup back is refused, nothing
 * is renamed or guessed, the live folder is untouched. */
static void unnamed_generation_refused(void)
{
	scenario = "UnnamedGenerationRefused";
	card_start();
	if (launch(ANSWER_NONE).r != BBG_OK) FAIL("first move");
	put_pattern(loose_path[0], 8192, 61);
	fk_settle();
	if (launch(ANSWER_OLDER).r != BBG_OK) FAIL("Use older");
	if (!bbg_boot("sd/Saves") || !(game.lease = bbg_lease_take(OWNER))) FAIL("lease");
	bbg_whole w[4];
	int n = bbg_whole_list(&game, w, 4);
	if (n < 1) FAIL("no whole backup");
	const char *leaf = strrchr(w[0].dir, '/') + 1;
	char name[64], path[BBG_PATH + 64];
	snprintf(name, sizeof name, BBG_GEN_OUT "%s", leaf + 11);
	bbg_dir h;
	bbg_manifest m;
	if (bbg_open_dir(&game, w[0].dir, &h) != BBG_DIR_OURS || bbg_dir_manifest(&h, name, &m) != BBFS_OK) FAIL("read manifest");
	m.save_name[0] = 0;                                         /* the same generation, recording no name */
	snprintf(path, sizeof path, "%s/%s", w[0].dir, name);
	fk_remove(path);
	if (bbg_manifest_write(path, &m) != BBFS_OK) FAIL("write manifest");
	bbg_manifest_free(&m);
	fk_settle();
	uint64_t live = gen_sig(G_DIR, NULL);
	bbg_result r = bbg_restore(&game, w[0].dir);
	bbg_lease_drop(OWNER, game.lease);
	if (r == BBG_OK || gen_sig(G_DIR, NULL) != live) FAIL("a generation recording no save name was put back (%d)", r);
	printf("UnnamedGenerationRefused: a generation recording no save name is not whole: never restored or renamed\n");
}

/* RestoreIntoDeletedSystem: the system folder deleted outside the app while its whole backups
 * survive: Earlier saves makes the folder again and puts the copy back. */
static void restore_into_deleted_system(void)
{
	scenario = "RestoreIntoDeletedSystem";
	card_start();
	if (launch(ANSWER_NONE).r != BBG_OK) FAIL("first move");
	put_pattern(loose_path[0], 8192, 41);
	fk_settle();
	if (launch(ANSWER_OLDER).r != BBG_OK) FAIL("Use older");
	fk_remove_tree(S_DIR);
	fk_settle();
	if (!bbg_boot("sd/Saves") || !(game.lease = bbg_lease_take(OWNER))) FAIL("lease");
	bbg_whole w[4];
	int n = bbg_whole_list(&game, w, 4);
	bbg_result r = n > 0 ? bbg_hold_restore(&game, w[0].dir) : BBG_FAILED;
	bbg_result again = bbg_recover(&game);
	bbg_lease_drop(OWNER, game.lease);
	if (r != BBG_OK || again != BBG_OK || !fk_exists(G_DIR "/Slot 1")) FAIL("restore %d, then %d", r, again);
	printf("RestoreIntoDeletedSystem: a deleted system folder is made again by Earlier saves\n");
}

/* CutRenameTwins (RECHECK2 6): a cut inside a rename can leave both names (FAT writes the new entry before it clears
 * the old one). When both hold the same generation (identical manifest bytes), the stale name is renamed aside, never
 * deleted: on the card it may share its entries with the live one. Different bytes stay a hold. */
typedef struct { char path[64][FK_PATH]; unsigned char *data[64]; size_t len[64]; bool dir[64]; unsigned n; } tree_copy;
static void copy_each(const char *path, bool dir, const unsigned char *data, size_t len, void *context)
{
	tree_copy *t = context;
	size_t k = strlen(G_DIR);
	if (strncmp(path, G_DIR "/", k + 1) || t->n >= 64) return;
	snprintf(t->path[t->n], FK_PATH, "%s", path + k);
	t->dir[t->n] = dir;
	t->len[t->n] = len;
	t->data[t->n] = len ? malloc(len) : NULL;
	if (len) memcpy(t->data[t->n], data, len);
	t->n++;
}

static const char *set_aside_label;
static bool set_aside_found;
static void set_aside_each(const char *path, bool dir, const unsigned char *data, size_t len, void *context)
{
	(void)dir; (void)data; (void)len; (void)context;
	const char *top = BACKUP "/";   /* Set aside (folders) or Replaced (single files) */
	if (!strncmp(path, top, strlen(top)) && strstr(path + strlen(top), set_aside_label)) set_aside_found = true;
}

static void cut_rename_twins(void)
{
	scenario = "CutRenameTwins";
	const unsigned char *d;
	size_t n;
	for (int pair = 0; pair < 3; pair++) {
		card_start();
		if (launch(ANSWER_NONE).r != BBG_OK) FAIL("first move");
		uint64_t live = gen_sig(G_DIR, NULL);
		if (!fk_get(G_DIR "/" BBG_GEN, &d, &n)) FAIL("no .gen");
		unsigned char *man = malloc(n);
		memcpy(man, d, n);
		char next[FK_PATH] = "";
		if (pair == 2) {                         /* -next and live: the install rename cut, before S */
			bbg_dir gh;
			bbg_manifest m;
			if (bbg_open_dir(&game, G_DIR, &gh) != BBG_DIR_OURS || bbg_dir_manifest(&gh, BBG_GEN, &m) != BBFS_OK) FAIL("manifest");
			snprintf(next, sizeof next, S_DIR "/.gen-" OWNER "-%s-next", m.tx);
			bbg_manifest_free(&m);
			fk_remove(G_DIR "/" BBG_GEN);
			fk_put(G_DIR "/" BBG_GEN_UNSETTLED, man, n);
			tree_copy t = {.n = 0};
			fk_walk(copy_each, &t);
			for (unsigned i = 0; i < t.n; i++) {
				char to[FK_PATH * 2];
				snprintf(to, sizeof to, "%s%s", next, t.path[i]);
				if (t.dir[i]) fk_mkdir_p(to); else fk_put(to, t.data[i], t.len[i]);
				free(t.data[i]);
			}
		} else {                                 /* .gen.unsettled and .gen: the settle rename cut */
			if (pair == 1) man[n / 2] ^= 1;      /* not the same bytes: a hold */
			fk_put(G_DIR "/" BBG_GEN_UNSETTLED, man, n);
		}
		free(man);
		fk_settle();
		bbg_test_reboot();
		launch_out o = launch(ANSWER_NONE);
		const char *label = pair == 2 ? "-next" : "-unsettled";
		if (pair == 1) {
			if (o.r != BBG_HOLD || !fk_exists(G_DIR "/" BBG_GEN_UNSETTLED)) FAIL("two different manifests: %d", o.r);
			continue;
		}
		if (o.r != BBG_OK || o.asked || fk_exists(G_DIR "/" BBG_GEN_UNSETTLED) || !fk_exists(G_DIR "/" BBG_GEN)
			|| gen_sig(G_DIR, NULL) != live || (pair == 2 && fk_exists(next)))
			FAIL("pair %d: launch %d asked %d, live %s", pair, o.r, o.asked, gen_sig(G_DIR, NULL) == live ? "kept" : "changed");
		set_aside_label = label;
		set_aside_found = false;
		fk_walk(set_aside_each, NULL);
		if (!set_aside_found) FAIL("pair %d: the stale name is not under Set aside", pair);
		if (bbg_recover(&game) != BBG_BUSY && launch(ANSWER_NONE).r != BBG_OK) FAIL("pair %d: second launch", pair);
	}
	printf("CutRenameTwins: both names of one generation: the stale one renamed aside (both pairs); different bytes hold\n");
}

/* DowngradeTwins (RECHECK3 R2): a cut inside the rename that commits a downgrade answer leaves both names (FAT writes
 * the new entry before it clears the old one; the fake card's rename is whole, so the old name is made again with the
 * same bytes). Use older: the live folder and its outgoing copy in Whole; Keep current: the receipt and its pre-image.
 * The next start sets the stale name aside and finishes the same answer, without a question or a hold. */
static const char *twin_from, *twin_sub;
static char twin_to[FK_PATH];
static unsigned long twin_at;
static void twin_find(int kind, const char *a, const char *b)
{
	lock_check(kind, a, b);
	if (kind == FK_RENAME && !twin_at && !strcmp(a, twin_from) && strstr(b, twin_sub)) {
		twin_at = fk_calls();
		snprintf(twin_to, sizeof twin_to, "%s", b);
	}
}
typedef struct { char path[64][FK_PATH]; unsigned char *data[64]; size_t len[64]; bool dir[64]; unsigned n; } twin_tree;
static void twin_each(const char *path, bool dir, const unsigned char *data, size_t len, void *context)
{
	twin_tree *t = context;
	size_t k = strlen(twin_to);
	if (t->n >= 64 || strncmp(path, twin_to, k) || (path[k] && path[k] != '/')) return;
	snprintf(t->path[t->n], FK_PATH, "%s%s", twin_from, path + k);
	t->dir[t->n] = dir;
	t->len[t->n] = len;
	t->data[t->n] = len ? malloc(len) : NULL;
	if (len) memcpy(t->data[t->n], data, len);
	t->n++;
}
static void twin_case(const char *name, int answer, const char *from, const char *sub, const char *label)
{
	scenario = name;
	twin_from = from;
	twin_sub = sub;
	twin_at = 0;
	setup_changed();
	bbg_test_reboot();
	fk_before = twin_find;
	fk_arm(0, &jb);
	launch_out o = launch(answer);
	fk_disarm();
	fk_before = lock_check;
	if (!twin_at || o.r != BBG_OK) FAIL("no rename of %s (%d)", from, o.r);
	setup_changed();
	bbg_test_reboot();
	fk_arm(twin_at + 1, &jb);
	if (!setjmp(jb)) { (void)launch(answer); FAIL("not cut after the rename"); }
	fk_disarm();
	fk_crash(0, FK_TEAR_ASIS);
	if (fk_exists(from) || !fk_exists(twin_to)) FAIL("the rename of %s did not happen", from);
	twin_tree t = {.n = 0};
	fk_walk(twin_each, &t);
	for (unsigned i = 0; i < t.n; i++) {
		if (t.dir[i]) fk_mkdir_p(t.path[i]); else fk_put(t.path[i], t.data[i], t.len[i]);
		free(t.data[i]);
	}
	fk_settle();
	bbg_test_reboot();
	o = launch(ANSWER_NONE);
	set_aside_label = label;
	set_aside_found = false;
	fk_walk(set_aside_each, NULL);
	if (o.r != BBG_OK || o.asked || !set_aside_found) FAIL("after the cut: %d asked %d aside %d", o.r, o.asked, set_aside_found);
	if (answer == ANSWER_OLDER && gen_sig(G_DIR, NULL) != loose_sig()) FAIL("the older copy is not the live one");
	if (launch(ANSWER_NONE).r != BBG_OK) FAIL("second start");
	printf("%s: a cut inside the answer's rename left both names: the stale one set aside, the answer finished\n", name);
}

static void downgrade_twins(void)
{
	twin_case("DowngradeTwinUseOlder", ANSWER_OLDER, G_DIR, "/Whole/", "-live");
	twin_case("DowngradeTwinKeep", ANSWER_KEEP, G_DIR "/" BBG_RECEIPT, BBG_RECEIPT ".o", "-twin");
}

int main(int argc, char **argv)
{
	/* (no argument): everything once, with a second cut inside every recovery; --quick: no second cut;
	 * --nested NAME: only the scenario NAME with the second cut (run.sh runs those in parallel). */
	bool nested = argc < 2 || strcmp(argv[1], "--quick");
	const char *only = argc > 2 && !strcmp(argv[1], "--nested") ? argv[2] : NULL;
	bbg_set_hooks(next_id, fixed_now);
	fk_before = lock_check;
	if (only) {
		for (unsigned i = 0; i < sizeof scenarios / sizeof *scenarios; i++) {
			if (strcmp(scenarios[i].name, only)) continue;
			tally t = {0};
			sweep(&scenarios[i], &t, true);
			printf("%s: %lu ordinals reached, %lu cut cases; inside recovery: %lu ordinals reached, %lu cut cases\n",
				only, t.ordinals, t.cases, t.nested_ordinals, t.nested);
			return 0;
		}
		fprintf(stderr, "no scenario %s\n", only);
		return 2;
	}
	lease_and_fence();
	name_fixed();
	restore_into_deleted_system();
	named_save_missing();
	unnamed_generation_refused();
	cut_rename_twins();
	downgrade_twins();
	file_sweeps();
	settle_once();
	answered_definition();
	edit_during_question();
	card_full();
	unsigned long total = 0, total_nested = 0;
	for (unsigned i = 0; i < sizeof scenarios / sizeof *scenarios; i++) {
		tally t = {0};
		nseen = 0;
		memset(fk_kind_count, 0, sizeof fk_kind_count);
		sweep(&scenarios[i], &t, nested);
		printf("%s: %lu ordinals reached, %lu cut cases; inside recovery: %lu ordinals, %lu cut cases"
			" (calls: stat %lu mkdir %lu create %lu open %lu write %lu read %lu sync %lu close %lu rename %lu unlink %lu"
			" list %lu)\n", scenarios[i].name, t.ordinals, t.cases, t.nested_ordinals, t.nested,
			fk_kind_count[FK_STAT], fk_kind_count[FK_MKDIR], fk_kind_count[FK_CREATE], fk_kind_count[FK_OPEN],
			fk_kind_count[FK_WRITE], fk_kind_count[FK_READ], fk_kind_count[FK_SYNC], fk_kind_count[FK_CLOSE],
			fk_kind_count[FK_RENAME], fk_kind_count[FK_UNLINK], fk_kind_count[FK_LIST]);
		total += t.cases;
		total_nested += t.nested;
	}
	eio_sweep(&scenarios[1]);
	eio_sweep(&scenarios[2]);
	printf("gen-tx: all scenarios pass (%lu cut cases, %lu cut cases inside recovery); %lu live-name renames, all "
		"under the names lock\n", total, total_nested, locked_renames);
	return 0;
}
