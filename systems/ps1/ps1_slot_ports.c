/* Which memory card ports a moved PlayStation game shares with every game (Save Slots: Create, Copy or Use of a slot
 * gives the new playthrough a private copy of a shared card). App code, read only: the game folder's own settings
 * file, then the all-games value, then defaults.ini, as the core is answered (options.c options_get), with no game
 * open and nothing written. */
#include "ps1_progress_paths.h"
#if BB_PS1_FOLDERS
#include "bb_paths.h"
#include "cold_code.h"
#include "config_scope.h"
#include "gamecfg.h"
#include <stdio.h>
#include <string.h>

const char *config_core_override(const char *key);   /* app_config.h (3DS headers): the all-games value */
const char *defaults_core(const char *core_key, bool *forced);   /* presets.h (3DS headers): defaults.ini */

#if defined(__3DS__) && !defined(BB_RESIDENT_MODULE_BUILD)
BB_MENU_OBJECT_TEXT_CONST;
#endif

/* The two card keys as the settings file names them (options_game_key: "o." + the key past "pcsx_rearmed_"). */
typedef struct {
	char value[2][16];
	bool seen[2];
} card_keys;

static bool parse_cards(FILE *f, void *data)
{
	card_keys *k = data;
	char line[128];
	while (fgets(line, sizeof line, f)) {
		if (!strchr(line, '\n') && !feof(f))
			return false;   /* a line longer than the reader's: as gamecfg's own reader, not read */
		line[strcspn(line, "\r\n")] = 0;
		for (unsigned port = 0; port < 2; port++) {
			char key[16];
			snprintf(key, sizeof key, "o.memcard%u=", port + 1);
			size_t n = strlen(key);
			if (strncmp(line, key, n))
				continue;
			if (strlen(line + n) >= sizeof k->value[port])
				return false;
			strcpy(k->value[port], line + n);
			k->seen[port] = true;
		}
	}
	return true;
}

/* The value the core gets for a port: the first set of per-game, all-games, defaults; one the core does not know
 * gives the option's own default (port 1 Libretro, port 2 Shared). */
static const char *port_mode(unsigned port, const card_keys *k)
{
	static const char *const core_key[2] = {"pcsx_rearmed_memcard1", "pcsx_rearmed_memcard2"};
	bool forced;
	const char *v = k->seen[port] ? k->value[port] : config_core_override(core_key[port]);
	if (!v)
		v = defaults_core(core_key[port], &forced);
	bool known = v && (!strcmp(v, "serial") || !strcmp(v, "shared") || !strcmp(v, "none") ||
		(port == 0 && !strcmp(v, "libretro")));
	return known ? v : port ? "shared" : "libretro";
}

bool ps1_import_ports(const char *folder, unsigned *mask_out, bool *needs_libretro)
{
	static const char root[] = BB_PROGRESS_ROOT "/PlayStation/";
	if (mask_out)
		*mask_out = 0;
	if (!mask_out || !folder || strncmp(folder, root, sizeof root - 1) || !folder[sizeof root - 1] ||
	    strchr(folder + sizeof root - 1, '/'))
		return false;   /* not a PlayStation game folder */
	char path[512];
	const bbp_game game = {.system = "ps1", .key = "ps1", .progress_dir = folder};
	int n = bbp_path(path, sizeof path, BBP_GAME_SETTINGS, &game, 0, NULL);
	if (n <= 0 || n >= (int)sizeof path || gamecfg_write_pending(path))
		return false;   /* a settings change of this game not on the card yet: asked again later */
	card_keys k = {0};
	if (!bb_scope_can_write(bb_scope_load(path, parse_cards, &k)))
		return false;   /* unreadable or partly read: never taken as no settings */
	const char *first = port_mode(0, &k);
	if (needs_libretro) *needs_libretro = strcmp(first, "libretro") && strcmp(first, "shared");
	*mask_out = !strcmp(first, "shared") ? 1u : 0u;
	const char *second = port_mode(1, &k);
	if (!strcmp(second, "shared")) *mask_out |= 2u;
	return true;
}

bool ps1_slot_shared_ports(const char *folder, unsigned *mask_out)
{
	return ps1_import_ports(folder, mask_out, NULL);
}
#endif
