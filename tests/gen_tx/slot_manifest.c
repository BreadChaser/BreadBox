#include "bb_slot_store.h"
#include "bb_gen_internal.h"
#include "bb_system.h"
#include "save_slots_overlay.h"
#include "bb_slot_store.h"
#include <stdlib.h>
#include "fakefs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define SAVES BB_PROGRESS_ROOT
#define SYSTEM SAVES "/GBA"
#define GAME SYSTEM "/Game"
#define OWNER "0123456789abcdef"
#define BACKUP SAVES "/Backups/gba-" OWNER

static bbg_game game = {.owner = OWNER, .system_dir = SYSTEM, .game_dir = GAME, .backup_dir = BACKUP};
static const bbp_game local = {.system = "gba", .key = "Game", .progress_dir = GAME, .save_name = "Game"};

/* Receipt parser coverage lives in sd_paths/move.c. These tests model its
 * verified/unverified boundary on the fault-injection card. */
int bbp_slot_receipt_state(const char *folder)
{
	assert(!strcmp(folder, GAME));
	return fk_exists(GAME "/moved.id") ? 1 : 0;
}

static void take_lease(void)
{
	game.lease = bbg_lease_take(game.owner);
	assert(game.lease);
}

static void setup(bool renamed)
{
	bbg_test_reboot();
	fk_reset();
	fk_mkdir_p(GAME "/Slot 1");
	fk_put(GAME "/game.id", "game", 4);
	fk_put(GAME "/moved.id", "verified", 8);
	fk_put(GAME "/Slot 1/Game.sav", "battery", 7);
	assert(bbg_set_strong(&game, "game", 4));
	assert(bbg_boot(SAVES));
	take_lease();
	if (renamed)
		assert(bb_slot_rename(&game, 1, 1, 0, "First run") == BBG_OK);
	fk_settle();
}

static bool interrupted(bool renamed, unsigned long cut)
{
	setup(renamed);
	jmp_buf jump;
	if (setjmp(jump)) {
		fk_disarm();
		return true;
	}
	fk_arm(cut, &jump);
	assert(bb_slot_rename(&game, 1, 1, renamed, "Second run") == BBG_OK);
	fk_disarm();
	return false;
}

static void recovered(bool renamed)
{
	bbg_test_reboot();
	take_lease();
	bb_slot_manifest m;
	assert(bb_slot_load(&game, &m) == BBG_OK);
	assert(m.revision == (uint32_t)renamed || m.revision == (uint32_t)renamed + 1);
	assert(!strcmp(m.slot[0].name, m.revision > (uint32_t)renamed ? "Second run" : renamed ? "First run" : ""));
	assert(m.slot[0].generation == 1 && !m.slot[1].generation && !m.slot[2].generation);
	const unsigned char *bytes;
	size_t len;
	assert(fk_get(GAME "/Slot 1/Game.sav", &bytes, &len) && len == 7 && !memcmp(bytes, "battery", 7));
	bb_slot_manifest again;
	assert(bb_slot_load(&game, &again) == BBG_OK && !memcmp(&m, &again, sizeof m));
}

static void cuts(bool renamed)
{
	assert(!interrupted(renamed, 0));
	unsigned long count = fk_calls();
	for (unsigned long cut = 1; cut <= count; cut++) {
		assert(interrupted(renamed, cut));
		unsigned masks = 1u << fk_window();
		int tears = fk_open_writers() ? FK_TEARS : 1;
		for (unsigned mask = 0; mask < masks; mask++) {
			for (int tear = 0; tear < tears; tear++) {
				if (mask || tear) assert(interrupted(renamed, cut));
				fk_crash(mask, tear);
				recovered(renamed);
			}
		}
	}
}

static void io_failures(void)
{
	assert(!interrupted(true, 0));
	unsigned long count = fk_calls();
	for (unsigned long at = 1; at <= count; at++) {
		setup(true);
		fk_arm(0, NULL);
		fk_fail(at, BBFS_ERR);
		bbg_result r = bb_slot_rename(&game, 1, 1, 1, "Second run");
		assert(r == BBG_OK || r == BBG_UNKNOWN || r == BBG_HOLD);
		fk_fail(0, BBFS_OK);
		recovered(true);
	}
}

static void legacy_paths(const bbp_game *loose)
{
	bbp_playthrough handle;
	assert(bb_slot_bind(NULL, loose, 1, &handle) == BBG_OK && handle.generation == 0);
	const bbp_kind kinds[] = {BBP_BATTERY, BBP_RTC, BBP_STATE_BASE, BBP_POSTCARD, BBP_CONTINUE,
		BBP_BACKUP_GROUP, BBP_FOLDER_SAVES, BBP_FOLDER_STATES, BBP_CHEATS_ON};
	for (unsigned i = 0; i < sizeof kinds / sizeof *kinds; i++) {
		char before[512], after[512];
		int n = bbp_path(before, sizeof before, kinds[i], loose, 1, NULL);
		assert(n == bbp_playthrough_path(after, sizeof after, kinds[i], &handle, 1, NULL));
		if (n >= 0) assert(!strcmp(before, after));
	}
	assert(bb_slot_bind(NULL, loose, 2, &handle) == BBG_ABSENT);
	assert(bb_slot_bind(NULL, loose, 3, &handle) == BBG_ABSENT);
}

static void routes(void)
{
	setup(false);
	legacy_paths(&(bbp_game){.system = "gba", .key = "Game", .history_key = "gba-game"});
	legacy_paths(&(bbp_game){.system = "gb", .key = "Game"});
	legacy_paths(&(bbp_game){.system = "nes", .key = "Game"});
	legacy_paths(&(bbp_game){.key = "Disc 1"});
	bbp_playthrough handle;
	fk_remove(GAME "/moved.id");
	assert(bb_slot_bind(&game, &local, 1, &handle) == BBG_ABSENT);
	fk_put(GAME "/moved.id", "verified", 8);
	assert(bb_slot_bind(&game, &local, 1, &handle) == BBG_OK && handle.generation == 1);
	assert(bb_slot_bind(&game, &local, 2, &handle) == BBG_ABSENT);
	assert(!fk_exists(GAME "/Slots.ini"));
	assert(bb_slot_rename(&game, 1, 2, 0, "stale") == BBG_CHANGED);
	assert(bb_slot_rename(&game, 1, 1, 0, "First run") == BBG_OK);
	assert(bb_slot_rename(&game, 1, 1, 0, "stale") == BBG_CHANGED);
	assert(bb_slot_rename(&game, 1, 1, 1, "bad\nname") == BBG_FAILED);
	fk_put(GAME "/Slot 1/.slot-owner", "mismatched", 10);
	assert(bb_slot_bind(&game, &local, 1, &handle) == BBG_HOLD && !handle.game);
	fk_put(GAME "/Slots.ini", "corrupt", 7);
	bb_slot_manifest m;
	assert(bb_slot_load(&game, &m) == BBG_HOLD);
	fk_put(GAME "/game.id", "foreign", 7);
	assert(bb_slot_load(&game, &m) == BBG_FOREIGN);
	bbg_lease_drop(game.owner, game.lease);
	assert(bb_slot_load(&game, &m) == BBG_BUSY);
}

static const char *fail_put_suffix;
static const char *edit_after_commit;
static bool fail_after_commit;

static bbfs_rc fixture_put(const char *dst, const char *src, const void *data, size_t len,
	uint64_t *size, uint32_t *crc, uint64_t *fnv)
{
	if (fail_put_suffix && strstr(dst, fail_put_suffix)) {
		fail_put_suffix = NULL;
		return BBFS_NOSPACE;
	}
	return bbg_put(dst, src, data, len, size, crc, fnv);
}

static bbg_result fixture_install(const bbg_dir *dir, const char *name, const char *leaf, const char *aside)
{
	bbg_result r = bbg_install_file(dir, name, leaf, aside);
	if (r == BBG_OK && !strcmp(name, BBP_SLOT_JOURNAL)) {
		if (edit_after_commit) {
			fk_put(edit_after_commit, "foreign", 7);
			edit_after_commit = NULL;
		}
		if (fail_after_commit) {
			fail_after_commit = false;
			return BBG_UNKNOWN;
		}
	}
	return r;
}

static const bb_save_slots_imports overlay_io = {
	.lease_valid = bbg_lease_valid, .recover_game = bbg_recover, .receipt = bbp_slot_receipt_state,
	.dir_stat = bbg_dir_stat, .hash_mem = bbg_hash_mem,
	.stage = bbg_stage_file, .install = fixture_install, .recover_file = bbg_recover_file, .open_dir = bbg_open_dir,
	.slurp = bbg_dir_slurp, .put = fixture_put, .hash = bbg_hash,
	.stat = bbfs_stat, .mkdir = bbfs_mkdir, .rename = bbfs_rename, .unlink = bbfs_unlink,
	.rmdir = bbfs_rmdir, .list = bbfs_list, .space = bbfs_free_bytes, .fence = bbg_fence,
	.free = free, .format = snprintf, .path = bbp_playthrough_path
};

static bbg_result run_request(bb_slot_action action, unsigned target, uint32_t revision,
	uint32_t generation, bool confirmed)
{
	bb_slot_request req = {.owner = &game, .game = &local, .action = action, .source = 1,
		.target = target, .revision = revision, .generation = generation, .confirmed = confirmed};
	bb_overlay_imports imp = {BB_SAVE_SLOTS_ABI, sizeof overlay_io, &overlay_io};
	return bb_save_slots_entry(&imp, &req);
}

static bbg_result manage(bb_slot_action action)
{
	return run_request(action, 2, 0, 1, false);
}

static void copy_setup(void)
{
	setup(false);
	fk_put(GAME "/Slot 1/Continue.state", "state", 5);
	fk_put(GAME "/Slot 1/Continue.state.thm", "thumb", 5);
	fk_put(GAME "/Slot 1/Cheats on.ini", "cheats", 6);
	fk_put(GAME "/Slot 1/Game.rtc.bak", "clock", 5);
	fk_settle();
}

static bool interrupted_copy(unsigned long cut)
{
	copy_setup();
	jmp_buf jump;
	if (setjmp(jump)) {
		fk_disarm();
		return true;
	}
	fk_arm(cut, &jump);
	bbg_result r = manage(BB_SLOT_COPY);
	assert(r == BBG_OK);
	fk_disarm();
	return false;
}

static void verify_copy(void)
{
	bbg_test_reboot();
	take_lease();
	bbg_result r = manage(BB_SLOT_RECOVER);
	assert(r == BBG_OK);
	bb_slot_manifest m;
	assert(bb_slot_load(&game, &m) == BBG_OK);
	assert(m.slot[0].generation == 1);
	assert(!fk_exists(GAME "/.bb-slot-build") && !fk_exists(GAME "/.bb-slot-install"));
	unsigned g = m.slot[1].generation;
	assert(g == 0 || g == 2);
	assert(fk_exists(GAME "/Slot 2") == (g != 0));
	assert(fk_exists(SAVES "/Backups/gba-Game-2") == (g != 0));
	const char *files[] = {"Game.sav", "Continue.state", "Continue.state.thm", "Cheats on.ini", "Game.rtc.bak"};
	for (unsigned i = 0; i < sizeof files / sizeof *files; i++) {
		char src[BBG_PATH], dst[BBG_PATH];
		snprintf(src, sizeof src, GAME "/Slot 1/%s", files[i]);
		snprintf(dst, sizeof dst, GAME "/Slot 2/%s", files[i]);
		const unsigned char *a, *b;
		size_t na, nb;
		assert(fk_get(src, &a, &na));
		if (g) assert(fk_get(dst, &b, &nb) && na == nb && !memcmp(a, b, na));
		if (i < 3 && g) {
			snprintf(dst, sizeof dst, SAVES "/Backups/gba-Game-2/%s", files[i]);
			assert(fk_get(dst, &b, &nb) && na == nb && !memcmp(a, b, na));
		}
	}
}

static void copy_cuts(void)
{
	assert(!interrupted_copy(0));
	unsigned long count = fk_calls();
	for (unsigned long cut = 1; cut <= count; cut++) {
		assert(interrupted_copy(cut));
		unsigned masks = 1u << fk_window();
		int tears = fk_open_writers() ? FK_TEARS : 1;
		for (unsigned mask = 0; mask < masks; mask++)
			for (int tear = 0; tear < tears; tear++) {
				if (mask || tear) assert(interrupted_copy(cut));
				fk_crash(mask, tear);
				verify_copy();
			}
	}
	copy_setup();
	uint64_t room = fk_free;
	fk_free = 1024;
	assert(manage(BB_SLOT_COPY) == BBG_NO_SPACE);
	assert(!fk_exists(GAME "/Slot 2") && !fk_exists(GAME "/.bb-slot-build"));
	fk_free = room;
}

/* BB_SLOT_PLAY: the slot a launch uses, verified; it writes nothing. BB_SLOT_SELECT: the player's choice of the
 * Active slot, written in Slots.ini. */
static bbg_result query(bb_slot_manifest *m)
{
	bb_slot_request req = {.owner = &game, .game = &local, .action = BB_SLOT_QUERY, .manifest_out = m};
	bb_overlay_imports imp = {BB_SAVE_SLOTS_ABI, sizeof overlay_io, &overlay_io};
	return bb_save_slots_entry(&imp, &req);
}

static unsigned long fk_writes(void)   /* the card's write calls so far */
{
	return fk_kind_count[FK_MKDIR] + fk_kind_count[FK_CREATE] + fk_kind_count[FK_WRITE] + fk_kind_count[FK_RENAME] +
		fk_kind_count[FK_UNLINK] + fk_kind_count[FK_RMDIR];
}

static bbg_result play(unsigned target, unsigned *number, uint32_t *generation, bb_slot_manifest *m)
{
	bb_slot_request req = {.owner = &game, .game = &local, .action = BB_SLOT_PLAY, .target = target, .manifest_out = m};
	bb_overlay_imports imp = {BB_SAVE_SLOTS_ABI, sizeof overlay_io, &overlay_io};
	bbg_result r = bb_save_slots_entry(&imp, &req);
	*number = req.target;
	*generation = req.generation;
	return r;
}

static bbg_result select_slot(unsigned n)
{
	bb_slot_manifest m;
	if (bb_slot_load(&game, &m) != BBG_OK) return BBG_UNKNOWN;
	bb_slot_request req = {.owner = &game, .game = &local, .action = BB_SLOT_SELECT, .target = n,
		.generation = m.slot[n - 1].generation, .revision = m.revision};
	bb_overlay_imports imp = {BB_SAVE_SLOTS_ABI, sizeof overlay_io, &overlay_io};
	return bb_save_slots_entry(&imp, &req);
}

static const char *const slot_files[] = {"Game.sav", "Continue.state", "Continue.state.thm", "Cheats on.ini", "Game.rtc.bak"};

/* Every progress file of both slots, byte for byte as copy_setup and the copy left them. */
static void slots_untouched(void)
{
	for (unsigned s = 1; s <= 2; s++)
		for (unsigned i = 0; i < sizeof slot_files / sizeof *slot_files; i++) {
			char a[BBG_PATH], b[BBG_PATH];
			snprintf(a, sizeof a, GAME "/Slot 1/%s", slot_files[i]);
			snprintf(b, sizeof b, GAME "/Slot %u/%s", s, slot_files[i]);
			const unsigned char *x, *y;
			size_t nx, ny;
			assert(fk_get(a, &x, &nx) && fk_get(b, &y, &ny) && nx == ny && !memcmp(x, y, nx));
		}
	assert(!fk_exists(GAME "/Slot 3"));
}

static void play_setup(void)
{
	copy_setup();
	assert(manage(BB_SLOT_COPY) == BBG_OK);
	fk_settle();
}

static void play_routes(void)
{
	play_setup();
	unsigned n;
	uint32_t g;
	bb_slot_manifest m, before;
	assert(bb_slot_load(&game, &before) == BBG_OK && before.slot[1].generation == 2 && !before.active);
	assert(play(0, &n, &g, &m) == BBG_OK && n == 1 && g == 1);              /* none chosen: the lowest used slot */
	assert(play(2, &n, &g, &m) == BBG_OK && n == 2 && g == 2);              /* another slot played ... */
	assert(play(0, &n, &g, &m) == BBG_OK && n == 1);                        /* ... is not the default */
	assert(query(&m) == BBG_OK && bb_slot_load(&game, &m) == BBG_OK && m.revision == before.revision);   /* lookups
	                                                                                    write nothing */
	assert(select_slot(2) == BBG_OK);                                        /* the player's choice */
	assert(play(0, &n, &g, &m) == BBG_OK && n == 2 && g == 2 && m.active == 2);
	assert(play(3, &n, &g, &m) == BBG_HOLD);                                /* an empty slot is never played */
	assert(play(4, &n, &g, &m) == BBG_FAILED);
	fk_put(GAME "/" BBP_SLOT_JOURNAL, "pending", 7);   /* slot work left pending: a launch is "not ready" */
	unsigned long writes = fk_writes();
	assert(play(0, &n, &g, &m) == BBG_BUSY && fk_writes() == writes);     /* and finishes nothing */
	assert(bbfs_unlink(GAME "/" BBP_SLOT_JOURNAL) == BBFS_OK);
	writes = fk_writes();
	assert(play(0, &n, &g, &m) == BBG_OK && n == 2 && fk_writes() == writes);   /* a launch writes nothing */
	slots_untouched();                                                      /* a choice moves no progress file */
	fk_put(GAME "/Slot 2/.slot-owner", "mismatched", 10);
	assert(play(2, &n, &g, &m) == BBG_HOLD);                                /* a damaged slot is not played */
	assert(select_slot(2) == BBG_HOLD);                                     /* nor chosen */
	slots_untouched();
	bbg_lease_drop(game.owner, game.lease);
	assert(play(0, &n, &g, &m) == BBG_BUSY);                                /* a session holds the game */
}

static uint32_t select_revision;

static bool interrupted_select(unsigned long cut)
{
	play_setup();
	bb_slot_manifest m;
	assert(bb_slot_load(&game, &m) == BBG_OK);
	select_revision = m.revision;
	fk_settle();
	jmp_buf jump;
	if (setjmp(jump)) {
		fk_disarm();
		return true;
	}
	fk_arm(cut, &jump);
	assert(select_slot(2) == BBG_OK);
	fk_disarm();
	return false;
}

static void verify_select(void)
{
	bbg_test_reboot();
	take_lease();
	assert(manage(BB_SLOT_RECOVER) == BBG_OK);
	bb_slot_manifest m;
	assert(bb_slot_load(&game, &m) == BBG_OK);
	assert(m.revision == select_revision || m.revision == select_revision + 1);
	assert(m.slot[0].generation == 1 && m.slot[1].generation == 2 && !m.slot[2].generation);
	assert(bb_slot_active(&m) == (m.revision == select_revision ? 1u : 2u));   /* the old choice or the new one */
	slots_untouched();
}

/* A power cut at every write of a choice: the old choice or the new one, never a torn Slots.ini; with no room the
 * choice is written whole or not at all (the Active slot stays). */
static void select_cuts(void)
{
	assert(!interrupted_select(0));
	unsigned long count = fk_calls();
	for (unsigned long cut = 1; cut <= count; cut++) {
		assert(interrupted_select(cut));
		unsigned masks = 1u << fk_window();
		int tears = fk_open_writers() ? FK_TEARS : 1;
		for (unsigned mask = 0; mask < masks; mask++)
			for (int tear = 0; tear < tears; tear++) {
				if (mask || tear) assert(interrupted_select(cut));
				fk_crash(mask, tear);
				verify_select();
			}
	}
	play_setup();
	uint64_t room = fk_free;
	fk_free = 0;
	bbg_result r = select_slot(2);
	fk_free = room;
	bb_slot_manifest m;
	assert(bb_slot_load(&game, &m) == BBG_OK && bb_slot_active(&m) == (r == BBG_OK ? 2u : 1u));   /* written or not */
	slots_untouched();
}

static bbg_result removed(bb_slot_removed out[4], unsigned *n)
{
	bb_slot_request req = {.owner = &game, .game = &local, .action = BB_SLOT_REMOVED, .removed_out = out, .removed_cap = 4};
	bb_overlay_imports imp = {BB_SAVE_SLOTS_ABI, sizeof overlay_io, &overlay_io};
	bbg_result r = bb_save_slots_entry(&imp, &req);
	*n = req.removed_count;
	return r;
}

static void removed_list(void)
{
	bb_slot_removed out[4];
	unsigned n = 9;
	play_setup();
	assert(removed(out, &n) == BBG_OK && n == 0);                            /* nothing deleted yet */
	bb_slot_manifest m;
	assert(bb_slot_load(&game, &m) == BBG_OK);
	assert(bb_slot_rename(&game, 2, 2, m.revision, "Speedrun") == BBG_OK && bb_slot_load(&game, &m) == BBG_OK);
	assert(run_request(BB_SLOT_REMOVE, 2, m.revision, 2, true) == BBG_OK);
	assert(removed(out, &n) == BBG_OK && n == 1 && out[0].generation == 2 && out[0].slot == 2);
	assert(!strcmp(out[0].record.name, "Speedrun"));
	assert(bb_slot_load(&game, &m) == BBG_OK && !m.slot[1].generation);
	assert(run_request(BB_SLOT_RESTORE, 3, m.revision, 2, false) == BBG_OK);   /* back, into an empty slot */
	assert(bb_slot_load(&game, &m) == BBG_OK && m.slot[2].generation == 2 && !strcmp(m.slot[2].name, "Speedrun"));
	assert(removed(out, &n) == BBG_OK && n == 0);                            /* put back: no longer listed */
}

/* A copy is never chosen by itself: the Active slot stays the player's choice after a copy of it. */
static void copy_rank(void)
{
	play_setup();
	assert(select_slot(2) == BBG_OK);
	bb_slot_manifest m;
	assert(bb_slot_load(&game, &m) == BBG_OK && m.active == 2);
	bb_slot_request req = {.owner = &game, .game = &local, .action = BB_SLOT_COPY, .source = 2, .target = 3,
		.revision = m.revision, .generation = 2};
	bb_overlay_imports imp = {BB_SAVE_SLOTS_ABI, sizeof overlay_io, &overlay_io};
	assert(bb_save_slots_entry(&imp, &req) == BBG_OK);
	assert(bb_slot_load(&game, &m) == BBG_OK && m.slot[2].generation && m.active == 2 && bb_slot_active(&m) == 2);
}

static void active_rule(void)
{
	bb_slot_manifest m = {0};
	assert(bb_slot_active(&m) == 1 && bb_slot_active(NULL) == 1);
	m.slot[2] = (bb_slot_record){.generation = 5};
	assert(bb_slot_active(&m) == 3);                                         /* none chosen: the lowest used slot */
	m.slot[1] = (bb_slot_record){.generation = 4};
	assert(bb_slot_active(&m) == 2);
	m.active = 3;
	assert(bb_slot_active(&m) == 3);                                         /* the player's choice */
	m.slot[2].generation = 0;                                               /* the chosen slot emptied: never active */
	assert(bb_slot_active(&m) == 2);
	m.active = 0;
	m.slot[1].generation = 0;
	assert(bb_slot_active(&m) == 1);                                         /* nothing used: Slot 1 (refused at PLAY) */
}

#define FIRST_ARCHIVE SAVES "/Backups/Removed slots/GBA/Game/1"
#define FIRST_RING SAVES "/Backups/gba-Game-1"
#define RING_FILE "/00000001-cardpin-123.sav"

static void archive_setup(bb_slot_action action)
{
	copy_setup();
	fk_mkdir_p(FIRST_RING);
	fk_put(FIRST_RING RING_FILE, "history", 7);
	fk_put(FIRST_RING "/00000002-cardpin-124.sav", "history2", 8);
	if (action != BB_SLOT_REMOVE)
		assert(run_request(BB_SLOT_REMOVE, 1, 0, 1, true) == BBG_OK);
	fk_settle();
}

static bool interrupted_archive(bb_slot_action action, unsigned long cut)
{
	archive_setup(action);
	jmp_buf jump;
	if (setjmp(jump)) {
		fk_disarm();
		return true;
	}
	fk_arm(cut, &jump);
	assert(run_request(action, action == BB_SLOT_REMOVE ? 1 : 3, action == BB_SLOT_REMOVE ? 0 : 1, 1, true) == BBG_OK);
	fk_disarm();
	return false;
}

static void verify_archive(bb_slot_action action)
{
	bbg_test_reboot();
	take_lease();
	bbg_result r = manage(BB_SLOT_RECOVER);
	if (r != BBG_OK) fprintf(stderr, "archive action %d recovery failed: %d\n", action, r);
	assert(r == BBG_OK);
	bb_slot_manifest m;
	assert(bb_slot_load(&game, &m) == BBG_OK);
	assert(!fk_exists(GAME "/.bb-slot-build") && !fk_exists(GAME "/.bb-slot-install"));
	bool original = m.slot[0].generation == 1;
	bool restored = m.slot[2].generation == 1;
	bool removed = fk_exists(FIRST_ARCHIVE "/Progress/Game.sav");
	if (action != BB_SLOT_DISCARD) assert(original + restored + removed == 1);
	if (original || restored) {
		assert(fk_exists(FIRST_RING RING_FILE));
		assert(fk_exists(FIRST_RING "/00000002-cardpin-124.sav"));
	}
	if (removed) {
		assert(fk_exists(FIRST_ARCHIVE "/History" RING_FILE));
		assert(fk_exists(FIRST_ARCHIVE "/History/00000002-cardpin-124.sav"));
	}
	if (original) assert(fk_exists(GAME "/Slot 1/Game.sav"));
	if (restored) assert(fk_exists(GAME "/Slot 3/Game.sav"));
}

static void archive_cuts(bb_slot_action action)
{
	assert(!interrupted_archive(action, 0));
	unsigned long count = fk_calls();
	for (unsigned long cut = 1; cut <= count; cut++) {
		assert(interrupted_archive(action, cut));
		unsigned masks = 1u << fk_window();
		int tears = fk_open_writers() ? FK_TEARS : 1;
		for (unsigned mask = 0; mask < masks; mask++)
			for (int tear = 0; tear < tears; tear++) {
				if (mask || tear) assert(interrupted_archive(action, cut));
				fk_crash(mask, tear);
				verify_archive(action);
			}
	}
}

static void slot_reuse(void)
{
	copy_setup();
	assert(manage(BB_SLOT_COPY) == BBG_OK);
	fk_put(GAME "/Slot 2/Quick.state", "private", 7);
	fk_put(GAME "/Slot 2/Quick.state.thm", "image", 5);
	fk_settle();
	assert(bbg_recover(&game) == BBG_BUSY);
	assert(run_request(BB_SLOT_REMOVE, 2, 1, 2, false) == BBG_FAILED);
	assert(run_request(BB_SLOT_REMOVE, 2, 1, 2, true) == BBG_OK);
	assert(!fk_exists(SAVES "/Backups/gba-Game-2"));
	assert(!fk_exists(GAME "/Slot 2/Quick.state") && !fk_exists(GAME "/Slot 2/Quick.state.thm"));
	assert(run_request(BB_SLOT_CREATE, 2, 2, 0, false) == BBG_OK);
	assert(run_request(BB_SLOT_REMOVE, 2, 3, 2, true) == BBG_CHANGED);
	assert(run_request(BB_SLOT_RESTORE, 2, 3, 2, false) == BBG_CHANGED);
	assert(run_request(BB_SLOT_RESTORE, 3, 3, 2, false) == BBG_OK);
	bb_slot_manifest m;
	assert(bb_slot_load(&game, &m) == BBG_OK && m.slot[1].generation == 3 && m.slot[2].generation == 2);
	assert(fk_exists(GAME "/Slot 3/Quick.state") && fk_exists(GAME "/Slot 3/Quick.state.thm"));
	assert(!fk_exists(GAME "/Slot 2/Quick.state"));
	assert(fk_exists(GAME "/Slot 3/Cheats on.ini") && !fk_exists(GAME "/Slot 2/Cheats on.ini"));
	assert(run_request(BB_SLOT_REMOVE, 3, 4, 2, true) == BBG_OK);
	assert(run_request(BB_SLOT_DISCARD, 3, 5, 2, false) == BBG_FAILED);
	assert(run_request(BB_SLOT_DISCARD, 3, 5, 2, true) == BBG_OK);
	assert(!fk_exists(SAVES "/Backups/Removed slots/GBA/Game/2"));

	/* A restored old manifest cannot rewind the external allocator. */
	fk_remove(GAME "/Slots.ini");
	fk_remove_tree(GAME "/Slot 2");
	assert(run_request(BB_SLOT_CREATE, 2, 0, 0, false) == BBG_OK);
	assert(bb_slot_load(&game, &m) == BBG_OK && m.slot[1].generation == 4);
}

static const bbp_game ps1 = {.system = "ps1", .key = "Game", .progress_dir = GAME};
static unsigned char shared_card[128 * 1024];
#define SHARED_1 BBP_SAVES_DIR "/pcsx-card1.mcd" /* the 0.9.5 shared cards, which stay put */
#define SHARED_2 BBP_SAVES_DIR "/pcsx-card2.mcd"
#define PRIVATE_MODE GAME "/" BBP_PS1_PRIVATE_CARDS

static bbg_result ps1_req(bb_slot_action action, unsigned target, unsigned shared)
{
	bb_slot_request req = {.owner = &game, .game = &ps1, .action = action,
		.source = 1, .target = target, .generation = 1, .shared_cards = shared};
	bb_slot_manifest m;
	if (action != BB_SLOT_RECOVER && bb_slot_load(&game, &m) == BBG_OK) req.revision = m.revision;
	bb_overlay_imports imp = {BB_SAVE_SLOTS_ABI, sizeof overlay_io, &overlay_io};
	return bb_save_slots_entry(&imp, &req);
}
/* The conversion under the cut sweep: a Copy of Slot 1 with both cards, or a Create (a blank new slot) whose card 1
 * was never saved to (no file, no copy beside it: Slot 1's private card 1 starts blank). */
static bb_slot_action conv_action = BB_SLOT_COPY;
static bool conv_card1_absent;
static bbg_result ps1_request(bb_slot_action action) { return ps1_req(action == BB_SLOT_RECOVER ? action : conv_action, 2, 3); }

static bool interrupted_conversion(unsigned long cut)
{
	copy_setup();
	fk_mkdir_p(BBP_SAVES_DIR);
	memset(shared_card, 17, sizeof shared_card);
	if (!conv_card1_absent) fk_put(SHARED_1, shared_card, sizeof shared_card);
	memset(shared_card, 29, sizeof shared_card);
	fk_put(SHARED_2, shared_card, sizeof shared_card);
	fk_settle();
	jmp_buf jump;
	if (setjmp(jump)) {
		fk_disarm();
		return true;
	}
	fk_arm(cut, &jump);
	assert(ps1_request(BB_SLOT_COPY) == BBG_OK);
	fk_disarm();
	return false;
}

static void verify_conversion(void)
{
	bbg_test_reboot();
	take_lease();
	assert(ps1_request(BB_SLOT_RECOVER) == BBG_OK);
	bool converted = fk_exists(PRIVATE_MODE);
	bb_slot_manifest m;
	assert(bb_slot_load(&game, &m) == BBG_OK);
	assert((m.slot[1].generation == 2) == converted);
	const unsigned char *raw;
	size_t len;
	for (unsigned card = 1; card <= 2; card++) {
		const char *shared = card == 1 ? SHARED_1 : SHARED_2;
		bool present = card == 2 || !conv_card1_absent;
		assert(fk_get(shared, &raw, &len) == present);   /* the shared file: untouched, never made */
		memset(shared_card, card == 1 ? 17 : 29, sizeof shared_card);
		if (present) assert(len == sizeof shared_card && !memcmp(raw, shared_card, len));
		for (unsigned slot = 1; slot <= 2; slot++) {
			char path[BBG_PATH];
			snprintf(path, sizeof path, GAME "/Slot %u/" BBP_PS1_SLOT_CARD_FMT, slot, card);
			bool expect = converted && present && (slot == 1 || conv_action == BB_SLOT_COPY);
			assert(fk_get(path, &raw, &len) == expect);
			if (expect) assert(len == sizeof shared_card && !memcmp(raw, shared_card, len));
		}
	}
}

static void conversion_cuts(void)
{
	assert(!interrupted_conversion(0));
	unsigned long count = fk_calls();
	for (unsigned long cut = 1; cut <= count; cut++) {
		assert(interrupted_conversion(cut));
		unsigned masks = 1u << fk_window();
		int tears = fk_open_writers() ? FK_TEARS : 1;
		for (unsigned mask = 0; mask < masks; mask++)
			for (int tear = 0; tear < tears; tear++) {
				if (mask || tear) assert(interrupted_conversion(cut));
				fk_crash(mask, tear);
				verify_conversion();
			}
	}
}

/* bb_slot_card_ports: a PlayStation Create or Copy into Slot 2 or 3 asks the settings' shared ports, and any answer it
 * cannot trust refuses before anything changes (true with 0: nothing shared). */
static bool ports_ok;
static unsigned ports_mask, ports_asked;
static bool fake_ports(const char *folder, unsigned *mask)
{
	assert(!strcmp(folder, GAME));
	ports_asked++;
	*mask = ports_mask;
	return ports_ok;
}
static void card_ports(void)
{
	bb_slot_request req = {.game = &ps1, .action = BB_SLOT_CREATE, .target = 2};
	assert(bb_slot_card_ports(&req, NULL) == BBG_BUSY && !req.shared_cards);   /* the resolver not linked */
	ports_ok = false, ports_mask = 2;
	assert(bb_slot_card_ports(&req, fake_ports) == BBG_BUSY && !req.shared_cards);   /* unreadable or pending */
	ports_ok = true, ports_mask = 4;
	assert(bb_slot_card_ports(&req, fake_ports) == BBG_BUSY && !req.shared_cards);   /* a bad answer */
	ports_mask = 2;
	assert(bb_slot_card_ports(&req, fake_ports) == BBG_OK && req.shared_cards == 2);   /* stock: port 2 shared */
	req.shared_cards = 0, ports_mask = 0;
	assert(bb_slot_card_ports(&req, fake_ports) == BBG_OK && !req.shared_cards);   /* nothing shared */
	req.action = BB_SLOT_COPY, ports_mask = 3;
	assert(bb_slot_card_ports(&req, fake_ports) == BBG_OK && req.shared_cards == 3);
	unsigned asked = ports_asked;
	bb_slot_request slot1 = {.game = &ps1, .action = BB_SLOT_CREATE, .target = 1};
	bb_slot_request rename = {.game = &ps1, .action = BB_SLOT_RENAME, .target = 2};
	bb_slot_request gba = {.game = &local, .action = BB_SLOT_CREATE, .target = 2};
	assert(bb_slot_card_ports(&slot1, NULL) == BBG_OK && bb_slot_card_ports(&rename, NULL) == BBG_OK &&
	       bb_slot_card_ports(&gba, NULL) == BBG_BUSY && ports_asked == asked);
	gba.shared_cards = 3;
	assert(bb_slot_card_ports(&gba, bb_no_shared_ports) == BBG_OK && !gba.shared_cards && ports_asked == asked);
}

/* The conversion's own cases: one port, a card copy left beside a missing card, a game already private, a Copy with a
 * blank port. The shared files are never written. */
#define CARD(slot, n) GAME "/Slot " #slot "/Memory card " #n ".mcr"
static void shared_setup(bool card1, bool card2)
{
	copy_setup();
	fk_mkdir_p(BBP_SAVES_DIR);
	memset(shared_card, 17, sizeof shared_card);
	if (card1) fk_put(SHARED_1, shared_card, sizeof shared_card);
	memset(shared_card, 29, sizeof shared_card);
	if (card2) fk_put(SHARED_2, shared_card, sizeof shared_card);
	fk_settle();
}
static bool same_card(const char *path, int fill)
{
	const unsigned char *raw;
	size_t len;
	memset(shared_card, fill, sizeof shared_card);
	return fk_get(path, &raw, &len) && len == sizeof shared_card && !memcmp(raw, shared_card, len);
}
static unsigned private_mode(void)
{
	const unsigned char *raw;
	size_t len;
	return fk_get(PRIVATE_MODE, &raw, &len) && len == 1 ? raw[0] : 0;
}
static void conversion_cases(void)
{
	/* A game can have slot history without ever having converted a shared port. */
	shared_setup(true, true);
	assert(ps1_req(BB_SLOT_CREATE, 2, 0) == BBG_OK && !private_mode());
	bb_slot_request remove = {.owner = &game, .game = &ps1, .action = BB_SLOT_REMOVE,
		.target = 2, .revision = 1, .generation = 2, .confirmed = true};
	bb_overlay_imports imp = {BB_SAVE_SLOTS_ABI, sizeof overlay_io, &overlay_io};
	assert(bb_save_slots_entry(&imp, &remove) == BBG_OK);
	assert(ps1_req(BB_SLOT_COPY, 2, 2) == BBG_HOLD);
	fk_remove(GAME "/" BBP_SLOT_MANAGED);   /* the manifest alone also records the retired slot */
	assert(ps1_req(BB_SLOT_CREATE, 2, 2) == BBG_HOLD);
	assert(!private_mode() && !fk_exists(GAME "/Slot 2") && !fk_exists(CARD(1, 2)) && same_card(SHARED_2, 29));

	/* A restored first-generation manifest cannot override the layout marker. */
	shared_setup(true, true);
	fk_put(GAME "/" BBP_SLOT_MANAGED, "1", 1);
	fk_settle();
	assert(ps1_req(BB_SLOT_COPY, 2, 2) == BBG_HOLD && !private_mode() && same_card(SHARED_2, 29));

	/* Renaming the initial slot alone still permits the first conversion. */
	shared_setup(true, true);
	assert(bb_slot_rename(&game, 1, 1, 0, "Original") == BBG_OK);
	assert(ps1_req(BB_SLOT_COPY, 2, 2) == BBG_OK && same_card(CARD(1, 2), 29) && same_card(CARD(2, 2), 29));

	shared_setup(true, true);   /* stock settings: port 2 shared, port 1 the game's own */
	assert(ps1_req(BB_SLOT_CREATE, 2, 2) == BBG_OK && private_mode() == 2);
	assert(same_card(CARD(1, 2), 29) && !fk_exists(CARD(1, 1)) && !fk_exists(CARD(2, 2)) && !fk_exists(CARD(2, 1)));
	assert(same_card(SHARED_1, 17) && same_card(SHARED_2, 29));
	assert(ps1_req(BB_SLOT_CREATE, 3, 2) == BBG_OK && private_mode() == 2 && !fk_exists(CARD(3, 2)));   /* private: no 2nd */
	shared_setup(true, true);
	fk_put(PRIVATE_MODE, "\002", 1);
	fk_put(CARD(1, 2), "mine", 4);
	fk_settle();
	assert(ps1_req(BB_SLOT_CREATE, 2, 3) == BBG_HOLD);   /* port 1 shared only since: refused, nothing moves */
	assert(private_mode() == 2 && !fk_exists(GAME "/Slot 2") && !fk_exists(CARD(1, 1)) && same_card(SHARED_1, 17));
	shared_setup(false, true);
	fk_put(SHARED_1 ".bak", "half", 4);   /* a card cards.c left only as its backup: never guessed blank */
	fk_settle();
	assert(ps1_req(BB_SLOT_CREATE, 2, 3) == BBG_HOLD && !private_mode() && !fk_exists(GAME "/Slot 2"));
	assert(fk_exists(SHARED_1 ".bak") && !fk_exists(SHARED_1) && same_card(SHARED_2, 29));
	shared_setup(false, true);
	assert(ps1_req(BB_SLOT_COPY, 3, 3) == BBG_OK && private_mode() == 3);   /* card 1 blank, card 2 copied */
	assert(!fk_exists(CARD(1, 1)) && !fk_exists(CARD(3, 1)) && same_card(CARD(1, 2), 29) && same_card(CARD(3, 2), 29));
	assert(!fk_exists(SHARED_1) && same_card(SHARED_2, 29));
}

#define LOOSE_BAT BBP_OLD_SAVES("gba") "/Game.sav"
#define LOOSE_RTC BBP_OLD_SAVES("gba") "/Game.rtc"
#define EXPORT_RECEIPT BACKUP "/Export-2/Export.id"

static const bb_slot_export_file export_files[] = {
	{"Game.sav", LOOSE_BAT}, {NULL, LOOSE_RTC},
};

static bbg_result export_request(bb_slot_request *req)
{
	bb_overlay_imports imp = {BB_SAVE_SLOTS_ABI, sizeof overlay_io, &overlay_io};
	req->owner = &game;
	req->game = &local;
	return bb_save_slots_entry(&imp, req);
}

static bool interrupted_export(unsigned long cut)
{
	copy_setup();
	fk_mkdir_p(BBP_OLD_SAVES("gba"));
	fk_put(LOOSE_BAT, "old", 3);
	fk_put(LOOSE_RTC, "rtc", 3);
	fk_settle();
	jmp_buf jump;
	if (setjmp(jump)) {
		fk_disarm();
		return true;
	}
	fk_arm(cut, &jump);
	bb_slot_request req = {.action = BB_SLOT_EXPORT, .target = 1, .generation = 1, .confirmed = true,
		.export_files = export_files, .export_count = sizeof export_files / sizeof *export_files};
	assert(export_request(&req) == BBG_OK && req.export_id == 2);
	fk_disarm();
	return false;
}

static void verify_export(void)
{
	bbg_test_reboot();
	take_lease();
	assert(manage(BB_SLOT_RECOVER) == BBG_OK);
	const unsigned char *raw;
	size_t len;
	bool published = fk_exists(EXPORT_RECEIPT);
	assert(fk_get(LOOSE_BAT, &raw, &len));
	assert(published ? len == 7 && !memcmp(raw, "battery", 7) : len == 3 && !memcmp(raw, "old", 3));
	assert(fk_exists(LOOSE_RTC) != published);
	if (!published) return;
	assert(fk_get(BACKUP "/Export-2/Previous/0", &raw, &len) && len == 3 && !memcmp(raw, "old", 3));
	assert(fk_get(BACKUP "/Export-2/Previous/1", &raw, &len) && len == 3 && !memcmp(raw, "rtc", 3));
	bb_slot_request compare = {.action = BB_SLOT_COMPARE_EXPORT, .export_id = 2};
	assert(export_request(&compare) == BBG_OK && compare.generation == 1 && compare.target == 1);
	fk_put(LOOSE_BAT, "changed", 7);
	assert(export_request(&compare) == BBG_CHANGED && compare.generation == 1);
}

static void export_cuts(void)
{
	assert(!interrupted_export(0));
	unsigned long count = fk_calls();
	for (unsigned long cut = 1; cut <= count; cut++) {
		assert(interrupted_export(cut));
		unsigned masks = 1u << fk_window();
		int tears = fk_open_writers() ? FK_TEARS : 1;
		for (unsigned mask = 0; mask < masks; mask++)
			for (int tear = 0; tear < tears; tear++) {
				if (mask || tear) assert(interrupted_export(cut));
				fk_crash(mask, tear);
				verify_export();
			}
	}
}

static void fresh_card(void)
{
	setup(false);
	assert(manage(BB_SLOT_CREATE) == BBG_OK && fk_exists(GAME "/Slot 2/.slot-owner"));
	setup(false);
	fk_put(GAME "/Slot 1/Card.MCD", "upper", 5);
	assert(manage(BB_SLOT_COPY) == BBG_OK && fk_exists(SAVES "/Backups/gba-Game-2/Card.MCD"));

	setup(false);
	assert(bb_slot_rename(&game, 1, 1, 0, "One") == BBG_OK);
	/* Imported metadata may already exist before a backup root is made. */
	fk_remove_tree(SAVES "/Backups");
	assert(bb_slot_rename(&game, 1, 1, 1, "Two") == BBG_OK);
	const bb_slot_record invalid[] = {{.seconds = 1}, {.name = "Invalid"}};
	for (unsigned i = 0; i < sizeof invalid / sizeof *invalid; i++)
		assert(bb_slot_publish(&game, 1, 2, 1, &invalid[i], false) == BBG_FAILED);

	setup(false);
	fk_put(GAME "/Slot 1/Continue.state", "state", 5);
	const bb_slot_export_file files[] = {{"Game.sav", LOOSE_BAT},
		{"Continue.state", BBP_OLD_STATES("gba") "/Game.state10"}};
	bb_slot_request req = {.action = BB_SLOT_EXPORT, .target = 1, .generation = 1, .confirmed = true,
		.export_files = files, .export_count = 2};
	assert(export_request(&req) == BBG_OK);
	assert(fk_exists(files[0].legacy_path) && fk_exists(files[1].legacy_path));
}

static void failed_staging_and_export_conflict(void)
{
	copy_setup();
	fail_put_suffix = "/Progress/Game.sav";
	assert(manage(BB_SLOT_COPY) == BBG_NO_SPACE && !fail_put_suffix);
	assert(!fk_exists(GAME "/.bb-slot-build"));
	assert(!fk_exists(GAME "/" BBP_SLOT_JOURNAL));

	bb_slot_request req = {.action = BB_SLOT_EXPORT, .target = 1, .generation = 1, .confirmed = true,
		.export_files = export_files, .export_count = 2};
	fail_put_suffix = "/New/0";
	assert(export_request(&req) == BBG_NO_SPACE && !fail_put_suffix);
	assert(!fk_exists(GAME "/.bb-slot-build"));
	assert(!fk_exists(GAME "/" BBP_SLOT_JOURNAL));

	fail_after_commit = true;
	assert(export_request(&req) == BBG_UNKNOWN && !fail_after_commit);
	assert(fk_exists(GAME "/.bb-slot-build/New/0"));
	assert(manage(BB_SLOT_RECOVER) == BBG_OK && fk_exists(LOOSE_BAT));

	setup(false);
	fk_mkdir_p(BBP_OLD_SAVES("gba"));
	fk_put(LOOSE_RTC, "rtc", 3);
	edit_after_commit = LOOSE_RTC;
	assert(export_request(&req) == BBG_HOLD && !edit_after_commit);
	assert(fk_exists(GAME "/" BBP_SLOT_JOURNAL) && fk_exists(GAME "/.bb-slot-build"));
	assert(fk_exists(LOOSE_BAT)); /* The earlier item was already published. */
	assert(manage(BB_SLOT_RECOVER) == BBG_HOLD);
	const unsigned char *data;
	size_t len;
	assert(fk_get(LOOSE_RTC, &data, &len) && len == 7 && !memcmp(data, "foreign", len));
}

#include "../save_import/slots.inc"

int main(int argc, char **argv)
{
	bb_save_slots_io = &overlay_io;
	fk_guard_list_mutations = true;
	bool nested = argc > 1 && !strcmp(argv[1], "--nested-import");
	import_cuts(nested);
	if (nested) return 0;
	import_damage();
	for (cut_system = CUT_GBA; cut_system <= CUT_PS1; cut_system++) import_cuts(false);
	cut_system = CUT_NES;
	import_refusals();
	import_ui_model();
	import_gba_cases();
	if (argc > 1 && !strcmp(argv[1], "--import-only")) return 0;
	fresh_card();
	failed_staging_and_export_conflict();
	routes();
	cuts(false);
	cuts(true);
	io_failures();
	copy_cuts();
	archive_cuts(BB_SLOT_REMOVE);
	archive_cuts(BB_SLOT_RESTORE);
	archive_cuts(BB_SLOT_DISCARD);
	slot_reuse();
	active_rule();
	copy_rank();
	removed_list();
	play_routes();
	select_cuts();
	conversion_cuts();
	conv_action = BB_SLOT_CREATE, conv_card1_absent = true;
	conversion_cuts();
	conv_action = BB_SLOT_COPY, conv_card1_absent = false;
	card_ports();
	conversion_cases();
	export_cuts();
	puts("slot-manifest: paths, ownership, stale revisions and power cuts pass");
}
