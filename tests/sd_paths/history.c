/* Record paths from the real history ring after a save and toss. The same
 * harness also runs against the pre-refactor save and history services. */
#include "../common/sd_mkdir.h"
#include "../common/fat_card.h"
#include "app_policy.h"
#include "bb_save.h"
#include "history.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define HISTORY_BASE APP_SD_ROOT "/backups"

static size_t state_size(void) { return sizeof(unsigned); }
static bool state_save(void *data, size_t n, size_t *used)
{
	assert(n == state_size());
	memset(data, 0, n);
	*used = n;
	return true;
}
static bb_state_result state_load(const void *data, size_t n, bool keep)
{
	(void)data;
	(void)n;
	(void)keep;
	return BB_STATE_OK;
}
static const bb_save_ops ops = { .state_size = state_size, .state_save = state_save, .state_load = state_load };
bool breadbox_import_busy(void) { return false; }
void log_printf(const char *fmt, ...) { (void)fmt; }

#if BB_PROGRESS_PATHS
#include "bb_cheats.h"
#include "bb_controls.h"
#include "bb_paths.h"
#include "bb_state_disk.h"

static unsigned applied_count;
static char applied_codes[4][64];
static void cheat_reset_spy(void) { applied_count = 0; }
static void cheat_set_spy(unsigned index, bool enabled, const char *code)
{
	if (!enabled || index >= 4) return;
	snprintf(applied_codes[index], sizeof applied_codes[index], "%s", code);
	if (index + 1 > applied_count) applied_count = index + 1;
}

static void settings_and_cheats(const bbp_game *game)
{
	static const bb_setting_desc settings[] = {
		{.key = "screen_size", .kind = BB_SET_CHOICE, .nvalues = 3},
	};
	bb_profile global, local;
	bb_profile_open(&global, game->system, "settings", NULL, settings, 1, BB_OLD);
	assert(bb_profile_change(&global, 0, 1));
	bb_profile_open_game(&local, game, "settings", settings, 1, BB_OLD);
	assert(local.value[0] == 1 && bb_profile_change(&local, 0, 1));
	bb_profile_open(&global, game->system, "settings", NULL, settings, 1, BB_OLD);
	assert(global.value[0] == 1);
	bb_profile_open_game(&local, game, "settings", settings, 1, BB_OLD);
	assert(local.value[0] == 2);
	assert(!access(BB_PROGRESS_ROOT "/Game Boy Advance/Route fixture [TAG]/Settings.ini", F_OK));

	/* Settings family moved: bb_profile reads and writes Settings/<system>.ini instead of config/. */
	bbp_families_use(false, true);
	bb_profile moved_global;
	bb_profile_open(&moved_global, game->system, "settings", NULL, settings, 1, BB_OLD);
	assert(moved_global.value[0] == 0 && bb_profile_change(&moved_global, 0, -1));
	assert(!access(BBP_SETTINGS_NEW_DIR "/gba.ini", F_OK));
	bb_profile_open(&moved_global, game->system, "settings", NULL, settings, 1, BB_OLD);
	assert(moved_global.value[0] == 2);
	bbp_families_use(false, false);

	bb_controls controls;
	uint32_t keys[BB_CONTROL_BUTTONS] = {1, 2};
	bb_controls_open_game(&controls, game, BB_OLD, keys, false);
	assert(bb_controls_change(&controls, 0, 1));
	assert(!access(BB_PROGRESS_ROOT "/Game Boy Advance/Route fixture [TAG]/Controls.ini", F_OK));

	/* Per-slot cheats: shared Cheats.cht code list, independent Slot N/Cheats on.ini switches. */
	const bbp_playthrough slot1 = {game, 1, 1}, slot2 = {game, 2, 2};
	bb_cheats cheats = {0};
	bb_cheats_open_game(&cheats, game, cheat_reset_spy, cheat_set_spy, NULL, NULL, 0, NULL);
	assert(bb_cheats_add(&cheats, "Fixture A", "32000098 0002"));
	assert(bb_cheats_add(&cheats, "Fixture B", "3200009A 0004"));
	assert(bb_cheats_toggle(&cheats, 0)); /* A ON in Slot 1 */
	assert(applied_count == 1 && !strcmp(applied_codes[0], "32000098 0002"));
	bb_cheats_close(&cheats);
	assert(!access(BB_PROGRESS_ROOT "/Game Boy Advance/Route fixture [TAG]/Cheats.cht", F_OK));
	assert(!access(BB_PROGRESS_ROOT "/Game Boy Advance/Route fixture [TAG]/Slot 1/Cheats on.ini", F_OK));
	assert(access(BB_PROGRESS_ROOT "/Game Boy Advance/Route fixture [TAG]/Slot 2/Cheats on.ini", F_OK));

	/* Slot 2 shares the code list, starts with all cheats OFF, and switches B ON independently. */
	bb_cheats_open_slot(&cheats, &slot2, cheat_reset_spy, cheat_set_spy, NULL, NULL, 0, NULL);
	assert(applied_count == 0);
	assert(bb_cheats_count(&cheats) == 2 && !bb_cheats_enabled(&cheats, 0) && !bb_cheats_enabled(&cheats, 1));
	assert(bb_cheats_toggle(&cheats, 1)); /* B ON in Slot 2 */
	assert(applied_count == 1 && !strcmp(applied_codes[0], "3200009A 0004"));
	assert(bb_cheats_add(&cheats, "Fixture C", "3200009C 0006"));
	bb_cheats_close(&cheats);
	assert(!access(BB_PROGRESS_ROOT "/Game Boy Advance/Route fixture [TAG]/Slot 2/Cheats on.ini", F_OK));

	/* Reopen Slot 1: sees Fixture C from the shared list (OFF), keeps ONLY Fixture A ON. */
	bb_cheats_open_slot(&cheats, &slot1, cheat_reset_spy, cheat_set_spy, NULL, NULL, 0, NULL);
	assert(applied_count == 1 && !strcmp(applied_codes[0], "32000098 0002"));
	assert(bb_cheats_count(&cheats) == 3 && bb_cheats_enabled(&cheats, 0) &&
	       !bb_cheats_enabled(&cheats, 1) && !bb_cheats_enabled(&cheats, 2));
	/* Turn A OFF in Slot 1 -> Cheats on.ini stays present (0 codes on), stays OFF on reopen. */
	assert(bb_cheats_toggle(&cheats, 0) && applied_count == 0);
	bb_cheats_close(&cheats);
	bb_cheats_open_slot(&cheats, &slot1, cheat_reset_spy, cheat_set_spy, NULL, NULL, 0, NULL);
	assert(applied_count == 0 && !bb_cheats_enabled(&cheats, 0));
	bb_cheats_close(&cheats);

	/* Slot 2 still has Fixture B ON untouched. */
	bb_cheats_open_slot(&cheats, &slot2, cheat_reset_spy, cheat_set_spy, NULL, NULL, 0, NULL);
	assert(applied_count == 1 && !strcmp(applied_codes[0], "3200009A 0004"));
	bb_cheats_close(&cheats);

	/* Corrupt Slot 1/Cheats on.ini: refuses to load or overwrite. */
	FILE *bad = fopen(BB_PROGRESS_ROOT "/Game Boy Advance/Route fixture [TAG]/Slot 1/Cheats on.ini", "wb");
	assert(bad && fputs("format=99\n", bad) >= 0 && !fclose(bad));
	bb_cheats_open_slot(&cheats, &slot1, cheat_reset_spy, cheat_set_spy, NULL, NULL, 0, NULL);
	assert(cheats.unavailable && !cheats.path && applied_count == 0);
	bb_cheats_close(&cheats);
	assert(!unlink(BB_PROGRESS_ROOT "/Game Boy Advance/Route fixture [TAG]/Slot 1/Cheats on.ini"));

	/* Notebook folder was never created by settings, controls or cheats. */
	assert(access(BB_PROGRESS_ROOT "/Game Boy Advance/Route fixture [TAG]/" BBP_NOTEBOOK_DIR, F_OK));
}

#if BB_PROGRESS_PATHS
/* The owner-state module is not linked here: the fixture folders record the name "Fixture" (bb_paths.h hook). */
bool bbp_recorded_save_name(const char *progress_dir, char *out, size_t cap)
{
 (void)progress_dir;
 return snprintf(out,cap,"Fixture")<(int)cap;
}
#endif
/* SessionEndsWithItsSaves: the session's end job, once the saves are written, ends
 * the session's reservation through the owner-state module (counted here). */
static unsigned saves_done;
void bbp_session_saves_done(void) { saves_done++; }
static const char *verified_folder;
static const char *route(const char *key)
{
 return strcmp(key,"fixture")?NULL:verified_folder;
}

static bool owner(const char *key, unsigned char *digest)
{
	if (strcmp(key, "fixture")) return false;
	memset(digest, 42, BB_STATE_OWNER_BYTES);
	return true;
}

/* The shared runner (Game Boy, NES) gives the save service its slot's own folder as the
 * state base and no progress-folder callback. Each slot's recovery history must still be its own generation's ring:
 * two slots, distinct postcards, the session of Slot 2 never lists Slot 1's. */
static void runner_slot_session(const char *folder, unsigned number, uint32_t generation, unsigned postcard, char ring[128])
{
	static const bb_system_t gb = {.id = "gb", .save = &ops};
	char slot[600], battery[640], error[128];
	snprintf(slot, sizeof slot, "%s/Slot %u", folder, number);
	snprintf(battery, sizeof battery, "%s/Game.sav", slot);
	assert(!mkdir(slot, 0700) || errno == EEXIST);
	assert(bbp_bind_playthrough(folder, number, generation));
	const bb_save_config save = {.system = &gb, .key = "GB3-RUNNERSLOTFIXTURE0123456789", .battery_path = battery,
		.history_key = "0123456789ABCDEF0123456789ABCDEF", .state_base = slot, .identity = 7};
	assert(bb_save_begin(&save, error, sizeof error));
	assert(bb_save_state(postcard, true) && bb_save_delete(postcard));   /* tossed: kept in the slot's history */
	assert(bb_save_end(false));
	bb_save_settle();
	const bbp_game game = {.system = "gb", .key = save.key, .history_key = save.history_key, .progress_dir = slot};
	assert(bbp_backup_key(ring, 128, &game) > 0);
	assert(bbp_bind_playthrough(NULL, 0, 0));
}

static void runner_slot_rings(void)
{
	const char folder[] = BB_PROGRESS_ROOT "/Game Boy/Runner fixture [GB-0001]";
	assert(!mkdir(BB_PROGRESS_ROOT "/Game Boy", 0700) && !mkdir(folder, 0700));
	char ring1[128], ring2[128];
	runner_slot_session(folder, 1, 1, 3, ring1);
	runner_slot_session(folder, 2, 7, 5, ring2);
	assert(!strcmp(ring1 + strlen(ring1) - 2, "-1") && !strcmp(ring2 + strlen(ring2) - 2, "-7"));
	hist_entry_t entries[8];
	unsigned deleted1 = 0, deleted2 = 0;
	for (int i = 0, n = history_list(ring1, false, entries, 8); i < n; i++) deleted1 += entries[i].kind == HIST_DELETE;
	for (int i = 0, n = history_list(ring2, false, entries, 8); i < n; i++) deleted2 += entries[i].kind == HIST_DELETE;
	assert(deleted1 == 1 && deleted2 == 1);   /* each slot's toss is in its own ring only */
	puts("SD paths: the shared runner's slot sessions keep their own recovery history (Slot 2 never lists Slot 1's)");
}

int main(void)
{
	const char folder[] = BB_PROGRESS_ROOT "/Game Boy Advance/Route fixture [TAG]";
	assert(!__real_mkdir("sdmc:", 0700) && !test_mkdir(BBP_PARENT_DIR, 0700) && !test_mkdir(BBP_ROOT, 0700));
	assert(!test_mkdir(BB_PROGRESS_ROOT, 0700));
	assert(!test_mkdir(BB_PROGRESS_ROOT "/Game Boy Advance", 0700) && !test_mkdir(folder, 0700));
	assert(!test_mkdir(BB_PROGRESS_ROOT "/Game Boy Advance/Route fixture [TAG]/Slot 1", 0700));
	bb_save_ops strong = ops;
	strong.state_magic = "BBSTATE1";
	strong.state_owner = owner;
	const bb_shell_ops shell={.progress_folder=route};
	const bb_system_t system = {.id = "gba", .save = &strong, .shell = &shell};
	const bb_content_id id = {.key = "fixture", .crc = 42};
	const bbp_game game = {.system = system.id, .key = id.key, .progress_dir = folder};
	settings_and_cheats(&game);
	char battery[512], base[512], error[128];
	bbp_path(battery, sizeof battery, BBP_BATTERY, &game, 0, NULL);
	bbp_path(base, sizeof base, BBP_STATE_BASE, &game, 0, NULL);
	const bb_save_config save = {.system = &system, .key = id.key, .battery_path = battery,
		.state_base = base, .identity = id.crc, .content_bytes = 65536};
	assert(bb_save_begin(&save, error, sizeof error));
	assert(bb_save_state(13, true) && bb_save_state(BB_SLOT_CONTINUE, true));
	assert(bb_save_slots_present() == ((1u << 13) | (1u << BB_SLOT_CONTINUE)));
	assert(!access(BB_PROGRESS_ROOT "/Game Boy Advance/Route fixture [TAG]/Slot 1/Postcard 11.state", F_OK));
	assert(bb_save_delete(13));
	assert(!bb_save_exists(13) && bb_save_deleted(false));
	char ring[128];
	assert(bbp_backup_key(ring, sizeof ring, &game) > 0);
	assert(!strcmp(ring, BBP_PROGRESS_BACKUPS_DIR "/gba-fixture-1"));
	hist_entry_t entry;
	assert(history_list(ring, false, &entry, 1) == 1 && entry.kind == HIST_DELETE);
	assert(access(BBP_BACKUPS_DIR "/gba-fixture", F_OK));
	unsigned done_before = saves_done;
	assert(bb_save_end(false));
	bb_save_settle();
	assert(saves_done == done_before + 1);   /* written: the reservation was given back by the end job itself */
	uint32_t saved = 0;
	assert(bb_save_continue_read_at(&system, &id, folder, &saved, NULL, NULL) && saved);
	unsigned char digest[BB_STATE_OWNER_BYTES];
	assert(owner(id.key, digest));
	assert(bb_save_continue_peek_at(&system, &id, folder, digest, 65536, NULL, NULL, NULL));
	digest[0]++;
	assert(!bb_save_continue_peek_at(&system, &id, folder, digest, 65536, NULL, NULL, NULL));
	assert(!bb_save_continue_read(&system, &id, NULL, NULL, NULL));
	const char primary[] = BB_PROGRESS_ROOT "/Game Boy Advance/Route fixture [TAG]/Slot 1/Continue.state";
	assert(!rename(primary, BB_PROGRESS_ROOT "/Game Boy Advance/Route fixture [TAG]/Slot 1/Continue.state.bak"));
	assert(bb_save_continue_read_at(&system, &id, folder, NULL, NULL, NULL));

	const char renamed[] = BB_PROGRESS_ROOT "/Game Boy Advance/Renamed [TAG]";
	assert(!rename(folder, renamed));
	verified_folder=renamed;
	strcpy(battery,"legacy.sav");
	strcpy(base,"legacy");
	assert(bb_save_begin(&save, error, sizeof error));
	assert(bb_save_deleted(true) && bb_save_exists(13));
	assert(bb_save_continue_read_at(&system, &id, renamed, NULL, NULL, NULL));
	assert(access("legacy.state13",F_OK)!=0);
	assert(bb_save_end(false));
	runner_slot_rings();
}
#else
static void prepare_card(const char *fixture)
{
	assert(!test_mkdir(fixture, 0700) && !chdir(fixture));
	assert(!__real_mkdir("sdmc:", 0700) && !test_mkdir("sdmc:/3ds", 0700) && !test_mkdir(APP_SD_ROOT, 0700));
}

static void ps1_ring(const char *tag, const char *name)
{
	prepare_card(tag);
	char path[512];
	assert(history_next(name, HIST_CARD_SESSION, ".srm", 1700000000, path, sizeof path));
	printf("%s.backups-first\t%s\n", tag, path);
	char *slash = strrchr(path, '/');
	assert(slash);
	*slash = 0;
	printf("%s.backups-dir\t%s\n", tag, path);
	assert(!chdir(".."));
}

static void cart_ring(const char *tag, const char *id, const char *key, bool override)
{
	prepare_card(tag);
	const bb_system_t system = { .id = id, .save = &ops };
	const bb_save_config save = {
		.system = &system, .key = key, .history_key = override ? key : NULL,
		.battery_path = "fixture.sav", .state_base = "fixture",
	};
	char error[128];
	assert(bb_save_begin(&save, error, sizeof error));
	assert(bb_save_state(0, true) && bb_save_delete(0));
	assert(bb_save_end(false));
	DIR *ring = opendir(HISTORY_BASE);
	assert(ring);
	unsigned groups = 0;
	for (struct dirent *entry; (entry = readdir(ring));) {
		if (entry->d_name[0] == '.') continue;
		printf("%s.backups-dir\t%s/%s\n", tag, HISTORY_BASE, entry->d_name);
		groups++;
	}
	assert(!closedir(ring) && groups == 1);
	assert(!chdir(".."));
}

int main(void)
{
	ps1_ring("ps1.single", "Crash Bandicoot");
	ps1_ring("ps1.multi", "Final Fantasy VII (Disc 1)");
	ps1_ring("ps1.clash", "Tekken 3 [SLUS00402]");
	cart_ring("gba", "gba", "gb3-0123456789ABCDEFGHJ", true);
	cart_ring("gba.zip", "gba", "gb4-0123456789ABCDEFGHK", true);
	cart_ring("gb", "gb", "GB3-ABCDEFGHIJKLMNOPQRSTUVWXYZ", false);
	cart_ring("gbc", "gb", "GB3-ZYXWVUTSRQPONMLKJIHGFEDCBA", false);
	cart_ring("nes", "nes", "NES-01234567", false);
}
#endif
