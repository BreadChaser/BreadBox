/* Prove gba_settings.c routes system defaults and touch intro through the ONE Settings/ path helper. */
#include "../common/sd_mkdir.h"
#include "../common/fat_card.h"
#include "bb_paths.h"
#include "bb_system.h"
#include "gba_settings.h"
#include "gba_touch.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const bb_system_t mock_gba = {.id = "gba", .name = "Game Boy Advance"};
const bb_system_t *bb_system_by_id(const char *id) { return id && !strcmp(id, "gba") ? &mock_gba : NULL; }
bool gba_saveid_open(const char *path, char *out) { (void)path; (void)out; return false; }
const char *gba_saveid_progress_folder(const char *id) { (void)id; return NULL; }


int main(void)
{
	assert(!__real_mkdir("sdmc:", 0700) && !test_mkdir(BBP_PARENT_DIR, 0700) && !test_mkdir(BBP_ROOT, 0700));

	/* Before Settings/ receipt: reads and writes config/gba.ini and config/touch-controls-seen-v2. */
	bbp_families_use(false, false);
	gba_settings_load();
	assert(gba_settings.screen_size == 1);
	assert(gba_settings_set(0, 1));
	assert(!access(BBP_CONFIG_DIR "/gba.ini", F_OK));
	assert(access(BBP_SETTINGS_NEW_DIR "/Game Boy Advance.ini", F_OK));
	gba_touch_intro_shown();
	assert(!access(BBP_TOUCH_INTRO_MARKER, F_OK));
	assert(access(BBP_SETTINGS_NEW_DIR "/touch-controls-seen-v2", F_OK));

	/* After Settings/ receipt: reads and writes Settings/Game Boy Advance.ini and Settings/touch-controls-seen-v2. */
	bbp_families_use(false, true);
	gba_settings_load();
	assert(gba_settings.screen_size == 1); /* fresh Settings/ has no file yet -> factory default */
	assert(gba_settings_set(0, -1));
	assert(!access(BBP_SETTINGS_NEW_DIR "/Game Boy Advance.ini", F_OK));
	gba_settings_load();
	assert(gba_settings.screen_size == 0);
	gba_touch_intro_shown();
	assert(!access(BBP_SETTINGS_NEW_DIR "/touch-controls-seen-v2", F_OK));

	/* Unmoved per-game GBA settings still use config/<id>.ini. */
	gba_settings_for_progress("rom.gba", "gb3-1234", NULL);
	assert(gba_settings_set(0, 1));
	assert(!access(BBP_CONFIG_DIR "/gb3-1234.ini", F_OK));
	assert(access(BBP_SETTINGS_NEW_DIR "/gb3-1234.ini", F_OK));

	puts("SD paths: GBA system settings and markers follow the Settings/ receipt");
	return 0;
}
