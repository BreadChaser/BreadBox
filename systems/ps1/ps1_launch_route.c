/* A PlayStation launch's save folder (ps1_launch_route.h). Called from the
 * pinned launch code in place of the release calls, so this file holds every
 * step that the folder build adds to a launch. Folder builds run it from the
 * resident module; the pinned code's call words name the app trampolines. */
#pragma GCC optimize("Oz")
#include "ps1_launch_route.h"
#include "bb_progress_build.h"
#if BB_PS1_FOLDERS && !defined(BB_USE_FOLDERS_MODULE)
#include "app_config.h"
#include "app_log.h"
#include "cold_code.h"
#include "devtools.h"
#include "memory_cards.h"
#include "ps1_move.h"
#include "ps1_progress_paths.h"
#include "saveid.h"
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__3DS__) && !defined(BB_RESIDENT_MODULE_BUILD)
BB_MENU_OBJECT_TEXT_CONST;
#endif
void ui_confirm_ok(const char *title, const char *message, bool show_game);   /* ui.h needs the 3DS headers */
#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#endif

typedef struct {
	bbp_route_result preview;   /* the folder before the core confirmed the disc */
	bool ambiguous;             /* only the serial can choose the owner, so a restart would repeat the same preview */
	char path[PATH_LEN];        /* the launched disc or playlist */
	char folder[512];           /* the moved game's folder when preview is BBP_ROUTE_NEW */
} launch_route;

static launch_route *launch BB_LATE_BSS;
static bool refused BB_LATE_BSS;   /* the folder could not be checked or settled: the start ends */
static bool start_again BB_LATE_BSS;   /* an older copy brought other settings than the core took: the start ends */
static bool declined BB_LATE_BSS;      /* Back at the player's own save question: the start ends quietly */

static void launch_reset(void)
{
	ps1_progress_clear();
	ps1_settings_bind(NULL, NULL);
	free(launch);
	launch = NULL;
	refused = start_again = declined = false;
}

/* The bytes of the settings file the launch reads for this game (the folder's Settings.ini or the 0.9.5 one): FNV-1a,
 * 1 for no file, 0 for a file that cannot be read. */
static uint64_t settings_print(const char *name)
{
	char path[PATH_LEN + 16];
	const char *folder = ps1_progress_active_dir();
	if (!folder && launch && launch->preview == BBP_ROUTE_NEW)
		folder = launch->folder;
	int n = folder ? snprintf(path, sizeof path, "%s/Settings.ini", folder) :
		snprintf(path, sizeof path, BBP_LOOSE_SETTINGS_FMT, name);
	if (n < 0 || n >= (int)sizeof path)
		return 0;
	FILE *f = fopen(path, "rb");
	if (!f)
		return errno == ENOENT ? 1 : 0;
	uint64_t h = 14695981039346656037ull;
	int c;
	while ((c = fgetc(f)) != EOF)
		h = (h ^ (unsigned char)c) * 1099511628211ull;
	bool bad = ferror(f);
	fclose(f);
	return bad || h < 2 ? 0 : h;
}

void ps1_launch_saveid_begin(const char *path, const char *base, char *name, size_t len)
{
	saveid_begin(path, base, name, len);
	launch_reset();
	launch = calloc(1, sizeof *launch);
	if (!launch || !path || snprintf(launch->path, sizeof launch->path, "%s", path) >= (int)sizeof launch->path) {
		refused = true;
		return;
	}
	/* Another game's name (provisional, or one another game of the same file name shares before its serial is read) is
	 * settled by saveid_confirm first: no folder before that, the core takes the 0.9.5 settings as 0.9.5 does */
	launch->ambiguous = saveid_provisional || ps1_name_ambiguous(name);
	launch->preview = launch->ambiguous ? BBP_ROUTE_LEGACY :
		ps1_settled_route_for_save(path, name, launch->folder, sizeof launch->folder);
	refused = launch->preview == BBP_ROUTE_BLOCKED;
	log_printf("launch: ps1 begin preview=%d amb=%d\n", (int)launch->preview, launch->ambiguous);
}

void ps1_launch_settings(const char *game)
{
	const char *folder = ps1_progress_active_dir();
	if (!folder && launch && launch->preview == BBP_ROUTE_NEW)
		folder = launch->folder;
	if (!refused && folder && !ps1_settings_bind(game, folder))
		refused = true;
	if (refused || !folder)
		ps1_settings_bind(NULL, NULL);
	if (!refused) {
		config_game_begin(game);
		return;
	}
	/* A name no file can have, as for another game's name: nothing is read or written. */
	char none[PATH_LEN + 8];
	snprintf(none, sizeof none, "%.*s [?]", PATH_LEN - 1, game);
	config_game_begin(none);
}

bool ps1_launch_saveid_confirm(const char *serial, char *name, size_t len, bool *created)
{
	if (!refused) {
		bool renamed = saveid_confirm(serial, name, len, created);
		if (saveid_unreadable)
			return renamed;   /* saveid refused the start itself */
		uint64_t took = settings_print(name);   /* what the core took its BIOS and card modes from */
		bbp_route_result route = ps1_launch_progress_for_save(launch->path, name);
		const char *live = ps1_progress_active_dir();
		log_printf("launch: ps1 confirm route=%d same=%d\n", (int)route, live && !strcmp(live, launch->folder));
		/* "Use the older copy" can bring back other settings: this start keeps none of them half-taken */
		start_again = route != BBP_ROUTE_BLOCKED && !renamed && !launch->ambiguous && took && settings_print(name) != took;
		declined = route == BBP_ROUTE_BLOCKED && bbp_route_declined();
		/* A game moved before the core read its disc must still be that folder's game, unless the serial gave
		 * another name: the confirmed name decides and its folder plays. The core took the preview name's
		 * settings before load, as 0.9.5 does for this pair; a restart would meet the same preview every time. */
		if (route != BBP_ROUTE_BLOCKED && !start_again && (launch->preview != BBP_ROUTE_NEW || renamed ||
		    (live && !strcmp(live, launch->folder))))
			return renamed || live;
		ps1_progress_clear();
		refused = true;
	}
	log_printf(declined ? "game: Back at the save question\n" : start_again ?
		"game: ended, the older copy brought other settings\n" : "game: refused, the game's save folder could not be checked\n");
	saveid_refuse(name, len);
	*created = false;
	return true;
}

bool ps1_launch_cards_question(void)
{
	if (!refused)
		return cards_question();
	if (declined)
		return false;   /* the player's own Back: no failure card */
	if (start_again)
		ui_confirm_ok("Start the game again", "The older copy of this game's saves is back. "
			"Start the game again to play it with its own settings.", true);
	else {
		const char *warning = bbp_launch_owner_warning();
		ui_confirm_ok("Could not start the game", warning ? warning : "This game's save folder could not be checked. "
			"Its saves stay on your SD card as they are.", true);
	}
	return false;
}

void ps1_launch_ended(bool ok)
{
	launch_reset();
	dev_game_ended(ok);
}
#endif
