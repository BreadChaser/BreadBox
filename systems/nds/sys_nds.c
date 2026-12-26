/* Experimental Nintendo DS adapter (BB_EXPERIMENTAL_NDS=1). GPL-2.0-or-later.
 * Clean-room DS engine (ARM9/ARM7 + JIT, 2D/3D GPU, SPU, saves, rewind, cheats). See PROVENANCE.md. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <zlib.h>

#include "app_main.h"
#include "bb_feature_ui.h"
#include "bb_packages.h"
#include "bb_paths.h"
#include "bb_profile.h"
#include "bb_save.h"
#include "bb_system.h"
#include "cold_code.h"
#include "nds_header.h"
#include "nds_run.h"
#include "ui_words.h"
#include "../../build/systems/nds/loadable.h"

/* This file goes to the layout's gaps (BB_MENU_OBJECT): a Nintendo DS build keeps the shipping layout
 * (docs/dev/loadable-core.md). */
BB_MENU_OBJECT;
BB_MENU_TEXT_STRINGS;

extern const bb_system_t bb_system_nds;
extern unsigned char ndrc_bss[];   /* the executable arena: the engine image sits at its first whole page, the recompiler cache after it */

static const char *const extensions[] = {".nds", NULL};
static const char *const hints[] = {"nds", "nintendo ds", "nintendo - nintendo ds", "ds", NULL};

static bb_probe_result probe(const bb_probe_input *in, bb_entry *out)
{
	if (!bb_nds_header_parse(in->head, in->head_len, in->size, NULL))
		return BB_PROBE_NO;
	snprintf(out->title, sizeof(out->title), "%s", in->name);
	char *dot = strrchr(out->title, '.');
	if (dot)
		*dot = 0;
	return BB_PROBE_YES;
}

/* Preliminary identity: the header's own bytes. The first real core brings the whole-file policy of the other systems. */
static bool identify(const char *path, const bb_entry *entry, bb_content_id *id, char *error, size_t cap)
{
	(void)entry;
	uint8_t head[BB_NDS_HEADER_SIZE];
	FILE *f = fopen(path, "rb");
	if (!f)
		return false;
	size_t n = fread(head, 1, sizeof(head), f);
	long size = (fseek(f, 0, SEEK_END) == 0) ? ftell(f) : -1;
	fclose(f);
	if (size < 0 || !bb_nds_header_parse(head, n, (uint64_t)size, NULL)) {
		snprintf(error, cap, UI_DS_NOT_A_CARTRIDGE);
		return false;
	}
	uint32_t crc = (uint32_t)crc32(crc32(0, NULL, 0), head, (unsigned)n);
	snprintf(id->key, sizeof(id->key), "NDS-%08lX", (unsigned long)crc);
	id->crc = crc;
	return true;
}

static bool continue_avail(const bb_content_id *id, uint32_t *saved)
{
	return bb_save_continue(&bb_system_nds, id, saved);
}

/* The settings: the rows every system has. nds_run.c reads rows 0 to 3 with bb_setting() (nds_run.h). */
static const char *const sizes[] = {"Original", "Fit"};
static const bb_setting_desc settings[] = {
	{.key = "screen_size", .label = "Screen size", .values = sizes, .kind = BB_SET_CHOICE, .category = BB_CAT_DISPLAY,
	 .models = BB_MODEL_NEW, .flags = BB_SET_LIVE, .nvalues = 2, .def = {0, 0}, .desc_key = "nds.screen_size"},
	{.key = "filter", .label = "Smoothing", .kind = BB_SET_TOGGLE, .category = BB_CAT_DISPLAY,
	 .models = BB_MODEL_NEW, .flags = BB_SET_LIVE, .desc_key = "nds.smoothing"},
	{.key = "show_fps", .label = "Show FPS", .kind = BB_SET_TOGGLE, .category = BB_CAT_DISPLAY,
	 .models = BB_MODEL_NEW, .flags = BB_SET_LIVE, .desc_key = "nds.show_fps"},
	/* Read once at game start (the rewind history is made then). */
	{.key = "rewind", .label = "Rewind", .kind = BB_SET_TOGGLE, .category = BB_CAT_SAVES,
	 .models = BB_MODEL_NEW, .def = {1, 1}, .desc_key = "nds.rewind"},
	/* These two open the shared Button mappings and Cheats pages. */
	{.key = "buttons", .label = "Button mappings", .kind = BB_SET_ACTION, .category = BB_CAT_CONTROLS,
	 .models = BB_MODEL_NEW, .desc_key = "nds.buttons"},
	{.key = "cheats", .label = "Cheats", .kind = BB_SET_ACTION, .category = BB_CAT_CHEATS,
	 .models = BB_MODEL_NEW, .desc_key = "nds.cheats"},
    BB_PROFILE_DIM_ROW,
};
enum { SETTING_BUTTONS = 4, SETTING_CHEATS = 5 };
#define SETTING_COUNT (sizeof(settings) / sizeof(settings[0]))

static bb_profile *profile;   /* the open game's (or the system's) values; made on first use, kept for the app's life */
static char settings_key[BB_KEY_LEN];

static void settings_open(const char *key)
{
	if (!profile)
		profile = calloc(1, sizeof(*profile));
	if (!profile)
		return;
	if (key && !strncmp(key, "nds:", 4))
		key += 4;
	snprintf(settings_key, sizeof(settings_key), "%s", key ? key : "");
	bb_profile_open(profile, "nds", "settings", key, settings, SETTING_COUNT, g_new3ds ? BB_NEW : BB_OLD);
}

static int setting_value(unsigned index)
{
	if (!profile)
		settings_open(NULL);
	return profile && index < SETTING_COUNT ? profile->value[index] : -1;
}

/* The cheats page of Options (outside a game): the game's own file, as the pause card edits it while the game runs. */
static void options_cheats(struct bbp_game *game, const char *path)
{
	(void)path;
	bb_cheats file = {0};
#if BB_PROGRESS_PATHS
	bb_cheats_open_game(&file, game, NULL, NULL, NULL, NULL, 0, NULL);
#else
	bb_cheats_open_with(&file, game->system, game->key, NULL, NULL, NULL, NULL, 0, NULL);
#endif
	bb_menu_cheats_ui(&file);
	bb_cheats_close(&file);
}

static void setting_change(unsigned index, int direction)
{
	if (!profile)
		settings_open(NULL);
	if (!profile)
		return;
	if (index == SETTING_BUTTONS || index == SETTING_CHEATS) {
		bb_options_action(profile, "nds", settings_key, index == SETTING_CHEATS ? options_cheats : NULL, false);
		return;
	}
	bb_profile_change(profile, index, direction);
}

static void setting_clear(unsigned index)
{
	if (!profile)
		return;
	if (index == SETTING_BUTTONS) {
		bb_options_action(profile, "nds", settings_key, NULL, true);
		return;
	}
	bb_profile_clear(profile, index);
}

static const char *setting_source(unsigned index) { return profile ? bb_profile_source(profile, index) : ""; }

/* The cardboard box on the shelf (bb_packages.h): the plain carton until the retail case is measured. */
static const bb_package package = BB_PACKAGE_PLAIN_CARTON;

static BB_MENU_CODE bool settings_profile(bb_profile *held,bool system)
{
 return bb_profile_select(profile,held,system);
}
static BB_MENU_CODE int dim_preference(int command){return bb_profile_dim(profile,command);}
const bb_system_t bb_system_nds = {
	.abi = BB_SYSTEM_ABI, .id = "nds",
	.name = "Nintendo DS (test)", .short_name = "NDS",
	.release_year = 2004, .release_month = 11, .models = BB_MODEL_NEW,
	.link = BB_LINK_STATIC, .stereo = BB_STEREO_NONE,
	.extensions = extensions, .folder_hints = hints, .probe_bytes = BB_NDS_HEADER_SIZE,
	.probe = probe, .identify = identify, .run = bb_nds_run,
	.continue_available = continue_avail, .save = &bb_nds_save_ops,
	.control_shoulders = true, .control_four_face = true, .controls = true, .fast_forward = true, .rewind = true,
	.cheats = &bb_file_cheats, .dev = &bb_nds_dev_ops,
	.settings_profile=settings_profile,.dim_preference=dim_preference,.settings = settings, .nsettings = SETTING_COUNT-1, .settings_open = settings_open, .setting_value = setting_value,
	.setting_change = setting_change, .setting_clear = setting_clear, .setting_source = setting_source,
	.cover_db = "Nintendo - Nintendo DS", .package = &package,
	/* The heap holds the machine, sound, backup and rewind state (~14 MiB); the executable arena holds the engine image,
	 * then 4 MiB for the recompiler (nds_run.c takes what the image leaves). */
	.arena_start = ndrc_bss, .arena_end = ndrc_bss + BB_NDS_LOADABLE_CLAIM_KIB * 1024u,
	.budget = {{.heap_kib = 14336, .linear_kib = 768, .exec_kib = BB_NDS_LOADABLE_CLAIM_KIB + 4096},
	           {.heap_kib = 14336, .linear_kib = 768, .exec_kib = BB_NDS_LOADABLE_CLAIM_KIB + 4096}}
};
