#include "bb_paths.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static char mkdir_paths[2][512];
static unsigned mkdir_count;
static int mkdir_error;

int __wrap_mkdir(const char *path, mode_t mode)
{
	assert(mode == 0777 && mkdir_count < 2);
	snprintf(mkdir_paths[mkdir_count++], sizeof mkdir_paths[0], "%s", path);
	errno = mkdir_error;
	return errno ? -1 : 0;
}

static void directories(void)
{
	const bbp_game *game = BBP_GAME("gb", "Pokémon é");
	mkdir_error = EACCES;
	assert(!bbp_make_folders(BBP_FOLDER_SAVES, game, true));
	assert(mkdir_count == 1 && !strcmp(mkdir_paths[0], BBP_SAVES_DIR));
	mkdir_count = 0;
	assert(!bbp_make_folders(BBP_FOLDER_SAVES, game, false));
	assert(mkdir_count == 2 && !strcmp(mkdir_paths[1], BBP_SAVES_DIR "/gb"));

	mkdir_error = EEXIST;
	mkdir_count = 0;
	assert(bbp_make_folders(BBP_FOLDER_STATES, BBP_LOOSE(NULL), true));
	assert(mkdir_count == 1 && !strcmp(mkdir_paths[0], BBP_STATES_DIR));
	mkdir_count = 0;
	assert(bbp_make_folders(BBP_FOLDER_CONFIG, game, true));
	assert(mkdir_count == 1 && !strcmp(mkdir_paths[0], BBP_CONFIG_DIR));
	mkdir_count = 0;
	assert(bbp_make_folders(BBP_FOLDER_CHEATS, game, true));
	assert(mkdir_count == 2 && !strcmp(mkdir_paths[1], BBP_CHEATS_DIR "/gb"));
}

static void truncation(void)
{
	char name[512], path[1024], expected[1024], short_path[192];
	memset(name, 'X', sizeof name);
	memcpy(name, "ポケモン:", strlen("ポケモン:"));
	name[sizeof name - 1] = '\0';
	const bbp_game *game = BBP_LOOSE(name);
	int full = snprintf(expected, sizeof expected, "%s/%s.st11.thm", BBP_STATES_DIR, name);
	assert(bbp_path(path, sizeof path, BBP_POSTCARD, game, 11, ".thm") == full);
	assert(!strcmp(path, expected));
	assert(bbp_path(path, (size_t)full + 1, BBP_POSTCARD, game, 11, ".thm") == full);
	assert(!strcmp(path, expected));
	assert(bbp_path(path, (size_t)full, BBP_POSTCARD, game, 11, ".thm") == full);
	assert(!strncmp(path, expected, (size_t)full - 1) && !path[full - 1]);
	assert(bbp_path(NULL, 0, BBP_POSTCARD, game, 11, ".thm") == full);

	full = bbp_path(path, sizeof path, BBP_PLAYLOG_MARK, game, 0, NULL);
	assert(!strncmp(path, BBP_SAVES_DIR "/ポケモン_", sizeof BBP_SAVES_DIR + strlen("ポケモン_")));
	assert(full == (int)strlen(path) && full >= (int)sizeof short_path);
	assert(bbp_path(short_path, sizeof short_path, BBP_PLAYLOG_MARK, game, 0, NULL) == full);
	assert(!strncmp(short_path, path, sizeof short_path - 1) && !short_path[sizeof short_path - 1]);
	assert(bbp_path(NULL, 0, BBP_PLAYLOG_MARK, game, 0, NULL) == full);
}

static void battery_override(void)
{
	const char *dirs[] = { "custom", "custom/" };
	char path[256];
	for (unsigned i = 0; i < 2; i++) {
		const bbp_game game = { .system = "gb", .key = "Pokémon-é", .save_dir = dirs[i] };
		assert(bbp_path(path, sizeof path, BBP_BATTERY, &game, 0, NULL) > 0);
		assert(!strcmp(path, "custom/Pokémon-é.sav"));
		assert(bbp_path(path, sizeof path, BBP_FOLDER_SAVES, &game, 0, NULL) > 0);
		assert(!strcmp(path, dirs[i]));
		mkdir_count = 0;
		assert(bbp_make_folders(BBP_FOLDER_SAVES, &game, true));
		assert(mkdir_count == 2 && !strcmp(mkdir_paths[1], dirs[i]));
	}
}

static void pinned_formats(void)
{
	char pinned[512], path[512];
	const bbp_game *loose = BBP_LOOSE("ポケモン [12345678]-2");
	const bbp_game *cart = BBP_GAME("gba", "gb3-ABCDEFGHIJKLMNOPQRS");
	BBP_FORMAT_LOOSE_PROGRESS(pinned, sizeof pinned, BBP_STATES_DIR, loose->key, BBP_LOOSE_AUTO_EXT);
	bbp_path(path, sizeof path, BBP_CONTINUE, loose, 0, NULL);
	assert(!strcmp(pinned, path));
	BBP_FORMAT_LOOSE_SETTINGS(pinned, sizeof pinned, loose->key);
	bbp_path(path, sizeof path, BBP_GAME_SETTINGS, loose, 0, NULL);
	assert(!strcmp(pinned, path));
	BBP_FORMAT_CART_BATTERY(pinned, sizeof pinned, "gba", cart->key);
	bbp_path(path, sizeof path, BBP_BATTERY, cart, 0, NULL);
	assert(!strcmp(pinned, path));
	BBP_FORMAT_CART_STATE_BASE(pinned, sizeof pinned, "gba", cart->key);
	bbp_path(path, sizeof path, BBP_STATE_BASE, cart, 0, NULL);
	assert(!strcmp(pinned, path));
	assert(!strcmp(BBP_NO_SDMC(BBP_ROOT), BBP_ROOT_PATH));
}

static void rtc_path(void)
{
	const char expected[] = "custom/Pokémon-é.rtc";
	char path[sizeof expected];
	assert(bbp_rtc_path(path, sizeof path, "custom/Pokémon-é.sav"));
	assert(!strcmp(path, expected));
	assert(!bbp_rtc_path(path, sizeof path - 1, "custom/Pokémon-é.sav"));
	assert(!bbp_rtc_path(path, sizeof path, "sav"));
	assert(!bbp_rtc_path(path, sizeof path, "custom/Pokémon-é.sav.bak"));
}

int main(void)
{
	directories();
	truncation();
	battery_override();
	rtc_path();
	pinned_formats();
	puts("SD paths: truncation, UTF-8, directory creation and pinned formats pass");
}
