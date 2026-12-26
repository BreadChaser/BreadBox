/* Host proof for the PlayStation launch steps that stand in for release calls
 * inside the pinned run_game (ps1_launch_route.c):
 * - a game with 0.9.5 progress moves at the confirm step, and its settings
 *   reopen from the folder
 * - a moved game reads its settings from the folder before the disc loads
 * - a folder that cannot be checked before load, or settled after, refuses the
 *   start like an unreadable owner record: settings under a name no file can
 *   have, no card question, the refusal shown, nothing written
 * - the end of the launch drops the route and the settings binding
 * - a 0.9.5 memory card that was already damaged moves byte for byte and the
 *   game still starts (the card question handles it, as in 0.9.5) */
#define _GNU_SOURCE
#include "../common/sd_mkdir.h"
#include "ps1_launch_route.h"
#include "ps1_move.h"
#include "ps1_progress_paths.h"
#include "app_paths.h"
#include "bb_move.h"
#include "bb_progress_owner.h"
#include "history.h"
#include "postcard_files.h"
#include "ps1_real_saveid.h"
#include "question_text.h"
#include "safefile.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

void log_printf(const char *format, ...) { (void)format; }


/* The release calls the launch steps wrap, recorded. */
bool saveid_provisional, saveid_unrecorded, saveid_unreadable;
static char begun_settings[PATH_LEN + 16], refused_name[PATH_LEN];
static unsigned settings_opened, confirms, card_questions, refusals_shown, ended;
static bool confirm_renames;

void saveid_begin(const char *path, const char *base, char *name, size_t len)
{
	saveid_provisional = saveid_unreadable = false;
	/* the folder browser (no base): the name the real 0.9.5 lookup gives (saveid.c, ps1_saveid_side.c) */
	if (base) snprintf(name, len, "%s", base);
	else assert(real_begin_name(path, NULL, name, len));
}
bool saveid_confirm(const char *serial, char *name, size_t len, bool *created)
{
	(void)serial;
	confirms++;
	*created = false;
	if (confirm_renames) {
		char base[PATH_LEN];
		snprintf(base, sizeof base, "%s", name);
		snprintf(name, len, "%s (2)", base);
	}
	return confirm_renames;
}
void saveid_refuse(char *name, size_t len)
{
	saveid_unreadable = true;
	char base[PATH_LEN];
	snprintf(base, sizeof base, "%s", name);
	snprintf(name, len, "%s [?]", base);
	snprintf(refused_name, sizeof refused_name, "%s", name);
}
void config_game_begin(const char *game)
{
	settings_opened++;
	snprintf(begun_settings, sizeof begun_settings, "%s", game);
}
bool cards_question(void) { card_questions++; return true; }
static char shown_title[80];
static char shown_body[384];
void ui_confirm_ok(const char *title, const char *message, bool show_game)
{
	(void)show_game;
	snprintf(shown_title, sizeof shown_title, "%s", title);
	snprintf(shown_body, sizeof shown_body, "%s", message);
	refusals_shown++;
}
void dev_game_ended(bool ok) { (void)ok; ended++; }

/* Power cuts: the n-th write, rename, folder or link call ends the process, as a cut would. */
static unsigned ops, cut_at;
static void tick(const char *op, const char *what)
{
#ifdef CUT_DEBUG
	if (cut_at && getenv("CUT_TRACE")) fprintf(stderr, "op %u %s %s\n", ops + 1, op, what ? what : "");
#else
	(void)op; (void)what;
#endif
	if (cut_at && ++ops >= cut_at)
		_exit(42);
}
size_t __real_fwrite(const void *, size_t, size_t, FILE *);
ssize_t __real_write(int, const void *, size_t);
int __real_rename(const char *, const char *);
int __real_renameat2(int, const char *, int, const char *, unsigned);
int __real_link(const char *, const char *);
FILE *__real_fopen(const char *, const char *);
static const char *counted_disc;   /* opens of this file are counted (one launch reads a disc's head once) */
static unsigned disc_opens;
FILE *__wrap_fopen(const char *path, const char *mode)
{
	if (counted_disc && !strcmp(path, counted_disc)) disc_opens++;
	return __real_fopen(path, mode);
}
size_t __wrap_fwrite(const void *p, size_t s, size_t n, FILE *f) { tick("fwrite", NULL); return __real_fwrite(p, s, n, f); }
ssize_t __wrap_write(int fd, const void *p, size_t n) { tick("write", NULL); return __real_write(fd, p, n); }
static int toss_cut_mode;
int __wrap_rename(const char *a, const char *b)
{
	bool commit = toss_cut_mode && strstr(b, ".toss-journal/committed") != NULL;
	if (commit && toss_cut_mode == 1) _exit(42);
	tick("rename", b);
	int r = __real_rename(a, b);
	if (commit && toss_cut_mode == 2) _exit(42);
	return r;
}
int __wrap_renameat2(int fa, const char *a, int fb, const char *b, unsigned flags) { tick("renameat2", b); return __real_renameat2(fa, a, fb, b, flags); }
int __wrap_mkdir(const char *path, mode_t m) { tick("mkdir", path); return test_sd_mkdir(path, m); }
int __wrap_link(const char *a, const char *b) { tick("link", b); return __real_link(a, b); }

static void write_bytes(const char *path, const void *data, size_t size)
{
	char dir[PATH_LEN];
	snprintf(dir, sizeof dir, "%s", path);
	for (char *p = strchr(dir + 1, '/'); p; p = strchr(p + 1, '/')) {
		*p = 0;
		__real_mkdir(dir, 0777);
		*p = '/';
	}
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(data, 1, size, f) == size && !fclose(f));
}

static void fill_card(unsigned char *card, unsigned char seed)
{
	memset(card, 0, 131072);
	card[0] = 'M';
	card[1] = 'C';
	for (int i = 2; i < 127; i++) card[i] = seed;
	for (int f = 0; f < 16; f++) {
		unsigned char x = 0;
		for (int i = 0; i < 127; i++) x ^= card[f * 128 + i];
		card[f * 128 + 127] = x;
	}
}

static void reset_counts(void)
{
	settings_opened = confirms = card_questions = refusals_shown = ended = 0;
	begun_settings[0] = refused_name[0] = 0;
	confirm_renames = false;
}

/* run_game's order: begin, settings, (load), confirm, settings again when it
 * returns true or the name is provisional, (card start), card question, end. */
static bool launch(const char *disc, const char *save, char *name, size_t cap, bool *asked_card)
{
	bool created;
	ps1_launch_saveid_begin(disc, save, name, cap);
	ps1_launch_settings(name);
	if (ps1_launch_saveid_confirm("SLUS00999", name, cap, &created) || saveid_provisional)
		ps1_launch_settings(name);
	*asked_card = ps1_launch_cards_question();
	return !saveid_unreadable;
}

static bool file_is(const char *path, const void *want, size_t size)
{
	FILE *f = fopen(path, "rb");
	unsigned char *got = malloc(size + 1);
	size_t n = f && got ? fread(got, 1, size + 1, f) : 0;
	if (f) fclose(f);
	bool same = n == size && !memcmp(got, want, size);
	free(got);
	return same;
}

/* A power cut at any step of a launch's first move. After the restart the game
 * starts (its interrupted move or receipt work is finished before the read-only look), from the shelf and again
 * from a Home Menu shortcut (the same run adapter), with every 0.9.5 file in its folder. */
/* A playlist game whose two discs live in two folders, named without "(Disc N)": the library's row is
 * the playlist, the 0.9.5 save name its cover key. */
#define DISC1 "sdmc:/roms/a/Cut One.bin"
#define DISC2 "sdmc:/roms/b/Cut Two.bin"
#define PLAYLIST "sdmc:/roms/pl/Cut.m3u"
static void test_launch_move_cuts(void)
{
	const char *row[] = {PLAYLIST};
	fake_library_add("Cut", row, 1);
	static const struct { const char *old, *rel; size_t size; } files[] = {
		{BBP_SAVES_DIR "/Cut.srm", "Slot 1/Memory card 1.mcr", 131072},
		{BBP_STATES_DIR "/Cut" BBP_LOOSE_AUTO_EXT, "Slot 1/Continue.state", 70000},
		{BBP_STATES_DIR "/Cut" BBP_LOOSE_AUTO_EXT ".thm", "Slot 1/Continue.state.thm", 4096},
		{BBP_STATES_DIR "/Cut.st0", "Slot 1/Postcard 1.state", 70001},
		{BBP_GAMES_DIR "/Cut.ini", "Settings.ini", 9},
		{BBP_CHEATS_DIR "/Cut.cht", "Cheats.cht", 41},
	};
	enum { NFILES = sizeof files / sizeof *files };
	unsigned char *data[NFILES];
	for (unsigned i = 0; i < NFILES; i++) {
		data[i] = malloc(files[i].size);
		assert(data[i]);
		for (size_t b = 0; b < files[i].size; b++) data[i][b] = (unsigned char)(i * 29 + b * 3);
	}
	fill_card(data[0], 11);
	memcpy(data[4], "smooth=1\n", 9);
	memcpy(data[5], "cheat0_desc = \"Cut\"\ncheat0_code = \"8001\"\n", 41);
	unsigned cuts = 0;
	for (unsigned at = 1;; at++) {
		char dir[32];
		snprintf(dir, sizeof dir, "cut-%u", at);
		assert(!mkdir(dir, 0777));
		pid_t pid = fork();
		assert(pid >= 0);
		if (!pid) {   /* the launch that the cut stops */
			assert(!chdir(dir));
			write_bytes(DISC1, "cut audit disc 1", 16);
			write_bytes(DISC2, "cut audit disc 2", 16);
			write_bytes(PLAYLIST, "/roms/a/Cut One.bin\n/roms/b/Cut Two.bin\n", 40);
			for (unsigned i = 0; i < NFILES; i++) write_bytes(files[i].old, data[i], files[i].size);
			assert(bbg_boot(BB_PROGRESS_ROOT));   /* a card of its own, booted as the app does */
			char name[PATH_LEN];
			bool asked;
			ops = 0;
			cut_at = at;
			launch(PLAYLIST, "Cut", name, sizeof name, &asked);   /* the Collection's row */
			_exit(0);
		}
		int st;
		assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st));
		int code = WEXITSTATUS(st);
		assert(code == 0 || code == 42);
		pid = fork();
		assert(pid >= 0);
		if (!pid) {   /* the restart */
			assert(!chdir(dir) && bbg_boot(BB_PROGRESS_ROOT));
			char first[PATH_LEN] = "";
			for (unsigned via = 0; via < 2; via++) {   /* the playlist's second disc from the folder browser, then the shelf */
				char name[PATH_LEN], folder[PATH_LEN];
				bool asked;
				reset_counts();
				bool started = launch(via ? PLAYLIST : DISC2, via ? "Cut" : NULL, name, sizeof name, &asked);
				assert(!strcmp(name, "Cut"));   /* the browser's start resolved the playlist's save name */
				if (!started || !asked || refusals_shown || !ps1_progress_active_dir()) {
					fprintf(stderr, "cut at step %u (%d), start %u: started=%d asked=%d refused=%u folder=%s\n", at, code,
						via, started, asked, refusals_shown, ps1_progress_active_dir() ? ps1_progress_active_dir() : "-");
					assert(!"the game did not start after the cut");
				}
				snprintf(folder, sizeof folder, "%s", ps1_progress_active_dir());
				assert(!via || !strcmp(first, folder));   /* one game, one folder, from either disc */
				snprintf(first, sizeof first, "%s", folder);
				for (unsigned i = 0; i < NFILES; i++) {
					char moved[PATH_LEN + 64];
					snprintf(moved, sizeof moved, "%s/%s", folder, files[i].rel);
					assert(file_is(moved, data[i], files[i].size));
					assert(file_is(files[i].old, data[i], files[i].size));
				}
				ps1_launch_ended(true);
				bbp_session_end();
			}
			/* one live game folder, no transaction left: Disc 2's start finished Disc 1's journal */
			DIR *d = opendir(BB_PROGRESS_ROOT "/PlayStation");
			unsigned folders = 0;
			for (struct dirent *e; d && (e = readdir(d));)
				if (e->d_name[0] != '.') folders++;
				else assert(strncmp(e->d_name, ".gen-", 5));
			assert(d && !closedir(d) && folders == 1);
			_exit(0);
		}
		assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
		if (!code)
			break;
		cuts++;
	}
	for (unsigned i = 0; i < NFILES; i++) free(data[i]);
	fake_library_clear();
	printf("ps1-launch-route: a power cut at each of %u steps of a playlist game's first move: the restart from its "
		"second disc in another folder, started from the browser, finishes it (one folder, no journal left), and the "
		"shelf finds the same folder\n", cuts);
}

static bbm_legacy_choice answer_with;
static unsigned asked_older;
static bbm_legacy_choice answer(const bbm_legacy_choice_info *info, void *ctx)
{
	(void)info; (void)ctx;
	asked_older++;
	return answer_with;
}

/* "Use the older copy" brings back the 0.9.5 settings (BIOS, card modes) after
 * the core took the newer ones: that start ends with a plain message, the next one plays with the restored settings.
 * "Keep this copy" changes nothing and plays on. */
static void test_older_copy_settings(void)
{
	const char *disc = "sdmc:/roms/Older.bin";
	unsigned char card[131072];
	fill_card(card, 21);
	write_bytes(disc, "older audit disc", 16);
	write_bytes(BBP_SAVES_DIR "/Older.srm", card, sizeof card);
	write_bytes(BBP_GAMES_DIR "/Older.ini", "bios=scph1001\n", 14);
	char name[PATH_LEN], folder[PATH_LEN], settings[PATH_LEN + 16];
	bool asked;
	reset_counts();
	assert(launch(disc, "Older", name, sizeof name, &asked) && !refusals_shown);
	snprintf(folder, sizeof folder, "%s", ps1_progress_active_dir());
	snprintf(settings, sizeof settings, "%s/Settings.ini", folder);
	ps1_launch_ended(true);
	bbp_session_end();

	/* a downgrade played it and chose another BIOS */
	write_bytes(BBP_GAMES_DIR "/Older.ini", "bios=scph5501\n", 14);
	bbm_set_legacy_choice_handler(answer, NULL);
	answer_with = BBM_CHOICE_USE_OLDER;
	asked_older = 0;
	reset_counts();
	assert(!launch(disc, "Older", name, sizeof name, &asked));
	assert(asked_older == 1 && refusals_shown == 1 && !strcmp(shown_title, "Start the game again") && !card_questions);
	assert(file_is(settings, "bios=scph5501\n", 14));
	ps1_launch_ended(false);
	bbp_session_end();
	reset_counts();
	assert(launch(disc, "Older", name, sizeof name, &asked) && !refusals_shown && asked_older == 1);
	assert(ps1_progress_active_dir() && !strcmp(ps1_progress_active_dir(), folder));
	ps1_launch_ended(true);
	bbp_session_end();

	/* "Keep this copy": the settings the core took stay; the start goes on */
	write_bytes(BBP_GAMES_DIR "/Older.ini", "bios=scph7001\n", 14);
	answer_with = BBM_CHOICE_KEEP_CURRENT;
	reset_counts();
	assert(launch(disc, "Older", name, sizeof name, &asked) && !refusals_shown && asked_older == 2);
	assert(file_is(settings, "bios=scph5501\n", 14));
	ps1_launch_ended(true);
	bbp_session_end();
	bbm_set_legacy_choice_handler(NULL, NULL);
	puts("ps1-launch-route: the older copy's other settings end that start with a plain message; the next start plays "
		"them; keeping the copy plays on");
}

/* Back at the player's own "two copies" question is Back: the start ends with no failure card, and
 * the next start asks again. */
static unsigned back_asks;
static bbm_legacy_choice press_back(const bbm_legacy_choice_info *info, void *ctx)
{
	(void)info; (void)ctx;
	back_asks++;
	return BBM_CHOICE_HOLD;
}

static void test_back_at_question(void)
{
	const char *disc = "sdmc:/roms/Backed.bin";
	unsigned char card[131072];
	fill_card(card, 31);
	write_bytes(disc, "backed audit disc", 17);
	write_bytes(BBP_SAVES_DIR "/Backed.srm", card, sizeof card);
	char name[PATH_LEN];
	bool asked;
	reset_counts();
	assert(launch(disc, "Backed", name, sizeof name, &asked) && !refusals_shown);
	ps1_launch_ended(true);
	bbp_session_end();
	fill_card(card, 32);
	write_bytes(BBP_SAVES_DIR "/Backed.srm", card, sizeof card);   /* a downgrade played it */
	static const bbm_cards cards = {.ask = press_back};
	bbm_set_cards(&cards);
	for (unsigned round = 1; round <= 2; round++) {
		reset_counts();
		assert(!launch(disc, "Backed", name, sizeof name, &asked));
		assert(back_asks == round && !refusals_shown && !card_questions);
		ps1_launch_ended(false);
		bbp_session_end();
	}
	bbm_set_cards(NULL);
	puts("ps1-launch-route: Back at the two-copies question ends the start with no failure card; the next start asks again");
}

static void plant_ps1_toss_cut(const char *slot_path, const char *group, const char *payload, size_t len, int where)
{
	write_bytes(slot_path, payload, len);
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		safe_format_t fmt = {.size = len};
		toss_cut_mode = where;
		(void)postcard_archive(slot_path, &fmt, group, ".state", HIST_DELETE, NULL, true);
		_exit(1);
	}
	int status = 0;
	assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 42);
}

static bool file_bytes_eq(const char *path, const char *want, size_t n)
{
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	char buf[128];
	assert(n <= sizeof buf);
	size_t got = fread(buf, 1, sizeof buf, f);
	fclose(f);
	return got == n && !memcmp(buf, want, n);
}

/* PlayStation start path (ps1_settled_route_for_save -> bbp_settle_owner -> ps1_launch_progress_for_save)
 * and Home Continue background recovery (bbp_continue_toss_recover -> ps1_route_for_save) on real Toss cuts. */
static void test_ps1_toss_start(void)
{
	const char *disc = "sdmc:/roms/Crash Team Racing (USA).chd";
	const char *save = "Crash Team Racing (USA)";
	char name[PATH_LEN], folder[PATH_LEN], probe[PATH_LEN], slot[PATH_LEN + 48], jdir[PATH_LEN + 64];
	unsigned char *card = calloc(1, 131072);
	assert(card);
	card[0] = 'M'; card[1] = 'C';
	write_bytes(disc, "ctr toss disc", 13);
	write_bytes(BBP_SAVES_DIR "/Crash Team Racing (USA).srm", card, 131072);
	bool asked = false;
	reset_counts();
	confirm_renames = false;
	assert(launch(disc, save, name, sizeof name, &asked));
	assert(ps1_progress_active_dir());
	snprintf(folder, sizeof folder, "%s", ps1_progress_active_dir());
	ps1_launch_ended(true);
	bbp_session_end();

	/* 1. Cut before commit: ps1_route_for_save fails closed; ps1_settled_route_for_save recovers and restores postcard. */
	static const char p1[] = "ctr-ps1-before-commit-state";
	snprintf(slot, sizeof slot, "%s/Slot 1/Postcard 2.state", folder);
	snprintf(jdir, sizeof jdir, "%s.toss-journal", slot);
	plant_ps1_toss_cut(slot, "ps1-ctr-toss", p1, sizeof p1 - 1, 1);
	assert(ps1_route_for_save(disc, save, probe, sizeof probe) == BBP_ROUTE_BLOCKED);
	assert(ps1_settled_route_for_save(disc, save, probe, sizeof probe) == BBP_ROUTE_NEW && !strcmp(probe, folder));
	assert(access(jdir, F_OK) != 0 && file_bytes_eq(slot, p1, sizeof p1 - 1) && !postcard_has_pending_toss(folder));
	assert(ps1_launch_progress_for_save(disc, save) == BBP_ROUTE_NEW);
	ps1_launch_ended(true);
	bbp_session_end();

	/* 2. Cut after commit: ps1_settled_route_for_save finishes delete with backup intact. */
	static const char p2[] = "ctr-ps1-after-commit-state";
	snprintf(slot, sizeof slot, "%s/Slot 1/Postcard 3.state", folder);
	snprintf(jdir, sizeof jdir, "%s.toss-journal", slot);
	plant_ps1_toss_cut(slot, "ps1-ctr-toss", p2, sizeof p2 - 1, 2);
	assert(ps1_route_for_save(disc, save, probe, sizeof probe) == BBP_ROUTE_BLOCKED);
	assert(ps1_settled_route_for_save(disc, save, probe, sizeof probe) == BBP_ROUTE_NEW && !strcmp(probe, folder));
	assert(access(jdir, F_OK) != 0 && access(slot, F_OK) != 0 && !postcard_has_pending_toss(folder));

	/* 3. Home Continue background recovery: ps1_route_for_save recovers ONLY when bbp_continue_toss_recover(true). */
	static const char p3[] = "ctr-ps1-home-continue-state";
	snprintf(slot, sizeof slot, "%s/Slot 1/Postcard 4.state", folder);
	snprintf(jdir, sizeof jdir, "%s.toss-journal", slot);
	plant_ps1_toss_cut(slot, "ps1-ctr-toss", p3, sizeof p3 - 1, 1);
	assert(ps1_route_for_save(disc, save, probe, sizeof probe) == BBP_ROUTE_BLOCKED);
	bbp_continue_toss_recover(true);
	assert(ps1_route_for_save(disc, save, probe, sizeof probe) == BBP_ROUTE_NEW && !strcmp(probe, folder));
	bbp_continue_toss_recover(false);
	assert(access(jdir, F_OK) != 0 && file_bytes_eq(slot, p3, sizeof p3 - 1) && !postcard_has_pending_toss(folder));
	free(card);
	puts("ps1-launch-route: PlayStation settled launch and Home Continue background recovery recover real Toss cuts PASS");
}

static void test_ownerless_launch(void)
{
	const char *save = "New Start", *disc = "sdmc:/roms/New Start.bin";
	ps1_identity_t identity;
	assert(ps1_identity_for_name(save, &identity));
	char folder[512], id[600], file[600], name[PATH_LEN];
	assert(bbp_game_folder_path(folder, sizeof folder, "PlayStation", "Renamed case", identity.tag));
	snprintf(file, sizeof file, "%s/Slot 1/Postcard 1.state", folder);
	snprintf(id, sizeof id, "%s/game.id", folder);
	write_bytes(disc, "disc", 4);
	write_bytes(file, "preserve this postcard", 22);

	bool asked;
	reset_counts();
	bbp_launch_begin(0);
	assert(!launch(disc, save, name, sizeof name, &asked));
	assert(!asked && !confirms && refusals_shown == 1 && !strcmp(shown_title, "Could not start the game"));
	assert(!strcmp(shown_body, Q_SAVE_OWNER_UNKNOWN) && file_is(file, "preserve this postcard", 22));
	assert(access(id, F_OK) != 0);
	ps1_launch_ended(false);
	bbp_launch_end();

	assert(!unlink(file));
	write_bytes(id, "", 0);
	reset_counts();
	bbp_launch_begin(0);
	assert(!launch(disc, save, name, sizeof name, &asked));
	assert(!asked && refusals_shown == 1 && !strcmp(shown_body, Q_SAVE_OWNER_UNKNOWN));
	assert(file_is(id, "", 0));
	ps1_launch_ended(false);
	bbp_launch_end();
	assert(!unlink(id));

	reset_counts();
	bbp_launch_begin(0);
	assert(launch(disc, save, name, sizeof name, &asked));
	assert(asked && confirms == 1 && !refusals_shown && ps1_progress_active_dir() &&
		!strcmp(ps1_progress_active_dir(), folder));
	assert(file_is(id, "ps1:New Start", 13));
	ps1_launch_ended(true);
	bbp_session_end();
	bbp_launch_end();

	write_bytes(id, "ps1:Somebody Else", 17);
	reset_counts();
	bbp_launch_begin(0);
	assert(launch(disc, save, name, sizeof name, &asked));
	assert(asked && confirms == 1 && !refusals_shown && ps1_progress_active_dir() &&
		strcmp(ps1_progress_active_dir(), folder));
	assert(file_is(id, "ps1:Somebody Else", 17));
	ps1_launch_ended(true);
	bbp_session_end();
	bbp_launch_end();
}

int main(void)
{
	const char *disc = "sdmc:/roms/Launch audit.bin";
	const char *save = "Launch audit";
	unsigned char *card = malloc(131072);
	assert(card);
	fill_card(card, 7);
	write_bytes(disc, "launch audit disc", 17);
	write_bytes(BBP_SAVES_DIR "/Launch audit.srm", card, 131072);
	write_bytes(BBP_GAMES_DIR "/Launch audit.ini", "smooth=1\n", 9);

	/* 1. 0.9.5 progress: the confirm step moves it; settings reopen from the folder. */
	char name[PATH_LEN], folder[PATH_LEN];
	bool asked;
	reset_counts();
	assert(launch(disc, save, name, sizeof name, &asked));
	assert(asked && card_questions == 1 && !refusals_shown && settings_opened == 2 && confirms == 1);
	assert(!strcmp(begun_settings, save));
	const char *live = ps1_progress_active_dir();
	assert(live && ps1_settings_folder(save) && !strcmp(ps1_settings_folder(save), live));
	snprintf(folder, sizeof folder, "%s", live);
	char routed[PATH_LEN];
	assert(ps1_format_progress(routed, sizeof routed, "%s/%s%s", BBP_SAVES_DIR, save, ".srm") > 0);
	assert(!strncmp(routed, folder, strlen(folder)) && strstr(routed, "/Slot 1/Memory card 1.mcr"));
	assert(ps1_format_settings(routed, sizeof routed, BBP_LOOSE_SETTINGS_FMT, save) > 0);
	assert(!strncmp(routed, folder, strlen(folder)) && strstr(routed, "/Settings.ini"));
	assert(ps1_format_settings(routed, sizeof routed, BBP_LOOSE_SETTINGS_FMT, "Another game") > 0);
	assert(!strcmp(routed, BBP_GAMES_DIR "/Another game.ini"));
	ps1_launch_ended(true);
	assert(ended == 1 && !ps1_progress_active_dir() && !ps1_settings_folder(save));
	assert(ps1_format_progress(routed, sizeof routed, "%s/%s%s", BBP_SAVES_DIR, save, ".srm") > 0);
	assert(!strcmp(routed, BBP_SAVES_DIR "/Launch audit.srm"));

	/* 2. Already moved: settings come from the folder before the disc loads; the mover opens no disc (the save name
	 * is the owner). */
	reset_counts();
	counted_disc = disc;
	disc_opens = 0;
	ps1_launch_saveid_begin(disc, save, name, sizeof name);
	ps1_launch_settings(name);
	assert(settings_opened == 1 && ps1_settings_folder(save) && !strcmp(ps1_settings_folder(save), folder));
	assert(!ps1_progress_active_dir());
	bool created;
	assert(ps1_launch_saveid_confirm("SLUS00999", name, sizeof name, &created));
	assert(ps1_progress_active_dir() && !strcmp(ps1_progress_active_dir(), folder) && !saveid_unreadable);
	assert(ps1_launch_cards_question() && card_questions == 1);
	ps1_launch_ended(true);
	assert(disc_opens == 0);
	counted_disc = NULL;

	/* 3. The disc turns out to save under another name after the preview took this folder (another game of the same
	 * file name and size): the confirmed name decides, its own folder plays
	 * and this game's folder is left as it was. */
	reset_counts();
	confirm_renames = true;
	assert(launch(disc, save, name, sizeof name, &asked));
	assert(asked && !refusals_shown && card_questions == 1 && confirms == 1 && !strcmp(name, "Launch audit (2)"));
	assert(ps1_progress_active_dir() && strcmp(ps1_progress_active_dir(), folder));
	assert(!strcmp(begun_settings, name));
	ps1_launch_ended(true);
	bbp_session_end();

	/* 4. A folder whose receipt cannot be read: refused before the card step;
	 * the 0.9.5 card and the folder keep their bytes. */
	char receipt[PATH_LEN + 16], moved_card[PATH_LEN + 32];
	snprintf(receipt, sizeof receipt, "%s/" BBM_RECEIPT, folder);
	snprintf(moved_card, sizeof moved_card, "%s/Slot 1/Memory card 1.mcr", folder);
	char bak[PATH_LEN + 24];
	snprintf(bak, sizeof bak, "%s.bak", receipt);
	(void)unlink(bak);
	write_bytes(receipt, "BBMOVE3\nO WRONG-TAG\n", 20);
	reset_counts();
	assert(!launch(disc, save, name, sizeof name, &asked));
	assert(!asked && refusals_shown == 1 && !card_questions);
	assert(strstr(name, " [?]") && !ps1_progress_active_dir() && !ps1_settings_folder(save));
	ps1_launch_ended(false);
	assert(ended == 1);
	FILE *f = fopen(moved_card, "rb");
	unsigned char *got = malloc(131072);
	assert(f && got && fread(got, 1, 131072, f) == 131072 && !fclose(f) && !memcmp(got, card, 131072));
	f = fopen(BBP_SAVES_DIR "/Launch audit.srm", "rb");
	assert(f && fread(got, 1, 131072, f) == 131072 && !fclose(f) && !memcmp(got, card, 131072));

	/* 5. A damaged 0.9.5 card (cut to 512 bytes) moves as it is; the start goes on to the card question. */
	const char *echo_disc = "sdmc:/roms/Echo.bin";
	write_bytes(echo_disc, "echo audit disc", 15);
	write_bytes(BBP_SAVES_DIR "/Echo.srm", card, 512);
	reset_counts();
	assert(launch(echo_disc, "Echo", name, sizeof name, &asked));
	assert(asked && card_questions == 1 && !refusals_shown && ps1_progress_active_dir());
	char echo_card[PATH_LEN + 32];
	snprintf(echo_card, sizeof echo_card, "%s/Slot 1/Memory card 1.mcr", ps1_progress_active_dir());
	f = fopen(echo_card, "rb");
	assert(f && fread(got, 1, 131072, f) == 512 && !fclose(f) && !memcmp(got, card, 512));
	f = fopen(BBP_SAVES_DIR "/Echo.srm", "rb");
	assert(f && fread(got, 1, 131072, f) == 512 && !fclose(f) && !memcmp(got, card, 512));
	ps1_launch_ended(true);
	free(got);
	free(card);
	test_launch_move_cuts();
	test_older_copy_settings();
	test_back_at_question();
	test_ps1_toss_start();
	test_ownerless_launch();
	puts("ps1-launch-route: move at confirm, folder settings before load, a renamed start plays its confirmed name's folder, an unreadable folder refuses the start, end drops the route, damaged 0.9.5 card moves as it is");
	return 0;
}
