#define _GNU_SOURCE
#include "../common/sd_mkdir.h"
#include "../common/fat_card.h"
#include "bb_paths.h"
#include "bb_progress_owner.h"
#include "../../app/services/bb_owner_readers.h"
#include "bb_progress_files.h"
#include "bb_system.h"
#include "safefile.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <zlib.h>

static void expect(const bbp_game *game, bbp_kind kind, unsigned slot, const char *suffix, const char *name)
{
	char path[512], expected[512];
	snprintf(expected, sizeof expected, "%s/%s", game->progress_dir, name);
	int length = bbp_path(path, sizeof path, kind, game, slot, suffix);
	assert(length == (int)strlen(expected) && !strcmp(path, expected));
	assert(bbp_path(NULL, 0, kind, game, slot, suffix) == length);
}

static const bb_system_t mock_gba = {.id = "gba", .name = "Game Boy Advance"};
static const bb_system_t mock_gb = {.id = "gb", .name = "Game Boy / Color (beta)"};
static const bb_system_t mock_nes = {.id = "nes", .name = "Nintendo Entertainment System"};
static const bb_system_t mock_snes = {.id = "snes", .name = "Super Nintendo"};

const bb_system_t *bb_system_by_id(const char *id)
{
	if (!id) return NULL;
	if (!strcmp(id, "gba")) return &mock_gba;
	if (!strcmp(id, "gb")) return &mock_gb;
	if (!strcmp(id, "nes")) return &mock_nes;
	if (!strcmp(id, "snes")) return &mock_snes;
	return NULL;
}

static void game_paths(void)
{
	const bbp_game gba = {
		.system = "gba",
		.key = "BPEE",
		.progress_dir = BB_PROGRESS_ROOT "/Game Boy Advance/Emerald [BPEE-3A7F09C2]",
	};
	/* a folder that records no save name (none here): no save or clock path, never a guessed one */
	char none[512];
	assert(bbp_path(none, sizeof none, BBP_BATTERY, &gba, 0, NULL) < 0 && bbp_path(none, sizeof none, BBP_RTC, &gba, 0, NULL) < 0);
	expect(&gba, BBP_IDENTITY, 0, ".owner", "game.id");
	expect(&gba, BBP_PROFILE, 0, "controls", "Controls.ini");
	expect(&gba, BBP_CONFIG_GAME, 0, NULL, "Settings.ini");
	expect(&gba, BBP_POSTCARD, 14, ".thm", "Slot 1/Postcard 12.state.thm");
	expect(&gba, BBP_POSTCARD, BB_SLOT_CONTINUE, ".time", "Slot 1/Continue.state.time");
	expect(&gba, BBP_POSTCARD, BB_SLOT_UNDO, NULL, "Slot 1/Undo.state");
	expect(&gba, BBP_POSTCARD, BB_SLOT_QUICK, NULL, "Slot 1/Quick.state");
	expect(&gba, BBP_CHEATS, 0, NULL, "Cheats.cht");
	expect(&gba, BBP_CHEATS_ON, 0, NULL, "Slot 1/Cheats on.ini");
	expect(&gba, BBP_SLOTS_FILE, 0, NULL, "Slots.ini");
	expect(&gba, BBP_NOTEBOOK, 0, NULL, "Notebook");

	/* the recorded save name (the owner's 2026-12-04 choice): "<name>.sav", clock "<name>.rtc" beside it */
	const bbp_game named = {.system = "gba", .key = "BPEE", .save_name = "Pokemon Emerald",
		.progress_dir = BB_PROGRESS_ROOT "/Game Boy Advance/Pokemon Emerald [BPEE-3A7F09C2]"};

	/* Save Slots: the bound playthrough moves every per-slot file of that one folder, and only of that folder. */
	{
		const bbp_game other = {.system = "gb", .key = "TETRIS", .save_name = "Tetris",
			.progress_dir = BB_PROGRESS_ROOT "/Game Boy/Tetris [TETRIS-01]"};
		unsigned number;
		uint32_t generation;
		assert(!bbp_bound_playthrough(named.progress_dir, &number, &generation) && number == 1 && generation == 1);
		assert(bbp_bind_playthrough(named.progress_dir, 2, 7));
		assert(bbp_bound_playthrough(named.progress_dir, &number, &generation) && number == 2 && generation == 7);
		expect(&named, BBP_BATTERY, 0, NULL, "Slot 2/Pokemon Emerald.sav");
		expect(&named, BBP_RTC, 0, NULL, "Slot 2/Pokemon Emerald.rtc");
		expect(&named, BBP_CONTINUE, 0, ".thm", "Slot 2/Continue.state.thm");
		expect(&named, BBP_POSTCARD, 3, NULL, "Slot 2/Postcard 4.state");
		expect(&named, BBP_POSTCARD, BB_SLOT_UNDO, NULL, "Slot 2/Undo.state");
		expect(&named, BBP_CHEATS_ON, 0, NULL, "Slot 2/Cheats on.ini");
		expect(&named, BBP_STATE_BASE, 0, NULL, "Slot 2");
		expect(&named, BBP_CHEATS, 0, NULL, "Cheats.cht");         /* the game's, not the slot's */
		expect(&named, BBP_SLOTS_FILE, 0, NULL, "Slots.ini");
		expect(&named, BBP_NOTEBOOK, 0, NULL, "Notebook");
		char group1[512], group2[512], key[512];
		assert(bbp_path(group2, sizeof group2, BBP_BACKUP_GROUP, &named, 0, NULL) > 0);
		/* the running game's recovery history (bb_save's ring) is the bound slot's, never Slot 1's */
		assert(bbp_backup_key(key, sizeof key, &named) > 0 && !strcmp(key, group2) && !strcmp(key + strlen(key) - 2, "-7"));
		expect(&other, BBP_BATTERY, 0, NULL, "Slot 1/Tetris.sav");   /* another game: still Slot 1 */
		expect(&other, BBP_CONTINUE, 0, NULL, "Slot 1/Continue.state");
		const bbp_game prefix = {.system = "gba", .key = "BPEE", .save_name = "Pokemon Emerald",
			.progress_dir = BB_PROGRESS_ROOT "/Game Boy Advance/Pokemon Emerald [BPEE-3A7F09C2"};
		expect(&prefix, BBP_BATTERY, 0, NULL, "Slot 1/Pokemon Emerald.sav");   /* a prefix is another folder */
		assert(!bbp_bind_playthrough(named.progress_dir, 4, 7));   /* no Slot 4: unbinds, never a wrong slot */
		expect(&named, BBP_BATTERY, 0, NULL, "Slot 1/Pokemon Emerald.sav");
		assert(!bbp_bind_playthrough(named.progress_dir, 3, 0));   /* no generation: unbinds */
		expect(&named, BBP_CONTINUE, 0, NULL, "Slot 1/Continue.state");
		assert(bbp_bind_playthrough(named.progress_dir, 3, 9));
		expect(&named, BBP_CONTINUE, 0, NULL, "Slot 3/Continue.state");
		assert(bbp_bind_playthrough(NULL, 0, 0));
		expect(&named, BBP_BATTERY, 0, NULL, "Slot 1/Pokemon Emerald.sav");
		assert(bbp_path(group1, sizeof group1, BBP_BACKUP_GROUP, &named, 0, NULL) > 0 && strcmp(group1, group2));
		assert(bbp_backup_key(key, sizeof key, &named) > 0 && !strcmp(key, group1) && !strcmp(key + strlen(key) - 2, "-1"));
		assert(!bbp_bound_playthrough(named.progress_dir, &number, &generation) && number == 1 && generation == 1);
	}
	expect(&named, BBP_BATTERY, 0, NULL, "Slot 1/Pokemon Emerald.sav");
	expect(&named, BBP_RTC, 0, NULL, "Slot 1/Pokemon Emerald.rtc");
	expect(&named, BBP_POSTCARD, BB_SLOT_CONTINUE, NULL, "Slot 1/Continue.state");
	expect(&named, BBP_CHEATS_ON, 0, NULL, "Slot 1/Cheats on.ini");
	char path[512];
	assert(bbp_rtc_path(path, sizeof path, BB_PROGRESS_ROOT "/Game Boy Advance/Pokemon Emerald [BPEE-3A7F09C2]/Slot 1/Pokemon Emerald.sav"));
	assert(!strcmp(path, BB_PROGRESS_ROOT "/Game Boy Advance/Pokemon Emerald [BPEE-3A7F09C2]/Slot 1/Pokemon Emerald.rtc"));
	/* the clock is named like its save, whatever the name (a title ending in "Battery" included) */
	assert(bbp_rtc_path(path, sizeof path, BB_PROGRESS_ROOT "/Game Boy Advance/Super Battery [BPEE-3A7F09C2]/Slot 2/Super Battery.sav"));
	assert(!strcmp(path, BB_PROGRESS_ROOT "/Game Boy Advance/Super Battery [BPEE-3A7F09C2]/Slot 2/Super Battery.rtc"));
	const bbp_game battery_title = {.system = "gba", .key = "BPEE", .save_name = "Battery",
		.progress_dir = BB_PROGRESS_ROOT "/Game Boy Advance/Battery [BPEE-3A7F09C2]"};
	expect(&battery_title, BBP_RTC, 0, NULL, "Slot 1/Battery.rtc");
	assert(bbp_path(path, sizeof path, BBP_BACKUP_GROUP, &gba, 0, NULL) > 0);
	assert(!strcmp(path, BBP_PROGRESS_BACKUPS_DIR "/gba-BPEE-1"));
	bbp_playthrough selected = {&gba, 2, 87};
	assert(bbp_playthrough_path(path, sizeof path, BBP_POSTCARD, &selected, 14, ".thm") > 0);
	assert(strstr(path, "/Slot 2/Postcard 12.state.thm"));
	assert(bbp_playthrough_path(path, sizeof path, BBP_CHEATS_ON, &selected, 0, NULL) > 0);
	assert(strstr(path, "/Slot 2/Cheats on.ini"));
	assert(bbp_playthrough_path(path, sizeof path, BBP_BACKUP_GROUP, &selected, 0, NULL) > 0);
	assert(!strcmp(path, BBP_PROGRESS_BACKUPS_DIR "/gba-BPEE-87"));
	assert(bbp_playthrough_path(path, sizeof path, BBP_CHEATS, &selected, 0, NULL) < 0);
	assert(bbp_playthrough_path(path, sizeof path, BBP_SLOTS_FILE, &selected, 0, NULL) < 0);
	assert(bbp_playthrough_path(path, sizeof path, BBP_NOTEBOOK, &selected, 0, NULL) < 0);
	selected = (bbp_playthrough){BBP_LOOSE("Disc One"), 1, 0};
	assert(bbp_playthrough_path(path, sizeof path, BBP_BATTERY, &selected, 0, NULL) > 0);
	assert(!strcmp(path, BBP_SAVES_DIR "/Disc One.srm"));
	assert(bbp_playthrough_path(path, sizeof path, BBP_CHEATS_ON, &selected, 0, NULL) < 0 && !path[0]);
	selected.number = 2;
	assert(bbp_playthrough_path(path, sizeof path, BBP_CONTINUE, &selected, 0, NULL) < 0 && !path[0]);
	assert(bbp_path(path, sizeof path, BBP_POSTCARD, &gba, 99, NULL) < 0 && !path[0]);
	assert(bbp_path(path, sizeof path, BBP_IDENTITY, &gba, 0, "/foreign.id") < 0 && !path[0]);
	assert(bbp_path(path, sizeof path, BBP_CHEATS_ON, BBP_GAME("gb", "fixture"), 0, NULL) < 0 && !path[0]);
	assert(bbp_path(path, sizeof path, BBP_SLOTS_FILE, BBP_GAME("gb", "fixture"), 0, NULL) < 0 && !path[0]);
	assert(bbp_path(path, sizeof path, BBP_NOTEBOOK, BBP_GAME("gb", "fixture"), 0, NULL) < 0 && !path[0]);
	bbp_path(path, sizeof path, BBP_BATTERY, BBP_GAME("gb", "fixture"), 0, NULL);
	assert(!strcmp(path, BBP_SAVES_DIR "/gb/fixture.sav"));

	/* Global families: Drawings and Settings switch only when enabled by receipt. */
	bbp_families_use(false, false);
	assert(!strcmp(bbp_drawings_dir(), BBP_DOODLES_DIR));
	assert(!strcmp(bbp_board_file(), BBP_BOARD_FILE));
	assert(!strcmp(bbp_settings_dir(), BBP_CONFIG_DIR));
	assert(!strcmp(bbp_config_file(), BBP_CONFIG_FILE));
	assert(!strcmp(bbp_touch_side_marker(), BBP_UNIFIED_SIDE_MARKER));
	assert(!strcmp(bbp_touch_intro_marker(), BBP_TOUCH_INTRO_MARKER));
	bbp_path(path, sizeof path, BBP_CONFIG_SYSTEM, BBP_GAME("gba", NULL), 0, NULL);
	assert(!strcmp(path, BBP_CONFIG_DIR "/gba.ini"));
	bbp_path(path, sizeof path, BBP_PROFILE_SYSTEM, BBP_GAME("gb", NULL), 0, "settings");
	assert(!strcmp(path, BBP_CONFIG_DIR "/gb-settings.ini"));
	bbp_path(path, sizeof path, BBP_PROFILE_SYSTEM, BBP_GAME("gb", NULL), 0, "controls");
	assert(!strcmp(path, BBP_CONFIG_DIR "/gb-controls.ini"));
	bbp_path(path, sizeof path, BBP_FOLDER_CONFIG, BBP_GAME("gb", NULL), 0, NULL);
	assert(!strcmp(path, BBP_CONFIG_DIR));

	bbp_families_use(true, true);
	assert(!strcmp(bbp_drawings_dir(), BBP_DRAWINGS_NEW_DIR));
	assert(!strcmp(bbp_board_file(), BBP_DRAWINGS_NEW_DIR "/board.dat"));
	assert(!strcmp(bbp_settings_dir(), BBP_SETTINGS_NEW_DIR));
	assert(!strcmp(bbp_config_file(), BBP_SETTINGS_NEW_DIR "/BreadBox.ini"));
	assert(!strcmp(bbp_touch_side_marker(), BBP_SETTINGS_NEW_DIR "/touch-side-migrated-v2"));
	assert(!strcmp(bbp_touch_intro_marker(), BBP_SETTINGS_NEW_DIR "/touch-controls-seen-v2"));
	bbp_path(path, sizeof path, BBP_CONFIG_SYSTEM, BBP_GAME("gba", NULL), 0, NULL);
	assert(!strcmp(path, BBP_SETTINGS_NEW_DIR "/Game Boy Advance.ini"));
	bbp_path(path, sizeof path, BBP_PROFILE_SYSTEM, BBP_GAME("gba", NULL), 0, "controls");
	assert(!strcmp(path, BBP_SETTINGS_NEW_DIR "/Game Boy Advance Controls.ini"));
	bbp_path(path, sizeof path, BBP_PROFILE_SYSTEM, BBP_GAME("gb", NULL), 0, "settings");
	assert(!strcmp(path, BBP_SETTINGS_NEW_DIR "/Game Boy.ini"));
	bbp_path(path, sizeof path, BBP_PROFILE_SYSTEM, BBP_GAME("gb", NULL), 0, "controls");
	assert(!strcmp(path, BBP_SETTINGS_NEW_DIR "/Game Boy Controls.ini"));
	bbp_path(path, sizeof path, BBP_PROFILE_SYSTEM, BBP_GAME("nes", NULL), 0, "settings");
	assert(!strcmp(path, BBP_SETTINGS_NEW_DIR "/Nintendo Entertainment System.ini"));
	bbp_path(path, sizeof path, BBP_PROFILE_SYSTEM, BBP_GAME("snes", NULL), 0, "settings");
	assert(!strcmp(path, BBP_SETTINGS_NEW_DIR "/Super Nintendo.ini"));
	bbp_path(path, sizeof path, BBP_FOLDER_CONFIG, BBP_GAME("gb", NULL), 0, NULL);
	assert(!strcmp(path, BBP_SETTINGS_NEW_DIR));
	/* Unmoved GBA per-game settings still live in config/<key>.ini until that game moves. */
	bbp_path(path, sizeof path, BBP_CONFIG_GAME, BBP_GAME("gba", "gb3-abcd"), 0, NULL);
	assert(!strcmp(path, BBP_CONFIG_DIR "/gb3-abcd.ini"));
	bbp_families_use(false, false);
}

static bool fail_listing;
static ino_t fail_dir_inode;
struct dirent *__real_readdir(DIR *);
struct dirent *__wrap_readdir(DIR *dir)
{
	struct stat info;
	if (fail_listing || (fail_dir_inode && !fstat(dirfd(dir), &info) && info.st_ino == fail_dir_inode)) {
		errno = EIO;
		return NULL;
	}
	return __real_readdir(dir);
}

static bbp_owner_result verify_owner(const char *path, void *context)
{
	const char *expected = context;
	char owner[32];
	FILE *f = fopen(path, "rb");
	if (!f) return BBP_OWNER_UNREADABLE;
	size_t length = fread(owner, 1, sizeof owner, f);
	bool complete = feof(f) && !ferror(f) && length;
	if (fclose(f) || !complete) return BBP_OWNER_UNREADABLE;
	return length == strlen(expected) && !memcmp(owner, expected, length) ? BBP_OWNER_MATCH : BBP_OWNER_OTHER;
}

static void owner_file(const char *path, const char *owner)
{
	FILE *f = fopen(path, "wb");
	assert(f && fputs(owner, f) >= 0 && !fclose(f));
}

static void write_cartridge_record(const char *path, const void *record, size_t bytes)
{
	FILE *file = fopen(path, "wb");
	assert(file && fwrite(record, 1, bytes, file) == bytes && !fclose(file));
}

static void cartridge_records(void)
{
	const char path[] = BBP_ROOT "/cartridge-record";
	struct {
		char marker[BBP_OWNER_MARKER_BYTES];
		unsigned char id[BBP_OWNER_ID_BYTES];
		uint32_t crc;
	} expected = {.id = {42}}, saved;
	memcpy(expected.marker, "BBTEST01", BBP_OWNER_MARKER_BYTES);   /* the marker fills the field: no NUL fits */
	expected.crc = crc32(0, expected.id, sizeof expected.id);
	for (unsigned marker = 0; marker <= BBP_OWNER_MARKER_BYTES; marker += BBP_OWNER_MARKER_BYTES) {
		bbp_cartridge_owner owner = {marker ? (const void *)&expected : expected.id, marker};
		size_t bytes = marker + sizeof saved.id + sizeof saved.crc;
		assert(bbp_verify_cartridge_owner(path, &owner) == BBP_OWNER_MISSING);
		saved = expected;
		unsigned char *first = marker ? (unsigned char *)&saved : saved.id;
		write_cartridge_record(path, first, bytes);
		assert(bbp_verify_cartridge_owner(path, &owner) == BBP_OWNER_MATCH);
		saved.id[0]++;
		write_cartridge_record(path, first, bytes);
		assert(bbp_verify_cartridge_owner(path, &owner) == BBP_OWNER_UNREADABLE);
		saved.crc = crc32(0, saved.id, sizeof saved.id);
		write_cartridge_record(path, first, bytes);
		assert(bbp_verify_cartridge_owner(path, &owner) == BBP_OWNER_OTHER);
		FILE *file = fopen(path, "ab");
		assert(file && fputc(0, file) == 0 && !fclose(file));
		assert(bbp_verify_cartridge_owner(path, &owner) == BBP_OWNER_UNREADABLE);
		if (marker) {
			saved.marker[0]++;
			write_cartridge_record(path, first, bytes);
			assert(bbp_verify_cartridge_owner(path, &owner) == BBP_OWNER_UNREADABLE);
		}
		assert(!unlink(path));
	}
}

static bbp_scan_result stop_at_probe(const char *name, bbp_scan_type type, uint64_t size, void *data)
{
	(void)data;
	if (strcmp(name, "probe")) return BBP_SCAN_COMPLETE;
	assert(type != BBP_SCAN_DIRECTORY && size == 0);
	return BBP_SCAN_STOPPED;
}

static void directory_listing(void)
{
	const char path[] = BBP_ROOT "/directory fixture";
	bool opened = true;
	assert(bbp_scan_directory(path, stop_at_probe, NULL, 32, &opened) == BBP_SCAN_COMPLETE && !opened);
	assert(!test_mkdir(path, 0700));
	assert(bbp_scan_directory(path, stop_at_probe, NULL, 32, &opened) == BBP_SCAN_COMPLETE && opened);
	owner_file(BBP_ROOT "/directory fixture/probe", "present");
	assert(bbp_scan_directory(path, stop_at_probe, NULL, 32, &opened) == BBP_SCAN_STOPPED && opened);
	fail_listing = true;
	assert(bbp_scan_directory(path, stop_at_probe, NULL, 32, &opened) == BBP_SCAN_UNREADABLE && opened);
	fail_listing = false;
}

static void folder_lookup(void)
{
	const char *system = "Game Boy Advance", *tag = "BPEE-3A7F09C2";
	const char *renamed = BB_PROGRESS_ROOT "/Game Boy Advance/My Emerald [bpee-3a7f09c2]";
	const char *duplicate = BB_PROGRESS_ROOT "/Game Boy Advance/Other Emerald [BPEE-3A7F09C2]";
	char id[] = "full-digest-for-this-cartridge";
	char out[512];
	assert(bbp_find_game_folder(out, sizeof out, system, tag, verify_owner, id) == BBP_FOLDER_ABSENT && !out[0]);
	assert(!test_mkdir(renamed, 0700));
	assert(bbp_find_game_folder(out, sizeof out, system, tag, verify_owner, id) == BBP_FOLDER_UNREADABLE && !out[0]);
	owner_file(BB_PROGRESS_ROOT "/Game Boy Advance/My Emerald [bpee-3a7f09c2]/game.id", id);
	/* the owner matches without its Slot 1: found, so the route recovers it and holds it if the shape stays wrong */
	assert(bbp_find_game_folder(out, sizeof out, system, tag, verify_owner, id) == BBP_FOLDER_FOUND);
	assert(!test_mkdir(BB_PROGRESS_ROOT "/Game Boy Advance/My Emerald [bpee-3a7f09c2]/Slot 1", 0700));
	assert(bbp_find_game_folder(out, sizeof out, system, tag, verify_owner, id) == BBP_FOLDER_FOUND);
	assert(!strcmp(out, renamed));

	assert(!test_mkdir(duplicate, 0700));
	const char *other_id = BB_PROGRESS_ROOT "/Game Boy Advance/Other Emerald [BPEE-3A7F09C2]/game.id";
	owner_file(other_id, "another-full-digest");
	assert(bbp_find_game_folder(out, sizeof out, system, tag, verify_owner, id) == BBP_FOLDER_FOUND);
	assert(!strcmp(out, renamed));
	owner_file(other_id, id);
	assert(bbp_find_game_folder(out, sizeof out, system, tag, verify_owner, id) == BBP_FOLDER_UNREADABLE && !out[0]);
	assert(!unlink(other_id) && !rmdir(duplicate));

	fail_listing = true;
	assert(bbp_find_game_folder(out, sizeof out, system, tag, verify_owner, id) == BBP_FOLDER_UNREADABLE && !out[0]);
	fail_listing = false;
	assert(bbp_find_game_folder(out, 1, system, tag, verify_owner, id) == BBP_FOLDER_UNREADABLE && !out[0]);
}

static void legacy_progress(void)
{
	const bbp_game aliases[] = {
		{.system = "gb", .key = "GB3-0123", .save_dir = "sdmc:/external"},
		{.system = "gb", .key = "GB-4567", .save_dir = "sdmc:/external"},
	};
	assert(bbp_legacy_progress(aliases, 2) == BBP_LEGACY_CLEAR);
	assert(!test_mkdir(BBP_SAVES_DIR, 0700) && !test_mkdir(BBP_OLD_SAVES("gb"), 0700));
	assert(!test_mkdir(BBP_STATES_DIR, 0700) && !test_mkdir(BBP_OLD_STATES("gb"), 0700));
	assert(!test_mkdir(BBP_GAMES_DIR, 0700) && !test_mkdir(BBP_OLD_GAMES("gb"), 0700));
	assert(!test_mkdir(BBP_CHEATS_DIR, 0700) && !test_mkdir(BBP_OLD_CHEATS("gb"), 0700));
	assert(!test_mkdir(BBP_CONFIG_DIR, 0700) && !test_mkdir(BBP_BACKUPS_DIR, 0700));
	assert(!test_mkdir("sdmc:/external", 0700));

	owner_file(BBP_OLD_SAVES("gb") "/GB3-01230.sav.bak", "different game");
	owner_file(BBP_OLD_GAMES("gb") "/GB-45670-controls.ini", "different game");
	assert(bbp_legacy_progress(aliases, 2) == BBP_LEGACY_CLEAR);
	const char *const files[] = {
		BBP_OLD_SAVES("gb") "/gb3-0123.sav.bak",
		BBP_OLD_SAVES("gb") "/GB3-0123.sav.tmp",
		BBP_OLD_SAVES("gb") "/GB3-0123.rtc.rep",
		BBP_OLD_SAVES("gb") "/GB3-0123.sav.bad2",
		BBP_OLD_SAVES("gb") "/GB3-0123.owner",
		"sdmc:/external/GB3-0123.sav",
		BBP_OLD_STATES("gb") "/GB3-0123.state10.time.tmp",
		BBP_OLD_GAMES("gb") "/GB-4567-controls.ini.bak",
		BBP_CONFIG_DIR "/GB-4567.ini",
		BBP_OLD_CHEATS("gb") "/GB3-0123.cht",
	};
	for (unsigned i = 0; i < sizeof files / sizeof *files; ++i) {
		owner_file(files[i], "preserve the old family");
		assert(bbp_legacy_progress(aliases, 2) == BBP_LEGACY_PRESENT);
		assert(!unlink(files[i]));
	}
	const char *const dirs[] = {
		BBP_OLD_STATES("gb") "/GB3-0123.state3.toss-journal",
		BBP_BACKUPS_DIR "/gb-GB3-0123",
	};
	for (unsigned i = 0; i < sizeof dirs / sizeof *dirs; ++i) {
		assert(!test_mkdir(dirs[i], 0700));
		assert(bbp_legacy_progress(aliases, 2) == BBP_LEGACY_PRESENT);
		assert(!rmdir(dirs[i]));
	}
	assert(bbp_legacy_progress(aliases, 2) == BBP_LEGACY_CLEAR);
	fail_listing = true;
	assert(bbp_legacy_progress(aliases, 2) == BBP_LEGACY_UNREADABLE);
	fail_listing = false;
	assert(!rmdir(BBP_OLD_STATES("gb")));
	owner_file(BBP_OLD_STATES("gb"), "file in place of a folder");
	assert(bbp_legacy_progress(aliases, 2) == BBP_LEGACY_UNREADABLE);

	const bbp_game nes[] = {
		{.system = "nes", .key = "NES-CART-0123"},
		{.system = "nes", .key = "NES-4567"},
	};
	assert(!test_mkdir(BBP_OLD_SAVES("nes"), 0700));
	const char *old_nes = BBP_OLD_SAVES("nes") "/NES-4567.sav.bak";
	owner_file(old_nes, "save from the previous key");
	assert(bbp_legacy_progress(nes, 2) == BBP_LEGACY_PRESENT);
	assert(!unlink(old_nes));
	assert(bbp_legacy_progress(nes, 2) == BBP_LEGACY_CLEAR);

	assert(bbp_legacy_progress(BBP_LOOSE("CAPCOM~1"), 1) == BBP_LEGACY_UNREADABLE);
	assert(bbp_legacy_progress(BBP_LOOSE("ファイナル"), 1) == BBP_LEGACY_UNREADABLE);
}

static void state_slot_listing(void)
{
	const char base[] = BB_PROGRESS_ROOT "/Game Boy Advance/State fixture [F1]/Slot 1";
	assert(!test_mkdir(BB_PROGRESS_ROOT "/Game Boy Advance/State fixture [F1]", 0700));
	assert(!test_mkdir(base, 0700) && bbp_new_state_base(base));
	char path[512];
	assert(bbp_shared_state_path(path, sizeof path, base, 13, ".bak") > 0);
	assert(!strcmp(path, BB_PROGRESS_ROOT "/Game Boy Advance/State fixture [F1]/Slot 1/Postcard 11.state.bak"));
	owner_file(path, "numbered backup");
	assert(bbp_shared_state_path(path, sizeof path, base, 14, ".tmp") > 0);
	owner_file(path, "numbered stage");
	assert(bbp_shared_state_path(path, sizeof path, base, BB_SLOT_CONTINUE, ".tmp") > 0);
	owner_file(path, "continue stage");
	assert(bbp_shared_state_path(path, sizeof path, base, BB_SLOT_QUICK, ".bak") > 0);
	owner_file(path, "quick state backup");
	assert(bbp_shared_state_path(path, sizeof path, base, BB_SLOT_UNDO, ".time") > 0);
	owner_file(path, "sidecar only");
	owner_file(BB_PROGRESS_ROOT "/Game Boy Advance/State fixture [F1]/Slot 1/Postcard 01.state", "invalid slot");
	owner_file(BB_PROGRESS_ROOT "/Game Boy Advance/State fixture [F1]/Slot 1/Continue.state.bak.tmp", "invalid companion");
	bbp_shared_state_path(path, sizeof path, "sdmc:/external/fixture", BB_SLOT_CONTINUE, ".thm");
	assert(!strcmp(path, "sdmc:/external/fixture.state10.thm"));

	uint32_t present, recovery;
	assert(bbp_scan_state_slots(base, &present, &recovery));
	assert(present == ((1u<<13) | (1u<<14) | (1u<<BB_SLOT_QUICK)));
	assert(recovery == (1u<<BB_SLOT_CONTINUE));
	assert(!test_mkdir(BBP_ROOT "/state-listing", 0700));
	owner_file(BBP_ROOT "/state-listing/fIXTURE.state13.BAK", "numbered backup");
	owner_file(BBP_ROOT "/state-listing/Fixture.state10.tmp", "continue stage");
	owner_file(BBP_ROOT "/state-listing/Fixture.state01", "invalid slot");
	owner_file(BBP_ROOT "/state-listing/Fixture.state130", "invalid slot");
	assert(bbp_scan_state_slots(BBP_ROOT "/state-listing/Fixture", &present, &recovery));
	assert(present == (1u<<13) && recovery == (1u<<BB_SLOT_CONTINUE));
	fail_listing = true;
	assert(!bbp_scan_state_slots(base, &present, &recovery));
	assert(!bbp_scan_state_slots(BBP_ROOT "/state-listing/Fixture", &present, &recovery));
	fail_listing = false;
}

enum publish_fault { NORMAL, COLLIDE, CUT_BEFORE, CUT_AFTER };
static enum publish_fault fault;
static bool stage_collision;
static char occupied_stage[512];
int __real_renameat2(int, const char *, int, const char *, unsigned);

int __wrap_mkdir(const char *path, mode_t mode)
{
	if (stage_collision && strstr(path, "/.new-game-")) {
		stage_collision = false;
		int length = snprintf(occupied_stage, sizeof occupied_stage, "%s/game.id", path);
		assert(length > 0 && (size_t)length < sizeof occupied_stage);
		assert(!__real_mkdir(path, 0700));
		owner_file(occupied_stage, "untouched");
	}
	return test_sd_mkdir(path, mode);
}

int __wrap_renameat2(int from, const char *stage, int to, const char *path, unsigned flags)
{
	assert(flags == RENAME_NOREPLACE);
	bool install = !strstr(path, "/.");   /* the rename that puts a game folder in place (not fences, not builds) */
	if (install && fault == COLLIDE) assert(!test_mkdir(path, 0700));
	if (install && fault == CUT_BEFORE) _exit(42);
	int result = __real_renameat2(from, stage, to, path, flags);
	if (install && !result && fault == CUT_AFTER) _exit(42);
	return result;
}

typedef struct {
	bbp_legacy_result result;
	unsigned calls;
} legacy_proof;

static bbp_legacy_result verify_legacy(void *context)
{
	legacy_proof *proof = context;
	++proof->calls;
	return proof->result;
}

static bool claim(char path[512], const char *tag, const char *title, char *record)
{
	const bbp_folder_owner owner = {
		.system_folder = "Game Boy Advance", .title = title, .tag = tag,
		.owner_record = record, .owner_bytes = strlen(record), .verify = verify_owner, .context = record,
	};
	legacy_proof proof = {.result = BBP_LEGACY_CLEAR};
	return bbp_route_game_folder(path, 512, &owner, verify_legacy, &proof, true) == BBP_ROUTE_NEW;
}

static unsigned publish_calls;
static int publish_then_cancel(char *out, size_t cap, const bbp_folder_owner *owner)
{
	++publish_calls;
	assert(owner->lease && !owner->fill);
	assert(bbp_publish_game_folder(out, cap, owner));
	return -1;
}

static void canceled_folder_launch(void)
{
	char record[] = "owner who canceled first start";
	const bbp_folder_owner owner = {
		.system_folder = "Game Boy Advance", .title = "Canceled", .tag = "Canceled",
		.owner_record = record, .owner_bytes = strlen(record), .verify = verify_owner,
		.context = record, .launch_publish = publish_then_cancel,
	};
	char path[512];
	legacy_proof proof = {.result = BBP_LEGACY_UNREADABLE};
	assert(bbp_route_game_folder(path, sizeof path, &owner, verify_legacy, &proof, true) == BBP_ROUTE_BLOCKED);
	assert(!publish_calls && !bbp_route_declined());
	proof.result = BBP_LEGACY_CLEAR;
	assert(bbp_route_game_folder(path, sizeof path, &owner, verify_legacy, &proof, true) == BBP_ROUTE_BLOCKED);
	assert(publish_calls == 1 && !path[0] && bbp_route_declined());
	assert(bbp_route_game_folder(path, sizeof path, &owner, verify_legacy, &proof, true) == BBP_ROUTE_NEW);
	assert(publish_calls == 1 && path[0] && !bbp_route_declined());
	bbp_session_end();
}

static void folder_publication(void)
{
	const char *system = "Game Boy Advance";
	char path[512], first[512], contender[512];
	char owner[] = "first full owner", different[] = "other full owner";
	assert(bbp_find_game_folder(path, sizeof path, system, "BPEE-ABCDEF01", verify_owner, owner)
		== BBP_FOLDER_ABSENT && !path[0]);
	assert(claim(first, "BPEE-ABCDEF01", "Same title", owner));
	assert(claim(path, "BPEE-ABCDEF01", "New title", owner) && !strcmp(first, path));
	assert(claim(path, "BPEE-ABCDEF01", "Same title", different) && strcmp(first, path));
	assert(bbp_find_game_folder(path, sizeof path, system, "BPEE-ABCDEF01", verify_owner, owner)
		== BBP_FOLDER_FOUND && !strcmp(first, path));
	const bbp_folder_owner bad = {
		.system_folder = system, .title = "Inconsistent", .tag = "Bad-owner",
		.owner_record = owner, .owner_bytes = strlen(owner), .verify = verify_owner, .context = different,
	};
	legacy_proof proof = {.result = BBP_LEGACY_CLEAR};
	assert(bbp_route_game_folder(path, sizeof path, &bad, verify_legacy, &proof, true) == BBP_ROUTE_BLOCKED);
	assert(bbp_find_game_folder(path, sizeof path, system, "Bad-owner", verify_owner, owner)
		== BBP_FOLDER_ABSENT);

	bbp_folder_owner old = bad;
	old.title = "Other title";
	old.tag = "Route";
	old.context = owner;
	proof = (legacy_proof){.result = BBP_LEGACY_UNREADABLE};
	assert(bbp_route_game_folder(path, sizeof path, &old, verify_legacy, &proof, false) == BBP_ROUTE_LEGACY);
	assert(proof.calls == 0 && !path[0]);
	assert(bbp_route_game_folder(path, sizeof path, &old, verify_legacy, &proof, true) == BBP_ROUTE_BLOCKED);
	assert(proof.calls == 1);
	assert(!path[0] && bbp_find_game_folder(path, sizeof path, system, "Route", verify_owner, owner)
		== BBP_FOLDER_ABSENT);
	proof.result = BBP_LEGACY_PRESENT;
	assert(bbp_route_game_folder(path, sizeof path, &old, verify_legacy, &proof, true) == BBP_ROUTE_LEGACY);
	proof.result = BBP_LEGACY_CLEAR;
	assert(bbp_route_game_folder(path, sizeof path, &old, verify_legacy, &proof, true) == BBP_ROUTE_NEW);
	proof.result = BBP_LEGACY_PRESENT;
	assert(bbp_route_game_folder(path, sizeof path, &old, verify_legacy, &proof, true) == BBP_ROUTE_BLOCKED && !path[0]);
	proof = (legacy_proof){.result = BBP_LEGACY_CLEAR};
	assert(bbp_route_game_folder(path, sizeof path, &old, verify_legacy, &proof, false) == BBP_ROUTE_NEW);
	assert(proof.calls == 1);

	fault = COLLIDE;
	assert(!claim(path, "Race", "Race", owner) && !path[0]);
	fault = NORMAL;
	assert(bbp_game_folder_path(contender, sizeof contender, system, "Race", "Race"));
	assert(!rmdir(contender)); /* the competing directory was preserved */
	assert(claim(path, "Race", "Race", owner) && !strcmp(path, contender));

	for (unsigned i = 0; i < 2; i++) {
		const char *tag = i ? "Cut-after" : "Cut-before";
		pid_t child = fork();
		assert(child >= 0);
		if (!child) {
			fault = i ? CUT_AFTER : CUT_BEFORE;
			(void)claim(path, tag, "Interrupted", owner);
			_exit(1);
		}
		int status;
		assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 42);
		assert(bbp_find_game_folder(path, sizeof path, system, tag, verify_owner, owner)
			== (i ? BBP_FOLDER_FOUND : BBP_FOLDER_ABSENT));
		if (i) strcpy(first, path);
		assert(claim(path, tag, "Interrupted", owner));
		if (i) assert(!strcmp(first, path));
	}
}

static const char *late_progress;
static int publish_with_late_progress(char *out, size_t cap, const bbp_folder_owner *owner)
{
	owner_file(late_progress, "kept at publication");
	return bbp_publish_game_folder(out, cap, owner);
}

static void ownerless_cartridge_tree(const char *system, unsigned seed)
{
	struct {
		unsigned char digest[BBP_OWNER_ID_BYTES];
		uint32_t crc;
	} record = {{seed}, 0}, foreign = {{seed + 1}, 0};
	record.crc = crc32(0, record.digest, sizeof record.digest);
	foreign.crc = crc32(0, foreign.digest, sizeof foreign.digest);
	bbp_cartridge_owner cartridge = {&record, 0};
	bbp_folder_owner owner = {
		.system_folder = system, .title = "Original title", .tag = "Ownerless",
		.owner_record = &record, .owner_bytes = sizeof record,
		.verify = bbp_verify_cartridge_owner, .context = &cartridge,
	};
	char root[512], out[512], slot[600], nested[620], file[660], id[600], parent[512];
	assert(bbp_game_folder_path(root, sizeof root, system, "Renamed folder", owner.tag));
	snprintf(parent, sizeof parent, "%s/%s", BB_PROGRESS_ROOT, system);
	assert(!test_mkdir(parent, 0700) || errno == EEXIST);
	assert(!test_mkdir(root, 0700));
	snprintf(slot, sizeof slot, "%s/Slot 1", root);
	snprintf(nested, sizeof nested, "%s/Deeper", slot);
	assert(!test_mkdir(slot, 0700) && !test_mkdir(nested, 0700));
	snprintf(file, sizeof file, "%s/Unknown file", nested);
	snprintf(id, sizeof id, "%s/game.id", root);
	legacy_proof proof = {.result = BBP_LEGACY_CLEAR};

	assert(bbp_route_game_folder(out, sizeof out, &owner, verify_legacy, &proof, false) == BBP_ROUTE_LEGACY);
	assert(!access(nested, F_OK) && access(id, F_OK));
	owner_file(file, "keep this file");
	assert(bbp_route_game_folder(out, sizeof out, &owner, verify_legacy, &proof, true) == BBP_ROUTE_BLOCKED);
	assert(safe_verify(file, "keep this file", 14) && access(id, F_OK));
	assert(!unlink(file));
	struct stat info;
	assert(!stat(nested, &info));
	fail_dir_inode = info.st_ino;
	assert(bbp_route_game_folder(out, sizeof out, &owner, verify_legacy, &proof, true) == BBP_ROUTE_BLOCKED);
	fail_dir_inode = 0;
	assert(!access(nested, F_OK) && access(id, F_OK));
	late_progress = file;
	owner.launch_publish = publish_with_late_progress;
	assert(bbp_route_game_folder(out, sizeof out, &owner, verify_legacy, &proof, true) == BBP_ROUTE_BLOCKED);
	assert(safe_verify(file, "kept at publication", 19) && access(id, F_OK));
	assert(!unlink(file));
	owner.launch_publish = NULL;
	assert(bbp_route_game_folder(out, sizeof out, &owner, verify_legacy, &proof, true) == BBP_ROUTE_NEW);
	assert(!strcmp(out, root) && safe_verify(id, &record, sizeof record));
	bbp_session_end();

	write_cartridge_record(id, (const unsigned char *)&foreign, sizeof foreign);
	assert(bbp_route_game_folder(out, sizeof out, &owner, verify_legacy, &proof, true) == BBP_ROUTE_NEW);
	assert(strcmp(out, root) && safe_verify(id, &foreign, sizeof foreign));
	bbp_session_end();
}

void log_printf(const char *fmt, ...) { (void)fmt; }   /* the route logs a launch whose first move did not happen */

int main(void)
{
	char path[512];
	assert(bbp_game_folder_path(path, sizeof path, "PlayStation", "  Crash /\\ Bandicoot... ", "SCUS-94900"));
	assert(!strcmp(path, BB_PROGRESS_ROOT "/PlayStation/Crash Bandicoot [SCUS-94900]"));
	assert(bbp_game_folder_path(path, sizeof path, "Game Boy Color", "ポケットモンスター", "DTXE-01234567"));
	assert(!strcmp(path, BB_PROGRESS_ROOT "/Game Boy Color/[DTXE-01234567]"));
	assert(bbp_game_folder_path(path, sizeof path, "Game Boy Advance", "Pokemon: Emerald", "BPEE-3A7F09C2"));
	assert(!strcmp(path, BB_PROGRESS_ROOT "/Game Boy Advance/Pokemon Emerald [BPEE-3A7F09C2]"));

	char long_title[512];
	memset(long_title, 'A', sizeof long_title - 1);
	long_title[sizeof long_title - 1] = 0;
	assert(bbp_game_folder_path(path, sizeof path, "PlayStation", long_title, "SCUS-94900"));
	const char *leaf = strrchr(path, '/') + 1;
	assert(strlen(leaf) == 100 && !strcmp(leaf + 87, " [SCUS-94900]"));
	assert(!bbp_game_folder_path(path, 4, "PlayStation", long_title, "SCUS-94900") && !path[0]);
	assert(!bbp_game_folder_path(path, sizeof path, "PlayStation", "Crash", "..") && !path[0]);
	assert(!bbp_game_folder_path(path, sizeof path, "../PlayStation", "Crash", "SCUS-94900") && !path[0]);
	assert(!strcmp(BB_PROGRESS_ROOT, "sdmc:/3ds/BreadBox/Saves"));
	game_paths();
	assert(!__real_mkdir("sdmc:", 0700) && !test_mkdir(BBP_PARENT_DIR, 0700) && !test_mkdir(BBP_ROOT, 0700));
	directory_listing();
	cartridge_records();
	folder_publication();
	ownerless_cartridge_tree("Game Boy Advance", 10);
	ownerless_cartridge_tree("Game Boy", 20);
	ownerless_cartridge_tree("Nintendo Entertainment System", 30);
	canceled_folder_launch();
	folder_lookup();
	legacy_progress();
	state_slot_listing();
	puts("SD paths: experimental folders preserve owners, legacy progress and postcard slots tag");
}
