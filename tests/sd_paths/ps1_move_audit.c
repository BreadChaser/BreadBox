/* Host proof for PlayStation move scaling (O(legacy_files), never O(total_games)),
 * save and receipt recovery, multi-disc games, and shared memory cards. */
#define _GNU_SOURCE
#include "../common/sd_mkdir.h"
#include "ps1_move.h"
#include "ps1_progress_paths.h"
#include "bb_gen.h"
#include "bb_move.h"
#include "bb_progress_owner.h"
#include "../../app/services/bb_folders_shared.h"
#include "bb_slot_wire.h"
#include "bbfs.h"
#include "history.h"
#include "safefile.h"
#include "../common/fat_card.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

void log_printf(const char *format, ...) { (void)format; }

/* ---- syscall counters via linker --wrap ------------------------------------------------------------------- */

typedef struct {
	unsigned fopens;
	unsigned fopen_ok;
	unsigned fopen_fail, absent_owner_probe;
	unsigned disc_fopens;
	unsigned game_id_fopens;
	unsigned receipt_fopens;
	unsigned legacy_fopens;
	unsigned legacy_opendirs;
	unsigned folder_opendirs;
	unsigned stats;
	unsigned stat_fail;
	unsigned opendirs;
	unsigned readdirs;
	uint64_t disc_bytes_read;
	uint64_t legacy_bytes_read;
} io_counts_t;

static io_counts_t g_io;
static bool g_counting;
static unsigned menu_generation;
static bool settings_pending;
unsigned bb_menu_saves_generation(void) { return menu_generation; }
bool bb_menu_saves_clear(unsigned generation) { return !settings_pending && generation == menu_generation; }
static FILE *g_disc_fps[16];
static unsigned g_ndisc_fps;
static FILE *g_legacy_fps[16];
static unsigned g_nlegacy_fps;
static char g_legacy_prefix[64];
static char g_folder_prefix[512];
static char g_enoent_fopen_path[600];
static bool g_fail_sample_read_once;
static char g_bump_stamp_path[600];
static unsigned g_bump_stamp_skip;

FILE *__real_fopen(const char *path, const char *mode);
int __real_fclose(FILE *f);
size_t __real_fread(void *ptr, size_t sz, size_t n, FILE *f);
int __real_stat(const char *path, struct stat *st);
DIR *__real_opendir(const char *path);
struct dirent *__real_readdir(DIR *d);

static bool is_disc_fp(FILE *f)
{
	for (unsigned i = 0; i < g_ndisc_fps; i++)
		if (g_disc_fps[i] == f)
			return true;
	return false;
}

static bool is_legacy_fp(FILE *f)
{
	for (unsigned i = 0; i < g_nlegacy_fps; i++)
		if (g_legacy_fps[i] == f)
			return true;
	return false;
}

static bool is_tracked_legacy_payload(const char *path)
{
	if (!path || !g_legacy_prefix[0]) return false;
	char p1[160], p2[160], p3[160], p4[160];
	snprintf(p1, sizeof p1, BBP_STATES_DIR "/%s.", g_legacy_prefix);
	snprintf(p2, sizeof p2, BBP_SAVES_DIR "/%s.srm", g_legacy_prefix);
	snprintf(p3, sizeof p3, BBP_GAMES_DIR "/%s.", g_legacy_prefix);
	snprintf(p4, sizeof p4, BBP_CHEATS_DIR "/%s.", g_legacy_prefix);
	return !strncmp(path, p1, strlen(p1)) || !strncmp(path, p2, strlen(p2)) ||
	       !strncmp(path, p3, strlen(p3)) || !strncmp(path, p4, strlen(p4));
}

FILE *__wrap_fopen(const char *path, const char *mode)
{
	if (path && g_enoent_fopen_path[0] && !strcmp(path, g_enoent_fopen_path)) {
		g_enoent_fopen_path[0] = 0;
		errno = ENOENT;
		return NULL;
	}
	FILE *f = __real_fopen(path, mode);
	int open_error = errno;
	if (g_counting) {
		g_io.fopens++;
		if (f)
			g_io.fopen_ok++;
		else {
			g_io.fopen_fail++;
			const char *leaf = strrchr(path, '/');
			if (open_error == ENOENT && leaf &&
			    !strncmp(path, BB_PROGRESS_ROOT "/PlayStation/", sizeof(BB_PROGRESS_ROOT "/PlayStation/") - 1) &&
			    (!strcmp(leaf, "/game.id") || !strcmp(leaf, "/.gen") || !strcmp(leaf, "/.gen.unsettled") ||
			     0))
				g_io.absent_owner_probe++;
		}
		if (path && strstr(path, "/roms/")) {
			g_io.disc_fopens++;
			if (f && g_ndisc_fps < 16)
				g_disc_fps[g_ndisc_fps++] = f;
		}
		if (path) {
			const char *leaf = strrchr(path, '/');
			if (leaf && !strcmp(leaf, "/game.id"))
				g_io.game_id_fopens++;
			if (leaf && !strcmp(leaf, "/" BBM_RECEIPT))
				g_io.receipt_fopens++;
		}
		if (is_tracked_legacy_payload(path)) {
			g_io.legacy_fopens++;
			if (f && g_nlegacy_fps < 16)
				g_legacy_fps[g_nlegacy_fps++] = f;
		}
	}
	errno = open_error;
	return f;
}

int __wrap_fclose(FILE *f)
{
	for (unsigned i = 0; i < g_ndisc_fps; i++)
		if (g_disc_fps[i] == f) {
			g_disc_fps[i] = g_disc_fps[--g_ndisc_fps];
			break;
		}
	for (unsigned i = 0; i < g_nlegacy_fps; i++)
		if (g_legacy_fps[i] == f) {
			g_legacy_fps[i] = g_legacy_fps[--g_nlegacy_fps];
			break;
		}
	return __real_fclose(f);
}

size_t __wrap_fread(void *ptr, size_t sz, size_t n, FILE *f)
{
	if (g_fail_sample_read_once && is_legacy_fp(f) && sz * n == 4096) {
		g_fail_sample_read_once = false;
		errno = EIO;
		return 0;
	}
	size_t r = __real_fread(ptr, sz, n, f);
	if (g_counting) {
		if (is_disc_fp(f))
			g_io.disc_bytes_read += r * sz;
		if (is_legacy_fp(f))
			g_io.legacy_bytes_read += r * sz;
	}
	return r;
}

int __wrap_stat(const char *path, struct stat *st)
{
	int r = __real_stat(path, st);
	if (!r && path && g_bump_stamp_path[0] && !strcmp(path, g_bump_stamp_path)) {
		if (g_bump_stamp_skip > 0) g_bump_stamp_skip--;
		else {
			g_bump_stamp_path[0] = 0;
			st->st_mtim.tv_sec += 10;
		}
	}
	if (g_counting) {
		g_io.stats++;
		if (r != 0)
			g_io.stat_fail++;
	}
	return r;
}

DIR *__wrap_opendir(const char *path)
{
	if (g_counting) {
		g_io.opendirs++;
		if (path && (!strcmp(path, BBP_SAVES_DIR) || !strcmp(path, BBP_STATES_DIR) ||
		             !strcmp(path, BBP_GAMES_DIR) || !strcmp(path, BBP_CHEATS_DIR) ||
		             !strcmp(path, BBP_BACKUPS_DIR)))
			g_io.legacy_opendirs++;
		if (path && g_folder_prefix[0] && !strcmp(path, g_folder_prefix))
			g_io.folder_opendirs++;
	}
	return __real_opendir(path);
}

struct dirent *__wrap_readdir(DIR *d)
{
	struct dirent *e = __real_readdir(d);
	if (g_counting && e)
		g_io.readdirs++;
	return e;
}

/* ---- helpers ---------------------------------------------------------------------------------------------- */

static void mkparents(const char *path)
{
	char dir[512];
	snprintf(dir, sizeof dir, "%s", path);
	for (char *p = dir + 1; *p; p++) {
		if (*p == '/') {
			*p = 0;
			(void)mkdir(dir, 0700);
			*p = '/';
		}
	}
}

static void write_bytes(const char *path, const void *data, size_t size)
{
	mkparents(path);
	FILE *f = __real_fopen(path, "wb");
	assert(f && fwrite(data, 1, size, f) == size && !__real_fclose(f));
}

static void fill_valid_card(unsigned char *buf, unsigned seed)
{
	memset(buf, 0, 131072);
	buf[0] = 'M';
	buf[1] = 'C';
	buf[127] = 'M' ^ 'C';
	for (size_t i = 8192; i < 16384; i++)
		buf[i] = (unsigned char)((seed * 31u + i * 7u) & 255u);
}

static void write_valid_card(const char *path, unsigned seed)
{
	unsigned char *buf = malloc(131072);
	assert(buf);
	fill_valid_card(buf, seed);
	write_bytes(path, buf, 131072);
	free(buf);
}

static void assert_file_matches(const char *path, const void *data, size_t size)
{
	FILE *f = __real_fopen(path, "rb");
	assert(f);
	unsigned char *got = malloc(size + 1);
	assert(got);
	size_t n = __real_fread(got, 1, size + 1, f);
	__real_fclose(f);
	assert(n == size && !memcmp(got, data, size));
	free(got);
}

static bool file_contains(const char *path, const char *needle)
{
	FILE *f = __real_fopen(path, "rb");
	if (!f)
		return false;
	char buf[16384];
	size_t n = __real_fread(buf, 1, sizeof buf - 1, f);
	__real_fclose(f);
	buf[n] = 0;
	return strstr(buf, needle) != NULL;
}

static void init_card(const char *sub)
{
	assert(!mkdir(sub, 0700) && !chdir(sub));
	assert(!__real_mkdir("sdmc:", 0700) && !mkdir("sdmc:/3ds", 0700) && !mkdir(BBP_ROOT, 0700));
}

/* ---- 1. O(legacy_files) scaling tests: 100g/38f (with & without .id) AND 380g/4f --------------------------- */

static void run_scaling_case(const char *sub, unsigned ngames, unsigned nlegacy_games, bool rich_38, bool seed_ids)
{
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		init_card(sub);
		unsigned char *disc = malloc(70000);
		unsigned char *state = malloc(65536);
		assert(disc && state);
		char (*paths)[128] = calloc(ngames, sizeof *paths);
		assert(paths);
		for (unsigned i = 0; i < ngames; i++) {
			char bin[128], cue[192];
			snprintf(paths[i], 128, "sdmc:/roms/Game_%03u.cue", i);
			snprintf(bin, sizeof bin, "sdmc:/roms/Game_%03u.bin", i);
			snprintf(cue, sizeof cue, "FILE \"Game_%03u.bin\" BINARY\n  TRACK 01 MODE1/2048\n    INDEX 01 00:00:00\n", i);
			memset(disc, (int)(i + 1), 70000);
			write_bytes(bin, disc, 70000);
			write_bytes(paths[i], cue, strlen(cue));
		}
		unsigned expected_files = 0;
		for (unsigned i = 0; i < nlegacy_games; i++) {
			char p[256], idtxt[512];
			if (seed_ids) {
				snprintf(idtxt, sizeof idtxt,
					"# BreadBox: the game these saves belong to\nversion=1\nsize=70000\nfirst=SLUS00%03u\nserial=SLUS00%03u\ndisc=/roms/game_%03u.bin\n",
					i + 100, i + 100, i);
				snprintf(p, sizeof p, BBP_SAVES_DIR "/Game_%03u.id", i);
				write_bytes(p, idtxt, strlen(idtxt));
			}
			snprintf(p, sizeof p, BBP_SAVES_DIR "/Game_%03u.srm", i);
			write_valid_card(p, i + 10);
			expected_files++;
			memset(state, (int)(i + 50), 65536);
			snprintf(p, sizeof p, BBP_STATES_DIR "/Game_%03u.sta", i);
			write_bytes(p, state, 65536);
			expected_files++;
			if (rich_38) {
				snprintf(p, sizeof p, BBP_STATES_DIR "/Game_%03u.sta.thm", i);
				write_bytes(p, "THM", 3);
				for (unsigned s = 0; s < 4; s++) {
					snprintf(p, sizeof p, BBP_STATES_DIR "/Game_%03u.st%u", i, s);
					write_bytes(p, state, 65536);
					snprintf(p, sizeof p, BBP_STATES_DIR "/Game_%03u.st%u.thm", i, s);
					write_bytes(p, "THM", 3);
				}
				snprintf(p, sizeof p, BBP_GAMES_DIR "/Game_%03u.ini", i);
				write_bytes(p, "smooth=1\n", 9);
				expected_files += 10;
				if (i == nlegacy_games - 1) {
					snprintf(p, sizeof p, BBP_CHEATS_DIR "/Game_%03u.cht", i);
					write_bytes(p, "cheats = 0\n", 11);
					snprintf(p, sizeof p, BBP_CHEATS_DIR "/Game_%03u.codes", i);
					write_bytes(p, "deadbeef\n", 9);
					expected_files += 2;
				}
			}
		}

		if (ngames == 380) {
			write_bytes(BBP_GAMES_DIR "/Game_000.ini", "smooth=1\n", 9);
			write_bytes(BBP_BACKUPS_DIR "/Game_000/00000001-save-1700000001.sta", state, 65536);
			expected_files += 2;
		}

		/* Phase 1: PLAN asks each library game's save name once (saveid_begin: its cue sheet, its disc's size, its
		 * owner record), never opens a disc image, and lists the old folders once. */
		memset(&g_io, 0, sizeof g_io);
		g_counting = true;
		ps1_plan_scope(true);
		unsigned planned_files = 0, planned_games = 0;
		unsigned planned_idx[16];
		for (unsigned i = 0; i < ngames; i++) {
			bb_move_plan pl;
			assert(ps1_plan_path(paths[i], &pl));
			if (pl.files > 0) {
				planned_files += pl.files;
				assert(planned_games < 16);
				planned_idx[planned_games++] = i;
			}
		}
		ps1_plan_scope(false);
		g_counting = false;
		io_counts_t plan_io = g_io;

		assert(planned_files == expected_files && planned_games == nlegacy_games);
		printf("ps1-audit: plan of %u games: %u opens (%u absent), %u stats (%u failed), %u listings, %u cue opens\n", ngames,
			plan_io.fopens, plan_io.fopen_fail, plan_io.stats, plan_io.stat_fail, plan_io.opendirs, plan_io.disc_fopens);
		/* One cue and image size per game. Only listed owner records need opening. */
		assert(!plan_io.fopen_fail);
		assert(plan_io.opendirs <= 8);
		assert(plan_io.disc_fopens <= ngames);                  /* the cue sheet only, never the image */
		assert(plan_io.disc_bytes_read <= (uint64_t)ngames * 256u);
		assert(plan_io.stats <= ngames + 1);
		assert(plan_io.fopens <= ngames + nlegacy_games);

		/* Phase 2: MOVE touches ONLY the legacy games; ZERO repeated disc opens when cached from Phase 1. */
		memset(&g_io, 0, sizeof g_io);
		g_counting = true;
		for (unsigned k = 0; k < planned_games; k++)
			assert(ps1_move_path(paths[planned_idx[k]]) == 0);
		g_counting = false;
		io_counts_t move_io = g_io;

		/* Bounds scale strictly with nlegacy_games & expected_files, NEVER with ngames (100 or 380). */
		/* The release engine checks three ownership files twice on both the
		 * candidate folder and the recovery probe, per migrated game. */
		assert(move_io.fopen_fail == move_io.absent_owner_probe);
		assert(move_io.absent_owner_probe <= nlegacy_games * 12);
		/* the save name was kept from Phase 1: no second lookup, no disc file opened */
		assert(move_io.disc_fopens == 0);
		assert(move_io.disc_bytes_read == 0);
		/* Verification and recovery reopen staged subdirectories. Bound those opens
		 * by migrated games and files, independently of the size of the library. */
		/* +4 per game: the fresh look before the receipt lists the four old folders once (no probe per name) */
		assert(move_io.opendirs <= nlegacy_games * 28 + expected_files * 3);
		assert(move_io.fopens <= nlegacy_games * 48 + expected_files * 6);
		assert(move_io.stats <= nlegacy_games * 32 + expected_files * 28);

		if (ngames == 380) {
			char folder[512], settings[600];
			assert(ps1_route_for_save(paths[0], "Game_000", folder, sizeof folder) == BBP_ROUTE_NEW);
			snprintf(settings, sizeof settings, "%s/Settings.ini", folder);
			assert_file_matches(settings, (const unsigned char *)"smooth=1\n", 9);
			bb_move_plan resumed;
			assert(ps1_plan_path(paths[0], &resumed));
			assert(resumed.files == expected_files && resumed.receipted == expected_files);
		}

		printf("ps1-audit: scaling %ug/%uf(%s) PASS "
		       "(PLAN: opens=%u/%u fail=%u disc=%u discB=%llu stat_fail=%u opendir=%u; "
		       "MOVE: opens=%u/%u fail=%u disc=%u discB=%llu stat_fail=%u opendir=%u)\n",
		       ngames, expected_files, seed_ids ? "with-id" : "no-id",
		       plan_io.fopen_ok, plan_io.fopens, plan_io.fopen_fail, plan_io.disc_fopens,
		       (unsigned long long)plan_io.disc_bytes_read, plan_io.stat_fail, plan_io.opendirs,
		       move_io.fopen_ok, move_io.fopens, move_io.fopen_fail, move_io.disc_fopens,
		       (unsigned long long)move_io.disc_bytes_read, move_io.stat_fail, move_io.opendirs);
		free(paths);
		free(disc);
		free(state);
		_exit(0);
	}
	int st;
	assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

/* ---- 2. Save migration and recovery regressions -------------------------------------------------------- */

static unsigned g_asks;
static bbm_legacy_choice resume_choice(const bbm_legacy_choice_info *info, void *context)
{
	unsigned *answer = context;
	assert(info->snapshot);
	g_asks++;
	return (bbm_legacy_choice)*answer;
}

static void test_audit_findings(void)
{
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		init_card("audit-findings");

		/* Seed game Solo with valid 128 KiB card + >256 KiB state. */
		const char *disc = "sdmc:/roms/Solo.bin";
		write_bytes(disc, "SOLO-PS1-DISC-IMAGE-DATA", 24);
		const char *solo_id =
			"# BreadBox: the game these saves belong to\nversion=1\nsize=24\nfirst=SLUS00777\nserial=SLUS00777\ndisc=/roms/solo.bin\n";
		write_bytes(BBP_SAVES_DIR "/Solo.id", solo_id, strlen(solo_id));
		write_valid_card(BBP_SAVES_DIR "/Solo.srm", 1);

		unsigned char *big_state = malloc(300000);
		assert(big_state);
		memset(big_state, 0x33, 300000);
		write_bytes(BBP_STATES_DIR "/Solo.sta", big_state, 300000);
		struct timespec fixed_ts[2] = {{.tv_sec = 1700001000}, {.tv_sec = 1700001000}};
		assert(!utimensat(AT_FDCWD, BBP_STATES_DIR "/Solo.sta", fixed_ts, 0));

		ps1_identity_t id;
		assert(ps1_identity_for_name("Solo", &id) && id.tag[0]);

		/* Canonical backup-group function agrees with id.backup_group. */
		char canon_bg[300];
		assert(ps1_backup_group_path(canon_bg, sizeof canon_bg, id.backup_key) > 0);
		assert(!strcmp(canon_bg, id.backup_group));

		unsigned answer = BBM_CHOICE_HOLD;
		bbm_cards cards = {.ask = resume_choice, .ctx = &answer};
		bbm_set_cards(&cards);

		/* Initial move succeeds. */
		char folder[512];
		assert(ps1_progress_route(&id, folder, sizeof folder, true, NULL, NULL, NULL) == BBP_ROUTE_NEW);

		/* >256 KiB state modified past 256 KiB with EQUAL mtime is detected & imported. */
		big_state[280000] ^= 0x5A;
		write_bytes(BBP_STATES_DIR "/Solo.sta", big_state, 300000);
		assert(!utimensat(AT_FDCWD, BBP_STATES_DIR "/Solo.sta", fixed_ts, 0));
		char folder2[512];
		assert(ps1_progress_route(&id, folder2, sizeof folder2, true, NULL, NULL, NULL) == BBP_ROUTE_BLOCKED);
		answer = BBM_CHOICE_USE_OLDER;
		assert(ps1_progress_route(&id, folder2, sizeof folder2, true, NULL, NULL, NULL) == BBP_ROUTE_NEW);
		char dst_sta[600];
		snprintf(dst_sta, sizeof dst_sta, "%s/Slot 1/Continue.state", folder);
		assert_file_matches(dst_sta, big_state, 300000);
		free(big_state);

		/* Keep the current generation and leave the loose copy intact. */
		answer = BBM_CHOICE_KEEP_CURRENT;
		unsigned char *card_096 = malloc(131072);
		unsigned char *card_095 = malloc(131072);
		assert(card_096 && card_095);
		fill_valid_card(card_096, 88);
		fill_valid_card(card_095, 99);
		char dst_card[600], receipt[600];
		snprintf(dst_card, sizeof dst_card, "%s/Slot 1/Memory card 1.mcr", folder);
		snprintf(receipt, sizeof receipt, "%s/" BBM_RECEIPT, folder);
		write_bytes(dst_card, card_096, 131072);
		write_bytes(BBP_SAVES_DIR "/Solo.srm", card_095, 131072);
		assert(ps1_progress_route(&id, folder2, sizeof folder2, true, NULL, NULL, NULL) == BBP_ROUTE_NEW);
		assert_file_matches(dst_card, card_096, 131072);
		assert_file_matches(BBP_SAVES_DIR "/Solo.srm", card_095, 131072);
		assert(file_contains(receipt, "\nK "));

		/* A damaged card in the folder (512 B, or 128 KiB of zeros) does not refuse the game for
		 * good: the route keeps it byte for byte and the card loader asks about it at the start (as 0.9.5 does,
		 * with Backups' copy to restore). Nothing of either card is rewritten by the route. */
		write_bytes(dst_card, card_096, 512);
		assert(ps1_progress_route(&id, folder2, sizeof folder2, true, NULL, NULL, NULL) == BBP_ROUTE_NEW);
		assert_file_matches(dst_card, card_096, 512);
		assert_file_matches(BBP_SAVES_DIR "/Solo.srm", card_095, 131072);
		unsigned char *zero_card = calloc(1, 131072);
		assert(zero_card);
		write_bytes(dst_card, zero_card, 131072);
		assert(ps1_progress_route(&id, folder2, sizeof folder2, true, NULL, NULL, NULL) == BBP_ROUTE_NEW);
		assert_file_matches(dst_card, zero_card, 131072);
		assert_file_matches(BBP_SAVES_DIR "/Solo.srm", card_095, 131072);
		free(zero_card);
		/* Something that is not a card file at all (a folder in its place, by hand): the route does not look (no file
		 * call per launch); the card loader finds no card it can read and asks, as for any damaged card. Untouched. */
		assert(!unlink(dst_card) && !mkdir(dst_card, 0777));
		assert(ps1_progress_route(&id, folder2, sizeof folder2, true, NULL, NULL, NULL) == BBP_ROUTE_NEW);
		struct stat dir_card;
		assert(!stat(dst_card, &dir_card) && S_ISDIR(dir_card.st_mode));
		assert(!rmdir(dst_card));

		/* Restore valid 0.9.6 card -> succeeds again. */
		write_bytes(dst_card, card_096, 131072);
		assert(ps1_progress_route(&id, folder2, sizeof folder2, true, NULL, NULL, NULL) == BBP_ROUTE_NEW);

		/* Corrupt/tampered BBMOVE3 receipt (no .bak recovery) fails resync -> BLOCKED! */
		char receipt_bak[620];
		snprintf(receipt_bak, sizeof receipt_bak, "%s.bak", receipt);
		(void)unlink(receipt_bak);
		write_bytes(receipt, "BBMOVE3\nO WRONG-TAG\n", 20);
		assert(ps1_progress_route(&id, folder2, sizeof folder2, true, NULL, NULL, NULL) == BBP_ROUTE_BLOCKED);
		assert(!folder2[0]);
		assert(ps1_launch_progress_for_save(disc, "Solo") == BBP_ROUTE_BLOCKED);
		assert(!ps1_progress_active_dir());
		free(card_096);
		free(card_095);

		/* A new-first game can keep its current card after play on 0.9.5. */
		const char *fresh_disc = "sdmc:/roms/FreshNew.bin";
		write_bytes(fresh_disc, "FRESH-NEW-096-FIRST-DISC", 24);
		assert(ps1_launch_progress_for_save(fresh_disc, "FreshNew") == BBP_ROUTE_NEW);
		char fresh_dir[512];
		snprintf(fresh_dir, sizeof fresh_dir, "%s", ps1_progress_active_dir());
		ps1_progress_clear();
		unsigned char *fn_096 = malloc(131072), *fn_095 = malloc(131072);
		assert(fn_096 && fn_095);
		fill_valid_card(fn_096, 61);
		fill_valid_card(fn_095, 62);
		char fn_dst[600];
		snprintf(fn_dst, sizeof fn_dst, "%s/Slot 1/Memory card 1.mcr", fresh_dir);
		write_bytes(fn_dst, fn_096, 131072);
		write_bytes(BBP_SAVES_DIR "/FreshNew.srm", fn_095, 131072);
		assert(ps1_launch_progress_for_save(fresh_disc, "FreshNew") == BBP_ROUTE_NEW);
		assert_file_matches(fn_dst, fn_096, 131072);
		assert_file_matches(BBP_SAVES_DIR "/FreshNew.srm", fn_095, 131072);
		ps1_progress_clear();
		free(fn_096);
		free(fn_095);

		/* Backup-only PlayStation card & multi-disc deduplication in plan_scope. */
		init_card("finding7-card");
		write_bytes(BBP_BACKUPS_DIR "/gba-12345678/00000001-save-1.sav", "gba", 3);
		assert(!ps1_has_legacy());
		write_bytes(BBP_BACKUPS_DIR "/RingOnly/00000001-save-1.sta", "ring", 4);
		assert(ps1_has_legacy());
		assert(!unlink(BBP_BACKUPS_DIR "/RingOnly/00000001-save-1.sta"));
		assert(!rmdir(BBP_BACKUPS_DIR "/RingOnly"));
		assert(!ps1_has_legacy());

		/* Multi-disc deduplication: Disc 1 + Disc 2 in one batch counted ONCE (its card; the Game Code cards stay). */
		write_bytes("sdmc:/roms/Chrono (Disc 1).bin", "CHRONO-DISC-ONE-IMAGE!", 22);
		write_bytes("sdmc:/roms/Chrono (Disc 2).bin", "CHRONO-DISC-TWO-IMAGE!", 22);
		const char *cid =
			"# BreadBox: the game these saves belong to\nversion=1\nsize=22\nfirst=SLUS01041\nserial=SLUS01041\nserial=SLUS01080\ndisc=/roms/chrono (disc 1).bin\n";
		write_bytes(BBP_SAVES_DIR "/Chrono (Disc 1).id", cid, strlen(cid));
		write_valid_card(BBP_SAVES_DIR "/Chrono (Disc 1).srm", 31);
		write_valid_card(BBP_SAVES_DIR "/SLUS-01041_1.mcd", 32);
		write_valid_card(BBP_SAVES_DIR "/SLUS-01080_1.mcd", 33);
		ps1_plan_scope(true);
		bb_move_plan p1, p2;
		assert(ps1_plan_path("sdmc:/roms/Chrono (Disc 1).bin", &p1) && p1.files == 1);
		assert(ps1_plan_path("sdmc:/roms/Chrono (Disc 2).bin", &p2) && p2.files == 0);
		ps1_plan_scope(false);

		puts("ps1-audit: Findings 1, 2, 3, 5, 6, 7 regressions PASS");
		_exit(0);
	}
	int st;
	assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

/* ---- 3. Shared memory cards (pcsx-card1.mcd, pcsx-card2.mcd) across multiple games & discs ----------------- */

static void test_private_card_route(const char *folder)
{
	char path[512], actual[512];
	unsigned char mode = 1;
	assert(snprintf(path, sizeof path, "%s/" BBP_PS1_PRIVATE_CARDS, folder) < (int)sizeof path);
	write_bytes(path, &mode, sizeof mode);
	assert(ps1_progress_activate("Atlas", folder, "atlas-private"));
	assert(snprintf(path, sizeof path, "%s/Slot 1/Memory card 1.mcr", folder) < (int)sizeof path);
	assert(ps1_progress_card_path(actual, sizeof actual, BBP_SAVES_DIR "/pcsx-card1.mcd"));
	assert(!strcmp(path, actual));
	assert(!strcmp(ps1_progress_card_backup_group(BBP_SAVES_DIR "/pcsx-card1.mcd"), "atlas-private"));
	/* card 2 has no private copy: the 0.9.5 shared file and its own 0.9.5 backups */
	assert(!ps1_progress_card_path(actual, sizeof actual, BBP_SAVES_DIR "/pcsx-card2.mcd"));
	assert(!ps1_progress_card_backup_group(BBP_SAVES_DIR "/pcsx-card2.mcd"));
	assert(snprintf(path, sizeof path, "%s/" BBP_SLOT_JOURNAL, folder) < (int)sizeof path);
	write_bytes(path, &mode, sizeof mode);
	assert(!ps1_progress_activate("Atlas", folder, "atlas-private"));
	assert(!unlink(path));
	assert(snprintf(path, sizeof path, "%s/" BBP_PS1_PRIVATE_CARDS, folder) < (int)sizeof path);
	assert(!unlink(path));
}

static bool path_exists(const char *path)
{
	struct stat st;
	return !stat(path, &st);
}

/* Shared cards are no game's progress: nothing moves
 * them, every game (moved or not) opens the 0.9.5 file, so 0.9.6 and a re-installed 0.9.5 see each other's saves. */
static void test_shared_cards_multi_game_and_disc(void)
{
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		init_card("shared-cards");
		unsigned char *sh1 = malloc(131072), *sh2 = malloc(131072);
		assert(sh1 && sh2);
		fill_valid_card(sh1, 101);
		fill_valid_card(sh2, 102);
		write_bytes(BBP_SAVES_DIR "/pcsx-card1.mcd", sh1, 131072);
		write_bytes(BBP_SAVES_DIR "/pcsx-card2.mcd", sh2, 131072);
		write_bytes(BBP_SAVES_DIR "/pcsx-card2.mcd.bak", sh1, 131072);

		write_bytes("sdmc:/roms/Atlas.bin", "ATLAS-PS1-DISC-IMAGE", 20);
		write_bytes("sdmc:/roms/Bravo.bin", "BRAVO-PS1-DISC-IMAGE", 20);
		write_bytes("sdmc:/roms/Chrono (Disc 1).bin", "CHRONO-DISC1-PS1-IMG", 20);
		write_bytes("sdmc:/roms/Chrono (Disc 2).bin", "CHRONO-DISC2-PS1-IMG", 20);

		/* An SD whose only PlayStation files are the shared cards has nothing to move. */
		assert(!ps1_has_legacy());

		const struct {
			const char *save, *file;
		} games[4] = {
			{"Atlas", "sdmc:/roms/Atlas.bin"},
			{"Bravo", "sdmc:/roms/Bravo.bin"},
			{"Chrono (Disc 1)", "sdmc:/roms/Chrono (Disc 1).bin"},
			{"Chrono (Disc 1)", "sdmc:/roms/Chrono (Disc 2).bin"},   /* started from disc 2: the same game */
		};
		for (unsigned round = 0; round < 2; round++)
			for (unsigned i = 0; i < 4; i++) {
				assert(ps1_launch_progress_for_save(games[i].file, games[i].save) == BBP_ROUTE_NEW);
				char out[512];
				assert(!ps1_progress_card_path(out, sizeof out, BBP_SAVES_DIR "/pcsx-card1.mcd"));
				assert(!ps1_progress_card_path(out, sizeof out, BBP_SAVES_DIR "/pcsx-card2.mcd"));
				assert(!ps1_progress_card_backup_group(BBP_SAVES_DIR "/pcsx-card1.mcd"));
				assert(!ps1_progress_card_backup_group(BBP_SAVES_DIR "/pcsx-card2.mcd"));
				assert(!ps1_progress_card_backup_group(BBP_SAVES_DIR "/SLUS-01041_1.mcd"));   /* Game Code: its own ring */
				if (i == 0 && !round) {
					char folder[512];
					snprintf(folder, sizeof folder, "%s", ps1_progress_active_dir());
					test_private_card_route(folder);
				}
				ps1_progress_clear();
				if (!round)
					continue;
				/* Second round: "0.9.5" (the same path) and "0.9.6" (no mapping) wrote card 1 in turn. */
				fill_valid_card(sh1, 110 + i);
				write_bytes(BBP_SAVES_DIR "/pcsx-card1.mcd", sh1, 131072);
			}
		/* Every scenario leaves the shared cards byte for byte at their 0.9.5 paths, .bak included, and makes no
		 * other copy of them. */
		assert_file_matches(BBP_SAVES_DIR "/pcsx-card1.mcd", sh1, 131072);
		assert_file_matches(BBP_SAVES_DIR "/pcsx-card2.mcd", sh2, 131072);
		unsigned char *sh2_bak = malloc(131072);
		assert(sh2_bak);
		fill_valid_card(sh2_bak, 101);
		assert_file_matches(BBP_SAVES_DIR "/pcsx-card2.mcd.bak", sh2_bak, 131072);
		free(sh2_bak);
		assert(!path_exists(BB_PROGRESS_ROOT "/PlayStation/Shared"));
		assert(!path_exists(BBP_PROGRESS_BACKUPS_DIR "/ps1-shared-cards"));

		/* A damaged shared card never refuses a game: it is the card loader's to ask about. */
		unsigned char *zero = calloc(1, 131072);
		assert(zero);
		write_bytes(BBP_SAVES_DIR "/pcsx-card1.mcd", zero, 131072);
		assert(ps1_launch_progress_for_save("sdmc:/roms/Bravo.bin", "Bravo") == BBP_ROUTE_NEW);
		ps1_progress_clear();
		assert_file_matches(BBP_SAVES_DIR "/pcsx-card1.mcd", zero, 131072);
		free(zero);
		free(sh1);
		free(sh2);
		puts("ps1-audit: shared memory cards stay at their 0.9.5 paths across games, discs and versions PASS");
		_exit(0);
	}
	int st;
	assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

static unsigned g_notices;
static void count_notice(bbm_notice what, void *ctx)
{
	(void)what;
	(void)ctx;
	g_notices++;
}

static void test_launch_routing_overhead(void)
{
	pid_t pid = fork();
	assert(pid >= 0);
	if (pid == 0) {
		init_card("launch-overhead");
		unsigned char *card = malloc(131072);
		unsigned char *state = malloc(300000);
		unsigned char *thm = malloc(98304);
		assert(card && state && thm);
		fill_valid_card(card, 41);
		memset(state, 0x42, 300000);
		memset(thm, 0x21, 98304);
		/* Populate realistic 100-entry flat directories alongside CTR's 7 legacy files. */
		for (unsigned i = 0; i < 100; i++) {
			char p[160];
			snprintf(p, sizeof p, BBP_SAVES_DIR "/Other%03u.srm", i);
			write_bytes(p, "x", 1);
			snprintf(p, sizeof p, BBP_STATES_DIR "/Other%03u.sta", i);
			write_bytes(p, "x", 1);
			snprintf(p, sizeof p, BBP_GAMES_DIR "/Other%03u.ini", i);
			write_bytes(p, "x", 1);
		}
		write_bytes(BBP_SAVES_DIR "/CTR.srm", card, 131072);
		write_bytes(BBP_STATES_DIR "/CTR.sta", state, 300000);
		write_bytes(BBP_STATES_DIR "/CTR.sta.thm", thm, 98304);
		write_bytes(BBP_STATES_DIR "/CTR.st0", state, 300000);
		write_bytes(BBP_STATES_DIR "/CTR.st0.thm", thm, 98304);
		write_bytes(BBP_STATES_DIR "/CTR.st1", state, 300000);
		write_bytes(BBP_GAMES_DIR "/CTR.ini", "o.clock=57\n", 11);

		unsigned answer = BBM_CHOICE_HOLD;
		g_notices = 0;
		bbm_cards cards = {.ask = resume_choice, .notice = count_notice, .ctx = &answer};
		bbm_set_cards(&cards);

		/* First launch moves CTR into its folder; end session like Quit. */
		ps1_launch_folder lf = {0};
		assert(ps1_launch_folder_for_save("sdmc:/roms/CTR.cue", "CTR", &lf) == BBP_ROUTE_NEW);
		assert(lf.folder[0]);
		bbp_session_end();

		/* Second launch: exact settled path (ps1_settled_route_for_save carries known_live into confirm). */
		char settled[512] = {0};
		assert(ps1_settled_route_for_save("sdmc:/roms/CTR.cue", "CTR", settled, sizeof settled) == BBP_ROUTE_NEW);
		snprintf(g_legacy_prefix, sizeof g_legacy_prefix, "%s", "CTR");
		snprintf(g_folder_prefix, sizeof g_folder_prefix, "%s", lf.folder);
		memset(&g_io, 0, sizeof g_io);
		g_counting = true;
		ps1_launch_folder lf2 = {0};
		assert(ps1_launch_folder_for_save("sdmc:/roms/CTR.cue", "CTR", &lf2) == BBP_ROUTE_NEW);
		g_counting = false;
		g_legacy_prefix[0] = 0;
		g_folder_prefix[0] = 0;
		printf("ps1-launch-overhead: fopens=%u game_id=%u receipt=%u legacy_open=%u legacy_bytes=%llu "
		       "stats=%u stat_fail=%u opendirs=%u legacy_opendirs=%u folder_opendirs=%u readdirs=%u\n",
		       g_io.fopens, g_io.game_id_fopens, g_io.receipt_fopens, g_io.legacy_fopens,
		       (unsigned long long)g_io.legacy_bytes_read, g_io.stats, g_io.stat_fail,
		       g_io.opendirs, g_io.legacy_opendirs, g_io.folder_opendirs, g_io.readdirs);
		assert(g_io.receipt_fopens == 1);
		assert(g_io.legacy_opendirs == 5);
		assert(g_io.folder_opendirs <= 2);
		assert(g_io.stat_fail <= 3);
		assert(g_io.game_id_fopens <= 7);
		assert(g_io.readdirs <= 360);
		assert(g_io.legacy_fopens == 7);
		assert(g_io.legacy_bytes_read == 131072u + 2u * 98304u + 11u + 3u * 65536u);
		bbp_session_end();

		/* Recovery file beside an old item falls back from prescan to full recovery check (unreadable notice). */
		write_bytes(BBP_SAVES_DIR "/CTR.srm.tmp", "cut", 3);
		unsigned before_notices = g_notices;
		ps1_launch_folder lf3 = {0};
		assert(ps1_launch_folder_for_save("sdmc:/roms/CTR.cue", "CTR", &lf3) == BBP_ROUTE_NEW);
		assert(g_notices == before_notices + 1);
		bbp_session_end();
		unlink(BBP_SAVES_DIR "/CTR.srm.tmp");

		free(card);
		free(state);
		free(thm);
		_exit(0);
	}
	int st;
	assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

static void upper_ascii(char *dst, size_t cap, const char *src)
{
	size_t i = 0;
	for (; src[i] && i + 1 < cap; i++)
		dst[i] = (src[i] >= 'a' && src[i] <= 'z') ? (char)(src[i] - ('a' - 'A')) : src[i];
	dst[i] = 0;
}

static void put32le_u(unsigned char *p, uint32_t v)
{
	p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
	p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}

static void write_valid_slots_ini(const char *path)
{
	unsigned char w[WIRE_BYTES];
	memset(w, 0, sizeof w);
	memcpy(w, "BBSLOTS3", 8);
	put32le_u(w + 8, 1);
	put32le_u(w + 12, 1);
	put32le_u(w + HEADER_BYTES, 1);
	put32le_u(w + WIRE_ACTIVE, 1);
	uint32_t crc;
	uint64_t fnv;
	bbg_hash_mem(w, WIRE_BYTES - 4, &crc, &fnv);
	put32le_u(w + WIRE_BYTES - 4, crc);
	write_bytes(path, w, sizeof w);
}

static void test_casefold_markers_and_ring(void)
{
	pid_t pid = fork();
	assert(pid >= 0);
	if (pid == 0) {
		char up_manifest[64], up_managed[64], up_ring[64];
		upper_ascii(up_manifest, sizeof up_manifest, BBP_SLOT_MANIFEST_NAME);
		upper_ascii(up_managed, sizeof up_managed, BBP_SLOT_MANAGED);
		upper_ascii(up_ring, sizeof up_ring, BBM_RING_STAGE);
		init_card("casefold-markers");
		assert(bbfs_ascii_ieq(up_manifest, BBP_SLOT_MANIFEST_NAME));
		assert(bbfs_ascii_ieq(up_managed, BBP_SLOT_MANAGED));
		assert(bbfs_ascii_ieq(up_ring, BBM_RING_STAGE));
		assert(!bbfs_ascii_ieq(up_manifest, "Slots.in"));
		assert(!test_mkdir("cf_probe", 0700));
		bool casefold = test_one_folder("cf_probe", "CF_PROBE");

		unsigned answer = BBM_CHOICE_HOLD;
		bbm_cards cards = {.ask = resume_choice, .ctx = &answer};
		bbm_set_cards(&cards);

		/* 1. Recased Save Slots markers (Slots.ini and .bb-slot-layout) with a changed legacy card. */
		const char *names[2] = {"CaseSlot", "CaseMark"};
		const char *markers[2] = {up_manifest, up_managed};
		for (unsigned i = 0; i < 2; i++) {
			char rom[128], srm[256], mp[600];
			snprintf(rom, sizeof rom, "sdmc:/roms/%s.cue", names[i]);
			snprintf(srm, sizeof srm, BBP_SAVES_DIR "/%s.srm", names[i]);
			write_valid_card(srm, 10 + i);
			ps1_launch_folder lf = {0};
			assert(ps1_launch_folder_for_save(rom, names[i], &lf) == BBP_ROUTE_NEW);
			assert(lf.folder[0]);
			bbp_session_end();

			snprintf(mp, sizeof mp, "%s/%s", lf.folder, markers[i]);
			if (i == 0) write_valid_slots_ini(mp);
			else write_bytes(mp, "1", 1);
			write_valid_card(srm, 30 + i);
			struct timespec later[2] = {{.tv_sec = 1700009000}, {.tv_sec = 1700009000}};
			assert(!utimensat(AT_FDCWD, srm, later, 0));

			ps1_launch_folder lf2 = {0};
			unsigned asks_before = g_asks;
			bbp_launch_begin(0);
			assert(bbp_launch_verified(lf.folder, 0, 1, 1) == 0);
			bbp_route_result r = ps1_launch_folder_for_save(rom, names[i], &lf2);
			bbp_launch_end();
			if (casefold) {
				assert(r == BBP_ROUTE_NEW && g_asks == asks_before);
			} else {
				assert(r == BBP_ROUTE_BLOCKED && g_asks == asks_before + 1);
			}
			bbp_session_end();
		}

		/* 2. Recased staged backup ring (.bb-ring) is found and published on FAT/casefold, ignored on POSIX. */
		write_valid_card(BBP_SAVES_DIR "/CaseRing.srm", 50);
		ps1_launch_folder lfr = {0};
		assert(ps1_launch_folder_for_save("sdmc:/roms/CaseRing.cue", "CaseRing", &lfr) == BBP_ROUTE_NEW);
		assert(lfr.folder[0] && lfr.backup_group[0]);
		bbp_session_end();

		char ring_dir[600], ring_file[640], pub_file[640];
		snprintf(ring_dir, sizeof ring_dir, "%s/%s", lfr.folder, up_ring);
		snprintf(ring_file, sizeof ring_file, "%s/00000001-exit-1700000001.sta", ring_dir);
		write_bytes(ring_file, "RINGDATA", 8);

		ps1_launch_folder lfr2 = {0};
		assert(ps1_launch_folder_for_save("sdmc:/roms/CaseRing.cue", "CaseRing", &lfr2) == BBP_ROUTE_NEW);
		snprintf(pub_file, sizeof pub_file, "%s/00000001-exit-1700000001.sta", lfr2.backup_group);
		struct stat st;
		if (casefold) {
			assert(__real_stat(ring_dir, &st) && errno == ENOENT);
			assert(!__real_stat(pub_file, &st) && S_ISREG(st.st_mode));
		} else {
			assert(!__real_stat(ring_dir, &st) && S_ISDIR(st.st_mode));
			assert(__real_stat(pub_file, &st) && errno == ENOENT);
		}
		bbp_session_end();

		/* 3. Receipt candidate seen by stat() whose fopen() fails with ENOENT is never classified as absent. */
		snprintf(g_enoent_fopen_path, sizeof g_enoent_fopen_path, "%s/moved.id", lfr.folder);
		assert(bbp_slot_receipt_state(lfr.folder) == -1);
		assert(!g_enoent_fopen_path[0]);
		assert(bbp_slot_receipt_state(lfr.folder) == 1);

		printf("ps1-audit: casefold markers, ring & receipt-open (%s) PASS\n", casefold ? "casefold" : "posix");
		_exit(0);
	}
	int st;
	assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

static void copy_file_raw(const char *src, const char *dst)
{
	FILE *in = __real_fopen(src, "rb");
	assert(in);
	mkparents(dst);
	FILE *out = __real_fopen(dst, "wb");
	assert(out);
	unsigned char buf[4096];
	size_t n;
	while ((n = __real_fread(buf, 1, sizeof buf, in)) > 0)
		assert(fwrite(buf, 1, n, out) == n);
	assert(!__real_fclose(in) && !__real_fclose(out));
}

/* Explicit test for the ONE remaining documented miss: a >256 KiB PS1 save state with identical size, identical
 * SD timestamp, and a byte mutation strictly OUTSIDE all 16 x 4 KiB sample blocks. */
static void test_resync_fast_outside_sample_documented_miss(void)
{
	pid_t pid = fork();
	assert(pid >= 0);
	if (pid == 0) {
		init_card("docmiss-outside");
		unsigned char *orig = malloc(300000), *mut = malloc(300000);
		assert(orig && mut);
		memset(orig, 0x33, 300000);
		memcpy(mut, orig, 300000);
		/* For size=300000: block 0 = [0..4096), block 1 = [19726..23822). Offset 10000 is outside every sample block. */
		mut[10000] ^= 0x5A;
		write_valid_card(BBP_SAVES_DIR "/DocMiss.srm", 5);
		write_bytes(BBP_STATES_DIR "/DocMiss.sta", orig, 300000);
		struct timespec fixed_ts[2] = {{.tv_sec = 1700001000}, {.tv_sec = 1700001000}};
		assert(!utimensat(AT_FDCWD, BBP_STATES_DIR "/DocMiss.sta", fixed_ts, 0));

		unsigned answer = BBM_CHOICE_HOLD;
		bbm_cards cards = {.ask = resume_choice, .ctx = &answer};
		bbm_set_cards(&cards);

		ps1_launch_folder lf = {0};
		assert(ps1_launch_folder_for_save("sdmc:/roms/DocMiss.cue", "DocMiss", &lf) == BBP_ROUTE_NEW);
		bbp_session_end();
		char cache_path[600], dst_sta[600];
		snprintf(cache_path, sizeof cache_path, "%s/.bb-resync.id", lf.folder);
		snprintf(dst_sta, sizeof dst_sta, "%s/Slot 1/Continue.state", lf.folder);
		assert(path_exists(cache_path));

		/* Mutate byte 10000 (outside all 16 sample blocks) keeping SAME size and SAME timestamp. */
		write_bytes(BBP_STATES_DIR "/DocMiss.sta", mut, 300000);
		assert(!utimensat(AT_FDCWD, BBP_STATES_DIR "/DocMiss.sta", fixed_ts, 0));
		snprintf(g_legacy_prefix, sizeof g_legacy_prefix, "%s", "DocMiss");
		memset(&g_io, 0, sizeof g_io);
		unsigned asks_before = g_asks;
		g_counting = true;
		ps1_launch_folder lf2 = {0};
		assert(ps1_launch_folder_for_save("sdmc:/roms/DocMiss.cue", "DocMiss", &lf2) == BBP_ROUTE_NEW);
		g_counting = false;
		g_legacy_prefix[0] = 0;
		assert(g_asks == asks_before);
		assert(g_io.legacy_fopens == 2 && g_io.legacy_bytes_read == 131072u + 65536u);
		assert_file_matches(dst_sta, orig, 300000);
		assert_file_matches(BBP_STATES_DIR "/DocMiss.sta", mut, 300000);
		bbp_session_end();

		/* Without the cache record, full hash detects and imports the exact mutated bytes. */
		assert(!unlink(cache_path));
		assert(ps1_launch_folder_for_save("sdmc:/roms/DocMiss.cue", "DocMiss", &lf2) == BBP_ROUTE_BLOCKED);
		answer = BBM_CHOICE_USE_OLDER;
		assert(ps1_launch_folder_for_save("sdmc:/roms/DocMiss.cue", "DocMiss", &lf2) == BBP_ROUTE_NEW);
		assert_file_matches(dst_sta, mut, 300000);
		bbp_session_end();

		free(orig);
		free(mut);
		puts("ps1-audit: >256 KiB outside-sample equal-stamp documented miss PASS");
		_exit(0);
	}
	int st;
	assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

static void test_resync_fast_path(void)
{
	pid_t pid = fork();
	assert(pid >= 0);
	if (pid == 0) {
		init_card("resync-fast");
		unsigned char *card = malloc(131072), *card2 = malloc(131072);
		unsigned char *state = malloc(300000), *state2 = malloc(300000);
		unsigned char *exact256 = malloc(262144), *over256 = malloc(262145);
		unsigned char *bigcht = malloc(300000);
		assert(card && card2 && state && state2 && exact256 && over256 && bigcht);
		fill_valid_card(card, 71);
		fill_valid_card(card2, 72);
		memset(state, 0x55, 300000);
		memset(exact256, 0x44, 262144);
		memset(over256, 0x66, 262145);
		memset(bigcht, 'A', 300000);

		write_bytes(BBP_SAVES_DIR "/Fast.srm", card, 131072);
		write_bytes(BBP_STATES_DIR "/Fast.sta", state, 300000);
		write_bytes(BBP_STATES_DIR "/Fast.st0", exact256, 262144);
		write_bytes(BBP_STATES_DIR "/Fast.st1", over256, 262145);
		write_bytes(BBP_CHEATS_DIR "/Fast.cht", bigcht, 300000);
		write_bytes(BBP_GAMES_DIR "/Fast.ini", "o.clock=57\n", 11);
		struct timespec base_ts[2] = {{.tv_sec = 1700001000}, {.tv_sec = 1700001000}};
		assert(!utimensat(AT_FDCWD, BBP_SAVES_DIR "/Fast.srm", base_ts, 0));
		assert(!utimensat(AT_FDCWD, BBP_STATES_DIR "/Fast.sta", base_ts, 0));
		assert(!utimensat(AT_FDCWD, BBP_STATES_DIR "/Fast.st0", base_ts, 0));
		assert(!utimensat(AT_FDCWD, BBP_STATES_DIR "/Fast.st1", base_ts, 0));
		assert(!utimensat(AT_FDCWD, BBP_CHEATS_DIR "/Fast.cht", base_ts, 0));

		unsigned answer = BBM_CHOICE_HOLD;
		bbm_cards cards = {.ask = resume_choice, .ctx = &answer};
		bbm_set_cards(&cards);

		/* 1. First launch moves Fast and writes .bb-resync.id (BBRSYNC3). */
		ps1_launch_folder lf = {0};
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf) == BBP_ROUTE_NEW);
		assert(lf.folder[0]);
		bbp_session_end();
		char cache_path[600], dst_srm[600], dst_sta[600], dst_st0[600], dst_st1[600], dst_cht[600];
		snprintf(cache_path, sizeof cache_path, "%s/.bb-resync.id", lf.folder);
		snprintf(dst_srm, sizeof dst_srm, "%s/Slot 1/Memory card 1.mcr", lf.folder);
		snprintf(dst_sta, sizeof dst_sta, "%s/Slot 1/Continue.state", lf.folder);
		snprintf(dst_st0, sizeof dst_st0, "%s/Slot 1/Postcard 1.state", lf.folder);
		snprintf(dst_st1, sizeof dst_st1, "%s/Slot 1/Postcard 2.state", lf.folder);
		snprintf(dst_cht, sizeof dst_cht, "%s/Cheats.cht", lf.folder);
		assert(path_exists(cache_path));

		/* 2. Warm launch: 256 KiB exact state (.st0), 300 KiB cheat (.cht), card (.srm), and .ini are ALWAYS fully
		 * hashed; ONLY >256 KiB states (.sta and .st1) take the 16x4KiB (65,536 B) sampled shortcut! */
		const uint64_t expected_fast_bytes = 131072u + 262144u + 300000u + 11u + 2u * 65536u;
		snprintf(g_legacy_prefix, sizeof g_legacy_prefix, "%s", "Fast");
		memset(&g_io, 0, sizeof g_io);
		g_counting = true;
		ps1_launch_folder lf2 = {0};
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		g_counting = false;
		assert(g_io.legacy_fopens == 6 && g_io.legacy_bytes_read == expected_fast_bytes);
		bbp_session_end();

		/* 3. Sample read error on .sta falls back cleanly to full hash (reads full bytes, succeeds). */
		memset(&g_io, 0, sizeof g_io);
		g_fail_sample_read_once = true;
		g_counting = true;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		g_counting = false;
		assert(!g_fail_sample_read_once);
		assert(g_io.legacy_bytes_read > expected_fast_bytes);
		bbp_session_end();

		/* 4. Large cheat list (>256 KiB .cht) mutated OUTSIDE sample blocks with EQUAL size & stamp -> FULL HASH -> question! */
		bigcht[10000] = 'Z';
		write_bytes(BBP_CHEATS_DIR "/Fast.cht", bigcht, 300000);
		assert(!utimensat(AT_FDCWD, BBP_CHEATS_DIR "/Fast.cht", base_ts, 0));
		answer = BBM_CHOICE_HOLD;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_BLOCKED);
		answer = BBM_CHOICE_USE_OLDER;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		assert_file_matches(dst_cht, bigcht, 300000);
		bbp_session_end();

		/* 5. State at EXACTLY 256 KiB (262,144 B) mutated OUTSIDE sample blocks with EQUAL size & stamp -> FULL HASH -> question! */
		exact256[10000] ^= 0x3C;
		write_bytes(BBP_STATES_DIR "/Fast.st0", exact256, 262144);
		assert(!utimensat(AT_FDCWD, BBP_STATES_DIR "/Fast.st0", base_ts, 0));
		answer = BBM_CHOICE_HOLD;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_BLOCKED);
		answer = BBM_CHOICE_USE_OLDER;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		assert_file_matches(dst_st0, exact256, 262144);
		bbp_session_end();

		/* 6. State at 256 KiB + 1 (262,145 B) mutated INSIDE block 0 with EQUAL size & stamp -> caught by sample -> question! */
		over256[128] ^= 0x77;
		write_bytes(BBP_STATES_DIR "/Fast.st1", over256, 262145);
		assert(!utimensat(AT_FDCWD, BBP_STATES_DIR "/Fast.st1", base_ts, 0));
		answer = BBM_CHOICE_HOLD;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_BLOCKED);
		answer = BBM_CHOICE_USE_OLDER;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		assert_file_matches(dst_st1, over256, 262145);
		bbp_session_end();

		/* 7. Small card mutated with EQUAL size & stamp -> fast path OFF -> question + exact import! */
		write_bytes(BBP_SAVES_DIR "/Fast.srm", card2, 131072);
		assert(!utimensat(AT_FDCWD, BBP_SAVES_DIR "/Fast.srm", base_ts, 0));
		answer = BBM_CHOICE_HOLD;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_BLOCKED);
		answer = BBM_CHOICE_USE_OLDER;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		assert_file_matches(dst_srm, card2, 131072);
		bbp_session_end();

		/* 8. Large state mutated in LAST 4 KiB (trailer block 15) with EQUAL size & stamp -> caught by sample! */
		memcpy(state2, state, 300000);
		state2[299990] ^= 0xAA;
		write_bytes(BBP_STATES_DIR "/Fast.sta", state2, 300000);
		assert(!utimensat(AT_FDCWD, BBP_STATES_DIR "/Fast.sta", base_ts, 0));
		answer = BBM_CHOICE_HOLD;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_BLOCKED);
		answer = BBM_CHOICE_USE_OLDER;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		assert_file_matches(dst_sta, state2, 300000);
		bbp_session_end();

		/* 9a. Size change on large state -> full hash + question. */
		unsigned char *bigger = malloc(300016);
		assert(bigger);
		memcpy(bigger, state2, 300000);
		memset(bigger + 300000, 0x77, 16);
		write_bytes(BBP_STATES_DIR "/Fast.sta", bigger, 300016);
		assert(!utimensat(AT_FDCWD, BBP_STATES_DIR "/Fast.sta", base_ts, 0));
		answer = BBM_CHOICE_HOLD;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_BLOCKED);
		write_bytes(BBP_STATES_DIR "/Fast.sta", state2, 300000);
		assert(!utimensat(AT_FDCWD, BBP_STATES_DIR "/Fast.sta", base_ts, 0));
		free(bigger);
		bbp_session_end();

		/* 9b. Future stamp and zero stamp -> full hash (no fast skip). */
		struct timespec fut_ts[2] = {{.tv_sec = 2000000000}, {.tv_sec = 2000000000}};
		assert(!utimensat(AT_FDCWD, BBP_STATES_DIR "/Fast.sta", fut_ts, 0));
		memset(&g_io, 0, sizeof g_io);
		g_counting = true;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		g_counting = false;
		assert(g_io.legacy_bytes_read > expected_fast_bytes);
		bbp_session_end();
		struct timespec zero_ts[2] = {{.tv_sec = 0, .tv_nsec = 0}, {.tv_sec = 0, .tv_nsec = 0}};
		assert(!utimensat(AT_FDCWD, BBP_STATES_DIR "/Fast.sta", zero_ts, 0));
		memset(&g_io, 0, sizeof g_io);
		g_counting = true;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		g_counting = false;
		assert(g_io.legacy_bytes_read > expected_fast_bytes);
		bbp_session_end();
		assert(!utimensat(AT_FDCWD, BBP_STATES_DIR "/Fast.sta", base_ts, 0));
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		bbp_session_end();

		/* 9c. Anti-TOCTOU cache publication: stamp changes between pre-hash and post-hash stat -> refuses to write cache! */
		assert(!unlink(cache_path));
		snprintf(g_bump_stamp_path, sizeof g_bump_stamp_path, "%s", BBP_STATES_DIR "/Fast.sta");
		g_bump_stamp_skip = 1;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		assert(!g_bump_stamp_path[0]);
		assert(!path_exists(cache_path));
		bbp_session_end();
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		assert(path_exists(cache_path));
		bbp_session_end();

		/* 9d. Foreign game's .bb-resync.id copied into Fast -> rejected, full hash, rewritten cleanly. */
		write_valid_card(BBP_SAVES_DIR "/OtherG.srm", 91);
		ps1_launch_folder lfo = {0};
		assert(ps1_launch_folder_for_save("sdmc:/roms/OtherG.cue", "OtherG", &lfo) == BBP_ROUTE_NEW);
		bbp_session_end();
		char other_cache[600];
		snprintf(other_cache, sizeof other_cache, "%s/.bb-resync.id", lfo.folder);
		copy_file_raw(other_cache, cache_path);
		memset(&g_io, 0, sizeof g_io);
		g_counting = true;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		g_counting = false;
		assert(g_io.legacy_bytes_read > expected_fast_bytes);
		bbp_session_end();

		/* 9e. Cut .bb-resync.id (.tmp + truncated) -> full hash + clean rewrite -> next launch fast! */
		char tmp_cache[640];
		snprintf(tmp_cache, sizeof tmp_cache, "%s.tmp", cache_path);
		write_bytes(tmp_cache, "BBRSYNC3\nO partial", 18);
		write_bytes(cache_path, "BBRSYNC3\n", 9);
		memset(&g_io, 0, sizeof g_io);
		g_counting = true;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		g_counting = false;
		assert(g_io.legacy_bytes_read > expected_fast_bytes);
		bbp_session_end();
		memset(&g_io, 0, sizeof g_io);
		g_counting = true;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		g_counting = false;
		assert(g_io.legacy_bytes_read == expected_fast_bytes);
		bbp_session_end();

		/* 9f. KEEP_CURRENT with kept_only + stale digest mismatch -> fast on matching, full hash on stale cache. */
		char saved_cache[600];
		snprintf(saved_cache, sizeof saved_cache, "%s/saved-cache.bak", lf.folder);
		copy_file_raw(cache_path, saved_cache);
		struct timespec later_ts[2] = {{.tv_sec = 1700005000}, {.tv_sec = 1700005000}};
		write_bytes(BBP_SAVES_DIR "/Fast.srm", card, 131072);
		assert(!utimensat(AT_FDCWD, BBP_SAVES_DIR "/Fast.srm", later_ts, 0));
		answer = BBM_CHOICE_KEEP_CURRENT;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		assert_file_matches(dst_srm, card2, 131072);
		bbp_session_end();
		memset(&g_io, 0, sizeof g_io);
		g_counting = true;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		g_counting = false;
		assert(g_io.legacy_bytes_read == expected_fast_bytes);
		bbp_session_end();
		copy_file_raw(saved_cache, cache_path);
		unlink(saved_cache);
		memset(&g_io, 0, sizeof g_io);
		g_counting = true;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		g_counting = false;
		assert(g_io.legacy_bytes_read > expected_fast_bytes);
		bbp_session_end();

		/* 9g. Added file + renamed file + removed file. */
		write_bytes(BBP_STATES_DIR "/Fast.st2", state, 65536);
		answer = BBM_CHOICE_HOLD;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_BLOCKED);
		unlink(BBP_STATES_DIR "/Fast.st2");
		bbp_session_end();
		assert(!rename(BBP_STATES_DIR "/Fast.st1", BBP_STATES_DIR "/Fast.st3"));
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_BLOCKED);
		assert(!rename(BBP_STATES_DIR "/Fast.st3", BBP_STATES_DIR "/Fast.st1"));
		bbp_session_end();
		assert(!unlink(BBP_STATES_DIR "/Fast.st1"));
		memset(&g_io, 0, sizeof g_io);
		g_counting = true;
		assert(ps1_launch_folder_for_save("sdmc:/roms/Fast.cue", "Fast", &lf2) == BBP_ROUTE_NEW);
		g_counting = false;
		assert(g_io.legacy_bytes_read > expected_fast_bytes - 65536u);
		bbp_session_end();

		g_legacy_prefix[0] = 0;
		free(card); free(card2); free(state); free(state2); free(exact256); free(over256); free(bigcht);
		puts("ps1-audit: content-sampled >256 KiB PS1 state resync fast-path PASS (all cases)");
		_exit(0);
	}
	int st;
	assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

static void test_plan_owner_listing(void)
{
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		init_card("plan-owners");
		const char *disc = "sdmc:/roms/Ace Combat 3 - Electrosphere (USA) [Rev A].bin";
		const char *owner = BBP_SAVES_DIR "/Ace Combat 3 - Electrosphere (USA) [Rev A].id";
		const char *backup = BBP_SAVES_DIR "/Ace Combat 3 - Electrosphere (USA) [Rev A].id.bak";
		const char record[] = "# BreadBox: the game these saves belong to\nversion=1\nsize=4\n"
			"first=SLUS00972\nserial=SLUS00972\ndisc=/roms/ace combat 3 - electrosphere (usa) [rev a].bin\n";
		write_bytes(disc, "disc", 4);
		write_valid_card(BBP_SAVES_DIR "/Ace Combat 3 - Electrosphere (USA) [Rev A].srm", 2);
		bb_move_plan plan;
		ps1_plan_scope(true);
		g_counting = true;
		assert(ps1_plan_path(disc, &plan) && plan.files == 1);
		g_counting = false;
		assert(!g_io.fopen_fail && !g_io.stat_fail);
		ps1_plan_scope(false);

		assert(!mkdir(owner, 0700));
		ps1_plan_scope(true);
		assert(!ps1_plan_path(disc, &plan));   /* an owner-shaped directory is a card error */
		ps1_plan_scope(false);
		assert(!rmdir(owner));

		settings_pending = true;
		ps1_plan_scope(true);
		write_bytes(owner, "cut", 3);
		settings_pending = false;   /* clear at lookup, but the listing was taken during a write */
		assert(!ps1_plan_path(disc, &plan));
		ps1_plan_scope(false);
		assert(!unlink(owner));

		ps1_plan_scope(true);
		write_bytes(owner, "cut", 3);
		menu_generation++;   /* menu changed the listing after the scope opened */
		assert(!ps1_plan_path(disc, &plan));
		ps1_plan_scope(false);
		ps1_plan_scope(true);
		assert(!ps1_plan_path(disc, &plan));   /* listed corrupt primary */
		ps1_plan_scope(false);
		assert(!unlink(owner));
		write_bytes(backup, record, sizeof record - 1);
		ps1_plan_scope(true);
		assert(ps1_plan_path(disc, &plan) && plan.files == 1);
		ps1_plan_scope(false);
		assert(!access(owner, F_OK) && access(backup, F_OK));
		_exit(0);
	}
	int status;
	assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && !WEXITSTATUS(status));
}

int main(void)
{
	assert(!setvbuf(stdout, NULL, _IOLBF, 0));
	test_plan_owner_listing();
	run_scaling_case("scale-100g-38f-id", 100, 3, true, true);
	run_scaling_case("scale-100g-38f-noid", 100, 3, true, false);
	run_scaling_case("scale-380g-4f", 380, 1, false, true);
	test_audit_findings();
	test_shared_cards_multi_game_and_disc();
	test_launch_routing_overhead();
	test_casefold_markers_and_ring();
	test_resync_fast_outside_sample_documented_miss();
	test_resync_fast_path();
	return 0;
}
