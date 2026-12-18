/* Two owners on one card (fakefs.c, fault model M1 + M2): games A and B whose display names collide. A moves, answers
 * Use older, puts its earlier generation back (Earlier saves); then B launches for the first time. A cut lands before
 * every call of that sequence (with the last two directory operations lost every way and open files torn), then both
 * games launch again, in both orders. After each case: every game folder holds one owner's bytes only, A's first
 * generation is still on the card, neither game's folder sits in the other's backups, each owner has at most one live
 * folder, and both launches finish (no hold, no "another game's folder"). */
#include "bb_gen.h"
#include "bb_gen_internal.h"
#include "bb_owner_readers.h"
#include "fakefs.h"
#include "../common/save_name.h"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S_DIR "sd/Saves/GBA"
#define NAME1 S_DIR "/Game [ab12]"
#define NAME2 S_DIR "/(2) Game [ab12]"
#define NAME3 S_DIR "/(3) Game [ab12]"
enum { NAMES = 3 };
#define SAVE_NAME "Game"          /* both games' titles collide: so do their save names, recorded at first publication */
static const char *const names[NAMES] = {NAME1, NAME2, NAME3};
static const char *const shape[] = {"Slot 1", NULL};

typedef struct {
	const char *owner, *backup, *loose, *record;
	char tag;
	bbg_game g;
} owner_t;
static owner_t A = {.owner = "aaaaaaaaaaaaaaaa", .backup = "sd/Saves/Backups/gba-a", .loose = "sd/old/A.sav", .record = "RECORD-OF-A-0001", .tag = 'A'};
static owner_t B = {.owner = "bbbbbbbbbbbbbbbb", .backup = "sd/Saves/Backups/gba-b", .loose = "sd/old/B.sav", .record = "RECORD-OF-B-0002", .tag = 'B'};

static unsigned long cur_k;
static unsigned cur_mask, cur_tear;
static const char *order;
#define FAIL(...) do { fprintf(stderr, "FAIL TwoOwners k=%lu mask=%u tear=%u order=%s: ", cur_k, cur_mask, cur_tear, \
	order); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); exit(1); } while (0)

static uint64_t id_counter;
static uint64_t next_id(void) { return 0x2000000000000000ull + ++id_counter; }
static long long fixed_now(void) { return 1764800000; }

static void payload(char tag, unsigned version, unsigned char *b, size_t n)
{
	b[0] = (unsigned char)tag;
	for (size_t i = 1; i < n; i++) b[i] = (unsigned char)(tag * 7 + version * 31 + i * 13);
}

static void game_of(owner_t *o)
{
	memset(&o->g, 0, sizeof o->g);
	snprintf(o->g.owner, sizeof o->g.owner, "%s", o->owner);
	snprintf(o->g.system_dir, sizeof o->g.system_dir, "%s", S_DIR);
	snprintf(o->g.backup_dir, sizeof o->g.backup_dir, "%s", o->backup);
	o->g.dirs = shape;
	snprintf(o->g.save_name, sizeof o->g.save_name, SAVE_NAME);
	bbg_set_strong(&o->g, o->record, strlen(o->record));
}

/* The game's items: its record, its shape, its battery from the loose file (the bytes it was shown). */
typedef struct { owner_t *o; uint64_t size, fnv; uint32_t crc; } src_ctx;
static bool item(unsigned index, bbg_item *out, void *context)
{
	src_ctx *c = context;
	memset(out, 0, sizeof *out);
	if (index == 0) { out->data = c->o->record; out->len = strlen(c->o->record); snprintf(out->rel, sizeof out->rel, BBG_OWNER_RECORD); return true; }
	if (index == 1) { out->is_dir = true; snprintf(out->rel, sizeof out->rel, "Slot 1"); return true; }
	if (index == 2) {
		out->src = c->o->loose;
		snprintf(out->rel, sizeof out->rel, "Slot 1/" SAVE_NAME ".sav");
		out->has_expect = true;
		out->size = c->size; out->crc = c->crc; out->fnv = c->fnv;
		return true;
	}
	return false;
}
static bool same(void *context) { (void)context; return true; }

static bbg_result swap_loose(owner_t *o, bbg_kind kind)
{
	src_ctx c = {.o = o};
	bbfs_rc rc = bbg_hash(o->loose, &c.size, &c.crc, &c.fnv);
	if (rc != BBFS_OK) return BBG_UNKNOWN;
	bbg_source src = {.kind = kind, .count = 3, .item = item, .still_same = same, .context = &c};
	return bbg_swap(&o->g, &src);
}

static bool record_is(const char *dir, const owner_t *o)
{
	char path[BBG_PATH];
	const unsigned char *d;
	size_t n;
	snprintf(path, sizeof path, "%s/" BBG_OWNER_RECORD, dir);
	return fk_get(path, &d, &n) && n == strlen(o->record) && !memcmp(d, o->record, n);
}

/* A launch, as the route makes it: the owner's live folder by its record, else what its transactions install to,
 * else a first move to the first free name. */
static bbg_result launch(owner_t *o)
{
	if (!bbg_boot("sd/Saves")) return BBG_UNKNOWN;
	game_of(o);
	if (!(o->g.lease = bbg_lease_take(o->owner))) return BBG_BUSY;
	bbg_result r = BBG_FAILED;
	for (unsigned i = 0; i < NAMES; i++) {
		if (!record_is(names[i], o)) continue;
		snprintf(o->g.game_dir, sizeof o->g.game_dir, "%s", names[i]);
		r = bbg_recover(&o->g);
		goto out;
	}
	char where[BBG_PATH];
	o->g.game_dir[0] = 0;
	r = bbg_recover_find(&o->g, where);
	if (r == BBG_OK && where[0]) {
		snprintf(o->g.game_dir, sizeof o->g.game_dir, "%s", where);
		r = bbg_recover(&o->g);
		goto out;
	}
	if ((r == BBG_FOREIGN || r == BBG_HOLD) && where[0]) {         /* the hold card; Restore picks the newest copy */
		const char *dest = where;
		if (r == BBG_FOREIGN || (fk_exists(where) && !record_is(where, o))) {   /* another game's: a fresh name */
			dest = NULL;
			for (unsigned i = 0; !dest && i < NAMES; i++) if (!fk_exists(names[i])) dest = names[i];
			if (!dest) goto out;
		}
		snprintf(o->g.game_dir, sizeof o->g.game_dir, "%s", dest);
		bbg_whole w[4];
		int n = bbg_whole_list(&o->g, w, 4);
		r = n > 0 ? bbg_hold_restore(&o->g, w[0].dir) : BBG_HOLD;
		goto out;
	}
	if (r != BBG_ABSENT) goto out;
	r = BBG_TAKEN;
	for (unsigned i = 0; r == BBG_TAKEN && i < NAMES; i++) {
		if (fk_exists(names[i])) continue;
		snprintf(o->g.game_dir, sizeof o->g.game_dir, "%s", names[i]);
		r = swap_loose(o, BBG_KIND_MOVE);
	}
out:
	bbg_lease_drop(o->owner, o->g.lease);
	return r;
}

static unsigned char a0[4000], a1[4000], b0[3000];

static void card_start(void)
{
	fk_reset();
	bbg_test_reboot();
	id_counter = 0;
	fk_mkdir_p(S_DIR);
	payload('A', 0, a0, sizeof a0);
	payload('A', 1, a1, sizeof a1);
	payload('B', 0, b0, sizeof b0);
	fk_put(A.loose, a0, sizeof a0);
	fk_put(B.loose, b0, sizeof b0);
	fk_settle();
}

/* A moves, answers Use older, puts its first generation back; then B's first launch. */
static void sequence(void)
{
	if (launch(&A) != BBG_OK) FAIL("A's first move");
	fk_put(A.loose, a1, sizeof a1);
	if (!bbg_boot("sd/Saves")) FAIL("boot");
	game_of(&A);
	snprintf(A.g.game_dir, sizeof A.g.game_dir, "%s", NAME1);
	A.g.lease = bbg_lease_take(A.owner);
	if (swap_loose(&A, BBG_KIND_OLDER) != BBG_OK) FAIL("A's Use older");
	bbg_whole w[4];
	int n = bbg_whole_list(&A.g, w, 4);
	if (n < 1 || bbg_restore(&A.g, w[0].dir) != BBG_OK) FAIL("A's restore");
	bbg_lease_drop(A.owner, A.g.lease);
	if (launch(&B) != BBG_OK) FAIL("B's first launch");
}

static jmp_buf jb;
static bool run(unsigned long k)
{
	card_start();
	bbg_test_reboot();
	fk_arm(k, &jb);
	if (setjmp(jb)) return true;
	sequence();
	fk_disarm();
	return false;
}

/* ---- the checks ---------------------------------------------------------------------------------------------------- */
typedef struct { char dir[BBG_PATH]; char tag; } owned_dir;
typedef struct { owned_dir d[256]; unsigned n; bool a0_kept; const char *bad; char bad_path[BBG_PATH]; } scan_t;

static void find_owned(const char *path, bool dir, const unsigned char *data, size_t len, void *context)
{
	scan_t *s = context;
	(void)dir;
	size_t pl = strlen(path), rl = strlen("/" BBG_OWNER_RECORD);
	if (data && pl > rl && !strcmp(path + pl - rl, "/" BBG_OWNER_RECORD) && s->n < 256) {
		char tag = len == strlen(A.record) && !memcmp(data, A.record, len) ? 'A' :
			len == strlen(B.record) && !memcmp(data, B.record, len) ? 'B' : '?';
		snprintf(s->d[s->n].dir, BBG_PATH, "%.*s", (int)(pl - rl), path);
		s->d[s->n++].tag = tag;
	}
}

static void check_files(const char *path, bool dir, const unsigned char *data, size_t len, void *context)
{
	scan_t *s = context;
	if (dir || !data || !len) return;
	if (len == sizeof a0 && !memcmp(data, a0, len) && strncmp(path, "sd/old/", 7)) s->a0_kept = true;
	size_t pl = strlen(path);
	if (pl < 4 || strcmp(path + pl - 4, ".sav") || !strstr(path, "/Slot 1/")) return;   /* the payload */
	if (data[0] != 'A' && data[0] != 'B') return;                    /* a torn copy: its owner cannot be told */
	for (unsigned i = 0; i < s->n; i++) {
		size_t dl = strlen(s->d[i].dir);
		if (strncmp(path, s->d[i].dir, dl) || path[dl] != '/') continue;
		if (s->d[i].tag != '?' && data[0] != s->d[i].tag && !s->bad) { s->bad = "a folder holds another game's bytes"; snprintf(s->bad_path, BBG_PATH, "%s", path); }
	}
}

static void check_card(void)
{
	scan_t s = {0};
	fk_walk(find_owned, &s);
	fk_walk(check_files, &s);
	if (s.bad) FAIL("%s: %s", s.bad, s.bad_path);
	const unsigned char *loose;
	size_t ln;
	bool loose_a0 = fk_get(A.loose, &loose, &ln) && ln == sizeof a0 && !memcmp(loose, a0, ln);
	if (!loose_a0 && !s.a0_kept) FAIL("A's first generation is gone");
	unsigned live_a = 0, live_b = 0;
	for (unsigned i = 0; i < s.n; i++) {
		bool live = !strcmp(s.d[i].dir, NAME1) || !strcmp(s.d[i].dir, NAME2) || !strcmp(s.d[i].dir, NAME3);
		if (s.d[i].tag == '?' && live) FAIL("a live folder without a whole owner record: %s", s.d[i].dir);
		if (s.d[i].tag == '?') continue;                     /* a build cut while its record was written: set aside */
		if (!strncmp(s.d[i].dir, A.backup, strlen(A.backup)) && s.d[i].tag != 'A') FAIL("B's folder in A's backups: %s", s.d[i].dir);
		if (!strncmp(s.d[i].dir, B.backup, strlen(B.backup)) && s.d[i].tag != 'B') FAIL("A's folder in B's backups: %s", s.d[i].dir);
		for (unsigned k = 0; k < NAMES; k++)
			if (!strcmp(s.d[i].dir, names[k])) { if (s.d[i].tag == 'A') live_a++; else live_b++; }
	}
	if (live_a > 1 || live_b > 1) FAIL("an owner with two live folders (A %u, B %u)", live_a, live_b);
}

static unsigned long occupied, moved_on, held;
static int live_of(const owner_t *o)
{
	for (int i = 0; i < NAMES; i++) if (record_is(names[i], o)) return i;
	return -1;
}

/* mode 0: A then B; 1: B then A; 2: B first, then B's folder is moved onto the vacant name A installs to (outside
 * the fault model): A's launch puts its newest earlier copy back under a fresh name, or is held when it has none;
 * B's folder is never touched. */
static void restart_both(int mode)
{
	order = mode == 0 ? "A then B" : mode == 1 ? "B then A" : "B, then B occupies A's name, then A";
	bbg_test_reboot();
	if (mode == 2) {
		if (launch(&B) != BBG_OK) FAIL("B's launch before the occupation");
		int b = live_of(&B);
		if (live_of(&A) >= 0 || b < 0 || fk_exists(NAME1)) { check_card(); return; }   /* nothing vacant to occupy */
		if (bbfs_rename(names[b], NAME1) != BBFS_OK) FAIL("could not move B's folder");
		occupied++;
		bbg_result ra = launch(&A), rb = launch(&B);
		game_of(&A);
		bbg_whole w[1];
		bool a_has_whole = bbg_whole_list(&A.g, w, 1) > 0;
		if (rb != BBG_OK || live_of(&B) != 0) FAIL("B's folder was touched or B does not launch (%d)", rb);
		if (ra != BBG_OK && !(ra == BBG_HOLD && !a_has_whole)) FAIL("A neither moved on nor held (%d)", ra);
		if (ra == BBG_OK && (live_of(&A) <= 0 || launch(&A) != BBG_OK)) FAIL("A did not move on to a fresh name");
		if (ra == BBG_OK) moved_on++; else held++;
		check_card();
		return;
	}
	owner_t *first = mode ? &B : &A, *second = mode ? &A : &B;
	bbg_result r1 = launch(first), r2 = launch(second);
	if (r1 != BBG_OK || r2 != BBG_OK) FAIL("launches after the cut: %s %d, %s %d", first->owner, r1, second->owner, r2);
	check_card();
}

/* Handles (one owner, then a second): A has its live folder, an earlier copy, and a broken transaction folder of its
 * own name. Its owner record torn to 3 bytes (a cut while written) leaves it A's, damaged: the hold card's restore
 * parks it with the live folder and installs the copy. A whole record of another game there: the restore refuses
 * before anything moves, and both folders keep their bytes. */
#define BROKEN S_DIR "/.gen-aaaaaaaaaaaaaaaa-00000000000000cc-next"
static void broken_next(const char *record, size_t len, bbg_result expect)
{
	card_start();
	if (launch(&A) != BBG_OK) FAIL("A's first move");
	fk_put(A.loose, a1, sizeof a1);
	if (!bbg_boot("sd/Saves")) FAIL("boot");
	game_of(&A);
	snprintf(A.g.game_dir, sizeof A.g.game_dir, "%s", NAME1);
	A.g.lease = bbg_lease_take(A.owner);
	if (swap_loose(&A, BBG_KIND_OLDER) != BBG_OK) FAIL("A's Use older");
	fk_mkdir_p(BROKEN "/Slot 1");
	fk_put(BROKEN "/" BBG_OWNER_RECORD, record, len);
	fk_put(BROKEN "/Slot 1/" SAVE_NAME ".sav", b0, sizeof b0);
	fk_settle();
	bbg_result got = bbg_recover(&A.g);
	if (got != expect) FAIL("a broken transaction of A's name: recovery %d, expected %d", got, expect);
}
static void handle_checks(void)
{
	order = "handles";
	broken_next("REC", 3, BBG_HOLD);
	bbg_whole w[4];
	int n = bbg_whole_list(&A.g, w, 4);
	bbg_result r = n > 0 ? bbg_hold_restore(&A.g, w[0].dir) : BBG_FAILED;
	if (r != BBG_OK || !record_is(NAME1, &A) || fk_exists(BROKEN) || bbg_recover(&A.g) != BBG_OK)
		FAIL("TornOwnRecord: hold restore %d, live A's %d, broken folder left %d", r, record_is(NAME1, &A), fk_exists(BROKEN));
	bbg_lease_drop(A.owner, A.g.lease);
	/* ForeignAtTxName: another game's folder at A's transaction name is not A's: no hold, and A's later swaps and
	 * Earlier saves go on (no deadlock); the other folder is never moved. */
	broken_next(B.record, strlen(B.record), BBG_OK);
	n = bbg_whole_list(&A.g, w, 4);
	r = n > 0 ? bbg_restore(&A.g, w[0].dir) : BBG_FAILED;
	bbg_result r2 = r == BBG_OK ? swap_loose(&A, BBG_KIND_OLDER) : r;
	bbg_result r3 = bbg_recover(&A.g);
	const unsigned char *d;
	size_t len;
	if (r != BBG_OK || r2 != BBG_OK || r3 != BBG_OK || !record_is(NAME1, &A) || !record_is(BROKEN, &B) ||
	    !fk_get(BROKEN "/Slot 1/" SAVE_NAME ".sav", &d, &len) || len != sizeof b0 || memcmp(d, b0, len))
		FAIL("ForeignAtTxName: restore %d, swap %d, recover %d, live A's %d, other folder intact %d", r, r2, r3,
			record_is(NAME1, &A), record_is(BROKEN, &B));
	bbg_lease_drop(A.owner, A.g.lease);
	/* Earlier saves while another game's folder sits at A's name: refused, nothing of the other game's read or moved. */
	broken_next("REC", 3, BBG_HOLD);
	fk_remove_tree(BROKEN);
	fk_remove_tree(NAME1);
	fk_settle();
	bbg_lease_drop(A.owner, A.g.lease);
	if (launch(&B) != BBG_OK || !record_is(NAME1, &B)) FAIL("B's first launch at A's old name");
	game_of(&A);
	snprintf(A.g.game_dir, sizeof A.g.game_dir, "%s", NAME1);
	A.g.lease = bbg_lease_take(A.owner);
	n = bbg_whole_list(&A.g, w, 4);
	r = n > 0 ? bbg_restore(&A.g, w[0].dir) : BBG_FAILED;
	char b_save[BBG_PATH];
	bbt_save_path(b_save, sizeof b_save, NAME1);
	if (r == BBG_OK || !record_is(NAME1, &B) || !fk_get(b_save, &d, &len) || len != sizeof b0 ||
	    memcmp(d, b0, len))
		FAIL("RestoreOverForeign: restore %d, B's folder intact %d", r, record_is(NAME1, &B));
	/* the single-file replacement and its recovery refuse another game's folder */
	bbg_dir h;
	if (bbg_open_dir(&A.g, NAME1, &h) != BBG_DIR_FOREIGN || bbg_replace_file(&h, "note.txt", "x", 1, A.backup) == BBG_OK ||
	    bbg_recover_file(&h, "note.txt", A.backup) == BBG_OK || fk_exists(NAME1 "/note.txt"))
		FAIL("FileInForeign: a single-file replacement wrote into another game's folder");
	bbg_lease_drop(A.owner, A.g.lease);
	printf("two-owner: a torn own record is parked by the hold restore; another game's folder at the transaction name is "
		"not held, never moved, and swaps go on\n");
}

int main(void)
{
	bbg_set_hooks(next_id, fixed_now);
	handle_checks();
	run(0);
	unsigned long K = fk_calls(), cases = 0;
	check_card();
	for (unsigned long k = 1; k <= K; k++) {
		cur_k = k;
		for (int b_first = 0; b_first < 3; b_first++) {
			if (!run(k)) FAIL("ordinal %lu of %lu not reached", k, K);
			unsigned masks = 1u << fk_window(), tears = fk_open_writers() ? FK_TEARS : 1;
			for (unsigned mask = 0; mask < masks; mask++)
				for (unsigned tear = 0; tear < tears; tear++) {
					cur_mask = mask; cur_tear = tear;
					if (mask || tear) { if (!run(k)) FAIL("ordinal not reached"); }
					fk_crash(mask, (int)tear);
					restart_both(b_first);
					cases++;
				}
		}
	}
	printf("two-owner: %lu ordinals, %lu cut cases (A move, Use older, Earlier saves; B first launch; both restart orders, "
		"and B occupying A's name: %lu cases, A moved on %lu, held with no earlier copy %lu) pass\n",
		K, cases, occupied, moved_on, held);
	return 0;
}
