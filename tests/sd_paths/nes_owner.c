/* Case D3: NES loose battery saves must be claimed by strong SHA-256 owner (bb_nes_owner),
 * never by 32-bit payload CRC alone when two distinct cartridges collide on NES-CART-XXXXXXXX. */
#define _GNU_SOURCE
#include "../common/sd_mkdir.h"
#include "../common/fat_card.h"
#include "../common/save_name.h"
#include "nes_progress.h"
#include "bb_move.h"
#include "bb_paths.h"
#include "bb_progress_owner.h"
#include "safefile.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <zlib.h>

/* A process cut right after a directory rename into a whole backup (R1 of a swap). */
static bool cut_after_whole, cut_after_commit;   /* ... or right after the commit rename (build -> next, C) */
static bool cut_before_commit;                    /* ... or right before it */
int __real_renameat2(int fa, const char *oldpath, int fb, const char *newpath, unsigned flags);
int __wrap_renameat2(int fa, const char *oldpath, int fb, const char *newpath, unsigned flags)
{
	size_t bl = strlen(newpath);
	if (cut_before_commit && bl > 5 && !strcmp(newpath + bl - 5, "-next")) _exit(42);
	int r = __real_renameat2(fa, oldpath, fb, newpath, flags);
	if (cut_after_whole && strstr(newpath, "/Whole/")) _exit(r ? 43 : 42);
	size_t nl = strlen(newpath);
	if (cut_after_commit && nl > 5 && !strcmp(newpath + nl - 5, "-next")) _exit(r ? 43 : 42);
	return r;
}

static unsigned mount_attempts;
int __wrap_mkdir(const char *path, mode_t mode)
{
	if (!strcmp(path, "sdmc:")) mount_attempts++;
	return test_sd_mkdir(path, mode);
}

static void mk_p(const char *path)
{
	char tmp[512];
	assert(snprintf(tmp, sizeof tmp, "%s", path) < (int)sizeof tmp);
	for (char *p = tmp + 1; *p; p++) {
		if (*p == '/') {
			*p = 0;
			(void)__real_mkdir(tmp, 0700);
			*p = '/';
		}
	}
	(void)__real_mkdir(tmp, 0700);
}

static void write_file(const char *path, const void *data, size_t len)
{
	char dir[512];
	const char *sl = strrchr(path, '/');
	if (sl) {
		assert((size_t)(sl - path) < sizeof dir);
		memcpy(dir, path, (size_t)(sl - path));
		dir[sl - path] = 0;
		mk_p(dir);
	}
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(data, 1, len, f) == len && fclose(f) == 0);
}

static bb_nes_owner make_owner(unsigned char seed)
{
	bb_nes_owner o;
	memcpy(o.magic, BB_NES_OWNER_MAGIC, sizeof o.magic);
	for (unsigned i = 0; i < sizeof o.digest; i++)
		o.digest[i] = (unsigned char)(seed * 31u + i);
	o.crc = crc32(0, o.digest, sizeof o.digest);
	return o;
}

static unsigned notices[4];
static void count_notice(bbm_notice what, void *ctx) { (void)ctx; if ((unsigned)what < 4) notices[what]++; }

static void test_case_d_nes_strong_owner_claim(void)
{
	char cwd[512], root[640];
	assert(getcwd(cwd, sizeof cwd) != NULL);
	assert(snprintf(root, sizeof root, "%s/bb-nes-owner-XXXXXX", cwd) < (int)sizeof root);
	assert(mkdtemp(root) != NULL);
	assert(chdir(root) == 0);
	mk_p(BBP_OLD_SAVES("nes"));
	mk_p(BBP_OLD_STATES("nes"));

	/* Two distinct NES cartridges sharing the exact same 32-bit payload CRC (NES-CART-DEADBEEF)
	 * but with different 256-bit SHA-256 digests (H1 != H2). */
	bb_content_id cart = {.crc = 0xDEADBEEFu};
	snprintf(cart.key, sizeof cart.key, "NES-CART-DEADBEEF");
	bb_content_id leg1 = {.crc = 0x11111111u};
	snprintf(leg1.key, sizeof leg1.key, "NES-11111111");
	bb_content_id leg2 = {.crc = 0x22222222u};
	snprintf(leg2.key, sizeof leg2.key, "NES-22222222");
	bb_nes_owner owner1 = make_owner(1);
	bb_nes_owner owner2 = make_owner(2);

	const char *sav_path = BBP_OLD_SAVES("nes") "/NES-CART-DEADBEEF.sav";
	const char *own_path = BBP_OLD_SAVES("nes") "/NES-CART-DEADBEEF.owner";
	write_file(sav_path, "cart1-loose-nes-battery", 23);

	/* D3a: Cart 1 moves the loose save into its 0.9.6 folder and writes strong .owner record. */
	char folder1[512] = {0}, folder2[512] = {0}, bat1[640];
	bbp_route_result r1 = bb_nes_progress_route(folder1, &cart, &leg1, NULL, "Cart One", &owner1, true);
	assert(r1 == BBP_ROUTE_NEW && folder1[0] != 0);
	assert(bbt_save_path(bat1, sizeof bat1, folder1) < (int)sizeof bat1);
	assert(safe_verify(bat1, "cart1-loose-nes-battery", 23));
	assert(access(own_path, F_OK) == 0);

	/* Cart 1 re-launches cleanly on BBP_ROUTE_NEW. */
	char folder1_again[512] = {0};
	assert(bb_nes_progress_route(folder1_again, &cart, &leg1, NULL, "Cart One", &owner1, true) == BBP_ROUTE_NEW);
	assert(!strcmp(folder1, folder1_again));

	/* Colliding Cart 2 (same 32-bit payload CRC, different SHA-256) plans 0 files; a lookup (create=false) is blocked. */
	bb_move_plan p2 = {0};
	assert(bb_nes_plan_route(&cart, &leg2, NULL, &owner2, &p2) && p2.files == 0);
	assert(bb_nes_progress_route(folder2, &cart, &leg2, NULL, "Cart Two", &owner2, false) == BBP_ROUTE_BLOCKED);
	assert(folder2[0] == 0);
	assert(safe_verify(sav_path, "cart1-loose-nes-battery", 23));

	/* D3c: Even if .owner is absent, Cart 1's moved folder (with game.id==H1 and moved.id>0) STILL blocks Cart 2. */
	assert(unlink(own_path) == 0);
	assert(!bb_nes_loose_owner_ok(NULL, cart.key, &owner2));
	assert(bb_nes_progress_route(folder2, &cart, &leg2, NULL, "Cart Two", &owner2, false) == BBP_ROUTE_BLOCKED);
	assert(folder2[0] == 0);
	const unsigned char torn_claim[sizeof(bb_nes_owner)] = {0};
	write_file(own_path, torn_claim, sizeof torn_claim);
	assert(!bb_nes_loose_owner_ok(NULL, cart.key, &owner2));
	assert(!bb_nes_claim_loose_owner(NULL, cart.key, &owner2));
	assert(safe_verify(own_path, torn_claim, sizeof torn_claim));
	assert(unlink(own_path) == 0);

	/* D3b: Restore .owner (via Cart 1 claim), remove Cart 1's folder -> .owner alone still blocks Cart 2. */
	assert(bb_nes_claim_loose_owner(NULL, cart.key, &owner1));
	assert(!rename(folder1, "sdmc:/nes-folder1-parked"));   /* test only: Cart 1 no longer has a folder */
	assert(!bb_nes_loose_owner_ok(NULL, cart.key, &owner2));
	assert(bb_nes_progress_route(folder2, &cart, &leg2, NULL, "Cart Two", &owner2, false) == BBP_ROUTE_BLOCKED);
	assert(bb_nes_loose_owner_ok(NULL, cart.key, &owner1));

	/* TakenStartsFresh: Cart 2's launch finds the shared save claimed by Cart 1: it starts a folder of
	 * its own without it, says so once, and never copies it; the shared save stays Cart 1's. */
	static const bbm_cards taken_cards = {.notice = count_notice};
	bbm_set_cards(&taken_cards);
	notices[BBM_NOTICE_OLD_SAVE_TAKEN] = 0;
	char bat2[640], again2[512] = {0};
	bool fresh = bb_nes_progress_route(folder2, &cart, &leg2, NULL, "Cart Two", &owner2, true) == BBP_ROUTE_NEW &&
		folder2[0] && bbt_save_path(bat2, sizeof bat2, folder2) > 0 && access(bat2, F_OK) != 0;
	bbp_session_end();
	fresh = fresh && bb_nes_progress_route(again2, &cart, &leg2, NULL, "Cart Two", &owner2, true) == BBP_ROUTE_NEW &&
		!strcmp(again2, folder2) && access(bat2, F_OK) != 0;
	bbp_session_end();
	fresh = fresh && notices[BBM_NOTICE_OLD_SAVE_TAKEN] == 1 && safe_verify(sav_path, "cart1-loose-nes-battery", 23) &&
		bb_nes_loose_owner_ok(NULL, cart.key, &owner1);
	printf("%s TakenStartsFresh: a cartridge whose shared save another cartridge claimed starts fresh, told once\n",
		fresh ? "PASS" : "FAIL");
	assert(fresh);
	bbm_set_cards(NULL);
	assert(!rename(folder2, "sdmc:/nes-folder2-parked"));   /* test only: the rest runs without Cart 2's folder */

	/* D3d: Clean colliding tag (NO loose files at all) -> both Cart 1 and Cart 2 get distinct 0.9.6 folders. */
	bb_content_id clean_cart = {.crc = 0xCAFEBABEu};
	snprintf(clean_cart.key, sizeof clean_cart.key, "NES-CART-CAFEBABE");
	bb_content_id cleg1 = {.crc = 0x33333333u};
	snprintf(cleg1.key, sizeof cleg1.key, "NES-33333333");
	bb_content_id cleg2 = {.crc = 0x44444444u};
	snprintf(cleg2.key, sizeof cleg2.key, "NES-44444444");
	char cf1[512] = {0}, cf2[512] = {0};
	assert(bb_nes_progress_route(cf1, &clean_cart, &cleg1, NULL, "Clean Game", &owner1, true) == BBP_ROUTE_NEW);
	assert(bb_nes_progress_route(cf2, &clean_cart, &cleg2, NULL, "Clean Game", &owner2, true) == BBP_ROUTE_NEW);
	assert(cf1[0] != 0 && cf2[0] != 0 && strcmp(cf1, cf2) != 0);

	puts("PASS CaseD_NES: strong SHA-256 owner blocks colliding 32-bit CRC loose battery claims");
}

static bool same_bytes(const char *path, const char *want)
{
	char buf[64] = {0};
	FILE *f = fopen(path, "rb");
	size_t n = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
	if (f) fclose(f);
	return n == strlen(want) && !memcmp(buf, want, n);
}

static bbm_pick_reason last_why = BBM_PICK_OPTIONS;           /* the words the card was shown with */
static int pick_first(const bbm_whole_backup *list, int n, bbm_pick_reason why, void *ctx) { (void)list; (void)ctx; last_why = why; return n > 0 ? 0 : -1; }
static bbm_legacy_choice answer_now = BBM_CHOICE_USE_OLDER;
static bbm_legacy_choice use_older(const bbm_legacy_choice_info *info, void *ctx) { (void)info; (void)ctx; return answer_now; }

/* CrossOwnerVacantName: two NES cartridges with the same 32-bit key and title, different SHA-256 owners. A's
 * Earlier saves restore is cut right after its live folder went to Whole; B launches meanwhile. B must not take the
 * name A's pending restore installs to, and A's recovery must never park B: both keep their own bytes. */
static void test_cross_owner_vacant_name(void)
{
	static const bbm_cards cards = {.ask = use_older, .pick_whole = pick_first};
	bbm_set_cards(&cards);
	bb_content_id cart = {.crc = 0xFACEFEEDu}, legA = {.crc = 0x55555555u}, legB = {.crc = 0x66666666u};
	snprintf(cart.key, sizeof cart.key, "NES-CART-FACEFEED");
	snprintf(legA.key, sizeof legA.key, "NES-55555555");
	snprintf(legB.key, sizeof legB.key, "NES-66666666");
	bb_nes_owner a = make_owner(7), b = make_owner(8);
	const char *sav = BBP_OLD_SAVES("nes") "/NES-CART-FACEFEED.sav", *own = BBP_OLD_SAVES("nes") "/NES-CART-FACEFEED.owner";
	char fa[512] = {0}, fb[512] = {0}, out[512] = {0}, bat[600];
	write_file(sav, "A-first-gen", 11);
	assert(bb_nes_progress_route(fa, &cart, &legA, NULL, "Shared Title", &a, true) == BBP_ROUTE_NEW);
	bbp_session_end();
	write_file(sav, "A-older", 7);
	assert(bb_nes_progress_route(out, &cart, &legA, NULL, "Shared Title", &a, true) == BBP_ROUTE_NEW && !strcmp(out, fa));
	bbp_session_end();
	bbt_save_path(bat, sizeof bat, fa);
	assert(same_bytes(bat, "A-older"));
	assert(!unlink(sav) && !unlink(own));                      /* the released copy and its claim are gone */
	answer_now = BBM_CHOICE_KEEP_CURRENT;                       /* the released side is gone: keep what plays */
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		cut_after_whole = true;
		(void)bb_nes_earlier_saves(&cart, &legA, &a, "Shared Title");
		_exit(1);
	}
	int status;
	assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 42);
	assert(access(fa, F_OK) != 0);                             /* A's live name is vacant, its restore pending */
	assert(bb_nes_progress_route(fb, &cart, &legB, NULL, "Shared Title", &b, true) == BBP_ROUTE_NEW);
	bbp_session_end();
	bool b_elsewhere = strcmp(fb, fa) != 0;
	char bbat[600];
	bbt_save_path(bbat, sizeof bbat, fb);
	write_file(bbat, "B-own-bytes", 11);
	bool a_back = bb_nes_progress_route(out, &cart, &legA, NULL, "Shared Title", &a, true) == BBP_ROUTE_NEW &&
		!strcmp(out, fa) && same_bytes(bat, "A-first-gen");
	bbp_session_end();
	bool b_kept = bb_nes_progress_route(out, &cart, &legB, NULL, "Shared Title", &b, true) == BBP_ROUTE_NEW &&
		!strcmp(out, fb) && same_bytes(bbat, "B-own-bytes");
	bbp_session_end();
	/* ForeignOccupantUntouched: the same cut, then another game's folder is put at A's name (outside the model): A's
	 * launch refuses, B's folder and A's pending restore are left exactly as they are. */
	pid = fork();
	assert(pid >= 0);
	if (!pid) {
		cut_after_whole = true;
		(void)bb_nes_earlier_saves(&cart, &legA, &a, "Shared Title");
		_exit(1);
	}
	assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 42);
	assert(!rename(fb, fa));
	char moved_bbat[600];
	bbt_save_path(moved_bbat, sizeof moved_bbat, fa);
	char fresh[512] = {0}, fresh_bat[600], b_again[512] = {0};
	last_why = BBM_PICK_OPTIONS;
	bool a_moved_on = bb_nes_progress_route(fresh, &cart, &legA, NULL, "Shared Title", &a, true) == BBP_ROUTE_NEW &&
		strcmp(fresh, fa) && last_why == BBM_PICK_HOLD_NAME_USED;   /* a free name (here the one B left), told why */
	bbp_session_end();
	bbt_save_path(fresh_bat, sizeof fresh_bat, fresh);
	bool a_bytes = same_bytes(fresh_bat, "A-first-gen") || same_bytes(fresh_bat, "A-older");
	bool b_untouched = same_bytes(moved_bbat, "B-own-bytes");
	bool both = bb_nes_progress_route(out, &cart, &legA, NULL, "Shared Title", &a, true) == BBP_ROUTE_NEW &&
		!strcmp(out, fresh);
	bbp_session_end();
	both = both && bb_nes_progress_route(b_again, &cart, &legB, NULL, "Shared Title", &b, true) == BBP_ROUTE_NEW &&
		!strcmp(b_again, fa) && same_bytes(moved_bbat, "B-own-bytes");
	bbp_session_end();
	bool ok = a_moved_on && a_bytes && b_untouched && both;
	printf("%s ForeignOccupantMovesOn: A's name holds another game's folder; the hold card puts A's earlier copy back "
		"under a fresh name, B's folder untouched, both launch with their own bytes\n", ok ? "PASS" : "FAIL");
	assert(ok);
	bbm_set_cards(NULL);
	printf("%s CrossOwnerVacantName: B launched during A's interrupted restore takes another name; A's restore "
		"finishes under its own name; B keeps its bytes\n", b_elsewhere && a_back && b_kept ? "PASS" : "FAIL");
	assert(b_elsewhere && a_back && b_kept);
}

#include <dirent.h>
static bool skip_new_layout;   /* FAT: the released saves are one folder with the new layout's Saves */
static uint32_t tree_sum(const char *dir, uint32_t sum)
{
	DIR *d = opendir(dir);
	if (!d) return crc32(sum, (const Bytef *)dir, (uInt)strlen(dir));
	char names[64][256];
	unsigned n = 0;
	for (struct dirent *e; (e = readdir(d)) && n < 64;)
		if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") &&
		    !(skip_new_layout && !strcmp(dir, BBP_SAVES_DIR) && test_new_layout_entry(e->d_name)))
			snprintf(names[n++], 256, "%s", e->d_name);
	closedir(d);
	qsort(names, n, sizeof names[0], (int (*)(const void *, const void *))strcmp);
	for (unsigned i = 0; i < n; i++) {
		char path[800];
		struct stat st;
		snprintf(path, sizeof path, "%s/%s", dir, names[i]);
		sum = crc32(sum, (const Bytef *)path, (uInt)strlen(path));
		assert(!lstat(path, &st));
		if (S_ISDIR(st.st_mode)) { sum = tree_sum(path, sum); continue; }
		FILE *f = fopen(path, "rb");
		unsigned char buf[4096];
		size_t got;
		while (f && (got = fread(buf, 1, sizeof buf, f)) > 0) sum = crc32(sum, buf, (uInt)got);
		if (f) fclose(f);
	}
	return sum;
}
static uint32_t released_tree(void)
{
	skip_new_layout = test_one_folder(BBP_SAVES_DIR, BB_PROGRESS_ROOT);
	return tree_sum(BBP_ROOT "/config", tree_sum(BBP_ROOT "/states", tree_sum(BBP_ROOT "/saves", 0)));
}

/* NesKeepReleasedTree (L3): a first move cut before its released-layout claim, then every released file gone and
 * Keep answered (an empty inventory): the released layout is name- and byte-identical before Keep, after it and
 * after the next launch: no claim follows a Keep. */
static void test_nes_keep_released_tree(void)
{
	static const bbm_cards cards = {.ask = use_older};
	bbm_set_cards(&cards);
	bb_content_id cart = {.crc = 0xBEEFCAFEu}, leg = {.crc = 0x77777777u};
	snprintf(cart.key, sizeof cart.key, "NES-CART-BEEFCAFE");
	snprintf(leg.key, sizeof leg.key, "NES-77777777");
	bb_nes_owner o = make_owner(9);
	const char *sav = BBP_OLD_SAVES("nes") "/NES-CART-BEEFCAFE.sav", *own = BBP_OLD_SAVES("nes") "/NES-CART-BEEFCAFE.owner";
	char folder[512] = {0}, out[512] = {0}, ring[600];
	bbp_game old = {.system = "nes", .key = cart.key};
	assert(bbp_path(ring, sizeof ring, BBP_BACKUP_GROUP, &old, 0, NULL) > 0);
	strncat(ring, "/00000001-ring.sav", sizeof ring - strlen(ring) - 1);
	write_file(ring, "ring-entry", 10);                  /* an initial ring entry: the receipt carries it (an R line) */
	write_file(sav, "k-first", 7);
	assert(bb_nes_progress_route(folder, &cart, &leg, NULL, "Keep Tree", &o, true) == BBP_ROUTE_NEW);
	bbp_session_end();
	assert(!unlink(own) && !unlink(sav));                 /* cut before the claim; then the released copy is gone */
	answer_now = BBM_CHOICE_KEEP_CURRENT;
	uint32_t before = released_tree();
	bool kept = bb_nes_progress_route(out, &cart, &leg, NULL, "Keep Tree", &o, true) == BBP_ROUTE_NEW;
	bbp_session_end();
	bool same = released_tree() == before;
	bool again = bb_nes_progress_route(out, &cart, &leg, NULL, "Keep Tree", &o, true) == BBP_ROUTE_NEW;
	bbp_session_end();
	bool still = released_tree() == before && access(own, F_OK) != 0;
	bbm_set_cards(NULL);
	printf("%s NesKeepReleasedTree: no released-layout write after Keep (empty inventory), nor on the next launch\n",
		kept && same && again && still ? "PASS" : "FAIL");
	assert(kept && same && again && still);
}

/* SharedClaimBeforeCommit: two NES cartridges share a key and one released battery. A's
 * first move is cut right after its commit; B launches before A. B must not take A's battery (A claimed it inside its
 * build, before the commit): B starts fresh, then A's launch finishes its move with its own bytes. */
static void test_shared_claim_before_commit(void)
{
	bb_content_id cart = {.crc = 0xC0FFEE11u}, legA = {.crc = 0x31313131u}, legB = {.crc = 0x32323232u};
	snprintf(cart.key, sizeof cart.key, "NES-CART-C0FFEE11");
	snprintf(legA.key, sizeof legA.key, "NES-31313131");
	snprintf(legB.key, sizeof legB.key, "NES-32323232");
	bb_nes_owner a = make_owner(41), b = make_owner(42);
	write_file(BBP_OLD_SAVES("nes") "/NES-CART-C0FFEE11.sav", "A-shared-bytes", 14);
	char out[512] = {0}, fb[512] = {0}, fa[512] = {0}, bat[640];
	int status = 0;
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		cut_after_commit = true;
		(void)bb_nes_progress_route(out, &cart, &legA, NULL, "Twin Cart", &a, true);
		_exit(1);
	}
	assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 42);
	/* PendingTxClaims: A's committed, not yet installed transaction claims the files even without its claim file */
	const char *own = BBP_OLD_SAVES("nes") "/NES-CART-C0FFEE11.owner";
	assert(!rename(own, "sdmc:/s2-owner-aside"));
	bool pending_claims = !bb_nes_loose_owner_ok(NULL, cart.key, &b);
	assert(!rename("sdmc:/s2-owner-aside", own));
	bool b_fresh = pending_claims && bb_nes_progress_route(fb, &cart, &legB, NULL, "Twin Cart", &b, true) == BBP_ROUTE_NEW &&
		bbt_save_path(bat, sizeof bat, fb) > 0 && access(bat, F_OK) != 0;
	bbp_session_end();
	bool a_whole = bb_nes_progress_route(fa, &cart, &legA, NULL, "Twin Cart", &a, true) == BBP_ROUTE_NEW &&
		strcmp(fa, fb) && bbt_save_path(bat, sizeof bat, fa) > 0 && safe_verify(bat, "A-shared-bytes", 14);
	bbp_session_end();
	printf("%s SharedClaimBeforeCommit: B launched after A's commit was cut starts fresh; A keeps the shared battery\n",
		b_fresh && a_whole ? "PASS" : "FAIL");
	assert(b_fresh && a_whole);
}

/* CarriedReceiptChecked: the live receipt damaged (outside the fault model), Earlier
 * saves puts a whole backup back: the backup's own checked receipt is carried, without its first-move mark, and the
 * game launches again (before: the damaged bytes were carried and every launch was blocked). */
static void test_carried_receipt_checked(void)
{
	static const bbm_cards cards = {.ask = use_older, .pick_whole = pick_first};
	bbm_set_cards(&cards);
	bb_content_id cart = {.crc = 0xE1E1E1E1u}, leg = {.crc = 0x51515151u};
	snprintf(cart.key, sizeof cart.key, "NES-CART-E1E1E1E1");
	snprintf(leg.key, sizeof leg.key, "NES-51515151");
	bb_nes_owner a = make_owner(51);
	const char *loose = BBP_OLD_SAVES("nes") "/NES-CART-E1E1E1E1.sav";
	write_file(loose, "e1-first", 8);
	char fa[512] = {0}, receipt[600], bat[640];
	assert(bb_nes_progress_route(fa, &cart, &leg, NULL, "Receipt Cart", &a, true) == BBP_ROUTE_NEW);
	bbp_session_end();
	write_file(loose, "e1-older", 8);
	answer_now = BBM_CHOICE_USE_OLDER;
	assert(bb_nes_progress_route(fa, &cart, &leg, NULL, "Receipt Cart", &a, true) == BBP_ROUTE_NEW);
	bbp_session_end();
	snprintf(receipt, sizeof receipt, "%s/" BBM_RECEIPT, fa);
	write_file(receipt, "damaged receipt bytes", 21);
	int put_back = bb_nes_earlier_saves(&cart, &leg, &a, "Receipt Cart");
	char again[512] = {0};
	answer_now = BBM_CHOICE_KEEP_CURRENT;            /* the old side still differs: keep what was put back */
	bool ok = put_back == 1 && !bbp_first_move_complete(fa) &&
		bb_nes_progress_route(again, &cart, &leg, NULL, "Receipt Cart", &a, true) == BBP_ROUTE_NEW && !strcmp(again, fa) &&
		bbt_save_path(bat, sizeof bat, fa) > 0 && safe_verify(bat, "e1-first", 8);
	bbp_session_end();
	printf("%s CarriedReceiptChecked: a damaged live receipt is not carried by Earlier saves; the backup's is, the game "
		"launches\n", ok ? "PASS" : "FAIL");
	assert(ok);
	answer_now = BBM_CHOICE_USE_OLDER;
	bbm_set_cards(NULL);
}

/* FirstMoveMarkKept: a receipt rewritten from its records (the released files' SD times changed,
 * nothing else) keeps the first move's mark, so a released-layout claim still owed is still made. */
static void test_first_move_mark_kept(void)
{
	bb_content_id cart = {.crc = 0xF1F1F1F1u}, leg = {.crc = 0x61616161u};
	snprintf(cart.key, sizeof cart.key, "NES-CART-F1F1F1F1");
	snprintf(leg.key, sizeof leg.key, "NES-61616161");
	bb_nes_owner a = make_owner(61);
	const char *loose = BBP_OLD_SAVES("nes") "/NES-CART-F1F1F1F1.sav";
	write_file(loose, "f1-bytes", 8);
	char fa[512] = {0};
	assert(bb_nes_progress_route(fa, &cart, &leg, NULL, "Mark Cart", &a, true) == BBP_ROUTE_NEW);
	bbp_session_end();
	bool before = bbp_first_move_complete(fa);
	struct timespec t[2] = {{.tv_sec = 1500000000}, {.tv_sec = 1500000000}};   /* same bytes, other SD times */
	assert(!utimensat(AT_FDCWD, loose, t, 0));
	assert(bb_nes_progress_route(fa, &cart, &leg, NULL, "Mark Cart", &a, true) == BBP_ROUTE_NEW);
	bbp_session_end();
	bool ok = before && bbp_first_move_complete(fa);
	printf("%s FirstMoveMarkKept: a receipt rewritten for new SD times keeps the first move's mark\n", ok ? "PASS" : "FAIL");
	assert(ok);
}

/* TwoCutsKeepClaim: A claims the shared save inside its first move and is
 * cut before its commit; B finds the claim, starts fresh and is cut after its own commit (a clean move, no files). A
 * launches again: its own claim owns the loose copy (B's clean move proves nothing): A gets its battery, no notice. */
static void test_two_cuts_keep_claim(void)
{
	static const bbm_cards cards = {.notice = count_notice};
	bbm_set_cards(&cards);
	bb_content_id cart = {.crc = 0xB2B2B2B2u}, legA = {.crc = 0x71717171u}, legB = {.crc = 0x72727272u};
	snprintf(cart.key, sizeof cart.key, "NES-CART-B2B2B2B2");
	snprintf(legA.key, sizeof legA.key, "NES-71717171");
	snprintf(legB.key, sizeof legB.key, "NES-72727272");
	bb_nes_owner a = make_owner(71), b = make_owner(72);
	write_file(BBP_OLD_SAVES("nes") "/NES-CART-B2B2B2B2.sav", "A-claimed-bytes", 15);
	char out[512] = {0}, fa[512] = {0}, bat[640];
	int status = 0;
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) { cut_before_commit = true; (void)bb_nes_progress_route(out, &cart, &legA, NULL, "Twin Two", &a, true); _exit(1); }
	assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 42);
	pid = fork();
	assert(pid >= 0);
	if (!pid) { cut_after_commit = true; (void)bb_nes_progress_route(out, &cart, &legB, NULL, "Twin Two", &b, true); _exit(1); }
	assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 42);
	notices[BBM_NOTICE_OLD_SAVE_TAKEN] = 0;
	bool a_ok = bb_nes_progress_route(fa, &cart, &legA, NULL, "Twin Two", &a, true) == BBP_ROUTE_NEW &&
		bbt_save_path(bat, sizeof bat, fa) > 0 && safe_verify(bat, "A-claimed-bytes", 15) &&
		notices[BBM_NOTICE_OLD_SAVE_TAKEN] == 0;
	bbp_session_end();
	char fb[512] = {0}, bat_b[640];
	bool b_ok = bb_nes_progress_route(fb, &cart, &legB, NULL, "Twin Two", &b, true) == BBP_ROUTE_NEW && strcmp(fa, fb) &&
		bbt_save_path(bat_b, sizeof bat_b, fb) > 0 && access(bat_b, F_OK) != 0;
	bbp_session_end();
	printf("%s TwoCutsKeepClaim: a cartridge's own claim owns the shared save over another's clean move; no false notice\n",
		a_ok && b_ok ? "PASS" : "FAIL");
	assert(a_ok && b_ok);
	bbm_set_cards(NULL);
}

static void test_unfinished_loose_claim(void)
{
	char cwd[512];
	assert(getcwd(cwd, sizeof cwd) != NULL);
	bbp_session_end();

	static const bbm_cards cards = {.notice = count_notice};
	bbm_set_cards(&cards);
	const unsigned char torn[sizeof(bb_nes_owner)] = {0};
	const size_t sizes[] = { sizeof torn, sizeof torn / 2 };
	const char battery[] = "0.9.5 loose NES data";
	for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; ++i) {
		char root[] = "bb-nes-torn-owner-XXXXXX";
		assert(mkdtemp(root) && chdir(root) == 0);
		mk_p(BBP_OLD_SAVES("nes"));
		mk_p(BBP_OLD_STATES("nes"));
		/* Each fixture is a different card, so it needs its own boot fence. */
		assert(bbg_boot(BB_PROGRESS_ROOT));
		bb_nes_owner owner = make_owner(81 + 2 * i), other = make_owner(82 + 2 * i);
		bb_content_id cart = {.crc = 0x12345678u + i};
		bb_content_id legacy = {.crc = 0x87654321u + i};
		snprintf(cart.key, sizeof cart.key, "NES-CART-%08X", cart.crc);
		snprintf(legacy.key, sizeof legacy.key, "NES-%08X", legacy.crc);
		char save[512], claim[512], folder[512], adopted[640], again[512];
		snprintf(save, sizeof save, "%s/%s.sav", BBP_OLD_SAVES("nes"), cart.key);
		snprintf(claim, sizeof claim, "%s/%s.owner", BBP_OLD_SAVES("nes"), cart.key);
		write_file(save, battery, sizeof battery);
		write_file(claim, torn, sizes[i]);
		notices[BBM_NOTICE_OLD_SAVE_TAKEN] = 0;
		bbp_route_result route = bb_nes_progress_route(folder, &cart, &legacy, NULL, "Torn Claim", &owner, true);
		if (route != BBP_ROUTE_NEW)
			fprintf(stderr, "NES claim of %zu bytes returned route %d\n", sizes[i], route);
		assert(route == BBP_ROUTE_NEW);
		assert(bbt_save_path(adopted, sizeof adopted, folder) > 0);
		assert(safe_verify(adopted, battery, sizeof battery) && safe_verify(save, battery, sizeof battery));
		assert(safe_verify(claim, &owner, sizeof owner));
		bbp_session_end();
		assert(bb_nes_progress_route(again, &cart, &legacy, NULL, "Torn Claim", &owner, true) == BBP_ROUTE_NEW);
		assert(!strcmp(again, folder) && safe_verify(adopted, battery, sizeof battery));
		assert(!notices[BBM_NOTICE_OLD_SAVE_TAKEN] && !bb_nes_loose_owner_ok(NULL, cart.key, &other));
		bbp_session_end();
		assert(chdir(cwd) == 0);
	}
	bbm_set_cards(NULL);
	puts("PASS UnfinishedLooseClaim: zero-filled and truncated NES claims still adopt the loose battery");
}

/* ClaimNeedsBattery (RECHECK4 #5): the move's released-layout claim is made only while a released battery is there to
 * own. A game with only a released postcard moves without writing one (before the commit and after it); a game whose
 * battery is only in its backup copy is claimed. */
static void test_claim_needs_battery(void)
{
	bb_content_id cart = {.crc = 0xABAB0001u}, leg = {.crc = 0x61616161u}, cart2 = {.crc = 0xABAB0002u};
	snprintf(cart.key, sizeof cart.key, "NES-CART-ABAB0001");
	snprintf(leg.key, sizeof leg.key, "NES-61616161");
	snprintf(cart2.key, sizeof cart2.key, "NES-CART-ABAB0002");
	bb_nes_owner o = make_owner(61), o2 = make_owner(62);
	bbp_game old = {.system = "nes", .key = cart.key}, old2 = {.system = "nes", .key = cart2.key};
	char card[512], bat[512], bak[600], folder[512] = {0}, folder2[512] = {0};
	assert(bbp_path(card, sizeof card, BBP_POSTCARD, &old, 1, "") > 0);
	write_file(card, "postcard-only", 13);
	bool no_claim = bb_nes_progress_route(folder, &cart, &leg, NULL, "Card Only", &o, true) == BBP_ROUTE_NEW &&
		access(BBP_OLD_SAVES("nes") "/NES-CART-ABAB0001.owner", F_OK) != 0;
	bbp_session_end();
	bool still_none = bb_nes_progress_route(folder, &cart, &leg, NULL, "Card Only", &o, true) == BBP_ROUTE_NEW &&
		access(BBP_OLD_SAVES("nes") "/NES-CART-ABAB0001.owner", F_OK) != 0;
	bbp_session_end();
	assert(bbp_path(bat, sizeof bat, BBP_BATTERY, &old2, 0, NULL) > 0);
	snprintf(bak, sizeof bak, "%s.bak", bat);
	write_file(bak, "backup-only-battery", 19);
	bool claimed = bb_nes_progress_route(folder2, &cart2, &leg, NULL, "Backup Only", &o2, true) == BBP_ROUTE_NEW &&
		access(BBP_OLD_SAVES("nes") "/NES-CART-ABAB0002.owner", F_OK) == 0;
	bbp_session_end();
	printf("%s ClaimNeedsBattery: no released claim for a postcard-only game; a backup-only battery is claimed\n",
		no_claim && still_none && claimed ? "PASS" : "FAIL");
	assert(no_claim && still_none && claimed);
}

int main(void)
{
	test_case_d_nes_strong_owner_claim();
	test_unfinished_loose_claim();
	test_cross_owner_vacant_name();
	test_nes_keep_released_tree();
	test_shared_claim_before_commit();
	test_carried_receipt_checked();
	test_first_move_mark_kept();
	test_two_cuts_keep_claim();
	test_claim_needs_battery();
	assert(!mount_attempts);
	return 0;
}
