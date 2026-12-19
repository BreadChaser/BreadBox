#define _XOPEN_SOURCE 700
/* Save Slots through the real launch route and the real slot engine:
 * - a power cut at every write of Create, Copy, Delete and Restore made from the Save Slots screen's route, then an
 *   ordinary launch: it recovers the journal under the same names (the folder's one slot descriptor) and plays; no
 *   backup lands under another system's name;
 *   distinctive data in every slot: the bound generation after recovery and both endpoints' files are checked;
 * - Rename, the last slot's Delete and an explicit request for a deleted slot;
 * - the Active slot (Slots.ini): changed only by the player's choice (BB_SLOT_SELECT), never by playing; a launch
 *   writes nothing, an implicit Slot 1 game never gets a file, and a card that refuses writes (or a Rename it left
 *   half-tidied) still launches an intact slot; a choice the card refuses leaves the Active slot as it was;
 * - Earlier saves at its limit with every slot in use has a way out (delete one for good); an unreadable archive is an
 *   error; cut tests check absence too (no half-made Copy destination, no archive left after a Restore). */
#include "../common/sd_mkdir.h"
#include "bb_paths.h"
#include "../../app/services/bb_gen_internal.h"
#include "bb_progress_owner.h"
#include "bb_move.h"
#include "bb_slot_store.h"
#include "bbfs.h"
#include "save_slots_overlay.h"
#include "ui_words.h"
#include "shelf_card_selection.h"
#include "bb_slot_ui_io.h"
#include "../../modules/resident/parts/18_slot_ui.h"
#include "../../modules/resident/parts/18_slot_ui_runtime.inc"
#include "../../app/services/bb_folders_shared.h"
#include <assert.h>
#include <sanitizer/asan_interface.h>
#include <stdarg.h>
#include <dirent.h>
#include <ftw.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <zlib.h>

void log_printf(const char *format, ...) { (void)format; }

static bool lose_candidate;
char *__real_strdup(const char *);
char *__wrap_strdup(const char *s) { return lose_candidate ? NULL : __real_strdup(s); }

static unsigned ops, fault_at, sd_requests, sd_writes;   /* every SD request the code makes; of them, writes */
static unsigned fill_at;   /* the card fills up (no data, no new folder) from this write on */
static bool armed, card_full, full_no_new_dirs;
static bool tick(void)
{
	sd_requests++, sd_writes++;
	if (fill_at && sd_writes >= fill_at) card_full = full_no_new_dirs = true;
	if (!armed || ++ops < fault_at) return false;
	_exit(42);   /* the power goes before this write happens */
}
/* the card is full: every write of data fails (renames, removals and folders still work) */
static bool full(void) { if (card_full) errno = ENOSPC; return card_full; }
size_t __real_fwrite(const void *, size_t, size_t, FILE *);
ssize_t __real_write(int, const void *, size_t);
int __real_rename(const char *, const char *);
int __real_renameat2(int, const char *, int, const char *, unsigned);
int __real_unlink(const char *);
int __real_rmdir(const char *);
size_t __wrap_fwrite(const void *p, size_t s, size_t n, FILE *f) { tick(); return full() ? 0 : __real_fwrite(p, s, n, f); }
ssize_t __wrap_write(int fd, const void *p, size_t n) { tick(); return full() ? -1 : __real_write(fd, p, n); }
int __wrap_rename(const char *a, const char *b) { tick(); return __real_rename(a, b); }
int __wrap_renameat2(int fa, const char *a, int fb, const char *b, unsigned flags) { tick(); return __real_renameat2(fa, a, fb, b, flags); }
int __wrap_mkdir(const char *path, mode_t m)
{
	tick();
	struct stat st;
	if (full_no_new_dirs && stat(path, &st) && errno == ENOENT) {   /* no room for a new folder */
		errno = ENOSPC;
		return -1;
	}
	return test_sd_mkdir(path, m);
}
int __wrap_unlink(const char *path) { tick(); return __real_unlink(path); }
int __wrap_rmdir(const char *path) { tick(); return __real_rmdir(path); }
/* reads: one request each (a listing is one request however long) */
DIR *__real_opendir(const char *);
int __real_stat(const char *, struct stat *);
FILE *__real_fopen(const char *, const char *);
int __real_open(const char *, int, ...);
DIR *__wrap_opendir(const char *p) { sd_requests++; return __real_opendir(p); }
int __wrap_stat(const char *p, struct stat *st) { sd_requests++; return __real_stat(p, st); }
FILE *__wrap_fopen(const char *p, const char *m) { sd_requests++; return __real_fopen(p, m); }
int __wrap_open(const char *p, int flags, ...)
{
	va_list ap;
	va_start(ap, flags);
	mode_t mode = (mode_t)va_arg(ap, int);
	va_end(ap);
	sd_requests++;
	return __real_open(p, flags, mode);
}
static uint64_t card_state(void);

#define KEY "BPEE"
#define TITLE "Slot Game"
#define TAG "BPEE-5107C075"
static unsigned char owner_bytes[32 + 4];
static bbp_cartridge_owner owner_check = {owner_bytes, 0};
static bbp_game old = {.system = "gba", .key = KEY};
static const bbm_game move = {.old = &old, .settings_in_config = true};
static const bbp_folder_owner spec = {.system_folder = "Game Boy Advance", .title = TITLE, .tag = TAG,
	.owner_record = owner_bytes, .owner_bytes = sizeof owner_bytes,
	.verify = bbp_verify_cartridge_owner, .context = &owner_check, .move = &move};

static bbp_legacy_result old_save(void *context) { (void)context; return BBP_LEGACY_PRESENT; }
static bbp_legacy_result no_old_files(void *context) { (void)context; return BBP_LEGACY_CLEAR; }

/* The app's table for the overlay (app/services/bb_slot_overlay.c), on the host. */
static bool blocked_manifest_read;
static bool blocked_archive_read;   /* one deleted slot's removal record cannot be read */
static bbfs_rc slurp(const bbg_dir *dir, const char *leaf, size_t cap, char **out, size_t *len)
{
	if (blocked_manifest_read && !strcmp(leaf, BBP_SLOT_MANIFEST_NAME)) return BBFS_ERR;
	if (blocked_archive_read && !strcmp(leaf, "Removed.id")) return BBFS_ERR;
	return bbg_dir_slurp(dir, leaf, cap, out, len);
}
static const bb_save_slots_imports table = {
	.lease_valid = bbg_lease_valid, .recover_game = bbg_recover, .receipt = bbp_slot_receipt_state,
	.dir_stat = bbg_dir_stat, .hash_mem = bbg_hash_mem, .stage = bbg_stage_file, .install = bbg_install_file, .recover_file = bbg_recover_file,
	.open_dir = bbg_open_dir, .slurp = slurp, .put = bbg_put, .hash = bbg_hash,
	.stat = bbfs_stat, .mkdir = bbfs_mkdir, .rename = bbfs_rename, .unlink = bbfs_unlink, .rmdir = bbfs_rmdir,
	.list = bbfs_list, .space = bbfs_free_bytes, .fence = bbg_fence, .free = free, .format = snprintf,
	.path = bbp_playthrough_path, .alloc = malloc, .open_read = bbfs_open_read, .read = bbfs_read, .close = bbfs_close};
static bbg_result engine(bb_slot_request *req, const bbg_game *owner, const bbp_game *game)
{
	req->owner = owner;
	req->game = game;
	const bb_overlay_imports imp = {BB_SAVE_SLOTS_ABI, sizeof table, &table};
	return (bbg_result)bb_save_slots_entry(&imp, req);
}

/* The owner route's slot engine outside launches, as bb_slot_overlay.c registers it. */
static unsigned overlay_calls;   /* every request into the slot engine (the overlay on the 3DS) */
static bbg_result launch_recover(const bbg_game *owner, const bbp_game *game)
{
	bb_slot_request req = {.action = BB_SLOT_RECOVER};
	overlay_calls++;
	return engine(&req, owner, game);
}
static const bbp_slot_ops real_ops = {.recover = launch_recover};

static void card_root(void)
{
	__real_mkdir("sdmc:", 0700); mkdir("sdmc:/3ds", 0700); mkdir(BBP_ROOT, 0700);
}

static bbp_route_result launch(char folder[512])
{
	bbp_route_result r = bbp_route_game_folder(folder, 512, &spec, no_old_files, NULL, true);
	bbp_session_end();
	return r;
}

/* bb_save_slots_prelaunch on the host: the one read-only look (BB_SLOT_PLAY) through the owner route, its answer to
 * the launch's request. */
static int earlier_saves(const char *path);
static int launch_answer;   /* the last launch's: 0, or why nothing started */
static bbg_result play_call(bb_slot_request *req)
{
	assert(req->action == BB_SLOT_PLAY);
	overlay_calls++;
	return engine(req, req->owner, req->game);
}
static int prelaunch_job(const bbg_game *owner, const bbp_game *game, void *context)
{
	unsigned slot = *(unsigned *)context;
	launch_answer = bb_slot_verify_play(owner, game, slot & BBP_LAUNCH_SHOWN ? 0 : slot & 0xFu, play_call);
	return 1;
}

/* A launch of `slot` (0: the Active slot; BBP_LAUNCH_SHOWN | n: Home's): the pre-launch, the route, then what its
 * session bound (number 0: nothing). Refused by the pre-launch: BBP_ROUTE_BLOCKED, launch_answer says why. */
static bbp_route_result launch_slot(char folder[512], unsigned slot, unsigned *number, uint32_t *generation)
{
	bbp_launch_begin(slot);
	launch_answer = 0;
	*number = 0, *generation = 0;
	bbp_visit_owner(earlier_saves, "game.gba", prelaunch_job, &slot, false);
	if (launch_answer) return BBP_ROUTE_BLOCKED;
	bbp_route_result r = bbp_route_game_folder(folder, 512, &spec, no_old_files, NULL, true);
	if (r != BBP_ROUTE_NEW || !bbp_bound_playthrough(folder, number, generation)) *number = 0, *generation = 0;
	return r;
}
static void ended(void)
{
	bbp_session_end();
	bbp_launch_end();
}

/* The Save Slots screen's route: the game's Earlier saves entry runs the job on its settled folder. */
static int earlier_saves(const char *path) { (void)path; return bbp_earlier_saves(&spec); }
typedef struct { bb_slot_request req; bbg_result r; } screen_job;
static int run_job(const bbg_game *owner, const bbp_game *game, void *context)
{
	screen_job *j = context;
	bb_slot_manifest m;
	bb_slot_request q = {.action = BB_SLOT_QUERY, .manifest_out = &m};
	if (engine(&q, owner, game) != BBG_OK) return -1;
	j->req.revision = m.revision;
	if (j->req.action == BB_SLOT_COPY || j->req.action == BB_SLOT_REMOVE || j->req.action == BB_SLOT_RENAME ||
	    j->req.action == BB_SLOT_SELECT)
		j->req.generation = m.slot[(j->req.action == BB_SLOT_COPY ? j->req.source : j->req.target) - 1].generation;
	j->r = engine(&j->req, owner, game);
	return 1;
}
static bbg_result screen(bb_slot_request req)
{
	screen_job j = {.req = req, .r = BBG_UNKNOWN};
	return bbp_visit_owner(earlier_saves, "game.gba", run_job, &j, false) > 0 ? j.r : BBG_BUSY;
}

static bool any_dir_named(const char *dir, const char *prefix)
{
	DIR *d = opendir(dir);
	if (!d) return false;
	bool found = false;
	for (struct dirent *e; !found && (e = readdir(d));)
		found = !strncmp(e->d_name, prefix, strlen(prefix));
	closedir(d);
	return found;
}

static bool exists(const char *path) { struct stat st; return !stat(path, &st); }

/* Distinctive player data in a slot (its folder: the same leaf for every slot). */
static void slot_file(const char *folder, unsigned number, char out[600])
{
	snprintf(out, 600, "%s/Slot %u/Player data.bin", folder, number);
}
static void put_data(const char *folder, unsigned number, const char *text)
{
	char path[600];
	slot_file(folder, number, path);
	FILE *f = fopen(path, "wb");
	assert(f && fputs(text, f) >= 0 && !fclose(f));
}
static bool has_data(const char *folder, unsigned number, const char *text)
{
	char path[600], got[64] = {0};
	slot_file(folder, number, path);
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	size_t n = fread(got, 1, sizeof got - 1, f);
	fclose(f);
	return n == strlen(text) && !memcmp(got, text, n);
}
/* A deleted slot's archive: Backups/Removed slots/<system folder>/<game folder>/<generation> */
static bool archived(const char *folder, uint32_t generation)
{
	char path[700];
	snprintf(path, sizeof path, BBP_PROGRESS_BACKUPS_DIR "/Removed slots/%s/%lu", folder + sizeof(BB_PROGRESS_ROOT),
		(unsigned long)generation);
	return exists(path);
}
#define DATA1 "slot one: 1,234 rupees"
#define DATA2 "slot two: badge eight"

static bb_slot_manifest query(void)
{
	bb_slot_manifest m;
	assert(screen((bb_slot_request){.action = BB_SLOT_QUERY, .manifest_out = &m}) == BBG_OK);
	return m;
}
#include "../save_import/launch.inc"

static const uint32_t *modal_keys;
static unsigned modal_key_index, modal_read_failures;
static bool fail_slot_query, first_visit, busy_visit;

static bool modal_loop(void) { return modal_keys && modal_keys[modal_key_index]; }
static void modal_poll(void) {}
static uint32_t modal_read_key(void) { return modal_keys[modal_key_index++]; }
static int modal_manage(void *arg)
{
	bb_slot_request *req = arg;
	if (req->action == BB_SLOT_QUERY && fail_slot_query) {
		fail_slot_query = false;
		return BBG_UNKNOWN;
	}
	return engine(req, req->owner, req->game);
}
static int modal_visit(int (*shell_op)(const char *), const char *path, bbp_owner_job job, void *ctx)
{
	return bbp_visit_owner(shell_op, path, job, ctx, false);
}
static int modal_visit_mode(int (*shell_op)(const char *), const char *path, bbp_owner_job job, void *ctx, unsigned mode)
{
	return bbp_visit_owner_ex(shell_op, path, job, ctx, false, mode);
}
static int modal_flat_move_answer;
static unsigned modal_flat_prompts;
static int modal_pick_move(const char *title, const char *msg, const char *const *rows, int n, int lit)
{
	if (!strcmp(title, UI_IMPORT_MOVE_TITLE)) {
		assert(strstr(msg, "0.9.5") && n == 2 && lit == 0);
		modal_flat_prompts++;
		return modal_flat_move_answer;
	}
	return import_pick_row(title, msg, rows, n, lit);
}
static void modal_alert(const char *title, const char *message, bool show_game)
{
	if (busy_visit) {
		assert(!strcmp(title, "Save slots") && strstr(message, "still being checked"));
		busy_visit = false;
		return;
	}
	if (first_visit) {
		assert(!strcmp(title, "Save imported") && strstr(message, "Slot 1"));
		first_visit = false;
		return;
	}
	assert(!strcmp(title, "Save slots") && strstr(message, "could not be read") && !show_game);
	modal_read_failures++;
}

static void card_visit_slots(shelf_card_selection *selection, const uint32_t *keys, bool fail_read,
                             bb_slot_ui_result expected)
{
	int row = R15_GC_ROW_SLOTS;
	u32 key = KEY_A, held = 0;
	assert(shelf_game_card_step(&row, &key, &held, true, R15_GC_ROWS_MAX) == 3 && !key);
	modal_keys = keys;
	modal_key_index = modal_read_failures = 0;
	fail_slot_query = fail_read;
	bb_slot_ui_result result = slot_ui_api.open_game(old.system, !strcmp(old.system, "nes") ? CART_NAME : "game.gba", KEY, TITLE,
	                                               (int)shelf_card_launch_slot(selection), false,
	                                               earlier_saves, NULL);
	assert(result == expected && !fail_slot_query && modal_read_failures == (unsigned)fail_read);
	assert(!modal_loop());
	shelf_card_slots_result(selection, result);
	key = KEY_DDOWN;   /* the card has four rows: Save slots, then the shortcut row, then back round to Continue */
	assert(shelf_game_card_step(&row, &key, &held, true, R15_GC_ROWS_MAX) == 1 && row == R15_GC_ROW_SHORTCUT);
	key = KEY_DDOWN;
	assert(shelf_game_card_step(&row, &key, &held, true, R15_GC_ROWS_MAX) == 1 && row == R15_GC_ROW_CONTINUE);
	key = KEY_A;
	assert(shelf_game_card_step(&row, &key, &held, true, R15_GC_ROWS_MAX) == 0 && (key & KEY_A));
}

/* Keep commits the named choice. B leaves a card-only pill transient. */
static void card_visit_import(void)
{
	static const bb_slot_ui_io io = {
		.snprintf = snprintf, .apt_main_loop = modal_loop, .input_poll = modal_poll, .input_keys_down = modal_read_key,
		.slots_manage = modal_manage, .visit_owner = modal_visit, .visit_owner_mode = modal_visit_mode,
		.alert = import_unexpected, .pick = modal_pick_move,
	};
	slot_ui_api.bind(&io);
	old.system = "nes";
	/* Never-played game with Setup unfinished (no setup receipt): Save Slots creates folder on demand,
	 * unplayed Slot 1 counts as Empty, import lands in Slot 1, and Continue launches it directly! */
	{
		assert(!mkdir("import-never-played", 0700) && !chdir("import-never-played"));
		bbg_test_reboot();
		card_root();
		import_seed();
		assert(!exists(BBP_SETUP_MOVE_RECEIPT) && !exists(BB_PROGRESS_ROOT "/Game Boy Advance"));
		import_number = 1;
		imported_alerts = 0;
		shelf_card_selection sel = {0};
		/* Y (Import) -> A (pick level.sav in Found saves -> confirm Import into Slot 1) -> B (close) */
		card_visit_slots(&sel, (const uint32_t[]){R15_KEY_Y, R15_KEY_A, R15_KEY_B, 0}, false, BB_SLOT_UI_UNCHANGED);
		assert(imported_alerts == 1);
		char folder[512], battery[600];
		unsigned n;
		uint32_t gen;
		assert(launch_slot(folder, 0, &n, &gen) == BBP_ROUTE_NEW && n == 1 && gen == 2);
		bbp_game bound = old;
		bound.progress_dir = folder;
		assert(bbp_path(battery, sizeof battery, BBP_BATTERY, &bound, 0, NULL) > 0 && strstr(battery, "/Slot 1/"));
		check_battery_bytes(battery);
		ended();
		assert(!chdir(".."));
		import_number = 2;
		puts("card_visit_import (never-played, Setup unfinished -> Slot 1 -> Continue): PASS");
	}
	/* 0.9.5 loose saves (BBP_EARLIER_FLAT): Save Slots prompts "Move this game's saves now?",
	 * moves verified copy under lock, opens Save Slots, and imports cleanly! */
	{
		assert(!mkdir("import-flat-move", 0700) && !chdir("import-flat-move"));
		bbg_test_reboot();
		card_root();
		import_seed();
		char flat_bat[512];
		(void)mkdir(BBP_SAVES_DIR, 0700);
		(void)mkdir(BBP_SAVES_DIR "/nes", 0700);
		assert(bbp_path(flat_bat, sizeof flat_bat, BBP_BATTERY, &old, 0, NULL) > 0);
		FILE *f = fopen(flat_bat, "wb");
		assert(f && fwrite(DATA1, 1, sizeof DATA1 - 1, f) == sizeof DATA1 - 1 && !fclose(f));
		modal_flat_prompts = 0;
		modal_flat_move_answer = 0;
		import_number = 2;
		play_answer = 0;
		play_questions = 0;
		shelf_card_selection sel = {0};
		card_visit_slots(&sel, (const uint32_t[]){R15_KEY_Y, R15_KEY_A, R15_KEY_B, 0}, false, BB_SLOT_UI_CHOSE_2);
		assert(modal_flat_prompts == 1 && play_questions == 1 && shelf_card_launch_slot(&sel) == 2);
		char folder[512];
		unsigned n;
		uint32_t gen;
		assert(launch_slot(folder, 0, &n, &gen) == BBP_ROUTE_NEW && n == 2);
		ended();
		char moved_bat[600], got[64] = {0};
		bbp_game moved_game = old;
		moved_game.progress_dir = folder;
		bbp_playthrough slot1 = {&moved_game, 1, 1};
		assert(bbp_playthrough_path(moved_bat, sizeof moved_bat, BBP_BATTERY, &slot1, 0, NULL) > 0);
		FILE *mf = fopen(moved_bat, "rb");
		assert(mf && fread(got, 1, sizeof got - 1, mf) == strlen(DATA1) && !memcmp(got, DATA1, strlen(DATA1)) && !fclose(mf));
		assert(!chdir(".."));
		puts("card_visit_import (0.9.5 loose saves -> on-demand move -> import): PASS");
	}
	for (play_answer = -1; play_answer <= 1; play_answer++) {
		bool use = play_answer == 0;
		play_questions = 0;
		const char *dir = use ? "import-play" : play_answer < 0 ? "import-back" : "import-keep";
		assert(!mkdir(dir, 0700) && !chdir(dir));
		bbg_test_reboot();
		card_root();
		char folder[512];
		assert(launch(folder) == BBP_ROUTE_NEW);
		put_data(folder, 1, DATA1);
		assert(screen((bb_slot_request){.action = BB_SLOT_SELECT, .target = 1}) == BBG_OK);
		import_seed();
		shelf_card_selection selection = {0};
		const uint32_t keys[] = {R15_KEY_Y, R15_KEY_A, R15_KEY_B, 0};
		card_visit_slots(&selection, keys, false, use ? BB_SLOT_UI_CHOSE_2 : play_answer == 1 ? BB_SLOT_UI_CHOSE_1 : BB_SLOT_UI_UNCHANGED);
		bb_slot_manifest m = query();
		assert(play_questions == 1 && m.slot[1].generation && m.active == (use ? 2u : 1u));
		assert(shelf_card_launch_slot(&selection) == (use ? 2u : play_answer == 1 ? 1u : 0u));
		unsigned n;
		uint32_t g;
		assert(launch_slot(folder, BBP_LAUNCH_CARD | shelf_card_launch_slot(&selection), &n, &g) == BBP_ROUTE_NEW);
		assert(n == m.active && g == m.slot[n - 1].generation);
		ended();
		assert(has_data(folder, 1, DATA1));
		check_import_launch(folder, &m);
		assert(!chdir(".."));
	}
	import_number = 3;
	for (int pill = 0; pill <= 1; pill++) for (play_answer = -1; play_answer <= 1; play_answer++) {
		char dir[64], folder[512];
		snprintf(dir, sizeof dir, "three-%d-%d", pill, play_answer);
		assert(!mkdir(dir, 0700) && !chdir(dir));
		bbg_test_reboot();
		card_root();
		assert(launch(folder) == BBP_ROUTE_NEW);
		assert(screen((bb_slot_request){.action = BB_SLOT_CREATE, .target = 2}) == BBG_OK);
		assert(screen((bb_slot_request){.action = BB_SLOT_SELECT, .target = 1}) == BBG_OK);
		put_data(folder, 1, DATA1);
		put_data(folder, 2, DATA2);
		import_seed();
		shelf_card_selection selection = {.displayed = pill ? 2 : 1, .chosen = pill};
		keep_number = selection.displayed;
		unsigned want = play_answer ? keep_number : 3;
		card_visit_slots(&selection, (const uint32_t[]){R15_KEY_Y, R15_KEY_A, R15_KEY_B, 0}, false,
			play_answer < 0 ? BB_SLOT_UI_UNCHANGED : (bb_slot_ui_result)want);
		for (unsigned restart = 0; restart < 2; restart++) {
			unsigned n;
			uint32_t g;
			if (restart) bbg_test_reboot();
			unsigned request = restart ? 0 : BBP_LAUNCH_CARD | shelf_card_launch_slot(&selection);
			assert(launch_slot(folder, request, &n, &g) == BBP_ROUTE_NEW);
			assert(n == (restart && play_answer < 0 ? 1u : want));
			if (restart && n == want) assert(has_data(folder, n, "next save"));
			else if (n < 3) assert(has_data(folder, n, n == 1 ? DATA1 : DATA2));
			else {
				bbp_game bound = old;
				bound.progress_dir = folder;
				char battery[600];
				assert(bbp_path(battery, sizeof battery, BBP_BATTERY, &bound, 0, NULL) > 0);
				check_battery_bytes(battery);
			}
			put_data(folder, n, restart ? "after restart" : "next save");
			ended();
			assert(has_data(folder, n, restart ? "after restart" : "next save"));
			if (want != 1 && n != 1) assert(has_data(folder, 1, DATA1));
			if (want != 2) assert(has_data(folder, 2, DATA2));
		}
		assert(!chdir(".."));
	}
	import_number = 1;
	keep_number = 2;
	for (play_answer = -1; play_answer <= 1; play_answer += 2) {
		char folder[512];
		const char *dir = play_answer < 0 ? "fallback-back" : "fallback-keep";
		assert(!mkdir(dir, 0700) && !chdir(dir));
		bbg_test_reboot();
		card_root();
		assert(launch(folder) == BBP_ROUTE_NEW);
		assert(screen((bb_slot_request){.action = BB_SLOT_CREATE, .target = 2}) == BBG_OK);
		assert(screen((bb_slot_request){.action = BB_SLOT_SELECT, .target = 1}) == BBG_OK);
		put_data(folder, 2, DATA2);
		assert(screen((bb_slot_request){.action = BB_SLOT_REMOVE, .target = 1, .confirmed = true}) == BBG_OK);
		assert(!query().active);
		import_seed();
		shelf_card_selection selection = {0};
		card_visit_slots(&selection, (const uint32_t[]){R15_KEY_Y, R15_KEY_A, R15_KEY_B, 0}, false,
			play_answer < 0 ? BB_SLOT_UI_UNCHANGED : BB_SLOT_UI_CHOSE_2);
		assert(query().active == 2 && query().slot[0].generation);
		bbg_test_reboot();
		unsigned n;
		uint32_t g;
		assert(launch_slot(folder, 0, &n, &g) == BBP_ROUTE_NEW && n == 2 && has_data(folder, n, DATA2));
		ended();
		assert(!chdir(".."));
	}
	import_number = 2;
	keep_number = 1;
	old.system = "gba";
	for (play_answer = 0; play_answer <= 1; play_answer++) {
		const char *dir = play_answer ? "old-keep" : "old-play";
		assert(!mkdir(dir, 0700) && !chdir(dir));
		bbg_test_reboot();
		card_root();
		char folder[512], path[600];
		mkdir(BBP_SAVES_DIR, 0700);
		assert(!mkdir(BBP_OLD_SAVES("gba"), 0700));
		static unsigned char native[131072], got[sizeof native + 1];
		native[sizeof native - 1] = 0;
		FILE *f = fopen(BBP_OLD_SAVES("gba") "/" KEY ".sav", "wb");
		assert(f && fwrite(native, 1, sizeof native, f) == sizeof native && !fclose(f));
		assert(bbp_route_game_folder(folder, sizeof folder, &spec, old_save, NULL, true) == BBP_ROUTE_NEW);
		bbp_session_end();
		put_data(folder, 1, DATA1);
		assert(screen((bb_slot_request){.action = BB_SLOT_SELECT, .target = 1}) == BBG_OK);
		f = fopen(BBP_OLD_SAVES("gba") "/" KEY ".owner", "wb");
		assert(f && fwrite(owner_bytes, 1, sizeof owner_bytes, f) == sizeof owner_bytes && !fclose(f));
		native[sizeof native - 1] = 91;
		f = fopen(BBP_OLD_SAVES("gba") "/" KEY ".sav", "wb");
		assert(f && fwrite(native, 1, sizeof native, f) == sizeof native && !fclose(f));
		shelf_card_selection selection = {0};
		play_questions = 0;
		card_visit_slots(&selection, (const uint32_t[]){R15_KEY_Y, R15_KEY_A, R15_KEY_B, 0}, false,
			play_answer ? BB_SLOT_UI_CHOSE_1 : BB_SLOT_UI_CHOSE_2);
		unsigned want = play_answer ? 1 : 2, n;
		uint32_t g;
		bb_slot_manifest imported = query();
		assert(play_questions == 1 && imported.active == want && shelf_card_launch_slot(&selection) == want);
		assert(launch_slot(folder, 0, &n, &g) == BBP_ROUTE_NEW && n == want);
		ended();
		assert(has_data(folder, 1, DATA1));
		bbp_game bound = old;
		bound.progress_dir = folder;
		assert(bbp_playthrough_path(path, sizeof path, BBP_BATTERY, &(bbp_playthrough){&bound, 2, imported.slot[1].generation}, 0, NULL) > 0);
		f = fopen(path, "rb");
		assert(f && fread(got, 1, sizeof got, f) == sizeof native && !ferror(f) && !fclose(f));
		assert(!memcmp(native, got, sizeof native) && battery_seal_matches(path, got, sizeof native));
		assert(!chdir(".."));
	}
	puts("slot card: Play launches Slot 2, Keep and Back launch Slot 1 PASS");
}

static void card_visit_launch(void)
{
	static const bb_slot_ui_io io = {
		.snprintf = snprintf, .apt_main_loop = modal_loop, .input_poll = modal_poll, .input_keys_down = modal_read_key,
		.slots_manage = modal_manage, .visit_owner = modal_visit, .visit_owner_mode = modal_visit_mode, .alert = modal_alert,
	};
	slot_ui_api.bind(&io);
	assert(!mkdir("card-visit", 0700) && !chdir("card-visit"));
	bbg_test_reboot();
	card_root();
	char folder[512];
	unsigned n;
	uint32_t g;
	/* Never-played game: Save Slots creates the folder on demand and opens directly! */
	shelf_card_selection fresh = {0};
	card_visit_slots(&fresh, (const uint32_t[]){R15_KEY_B, 0}, false, BB_SLOT_UI_UNCHANGED);
	assert(exists(BB_PROGRESS_ROOT));
	assert(launch(folder) == BBP_ROUTE_NEW);
	bbg_game reserved;
	assert(bbp_route_spec(&reserved, &spec, folder));
	uint32_t lease = bbg_lease_take(reserved.owner);
	assert(lease);
	busy_visit = true;
	card_visit_slots(&fresh, NULL, false, BB_SLOT_UI_READ_FAILED);
	assert(!busy_visit);
	bbg_lease_drop(reserved.owner, lease);
	assert(screen((bb_slot_request){.action = BB_SLOT_CREATE, .target = 2}) == BBG_OK);
	assert(screen((bb_slot_request){.action = BB_SLOT_SELECT, .target = 2}) == BBG_OK);
	put_data(folder, 1, DATA1);
	put_data(folder, 2, DATA2);
	uint32_t second = query().slot[1].generation;

	shelf_card_selection selection = {0};
	card_visit_slots(&selection, NULL, true, BB_SLOT_UI_READ_FAILED);
	assert(shelf_card_launch_slot(&selection) == 0);
	assert(launch_slot(folder, BBP_LAUNCH_CARD | shelf_card_launch_slot(&selection), &n, &g) == BBP_ROUTE_NEW);
	assert(n == 2 && g == second && has_data(folder, n, DATA2));
	put_data(folder, n, "continued slot two");
	ended();
	assert(has_data(folder, 1, DATA1));

	card_visit_slots(&selection, (const uint32_t[]){R15_KEY_B, 0}, false, BB_SLOT_UI_UNCHANGED);
	assert(shelf_card_launch_slot(&selection) == 0);
	assert(launch_slot(folder, BBP_LAUNCH_SHOWN | 2, &n, &g) == BBP_ROUTE_NEW);
	assert(n == 2 && has_data(folder, n, "continued slot two"));
	ended();

	card_visit_slots(&selection, (const uint32_t[]){R15_KEY_DOWN, R15_KEY_A, R15_KEY_B, 0}, false, BB_SLOT_UI_CHOSE_3);
	assert(shelf_card_launch_slot(&selection) == 3);
	assert(launch_slot(folder, BBP_LAUNCH_CARD | shelf_card_launch_slot(&selection), &n, &g) == BBP_ROUTE_NEW);
	assert(n == 3 && g != 0);
	ended();

	/* A list launch has no pulled-card override. The same Use above still chooses its slot. */
	const uint32_t third = g;
	assert(launch_slot(folder, BBP_LAUNCH_CARD, &n, &g) == BBP_ROUTE_NEW);
	assert(n == 3 && g == third);
	ended();

	shelf_card_slots_result(&selection, BB_SLOT_UI_CHOSE_2);  /* Tap pill 2. */
	assert(shelf_card_launch_slot(&selection) == 2);
	card_visit_slots(&selection, NULL, true, BB_SLOT_UI_READ_FAILED);
	assert(shelf_card_launch_slot(&selection) == 2 && query().active == 3);
	assert(launch_slot(folder, BBP_LAUNCH_CARD | shelf_card_launch_slot(&selection), &n, &g) == BBP_ROUTE_NEW);
	assert(n == 2 && has_data(folder, n, "continued slot two") && has_data(folder, 1, DATA1));
	ended();
	assert(!chdir(".."));
	puts("slot card: failed read, Back, Use and explicit pill reach the correct playthrough PASS");
}

enum { CREATE, COPY, DELETE, RESTORE, RENAME, DELETE_LAST, IMPORT, ACTIONS };
static const char *const action_name[ACTIONS] = {"Create", "Copy", "Delete", "Restore", "Rename", "Delete (last slot)", "Import"};
static const bb_slot_request action_req[ACTIONS] = {
	{.action = BB_SLOT_CREATE, .target = 2},
	{.action = BB_SLOT_COPY, .source = 1, .target = 3},
	{.action = BB_SLOT_REMOVE, .target = 2, .confirmed = true},
	{.action = BB_SLOT_RESTORE, .target = 2, .generation = 2},
	{.action = BB_SLOT_RENAME, .target = 1, .name = "Renamed"},
	{.action = BB_SLOT_REMOVE, .target = 1, .confirmed = true},
	{.action = BB_SLOT_IMPORT, .picker = &import_picker},
};

/* A fresh card with the game's folder (Slot 1 with its data), and what the action needs before it (no cuts). */
static void card_before(unsigned action, char folder[512])
{
	card_root();
	assert(launch(folder) == BBP_ROUTE_NEW);
	put_data(folder, 1, DATA1);
	if (action == IMPORT) import_seed();
	if (action == DELETE || action == RESTORE) {
		assert(screen((bb_slot_request){.action = BB_SLOT_CREATE, .target = 2}) == BBG_OK);
		put_data(folder, 2, DATA2);
	}
	if (action == RESTORE)
		assert(screen((bb_slot_request){.action = BB_SLOT_REMOVE, .target = 2, .confirmed = true}) == BBG_OK);
}

/* After the recovery: every slot holds what it held (or the action's whole result), and a deleted slot is whole in
 * Earlier saves: put back, its data is there. */
static void check_after(unsigned action, const char *folder, const bb_slot_manifest *m)
{
	assert(m->slot[0].generation ? has_data(folder, 1, DATA1) : action == DELETE_LAST);
	char dir[600];
	if (action == IMPORT) check_import_launch(folder, m);
	if (action == CREATE && m->slot[1].generation) assert(!has_data(folder, 2, DATA2) && !has_data(folder, 2, DATA1));
	if (action == CREATE && !m->slot[1].generation) assert(snprintf(dir, sizeof dir, "%s/Slot 2", folder) && !exists(dir));
	if (action == COPY && m->slot[2].generation)
		assert(has_data(folder, 3, DATA1) && m->slot[2].generation != m->slot[0].generation);
	if (action == COPY && !m->slot[2].generation)   /* not published: no half-made destination left */
		assert(snprintf(dir, sizeof dir, "%s/Slot 3", folder) && !exists(dir));
	if (action == RESTORE && m->slot[1].generation) assert(!archived(folder, m->slot[1].generation));   /* consumed */
	if ((action == DELETE || action == DELETE_LAST) && !m->slot[action == DELETE ? 1 : 0].generation)
		assert(archived(folder, action == DELETE ? 2 : BBP_INITIAL_GENERATION));
	if (action == RENAME)
		assert(m->slot[0].generation == BBP_INITIAL_GENERATION &&
		       (!m->revision || !m->slot[0].name[0] || !strcmp(m->slot[0].name, "Renamed")));
	unsigned slot = action == DELETE || action == RESTORE ? 2 : action == DELETE_LAST ? 1 : 0;
	if (!slot) return;
	const char *data = slot == 2 ? DATA2 : DATA1;
	if (m->slot[slot - 1].generation) { assert(has_data(folder, slot, data)); return; }
	/* deleted: an explicit launch of it is refused, nothing is bound */
	unsigned n;
	uint32_t g;
	char at[512];
	assert(launch_slot(at, slot, &n, &g) == BBP_ROUTE_BLOCKED && !n);
	bbp_session_end();
	bbp_launch_end();
	if (action == DELETE_LAST) {
		assert(launch_slot(at, 0, &n, &g) == BBP_ROUTE_BLOCKED && !n);   /* no slot left: nothing plays */
		bbp_session_end();
		bbp_launch_end();
	}
	bb_slot_removed list[BB_SLOT_REMOVED_LIMIT];
	bb_slot_request q = {.action = BB_SLOT_REMOVED, .removed_out = list, .removed_cap = BB_SLOT_REMOVED_LIMIT};
	screen_job j = {.req = q, .r = BBG_UNKNOWN};
	assert(bbp_visit_owner(earlier_saves, "game.gba", run_job, &j, false) > 0 && j.r == BBG_OK && j.req.removed_count == 1);
	assert(screen((bb_slot_request){.action = BB_SLOT_RESTORE, .target = slot, .generation = list[0].generation}) == BBG_OK);
	assert(has_data(folder, slot, data) && !archived(folder, list[0].generation));
}

static void cut_sweep(unsigned action)
{
	old.system = action == IMPORT ? "nes" : "gba";
	memset(imported_bytes, 0x5a, sizeof imported_bytes);
	unsigned points = 0;
	for (unsigned at = 1;; at++) {
		char card[64];
		snprintf(card, sizeof card, "cut-%u-%u", action, at);
		assert(!mkdir(card, 0700) && !chdir(card));
		bbg_test_reboot();
		pid_t pid = fork();
		assert(pid >= 0);
		if (!pid) {
			char folder[512];
			card_before(action, folder);
			ops = 0, fault_at = at, armed = true;
			bbg_result r = screen(action_req[action]);
			armed = false;
			_exit(r == BBG_OK ? 10 : 11);
		}
		int status;
		assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status));
		int code = WEXITSTATUS(status);
		if (code != 42 && code != 10) fprintf(stderr, "%s at %u: answer %d\n", action_name[action], at, code);
		assert(code == 42 || code == 10);
		/* the next start: a launch writes nothing; with the action left pending it is refused as "not ready" */
		bbg_test_reboot();
		char folder[512] = BB_PROGRESS_ROOT "/Game Boy Advance/" TITLE " [" TAG "]", journal[600], stage[600];
		snprintf(journal, sizeof journal, "%s/" BBP_SLOT_JOURNAL, folder);
		snprintf(stage, sizeof stage, "%s/.bb-slot-build", folder);
		unsigned n;
		uint32_t g;
		bool pending = exists(journal);
		uint64_t untouched = card_state();
		bbp_route_result r = launch_slot(folder, 0, &n, &g);
		ended();
		assert(card_state() == untouched);
		if (pending) assert(r == BBP_ROUTE_BLOCKED && launch_answer == BBG_BUSY);
		/* the game card's start (the player's own) finishes it (it can here: the card has room) and plays */
		r = launch_slot(folder, BBP_LAUNCH_CARD, &n, &g);
		ended();
		assert(!exists(journal));
		assert(!any_dir_named(BBP_PROGRESS_BACKUPS_DIR, "slots-"));   /* never another system's name */
		bb_slot_manifest m = query();
		if (r != BBP_ROUTE_NEW && !(r == BBP_ROUTE_BLOCKED && action == DELETE_LAST))
			fprintf(stderr, "%s cut at %u: the launch answered %d (%d)\n", action_name[action], at, (int)r, launch_answer);
		assert(r == BBP_ROUTE_NEW || (r == BBP_ROUTE_BLOCKED && action == DELETE_LAST));
		/* a half-built copy no journal names is the next slot action's to tidy (a launch writes nothing) */
		(void)screen((bb_slot_request){.action = BB_SLOT_RENAME, .target = 1, .name = m.slot[0].name});
		assert(!exists(stage));
		unsigned active = bb_slot_active(&m);
		if (r == BBP_ROUTE_NEW) {   /* the bound playthrough is the manifest's Active slot, with its data */
			if (!m.revision) assert((!n || (n == 1 && g == BBP_INITIAL_GENERATION)) && has_data(folder, 1, DATA1));
			else assert(n == active && g == m.slot[active - 1].generation && has_data(folder, n, n == 1 ? DATA1 : DATA2));
		} else assert(!m.slot[0].generation && !m.slot[1].generation && !m.slot[2].generation);
		check_after(action, folder, &m);
		assert(!chdir(".."));
		points++;
		if (code == 10 && action == IMPORT) assert(m.slot[1].generation);
		if (code == 10) break;   /* the whole action finished before this point */
	}
	printf("slot cuts: %s cut at each of %u writes: Home's launch writes nothing (not ready while pending), the card's "
		"start finishes it and plays; data whole PASS\n",
		action_name[action], points);
}

/* Every file and folder on the card with its size and time: what a launch must leave as it was (the save engine's
 * boot fence aside: its first use after a start writes it, on any launch, slots or not). */
static uint64_t card_print;
static int print_one(const char *path, const struct stat *st, int type, struct FTW *ftw)
{
	(void)type, (void)ftw;
	if (strstr(path, "/.bb-fence") || !strcmp(path, BB_PROGRESS_ROOT)) return 0;
	char line[700];
	int n = snprintf(line, sizeof line, "%s|%lld|%lld.%09ld", path, (long long)st->st_size, (long long)st->st_mtim.tv_sec,
		st->st_mtim.tv_nsec);
	for (int i = 0; i < n; i++) card_print = (card_print ^ (unsigned char)line[i]) * 1099511628211ull;
	return 0;
}
static uint64_t card_state(void)
{
	card_print = 14695981039346656037ull;
	assert(!nftw("sdmc:", print_one, 16, FTW_PHYS));
	return card_print;
}

void bbp_session_drained(void);
static bool deny_session_alloc, saving;
void *__real_calloc(size_t, size_t);
void *__wrap_calloc(size_t n, size_t size)
{
	if (deny_session_alloc && n == 1 && size == sizeof(launch_memory)) return NULL;
	return __real_calloc(n, size);
}
bool bb_save_background_idle(void) { return !saving; }

static void first_session(void)
{
	assert(!mkdir("lease", 0700) && !chdir("lease"));
	card_root();
	char folder[512];
	bbg_game game;
	deny_session_alloc = true;
	assert(bbp_route_game_folder(folder, sizeof folder, &spec, no_old_files, NULL, true) == BBP_ROUTE_NEW);
	deny_session_alloc = false;
	assert(bbp_route_spec(&game, &spec, folder));
	assert(!bbg_lease_take(game.owner));
	saving = true;
	bbp_session_end();
	assert(!bbg_lease_take(game.owner));
	saving = false;
	bbp_session_drained();
	uint32_t token = bbg_lease_take(game.owner);
	assert(token);
	bbg_lease_drop(game.owner, token);
	assert(!chdir(".."));
}

static int remember_visit(const bbg_game *owner, const bbp_game *game, void *context)
{
	(void)game;
	*(uint32_t *)context = owner->lease;
	return 1;
}

static void unverified_launch(void)
{
	assert(!mkdir("unverified", 0700) && !chdir("unverified"));
	bbg_test_reboot();
	char folder[512], out[512];
	card_before(DELETE, folder);
	uint64_t before = card_state();
	assert(launch(out) == BBP_ROUTE_BLOCKED && !out[0]);
	assert(!bbp_launch_armed());
	assert(bbp_launch_verified(folder, BBG_OK, 2, 2) == BBG_BUSY);
	uint32_t visited = 0;
	assert(bbp_visit_owner(earlier_saves, "game.gba", remember_visit, &visited, false) == 1 && visited);
	assert(bbp_bind_launch_slot(&spec, "other", visited));
	assert(launch(out) == BBP_ROUTE_BLOCKED && !out[0]);
	for (unsigned home = 0; home <= 1; home++) {
		bbp_launch_begin(2 | (home ? BBP_LAUNCH_SHOWN : BBP_LAUNCH_CARD));
		bbp_launch_candidates(true);
		assert(!bbp_launch_verified(folder, BBG_OK, 2, 2));
		lose_candidate = true;
		assert(bbp_launch_verified("other", BBG_OK, 1, 1) != 0);
		lose_candidate = false;
		bbp_launch_candidates(false);
		assert(launch(out) == BBP_ROUTE_BLOCKED && !out[0]);
		ended();
	}
	bbp_launch_begin(0);
	assert(!bbp_launch_verified(folder, BBG_ABSENT, 0, 0));
	assert(launch(out) == BBP_ROUTE_BLOCKED);
	ended();
	assert(card_state() == before && has_data(folder, 1, DATA1) && has_data(folder, 2, DATA2));
	assert(!chdir(".."));
}

/* The first folder named `leaf` under `root` (its path in out). */
static char replaced_dir[700];
static const char *find_leaf;
static int find_one(const char *path, const struct stat *st, int type, struct FTW *ftw)
{
	(void)st;
	if (type != FTW_D || strcmp(path + ftw->base, find_leaf)) return 0;
	snprintf(replaced_dir, sizeof replaced_dir, "%s", path);
	return 1;
}
static bool find_dir(const char *root, const char *leaf, char *out)
{
	(void)out;
	find_leaf = leaf;
	return nftw(root, find_one, 16, FTW_PHYS) == 1;
}

/* The Active slot (no tracking): the player's choice of a slot is the default until the next choice; playing, Copy,
 * Restore and a launch of another slot never move it; deleting it falls back to the lowest used slot. */
static void active_slot(void)
{
	assert(!mkdir("active", 0700) && !chdir("active"));
	bbg_test_reboot();
	card_root();
	char folder[512];
	unsigned n;
	uint32_t g;
	assert(launch(folder) == BBP_ROUTE_NEW);
	assert(screen((bb_slot_request){.action = BB_SLOT_CREATE, .target = 2}) == BBG_OK);
	bb_slot_manifest m = query();
	assert(!m.active && bb_slot_active(&m) == 1);                         /* nothing chosen: the lowest used slot */
	uint64_t before = card_state();
	assert(launch_slot(folder, 2, &n, &g) == BBP_ROUTE_NEW && n == 2);    /* a launch of another slot ... */
	ended();
	assert(launch_slot(folder, 0, &n, &g) == BBP_ROUTE_NEW && n == 1);    /* ... does not change the default */
	ended();
	assert(card_state() == before);                                        /* and no launch wrote anything */
	assert(screen((bb_slot_request){.action = BB_SLOT_SELECT, .target = 2}) == BBG_OK);   /* the player's choice */
	m = query();
	assert(m.active == 2 && bb_slot_active(&m) == 2);
	assert(launch_slot(folder, 0, &n, &g) == BBP_ROUTE_NEW && n == 2);
	ended();
	uint32_t revision = m.revision;
	assert(screen((bb_slot_request){.action = BB_SLOT_SELECT, .target = 2}) == BBG_OK && query().revision == revision);
	assert(screen((bb_slot_request){.action = BB_SLOT_COPY, .source = 2, .target = 3}) == BBG_OK && query().active == 2);
	/* a choice the card refuses: nothing changes, the Active slot stays */
	card_full = full_no_new_dirs = true;
	assert(screen((bb_slot_request){.action = BB_SLOT_SELECT, .target = 1}) != BBG_OK);
	card_full = full_no_new_dirs = false;
	m = query();
	assert(m.active == 2 && bb_slot_active(&m) == 2);
	/* the Active slot deleted: the lowest used slot is the default; put back, it is not chosen again by itself */
	uint32_t second = m.slot[1].generation;
	assert(screen((bb_slot_request){.action = BB_SLOT_REMOVE, .target = 2, .confirmed = true}) == BBG_OK);
	m = query();
	assert(!m.active && bb_slot_active(&m) == 1);
	assert(launch_slot(folder, 0, &n, &g) == BBP_ROUTE_NEW && n == 1);
	ended();
	assert(screen((bb_slot_request){.action = BB_SLOT_RESTORE, .target = 2, .generation = second}) == BBG_OK);
	m = query();
	assert(!m.active && bb_slot_active(&m) == 1 && m.slot[1].generation == second);
	assert(!chdir(".."));
	puts("slot Active: only the player's choice moves it; launches write nothing; a refused choice changes nothing PASS");
}

/* A card that refuses writes (no data, no new folder): a launch writes nothing and needs no room. The Active slot, a
 * slot the card picks (played, never chosen: the Active slot stays) and Home's Continue of the slot it showed launch;
 * Home's request for a slot that is no longer the Active one is dropped (BBG_CHANGED), nothing written. A replacement
 * whose old Slots.ini cannot be parked (no room for its backup folder) is published all the same: the action reports
 * success, and the parking waits for the next action (refused while the card has no room). */
static void full_card_launch(void)
{
	assert(!mkdir("full", 0700) && !chdir("full"));
	bbg_test_reboot();
	card_root();
	char folder[512];
	unsigned n;
	uint32_t g;
	assert(launch(folder) == BBP_ROUTE_NEW);
	assert(screen((bb_slot_request){.action = BB_SLOT_RENAME, .target = 1, .name = "First"}) == BBG_OK);   /* Slots.ini */
	assert(screen((bb_slot_request){.action = BB_SLOT_CREATE, .target = 2}) == BBG_OK);
	assert(screen((bb_slot_request){.action = BB_SLOT_SELECT, .target = 2}) == BBG_OK);
	card_full = full_no_new_dirs = true;
	uint64_t before = card_state();
	assert(launch_slot(folder, 0, &n, &g) == BBP_ROUTE_NEW && n == 2);
	ended();
	assert(launch_slot(folder, 1, &n, &g) == BBP_ROUTE_NEW && n == 1);
	ended();
	assert(launch_slot(folder, BBP_LAUNCH_SHOWN | 2, &n, &g) == BBP_ROUTE_NEW && n == 2);
	ended();
	assert(launch_slot(folder, BBP_LAUNCH_SHOWN | 1, &n, &g) == BBP_ROUTE_BLOCKED && launch_answer == BBG_CHANGED);
	ended();
	assert(card_state() == before && query().active == 2);
	card_full = false;
	/* Slots.ini replaced, its old copy not parked (no room for the backup folder) */
	if (find_dir("sdmc:", "Replaced", replaced_dir)) assert(rename(replaced_dir, "replaced-aside") == 0);   /* to be made */
	assert(screen((bb_slot_request){.action = BB_SLOT_RENAME, .target = 1, .name = "One"}) == BBG_OK);   /* published */
	assert(!strcmp(query().slot[0].name, "One"));
	assert(screen((bb_slot_request){.action = BB_SLOT_SELECT, .target = 1}) == BBG_NO_SPACE);   /* parking first */
	assert(query().active == 2);
	assert(launch_slot(folder, 1, &n, &g) == BBP_ROUTE_NEW && n == 1);   /* intact: it plays */
	ended();
	assert(launch_slot(folder, 0, &n, &g) == BBP_ROUTE_NEW && n == 2);
	ended();
	full_no_new_dirs = false;
	assert(screen((bb_slot_request){.action = BB_SLOT_SELECT, .target = 1}) == BBG_OK);   /* tidied, then chosen */
	bb_slot_manifest m = query();
	assert(!strcmp(m.slot[0].name, "One") && m.active == 1);
	assert(!chdir(".."));
	puts("slot full card: launches write nothing; Home's stale slot is dropped; a published Rename reports success PASS");
}

/* Delete on a card that fills up at each of its writes in turn: every allocation comes before the slot's folder moves,
 * so the Delete either finishes or is undone whole (no journal, no archive), the slot still launching with its data. */
static void delete_full_card(void)
{
	unsigned points = 0;
	for (unsigned at = 1;; at++) {
		char card[64];
		snprintf(card, sizeof card, "delfull-%u", at);
		assert(!mkdir(card, 0700) && !chdir(card));
		bbg_test_reboot();
		card_root();
		char folder[512], journal[600];
		unsigned n;
		uint32_t g;
		assert(launch(folder) == BBP_ROUTE_NEW);
		put_data(folder, 1, DATA1);
		assert(screen((bb_slot_request){.action = BB_SLOT_CREATE, .target = 2}) == BBG_OK);
		put_data(folder, 2, DATA2);
		assert(screen((bb_slot_request){.action = BB_SLOT_SELECT, .target = 2}) == BBG_OK);
		sd_writes = 0, fill_at = at;
		bbg_result r = screen((bb_slot_request){.action = BB_SLOT_REMOVE, .target = 2, .confirmed = true});
		fill_at = 0, card_full = full_no_new_dirs = false;
		snprintf(journal, sizeof journal, "%s/" BBP_SLOT_JOURNAL, folder);
		bb_slot_manifest m = query();
		points++;
		if (r == BBG_OK) {
			assert(!m.slot[1].generation && archived(folder, 2));
			assert(!chdir(".."));
			break;
		}
		assert(!exists(journal) && m.slot[1].generation && m.active == 2 && has_data(folder, 2, DATA2));
		assert(launch_slot(folder, 0, &n, &g) == BBP_ROUTE_NEW && n == 2);
		ended();
		bb_slot_removed list[BB_SLOT_REMOVED_LIMIT];
		screen_job j = {.req = {.action = BB_SLOT_REMOVED, .removed_out = list, .removed_cap = BB_SLOT_REMOVED_LIMIT},
			.r = BBG_UNKNOWN};
		assert(bbp_visit_owner(earlier_saves, "game.gba", run_job, &j, false) > 0 && j.r == BBG_OK && !j.req.removed_count);
		assert(!chdir(".."));
	}
	printf("slot delete on a full card: filled at each of %u writes, finished or undone whole; the slot plays PASS\n",
		points);
}

static int failed_manifest_job(const bbg_game *owner, const bbp_game *game, void *context)
{
	(void)context;
	bb_slot_manifest m;
	unsigned char poison[sizeof m];
	memset(poison, 0xA5, sizeof poison);
	memcpy(&m, poison, sizeof m);
	unsigned n = 0;
	uint32_t gen = 0;
	blocked_manifest_read = true;
	/* ASan also catches a peek at the output, even when the read later returns the right error. */
	ASAN_POISON_MEMORY_REGION(&m, sizeof m);
	assert(bb_slot_read(owner, &n, &gen, &m) == BBG_UNKNOWN);
	bb_slot_request req = {.action = BB_SLOT_PLAY, .manifest_out = &m};
	assert(engine(&req, owner, game) == BBG_UNKNOWN);
	ASAN_UNPOISON_MEMORY_REGION(&m, sizeof m);
	assert(n == 0 && gen == 0 && req.target == 0 && req.generation == 0);
	assert(!memcmp(&m, poison, sizeof m));
	blocked_manifest_read = false;
	return 1;
}

static void failed_manifest(void)
{
	assert(!mkdir("failed-manifest", 0700) && !chdir("failed-manifest"));
	bbg_test_reboot();
	card_root();
	char folder[512];
	assert(launch(folder) == BBP_ROUTE_NEW);
	assert(screen((bb_slot_request){.action = BB_SLOT_CREATE, .target = 2}) == BBG_OK);
	uint64_t before = card_state();
	uint32_t visited = 0;
	assert(bbp_visit_owner(earlier_saves, "game.gba", remember_visit, &visited, true) == 1 && visited);
	assert(card_state() == before);
	assert(bbp_visit_owner(earlier_saves, "game.gba", failed_manifest_job, NULL, false) == 1);
	assert(card_state() == before);
	assert(!chdir(".."));
	puts("slot manifest: failed read leaves the poisoned output and launch selection untouched PASS");
}

/* What a launch costs: one request into the slot engine (the overlay), no write, and this many SD requests (the
 * pre-launch's owner visit and look, then the route). Printed for the report. */
static void launch_requests(void)
{
	assert(!mkdir("count", 0700) && !chdir("count"));
	bbg_test_reboot();
	card_root();
	char folder[512];
	unsigned n;
	uint32_t g;
	assert(launch(folder) == BBP_ROUTE_NEW);
	unsigned implicit_calls, implicit_reqs, route_reqs;
	assert(launch_slot(folder, 0, &n, &g) == BBP_ROUTE_NEW);   /* the folder's first launch has its own work */
	ended();
	bbp_launch_begin(0);   /* the route alone: what a launch costs without Save Slots */
	sd_requests = 0;
	assert(bbp_route_game_folder(folder, 512, &spec, no_old_files, NULL, true) == BBP_ROUTE_NEW);
	route_reqs = sd_requests;
	ended();
	overlay_calls = sd_requests = sd_writes = 0;
	assert(launch_slot(folder, 0, &n, &g) == BBP_ROUTE_NEW);
	ended();
	implicit_calls = overlay_calls, implicit_reqs = sd_requests;
	if (sd_writes || implicit_calls || implicit_reqs > route_reqs + 2)
		fprintf(stderr, "no slots: %u writes, %u engine calls, %u SD requests (the route alone: %u)\n", sd_writes,
			implicit_calls, implicit_reqs, route_reqs);
	assert(!sd_writes && !implicit_calls && implicit_reqs <= route_reqs + 2);   /* no slots: two listings more */
	assert(screen((bb_slot_request){.action = BB_SLOT_CREATE, .target = 2}) == BBG_OK);
	assert(screen((bb_slot_request){.action = BB_SLOT_SELECT, .target = 2}) == BBG_OK);
	unsigned slots[3] = {0, 1, BBP_LAUNCH_SHOWN | 2}, calls[3], reqs[3];
	for (unsigned i = 0; i < 3; i++) {
		overlay_calls = sd_requests = sd_writes = 0;
		assert(launch_slot(folder, slots[i], &n, &g) == BBP_ROUTE_NEW);
		ended();
		calls[i] = overlay_calls, reqs[i] = sd_requests;
		assert(overlay_calls == 1 && !sd_writes);
	}
	assert(!chdir(".."));
	printf("slot launch cost: the route alone %u SD requests; no slots %u engine calls, %u; Active slot %u, %u; card's "
		"Slot 1 %u, %u; Home's Continue %u, %u; no writes PASS\n", route_reqs, implicit_calls, implicit_reqs, calls[0],
		reqs[0], calls[1], reqs[1], calls[2], reqs[2]);
}

/* A game without Slots.ini is the implicit Slot 1: no file, no write, ever, until the player does something. */
static void implicit_no_writes(void)
{
	assert(!mkdir("implicit", 0700) && !chdir("implicit"));
	bbg_test_reboot();
	card_root();
	char folder[512], ini[600];
	unsigned n;
	uint32_t g;
	assert(launch(folder) == BBP_ROUTE_NEW);
	uint64_t before = card_state();
	for (unsigned i = 0; i < 3; i++) {
		assert(launch_slot(folder, 0, &n, &g) == BBP_ROUTE_NEW);
		ended();
	}
	snprintf(ini, sizeof ini, "%s/" BBP_SLOT_MANIFEST_NAME, folder);
	assert(card_state() == before && !exists(ini));
	assert(!chdir(".."));
	puts("slot implicit: a game without Slots.ini is launched again and again with nothing written PASS");
}

/* Earlier saves at the limit with every slot in use: X on a row deletes that deleted slot for good
 * (BB_SLOT_DISCARD), and Delete works again; an archive whose record cannot be read is an error. */
static void removed_full_way_out(void)
{
	assert(!mkdir("way-out", 0700) && !chdir("way-out"));
	bbg_test_reboot();
	card_root();
	char folder[512];
	assert(launch(folder) == BBP_ROUTE_NEW);
	for (unsigned i = 0; i < BB_SLOT_REMOVED_LIMIT; i++) {
		assert(screen((bb_slot_request){.action = BB_SLOT_CREATE, .target = 2}) == BBG_OK);
		assert(screen((bb_slot_request){.action = BB_SLOT_REMOVE, .target = 2, .confirmed = true}) == BBG_OK);
	}
	for (unsigned i = 2; i <= 3; i++) assert(screen((bb_slot_request){.action = BB_SLOT_CREATE, .target = i}) == BBG_OK);
	assert(screen((bb_slot_request){.action = BB_SLOT_REMOVE, .target = 3, .confirmed = true}) == BBG_HOLD);
	bb_slot_removed list[BB_SLOT_REMOVED_LIMIT];
	screen_job j = {.req = {.action = BB_SLOT_REMOVED, .removed_out = list, .removed_cap = BB_SLOT_REMOVED_LIMIT}};
	assert(bbp_visit_owner(earlier_saves, "game.gba", run_job, &j, false) > 0 && j.r == BBG_OK &&
	       j.req.removed_count == BB_SLOT_REMOVED_LIMIT);
	const bb_slot_removed gone = list[0];
	assert(screen((bb_slot_request){.action = BB_SLOT_DISCARD, .target = gone.slot, .generation = gone.generation,
		.confirmed = true}) == BBG_OK);
	assert(!archived(folder, gone.generation));
	assert(screen((bb_slot_request){.action = BB_SLOT_REMOVE, .target = 3, .confirmed = true}) == BBG_OK);
	blocked_archive_read = true;
	j = (screen_job){.req = {.action = BB_SLOT_REMOVED, .removed_out = list, .removed_cap = BB_SLOT_REMOVED_LIMIT}};
	assert(bbp_visit_owner(earlier_saves, "game.gba", run_job, &j, false) > 0 && j.r != BBG_OK);   /* never a shorter list */
	blocked_archive_read = false;
	assert(!chdir(".."));
	puts("slot Earlier saves: at the limit with every slot in use, one goes for good and Delete works again; an "
	     "unreadable archive is an error PASS");
}

/* Earlier saves keeps every deleted slot it lists: at the limit a Delete is refused before anything moves. */
static void removed_limit(void)
{
	assert(!mkdir("limit", 0700) && !chdir("limit"));
	bbg_test_reboot();
	card_root();
	char folder[512];
	assert(launch(folder) == BBP_ROUTE_NEW);
	for (unsigned i = 0; i < BB_SLOT_REMOVED_LIMIT; i++) {
		assert(screen((bb_slot_request){.action = BB_SLOT_CREATE, .target = 2}) == BBG_OK);
		assert(screen((bb_slot_request){.action = BB_SLOT_REMOVE, .target = 2, .confirmed = true}) == BBG_OK);
	}
	assert(screen((bb_slot_request){.action = BB_SLOT_CREATE, .target = 2}) == BBG_OK);
	put_data(folder, 2, DATA2);
	bb_slot_manifest before = query();
	assert(screen((bb_slot_request){.action = BB_SLOT_REMOVE, .target = 2, .confirmed = true}) == BBG_HOLD);
	bb_slot_manifest after = query();
	assert(!memcmp(&before, &after, sizeof before) && has_data(folder, 2, DATA2));
	bb_slot_removed list[BB_SLOT_REMOVED_LIMIT + 1];
	screen_job j = {.req = {.action = BB_SLOT_REMOVED, .removed_out = list, .removed_cap = BB_SLOT_REMOVED_LIMIT + 1},
		.r = BBG_UNKNOWN};
	assert(bbp_visit_owner(earlier_saves, "game.gba", run_job, &j, false) > 0 && j.r == BBG_OK &&
	       j.req.removed_count == BB_SLOT_REMOVED_LIMIT);
	assert(!chdir(".."));
	printf("slot Earlier saves: %u deleted slots listed; the next Delete refused before anything moved PASS\n",
		(unsigned)BB_SLOT_REMOVED_LIMIT);
}

int main(void)
{
	setvbuf(stdout, NULL, _IONBF, 0);   /* a failed assertion keeps the lines before it */
	for (unsigned i = 0; i < 32; i++) owner_bytes[i] = (unsigned char)(0x51 + i);
	uint32_t crc = (uint32_t)crc32(0, owner_bytes, 32);
	memcpy(owner_bytes + 32, &crc, 4);
	bbp_set_slot_ops(&real_ops);
	if (getenv("BB_IMPORT_CUTS_ONLY")) { cut_sweep(IMPORT); return 0; }
	first_session();
	unverified_launch();
	active_slot();
	card_visit_import();
	card_visit_launch();
	failed_manifest();
	full_card_launch();
	delete_full_card();
	launch_requests();
	implicit_no_writes();
	removed_full_way_out();
	removed_limit();
	for (unsigned action = 0; action < ACTIONS; action++) cut_sweep(action);
	return 0;
}
