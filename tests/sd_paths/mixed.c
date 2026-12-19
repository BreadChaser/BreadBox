/* One card read by both layouts. The fixtures use the recorded loose paths
 * from the released layout, with distinct bytes in the experimental folder. */
#include "../common/sd_mkdir.h"
#include "../common/fat_card.h"
#include "../common/save_name.h"
#include "bb_paths.h"
#include "safefile.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const safe_format_t bytes = {.size = 4};
static const struct {
	bbp_kind kind;
	unsigned slot;
	const char *suffix, *path;
} playstation[] = {
	{BBP_BATTERY, 0, NULL, BBP_SAVES_DIR "/Same Game.srm"},
	{BBP_IDENTITY, 0, ".id", BBP_SAVES_DIR "/Same Game.id"},
	{BBP_POSTCARD, 2, NULL, BBP_STATES_DIR "/Same Game.st2"},
	{BBP_POSTCARD, 2, ".thm", BBP_STATES_DIR "/Same Game.st2.thm"},
	{BBP_CONTINUE, 0, NULL, BBP_STATES_DIR "/Same Game.sta"},
	{BBP_GAME_SETTINGS, 0, NULL, BBP_GAMES_DIR "/Same Game.ini"},
	{BBP_CHEATS, 0, ".cht", BBP_CHEATS_DIR "/Same Game.cht"},
};
static const char cart_legacy[] = BBP_SAVES_DIR "/gb/existing.sav";
static const char poison[] = BB_PROGRESS_ROOT "/Game Boy/New Game [TEST]/Slot 1/Continue.state";

static void check_family(const bbp_game *game, bool write)
{
	for (unsigned i = 0; i < sizeof playstation / sizeof *playstation; ++i) {
		char path[512], bak[SAFE_PATH_CAP];
		int length = bbp_path(path, sizeof path, playstation[i].kind, game,
			playstation[i].slot, playstation[i].suffix);
		assert(length > 0 && length < (int)sizeof path && !strcmp(path, playstation[i].path));
		if (write) {
			assert(safe_write(path, &bytes, "old1", true));
			assert(safe_write(path, &bytes, "new1", true));
		}
		assert(safe_verify(playstation[i].path, "new1", 4));
		assert(safe_candidate_path(bak, playstation[i].path, SAFE_BACKUP));
		assert(safe_verify(bak, "old1", 4));
	}
	char path[512], group[512];
	assert(bbp_path(path, sizeof path, BBP_BACKUP_GROUP, game, 0, NULL) > 0);
	assert(!strcmp(path, BBP_BACKUPS_DIR "/Same Game"));
	assert(bbp_backup_key(group, sizeof group, game) > 0 && !strcmp(group, "Same Game"));
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
static const char folder[] = BB_PROGRESS_ROOT "/Game Boy/New Game [TEST]";

static void write_mixed_card(void)
{
	assert(!__real_mkdir("sdmc:", 0700));
	const char *const parents[] = {BBP_PARENT_DIR, BBP_ROOT, BBP_SAVES_DIR};
	for (unsigned i = 0; i < sizeof parents / sizeof *parents; ++i)
		assert(!test_mkdir(parents[i], 0700));
	/* On a case-sensitive fixture, emulate FAT's case alias with one physical directory; on a case-insensitive one
	 * (tools/build/host-tests-fat.sh) the two names already are one folder. */
	struct stat alias;
	if (stat(BB_PROGRESS_ROOT, &alias)) assert(!symlink("saves", BB_PROGRESS_ROOT));
	assert(!test_mkdir(BB_PROGRESS_ROOT "/Game Boy", 0700) && !test_mkdir(folder, 0700));
	assert(!test_mkdir(BB_PROGRESS_ROOT "/Game Boy/New Game [TEST]/Slot 1", 0700));
	/* A same-named cartridge or a corrupted path hint cannot send loose
	 * PlayStation readers, writers, or a history lookup to the new tree. */
	const bbp_game loose = {.key = "Same Game", .progress_dir = folder, .save_dir = folder,
		.history_key = BBP_PROGRESS_BACKUPS_DIR "/foreign"};
	for (bbp_kind kind = BBP_FOLDER_SAVES; kind <= BBP_FOLDER_CHEATS; ++kind)
		assert(bbp_make_folders(kind, &loose, true));
	assert(safe_write(poison, &bytes, "cart", true));
	check_family(&loose, true);
	assert(safe_verify(BB_PROGRESS_ROOT "/Same Game.srm", "new1", 4));
	assert(safe_verify(poison, "cart", 4));
	assert(access(BB_PROGRESS_ROOT "/PlayStation", F_OK));
	assert(access(BB_PROGRESS_ROOT "/Game Boy/New Game [TEST]/Slot 1/New Game.sav", F_OK));

	const bbp_game previous = {.system = "gb", .key = "existing"};
	assert(bbp_make_folders(BBP_FOLDER_SAVES, &previous, true));
	assert(safe_write(cart_legacy, &bytes, "same", true));
	const bbp_game recent = {.system = "gb", .key = "Same Game", .progress_dir = folder, .save_name = "New Game"};
	char path[512];
	assert(bbp_path(path, sizeof path, BBP_BATTERY, &recent, 0, NULL) > 0);
	assert(!strcmp(path, BB_PROGRESS_ROOT "/Game Boy/New Game [TEST]/Slot 1/New Game.sav"));
	assert(safe_write(path, &bytes, "cart", true));
	assert(access(BBP_OLD_SAVES("gb") "/Same Game.sav", F_OK));
}
#endif

int main(void)
{
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
	write_mixed_card();
#else
	check_family(BBP_LOOSE("Same Game"), false);
	assert(safe_verify(cart_legacy, "same", 4));
	assert(safe_verify(poison, "cart", 4));
	assert(access(BB_PROGRESS_ROOT "/PlayStation", F_OK));
#endif
	return 0;
}
